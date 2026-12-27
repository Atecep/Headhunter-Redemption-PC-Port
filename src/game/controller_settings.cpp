#include "controller_settings.h"

#include "core/input.h"
#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace controller_settings {
namespace {

struct SlotMeta {
    const char* key;
    const char* xbox_name;
    const char* ps_name;
    const char* action_label;
    const char* ps_action_label;
};

// Matches input::Pad layout: 8 digital buttons (0..7) + 8 analog buttons (8..15).
constexpr std::array<SlotMeta, kButtonSlotCount> kSlots = {{
    {"dpad_up",    "D-Pad Up",    "D-Pad Up",    "Map (D-Pad Up)",           "Map (D-Pad Up)"},
    {"dpad_down",  "D-Pad Down",  "D-Pad Down",  "Objectives (D-Pad Down)",    "Objectives (D-Pad Down)"},
    {"dpad_left",  "D-Pad Left",  "D-Pad Left",  "Equipment (D-Pad Left)",     "Equipment (D-Pad Left)"},
    {"dpad_right", "D-Pad Right", "D-Pad Right", "Code Breaker (D-Pad Right)", "Code Breaker (D-Pad Right)"},
    {"start",      "Start",       "Options",     "Pause (Start)",              "Pause (Options)"},
    {"back",       "Back",        "Share",       "Secondary (Back)",           "Secondary (Share)"},
    {"l3",         "L3",          "L3",          "Left Stick Click (L3)",      "Left Stick Click (L3)"},
    {"r3",         "R3",          "R3",          "Enhanced Vision (R3)",       "Enhanced Vision (R3)"},
    {"a",          "A",           "Cross",       "Action / Fire (A)",          "Action / Fire"},
    {"b",          "B",           "Circle",      "Melee / Throw / Back (B)",   "Melee / Throw / Back"},
    {"x",          "X",           "Square",      "Evade / Roll (X)",           "Evade / Roll"},
    {"y",          "Y",           "Triangle",    "Cancel (Y)",                 "Cancel"},
    {"black",      "RB (Black)",  "R1",          "Swap Weapon (Black)",        "Swap Weapon"},
    {"white",      "LB (White)",  "L1",          "IRIS Scanner (White)",       "IRIS Scanner"},
    {"lt",         "LT",          "L2",          "Crouch / Stealth (LT)",      "Crouch / Stealth"},
    {"rt",         "RT",          "R2",          "Ready / Aim (RT)",           "Ready / Aim"},
}};

using Profile = std::array<int, kButtonSlotCount>;

constexpr Profile DefaultProfile() {
    Profile p{};
    for (int i = 0; i < kButtonSlotCount; ++i) p[size_t(i)] = i;
    return p;
}

Settings g_settings{};
std::mutex g_bind_lock;
Profile g_bindings = DefaultProfile();

std::mutex g_raw_lock;
std::array<bool, kButtonSlotCount> g_prev_down{};
std::array<bool, kButtonSlotCount> g_curr_down{};
bool g_capture_armed = false;

uint8_t ReadSlotValue(const input::Pad& pad, int slot) {
    if (slot < 8) return (pad.buttons & uint16_t(1u << slot)) ? 255 : 0;
    return pad.analog[slot - 8];
}

int FindSlotByKey(std::string_view key) {
    for (int i = 0; i < kButtonSlotCount; ++i) {
        if (kSlots[size_t(i)].key == key) return i;
    }
    return -1;
}

}  // namespace

void Settings::Clamp() {
    left_deadzone  = std::clamp(left_deadzone, 0, 40);
    right_deadzone = std::clamp(right_deadzone, 0, 40);
    sens_x = std::clamp(sens_x, 0.1f, 5.0f);
    sens_y = std::clamp(sens_y, 0.1f, 5.0f);
    if (button_icons != ButtonIconStyle::PlayStation) {
        button_icons = ButtonIconStyle::Xbox;
    }
}

void Settings::ResetDefaults() {
    *this = Settings{};
}

Settings& GetSettings() {
    return g_settings;
}

bool UsePlayStationIcons() {
    return g_settings.button_icons == ButtonIconStyle::PlayStation;
}

void LoadSettings(const void* toml_table) {
    g_settings.ResetDefaults();
    Profile loaded = DefaultProfile();
    if (toml_table) {
        const auto& root = *static_cast<const toml::table*>(toml_table);
        if (const auto* c = root["controller"].as_table()) {
            if (auto v = (*c)["left_deadzone"].value<int64_t>())  g_settings.left_deadzone = int(*v);
            if (auto v = (*c)["right_deadzone"].value<int64_t>()) g_settings.right_deadzone = int(*v);
            if (auto v = (*c)["sens_x"].value<double>())          g_settings.sens_x = float(*v);
            if (auto v = (*c)["sens_y"].value<double>())          g_settings.sens_y = float(*v);
            if (auto v = (*c)["invert_x"].value<bool>())          g_settings.invert_x = *v;
            if (auto v = (*c)["invert_y"].value<bool>())          g_settings.invert_y = *v;
            if (auto v = (*c)["vibration"].value<bool>())         g_settings.vibration = *v;
            if (auto v = (*c)["button_icons"].value<std::string_view>()) {
                g_settings.button_icons = (*v == "playstation")
                    ? ButtonIconStyle::PlayStation
                    : ButtonIconStyle::Xbox;
            }
        }
        if (const auto* cb = root["controller_bindings"].as_table()) {
            Profile candidate = DefaultProfile();
            std::array<bool, kButtonSlotCount> used{};
            bool valid = true;
            for (int i = 0; i < kButtonSlotCount; ++i) {
                if (const auto name = (*cb)[kSlots[size_t(i)].key].value_exact<std::string_view>()) {
                    const int phys = FindSlotByKey(*name);
                    if (phys < 0) { valid = false; break; }
                    candidate[size_t(i)] = phys;
                }
                if (used[size_t(candidate[size_t(i)])]) { valid = false; break; }
                used[size_t(candidate[size_t(i)])] = true;
            }
            if (valid) loaded = candidate;
        }
    }
    g_settings.Clamp();
    std::lock_guard lock(g_bind_lock);
    g_bindings = loaded;
}

void SaveSettings(void* toml_table) {
    if (!toml_table) return;
    g_settings.Clamp();
    auto& root = *static_cast<toml::table*>(toml_table);
    toml::table c;
    c.insert_or_assign("left_deadzone",  int64_t(g_settings.left_deadzone));
    c.insert_or_assign("right_deadzone", int64_t(g_settings.right_deadzone));
    c.insert_or_assign("sens_x",         double(g_settings.sens_x));
    c.insert_or_assign("sens_y",         double(g_settings.sens_y));
    c.insert_or_assign("invert_x",       g_settings.invert_x);
    c.insert_or_assign("invert_y",       g_settings.invert_y);
    c.insert_or_assign("vibration",      g_settings.vibration);
    c.insert_or_assign("button_icons",   g_settings.button_icons == ButtonIconStyle::PlayStation ? "playstation" : "xbox");
    root.insert_or_assign("controller", std::move(c));

    Profile snap;
    {
        std::lock_guard lock(g_bind_lock);
        snap = g_bindings;
    }
    toml::table cb;
    for (int i = 0; i < kButtonSlotCount; ++i) {
        cb.insert_or_assign(kSlots[size_t(i)].key, kSlots[size_t(snap[size_t(i)])].key);
    }
    root.insert_or_assign("controller_bindings", std::move(cb));
}

void ApplyRadialDeadzone(int16_t raw_x, int16_t raw_y, int deadzone_percent,
                         float& out_x, float& out_y) {
    const float x = float(raw_x) / 32767.0f;
    const float y = float(raw_y) / 32767.0f;
    const float length = std::hypot(x, y);
    const float dz = std::clamp(float(deadzone_percent) * 0.01f, 0.0f, 0.40f);
    if (length <= dz || length <= 0.0f) {
        out_x = 0.0f;
        out_y = 0.0f;
        return;
    }
    const float clamped = std::min(length, 1.0f);
    const float radius = (clamped - dz) / (1.0f - dz);
    const float gain = radius / length;
    out_x = x * gain;
    out_y = y * gain;
}

void FilterRumble(int, uint16_t& left, uint16_t& right) {
    if (!g_settings.vibration) {
        left = 0;
        right = 0;
    }
}

int ButtonBinding(int logical_slot) {
    if (logical_slot < 0 || logical_slot >= kButtonSlotCount) return -1;
    std::lock_guard lock(g_bind_lock);
    return g_bindings[size_t(logical_slot)];
}

int SetButtonBinding(int logical_slot, int physical_slot) {
    if (logical_slot < 0 || logical_slot >= kButtonSlotCount ||
        physical_slot < 0 || physical_slot >= kButtonSlotCount) {
        return -1;
    }
    std::lock_guard lock(g_bind_lock);
    const int old = g_bindings[size_t(logical_slot)];
    if (old == physical_slot) return -1;

    int owner = -1;
    for (int i = 0; i < kButtonSlotCount; ++i) {
        if (i != logical_slot && g_bindings[size_t(i)] == physical_slot) {
            owner = i;
            g_bindings[size_t(i)] = old; // clean swap on conflict
            break;
        }
    }
    g_bindings[size_t(logical_slot)] = physical_slot;
    return owner;
}

void ResetButtonBinding(int logical_slot) {
    SetButtonBinding(logical_slot, logical_slot);
}

void ResetAllButtonBindings() {
    std::lock_guard lock(g_bind_lock);
    g_bindings = DefaultProfile();
}

bool IsButtonBindingDefault(int logical_slot) {
    return ButtonBinding(logical_slot) == logical_slot;
}

const char* LogicalActionLabel(int logical_slot) {
    return LogicalActionLabel(logical_slot, false);
}

const char* LogicalActionLabel(int logical_slot, bool playstation) {
    if (logical_slot < 0 || logical_slot >= kButtonSlotCount) return "";
    return playstation ? kSlots[size_t(logical_slot)].ps_action_label : kSlots[size_t(logical_slot)].action_label;
}

const char* PhysicalButtonName(int physical_slot, bool playstation) {
    if (physical_slot < 0 || physical_slot >= kButtonSlotCount) return "?";
    return playstation ? kSlots[size_t(physical_slot)].ps_name : kSlots[size_t(physical_slot)].xbox_name;
}

const char* EffectiveButtonName(int logical_slot, bool playstation) {
    return PhysicalButtonName(ButtonBinding(logical_slot), playstation);
}

std::string_view PhysicalButtonKey(int physical_slot) {
    return (physical_slot >= 0 && physical_slot < kButtonSlotCount) ? kSlots[size_t(physical_slot)].key : "";
}

void ProcessButtonBindings(input::Pad& pad) {
    if (!pad.connected) return;
    Profile snap;
    {
        std::lock_guard lock(g_bind_lock);
        snap = g_bindings;
    }
    if (snap == DefaultProfile()) return;

    const input::Pad physical = pad;
    pad.buttons &= 0xFF00u;
    for (int i = 0; i < kButtonSlotCount; ++i) {
        const uint8_t value = ReadSlotValue(physical, snap[size_t(i)]);
        if (i < 8) {
            if (value > 24) pad.buttons |= uint16_t(1u << i);
        } else if (i < 14) {
            pad.analog[i - 8] = value > 24 ? 255 : 0;
        } else {
            // Preserve analog trigger pressure values (LT/RT).
            pad.analog[i - 8] = value;
        }
    }
}

void RecordRawPad(int port, const input::Pad& pad) {
    if (port != 0) return;
    std::lock_guard lock(g_raw_lock);
    for (int i = 0; i < kButtonSlotCount; ++i) {
        g_curr_down[size_t(i)] = pad.connected && ReadSlotValue(pad, i) > 64;
    }
}

void BeginButtonCapture() {
    std::lock_guard lock(g_raw_lock);
    g_prev_down = g_curr_down;
    g_capture_armed = true;
}

int PollPhysicalButton() {
    std::lock_guard lock(g_raw_lock);
    if (!g_capture_armed) return -1;
    for (int i = 0; i < kButtonSlotCount; ++i) {
        const bool now = g_curr_down[size_t(i)];
        const bool was = g_prev_down[size_t(i)];
        if (now && !was) {
            g_prev_down = g_curr_down;
            g_capture_armed = false;
            return i;
        }
    }
    g_prev_down = g_curr_down;
    return -1;
}

bool IsRawButtonDown(int physical_slot) {
    if (physical_slot < 0 || physical_slot >= kButtonSlotCount) return false;
    std::lock_guard lock(g_raw_lock);
    return g_curr_down[size_t(physical_slot)];
}

bool AnyRawButtonDown() {
    std::lock_guard lock(g_raw_lock);
    for (bool down : g_curr_down) {
        if (down) return true;
    }
    return false;
}

}  // namespace controller_settings