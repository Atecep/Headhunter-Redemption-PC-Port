#include "native_options.h"

#include "app/app.h"
#include "controller_settings.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "display_menu.h"
#include "kbm_bindings.h"
#include "mouse_camera.h"
#include "native_options_loc.h"
#include "prompt_icons.h"

#include <SDL3/SDL.h>
#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Guest functions reused directly (verified in Phase 8.1 audit).
X86_EXTERN_FUNC(sub_000110D0);         // guest malloc (cdecl)
X86_EXTERN_FUNC(sub_00032620);         // Input::IsPressed (thiscall, ret 4)
X86_EXTERN_FUNC(sub_000326C0);         // Input::IsPressedRepeat (thiscall, ret 4)
X86_EXTERN_FUNC(sub_00035260);         // Font::GetColor (thiscall, ret 4)
X86_EXTERN_FUNC(sub_00035280);         // Font::GetLineHeight (thiscall, ret 4)
X86_EXTERN_FUNC(sub_00035D50);         // Font::DrawString (thiscall, ret 0x18, st0 width)
X86_EXTERN_FUNC(sub_00035ED0);         // Font::DrawBoxedString (thiscall, ret 0x20)
X86_EXTERN_FUNC(sub_00036E30);         // FontManager::GetMenuFonts (thiscall, ret 0x10)
X86_EXTERN_FUNC(sub_0003BE20);         // IrisPanel::SetTitle (thiscall, ret 8)
X86_EXTERN_FUNC(sub_0003BF80);         // IrisPanel::Open (thiscall, ret 4)
X86_EXTERN_FUNC(sub_0003C030);         // IrisPanel::Close (thiscall, ret 4)
X86_EXTERN_FUNC(sub_0003C0D0);         // IrisPanel::IsVisible (thiscall, ret)
X86_EXTERN_FUNC(sub_0003C0F0);         // IrisPanel::IsOpening (thiscall, ret)
X86_EXTERN_FUNC(sub_0003C100);         // IrisPanel::IsClosing (thiscall, ret)
X86_EXTERN_FUNC(sub_0003C200);         // IrisPanel::Update (thiscall, ret)
X86_EXTERN_FUNC(sub_0003C4F0);         // IrisPanel::Render (thiscall, ret 0x0C)
X86_EXTERN_FUNC(sub_0003CF80);         // DrawScaledRect (cdecl, 7 args)
X86_EXTERN_FUNC(sub_00068E20);         // UiSound::Play (thiscall, ret 4)
X86_EXTERN_FUNC(sub_00076DF0);         // Loc::Get (thiscall, ret 4)
X86_EXTERN_FUNC(sub_0005EE50);         // TitleMenu::AddActionItem (thiscall, ret 0x0C)
X86_EXTERN_FUNC(sub_0005F650);         // TitleMenu::SetSelected (thiscall, ret 4)
X86_EXTERN_FUNC(__imp__sub_0005EF80);  // original TitleMenu::Update
X86_EXTERN_FUNC(__imp__sub_0005F1D0);  // original TitleMenu::Open
X86_EXTERN_FUNC(__imp__sub_0005F200);  // original TitleMenu::Render

namespace native_options {
namespace {

using loc::Lang;
using loc::Str;

// Guest global addresses (verified in Phase 8.1 audit).
constexpr uint32_t kInputMgrPtr = 0x33BF54;
constexpr uint32_t kFontMgrPtr = 0x33C018;
constexpr uint32_t kGuestOptionsPtr = 0x3409A0;
constexpr uint32_t kUiSoundMgrPtr = 0x3515C4;
constexpr uint32_t kLocMgrPtr = 0x38B280;
constexpr uint32_t kDefaultWhitePtr = 0x328840;
constexpr uint32_t kRenderStateFnPtr = 0x3AF340;
constexpr uint32_t kScreenOffXPtr = 0x340958;
constexpr uint32_t kScreenOffYPtr = 0x340960;

// TitleMenu inline offsets (0x4C bytes).
constexpr uint32_t kTmPanel = 0x2C;
constexpr uint32_t kTmFontTitle = 0x40;
constexpr uint32_t kTmFontMain = 0x44;
constexpr uint32_t kTmFontHelp = 0x48;

// GSMenu tab-lock byte (blocks LT/RT tab cycling at 0x59EC6 when non-zero).
constexpr uint32_t kGsMenuTabLock = 0x56C;

// Logical action IDs used by TitleMenu::Update (0x5EF80).
constexpr uint32_t kActDpadLeft = 0x26;
constexpr uint32_t kActDpadRight = 0x27;
constexpr uint32_t kActDpadUp = 0x28;
constexpr uint32_t kActDpadDown = 0x29;
constexpr uint32_t kActConfirm = 0x2A;    // A / Space
constexpr uint32_t kActBack = 0x2B;       // B / Escape
constexpr uint32_t kActStickUp = 0x2D;
constexpr uint32_t kActStickDown = 0x2E;
constexpr uint32_t kActStickLeft = 0x2F;
constexpr uint32_t kActStickRight = 0x30;

// UI sound slots (table at 0x32AAFC).
constexpr uint32_t kSndSelect = 0;        // MENU_SELECT
constexpr uint32_t kSndMove = 1;          // MENU_MOVE
constexpr uint32_t kSndSlide = 2;         // IRIS_WINDOW_SLIDE

// Original TitleMenu return values.
constexpr uint32_t kResultMainMenuExitGame = 0x68;
constexpr uint32_t kResultExit = 0xFE;
constexpr uint32_t kResultBusy = 0xFF;
constexpr double kCtrlCaptureTimeoutSeconds = 5.0;

// Menu geometry (640x480 guest space inside IrisPanel 50,67,540,350).
constexpr int kPanelLeft = 64;
constexpr int kPanelRight = 576;
constexpr int kLabelX = 72;
constexpr int kValueX = 342;
constexpr int kValueRightX = 562;
constexpr int kBarLeft = 362;
constexpr int kBarRight = 498;
constexpr int kListTopY = 116;
constexpr int kRowPitch = 23;
constexpr int kVisibleRows = 10;
constexpr int kFooterLineY = 370;
constexpr int kFooterTextY = 378;
constexpr int kFooterTextBottomY = 394;

bool TraceEnabled() {
    static const bool on = std::getenv("HH_MENU_TRACE") != nullptr;
    return on;
}

// ---------------------------------------------------------------------------
// Guest call helpers & dedicated 16 KB guest string/scratch arena
// ---------------------------------------------------------------------------
constexpr uint32_t kArenaSize = 16384;
constexpr uint32_t kScratchBytes = 256; // reserved head for RwRGBA / out ptrs
uint32_t g_arena = 0;
uint32_t g_arena_used = kScratchBytes;

struct SavedRegs {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp;
    uint32_t top;
    uint32_t cf, zf, sf, of, pf;
    explicit SavedRegs(const X86Context& ctx)
        : eax(ctx.eax), ebx(ctx.ebx), ecx(ctx.ecx), edx(ctx.edx),
          esi(ctx.esi), edi(ctx.edi), ebp(ctx.ebp), esp(ctx.esp),
          top(ctx.top), cf(ctx.cf), zf(ctx.zf), sf(ctx.sf), of(ctx.of), pf(ctx.pf) {}
    void Restore(X86Context& ctx) const {
        ctx.eax = eax; ctx.ebx = ebx; ctx.ecx = ecx; ctx.edx = edx;
        ctx.esi = esi; ctx.edi = edi; ctx.ebp = ebp; ctx.esp = esp;
        ctx.top = top; ctx.cf = cf; ctx.zf = zf; ctx.sf = sf; ctx.of = of; ctx.pf = pf;
    }
};

bool EnsureArena(X86Context& ctx, uint8_t* base) {
    if (g_arena) return true;
    SavedRegs saved(ctx);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = kArenaSize;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_000110D0(ctx, base);
    g_arena = ctx.eax;
    saved.Restore(ctx);
    g_arena_used = kScratchBytes;
    if (TraceEnabled()) {
        LOGR("native_options: arena allocated at 0x%08X (%u bytes)", g_arena, kArenaSize);
    }
    return g_arena != 0;
}

void ResetFrameStrings() {
    g_arena_used = kScratchBytes;
}

// Persistent region inside scratch tail is not used for text; text lives in
// [g_arena + kScratchBytes, g_arena + kArenaSize) and stays valid for the whole draw pass.
uint32_t PushGuestString(X86Context& ctx, uint8_t* base, const char* text) {
    if (!text) text = "";
    if (!EnsureArena(ctx, base)) return 0;
    const uint32_t len = uint32_t(std::strlen(text) + 1);
    if (g_arena_used + len > kArenaSize) {
        if (TraceEnabled()) LOGW("native_options: string arena full, truncating");
        return 0;
    }
    const uint32_t addr = g_arena + g_arena_used;
    std::memcpy(base + addr, text, len);
    g_arena_used += (len + 3u) & ~3u;
    return addr;
}

// Scratch layout inside [g_arena, g_arena + kScratchBytes):
//   +0x00: RwRGBA color0
//   +0x04: RwRGBA color1 (zero)
//   +0x08: RwRGBA fontColor
//   +0x10..+0x4F: persistent title copy buffer (64 bytes)
uint32_t ScratchColor0() { return g_arena + 0x00; }
uint32_t ScratchColor1() { return g_arena + 0x04; }
uint32_t ScratchFontColor() { return g_arena + 0x08; }
uint32_t ScratchTitleBuf() { return g_arena + 0x10; }

bool GuestInputPressed(X86Context& ctx, uint8_t* base, uint32_t actionId, bool repeat) {
    const uint32_t mgr = X86_MEM32(kInputMgrPtr);
    if (!mgr) return false;
    SavedRegs saved(ctx);
    ctx.ecx = mgr;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = actionId;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    if (repeat) sub_000326C0(ctx, base);
    else        sub_00032620(ctx, base);
    const bool down = (ctx.eax & 0xFFu) != 0;
    saved.Restore(ctx);
    return down;
}

void GuestPlaySound(X86Context& ctx, uint8_t* base, uint32_t slot) {
    const uint32_t mgr = X86_MEM32(kUiSoundMgrPtr);
    if (!mgr) return;
    SavedRegs saved(ctx);
    ctx.ecx = mgr;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = slot;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00068E20(ctx, base);
    saved.Restore(ctx);
}

uint32_t GuestPanelCallRet(X86Context& ctx, uint8_t* base, uint32_t panel, void (*fn)(X86Context&, uint8_t*)) {
    if (!panel) return 0;
    SavedRegs saved(ctx);
    ctx.ecx = panel;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    fn(ctx, base);
    const uint32_t res = ctx.eax;
    saved.Restore(ctx);
    return res;
}

void GuestPanelCallArg(X86Context& ctx, uint8_t* base, uint32_t panel, uint32_t arg, void (*fn)(X86Context&, uint8_t*)) {
    if (!panel) return;
    SavedRegs saved(ctx);
    ctx.ecx = panel;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = arg;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    fn(ctx, base);
    saved.Restore(ctx);
}

void GuestPanelSetTitle(X86Context& ctx, uint8_t* base, uint32_t panel, const char* title) {
    if (!panel || !EnsureArena(ctx, base)) return;
    const uint32_t dst = ScratchTitleBuf();
    std::strncpy(reinterpret_cast<char*>(base + dst), title ? title : "", 63);
    base[dst + 63] = '\0';
    SavedRegs saved(ctx);
    ctx.ecx = panel;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = dst;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_0003BE20(ctx, base);
    saved.Restore(ctx);
}

void GuestPanelRender(X86Context& ctx, uint8_t* base, uint32_t panel) {
    if (!panel) return;
    const uint32_t color = X86_MEM32(kDefaultWhitePtr);
    SavedRegs saved(ctx);
    ctx.ecx = panel;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = color;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_0003C4F0(ctx, base);
    saved.Restore(ctx);
}

void GuestSetBlendStates(X86Context& ctx, uint8_t* base) {
    const uint32_t fn = X86_MEM32(kRenderStateFnPtr);
    if (!fn) return;
    SavedRegs saved(ctx);
    // SRCALPHA (5) -> render state 10; INVSRCALPHA (2) -> render state 11 (exact copy of 0x5F241).
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 5;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 10;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    x86_icall(ctx, base, fn);
    ctx.esp = saved.esp;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 2;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 11;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    x86_icall(ctx, base, fn);
    saved.Restore(ctx);
}

void GuestEnsureFonts(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr) {
    if (X86_MEM32(titleMenuAddr + kTmFontTitle)) return;
    const uint32_t fontMgr = X86_MEM32(kFontMgrPtr);
    if (!fontMgr) return;
    SavedRegs saved(ctx);
    ctx.ecx = fontMgr;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = titleMenuAddr + kTmFontHelp;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = titleMenuAddr + kTmFontMain;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = titleMenuAddr + kTmFontTitle;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00036E30(ctx, base);
    saved.Restore(ctx);
}

int GuestFontHeight(X86Context& ctx, uint8_t* base, uint32_t font, float scale = 1.0f) {
    if (!font) return 18;
    SavedRegs saved(ctx);
    ctx.ecx = font;
    ctx.esp -= 4; X86_MEMF32(ctx.esp) = scale;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00035280(ctx, base);
    const int h = int(ctx.eax);
    saved.Restore(ctx);
    return h > 0 ? h : 18;
}

void GuestFontGetColor(X86Context& ctx, uint8_t* base, uint32_t font, uint8_t outRgba[4]) {
    outRgba[0] = 200; outRgba[1] = 230; outRgba[2] = 255; outRgba[3] = 255;
    if (!font || !EnsureArena(ctx, base)) return;
    const uint32_t dst = ScratchFontColor();
    SavedRegs saved(ctx);
    ctx.ecx = font;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = dst;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00035260(ctx, base);
    saved.Restore(ctx);
    std::memcpy(outRgba, base + dst, 4);
}

void GuestDrawRect(X86Context& ctx, uint8_t* base, int x0, int y0, int x1, int y1,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x1 <= x0 || y1 <= y0 || !EnsureArena(ctx, base)) return;
    const uint32_t c0 = ScratchColor0();
    const uint32_t c1 = ScratchColor1();
    base[c0 + 0] = r; base[c0 + 1] = g; base[c0 + 2] = b; base[c0 + 3] = a;
    X86_MEM32(c1) = 0;
    SavedRegs saved(ctx);
    // cdecl: (x0, y0, x1, y1, &nullTexPtr, &color, uv=0) — verified from 0x3CF80 / 0x3CB90.
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = c0;  // arg6: const RwRGBA* color
    ctx.esp -= 4; X86_MEM32(ctx.esp) = c1;  // arg5: const RwTexture** (null pointer)
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(y1);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(x1);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(y0);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(x0);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_0003CF80(ctx, base);
    saved.Restore(ctx);
}

// Draw a crisp geometric chevron (<, >, ^, v) via sub_0003CF80 because
// hud:main (0x2E5A10) does not contain ASCII '<' or '>' glyphs.
void GuestDrawArrow(X86Context& ctx, uint8_t* base, int cx, int cy, int dir,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    // dir: 0=left, 1=right, 2=up, 3=down
    constexpr int kHalf = 4;
    if (dir == 0 || dir == 1) {
        const int sign = (dir == 0) ? 1 : -1;
        for (int i = 0; i <= kHalf; ++i) {
            const int x = cx + sign * (i - kHalf / 2);
            const int y0 = cy - i;
            const int y1 = cy + i + 1;
            GuestDrawRect(ctx, base, x, y0, x + 1, y0 + 2, r, g, b, a);
            if (i > 0) GuestDrawRect(ctx, base, x, y1 - 2, x + 1, y1, r, g, b, a);
        }
    } else {
        const int sign = (dir == 2) ? 1 : -1;
        for (int i = 0; i <= kHalf; ++i) {
            const int y = cy + sign * (i - kHalf / 2);
            const int x0 = cx - i;
            const int x1 = cx + i + 1;
            GuestDrawRect(ctx, base, x0, y, x0 + 2, y + 1, r, g, b, a);
            if (i > 0) GuestDrawRect(ctx, base, x1 - 2, y, x1, y + 1, r, g, b, a);
        }
    }
}

void GuestDrawString(X86Context& ctx, uint8_t* base, uint32_t font,
                     const char* text, float x, float y, uint8_t alpha, float scale = 1.0f) {
    if (!font || !text || !text[0]) return;
    const uint32_t gStr = PushGuestString(ctx, base, text);
    if (!gStr) return;
    SavedRegs saved(ctx);
    ctx.ecx = font;
    // thiscall ret 0x18: (text, x, y, pad=0.0f, scale, alpha)
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(alpha);
    ctx.esp -= 4; X86_MEMF32(ctx.esp) = scale;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEMF32(ctx.esp) = y;
    ctx.esp -= 4; X86_MEMF32(ctx.esp) = x;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = gStr;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00035D50(ctx, base);
    saved.Restore(ctx); // also restores ctx.top (pops st0 width return)
}

void GuestDrawFooter(X86Context& ctx, uint8_t* base, uint32_t font,
                     const char* text, int x0, int y0, int x1, int y1, uint8_t alpha) {
    if (!font || !text || !text[0]) return;
    const uint32_t gStr = PushGuestString(ctx, base, text);
    if (!gStr) return;
    SavedRegs saved(ctx);
    ctx.ecx = font;
    // thiscall ret 0x20: (text, x0, y0, x1, y1, flags=0, scale=1.0f, alpha)
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(alpha);
    ctx.esp -= 4; X86_MEMF32(ctx.esp) = 1.0f;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(y1);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(x1);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(y0);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(x0);
    ctx.esp -= 4; X86_MEM32(ctx.esp) = gStr;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00035ED0(ctx, base);
    saved.Restore(ctx);
}

// Lookup localized original guest string (fallback to English string if missing).
const char* GuestLoc(X86Context& ctx, uint8_t* base, const char* key, const char* fallback) {
    const uint32_t locObj = X86_MEM32(kLocMgrPtr);
    if (!locObj || !key) return fallback;
    const uint32_t gKey = PushGuestString(ctx, base, key);
    if (!gKey) return fallback;
    SavedRegs saved(ctx);
    ctx.ecx = locObj;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = gKey;
    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
    sub_00076DF0(ctx, base);
    const uint32_t res = ctx.eax;
    saved.Restore(ctx);
    if (!res) return fallback;
    return reinterpret_cast<const char*>(base + res);
}

// ---------------------------------------------------------------------------
// Native widget model
// ---------------------------------------------------------------------------
enum class Page : uint8_t {
    Root = 0,
    Game,
    Display,
    Graphics,
    MouseKeyboard,
    KeyBindings,
    Controller,
    ButtonBindings,
    Confirm,
};

enum class RowKind : uint8_t {
    Action,         // selectable action row
    Submenu,        // enters another Page
    Selector,       // < Value >
    Toggle,         // On / Off
    Slider,         // IRIS bar + numeric label
    Binding,        // action -> bound input label
    Separator,      // non-selectable divider line
    Label,          // non-selectable message text
};

enum class ActionId : uint8_t {
    None = 0,
    OpenGame,
    OpenDisplay,
    OpenGraphics,
    OpenMouseKeyboard,
    OpenController,
    OpenKeyBindings,
    OpenButtonBindings,
    ConfirmAllDefaults,
    ConfirmGameDefaults,
    ConfirmDisplayDefaults,
    ConfirmGraphicsDefaults,
    ConfirmMouseDefaults,
    ConfirmControllerDefaults,
    ConfirmKeyBindingsDefaults,
    ConfirmButtonBindingsDefaults,
    ConfirmYes,
    ConfirmNo,
    Back,
    Exit,
};

enum class SettingId : uint8_t {
    None = 0,
    Language,
    Subtitles,
    FirstPersonControls,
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

enum class ConfirmKind : uint8_t {
    GameDefaults = 0,
    DisplayDefaults,
    GraphicsDefaults,
    MouseDefaults,
    ControllerDefaults,
    KeyBindingsDefaults,
    ButtonBindingsDefaults,
    AllDefaults,
};

enum class CaptureMode : uint8_t {
    None = 0,
    KeyBind,
    CtrlBind,
};

std::atomic<bool> g_capturing{false};

double NowSeconds() {
    return double(SDL_GetTicks()) * 0.001;
}

struct Row {
    RowKind kind = RowKind::Action;
    ActionId action = ActionId::None;
    SettingId setting = SettingId::None;
    std::string label;
    std::string value;
    float sliderFrac = 0.0f;    // 0..1 for Slider widgets
    bool interactive = true;    // false for Separators, Labels
    bool preview = false;       // true for unwired live-value preview rows
};

struct GameSettings {
    Lang language = Lang::En;
    bool hasLanguage = false;
    bool subtitles = true;
    bool fpcInvert = false;
    bool hasSubtitles = false;
    bool hasFpcInvert = false;
};

GameSettings g_game{};
Lang g_startupLanguage = Lang::En;
bool g_startupLanguageCaptured = false;

Lang ParseLangCode(const std::string& code) {
    if (code == "fr") return Lang::Fr;
    if (code == "de") return Lang::De;
    if (code == "it") return Lang::It;
    if (code == "es") return Lang::Es;
    return Lang::En;
}

Str LangNameStr(Lang l) {
    switch (l) {
    case Lang::Fr: return Str::LangFr;
    case Lang::De: return Str::LangDe;
    case Lang::It: return Str::LangIt;
    case Lang::Es: return Str::LangEs;
    default:       return Str::LangEn;
    }
}

void SyncSubtitles(uint8_t* base, uint32_t opts) {
    // The guest menu inverts the selection index. The subtitle renderer
    // (0x92164) reads the stored flag directly and exits on zero.
    if (g_game.hasSubtitles) {
        X86_MEM32(opts + 0x0Cu) = g_game.subtitles ? 1u : 0u;
    } else {
        g_game.subtitles = X86_MEM32(opts + 0x0Cu) != 0;
    }
}

void SyncGameSettingsToGuest(uint8_t* base) {
    if (!base) return;
    const uint32_t opts = X86_MEM32(kGuestOptionsPtr);
    if (!opts) return;
    // Verified polarity from sub_0005A91A / sub_0005BEE0 / sub_00055970 / sub_000559D0:
    //   +0x04 Vibration:  0 = On, 1 = Off
    //   +0x08 FPC:        0 = Normal, 1 = Inverted
    //   +0x10 Language:   null-terminated 2-char code ("en"/"fr"/"de"/"it"/"es")
    X86_MEM32(opts + 0x04u) = controller_settings::GetSettings().vibration ? 0u : 1u;
    SyncSubtitles(base, opts);
    if (g_game.hasFpcInvert) {
        X86_MEM32(opts + 0x08u) = g_game.fpcInvert ? 1u : 0u;
    } else {
        g_game.fpcInvert = (X86_MEM32(opts + 0x08u) != 0);
    }
    if (g_game.hasLanguage) {
        const char* code = loc::LangCode(g_game.language);
        std::strncpy(reinterpret_cast<char*>(base + opts + 0x10u), code, 3);
        base[opts + 0x13u] = '\0';
    }
}

struct StackEntry {
    Page page = Page::Root;
    int selected = 0;
    int scroll = 0;
};

enum class PanelState : uint8_t {
    Hidden = 0,
    Opening = 1,
    Active = 2,
    Closing = 3,
};

struct MenuState {
    bool initialized = false;
    uint32_t activeTitleMenu = 0;
    Context context = Context::MainMenu;
    PanelState panelState = PanelState::Hidden;
    Page page = Page::Root;
    int selected = 0;
    int scroll = 0;
    std::vector<StackEntry> stack;
    Str confirmPrompt = Str::ConfirmAllDefaultsMsg;
    ConfirmKind confirmKind = ConfirmKind::GameDefaults;
    Page lastTitlePage = Page::Confirm;
    Lang lastTitleLang = Lang::Count;
    uint32_t pendingResult = kResultBusy;
    bool blockInputUntilNeutral = false;
    bool savedTabLockValid = false;
    uint8_t savedTabLock = 0;
    CaptureMode captureMode = CaptureMode::None;
    int captureSlot = -1;
    double captureDeadline = 0.0;
    std::array<bool, SDL_SCANCODE_COUNT> capturePrevKeys{};
    uint32_t capturePrevMouse = 0;
    bool prevResetKey = false;
    bool prevPadReset = false;
    bool prevPadCancelB = false;
    bool prevPadCancelStart = false;
    std::string statusMsg;
    double statusUntil = 0.0;
    // Main Menu Exit Game confirmation overlay (separate from Options hierarchy).
    bool exitDialogOpen = false;
    int exitDialogSel = 1; // 0 = Yes, 1 = No (default No)
    bool exitDialogBlockNeutral = false;
    bool mainMenuBlockNeutral = false;
    uint32_t mainMenuAddr = 0;
    int mainMenuExitIndex = -1;
    uint32_t mainMenuExitString = 0;
    Lang mainMenuExitLang = Lang::Count;
    std::string mainMenuSavedTitle;
};

MenuState g_menu{};

void SetStatus(std::string msg, double seconds = 2.5) {
    g_menu.statusMsg = std::move(msg);
    g_menu.statusUntil = NowSeconds() + seconds;
}

void CancelCapture() {
    g_menu.captureMode = CaptureMode::None;
    g_menu.captureSlot = -1;
    g_menu.captureDeadline = 0.0;
    g_capturing.store(false, std::memory_order_release);
}

void BeginCapture(CaptureMode mode, int slot) {
    g_menu.captureMode = mode;
    g_menu.captureSlot = slot;
    g_menu.captureDeadline = (mode == CaptureMode::CtrlBind) ? (NowSeconds() + kCtrlCaptureTimeoutSeconds) : 0.0;
    int numKeys = 0;
    const bool* state = SDL_GetKeyboardState(&numKeys);
    g_menu.capturePrevKeys.fill(false);
    const int limit = std::min(numKeys, int(SDL_SCANCODE_COUNT));
    for (int i = 0; i < limit; ++i) {
        g_menu.capturePrevKeys[size_t(i)] = state && state[i];
    }
    g_menu.capturePrevMouse = SDL_GetMouseState(nullptr, nullptr);
    g_menu.prevPadCancelB = controller_settings::IsRawButtonDown(9);     // B / Circle
    g_menu.prevPadCancelStart = controller_settings::IsRawButtonDown(4); // Start / Options
    if (mode == CaptureMode::CtrlBind) {
        controller_settings::BeginButtonCapture();
    }
    g_capturing.store(true, std::memory_order_release);
    if (TraceEnabled()) {
        LOGR("native_options: capture begin mode=%d slot=%d", int(mode), slot);
    }
}

// ---------------------------------------------------------------------------
// Live value formatting helpers (read-only previews in Phase 8.2)
// ---------------------------------------------------------------------------
std::string FormatPercent(int pct) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d%%", pct);
    return buf;
}

std::string FormatSens(float v) {
    return FormatPercent(int(std::lround(v * 100.0f)));
}

const char* GuestBoolText(const uint8_t* base, uint32_t offset, bool invertedMeaning, Lang lang) {
    const uint32_t opts = X86_MEM32(kGuestOptionsPtr);
    bool val = true;
    if (opts) {
        const uint32_t raw = X86_MEM32(opts + offset);
        val = invertedMeaning ? (raw != 0) : (raw == 0);
    }
    return loc::Get(val ? Str::ValOn : Str::ValOff, lang);
}

const char* GuestFpcText(const uint8_t* base, Lang lang) {
    const uint32_t opts = X86_MEM32(kGuestOptionsPtr);
    const bool inverted = opts ? (X86_MEM32(opts + 0x08) != 0) : false;
    return loc::Get(inverted ? Str::ValInverted : Str::ValNormal, lang);
}

Str PageTitle(Page p) {
    switch (p) {
    case Page::Root:           return Str::TitleOptions;
    case Page::Game:           return Str::TitleGame;
    case Page::Display:        return Str::TitleDisplay;
    case Page::Graphics:       return Str::TitleGraphics;
    case Page::MouseKeyboard:  return Str::TitleMouseKeyboard;
    case Page::KeyBindings:    return Str::TitleKeyBindings;
    case Page::Controller:     return Str::TitleController;
    case Page::ButtonBindings: return Str::TitleButtonBindings;
    case Page::Confirm:        return Str::TitleConfirm;
    }
    return Str::TitleOptions;
}

void BuildRows(X86Context& ctx, uint8_t* base, Lang lang, Page page, std::vector<Row>& out) {
    out.clear();
    auto addAction = [&](Str label, ActionId act, bool enabled = true) {
        out.push_back({RowKind::Action, act, SettingId::None, loc::Get(label, lang), "", 0.0f, enabled, false});
    };
    auto addSub = [&](Str label, ActionId act) {
        out.push_back({RowKind::Submenu, act, SettingId::None, loc::Get(label, lang), ">", 0.0f, true, false});
    };
    auto addSep = [&]() {
        out.push_back({RowKind::Separator, ActionId::None, SettingId::None, "", "", 0.0f, false, false});
    };
    auto addSel = [&](Str label, SettingId sid, const char* val, bool preview = false) {
        out.push_back({RowKind::Selector, ActionId::None, sid, loc::Get(label, lang), val ? val : "", 0.0f, true, preview});
    };
    auto addTog = [&](Str label, SettingId sid, bool on, bool preview = false) {
        out.push_back({RowKind::Toggle, ActionId::None, sid, loc::Get(label, lang),
                       loc::Get(on ? Str::ValOn : Str::ValOff, lang), 0.0f, true, preview});
    };
    auto addSlider = [&](Str label, SettingId sid, const std::string& val, float frac, bool preview = false) {
        out.push_back({RowKind::Slider, ActionId::None, sid, loc::Get(label, lang), val,
                       std::clamp(frac, 0.0f, 1.0f), true, preview});
    };
    auto addPreviewSel = [&](Str label, const char* val) { addSel(label, SettingId::None, val, true); };
    auto addPreviewTog = [&](Str label, bool on) { addTog(label, SettingId::None, on, true); };
    auto addPreviewSlider = [&](Str label, const std::string& val, float frac) {
        addSlider(label, SettingId::None, val, frac, true);
    };

    switch (page) {
    case Page::Root:
        addSub(Str::CatGame, ActionId::OpenGame);
        addSub(Str::CatDisplay, ActionId::OpenDisplay);
        addSub(Str::CatGraphics, ActionId::OpenGraphics);
        addSub(Str::CatMouseKeyboard, ActionId::OpenMouseKeyboard);
        addSub(Str::CatController, ActionId::OpenController);
        addSep();
        addAction(Str::RestoreAllDefaults, ActionId::ConfirmAllDefaults);
        addSep();
        addAction(Str::Back, ActionId::Exit);
        break;

    case Page::Game: {
        addSel(Str::Language, SettingId::Language, loc::Get(LangNameStr(g_game.language), lang), false);
        addTog(Str::Subtitles, SettingId::Subtitles, g_game.subtitles, false);
        addSel(Str::FirstPersonControls, SettingId::FirstPersonControls,
               loc::Get(g_game.fpcInvert ? Str::ValInverted : Str::ValNormal, lang), false);
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmGameDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::Display: {
        const auto& s = app::Get();
        const Str modeStr = s.display_mode == app::DisplayMode::Windowed   ? Str::ValWindowed
                          : s.display_mode == app::DisplayMode::Fullscreen ? Str::ValFullscreen
                                                                           : Str::ValBorderless;
        const std::string aspect = (s.aspect_ratio == "auto") ? std::string(loc::Get(Str::ValAuto, lang)) : s.aspect_ratio;
        const auto outMode = app::Output();
        char resBuf[48];
        if (s.height == 0) {
            std::snprintf(resBuf, sizeof(resBuf), "%s %u x %u", loc::Get(Str::ValAuto, lang), outMode.width, outMode.height);
        } else {
            std::snprintf(resBuf, sizeof(resBuf), "%u x %u", outMode.width, outMode.height);
        }
        char capBuf[24];
        std::snprintf(capBuf, sizeof(capBuf), "%u FPS", s.fps_cap);

        addSel(Str::DisplayMode, SettingId::DisplayMode, loc::Get(modeStr, lang), false);
        addSel(Str::AspectRatio, SettingId::AspectRatio, aspect.c_str(), false);
        addSel(Str::Resolution, SettingId::Resolution, resBuf, false);
        addSel(Str::FrameRateLimit, SettingId::FrameRateLimit, capBuf, false);
        addTog(Str::VSync, SettingId::VSync, s.vsync, false);
        addTog(Str::FpsCounter, SettingId::FpsCounter, display_menu::fpsCounter, false);
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmDisplayDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::Graphics: {
        const auto& s = app::Get();
        const std::string scaleStr = FormatPercent(int(s.render_percent));
        const std::string anisoStr = s.aniso ? (std::to_string(s.aniso) + "x") : std::string(loc::Get(Str::ValOff, lang));
        const std::string casStr = s.sharpening_percent ? FormatPercent(int(s.sharpening_percent))
                                                        : std::string(loc::Get(Str::ValOff, lang));

        addSlider(Str::RenderScale, SettingId::RenderScale, scaleStr, float(s.render_percent - 50) / 150.0f, false);
        addSel(Str::Smaa, SettingId::Smaa, loc::Get(s.smaa ? Str::ValSmaa : Str::ValOff, lang), false);
        addSel(Str::AnisotropicFiltering, SettingId::AnisotropicFiltering, anisoStr.c_str(), false);
        addSlider(Str::CasSharpening, SettingId::CasSharpening, casStr, float(s.sharpening_percent) / 100.0f, false);
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmGraphicsDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::MouseKeyboard: {
        const auto& m = mouse_camera::GetSettings();
        addSlider(Str::HorizSensitivity, SettingId::MouseSensX, FormatSens(m.sens_x), (m.sens_x - 0.1f) / 4.9f, false);
        addSlider(Str::VertSensitivity, SettingId::MouseSensY, FormatSens(m.sens_y), (m.sens_y - 0.1f) / 4.9f, false);
        addTog(Str::InvertHorizAxis, SettingId::MouseInvertX, m.invert_x, false);
        addTog(Str::InvertVertAxis, SettingId::MouseInvertY, m.invert_y, false);
        addSub(Str::KeyBindingsMenu, ActionId::OpenKeyBindings);
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmMouseDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::KeyBindings: {
        for (int i = 0; i < kbm_bindings::kCount; ++i) {
            const auto act = kbm_bindings::Action(i);
            out.push_back({RowKind::Binding, ActionId::None, SettingId::None,
                           kbm_bindings::ActionLabel(act),
                           kbm_bindings::ActionBindingLabel(act),
                           0.0f, true, false});
        }
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmKeyBindingsDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::Controller: {
        const auto& c = controller_settings::GetSettings();
        addSlider(Str::LeftStickDeadzone, SettingId::CtrlLeftDeadzone, FormatPercent(c.left_deadzone), float(c.left_deadzone) / 40.0f, false);
        addSlider(Str::RightStickDeadzone, SettingId::CtrlRightDeadzone, FormatPercent(c.right_deadzone), float(c.right_deadzone) / 40.0f, false);
        addSlider(Str::HorizSensitivity, SettingId::CtrlSensX, FormatSens(c.sens_x), (c.sens_x - 0.1f) / 4.9f, false);
        addSlider(Str::VertSensitivity, SettingId::CtrlSensY, FormatSens(c.sens_y), (c.sens_y - 0.1f) / 4.9f, false);
        addTog(Str::InvertHorizAxis, SettingId::CtrlInvertX, c.invert_x, false);
        addTog(Str::InvertVertAxis, SettingId::CtrlInvertY, c.invert_y, false);
        addTog(Str::Vibration, SettingId::CtrlVibration, c.vibration, false);
        addSel(Str::ButtonIcons, SettingId::CtrlButtonIcons,
               loc::Get(c.button_icons == controller_settings::ButtonIconStyle::PlayStation
                            ? Str::ValPlayStation : Str::ValXbox, lang), false);
        addSub(Str::ButtonBindingsMenu, ActionId::OpenButtonBindings);
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmControllerDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::ButtonBindings: {
        const bool isPs = controller_settings::UsePlayStationIcons();
        for (int i = 0; i < controller_settings::kButtonSlotCount; ++i) {
            out.push_back({RowKind::Binding, ActionId::None, SettingId::None,
                           controller_settings::LogicalActionLabel(i, isPs),
                           controller_settings::EffectiveButtonName(i, isPs),
                           0.0f, true, false});
        }
        addSep();
        addAction(Str::RestoreDefaults, ActionId::ConfirmButtonBindingsDefaults);
        addAction(Str::Back, ActionId::Back);
        break;
    }

    case Page::Confirm:
        out.push_back({RowKind::Label, ActionId::None, SettingId::None, loc::Get(g_menu.confirmPrompt, lang), "", 0.0f, false, false});
        out.push_back({RowKind::Label, ActionId::None, SettingId::None, "", "", 0.0f, false, false});
        addSep();
        addAction(Str::ValYes, ActionId::ConfirmYes);
        addAction(Str::ValNo, ActionId::ConfirmNo);
        break;
    }
}

void ClampSelectionAndScroll(const std::vector<Row>& rows) {
    if (rows.empty()) {
        g_menu.selected = 0;
        g_menu.scroll = 0;
        return;
    }
    g_menu.selected = std::clamp(g_menu.selected, 0, int(rows.size()) - 1);
    if (!rows[size_t(g_menu.selected)].interactive) {
        for (int i = g_menu.selected; i < int(rows.size()); ++i) {
            if (rows[size_t(i)].interactive) { g_menu.selected = i; break; }
        }
        if (!rows[size_t(g_menu.selected)].interactive) {
            for (int i = g_menu.selected; i >= 0; --i) {
                if (rows[size_t(i)].interactive) { g_menu.selected = i; break; }
            }
        }
    }
    const int maxScroll = std::max(0, int(rows.size()) - kVisibleRows);
    if (g_menu.selected < g_menu.scroll) g_menu.scroll = g_menu.selected;
    if (g_menu.selected >= g_menu.scroll + kVisibleRows) g_menu.scroll = g_menu.selected - kVisibleRows + 1;
    g_menu.scroll = std::clamp(g_menu.scroll, 0, maxScroll);
}

void PushPage(Page next, int initialSelected = 0) {
    g_menu.stack.push_back({g_menu.page, g_menu.selected, g_menu.scroll});
    g_menu.page = next;
    g_menu.selected = initialSelected;
    g_menu.scroll = 0;
    if (TraceEnabled()) {
        LOGR("native_options: push page=%d (stack=%zu)", int(next), g_menu.stack.size());
    }
}

bool PopPage() {
    CancelCapture();
    if (g_menu.stack.empty()) return false;
    const StackEntry prev = g_menu.stack.back();
    g_menu.stack.pop_back();
    g_menu.page = prev.page;
    g_menu.selected = prev.selected;
    g_menu.scroll = prev.scroll;
    g_menu.statusMsg.clear();
    if (TraceEnabled()) {
        LOGR("native_options: pop -> page=%d sel=%d scroll=%d",
             int(g_menu.page), g_menu.selected, g_menu.scroll);
    }
    return true;
}

void ResetToRoot() {
    CancelCapture();
    g_menu.page = Page::Root;
    g_menu.selected = 0;
    g_menu.scroll = 0;
    g_menu.stack.clear();
    g_menu.pendingResult = kResultBusy;
    g_menu.lastTitlePage = Page::Confirm;
    g_menu.statusMsg.clear();
    g_menu.prevResetKey = false;
}

bool AnyCaptureExitInputDown() {
    int numKeys = 0;
    const bool* keys = SDL_GetKeyboardState(&numKeys);
    if (keys && SDL_SCANCODE_ESCAPE < numKeys && keys[SDL_SCANCODE_ESCAPE]) return true;
    if (SDL_GetMouseState(nullptr, nullptr) != 0) return true;
    return controller_settings::AnyRawButtonDown();
}

bool AnyNavDown(X86Context& ctx, uint8_t* base) {
    return GuestInputPressed(ctx, base, kActDpadUp, false) ||
           GuestInputPressed(ctx, base, kActDpadDown, false) ||
           GuestInputPressed(ctx, base, kActDpadLeft, false) ||
           GuestInputPressed(ctx, base, kActDpadRight, false) ||
           GuestInputPressed(ctx, base, kActStickUp, false) ||
           GuestInputPressed(ctx, base, kActStickDown, false) ||
           GuestInputPressed(ctx, base, kActStickLeft, false) ||
           GuestInputPressed(ctx, base, kActStickRight, false) ||
           GuestInputPressed(ctx, base, kActConfirm, false) ||
           GuestInputPressed(ctx, base, kActBack, false);
}

void BeginClose(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t result) {
    CancelCapture();
    g_menu.pendingResult = result;
    g_menu.panelState = PanelState::Closing;
    GuestPanelCallArg(ctx, base, X86_MEM32(titleMenuAddr + kTmPanel), 1, sub_0003C030);
    if (TraceEnabled()) LOGR("native_options: closing (result=0x%X)", result);
}

void MoveCursor(X86Context& ctx, uint8_t* base, const std::vector<Row>& rows, int delta) {
    if (rows.empty()) return;
    int next = g_menu.selected;
    const int n = int(rows.size());
    for (int step = 0; step < n; ++step) {
        next = (next + delta + n) % n;
        if (rows[size_t(next)].interactive) {
            if (next != g_menu.selected) {
                g_menu.selected = next;
                GuestPlaySound(ctx, base, kSndMove);
                ClampSelectionAndScroll(rows);
            }
            return;
        }
    }
}

bool AdjustSetting(X86Context& ctx, uint8_t* base, SettingId sid, int direction) {
    if (sid == SettingId::None || direction == 0) return false;
    bool changed = false;
    switch (sid) {
    case SettingId::Language: {
        const int n = int(Lang::Count);
        const int next = (int(g_game.language) + direction + n) % n;
        g_game.language = Lang(next);
        g_game.hasLanguage = true;
        SyncGameSettingsToGuest(base);
        app::Save();
        changed = true;
        if (TraceEnabled()) {
            LOGR("native_options: set game.language=%s (startup=%s)",
                 loc::LangCode(g_game.language), loc::LangCode(g_startupLanguage));
        }
        break;
    }
    case SettingId::Subtitles:
        g_game.subtitles = !g_game.subtitles;
        g_game.hasSubtitles = true;
        SyncGameSettingsToGuest(base);
        app::Save();
        changed = true;
        if (TraceEnabled()) LOGR("native_options: set subtitles=%d", int(g_game.subtitles));
        break;
    case SettingId::FirstPersonControls:
        g_game.fpcInvert = !g_game.fpcInvert;
        g_game.hasFpcInvert = true;
        SyncGameSettingsToGuest(base);
        app::Save();
        changed = true;
        if (TraceEnabled()) LOGR("native_options: set fpc_invert=%d", int(g_game.fpcInvert));
        break;
    case SettingId::DisplayMode:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::DisplayMode, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set display_mode=%d", int(app::Get().display_mode));
        break;
    case SettingId::AspectRatio:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::AspectRatio, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set aspect_ratio=%s", app::Get().aspect_ratio.c_str());
        break;
    case SettingId::Resolution:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::Resolution, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set resolution=%ux%u", app::Get().width, app::Get().height);
        break;
    case SettingId::FrameRateLimit:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::FrameRateLimit, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set fps_cap=%u", app::Get().fps_cap);
        break;
    case SettingId::VSync:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::VSync, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set vsync=%d", int(app::Get().vsync));
        break;
    case SettingId::FpsCounter:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::FpsCounter, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set fps_counter=%d", int(display_menu::fpsCounter));
        break;
    case SettingId::RenderScale:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::RenderScale, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set render_percent=%u", app::Get().render_percent);
        break;
    case SettingId::Smaa:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::Smaa, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set smaa=%d", int(app::Get().smaa));
        break;
    case SettingId::AnisotropicFiltering:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::AnisotropicFiltering, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set aniso=%u", app::Get().aniso);
        break;
    case SettingId::CasSharpening:
        changed = display_menu::AdjustDisplayField(display_menu::DisplayField::CasSharpening, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set sharpening_percent=%u", app::Get().sharpening_percent);
        break;
    case SettingId::MouseSensX:
        changed = display_menu::AdjustInputField(display_menu::InputField::MouseSensX, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set mouse.sens_x=%.2f", mouse_camera::GetSettings().sens_x);
        break;
    case SettingId::MouseSensY:
        changed = display_menu::AdjustInputField(display_menu::InputField::MouseSensY, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set mouse.sens_y=%.2f", mouse_camera::GetSettings().sens_y);
        break;
    case SettingId::MouseInvertX:
        changed = display_menu::AdjustInputField(display_menu::InputField::MouseInvertX, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set mouse.invert_x=%d", int(mouse_camera::GetSettings().invert_x));
        break;
    case SettingId::MouseInvertY:
        changed = display_menu::AdjustInputField(display_menu::InputField::MouseInvertY, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set mouse.invert_y=%d", int(mouse_camera::GetSettings().invert_y));
        break;
    case SettingId::CtrlLeftDeadzone:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlLeftDeadzone, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.left_deadzone=%d", controller_settings::GetSettings().left_deadzone);
        break;
    case SettingId::CtrlRightDeadzone:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlRightDeadzone, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.right_deadzone=%d", controller_settings::GetSettings().right_deadzone);
        break;
    case SettingId::CtrlSensX:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlSensX, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.sens_x=%.2f", controller_settings::GetSettings().sens_x);
        break;
    case SettingId::CtrlSensY:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlSensY, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.sens_y=%.2f", controller_settings::GetSettings().sens_y);
        break;
    case SettingId::CtrlInvertX:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlInvertX, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.invert_x=%d", int(controller_settings::GetSettings().invert_x));
        break;
    case SettingId::CtrlInvertY:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlInvertY, direction);
        if (changed && TraceEnabled()) LOGR("native_options: set ctrl.invert_y=%d", int(controller_settings::GetSettings().invert_y));
        break;
    case SettingId::CtrlVibration:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlVibration, direction);
        if (changed) {
            SyncGameSettingsToGuest(base);
            if (TraceEnabled()) LOGR("native_options: set ctrl.vibration=%d", int(controller_settings::GetSettings().vibration));
        }
        break;
    case SettingId::CtrlButtonIcons:
        changed = display_menu::AdjustInputField(display_menu::InputField::CtrlButtonIcons, direction);
        if (changed && TraceEnabled()) {
            LOGR("native_options: set ctrl.button_icons=%s (rev=%llu)",
                 controller_settings::UsePlayStationIcons() ? "playstation" : "xbox",
                 static_cast<unsigned long long>(prompt_icons::PromptRevision()));
        }
        break;
    case SettingId::None:
        break;
    }
    if (changed) GuestPlaySound(ctx, base, kSndMove);
    return changed;
}

void ActivateRow(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, const Row& row) {
    if (row.kind == RowKind::Binding && !row.preview) {
        GuestPlaySound(ctx, base, kSndSelect);
        if (g_menu.page == Page::KeyBindings) {
            BeginCapture(CaptureMode::KeyBind, g_menu.selected);
        } else if (g_menu.page == Page::ButtonBindings) {
            BeginCapture(CaptureMode::CtrlBind, g_menu.selected);
        }
        return;
    }
    if (row.setting != SettingId::None && !row.preview) {
        if (row.kind == RowKind::Toggle || row.kind == RowKind::Selector || row.kind == RowKind::Slider) {
            AdjustSetting(ctx, base, row.setting, +1);
        }
        return;
    }
    switch (row.action) {
    case ActionId::OpenGame:           GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::Game); break;
    case ActionId::OpenDisplay:        GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::Display); break;
    case ActionId::OpenGraphics:       GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::Graphics); break;
    case ActionId::OpenMouseKeyboard:  GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::MouseKeyboard); break;
    case ActionId::OpenController:     GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::Controller); break;
    case ActionId::OpenKeyBindings:    GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::KeyBindings); break;
    case ActionId::OpenButtonBindings: GuestPlaySound(ctx, base, kSndSlide); PushPage(Page::ButtonBindings); break;
    case ActionId::ConfirmAllDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmAllDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::AllDefaults;
        PushPage(Page::Confirm, 4); // default selection = No (row 4)
        break;
    case ActionId::ConfirmGameDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmGameDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::GameDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmDisplayDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmDisplayDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::DisplayDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmGraphicsDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmGraphicsDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::GraphicsDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmMouseDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmMouseDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::MouseDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmControllerDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmControllerDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::ControllerDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmKeyBindingsDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmKeyBindingsDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::KeyBindingsDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmButtonBindingsDefaults:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmPrompt = Str::ConfirmButtonBindingsDefaultsMsg;
        g_menu.confirmKind = ConfirmKind::ButtonBindingsDefaults;
        PushPage(Page::Confirm, 4);
        break;
    case ActionId::ConfirmYes:
        // Never call sub_00060160 for PC defaults restoration!
        GuestPlaySound(ctx, base, kSndSelect);
        switch (g_menu.confirmKind) {
        case ConfirmKind::GameDefaults:
            g_game.language = Lang::En;
            g_game.hasLanguage = true;
            g_game.subtitles = true;
            g_game.fpcInvert = false;
            g_game.hasSubtitles = true;
            g_game.hasFpcInvert = true;
            SyncGameSettingsToGuest(base);
            app::Save();
            if (TraceEnabled()) LOGR("native_options: restored Game defaults (language=en)");
            break;
        case ConfirmKind::DisplayDefaults:
            display_menu::ResetDisplayOnlyDefaults();
            if (TraceEnabled()) LOGR("native_options: restored Display defaults");
            break;
        case ConfirmKind::GraphicsDefaults:
            display_menu::ResetGraphicsDefaults();
            if (TraceEnabled()) LOGR("native_options: restored Graphics defaults");
            break;
        case ConfirmKind::MouseDefaults:
            display_menu::ResetMouseDefaults();
            if (TraceEnabled()) LOGR("native_options: restored Mouse defaults (key bindings preserved)");
            break;
        case ConfirmKind::ControllerDefaults:
            display_menu::ResetControllerDefaults();
            SyncGameSettingsToGuest(base);
            if (TraceEnabled()) LOGR("native_options: restored Controller defaults (button bindings preserved)");
            break;
        case ConfirmKind::KeyBindingsDefaults:
            kbm_bindings::ResetAll();
            display_menu::ApplyKbmBindings();
            app::Save();
            if (TraceEnabled()) LOGR("native_options: restored Key Bindings defaults");
            break;
        case ConfirmKind::ButtonBindingsDefaults:
            controller_settings::ResetAllButtonBindings();
            app::Save();
            if (TraceEnabled()) LOGR("native_options: restored Button Bindings defaults");
            break;
        case ConfirmKind::AllDefaults:
            g_game.language = Lang::En;
            g_game.hasLanguage = true;
            g_game.subtitles = true;
            g_game.fpcInvert = false;
            g_game.hasSubtitles = true;
            g_game.hasFpcInvert = true;
            mouse_camera::GetSettings().ResetDefaults();
            controller_settings::GetSettings().ResetDefaults();
            kbm_bindings::ResetAll();
            display_menu::ApplyKbmBindings();
            controller_settings::ResetAllButtonBindings();
            SyncGameSettingsToGuest(base);
            display_menu::ResetGraphicsDefaults();
            display_menu::ResetDisplayOnlyDefaults();
            if (TraceEnabled()) LOGR("native_options: restored ALL PC defaults (never called sub_00060160)");
            break;
        }
        g_menu.confirmKind = ConfirmKind::GameDefaults;
        PopPage();
        break;
    case ActionId::ConfirmNo:
    case ActionId::Back:
        GuestPlaySound(ctx, base, kSndSelect);
        g_menu.confirmKind = ConfirmKind::GameDefaults;
        PopPage();
        break;
    case ActionId::Exit:
        GuestPlaySound(ctx, base, kSndSelect);
        BeginClose(ctx, base, titleMenuAddr, kResultExit);
        break;
    case ActionId::None:
        break;
    }
}

bool MatchesOptionsCall(uint32_t retAddr, uint32_t mainRet, uint32_t pauseRet, Context& outCtx) {
    if (retAddr == mainRet) { outCtx = Context::MainMenu; return true; }
    if (retAddr == pauseRet) { outCtx = Context::PauseMenu; return true; }
    return false;
}

}  // namespace

bool IsActive() {
    return g_menu.initialized && g_menu.panelState != PanelState::Hidden;
}

bool IsCapturing() {
    return g_capturing.load(std::memory_order_acquire);
}

void LoadGameSettings(const void* tomlTable) {
    g_game = GameSettings{};
    if (!tomlTable) return;
    const auto& root = *static_cast<const toml::table*>(tomlTable);
    if (const auto* g = root["game"].as_table()) {
        if (auto v = (*g)["language"].value<std::string>()) {
            g_game.language = ParseLangCode(*v);
            g_game.hasLanguage = true;
        }
        if (auto v = (*g)["subtitles"].value<bool>()) {
            g_game.subtitles = *v;
            g_game.hasSubtitles = true;
        }
        if (auto v = (*g)["fpc_invert"].value<bool>()) {
            g_game.fpcInvert = *v;
            g_game.hasFpcInvert = true;
        }
    }
    if (!g_startupLanguageCaptured) {
        g_startupLanguage = g_game.language;
        g_startupLanguageCaptured = true;
    }
}

void SaveGameSettings(void* tomlTable) {
    if (!tomlTable) return;
    auto& root = *static_cast<toml::table*>(tomlTable);
    toml::table g;
    g.insert("language", loc::LangCode(g_game.language));
    g.insert("subtitles", g_game.subtitles);
    g.insert("fpc_invert", g_game.fpcInvert);
    root.insert_or_assign("game", std::move(g));
}

uint32_t XboxLanguageId() {
    switch (g_game.language) {
    case Lang::De: return 3u; // XC_LANGUAGE_GERMAN
    case Lang::Fr: return 4u; // XC_LANGUAGE_FRENCH
    case Lang::Es: return 5u; // XC_LANGUAGE_SPANISH
    case Lang::It: return 6u; // XC_LANGUAGE_ITALIAN
    default:       return 1u; // XC_LANGUAGE_ENGLISH
    }
}

void OnMainMenuBuilt(X86Context& ctx, uint8_t* base, uint32_t gsTitleAddr) {
    if (!base || !gsTitleAddr) return;
    // Restore the saved choice even when the player never opens Options.
    if (const uint32_t opts = X86_MEM32(kGuestOptionsPtr)) SyncSubtitles(base, opts);

    const uint32_t mainMenu = gsTitleAddr + 0x54u;
    g_menu.mainMenuAddr = mainMenu;
    g_menu.exitDialogOpen = false;
    g_menu.exitDialogSel = 1;
    const int count = int(X86_MEM32(mainMenu + 0x04u));
    if (count < 0 || count > 8) return; // keep within TitleMenu 10-slot limit (sep + Exit Game)

    const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));
    if (!EnsureArena(ctx, base)) return;
    // Persistent slot inside scratch header tail (+0x50..+0x7F) for TitleMenu item label pointer.
    constexpr uint32_t kExitLabelOff = 0x50;
    const uint32_t exitTextAddr = g_arena + kExitLabelOff;
    const char* exitText = loc::Get(Str::ExitGame, lang);
    std::strncpy(reinterpret_cast<char*>(base + exitTextAddr), exitText, 47);
    base[exitTextAddr + 47] = '\0';
    g_menu.mainMenuExitString = exitTextAddr;
    g_menu.mainMenuExitLang = lang;

    constexpr uint32_t kEmptyStrAddr = 0x2E4A93u; // existing guest "" string used by GSTitle separators
    auto addItem = [&](uint32_t strAddr, uint32_t actionId, uint32_t enabled) {
        SavedRegs saved(ctx);
        ctx.ecx = mainMenu;
        ctx.esp -= 4; X86_MEM32(ctx.esp) = enabled;
        ctx.esp -= 4; X86_MEM32(ctx.esp) = actionId;
        ctx.esp -= 4; X86_MEM32(ctx.esp) = strAddr;
        ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
        sub_0005EE50(ctx, base);
        saved.Restore(ctx);
    };
    addItem(kEmptyStrAddr, 0x64u, 0u);
    g_menu.mainMenuExitIndex = int(X86_MEM32(mainMenu + 0x04u));
    addItem(exitTextAddr, kResultMainMenuExitGame, 1u);
    if (TraceEnabled()) {
        LOGR("native_options: appended Exit Game to Main Menu (tm=0x%08X idx=%d lang=%s)",
             mainMenu, g_menu.mainMenuExitIndex, loc::LangCode(lang));
    }
}

void SyncPauseTabLock(uint8_t* base, uint32_t gsMenuAddr, bool exiting) {
    if (!base || !gsMenuAddr) return;
    if (exiting) {
        if (g_menu.savedTabLockValid) {
            X86_MEM8(gsMenuAddr + kGsMenuTabLock) = g_menu.savedTabLock;
            g_menu.savedTabLockValid = false;
        } else {
            X86_MEM8(gsMenuAddr + kGsMenuTabLock) = 0;
        }
        return;
    }
    if (!g_menu.savedTabLockValid) {
        g_menu.savedTabLock = X86_MEM8(gsMenuAddr + kGsMenuTabLock);
        g_menu.savedTabLockValid = true;
    }
    X86_MEM8(gsMenuAddr + kGsMenuTabLock) = 1;
}

bool OnOpen(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr) {
    // Callers when entering Options:
    //   0x5818F -> Pause Menu Options (GSMenu + 0xEB4)
    //   0x5D9C2 -> Return from Reset Confirm (GSTitle + 0xA0)
    //   0x5DA20 -> Main Menu Options (GSTitle + 0xA0)
    if (retAddr == 0x5818Fu) {
        g_menu.context = Context::PauseMenu;
        SyncPauseTabLock(base, titleMenuAddr - 0xEB4u, false);
    } else if (retAddr == 0x5DA20u || retAddr == 0x5D9C2u) {
        g_menu.context = Context::MainMenu;
    } else {
        return false; // Main Menu root / Reset Confirm / other TitleMenu instances.
    }

    g_menu.activeTitleMenu = titleMenuAddr;
    g_menu.initialized = true;
    ResetToRoot();
    g_menu.panelState = PanelState::Opening;
    g_menu.blockInputUntilNeutral = true;
    const uint32_t panel = X86_MEM32(titleMenuAddr + kTmPanel);
    if (panel) GuestPanelCallArg(ctx, base, panel, 0, sub_0003BF80);
    if (TraceEnabled()) {
        LOGR("native_options: open ctx=%s tm=0x%08X",
             g_menu.context == Context::PauseMenu ? "pause" : "main", titleMenuAddr);
    }
    return true;
}

bool OnUpdate(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr, uint32_t& outResult) {
    // Main Menu Exit Game confirmation & action interception (GSTitle+0x54, retAddr 0x5D3AD).
    if (retAddr == 0x5D3ADu) {
        const uint32_t mmPanel = X86_MEM32(titleMenuAddr + kTmPanel);
        if (g_menu.exitDialogOpen) {
            if (mmPanel && GuestPanelCallRet(ctx, base, mmPanel, sub_0003C0F0) != 0) {
                GuestPanelCallRet(ctx, base, mmPanel, sub_0003C200);
            }
            if (g_menu.exitDialogBlockNeutral) {
                if (!AnyNavDown(ctx, base) && !AnyCaptureExitInputDown()) {
                    g_menu.exitDialogBlockNeutral = false;
                }
                outResult = kResultBusy;
                return true;
            }
            const bool up = GuestInputPressed(ctx, base, kActDpadUp, false) ||
                            GuestInputPressed(ctx, base, kActStickUp, false);
            const bool down = GuestInputPressed(ctx, base, kActDpadDown, false) ||
                              GuestInputPressed(ctx, base, kActStickDown, false);
            const bool back = GuestInputPressed(ctx, base, kActBack, false);
            const bool confirm = GuestInputPressed(ctx, base, kActConfirm, false);
            if ((up || down) && !(up && down)) {
                g_menu.exitDialogSel = 1 - g_menu.exitDialogSel;
                GuestPlaySound(ctx, base, kSndMove);
            } else if (back || (confirm && g_menu.exitDialogSel == 1)) {
                GuestPlaySound(ctx, base, kSndSelect);
                g_menu.exitDialogOpen = false;
                g_menu.mainMenuBlockNeutral = true;
                // Restore original Main Menu title, reopen TitleMenu state, and reselect Exit Game.
                if (mmPanel && !g_menu.mainMenuSavedTitle.empty()) {
                    GuestPanelSetTitle(ctx, base, mmPanel, g_menu.mainMenuSavedTitle.c_str());
                }
                {
                    SavedRegs saved(ctx);
                    ctx.ecx = titleMenuAddr;
                    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
                    __imp__sub_0005F1D0(ctx, base);
                    saved.Restore(ctx);
                }
                if (g_menu.mainMenuExitIndex >= 0) {
                    SavedRegs saved(ctx);
                    ctx.ecx = titleMenuAddr;
                    ctx.esp -= 4; X86_MEM32(ctx.esp) = uint32_t(g_menu.mainMenuExitIndex);
                    ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
                    sub_0005F650(ctx, base);
                    saved.Restore(ctx);
                }
                if (TraceEnabled()) LOGR("native_options: Exit Game cancelled (reopened Main Menu, idx=%d)", g_menu.mainMenuExitIndex);
            } else if (confirm && g_menu.exitDialogSel == 0) {
                GuestPlaySound(ctx, base, kSndSelect);
                g_menu.exitDialogOpen = false;
                app::Save();
                if (TraceEnabled()) LOGR("native_options: Exit Game confirmed -> app::RequestQuit()");
                app::RequestQuit("Main Menu Exit Game");
            }
            outResult = kResultBusy;
            return true;
        }
        if (g_menu.mainMenuBlockNeutral) {
            if (!AnyNavDown(ctx, base) && !AnyCaptureExitInputDown()) {
                g_menu.mainMenuBlockNeutral = false;
            }
            outResult = kResultBusy;
            return true;
        }
        // Call original Main Menu TitleMenu::Update and intercept custom action 0x68 (Exit Game).
        SavedRegs saved(ctx);
        ctx.ecx = titleMenuAddr;
        ctx.esp -= 4; X86_MEM32(ctx.esp) = 0;
        __imp__sub_0005EF80(ctx, base);
        const uint32_t origRes = ctx.eax;
        saved.Restore(ctx);
        if (origRes == kResultMainMenuExitGame) {
            GuestPlaySound(ctx, base, kSndSelect);
            const char* curTitle = reinterpret_cast<const char*>(base + titleMenuAddr + 0x0Cu);
            g_menu.mainMenuSavedTitle.assign(curTitle, strnlen(curTitle, 19));
            if (mmPanel) {
                const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));
                GuestPanelSetTitle(ctx, base, mmPanel, loc::Get(Str::TitleConfirm, lang));
                GuestPanelCallArg(ctx, base, mmPanel, 0, sub_0003BF80);
            }
            g_menu.exitDialogOpen = true;
            g_menu.exitDialogSel = 1; // default No
            g_menu.exitDialogBlockNeutral = true;
            g_menu.mainMenuAddr = titleMenuAddr;
            if (TraceEnabled()) LOGR("native_options: Exit Game selected -> confirm dialog (default=No)");
            outResult = kResultBusy;
            return true;
        }
        outResult = origRes;
        return true;
    }

    Context c = Context::MainMenu;
    if (!MatchesOptionsCall(retAddr, 0x5D898u, 0x583F5u, c)) return false;
    g_menu.context = c;
    g_menu.activeTitleMenu = titleMenuAddr;

    // Fallback initialization if entered without passing through one of the tracked Open sites.
    if (!g_menu.initialized || g_menu.panelState == PanelState::Hidden) {
        g_menu.initialized = true;
        ResetToRoot();
        g_menu.panelState = PanelState::Opening;
        g_menu.blockInputUntilNeutral = true;
        GuestPanelCallArg(ctx, base, X86_MEM32(titleMenuAddr + kTmPanel), 0, sub_0003BF80);
    }

    display_menu::PollDisplayApply();
    SyncGameSettingsToGuest(base);

    const uint32_t panel = X86_MEM32(titleMenuAddr + kTmPanel);
    switch (g_menu.panelState) {
    case PanelState::Hidden:
        outResult = kResultBusy;
        return true;

    case PanelState::Opening:
        GuestPanelCallRet(ctx, base, panel, sub_0003C200);
        if (GuestPanelCallRet(ctx, base, panel, sub_0003C0F0) == 0) {
            g_menu.panelState = PanelState::Active;
            if (TraceEnabled()) LOGR("native_options: panel active");
        }
        outResult = kResultBusy;
        return true;

    case PanelState::Closing:
        GuestPanelCallRet(ctx, base, panel, sub_0003C200);
        if (GuestPanelCallRet(ctx, base, panel, sub_0003C100) == 0) {
            g_menu.panelState = PanelState::Hidden;
            g_menu.initialized = false;
            outResult = g_menu.pendingResult;
            if (TraceEnabled()) LOGR("native_options: close complete -> 0x%X", outResult);
            return true;
        }
        outResult = kResultBusy;
        return true;

    case PanelState::Active:
        break;
    }

    if (g_menu.captureMode != CaptureMode::None) {
        const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));
        int numKeys = 0;
        const bool* state = SDL_GetKeyboardState(&numKeys);
        const int limit = std::min(numKeys, int(SDL_SCANCODE_COUNT));
        const bool escNow = state && SDL_SCANCODE_ESCAPE < limit && state[SDL_SCANCODE_ESCAPE];
        const bool escEdge = escNow && !g_menu.capturePrevKeys[SDL_SCANCODE_ESCAPE];

        if (escEdge) {
            CancelCapture();
            g_menu.blockInputUntilNeutral = true;
            GuestPlaySound(ctx, base, kSndSelect);
            SetStatus(loc::Get(Str::BindCancelled, lang), 2.0);
            if (TraceEnabled()) LOGR("native_options: capture cancelled via Escape");
            outResult = kResultBusy;
            return true;
        }

        if (g_menu.captureMode == CaptureMode::KeyBind) {
            const bool padBNow = controller_settings::IsRawButtonDown(9);
            const bool padStartNow = controller_settings::IsRawButtonDown(4);
            const bool padCancelEdge = (padBNow && !g_menu.prevPadCancelB) ||
                                       (padStartNow && !g_menu.prevPadCancelStart);
            g_menu.prevPadCancelB = padBNow;
            g_menu.prevPadCancelStart = padStartNow;
            if (padCancelEdge) {
                CancelCapture();
                g_menu.blockInputUntilNeutral = true;
                GuestPlaySound(ctx, base, kSndSelect);
                SetStatus(loc::Get(Str::BindCancelled, lang), 2.0);
                if (TraceEnabled()) LOGR("native_options: kbm capture cancelled via controller");
                outResult = kResultBusy;
                return true;
            }
            int captured = 0;
            for (int sc = 1; sc < limit; ++sc) {
                const bool now = state && state[sc];
                if (now && !g_menu.capturePrevKeys[size_t(sc)]) {
                    if (sc != SDL_SCANCODE_ESCAPE && kbm_bindings::IsBindable(sc)) {
                        captured = sc;
                        break;
                    }
                }
                g_menu.capturePrevKeys[size_t(sc)] = now;
            }
            if (captured == 0) {
                const uint32_t mouseMask = SDL_GetMouseState(nullptr, nullptr);
                constexpr int kButtons[] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE,
                                            SDL_BUTTON_X1, SDL_BUTTON_X2};
                for (int btn : kButtons) {
                    const uint32_t bit = SDL_BUTTON_MASK(btn);
                    if ((mouseMask & bit) && !(g_menu.capturePrevMouse & bit)) {
                        captured = -btn;
                        break;
                    }
                }
                g_menu.capturePrevMouse = mouseMask;
            }
            if (captured != 0) {
                const auto act = kbm_bindings::Action(g_menu.captureSlot);
                const int conflict = kbm_bindings::Set(act, captured);
                display_menu::ApplyKbmBindings();
                app::Save();
                if (conflict >= 0) {
                    SetStatus(std::string(loc::Get(Str::BindSwappedWithPrefix, lang)) +
                              kbm_bindings::ActionLabel(kbm_bindings::Action(conflict)), 3.0);
                    if (TraceEnabled()) {
                        LOGR("native_options: kbm bind slot=%d code=%d swapped_with=%d",
                             g_menu.captureSlot, captured, conflict);
                    }
                } else {
                    SetStatus(std::string(loc::Get(Str::BindBoundToPrefix, lang)) +
                              kbm_bindings::BindingLabel(captured), 2.5);
                    if (TraceEnabled()) {
                        LOGR("native_options: kbm bind slot=%d code=%d", g_menu.captureSlot, captured);
                    }
                }
                CancelCapture();
                g_menu.blockInputUntilNeutral = true;
                GuestPlaySound(ctx, base, kSndSelect);
            }
        } else if (g_menu.captureMode == CaptureMode::CtrlBind) {
            if (SDL_SCANCODE_ESCAPE < limit) {
                g_menu.capturePrevKeys[SDL_SCANCODE_ESCAPE] = escNow;
            }
            if (g_menu.captureDeadline > 0.0 && NowSeconds() >= g_menu.captureDeadline) {
                CancelCapture();
                g_menu.blockInputUntilNeutral = true;
                GuestPlaySound(ctx, base, kSndSelect);
                SetStatus(loc::Get(Str::BindCancelled, lang), 2.0);
                if (TraceEnabled()) LOGR("native_options: ctrl capture timed out (5s)");
                outResult = kResultBusy;
                return true;
            }
            const int phys = controller_settings::PollPhysicalButton();
            if (phys >= 0) {
                const bool isPs = controller_settings::UsePlayStationIcons();
                const int conflict = controller_settings::SetButtonBinding(g_menu.captureSlot, phys);
                app::Save();
                if (conflict >= 0) {
                    SetStatus(std::string(loc::Get(Str::BindSwappedWithPrefix, lang)) +
                              controller_settings::LogicalActionLabel(conflict, isPs), 3.0);
                    if (TraceEnabled()) {
                        LOGR("native_options: ctrl bind slot=%d phys=%d swapped_with=%d",
                             g_menu.captureSlot, phys, conflict);
                    }
                } else {
                    SetStatus(std::string(loc::Get(Str::BindBoundToPrefix, lang)) +
                              controller_settings::PhysicalButtonName(phys, isPs), 2.5);
                    if (TraceEnabled()) {
                        LOGR("native_options: ctrl bind slot=%d phys=%d", g_menu.captureSlot, phys);
                    }
                }
                CancelCapture();
                g_menu.blockInputUntilNeutral = true;
                GuestPlaySound(ctx, base, kSndSelect);
            }
        }
        outResult = kResultBusy;
        return true;
    }

    if (g_menu.blockInputUntilNeutral) {
        if (!AnyNavDown(ctx, base) && !AnyCaptureExitInputDown()) {
            g_menu.blockInputUntilNeutral = false;
        }
        outResult = kResultBusy;
        return true;
    }

    const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));
    std::vector<Row> rows;
    BuildRows(ctx, base, lang, g_menu.page, rows);
    ClampSelectionAndScroll(rows);

    const bool up = GuestInputPressed(ctx, base, kActDpadUp, true) ||
                    GuestInputPressed(ctx, base, kActStickUp, true);
    const bool down = GuestInputPressed(ctx, base, kActDpadDown, true) ||
                      GuestInputPressed(ctx, base, kActStickDown, true);
    const bool leftEdge = GuestInputPressed(ctx, base, kActDpadLeft, false) ||
                          GuestInputPressed(ctx, base, kActStickLeft, false);
    const bool rightEdge = GuestInputPressed(ctx, base, kActDpadRight, false) ||
                           GuestInputPressed(ctx, base, kActStickRight, false);
    const bool leftRep = GuestInputPressed(ctx, base, kActDpadLeft, true) ||
                         GuestInputPressed(ctx, base, kActStickLeft, true);
    const bool rightRep = GuestInputPressed(ctx, base, kActDpadRight, true) ||
                          GuestInputPressed(ctx, base, kActStickRight, true);
    const bool back = GuestInputPressed(ctx, base, kActBack, false);
    const bool confirm = GuestInputPressed(ctx, base, kActConfirm, false);

    if (up && !down) {
        MoveCursor(ctx, base, rows, -1);
    } else if (down && !up) {
        MoveCursor(ctx, base, rows, +1);
    }

    if (!rows.empty()) {
        const Row& cur = rows[size_t(g_menu.selected)];
        if (cur.setting != SettingId::None && !cur.preview) {
            const bool allowRepeat = cur.setting == SettingId::CasSharpening ||
                                     cur.setting == SettingId::MouseSensX ||
                                     cur.setting == SettingId::MouseSensY ||
                                     cur.setting == SettingId::CtrlLeftDeadzone ||
                                     cur.setting == SettingId::CtrlRightDeadzone ||
                                     cur.setting == SettingId::CtrlSensX ||
                                     cur.setting == SettingId::CtrlSensY;
            const bool l = allowRepeat ? leftRep : leftEdge;
            const bool r = allowRepeat ? rightRep : rightEdge;
            if (l ^ r) AdjustSetting(ctx, base, cur.setting, r ? +1 : -1);
        }
    }

    if (back) {
        if (!PopPage()) {
            GuestPlaySound(ctx, base, kSndSelect);
            BeginClose(ctx, base, titleMenuAddr, kResultExit);
        } else {
            GuestPlaySound(ctx, base, kSndSelect);
        }
    } else if (confirm && !rows.empty()) {
        ActivateRow(ctx, base, titleMenuAddr, rows[size_t(g_menu.selected)]);
    } else if ((g_menu.page == Page::KeyBindings || g_menu.page == Page::ButtonBindings) && !rows.empty()) {
        int numKeys = 0;
        const bool* state = SDL_GetKeyboardState(&numKeys);
        const bool bksp = state && SDL_SCANCODE_BACKSPACE < numKeys && state[SDL_SCANCODE_BACKSPACE];
        const bool del = state && SDL_SCANCODE_DELETE < numKeys && state[SDL_SCANCODE_DELETE];
        const bool resetKeyNow = bksp || del;
        const bool padResetNow = controller_settings::IsRawButtonDown(10); // X / Square
        const bool resetTrigger = (resetKeyNow && !g_menu.prevResetKey) ||
                                  (padResetNow && !g_menu.prevPadReset);
        if (resetTrigger && rows[size_t(g_menu.selected)].kind == RowKind::Binding) {
            if (g_menu.page == Page::KeyBindings) {
                kbm_bindings::Reset(kbm_bindings::Action(g_menu.selected));
                display_menu::ApplyKbmBindings();
                app::Save();
                if (TraceEnabled()) LOGR("native_options: kbm reset slot=%d", g_menu.selected);
            } else {
                controller_settings::ResetButtonBinding(g_menu.selected);
                app::Save();
                if (TraceEnabled()) LOGR("native_options: ctrl reset slot=%d", g_menu.selected);
            }
            SetStatus(loc::Get(Str::BindReset, lang), 2.0);
            GuestPlaySound(ctx, base, kSndMove);
        }
        g_menu.prevResetKey = resetKeyNow;
        g_menu.prevPadReset = padResetNow;
    } else {
        g_menu.prevResetKey = false;
        g_menu.prevPadReset = controller_settings::IsRawButtonDown(10);
    }

    outResult = kResultBusy;
    return true;
}

bool OnRender(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr) {
    // Main Menu Exit Game confirmation overlay (GSTitle+0x54, retAddr 0x5B373).
    if (retAddr == 0x5B373u && g_menu.exitDialogOpen) {
        GuestEnsureFonts(ctx, base, titleMenuAddr);
        const uint32_t panel = X86_MEM32(titleMenuAddr + kTmPanel);
        const uint32_t fontMain = X86_MEM32(titleMenuAddr + kTmFontMain);
        const uint32_t fontHelp = X86_MEM32(titleMenuAddr + kTmFontHelp);
        const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));
        GuestPanelSetTitle(ctx, base, panel, loc::Get(Str::TitleConfirm, lang));
        GuestPanelRender(ctx, base, panel);
        GuestSetBlendStates(ctx, base);
        if (fontMain) {
            ResetFrameStrings();
            uint8_t theme[4]{200, 230, 255, 255};
            GuestFontGetColor(ctx, base, fontMain, theme);
            const int offX = int(X86_MEM32(kScreenOffXPtr));
            const int offY = int(X86_MEM32(kScreenOffYPtr));
            const int fontH = GuestFontHeight(ctx, base, fontMain, 1.0f);
            const int msgY = kListTopY + 3 * kRowPitch;
            GuestDrawString(ctx, base, fontMain, loc::Get(Str::ConfirmExitGameMsg, lang),
                            float(offX + kLabelX), float(offY + msgY), 0xF0, 0.90f);
            GuestDrawRect(ctx, base, offX + kPanelLeft + 16, offY + msgY + kRowPitch + kRowPitch / 2,
                          offX + kPanelRight - 16, offY + msgY + kRowPitch + kRowPitch / 2 + 1,
                          theme[0], theme[1], theme[2], 0x55);
            const Str choices[2] = {Str::ValYes, Str::ValNo};
            for (int i = 0; i < 2; ++i) {
                const int rowY = msgY + (2 + i) * kRowPitch;
                const bool sel = (g_menu.exitDialogSel == i);
                if (sel) {
                    GuestDrawRect(ctx, base, offX + kPanelLeft, offY + rowY + 1,
                                  offX + kPanelRight, offY + rowY + std::min(fontH + 1, kRowPitch - 1),
                                  theme[0], theme[1], theme[2], uint8_t(theme[3] >> 1));
                }
                GuestDrawString(ctx, base, fontMain, loc::Get(choices[i], lang),
                                float(offX + kLabelX), float(offY + rowY + 2),
                                sel ? 0xFF : 0xB8, 0.92f);
            }
            GuestDrawRect(ctx, base, offX + kPanelLeft, offY + kFooterLineY,
                          offX + kPanelRight, offY + kFooterLineY + 1,
                          theme[0], theme[1], theme[2], 0xFF);
            if (fontHelp) {
                GuestDrawFooter(ctx, base, fontHelp, loc::Get(Str::HelpConfirm, lang),
                                offX + 70, offY + kFooterTextY,
                                offX + 570, offY + kFooterTextBottomY, 0xFF);
            }
        }
        return true;
    }

    Context c = Context::MainMenu;
    if (!MatchesOptionsCall(retAddr, 0x5B416u, 0x57C72u, c)) return false;

    GuestEnsureFonts(ctx, base, titleMenuAddr);
    const uint32_t panel = X86_MEM32(titleMenuAddr + kTmPanel);
    const uint32_t fontMain = X86_MEM32(titleMenuAddr + kTmFontMain);
    const uint32_t fontHelp = X86_MEM32(titleMenuAddr + kTmFontHelp);
    const Lang lang = loc::DetectLang(base, X86_MEM32(kLocMgrPtr));

    // Keep IrisPanel header synchronized with the active page & language.
    if (g_menu.lastTitlePage != g_menu.page || g_menu.lastTitleLang != lang) {
        GuestPanelSetTitle(ctx, base, panel, loc::Get(PageTitle(g_menu.page), lang));
        g_menu.lastTitlePage = g_menu.page;
        g_menu.lastTitleLang = lang;
    }

    // Draw original framed IRIS panel chrome + set blend states (exact match to 0x5F22F).
    GuestPanelRender(ctx, base, panel);
    GuestSetBlendStates(ctx, base);

    if (g_menu.panelState != PanelState::Active || !fontMain) {
        return true;
    }

    ResetFrameStrings();

    std::vector<Row> rows;
    BuildRows(ctx, base, lang, g_menu.page, rows);
    ClampSelectionAndScroll(rows);

    uint8_t theme[4]{200, 230, 255, 255};
    GuestFontGetColor(ctx, base, fontMain, theme);
    const int offX = int(X86_MEM32(kScreenOffXPtr));
    const int offY = int(X86_MEM32(kScreenOffYPtr));
    const int fontH = GuestFontHeight(ctx, base, fontMain, 1.0f);
    const int visibleCount = std::min(kVisibleRows, int(rows.size()));
    const int maxScroll = std::max(0, int(rows.size()) - kVisibleRows);

    // Keep scroll indicators clear of status messages on binding pages.
    const bool isBindPage = (g_menu.page == Page::KeyBindings || g_menu.page == Page::ButtonBindings);
    const int scrollArrowX = offX + (isBindPage ? (kPanelRight - 14) : 320);
    if (g_menu.scroll > 0) {
        GuestDrawArrow(ctx, base, scrollArrowX, offY + kListTopY - 8, 2,
                       theme[0], theme[1], theme[2], 0xD8);
    }
    if (g_menu.scroll < maxScroll) {
        GuestDrawArrow(ctx, base, scrollArrowX, offY + kListTopY + kVisibleRows * kRowPitch + 10, 3,
                       theme[0], theme[1], theme[2], 0xD8);
    }

    const int startY = kListTopY + ((kVisibleRows - visibleCount) * kRowPitch) / 2;

    for (int v = 0; v < visibleCount; ++v) {
        const int idx = g_menu.scroll + v;
        if (idx >= int(rows.size())) break;
        const Row& row = rows[size_t(idx)];
        const int rowY = startY + v * kRowPitch;
        const bool selected = (idx == g_menu.selected) && row.interactive;

        if (row.kind == RowKind::Separator) {
            GuestDrawRect(ctx, base, offX + kPanelLeft + 16, offY + rowY + kRowPitch / 2,
                          offX + kPanelRight - 16, offY + rowY + kRowPitch / 2 + 1,
                          theme[0], theme[1], theme[2], 0x55);
            continue;
        }

        const bool isCapRow = g_menu.captureMode != CaptureMode::None &&
                              row.kind == RowKind::Binding &&
                              idx == g_menu.captureSlot;
        if (selected || isCapRow) {
            uint8_t hiAlpha = uint8_t(theme[3] >> 1);
            if (isCapRow) {
                hiAlpha = uint8_t(145 + int(45.0 * std::sin(NowSeconds() * 8.0)));
            }
            GuestDrawRect(ctx, base, offX + kPanelLeft, offY + rowY + 1,
                          offX + kPanelRight, offY + rowY + std::min(fontH + 1, kRowPitch - 1),
                          theme[0], theme[1], theme[2], hiAlpha);
        }

        if (row.kind == RowKind::Label) {
            GuestDrawString(ctx, base, fontMain, row.label.c_str(),
                            float(offX + kLabelX), float(offY + rowY + 2), 0xD8, 0.90f);
            continue;
        }

        const uint8_t labelAlpha = (selected || isCapRow) ? 0xFF : (row.preview ? 0xA8 : 0xB8);
        const uint8_t valAlpha = (selected || isCapRow) ? (row.preview ? 0xC8 : 0xFF) : (row.preview ? 0x80 : 0xA0);

        // Left column: label (slightly tighter scale on binding rows for long action names).
        GuestDrawString(ctx, base, fontMain, row.label.c_str(),
                        float(offX + kLabelX), float(offY + rowY + 2), labelAlpha,
                        row.kind == RowKind::Binding ? 0.85f : 0.92f);

        // Right column: widget-specific control
        switch (row.kind) {
        case RowKind::Submenu:
            GuestDrawArrow(ctx, base, offX + kValueRightX - 6, offY + rowY + kRowPitch / 2, 1,
                           theme[0], theme[1], theme[2], selected ? 0xFF : 0xB8);
            break;

        case RowKind::Selector:
        case RowKind::Toggle: {
            const float valX = float(offX + kValueX + 18);
            if (selected) {
                const uint8_t arrowAlpha = row.preview ? 0x90 : 0xFF;
                GuestDrawArrow(ctx, base, offX + kValueX + 6, offY + rowY + kRowPitch / 2, 0,
                               theme[0], theme[1], theme[2], arrowAlpha);
                GuestDrawArrow(ctx, base, offX + kValueRightX - 6, offY + rowY + kRowPitch / 2, 1,
                               theme[0], theme[1], theme[2], arrowAlpha);
            }
            GuestDrawString(ctx, base, fontMain, row.value.c_str(),
                            valX, float(offY + rowY + 2), valAlpha, 0.92f);
            break;
        }

        case RowKind::Slider: {
            const int barTop = offY + rowY + 6;
            const int barBot = offY + rowY + 16;
            // Track background
            GuestDrawRect(ctx, base, offX + kBarLeft, barTop, offX + kBarRight, barBot,
                          theme[0], theme[1], theme[2], 0x38);
            // Filled portion
            const int fillW = int(std::lround(float(kBarRight - kBarLeft) * std::clamp(row.sliderFrac, 0.0f, 1.0f)));
            if (fillW > 0) {
                GuestDrawRect(ctx, base, offX + kBarLeft, barTop + 1, offX + kBarLeft + fillW, barBot - 1,
                              theme[0], theme[1], theme[2], selected ? 0xD0 : 0x90);
            }
            GuestDrawString(ctx, base, fontMain, row.value.c_str(),
                            float(offX + kBarRight + 10), float(offY + rowY + 2), valAlpha, 0.88f);
            break;
        }

        case RowKind::Binding: {
            std::string capText;
            const char* shown = row.value.c_str();
            if (isCapRow) {
                if (g_menu.captureMode == CaptureMode::CtrlBind && g_menu.captureDeadline > 0.0) {
                    const int secsLeft = std::max(1, int(std::ceil(g_menu.captureDeadline - NowSeconds())));
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), "%s (%ds)", loc::Get(Str::PressInput, lang), secsLeft);
                    capText = buf;
                    shown = capText.c_str();
                } else {
                    shown = loc::Get(Str::PressInput, lang);
                }
            }
            GuestDrawString(ctx, base, fontMain, shown,
                            float(offX + kValueX + 18), float(offY + rowY + 2),
                            isCapRow ? 0xFF : valAlpha, 0.86f);
            break;
        }

        case RowKind::Action:
        case RowKind::Separator:
        case RowKind::Label:
            break;
        }
    }

    auto drawNotice = [&](const char* msg) {
        if (!msg || !msg[0]) return;
        const size_t len = std::strlen(msg);
        const float scale = (len > 48) ? 0.70f : (len > 38) ? 0.74f : 0.78f;
        GuestDrawString(ctx, base, fontMain, msg,
                        float(offX + kLabelX), float(offY + kFooterLineY - 20), 0xFF, scale);
    };

    if (g_menu.page == Page::Game && g_game.language != g_startupLanguage) {
        drawNotice(loc::Get(Str::RestartLanguageNotice, lang));
    } else if (g_menu.page == Page::Display && display_menu::DisplayApplyFailedRecently()) {
        drawNotice(loc::Get(Str::DisplayRevertNotice, lang));
    } else if (!g_menu.statusMsg.empty() && NowSeconds() < g_menu.statusUntil && isBindPage) {
        drawNotice(g_menu.statusMsg.c_str());
    }

    // Footer divider line & context-sensitive prompt (exact TitleMenu coordinates).
    GuestDrawRect(ctx, base, offX + kPanelLeft, offY + kFooterLineY,
                  offX + kPanelRight, offY + kFooterLineY + 1,
                  theme[0], theme[1], theme[2], 0xFF);

    if (fontHelp) {
        const bool kbmActive = mouse_camera::UsingKeyboardMouse();
        const bool isPs = controller_settings::UsePlayStationIcons();
        Str helpId = Str::HelpRoot;
        if (g_menu.captureMode == CaptureMode::KeyBind) {
            helpId = kbmActive ? Str::HelpCaptureKbm
                               : (isPs ? Str::HelpCaptureKbmPadPs : Str::HelpCaptureKbmPadXbox);
        } else if (g_menu.captureMode == CaptureMode::CtrlBind) {
            helpId = Str::HelpCaptureCtrl;
        } else if (g_menu.page == Page::Root) {
            helpId = Str::HelpRoot;
        } else if (g_menu.page == Page::Game || g_menu.page == Page::Display ||
                   g_menu.page == Page::Graphics || g_menu.page == Page::MouseKeyboard ||
                   g_menu.page == Page::Controller) {
            helpId = Str::HelpEdit;
        } else if (g_menu.page == Page::Confirm) {
            helpId = Str::HelpConfirm;
        } else if (isBindPage) {
            helpId = kbmActive ? Str::HelpSubmenu
                               : (isPs ? Str::HelpSubmenuPadPs : Str::HelpSubmenuPadXbox);
        }
        GuestDrawFooter(ctx, base, fontHelp, loc::Get(helpId, lang),
                        offX + 70, offY + kFooterTextY,
                        offX + 570, offY + kFooterTextBottomY, 0xFF);
    }

    return true;
}

}  // namespace native_options
