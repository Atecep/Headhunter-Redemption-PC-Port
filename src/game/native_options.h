#pragma once

#include <cstdint>

struct X86Context;

namespace native_options {

// Shared native PC options menu controller rendered directly through the game's
// original IrisPanel, Font (hud:title / hud:main / hud:help), and UiSound paths.
// Zero ImGui rendering. Zero modifications to TitleMenu's fixed 10-item struct.
//
// Final Phase 8.7 interface: sole user-facing PC configuration menu covering
// Game (Language, Subtitles, First-Person Controls), Display, Graphics,
// Mouse & Keyboard (plus 20 key/mouse bindings), Controller (plus 16 button
// bindings), independent category defaults, global Restore All Defaults, and
// Main Menu Exit Game confirmation.

enum class Context : uint8_t {
    MainMenu,   // GSTitle + 0xA0 (return addr 0x5D898 update / 0x5B416 render)
    PauseMenu,  // GSMenu + 0xEB4 (return addr 0x583F5 update / 0x57C72 render)
};

// Returns true when the native menu is active (open or animating) for either context.
bool IsActive();

// Returns true when waiting for a raw key/button bind capture (Phases 8.4+).
// Phase 6.4 menu input overrides should stay bypassed when this returns true.
bool IsCapturing();

// Lifecycle hooks called from weak overrides of TitleMenu::Open / Update / Render.
// Returns true if the native menu handled the call (caller skips original __imp__).
bool OnOpen(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr);
bool OnUpdate(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr, uint32_t& outResult);
bool OnRender(X86Context& ctx, uint8_t* base, uint32_t titleMenuAddr, uint32_t retAddr);

// Settings persistence hooks for Game options ([game] in settings.toml).
void LoadGameSettings(const void* tomlTable);
void SaveGameSettings(void* tomlTable);

// Returns XC_LANGUAGE id (1=en, 3=de, 4=fr, 5=es, 6=it) from [game].language
// for app::kGame.language so original assets initialize in the chosen language.
uint32_t XboxLanguageId();

// Syncs subtitles and appends separator + localized "Exit Game" (action 0x68) to GSTitle Main Menu ([GSTitle+0x54]).
void OnMainMenuBuilt(X86Context& ctx, uint8_t* base, uint32_t gsTitleAddr);

// Called from GSMenu::OptionsUpdate (sub_000583C0) to keep tab switching locked
// while inside Pause Options and restore it cleanly on exit.
void SyncPauseTabLock(uint8_t* base, uint32_t gsMenuAddr, bool exiting);

}  // namespace native_options
