#include "display_menu.h"

#include "app/app.h"
#include "controller_settings.h"
#include "core/desktop_input.h"
#include "core/input.h"
#include "core/log.h"
#include "kbm_bindings.h"
#include "mouse_camera.h"
#include "native_options.h"
#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

namespace display_menu {
bool fpsCounter = false;
namespace {
using Mode = app::DisplayMode;
constexpr std::array modes{Mode::Windowed, Mode::Borderless, Mode::Fullscreen};
constexpr std::array heights{720u, 1080u, 1440u, 2160u};
constexpr std::array<const char*, 4> aspectOptions{"auto", "4:3", "16:9", "21:9"};
constexpr std::array scales{50u, 75u, 100u, 125u, 150u, 200u};

uint32_t UltrawideWidthForHeight(uint32_t h) {
    switch (h) {
    case 720:  return 1680;
    case 1080: return 2560;
    case 1440: return 3440;
    case 2160: return 5120;
    default:   return h * 21 / 9;
    }
}

uint32_t WidthForAspect(uint32_t h, const std::string& aspect) {
    if (aspect == "4:3") return h * 4 / 3;
    if (aspect == "21:9") return UltrawideWidthForHeight(h);
    if (aspect == "auto") {
        const auto m = app::Output();
        if (m.height && float(m.width) / float(m.height) > 2.0f)
            return UltrawideWidthForHeight(h);
        if (m.height && float(m.width) / float(m.height) < 1.5f)
            return h * 4 / 3;
    }
    return h * 16 / 9;
}

const char* NextAspect(const std::string& current, int direction) {
    int idx = 0;
    for (int i = 0; i < int(aspectOptions.size()); ++i) {
        if (current == aspectOptions[i]) {
            idx = i;
            break;
        }
    }
    const int n = int(aspectOptions.size());
    return aspectOptions[(idx + direction + n) % n];
}
constexpr std::array filtering{0u, 2u, 4u, 8u, 16u};
constexpr std::array caps{30u, 60u, 120u};

void ApplyKbmBindingsImpl() {
    input::SetDesktopBindings(kbm_bindings::ToDesktopBindings());
}

template <class T, size_t N> T Next(const std::array<T, N>& entries, T current, int direction) {
    auto it = std::find(entries.begin(), entries.end(), current);
    if (it == entries.end()) return direction > 0 ? entries.front() : entries.back();
    return entries[(int(it - entries.begin()) + direction + int(N)) % N];
}

// SDL applies display requests on the window thread. Save only after
// acknowledgement, and keep a failed exclusive mode out of settings.toml.
struct DisplayRequest {
    app::Settings before;
    bool counter;
};
std::optional<DisplayRequest> pending;
double failedUntil = 0;

double NowSeconds() {
    return double(SDL_GetTicks()) * 0.001;
}

void CheckDisplay() {
    if (!pending) return;
    const auto result = app::LastDisplayApply();
    if (result == app::DisplayApplyResult::Pending) return;
    if (result == app::DisplayApplyResult::Failed) {
        app::Get() = pending->before;
        fpsCounter = pending->counter;
        failedUntil = NowSeconds() + 4.0;
        app::ApplyDisplay();
    } else {
        failedUntil = 0.0;
        app::Save();
    }
    pending.reset();
}

bool AdjustDisplayFieldImpl(DisplayField field, int direction) {
    if (direction == 0) return false;
    const bool needsApply = field == DisplayField::DisplayMode ||
                            field == DisplayField::AspectRatio ||
                            field == DisplayField::Resolution;
    if (needsApply && (pending || app::LastDisplayApply() == app::DisplayApplyResult::Pending)) {
        return false;
    }
    auto& s = app::Get();
    const auto beforeMode = s.display_mode;
    const auto beforeW = s.width;
    const auto beforeH = s.height;
    const auto beforeAspect = s.aspect_ratio;
    const auto beforeScale = s.render_percent;
    const auto beforeVsync = s.vsync;
    const auto beforeSmaa = s.smaa;
    const auto beforeAniso = s.aniso;
    const auto beforeCas = s.sharpening_percent;
    const auto beforeCap = s.fps_cap;
    const auto beforeCounter = fpsCounter;

    if (needsApply) pending = DisplayRequest{s, fpsCounter};
    switch (field) {
    case DisplayField::DisplayMode:
        s.display_mode = Next(modes, s.display_mode, direction);
        break;
    case DisplayField::Resolution:
        s.height = Next(heights, app::Output().height, direction);
        s.width = WidthForAspect(s.height, s.aspect_ratio);
        break;
    case DisplayField::AspectRatio:
        s.aspect_ratio = NextAspect(s.aspect_ratio, direction);
        if (s.aspect_ratio == "21:9" || s.aspect_ratio == "auto") s.ultrawide = true;
        if (s.height) s.width = WidthForAspect(s.height, s.aspect_ratio);
        break;
    case DisplayField::RenderScale:
        s.render_percent = Next(scales, s.render_percent, direction);
        break;
    case DisplayField::VSync:
        s.vsync = !s.vsync;
        break;
    case DisplayField::Smaa:
        s.smaa = !s.smaa;
        break;
    case DisplayField::AnisotropicFiltering:
        s.aniso = Next(filtering, s.aniso, direction);
        break;
    case DisplayField::CasSharpening:
        s.sharpening_percent = std::clamp(int(s.sharpening_percent) + direction * 5, 0, 100);
        break;
    case DisplayField::FrameRateLimit:
        s.fps_cap = Next(caps, s.fps_cap, direction);
        break;
    case DisplayField::FpsCounter:
        fpsCounter = !fpsCounter;
        break;
    }

    const bool changed = s.display_mode != beforeMode || s.width != beforeW || s.height != beforeH ||
                         s.aspect_ratio != beforeAspect || s.render_percent != beforeScale ||
                         s.vsync != beforeVsync || s.smaa != beforeSmaa || s.aniso != beforeAniso ||
                         s.sharpening_percent != beforeCas || s.fps_cap != beforeCap ||
                         fpsCounter != beforeCounter;
    if (!changed) {
        if (needsApply) pending.reset();
        return false;
    }
    if (needsApply)
        app::ApplyDisplay();
    else
        app::Save();
    return true;
}

bool AdjustInputFieldImpl(InputField field, int direction) {
    if (direction == 0) return false;
    const float step = 0.05f * float(direction);
    switch (field) {
    case InputField::MouseSensX:
    case InputField::MouseSensY:
    case InputField::MouseInvertX:
    case InputField::MouseInvertY: {
        auto& m = mouse_camera::GetSettings();
        const float bx = m.sens_x;
        const float by = m.sens_y;
        const bool bix = m.invert_x;
        const bool biy = m.invert_y;
        switch (field) {
        case InputField::MouseSensX:   m.sens_x += step; break;
        case InputField::MouseSensY:   m.sens_y += step; break;
        case InputField::MouseInvertX: m.invert_x = !m.invert_x; break;
        case InputField::MouseInvertY: m.invert_y = !m.invert_y; break;
        default: break;
        }
        m.Clamp();
        if (m.sens_x == bx && m.sens_y == by && m.invert_x == bix && m.invert_y == biy) return false;
        app::Save();
        return true;
    }
    case InputField::CtrlLeftDeadzone:
    case InputField::CtrlRightDeadzone:
    case InputField::CtrlSensX:
    case InputField::CtrlSensY:
    case InputField::CtrlInvertX:
    case InputField::CtrlInvertY:
    case InputField::CtrlVibration:
    case InputField::CtrlButtonIcons: {
        auto& c = controller_settings::GetSettings();
        const int bld = c.left_deadzone;
        const int brd = c.right_deadzone;
        const float bx = c.sens_x;
        const float by = c.sens_y;
        const bool bix = c.invert_x;
        const bool biy = c.invert_y;
        const bool bv = c.vibration;
        const auto bi = c.button_icons;
        switch (field) {
        case InputField::CtrlLeftDeadzone:  c.left_deadzone += direction; break;
        case InputField::CtrlRightDeadzone: c.right_deadzone += direction; break;
        case InputField::CtrlSensX:         c.sens_x += step; break;
        case InputField::CtrlSensY:         c.sens_y += step; break;
        case InputField::CtrlInvertX:       c.invert_x = !c.invert_x; break;
        case InputField::CtrlInvertY:       c.invert_y = !c.invert_y; break;
        case InputField::CtrlVibration:     c.vibration = !c.vibration; break;
        case InputField::CtrlButtonIcons:
            c.button_icons = (c.button_icons == controller_settings::ButtonIconStyle::PlayStation)
                ? controller_settings::ButtonIconStyle::Xbox
                : controller_settings::ButtonIconStyle::PlayStation;
            break;
        default: break;
        }
        c.Clamp();
        if (c.left_deadzone == bld && c.right_deadzone == brd && c.sens_x == bx && c.sens_y == by &&
            c.invert_x == bix && c.invert_y == biy && c.vibration == bv && c.button_icons == bi) {
            return false;
        }
        app::Save();
        return true;
    }
    }
    return false;
}

void ResetMouseDefaultsImpl() {
    mouse_camera::GetSettings().ResetDefaults();
    app::Save();
}

void ResetControllerDefaultsImpl() {
    controller_settings::GetSettings().ResetDefaults();
    app::Save();
}

bool IsBindingAssigned(int binding) {
    if (binding == 0) return false;
    for (int i = 0; i < kbm_bindings::kCount; ++i) {
        if (kbm_bindings::Get(kbm_bindings::Action(i)) == binding) return true;
    }
    return false;
}

bool HasAnyKbmBindingDown() {
    for (int i = 0; i < kbm_bindings::kCount; ++i) {
        const int b = kbm_bindings::Get(kbm_bindings::Action(i));
        if (b != 0 && input::ControlActive(b, false)) return true;
    }
    return false;
}

bool HasSecondaryDown() {
    return input::ControlActive(-SDL_BUTTON_LEFT, false) ||
           input::ControlActive(-SDL_BUTTON_MIDDLE, false) ||
           input::ControlActive(SDL_SCANCODE_RETURN, false) ||
           input::ControlActive(SDL_SCANCODE_ESCAPE, false) ||
           input::ControlActive(SDL_SCANCODE_BACKSPACE, false) ||
           input::ControlActive(SDL_SCANCODE_SPACE, false) ||
           input::ControlActive(SDL_SCANCODE_Q, false) ||
           input::ControlActive(SDL_SCANCODE_E, false) ||
           input::ControlActive(SDL_SCANCODE_UP, false) ||
           input::ControlActive(SDL_SCANCODE_DOWN, false) ||
           input::ControlActive(SDL_SCANCODE_LEFT, false) ||
           input::ControlActive(SDL_SCANCODE_RIGHT, false);
}

bool HasMoveDown() {
    return input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveFwd), false) ||
           input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveBack), false) ||
           input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveLeft), false) ||
           input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveRight), false);
}

bool HasPhysicalPadActivity(const input::Pad& p) {
    if (p.buttons != 0) return true;
    for (uint8_t v : p.analog) {
        if (v > 24) return true;
    }
    return std::abs(int(p.lx)) > 7500 || std::abs(int(p.ly)) > 7500 ||
           std::abs(int(p.rx)) > 7500 || std::abs(int(p.ry)) > 7500;
}

void ApplyProvisionalDesktop(input::Pad& p) {
    const auto ctx = mouse_camera::CurrentContext();
    static auto prev_ctx = mouse_camera::InputContext::Menu;
    static int map_zoom_frames = 0;
    static int map_zoom_dir = 0;
    static bool block_escape = false;
    static bool block_enter  = false;
    static bool block_space  = false;
    static bool block_lmb    = false;
    static bool block_rmb    = false;
    static bool prev_map_drag = false;

    const bool lmb_held = input::ControlActive(-SDL_BUTTON_LEFT, false);
    const bool rmb_held = input::ControlActive(-SDL_BUTTON_RIGHT, false);
    // Keep relative mouse capture enabled across Gameplay, Scanner AND the full Map context.
    // Toggling SetRelativeMouseRequested on LMB/RMB press triggers ResetState() in DesktopTick(),
    // which immediately clears the held mouse buttons and kills dragging.
    const bool want_capture =
        (ctx == mouse_camera::InputContext::Gameplay ||
         ctx == mouse_camera::InputContext::Scanner ||
         ctx == mouse_camera::InputContext::Map);
    input::SetRelativeMouseRequested(want_capture);

    const bool secondary = HasSecondaryDown();
    const bool any_bound = HasAnyKbmBindingDown();
    const bool move_down = HasMoveDown();
    const int slow_bind = kbm_bindings::Get(kbm_bindings::Action::WalkSlow);
    const bool slow_walk = slow_bind != 0 && input::ControlActive(slow_bind, false);

    float dx = 0.0f, dy = 0.0f;
    const bool mouse_captured = input::ConsumeMouseDelta(dx, dy);
    const bool mouse_moved = want_capture && mouse_captured && (dx != 0.0f || dy != 0.0f);
    const float wheel = input::ConsumeMouseWheel();

    if (ctx != prev_ctx) {
        // Discard stale deltas / combat accumulator and suppress held transition keys/buttons until released.
        mouse_camera::ClearPending();
        mouse_camera::ClearTargetSwitch();
        map_zoom_frames = 0;
        block_escape = input::ControlActive(SDL_SCANCODE_ESCAPE, false);
        block_enter  = input::ControlActive(SDL_SCANCODE_RETURN, false);
        block_space  = input::ControlActive(SDL_SCANCODE_SPACE, false);
        block_lmb    = lmb_held;
        block_rmb    = rmb_held;
        prev_map_drag = false;
        prev_ctx = ctx;
    }
    const bool map_drag = (ctx == mouse_camera::InputContext::Map) && (lmb_held || rmb_held);
    prev_map_drag = map_drag;
    if (!input::ControlActive(SDL_SCANCODE_ESCAPE, false)) block_escape = false;
    if (!input::ControlActive(SDL_SCANCODE_RETURN, false)) block_enter  = false;
    if (!input::ControlActive(SDL_SCANCODE_SPACE, false))  block_space  = false;
    if (!lmb_held) block_lmb = false;
    if (!rmb_held) block_rmb = false;

    const bool any_kbm = secondary || any_bound || move_down || slow_walk || lmb_held || rmb_held || mouse_moved || (wheel != 0.0f);
    if (any_kbm) {
        mouse_camera::SetUsingKeyboardMouse(true);
    } else if (HasPhysicalPadActivity(p)) {
        mouse_camera::SetUsingKeyboardMouse(false);
        return;
    }

    if (!mouse_camera::UsingKeyboardMouse()) return;

    // Phase 6.4 contextual menu & map overrides (never applied to Code Breaker / Scanner).
    if (ctx == mouse_camera::InputContext::Menu ||
        ctx == mouse_camera::InputContext::PauseRoot ||
        ctx == mouse_camera::InputContext::Map) {
        const bool is_map        = (ctx == mouse_camera::InputContext::Map);
        const bool is_pause_root = (ctx == mouse_camera::InputContext::PauseRoot);
        const bool esc_down      = !block_escape && input::ControlActive(SDL_SCANCODE_ESCAPE, false);
        const bool enter_down    = !block_enter && input::ControlActive(SDL_SCANCODE_RETURN, false);
        // Mouse buttons never trigger A, B, Y, RT, or other controller button actions in menus or Map.
        const bool confirm   = !block_space && input::ControlActive(SDL_SCANCODE_SPACE, false);
        const bool prev_tab  = input::ControlActive(SDL_SCANCODE_Q, false);
        const bool next_tab  = input::ControlActive(SDL_SCANCODE_E, false);

        // Escape at root Pause menu triggers original immediate resume (Start, never B+Start).
        // Escape in submenus/other menus is the ONLY keyboard/mouse equivalent of B (Back/Cancel).
        // Backspace, X, MMB, and Escape->Y are explicitly cleared inside menus.
        const bool send_start = enter_down || (is_pause_root && esc_down);
        const bool send_b     = (!is_pause_root && esc_down);
        p.buttons &= uint16_t(~0x0010u);
        if (send_start) p.buttons |= 0x0010u;
        p.analog[0] = confirm  ? 255 : 0; // A: Confirm (Space only)
        p.analog[1] = send_b   ? 255 : 0; // B: Back / Cancel (Escape only; clears X/MMB)
        p.analog[3] = 0;                  // Y: cleared (no Escape->Y override)
        p.analog[6] = prev_tab ? 255 : 0; // LT: Previous Tab (Q, 0x59EF9)
        p.analog[7] = next_tab ? 255 : 0; // RT: Next Tab (E only, 0x59EE1)

        // D-Pad navigation in menus; Arrow keys + analog stick emulation on the full Map.
        if (is_map) {
            const int rx = int(input::ControlActive(SDL_SCANCODE_RIGHT, false)) -
                           int(input::ControlActive(SDL_SCANCODE_LEFT, false));
            const int ry = int(input::ControlActive(SDL_SCANCODE_UP, false)) -
                           int(input::ControlActive(SDL_SCANCODE_DOWN, false));
            p.rx = int16_t(rx * 32767);
            p.ry = int16_t(ry * 32767);

            // Preserve WASD navigation/panning using exact deadzone compensation.
            int16_t lx = 0, ly = 0;
            mouse_camera::ComputeKeyboardMove(
                input::ControlActive(SDL_SCANCODE_W, false),
                input::ControlActive(SDL_SCANCODE_S, false),
                input::ControlActive(SDL_SCANCODE_A, false),
                input::ControlActive(SDL_SCANCODE_D, false),
                false, lx, ly);
            p.lx = lx;
            p.ly = ly;

            // Map-only mouse drag -> analog stick emulation (past guest's 40% per-axis deadzone).
            // Stationary mouse or no button held produces zero mouse-generated axis output.
            auto mapAxis = [](float delta, float gain) -> int16_t {
                if (delta == 0.0f) return 0;
                const float sign = delta > 0.0f ? 1.0f : -1.0f;
                const float mag = std::min(32767.0f, 13500.0f + std::fabs(delta) * gain);
                return int16_t(std::lround(sign * mag));
            };
            if (mouse_moved) {
                if (lmb_held && !rmb_held) {
                    // Horizontal mouse-generated LMB pan inverted; vertical unchanged.
                    if (dx != 0.0f) p.lx = mapAxis(dx, 1400.0f);
                    if (dy != 0.0f) p.ly = mapAxis(-dy, 1400.0f);
                } else if (rmb_held) {
                    if (dx != 0.0f) p.rx = mapAxis(dx, 1400.0f);
                    if (dy != 0.0f) p.ry = mapAxis(-dy, 1400.0f);
                }
                static const bool trace = std::getenv("XBE_MOUSE_TRACE") != nullptr;
                if (trace && (lmb_held || rmb_held)) {
                    LOGR("map drag: lmb=%d rmb=%d dx=%.1f dy=%.1f -> lx=%d ly=%d rx=%d ry=%d",
                         int(lmb_held), int(rmb_held), dx, dy, p.lx, p.ly, p.rx, p.ry);
                }
            }

            if (wheel != 0.0f) {
                map_zoom_dir = wheel > 0.0f ? 1 : -1;
                map_zoom_frames = 2;
            }
            if (map_zoom_frames > 0) {
                if (map_zoom_dir > 0) p.analog[5] = 255; // White: Zoom In (0x37)
                else                  p.analog[4] = 255; // Black: Zoom Out (0x38)
                --map_zoom_frames;
            }
            return;
        } else {
            if (input::ControlActive(SDL_SCANCODE_UP, false))    p.buttons |= 0x01;
            if (input::ControlActive(SDL_SCANCODE_DOWN, false))  p.buttons |= 0x02;
            if (input::ControlActive(SDL_SCANCODE_LEFT, false))  p.buttons |= 0x04;
            if (input::ControlActive(SDL_SCANCODE_RIGHT, false)) p.buttons |= 0x08;
        }

        // Preserve WASD navigation/panning using exact deadzone compensation.
        int16_t lx = 0, ly = 0;
        mouse_camera::ComputeKeyboardMove(
            input::ControlActive(SDL_SCANCODE_W, false),
            input::ControlActive(SDL_SCANCODE_S, false),
            input::ControlActive(SDL_SCANCODE_A, false),
            input::ControlActive(SDL_SCANCODE_D, false),
            false, lx, ly);
        p.lx = lx;
        p.ly = ly;
        return;
    }

    // Gameplay / Code Breaker / Scanner: respect remapped bindings + approved secondary defaults.
    if (block_escape) p.buttons &= uint16_t(~0x0010u); // Avoid held Esc re-opening Pause
    if (block_space && kbm_bindings::Get(kbm_bindings::Action::ActionX) == SDL_SCANCODE_SPACE)
        p.analog[2] = 0; // Avoid held Space triggering Evade on exit
    if (block_lmb && !IsBindingAssigned(-SDL_BUTTON_LEFT))
        p.analog[0] = 0; // Avoid held LMB firing after closing Map
    if (block_rmb && kbm_bindings::Get(kbm_bindings::Action::ActionRT) == -SDL_BUTTON_RIGHT)
        p.analog[7] = 0; // Avoid held RMB aiming after closing Map
    if (!block_lmb && lmb_held && !IsBindingAssigned(-SDL_BUTTON_LEFT))
        p.analog[0] = 255; // Default secondary A (only if LMB isn't remapped elsewhere)
    if (input::ControlActive(-SDL_BUTTON_MIDDLE, false) && !IsBindingAssigned(-SDL_BUTTON_MIDDLE))
        p.analog[1] = 255; // Default secondary B (only if MMB isn't remapped elsewhere)
    if (input::ControlActive(SDL_SCANCODE_UP, false))    p.buttons |= 0x01; // D-Pad Up
    if (input::ControlActive(SDL_SCANCODE_DOWN, false))  p.buttons |= 0x02; // D-Pad Down
    if (input::ControlActive(SDL_SCANCODE_LEFT, false))  p.buttons |= 0x04; // D-Pad Left
    if (input::ControlActive(SDL_SCANCODE_RIGHT, false)) p.buttons |= 0x08; // D-Pad Right

    // Keyboard movement: normalize diagonals first, apply 0.33f when Walk Slowly is held,
    // and invert the guest's 40% per-axis deadzone exclusively for keyboard movement.
    int16_t lx = 0, ly = 0;
    mouse_camera::ComputeKeyboardMove(
        input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveFwd), false),
        input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveBack), false),
        input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveLeft), false),
        input::ControlActive(kbm_bindings::Get(kbm_bindings::Action::MoveRight), false),
        slow_walk, lx, ly);
    p.lx = lx;
    p.ly = ly;

    // Clear combat target accumulator when ready/aim input is released so normal camera resumes cleanly.
    const int rt_bind = kbm_bindings::Get(kbm_bindings::Action::ActionRT);
    const bool rt_held = rt_bind != 0 ? input::ControlActive(rt_bind, false) : rmb_held;
    if (!rt_held) {
        mouse_camera::ClearTargetSwitch();
    }

    // Native relative mouse look: NEVER write mouse motion into p.rx / p.ry.
    // Accumulate deltas for direct consumption by the camera / combat target hooks.
    if (mouse_moved) {
        mouse_camera::AccumulateDelta(dx, dy);
    }
}
} // namespace

void Initialize() {
    auto& cap = app::Get().fps_cap;
    if (std::find(caps.begin(), caps.end(), cap) == caps.end()) cap = 60;
    mouse_camera::GetSettings().Clamp();
    controller_settings::GetSettings().Clamp();
    ApplyKbmBindingsImpl();
    input::SetRelativeMouseRequested(true);
}

void FilterPad(int port, input::Pad& p) {
    if (port < 0 || port >= 4) return;
    // Record raw physical button states before remapping/capture gating so native binding capture works.
    if (port == 0) controller_settings::RecordRawPad(port, p);
    if (native_options::IsCapturing()) {
        if (port == 0) input::SetRelativeMouseRequested(false);
        p = {.connected = p.connected};
        return;
    }
    if (port == 0) {
        ApplyProvisionalDesktop(p);
        if (!mouse_camera::UsingKeyboardMouse()) {
            controller_settings::ProcessButtonBindings(p);
        }
    }
}

void Draw(double fps) {
    CheckDisplay();
    if (!fpsCounter) return;
    using namespace ImGui;
    const auto& io = GetIO();
    const auto size = io.DisplaySize;
    if (size.x <= 0 || size.y <= 0) return;
    const float scale = std::min({size.x / 520.f, size.y / 520.f, 0.55f + size.y / 2880.f});
    auto* draw = GetForegroundDrawList();
    constexpr auto light = IM_COL32(234, 237, 240, 255);
    char label[32];
    std::snprintf(label, sizeof(label), "%.1f FPS", fps);
    draw->AddRectFilled({size.x - 90 * scale, 8 * scale}, {size.x - 8 * scale, 30 * scale},
                        IM_COL32(0, 0, 0, 160));
    draw->AddText(GetFont(), 13 * scale, {size.x - 83 * scale, 12 * scale}, light, label);
}
bool IsDisplayApplyPending() {
    return pending.has_value() || app::LastDisplayApply() == app::DisplayApplyResult::Pending;
}

bool DisplayApplyFailedRecently() {
    return NowSeconds() < failedUntil;
}

void PollDisplayApply() {
    CheckDisplay();
}

bool AdjustDisplayField(DisplayField field, int direction) {
    CheckDisplay();
    return AdjustDisplayFieldImpl(field, direction);
}

void ResetDisplayOnlyDefaults() {
    CheckDisplay();
    if (IsDisplayApplyPending()) return;
    auto& s = app::Get();
    pending = DisplayRequest{s, fpsCounter};
    s.display_mode = Mode::Borderless;
    s.width = s.height = 0;
    s.fps_cap = 60;
    s.vsync = true;
    fpsCounter = false;
    s.aspect_ratio = "auto";
    s.ultrawide = true;
    app::ApplyDisplay();
}

void ResetGraphicsDefaults() {
    auto& s = app::Get();
    s.render_percent = 100;
    s.smaa = false;
    s.aniso = 0;
    s.sharpening_percent = 0;
    app::Save();
}

bool AdjustInputField(InputField field, int direction) {
    return AdjustInputFieldImpl(field, direction);
}

void ResetMouseDefaults() {
    ResetMouseDefaultsImpl();
}

void ResetControllerDefaults() {
    ResetControllerDefaultsImpl();
}

void ApplyKbmBindings() {
    ApplyKbmBindingsImpl();
}
} // namespace display_menu
