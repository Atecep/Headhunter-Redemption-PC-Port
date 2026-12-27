#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace app {
struct ButtonPrompt;
}

namespace prompt_icons {

enum class Device : uint8_t {
    Xbox360 = 0,
    PlayStation = 1,
    KeyboardMouse = 2,
};

// Active input device used for dynamic button prompts and instructional text.
Device ActiveDevice();

// Loads packaged high-resolution 2x PNG icon packs from <exe_dir>/icons/.
// Must be called after the window and ImGui font atlas exist (app::kGame.window).
void LoadAssets();

// Maps a Font::DrawChar glyph byte from any game font to a logical button token.
// Returns nullptr if the glyph is ordinary text (not a button icon).
const char* LogicalTokenFromGlyph(const char* font_id, uint32_t glyph);

// Records a high-resolution button prompt at guest pixel coordinates (x0, y0, x1, y1).
// Returns true if the caller should suppress the original low-res Xbox glyph quad.
bool RecordGlyph(const char* font_id, uint32_t glyph,
                 float x0, float y0, float x1, float y1,
                 uint8_t alpha);

// Records a dynamic pulsing Title Screen "PRESS START" prompt at guest center (cx, cy).
// Returns true if the caller should skip drawing the original static bitmap/string.
bool RecordTitlePressStart(float cx, float cy, uint8_t alpha);

// app::GameInfo::take_button_prompts / draw_button_prompts hooks.
std::vector<app::ButtonPrompt> TakePrompts();
void DrawPrompts(std::span<const app::ButtonPrompt> prompts);

// Dynamic instructional text adaptation for Keyboard/Mouse across all 5 languages
// (en, fr, de, it, es). Returns empty string if original text should be used unchanged.
std::string AdaptLocalizedText(const char* key, const char* original_text, const char* lang = "en");

// Monotonic revision bumped whenever device or bindings change (for guest string cache).
uint64_t PromptRevision();

// Helper used by unit tests and future native options menus.
// Resolves the current icon/label descriptor for a logical token in the active context.
struct ResolvedPrompt {
    Device device = Device::Xbox360;
    const char* sprite_key = "";   // PNG basename key (e.g. "a", "cross", "mouse_right", "keycap")
    std::string label;             // Dynamic text for keycap fallback (empty for pure sprite)
};
ResolvedPrompt ResolveToken(const char* token, bool is_menu, bool is_pause_root, bool is_map);

}  // namespace prompt_icons
