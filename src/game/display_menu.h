#pragma once

#include <cstdint>

namespace input {
struct Pad;
}

namespace display_menu {
enum class DisplayField : uint8_t {
    DisplayMode,
    AspectRatio,
    Resolution,
    FrameRateLimit,
    VSync,
    FpsCounter,
    RenderScale,
    Smaa,
    AnisotropicFiltering,
    CasSharpening,
};

enum class InputField : uint8_t {
    MouseSensX,
    MouseSensY,
    MouseInvertX,
    MouseInvertY,
    CtrlLeftDeadzone,
    CtrlRightDeadzone,
    CtrlSensX,
    CtrlSensY,
    CtrlInvertX,
    CtrlInvertY,
    CtrlVibration,
    CtrlButtonIcons,
};

extern bool fpsCounter;
void Initialize();
void Draw(double fps);
void FilterPad(int port, input::Pad& pad);

// Shared Display, Graphics & Input helpers used by native_options and runtime hooks.
bool IsDisplayApplyPending();
bool DisplayApplyFailedRecently();
void PollDisplayApply();
bool AdjustDisplayField(DisplayField field, int direction);
void ResetDisplayOnlyDefaults();
void ResetGraphicsDefaults();
bool AdjustInputField(InputField field, int direction);
void ResetMouseDefaults();
void ResetControllerDefaults();
void ApplyKbmBindings();
} // namespace display_menu
