#pragma once

#include <cstdint>
#include <string_view>

namespace input {
struct DesktopBindings;
}

namespace kbm_bindings {

// Gameplay keyboard/mouse binding slots (independent of contextual menu overrides).
// Kept flat and self-contained for both Phase 6.5 remapping and Phase 6.6 prompt lookups.
enum class Action : uint8_t {
    MoveFwd,
    MoveBack,
    MoveLeft,
    MoveRight,
    WalkSlow,
    ActionA,        // Xbox A (primary: E; secondary default: LMB)
    ActionB,        // Xbox B (primary: X; secondary default: MMB)
    ActionX,        // Xbox X (Evade: Space)
    ActionY,        // Xbox Y (Cancel: Q)
    ActionBlack,    // Xbox Black (Swap Weapon: R)
    ActionWhite,    // Xbox White (IRIS Scanner: F)
    ActionLT,       // Xbox LT (Crouch / Stealth: Left Ctrl)
    ActionRT,       // Xbox RT (Aim / Ready Weapon: RMB)
    ActionR3,       // Xbox R3 (Enhanced Vision Mode: V)
    DpadUp,         // Map (M)
    DpadDown,       // Objectives (J)
    DpadLeft,       // Equipment (Tab)
    DpadRight,      // Code Breaker (B)
    ActionStart,    // Pause (Escape)
    ActionBack,     // Back (Backspace)
    Count
};

constexpr int kCount = int(Action::Count);

// Binding value convention (matches XBER-Cross core/desktop_input.h):
//   > 0 : SDL_Scancode
//   < 0 : -SDL_BUTTON_* (mouse button)
//   = 0 : unbound
int DefaultBinding(Action action);
int Get(Action action);
int Set(Action action, int binding);  // swaps on conflict; returns previous owner index or -1
void Reset(Action action);
void ResetAll();
bool IsDefault(Action action);

// Metadata & Phase 6.6 prompt lookup API.
const char* ActionKey(Action action);
const char* ActionLabel(Action action);
const char* BindingLabel(int binding);
const char* ActionBindingLabel(Action action);

// Builds XBER-Cross DesktopBindings from the active primary binding table.
input::DesktopBindings ToDesktopBindings();

// TOML persistence under [keyboard_bindings] in userdata/settings.toml.
void Load(const void* toml_table);
void Save(void* toml_table);

// Validation helper for binding capture (allows standard keys including F1 + LMB/RMB/MMB/M4/M5).
bool IsBindable(int binding);

}  // namespace kbm_bindings
