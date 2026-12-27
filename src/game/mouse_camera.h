#pragma once

#include <cstdint>

namespace mouse_camera {

// Persistent PC mouse camera settings, independent of the UI layer.
// Future native in-game menus can bind directly to this struct.
struct Settings {
    float sens_x = 1.0f;
    float sens_y = 1.0f;
    bool invert_x = false;
    bool invert_y = false;

    void Clamp();
    void ResetDefaults();
};

Settings& GetSettings();
void LoadSettings(const void* toml_table);
void SaveSettings(void* toml_table);

// Keyboard/mouse vs physical controller ownership.
bool UsingKeyboardMouse();
void SetUsingKeyboardMouse(bool active);

// Raw relative mouse delta accumulation and single-consumption per camera update.
void AccumulateDelta(float dx, float dy);
void ClearPending();
bool ConsumeCameraLook(float& yaw_rad, float& pitch_rad, float& raw_dx, float& raw_dy);

// Discrete context tracking for Phase 6.4 menu input overrides (timestamp-based, auto-expires).
enum class InputContext : uint8_t {
    Gameplay,
    Menu,
    PauseRoot,
    Map,
    CodeBreaker,
    Scanner,
};
void NoteWorldTick(bool in_world);
void NoteMenuTick();
void NotePauseRootTick();
void NoteMapTick();
void NoteCodeBreakerTick();
void NoteScannerTick();
InputContext CurrentContext();

// Combat targeting & free-aim mouse routing (0xD9B56 / 0xD9B7A / 0xD9C28).
void ClearTargetSwitch();
void LeaveTargetSwitch();
bool IsCombatTargetingActive();
// Consumes pending horizontal mouse delta for free aiming when no valid target is locked.
// Leaves vertical delta untouched and immediately exits target-switching mode.
bool ConsumeAimFreeLookYaw(float& yaw_rad, float& raw_dx);
// Consumes pending horizontal mouse delta, accumulates toward threshold with frame-rate-
// independent cooldown, and returns +1 (right/next), -1 (left/previous), or 0 (hold/release).
// Sets out_entered=true on the first call after entering locked target switching.
int ConsumeTargetSwitchStep(float& out_accum, bool& out_entered);
// Keeps locked-target routing active (preserving cooldown) and discards horizontal delta
// while a valid target is locked but the character is in a transient non-switching state.
void ConsumeTargetSwitchHold();

// Exact compensation for the guest's 40% per-axis thumbstick deadzone (0x32C4D)
// exclusively for keyboard-generated WASD movement.
// Normalizes diagonals first, applies modifier (1.0f normal, 0.33f slow walk),
// then inverts out = (|raw/32767.5| - 0.40) / 0.60.
void ComputeKeyboardMove(bool fwd, bool back, bool left, bool right, bool slow_walk,
                         int16_t& out_lx, int16_t& out_ly);

}  // namespace mouse_camera
