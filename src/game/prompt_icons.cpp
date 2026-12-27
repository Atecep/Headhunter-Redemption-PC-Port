#include "prompt_icons.h"

#include "app/app.h"
#include "app/image_decode.h"
#include "controller_settings.h"
#include "core/log.h"
#include "core/input.h"
#include "kbm_bindings.h"
#include "mouse_camera.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prompt_icons {
namespace {

struct Sprite {
    int rect = -1;
    ImVec2 uv0{}, uv1{}, extent{};
    std::vector<uint8_t> pixels;
    uint32_t w = 0, h = 0;
    bool loaded = false;
};

bool g_assets_loaded = false;
std::unordered_map<std::string, Sprite> g_xbox;
std::unordered_map<std::string, Sprite> g_ps;
std::unordered_map<std::string, Sprite> g_kbm;
std::mutex g_prompts_lock;
std::vector<app::ButtonPrompt> g_queued;

std::filesystem::path IconsRoot() {
    if (const char* base = SDL_GetBasePath()) {
        std::filesystem::path p = std::filesystem::path(base) / "icons";
        if (std::filesystem::exists(p)) return p;
    }
    if (std::filesystem::exists("icons")) return std::filesystem::path("icons");
    return std::filesystem::path("icons");
}

Sprite LoadPngSprite(const std::filesystem::path& path) {
    Sprite out;
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    if (!app::DecodePng(path, rgba, w, h) || w == 0 || h == 0) {
        LOGW("prompt_icons: failed to load %s", path.string().c_str());
        return out;
    }
    uint32_t left = w, top = h, right = 0, bottom = 0;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            if (!rgba[4 * (size_t(y) * w + x) + 3]) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x + 1);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (right <= left || bottom <= top) return out;

    auto* atlas = ImGui::GetIO().Fonts;
    out.rect = atlas->AddCustomRectRegular(int(w), int(h));
    out.extent = ImVec2(float(right - left), float(bottom - top));
    out.uv0 = ImVec2(float(left), float(top));
    out.uv1 = ImVec2(float(right), float(bottom));
    out.w = w;
    out.h = h;
    out.pixels = std::move(rgba);
    out.loaded = (out.rect >= 0);
    return out;
}

std::string ShortKeyLabel(int binding) {
    if (binding == 0) return "?";
    switch (binding) {
    case SDL_SCANCODE_SPACE:     return "SPC";
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL:     return "CTL";
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT:    return "SHF";
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT:      return "ALT";
    case SDL_SCANCODE_ESCAPE:    return "ESC";
    case SDL_SCANCODE_RETURN:    return "ENT";
    case SDL_SCANCODE_TAB:       return "TAB";
    case SDL_SCANCODE_BACKSPACE: return "BS";
    case SDL_SCANCODE_UP:        return "UP";
    case SDL_SCANCODE_DOWN:      return "DN";
    case SDL_SCANCODE_LEFT:      return "LT";
    case SDL_SCANCODE_RIGHT:     return "RT";
    default: break;
    }
    const char* name = kbm_bindings::BindingLabel(binding);
    std::string out;
    if (name) {
        for (const char* p = name; *p && out.size() < 4; ++p) {
            if (*p == ' ') continue;
            out.push_back(char(std::toupper(static_cast<unsigned char>(*p))));
        }
    }
    return out.empty() ? std::string("?") : out;
}

const char* MouseSpriteKey(int binding) {
    switch (-binding) {
    case SDL_BUTTON_LEFT:   return "mouse_left";
    case SDL_BUTTON_RIGHT:  return "mouse_right";
    case SDL_BUTTON_MIDDLE: return "mouse_middle";
    case SDL_BUTTON_X1:     return "mouse_button4";
    case SDL_BUTTON_X2:     return "mouse_button5";
    default:                return "keycap_circle";
    }
}

// Logical Xbox button slot (0..15 matching controller_settings) for a token string.
int LogicalSlotFromToken(std::string_view token) {
    if (token == "dpad_up")    return 0;
    if (token == "dpad_down")  return 1;
    if (token == "dpad_left")  return 2;
    if (token == "dpad_right") return 3;
    if (token == "start")      return 4;
    if (token == "back")       return 5;
    if (token == "l3")         return 6;
    if (token == "r3")         return 7;
    if (token == "a")          return 8;
    if (token == "b")          return 9;
    if (token == "x")          return 10;
    if (token == "y")          return 11;
    if (token == "black")      return 12;
    if (token == "white")      return 13;
    if (token == "lt")         return 14;
    if (token == "rt")         return 15;
    return -1;
}

const char* PhysicalSpriteKey(int slot, bool playstation) {
    static constexpr std::array<const char*, 16> kXbox = {
        "dpad_up", "dpad_down", "dpad_left", "dpad_right",
        "start", "back", "ls", "rs",
        "a", "b", "x", "y",
        "rb", "lb", "lt", "rt",
    };
    static constexpr std::array<const char*, 16> kPs = {
        "dpad_up", "dpad_down", "dpad_left", "dpad_right",
        "start", "select", "l3", "r3",
        "cross", "circle", "square", "triangle",
        "r1", "l1", "l2", "r2",
    };
    if (slot < 0 || slot >= 16) return "";
    return playstation ? kPs[size_t(slot)] : kXbox[size_t(slot)];
}

bool TryKbmActionForToken(std::string_view token, kbm_bindings::Action& out) {
    using A = kbm_bindings::Action;
    if (token == "a")          { out = A::ActionA;     return true; }
    if (token == "b")          { out = A::ActionB;     return true; }
    if (token == "x")          { out = A::ActionX;     return true; }
    if (token == "y")          { out = A::ActionY;     return true; }
    if (token == "black")      { out = A::ActionBlack; return true; }
    if (token == "white")      { out = A::ActionWhite; return true; }
    if (token == "lt")         { out = A::ActionLT;    return true; }
    if (token == "rt")         { out = A::ActionRT;    return true; }
    if (token == "r3")         { out = A::ActionR3;    return true; }
    if (token == "dpad_up")    { out = A::DpadUp;      return true; }
    if (token == "dpad_down")  { out = A::DpadDown;    return true; }
    if (token == "dpad_left")  { out = A::DpadLeft;    return true; }
    if (token == "dpad_right") { out = A::DpadRight;   return true; }
    if (token == "start")      { out = A::ActionStart; return true; }
    if (token == "back")       { out = A::ActionBack;  return true; }
    return false;
}

std::string MoveClusterLabel() {
    const int f = kbm_bindings::Get(kbm_bindings::Action::MoveFwd);
    const int l = kbm_bindings::Get(kbm_bindings::Action::MoveLeft);
    const int b = kbm_bindings::Get(kbm_bindings::Action::MoveBack);
    const int r = kbm_bindings::Get(kbm_bindings::Action::MoveRight);
    if (f == SDL_SCANCODE_W && l == SDL_SCANCODE_A && b == SDL_SCANCODE_S && r == SDL_SCANCODE_D) {
        return "WASD";
    }
    return ShortKeyLabel(f);
}

}  // namespace

Device ActiveDevice() {
    if (mouse_camera::UsingKeyboardMouse()) return Device::KeyboardMouse;
    return controller_settings::UsePlayStationIcons() ? Device::PlayStation : Device::Xbox360;
}

uint64_t PromptRevision() {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(uint64_t(ActiveDevice()));
    for (int i = 0; i < kbm_bindings::kCount; ++i) {
        mix(uint64_t(uint32_t(kbm_bindings::Get(kbm_bindings::Action(i)))));
    }
    for (int i = 0; i < controller_settings::kButtonSlotCount; ++i) {
        mix(uint64_t(uint32_t(controller_settings::ButtonBinding(i))));
    }
    return h;
}

void LoadAssets() {
    if (g_assets_loaded) return;
    if (!ImGui::GetCurrentContext()) return;
    const auto root = IconsRoot();
    if (!std::filesystem::exists(root)) {
        LOGW("prompt_icons: icons directory not found at %s", root.string().c_str());
        return;
    }

    static constexpr const char* kXboxNames[] = {
        "a", "b", "x", "y", "lb", "rb", "lt", "rt", "ls", "rs",
        "start", "back", "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    };
    static constexpr const char* kPsNames[] = {
        "cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3",
        "start", "select", "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    };
    static constexpr const char* kKbmNames[] = {
        "keycap_circle", "mouse_left", "mouse_right", "mouse_middle",
        "mouse_button4", "mouse_button5", "mouse_wheel_up", "mouse_wheel_down",
    };

    for (const char* n : kXboxNames) g_xbox[n] = LoadPngSprite(root / "xbox" / (std::string(n) + ".png"));
    for (const char* n : kPsNames)   g_ps[n]   = LoadPngSprite(root / "ps"   / (std::string(n) + ".png"));
    for (const char* n : kKbmNames)  g_kbm[n]  = LoadPngSprite(root / "kbm"  / (std::string(n) + ".png"));

    auto* atlas = ImGui::GetIO().Fonts;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    atlas->GetTexDataAsRGBA32(&pixels, &width, &height);
    if (!pixels || width <= 0 || height <= 0) {
        LOGW("prompt_icons: failed to lock ImGui font atlas");
        return;
    }

    auto upload = [&](Sprite& sp) {
        if (!sp.loaded || sp.rect < 0) return;
        const auto* r = atlas->GetCustomRectByIndex(sp.rect);
        if (!r || !r->IsPacked()) {
            sp.loaded = false;
            return;
        }
        for (int y = 0; y < r->Height; ++y) {
            std::memcpy(pixels + (size_t(r->Y + y) * size_t(width) + size_t(r->X)) * 4,
                        sp.pixels.data() + size_t(y) * size_t(r->Width) * 4,
                        size_t(r->Width) * 4);
        }
        sp.uv0 = ImVec2((r->X + sp.uv0.x) / float(width), (r->Y + sp.uv0.y) / float(height));
        sp.uv1 = ImVec2((r->X + sp.uv1.x) / float(width), (r->Y + sp.uv1.y) / float(height));
        std::vector<uint8_t>().swap(sp.pixels);
    };

    for (auto* pack : {&g_xbox, &g_ps, &g_kbm}) {
        for (auto& kv : *pack) upload(kv.second);
    }
    g_assets_loaded = true;
    LOGR("prompt_icons: loaded %zu xbox, %zu ps, %zu kbm high-res icons from %s",
         g_xbox.size(), g_ps.size(), g_kbm.size(), root.string().c_str());
}

const char* LogicalTokenFromGlyph(const char* font_id, uint32_t glyph) {
    if (!font_id) return nullptr;

    // Code Breaker font (fonts/font_6808_xbox): "0123456789" -> 10 discrete buttons.
    if (std::strcmp(font_id, "hud:6808") == 0) {
        switch (glyph) {
        case '0': return "x";
        case '1': return "y";
        case '2': return "a";
        case '3': return "b";
        case '4': return "dpad_left";
        case '5': return "dpad_right";
        case '6': return "dpad_down";
        case '7': return "dpad_up";
        case '8': return "lt";
        case '9': return "rt";
        default:  return nullptr;
        }
    }

    // Only fonts that contain embedded Xbox button glyphs.
    if (std::strcmp(font_id, "hud:help") != 0 &&
        std::strcmp(font_id, "hud:main") != 0 &&
        std::strcmp(font_id, "cmb:help") != 0) {
        return nullptr;
    }

    switch (glyph) {
    case 0x10: return "x";
    case 0x11: return "y";
    case 0x12: return "b";
    case 0x13: return "a";
    case 0x14: return "dpad_left";
    case 0x15: return "dpad_right";
    case 0x16: return "dpad_down";
    case 0x17: return "dpad_up";
    case 0x18:
    case 0x81:
    case 0x82:
    case 0x83: return "ls";
    case 0x19:
    case 0x80: return "rs";
    case 0x1A: return "white";
    case 0x1B:
    case 0x84:
    case 0x88: return "rt";
    case 0x1C:
    case 0x85:
    case 0x86:
    case 0x87: return "lt";
    case 0x1D: return "black";
    case 0x1E: return "back";
    case 0x1F: return "start";
    default:   return nullptr;
    }
}

bool RecordGlyph(const char* font_id, uint32_t glyph,
                 float x0, float y0, float x1, float y1,
                 uint8_t alpha) {
    if (!g_assets_loaded) return false;
    const char* token = LogicalTokenFromGlyph(font_id, glyph);
    if (!token) return false;

    const float left = std::min(x0, x1);
    const float top = std::min(y0, y1);
    const float w = std::fabs(x1 - x0);
    const float h = std::fabs(y1 - y0);
    if (w <= 0.5f || h <= 0.5f) return false;

    const auto ctx = mouse_camera::CurrentContext();
    const bool is_menu = (ctx == mouse_camera::InputContext::Menu);
    const bool is_pause_root = (ctx == mouse_camera::InputContext::PauseRoot);
    const bool is_map = (ctx == mouse_camera::InputContext::Map);

    // NEVER suppress an original glyph unless its replacement sprite is loaded and renderable.
    const ResolvedPrompt rp = ResolveToken(token, is_menu, is_pause_root, is_map);
    const auto& pack = rp.device == Device::Xbox360     ? g_xbox
                     : rp.device == Device::PlayStation ? g_ps
                                                        : g_kbm;
    auto it = pack.find(rp.sprite_key);
    if (it == pack.end() || !it->second.loaded) {
        return false;
    }

    char ctxChar = 'g';
    if (is_menu)            ctxChar = 'm';
    else if (is_pause_root) ctxChar = 'p';
    else if (is_map)        ctxChar = 'M';
    else if (ctx == mouse_camera::InputContext::CodeBreaker) ctxChar = 'c';

    char buf[48];
    std::snprintf(buf, sizeof(buf), "%c:%s@%u", ctxChar, token, unsigned(alpha));

    std::lock_guard lock(g_prompts_lock);
    if (g_queued.size() >= 256) return false;
    g_queued.push_back({buf, left / 640.0f, top / 480.0f, w / 640.0f, h / 480.0f});
    return true;
}

bool RecordTitlePressStart(float cx, float cy, uint8_t alpha) {
    if (!g_assets_loaded) return false;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "T:start@%u", unsigned(alpha));
    std::lock_guard lock(g_prompts_lock);
    if (g_queued.size() < 256) {
        g_queued.push_back({buf, cx / 640.0f, cy / 480.0f, 0.0f, 0.0f});
        return true;
    }
    return false;
}

std::vector<app::ButtonPrompt> TakePrompts() {
    std::lock_guard lock(g_prompts_lock);
    std::vector<app::ButtonPrompt> out;
    out.swap(g_queued);
    return out;
}

ResolvedPrompt ResolveToken(const char* token, bool is_menu, bool is_pause_root, bool is_map) {
    ResolvedPrompt res;
    res.device = ActiveDevice();
    const std::string_view sv(token ? token : "");

    if (res.device != Device::KeyboardMouse) {
        const bool is_ps = (res.device == Device::PlayStation);
        if (sv == "ls") { res.sprite_key = is_ps ? "l3" : "ls"; return res; }
        if (sv == "rs") { res.sprite_key = is_ps ? "r3" : "rs"; return res; }
        const int logical = LogicalSlotFromToken(sv);
        const int phys = logical >= 0 ? controller_settings::ButtonBinding(logical) : -1;
        res.sprite_key = phys >= 0 ? PhysicalSpriteKey(phys, is_ps) : "";
        return res;
    }

    // Keyboard & Mouse context-aware resolution.
    if (is_map) {
        if (sv == "ls")    { res.sprite_key = "mouse_left"; return res; }
        if (sv == "rs")    { res.sprite_key = "mouse_right"; return res; }
        if (sv == "white") { res.sprite_key = "mouse_wheel_up"; return res; }
        if (sv == "black") { res.sprite_key = "mouse_wheel_down"; return res; }
        if (sv == "b" || sv == "y") { res.sprite_key = "keycap_circle"; res.label = "ESC"; return res; }
        if (sv == "start") { res.sprite_key = "keycap_circle"; res.label = "ENT"; return res; }
    }
    if (is_menu || is_pause_root) {
        if (sv == "a")     { res.sprite_key = "keycap_circle"; res.label = "SPC"; return res; }
        if (sv == "b" || sv == "y") { res.sprite_key = "keycap_circle"; res.label = "ESC"; return res; }
        if (sv == "start") { res.sprite_key = "keycap_circle"; res.label = is_pause_root ? "ESC" : "ENT"; return res; }
        if (sv == "lt")    { res.sprite_key = "keycap_circle"; res.label = "Q"; return res; }
        if (sv == "rt")    { res.sprite_key = "keycap_circle"; res.label = "E"; return res; }
        if (sv == "ls")    { res.sprite_key = "keycap_circle"; res.label = "WASD"; return res; }
        if (sv == "dpad_up")    { res.sprite_key = "keycap_circle"; res.label = "W"; return res; }
        if (sv == "dpad_down")  { res.sprite_key = "keycap_circle"; res.label = "S"; return res; }
        if (sv == "dpad_left")  { res.sprite_key = "keycap_circle"; res.label = "A"; return res; }
        if (sv == "dpad_right") { res.sprite_key = "keycap_circle"; res.label = "D"; return res; }
    }

    // Gameplay / Scanner / Code Breaker: reflect active Phase 6.5 bindings live.
    if (sv == "ls") { res.sprite_key = "keycap_circle"; res.label = MoveClusterLabel(); return res; }
    if (sv == "rs") { res.sprite_key = "keycap_circle"; res.label = "MS"; return res; }

    kbm_bindings::Action action{};
    if (TryKbmActionForToken(sv, action)) {
        const int bind = kbm_bindings::Get(action);
        if (bind < 0) {
            res.sprite_key = MouseSpriteKey(bind);
            return res;
        }
        res.sprite_key = "keycap_circle";
        res.label = ShortKeyLabel(bind);
        return res;
    }

    res.sprite_key = "keycap_circle";
    res.label = "?";
    return res;
}

void DrawPrompts(std::span<const app::ButtonPrompt> prompts) {
    if (!g_assets_loaded || prompts.empty()) return;
    if (!ImGui::GetCurrentContext()) return;
    const auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

    auto* atlas = io.Fonts;
    auto* draw = ImGui::GetBackgroundDrawList();
    if (!draw || !atlas->TexID) return;

    const float aspect = app::Widescreen() ? app::TargetAspect() : (4.0f / 3.0f);
    const float viewH = std::min(io.DisplaySize.y, io.DisplaySize.x / aspect);
    const float viewW = viewH * aspect;
    const float originX = (io.DisplaySize.x - viewW) * 0.5f;
    const float originY = (io.DisplaySize.y - viewH) * 0.5f;

    // Keep all replacement icons locked inside the centered 4:3 safe area when widescreen is active.
    const float safeW = app::Widescreen() ? viewW * ((4.0f / 3.0f) / aspect) : viewW;
    const float safeX = originX + (viewW - safeW) * 0.5f;

    for (const auto& p : prompts) {
        if (p.binding.size() < 4 || p.binding[1] != ':') continue;
        const char ctxChar = p.binding[0];
        const size_t atPos = p.binding.find('@', 2);
        const std::string token = (atPos == std::string::npos)
            ? p.binding.substr(2)
            : p.binding.substr(2, atPos - 2);
        const uint32_t alpha = (atPos == std::string::npos)
            ? 255u
            : uint32_t(std::clamp(std::atoi(p.binding.c_str() + atPos + 1), 0, 255));
        if (alpha < 4) continue;

        // Dynamic Title Screen "PRESS START" prompt replacing the static bitmap/string.
        if (ctxChar == 'T') {
            const Device dev = ActiveDevice();
            ImFont* font = ImGui::GetFont();
            const float fsize = viewH * 0.032f;
            const float cx = safeX + p.x * safeW;
            const float cy = originY + p.y * viewH;
            const ImU32 fg = IM_COL32(235, 240, 245, alpha);
            const ImU32 sh = IM_COL32(0, 0, 0, alpha);
            if (dev == Device::KeyboardMouse) {
                const char* msg = "PRESS ENTER";
                const ImVec2 ext = font->CalcTextSizeA(fsize, 10000.0f, 0.0f, msg);
                const ImVec2 pos(cx - ext.x * 0.5f, cy - ext.y * 0.5f);
                draw->AddText(font, fsize, ImVec2(pos.x + 2.0f, pos.y + 2.0f), sh, msg);
                draw->AddText(font, fsize, pos, fg, msg);
            } else {
                const ResolvedPrompt rp = ResolveToken("start", false, false, false);
                const auto& pack = (dev == Device::PlayStation) ? g_ps : g_xbox;
                auto it = pack.find(rp.sprite_key);
                const char* prefix = "PRESS ";
                const ImVec2 preExt = font->CalcTextSizeA(fsize, 10000.0f, 0.0f, prefix);
                const float iconH = fsize * 1.35f;
                const float spAspect = (it != pack.end() && it->second.loaded && it->second.extent.y > 0.0f)
                    ? (it->second.extent.x / it->second.extent.y) : 1.0f;
                const float iconW = iconH * spAspect;
                const float totalW = preExt.x + (it != pack.end() && it->second.loaded ? iconW : 0.0f);
                const float startX = cx - totalW * 0.5f;
                const ImVec2 pos(startX, cy - preExt.y * 0.5f);
                draw->AddText(font, fsize, ImVec2(pos.x + 2.0f, pos.y + 2.0f), sh, prefix);
                draw->AddText(font, fsize, pos, fg, prefix);
                if (it != pack.end() && it->second.loaded) {
                    const Sprite& sp = it->second;
                    const ImVec2 i0(startX + preExt.x, cy - iconH * 0.5f);
                    const ImVec2 i1(i0.x + iconW, cy + iconH * 0.5f);
                    draw->AddImage(atlas->TexID, i0, i1, sp.uv0, sp.uv1, IM_COL32(255, 255, 255, alpha));
                }
            }
            continue;
        }

        const bool is_menu = (ctxChar == 'm');
        const bool is_pause_root = (ctxChar == 'p');
        const bool is_map = (ctxChar == 'M');
        const ResolvedPrompt rp = ResolveToken(token.c_str(), is_menu, is_pause_root, is_map);

        const auto& pack = rp.device == Device::Xbox360     ? g_xbox
                         : rp.device == Device::PlayStation ? g_ps
                                                            : g_kbm;
        auto it = pack.find(rp.sprite_key);
        if (it == pack.end() || !it->second.loaded) continue;
        const Sprite& sp = it->second;

        const float cellX = safeX + p.x * safeW;
        const float cellY = originY + p.y * viewH;
        const float cellW = p.width * safeW;
        const float cellH = p.height * viewH;
        // Preserve icon aspect ratio, slightly padded for crisp readability beside text.
        const float iconBox = std::max(cellH * 1.18f, std::min(cellW * 1.18f, cellH * 1.35f));
        const float spAspect = (sp.extent.y > 0.0f) ? (sp.extent.x / sp.extent.y) : 1.0f;
        float dw = iconBox;
        float dh = iconBox;
        if (spAspect >= 1.0f) {
            dh = dw / spAspect;
        } else {
            dw = dh * spAspect;
        }
        const float cx = cellX + cellW * 0.5f;
        const float cy = cellY + cellH * 0.5f;
        const ImVec2 p0(cx - dw * 0.5f, cy - dh * 0.5f);
        const ImVec2 p1(cx + dw * 0.5f, cy + dh * 0.5f);
        const ImU32 tint = IM_COL32(255, 255, 255, alpha);

        draw->AddImage(atlas->TexID, p0, p1, sp.uv0, sp.uv1, tint);

        // Dynamic text label centered inside keycap_circle.
        if (!rp.label.empty() && rp.device == Device::KeyboardMouse) {
            ImFont* font = ImGui::GetFont();
            float fsize = dh * (rp.label.size() <= 1 ? 0.58f : rp.label.size() == 2 ? 0.46f : 0.34f);
            ImVec2 ext = font->CalcTextSizeA(fsize, 10000.0f, 0.0f, rp.label.c_str());
            const float maxW = dw * 0.68f;
            if (ext.x > maxW && ext.x > 0.0f) {
                fsize *= maxW / ext.x;
                ext = font->CalcTextSizeA(fsize, 10000.0f, 0.0f, rp.label.c_str());
            }
            const ImVec2 tpos(cx - ext.x * 0.5f, cy - ext.y * 0.5f - dh * 0.04f);
            draw->AddText(font, fsize, ImVec2(tpos.x + 1.0f, tpos.y + 1.0f),
                          IM_COL32(16, 16, 20, alpha), rp.label.c_str());
            draw->AddText(font, fsize, tpos,
                          IM_COL32(243, 244, 246, alpha), rp.label.c_str());
        }
    }
}

std::string AdaptLocalizedText(const char* key, const char* /*original_text*/, const char* lang) {
    if (!key || ActiveDevice() != Device::KeyboardMouse) return {};
    const std::string_view k(key);
    const std::string_view lg(lang ? lang : "en");
    const bool fr = (lg == "fr");
    const bool de = (lg == "de");
    const bool it = (lg == "it");
    const bool es = (lg == "es");

    // Dynamic KB+M labels matching active Phase 6.5 bindings (for gameplay strings).
    const std::string aKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionA);
    const std::string xKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionX);
    const std::string ltKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionLT);
    const std::string rtKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionRT);
    const std::string scanKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionWhite);
    const std::string evmKey = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::ActionR3);
    const std::string dpadU = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::DpadUp);
    const std::string dpadD = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::DpadDown);
    const std::string dpadL = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::DpadLeft);
    const std::string dpadR = kbm_bindings::ActionBindingLabel(kbm_bindings::Action::DpadRight);
    const std::string moveLbl = MoveClusterLabel();

    // Keep icon-driven menu help strings (move_select_exit, elevator_help, menu_equip_help,
    // menu_map_help, menu_code_help, menu_objective_help, options_help, cmb_help, pick_help,
    // summary_help) on their original glyph codes so Font::DrawChar replaces every button
    // with crisp high-resolution Xbox / PlayStation / Keyboard-Mouse icons in exact original spacing.
    if (k == "scanner_help") {
        if (fr) return moveLbl + " Deplacer  Souris Viser  " + rtKey + " Scanner";
        if (de) return moveLbl + " Bewegen  Maus Sehen  " + rtKey + " Scannen";
        if (it) return moveLbl + " Muovi  Mouse Guarda  " + rtKey + " Scansiona";
        if (es) return moveLbl + " Mover  Raton Mirar  " + rtKey + " Escanear";
        return moveLbl + " Move  Mouse Look  " + rtKey + " Scan";
    }
    if (k == "scanner_obj_identified") {
        if (fr) return "OBJET IDENTIFIE ! " + rtKey + " pour scanner.";
        if (de) return "OBJEKT ERKANNT! " + rtKey + " zum Scannen.";
        if (it) return "OGGETTO IDENTIFICATO! " + rtKey + " per scansionare.";
        if (es) return "OBJETO IDENTIFICADO! " + rtKey + " para escanear.";
        return "OBJECT IDENTIFIED! Press " + rtKey + " to scan.";
    }
    if (k == "sniperevent_helptext") {
        if (fr) return moveLbl + "/Souris Viser  " + aKey + " Tirer/Verrouiller";
        if (de) return moveLbl + "/Maus Zielen  " + aKey + " Schiessen/Fixieren";
        if (it) return moveLbl + "/Mouse Mira  " + aKey + " Spara/Blocca";
        if (es) return moveLbl + "/Raton Apuntar  " + aKey + " Disparar/Fijar";
        return moveLbl + "/Mouse Aim  " + aKey + " Press: Shoot  Hold: Lock";
    }
    if (k == "howto_valve_desc") {
        if (fr) return "Appuyer sur W-D-S-A pour tourner la valve.";
        if (de) return "W-D-S-A druecken, um das Ventil zu drehen.";
        if (it) return "Premi W-D-S-A per girare la valvola.";
        if (es) return "Pulsa W-D-S-A para girar la valvula.";
        return "Rotate " + moveLbl + " (W-D-S-A) to operate valve.";
    }
    if (k == "howto_lever_desc") {
        if (fr) return "Alterner W et S pour actionner le levier.";
        if (de) return "W und S abwechseln, um den Hebel zu bewegen.";
        if (it) return "Alterna W e S per azionare la leva.";
        if (es) return "Alterna W y S para accionar la palanca.";
        return "Alternate W and S to operate lever.";
    }
    if (k == "howto_slotmachine_desc") {
        if (fr) return "Appuyer 3 fois sur " + aKey + " pour arreter les rouleaux.";
        if (de) return aKey + " dreimal drucken, um die Walzen zu stoppen.";
        if (it) return "Premi " + aKey + " tre volte per fermare i rulli.";
        if (es) return "Pulsa " + aKey + " tres veces para detener los rodillos.";
        return "Press " + aKey + " three times to stop wheels.";
    }
    if (k == "cb_press_to_activate") {
        if (fr) return "Appuyer sur " + aKey + " pour decrypter.";
        if (de) return aKey + " drucken zum Entschlusseln.";
        if (it) return "Premi " + aKey + " per decifrare.";
        if (es) return "Pulsa " + aKey + " para descifrar.";
        return "Press " + aKey + " to decrypt.";
    }
    if (k == "info_tvcontrol_desc2") {
        if (fr) return "Vision amelioree activee. " + evmKey + " pour activer/desactiver.";
        if (de) return "Erweiterte Sicht aktiviert. " + evmKey + " zum Umschalten.";
        if (it) return "Visione potenziata attiva. " + evmKey + " per attivarla.";
        if (es) return "Vision mejorada activa. " + evmKey + " para alternar.";
        return "Enhanced Vision Mode enabled. Press " + evmKey + " to toggle Enhanced Vision Mode.";
    }
    if (k == "info_desc_download2" || k == "info_desc_download2_xbox") {
        if (fr) return "Code Breaker active. Appuyer sur " + dpadR + " pour l'ouvrir.";
        if (de) return "Code Breaker aktiviert. " + dpadR + " drucken zum Offnen.";
        if (it) return "Code Breaker attivo. Premi " + dpadR + " per aprirlo.";
        if (es) return "Code Breaker activo. Pulsa " + dpadR + " para abrirlo.";
        return "Code Breaker Software Enabled. Press " + dpadR + " to activate Code Breaker Interface.";
    }
    if (k == "mcr_scandesc") {
        if (fr) return "Caisse en bois. Maintenir " + aKey + " et utiliser " + moveLbl + " pour pousser ou tirer.";
        if (de) return "Holzkiste. " + aKey + " halten und mit " + moveLbl + " schieben oder ziehen.";
        if (it) return "Cassa di legno. Tieni " + aKey + " e usa " + moveLbl + " per spingere o tirare.";
        if (es) return "Caja de madera. Manten " + aKey + " y usa " + moveLbl + " para empujar o tirar.";
        return "Container made of lightweight wood. Hold " + aKey + " and move with " + moveLbl + " to push or pull.";
    }
    if (k == "pst_intdesc_standby" || k == "pst_intdesc_standby_xbox" ||
        k == "psy_intdesc_pbg" || k == "psy_intdesc_pbg_xbox" ||
        k == "psy_intdesc_pcon" || k == "psy_intdesc_pcon_xbox") {
        if (fr) return "Pomper l'air (maintenir " + aKey + " et appuyer sur W-D-S-A).";
        if (de) return "Luft pumpen (" + aKey + " halten und W-D-S-A drucken).";
        if (it) return "Pompa aria (tieni " + aKey + " e premi W-D-S-A).";
        if (es) return "Bombear aire (manten " + aKey + " y pulsa W-D-S-A).";
        return "Pump air into Pneumatic System (hold " + aKey + " and press W-D-S-A).";
    }
    if (k == "mechvalve_scandesc" || k == "mechvalve_scandesc_xbox" ||
        k == "psy_scandesc_pbg" || k == "psy_scandesc_pcon" || k == "psy_scandesc_pcon_xbox") {
        if (fr) return "Maintenir " + aKey + " et appuyer sur W-D-S-A pour tourner la valve.";
        if (de) return aKey + " halten und W-D-S-A drucken, um das Ventil zu drehen.";
        if (it) return "Tieni " + aKey + " e premi W-D-S-A per girare la valvola.";
        if (es) return "Manten " + aKey + " y pulsa W-D-S-A para girar la valvula.";
        return "Uses air pressure to create mechanical movement. Hold " + aKey + " and press W-D-S-A to turn valve.";
    }
    if (k == "rookie_weapon_desc" || k == "rookie_weapon_desc_xbox") {
        if (fr) return "Maintenir " + rtKey + " pour viser, " + aKey + " pour tirer. Souris G/D pour changer de cible.";
        if (de) return rtKey + " halten zum Zielen, " + aKey + " zum Schiessen. Maus L/R wechselt das Ziel.";
        if (it) return "Tieni " + rtKey + " per mirare, " + aKey + " per sparare. Mouse S/D cambia bersaglio.";
        if (es) return "Manten " + rtKey + " para apuntar, " + aKey + " para disparar. Raton I/D cambia objetivo.";
        return "IRIS Combat Assistance indicates current target and accuracy. Hold " + rtKey +
               " to aim. Press " + aKey + " to shoot. Move Mouse left/right to switch targets.";
    }
    if (k == "rookie_interface_desc2") {
        return "Equipment (" + dpadL + "), Map (" + dpadU + "), Suggested Actions (" + dpadD + "), Code Breaker (" + dpadR + ").";
    }
    if (k == "rookie_wall_desc") {
        if (fr) return "Maintenir " + ltKey + " pres d'un mur pour se pencher. " + rtKey + " pour tourner le coin.";
        if (de) return ltKey + " an einer Wand halten zum Spahen. " + rtKey + " zum Um-die-Ecke-Gehen.";
        if (it) return "Tieni " + ltKey + " vicino a un muro per sbirciare. " + rtKey + " per girare l'angolo.";
        if (es) return "Manten " + ltKey + " junto a una pared para asomarte. " + rtKey + " para doblar la esquina.";
        return "Hold " + ltKey + " by a wall to peek around corners. Hold " + rtKey + " by a corner to turn around it.";
    }
    if (k == "rookie_combat_desc") {
        if (fr) return "Restez en mouvement pendant le combat. Appuyer sur " + xKey + " pour esquiver.";
        if (de) return "Im Kampf in Bewegung bleiben. " + xKey + " drucken zum Ausweichen.";
        if (it) return "Muoviti durante il combattimento. Premi " + xKey + " per schivare.";
        if (es) return "Muevete durante el combate. Pulsa " + xKey + " para esquivar.";
        return "Keep moving during combat to decrease enemy accuracy. Press " + xKey + " to evade.";
    }
    if (k == "rookie_scan_desc") {
        if (fr) return "Mode Scan IRIS (" + scanKey + "). Souris pour regarder. " + rtKey + " scanner, " + aKey + " viser.";
        if (de) return "IRIS-Scanmodus (" + scanKey + "). Maus zum Sehen. " + rtKey + " scannen, " + aKey + " zielen.";
        if (it) return "Modalita Scansione IRIS (" + scanKey + "). Mouse per guardare. " + rtKey + " scansiona, " + aKey + " mira.";
        if (es) return "Modo Escaneo IRIS (" + scanKey + "). Raton para mirar. " + rtKey + " escanear, " + aKey + " apuntar.";
        return "Toggle IRIS Scan Mode (" + scanKey + "). Move Mouse to look. Press " + rtKey + " to scan, " + aKey + " to aim.";
    }
    if (k == "rookie_shimmy_desc") {
        if (fr) return "Appuyer sur " + aKey + " pour sauter. Suspendu: " + moveLbl + " pour se deplacer.";
        if (de) return aKey + " drucken zum Springen. Hangend: " + moveLbl + " zum Hangeln.";
        if (it) return "Premi " + aKey + " per saltare. Appeso: " + moveLbl + " per spostarti.";
        if (es) return "Pulsa " + aKey + " para saltar. Colgado: " + moveLbl + " para desplazarte.";
        return "Press " + aKey + " to jump up and hang from ledge. While hanging: use " + moveLbl + " to shimmy.";
    }
    if (k == "rookie_ladder_desc") {
        if (fr) return moveLbl + " pour monter. Sur l'echelle: " + aKey + " pour glisser.";
        if (de) return moveLbl + " zum Klettern. Auf der Leiter: " + aKey + " zum Rutschen.";
        if (it) return moveLbl + " per salire. Sulla scala: " + aKey + " per scivolare.";
        if (es) return moveLbl + " para subir. En la escalera: " + aKey + " para deslizar.";
        return "Use " + moveLbl + " to climb ladders. While climbing: press " + aKey + " to slide.";
    }
    if (k == "rookie_stealth_desc") {
        if (fr) return "Approchez par derriere (maintenir " + ltKey + ") et appuyez sur " + aKey + " pour neutraliser.";
        if (de) return "Von hinten anschleichen (" + ltKey + " halten) und " + aKey + " drucken.";
        if (it) return "Avvicinati da dietro (tieni " + ltKey + ") e premi " + aKey + " per neutralizzare.";
        if (es) return "Acercate por detras (manten " + ltKey + ") y pulsa " + aKey + " para neutralizar.";
        return "Sneak up on enemies from behind (hold " + ltKey + ") and press " + aKey + " to neutralize them silently.";
    }
    if (k == "item_codebreaker_desc" || k == "item_codebreaker_desc_xbox") {
        return "Advanced algorithmic analyzer used to break Code Key Sequences. Press " + dpadR + " to open Code Breaker Interface.";
    }
    if (k == "item_iris_desc_xbox") {
        return "Intelligent Realtime Information Scanner v1.07. Interfaces: " + dpadL + "/" + dpadU + "/" + dpadD + "/" + dpadR + ". Scan Mode: " + scanKey + ".";
    }
    if (k == "controller_removed_xbox") {
        if (fr) return "Manette deconnectee. Reconnectez-la ou utilisez Clavier/Souris.";
        if (de) return "Controller getrennt. Neu verbinden oder Tastatur/Maus nutzen.";
        if (it) return "Controller scollegato. Ricollegalo o usa Tastiera/Mouse.";
        if (es) return "Mando desconectado. Reconectalo o usa Teclado/Raton.";
        return "Controller disconnected. Reconnect controller or use Keyboard/Mouse.";
    }
    return {};
}

}  // namespace prompt_icons
