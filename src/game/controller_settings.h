#pragma once

#include <cstdint>
#include <string_view>

namespace input {
struct Pad;
}

namespace controller_settings {

enum class ButtonIconStyle : uint8_t {
    Xbox = 0,
    PlayStation = 1,
};

// Persistent controller settings, independent of mouse settings and UI layer.
struct Settings {
    int left_deadzone = 15;   // 0..40% radial deadzone
    int right_deadzone = 15;  // 0..40% radial deadzone
    float sens_x = 1.0f;      // 10..500% camera yaw sensitivity
    float sens_y = 1.0f;      // 10..500% camera pitch sensitivity
    bool invert_x = false;
    bool invert_y = false;
    bool vibration = true;
    ButtonIconStyle button_icons = ButtonIconStyle::Xbox;  // cosmetic only; no Auto mode

    void Clamp();
    void ResetDefaults();
};

Settings& GetSettings();
bool UsePlayStationIcons();
void LoadSettings(const void* toml_table);
void SaveSettings(void* toml_table);

// Smooth radial deadzone mapping raw int16_t thumbstick pair to [-1, 1].
// Replaces the guest's 40% per-axis deadzone without applying deadzones twice.
void ApplyRadialDeadzone(int16_t raw_x, int16_t raw_y, int deadzone_percent,
                         float& out_x, float& out_y);

// app::GameInfo::rumble filter.
void FilterRumble(int port, uint16_t& left, uint16_t& right);

// Full 16-slot digital button remapping (8 digital bits + 8 analog buttons).
// Analog trigger pressure values (LT/RT) and analog sticks are preserved.
constexpr int kButtonSlotCount = 16;

int ButtonBinding(int logical_slot);          // returns physical slot index 0..15
int SetButtonBinding(int logical_slot, int physical_slot);  // swaps on conflict; returns previous owner or -1
void ResetButtonBinding(int logical_slot);
void ResetAllButtonBindings();
bool IsButtonBindingDefault(int logical_slot);

const char* LogicalActionLabel(int logical_slot);
const char* LogicalActionLabel(int logical_slot, bool playstation);
const char* PhysicalButtonName(int physical_slot, bool playstation = false);
// Phase 6.6 prompt lookup API: effective physical button name for a logical Xbox button.
const char* EffectiveButtonName(int logical_slot, bool playstation = false);
std::string_view PhysicalButtonKey(int physical_slot);

// Applies remapped bindings to a physical controller sample.
void ProcessButtonBindings(input::Pad& pad);

// Live physical button capture helper for native binding UI.
void RecordRawPad(int port, const input::Pad& pad);
void BeginButtonCapture();
int PollPhysicalButton();  // returns physical slot 0..15 on new press, else -1
bool IsRawButtonDown(int physical_slot);
bool AnyRawButtonDown();

}  // namespace controller_settings
