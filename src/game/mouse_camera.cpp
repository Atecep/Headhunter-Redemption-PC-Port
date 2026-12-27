#include "mouse_camera.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>

namespace mouse_camera {
namespace {

// Base angular displacement per raw SDL mouse pixel at 100% sensitivity (1/3 of prior 0.0022f).
constexpr float kBaseRadPerPixel = 0.0022f / 3.0f;

// Horizontal mouse displacement (effective pixels at 100% sens) required per deliberate
// target switch. Large enough that a single flick does not cycle through multiple enemies.
constexpr float kTargetSwitchThresholdPx = 150.0f;
// Minimum wall-clock time between consecutive target switches (FPS-cap independent).
constexpr double kTargetSwitchCooldownSec = 0.25;
// Idle timeout after which partial sub-threshold horizontal drift is cleared.
constexpr double kTargetSwitchIdleResetSec = 0.15;
constexpr double kCombatActiveWindowSec = 0.06;

// Guest deadzone constants from 0x32C4D (0.40f) and 0x2E5614 (1 / 0.60f).
constexpr float kGuestDeadzone = 0.40f;
constexpr float kGuestActiveSpan = 1.0f - kGuestDeadzone;
constexpr float kWalkSlowFactor = 0.33f;

Settings g_settings{};
std::atomic<bool> g_using_kbm{false};
std::mutex g_delta_lock;
float g_pending_dx = 0.0f;
float g_pending_dy = 0.0f;

float g_target_accum_x = 0.0f;
bool g_target_release_pending = false;
std::chrono::steady_clock::time_point g_last_combat_target{};
std::chrono::steady_clock::time_point g_target_cooldown_until{};
std::chrono::steady_clock::time_point g_target_last_move{};

void ResetTargetSwitchStateLocked() {
    g_target_accum_x = 0.0f;
    g_target_release_pending = false;
    g_last_combat_target = {};
    g_target_cooldown_until = {};
    g_target_last_move = {};
}

// Phase 6.4 context timestamps (auto-expire after 0.12s so states never stick).
constexpr double kContextWindowSec = 0.12;
std::atomic<bool> g_in_world{false};
std::chrono::steady_clock::time_point g_last_menu{};
std::chrono::steady_clock::time_point g_last_pause_root{};
std::chrono::steady_clock::time_point g_last_map{};
std::chrono::steady_clock::time_point g_last_cb{};
std::chrono::steady_clock::time_point g_last_scanner{};

bool IsRecent(std::chrono::steady_clock::time_point tp, std::chrono::steady_clock::time_point now) {
    return tp != std::chrono::steady_clock::time_point{} &&
           std::chrono::duration<double>(now - tp).count() <= kContextWindowSec;
}

int16_t EffectiveToRawAxis(float eff) {
    if (eff == 0.0f) return 0;
    const float sign = eff > 0.0f ? 1.0f : -1.0f;
    const float raw_norm = std::min(1.0f, kGuestDeadzone + kGuestActiveSpan * std::fabs(eff));
    const float raw = std::clamp(sign * raw_norm * 32767.0f, -32767.0f, 32767.0f);
    return int16_t(std::lround(raw));
}

}  // namespace

void Settings::Clamp() {
    sens_x = std::clamp(sens_x, 0.1f, 5.0f);
    sens_y = std::clamp(sens_y, 0.1f, 5.0f);
}

void Settings::ResetDefaults() {
    *this = Settings{};
}

Settings& GetSettings() {
    return g_settings;
}

void LoadSettings(const void* toml_table) {
    g_settings.ResetDefaults();
    if (!toml_table) return;
    const auto& root = *static_cast<const toml::table*>(toml_table);
    if (const auto* m = root["mouse"].as_table()) {
        if (auto v = (*m)["sens_x"].value<double>()) g_settings.sens_x = float(*v);
        if (auto v = (*m)["sens_y"].value<double>()) g_settings.sens_y = float(*v);
        if (auto v = (*m)["invert_x"].value<bool>()) g_settings.invert_x = *v;
        if (auto v = (*m)["invert_y"].value<bool>()) g_settings.invert_y = *v;
    }
    g_settings.Clamp();
}

void SaveSettings(void* toml_table) {
    if (!toml_table) return;
    g_settings.Clamp();
    auto& root = *static_cast<toml::table*>(toml_table);
    toml::table m;
    m.insert_or_assign("sens_x",   double(g_settings.sens_x));
    m.insert_or_assign("sens_y",   double(g_settings.sens_y));
    m.insert_or_assign("invert_x", g_settings.invert_x);
    m.insert_or_assign("invert_y", g_settings.invert_y);
    root.insert_or_assign("mouse", std::move(m));
}

bool UsingKeyboardMouse() {
    return g_using_kbm.load();
}

void SetUsingKeyboardMouse(bool active) {
    if (!active && g_using_kbm.exchange(false)) {
        ClearPending();
        ClearTargetSwitch();
    } else if (active) {
        g_using_kbm.store(true);
    }
}

void AccumulateDelta(float dx, float dy) {
    if (dx == 0.0f && dy == 0.0f) return;
    std::lock_guard lock(g_delta_lock);
    g_pending_dx += dx;
    g_pending_dy += dy;
}

void ClearPending() {
    std::lock_guard lock(g_delta_lock);
    g_pending_dx = 0.0f;
    g_pending_dy = 0.0f;
}

void ClearTargetSwitch() {
    std::lock_guard lock(g_delta_lock);
    ResetTargetSwitchStateLocked();
}

void LeaveTargetSwitch() {
    std::lock_guard lock(g_delta_lock);
    ResetTargetSwitchStateLocked();
}

void NoteWorldTick(bool in_world) {
    g_in_world.store(in_world);
}

void NoteMenuTick() {
    std::lock_guard lock(g_delta_lock);
    g_last_menu = std::chrono::steady_clock::now();
}

void NotePauseRootTick() {
    std::lock_guard lock(g_delta_lock);
    g_last_pause_root = std::chrono::steady_clock::now();
}

void NoteMapTick() {
    std::lock_guard lock(g_delta_lock);
    g_last_map = std::chrono::steady_clock::now();
}

void NoteCodeBreakerTick() {
    std::lock_guard lock(g_delta_lock);
    g_last_cb = std::chrono::steady_clock::now();
}

void NoteScannerTick() {
    std::lock_guard lock(g_delta_lock);
    g_last_scanner = std::chrono::steady_clock::now();
}

InputContext CurrentContext() {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(g_delta_lock);
    if (IsRecent(g_last_cb, now))         return InputContext::CodeBreaker;
    if (IsRecent(g_last_scanner, now))    return InputContext::Scanner;
    if (IsRecent(g_last_map, now))        return InputContext::Map;
    if (IsRecent(g_last_pause_root, now)) return InputContext::PauseRoot;
    if (IsRecent(g_last_menu, now))       return InputContext::Menu;
    if (!g_in_world.load())               return InputContext::Menu;
    return InputContext::Gameplay;
}

bool IsCombatTargetingActive() {
    std::lock_guard lock(g_delta_lock);
    if (g_last_combat_target == std::chrono::steady_clock::time_point{}) return false;
    const auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(now - g_last_combat_target).count() <= kCombatActiveWindowSec;
}

void ConsumeTargetSwitchHold() {
    if (!g_using_kbm.load()) return;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(g_delta_lock);
    g_last_combat_target = now;
    g_pending_dx = 0.0f;
    g_target_accum_x = 0.0f;
    g_target_release_pending = false;
}

bool ConsumeAimFreeLookYaw(float& yaw_rad, float& raw_dx) {
    yaw_rad = raw_dx = 0.0f;
    if (!g_using_kbm.load()) return false;

    {
        std::lock_guard lock(g_delta_lock);
        ResetTargetSwitchStateLocked();
        raw_dx = g_pending_dx;
        g_pending_dx = 0.0f;
    }

    const float ix = g_settings.invert_x ? -1.0f : 1.0f;
    yaw_rad = raw_dx * kBaseRadPerPixel * g_settings.sens_x * ix;
    return true;
}

int ConsumeTargetSwitchStep(float& out_accum, bool& out_entered) {
    out_accum = 0.0f;
    out_entered = false;
    if (!g_using_kbm.load()) return 0;

    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(g_delta_lock);
    const bool was_active =
        g_last_combat_target != std::chrono::steady_clock::time_point{} &&
        std::chrono::duration<double>(now - g_last_combat_target).count() <= kCombatActiveWindowSec;
    if (!was_active) {
        // Freshly entered locked-target switching: discard stale displacement and pending delta
        // so entering lock-on never triggers an unintended immediate switch.
        ResetTargetSwitchStateLocked();
        g_pending_dx = 0.0f;
        g_last_combat_target = now;
        out_entered = true;
        return 0;
    }
    g_last_combat_target = now;

    // Consume horizontal delta once for combat target selection.
    const float ix = g_settings.invert_x ? -1.0f : 1.0f;
    const float dx = g_pending_dx * g_settings.sens_x * ix;
    g_pending_dx = 0.0f;

    if (g_target_release_pending) {
        // Explicit neutral frame so 0xD9C28 triggers the original single-tap edge.
        // Discard motion during release so a single flick cannot seed a second switch.
        g_target_release_pending = false;
        g_target_accum_x = 0.0f;
        out_accum = 0.0f;
        return 0;
    }

    if (g_target_cooldown_until != std::chrono::steady_clock::time_point{} &&
        now < g_target_cooldown_until) {
        // Ignore residual motion from the same gesture during the cooldown window.
        g_target_accum_x = 0.0f;
        out_accum = 0.0f;
        return 0;
    }

    if (dx != 0.0f) {
        if (g_target_last_move != std::chrono::steady_clock::time_point{} &&
            std::chrono::duration<double>(now - g_target_last_move).count() > kTargetSwitchIdleResetSec) {
            g_target_accum_x = 0.0f;
        }
        g_target_last_move = now;
        g_target_accum_x += dx;
    } else if (g_target_last_move != std::chrono::steady_clock::time_point{} &&
               std::chrono::duration<double>(now - g_target_last_move).count() > kTargetSwitchIdleResetSec) {
        g_target_accum_x = 0.0f;
    }

    out_accum = g_target_accum_x;
    if (g_target_accum_x >= kTargetSwitchThresholdPx) {
        g_target_accum_x = 0.0f;
        g_target_release_pending = true;
        g_target_cooldown_until = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(kTargetSwitchCooldownSec));
        return 1;
    }
    if (g_target_accum_x <= -kTargetSwitchThresholdPx) {
        g_target_accum_x = 0.0f;
        g_target_release_pending = true;
        g_target_cooldown_until = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(kTargetSwitchCooldownSec));
        return -1;
    }
    return 0;
}

bool ConsumeCameraLook(float& yaw_rad, float& pitch_rad, float& raw_dx, float& raw_dy) {
    yaw_rad = pitch_rad = raw_dx = raw_dy = 0.0f;
    if (!g_using_kbm.load()) return false;

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(g_delta_lock);
        const bool combat_active =
            g_last_combat_target != std::chrono::steady_clock::time_point{} &&
            std::chrono::duration<double>(now - g_last_combat_target).count() <= kCombatActiveWindowSec;
        if (!combat_active) {
            raw_dx = g_pending_dx;
            g_pending_dx = 0.0f;
            if (g_last_combat_target != std::chrono::steady_clock::time_point{}) {
                ResetTargetSwitchStateLocked();
            }
        }
        raw_dy = g_pending_dy;
        g_pending_dy = 0.0f;
    }

    const float ix = g_settings.invert_x ? -1.0f : 1.0f;
    const float iy = g_settings.invert_y ? -1.0f : 1.0f;

    // Direct angular displacement per raw pixel.
    // NO deadzone, NO smoothing, NO acceleration, NO timestep / world.tickFraction scaling.
    // Guest 0x87A13..0x87A81: RX+ (right) produces positive yaw orbit arg for 0x87150.
    // Guest 0x87A33..0x87AD5: RY- (down) produces positive pitch delta added to [esi+0x54].
    yaw_rad   = raw_dx * kBaseRadPerPixel * g_settings.sens_x * ix;
    pitch_rad = raw_dy * kBaseRadPerPixel * g_settings.sens_y * iy;
    return true;
}

void ComputeKeyboardMove(bool fwd, bool back, bool left, bool right, bool slow_walk,
                         int16_t& out_lx, int16_t& out_ly) {
    const float x = float(int(right) - int(left));
    const float y = float(int(fwd) - int(back));
    if (x == 0.0f && y == 0.0f) {
        out_lx = 0;
        out_ly = 0;
        return;
    }
    const float len = std::hypot(x, y);
    const float scale = (slow_walk ? kWalkSlowFactor : 1.0f) / len;
    out_lx = EffectiveToRawAxis(x * scale);
    out_ly = EffectiveToRawAxis(y * scale);
}

}  // namespace mouse_camera
