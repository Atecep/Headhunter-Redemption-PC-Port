#include "kbm_bindings.h"

#include "core/desktop_input.h"
#include <SDL3/SDL.h>
#include <toml++/toml.hpp>

#include <array>
#include <mutex>

namespace kbm_bindings {
namespace {

struct SlotMeta {
    const char* key;
    const char* label;
    int default_binding;
};

constexpr std::array<SlotMeta, kCount> kMeta = {{
    {"move_forward",  "Move Forward",       SDL_SCANCODE_W},
    {"move_backward", "Move Backward",      SDL_SCANCODE_S},
    {"move_left",     "Move Left",          SDL_SCANCODE_A},
    {"move_right",    "Move Right",         SDL_SCANCODE_D},
    {"walk_slow",     "Walk Slowly",        SDL_SCANCODE_LSHIFT},
    {"action_a",      "Interact / Fire",    SDL_SCANCODE_E},
    {"action_b",      "Melee / Throw",      SDL_SCANCODE_X},
    {"action_x",      "Evade / Roll",       SDL_SCANCODE_SPACE},
    {"action_y",      "Cancel",             SDL_SCANCODE_Q},
    {"action_black",  "Swap Weapon",        SDL_SCANCODE_R},
    {"action_white",  "IRIS Scanner",       SDL_SCANCODE_F},
    {"action_lt",     "Crouch / Stealth",   SDL_SCANCODE_LCTRL},
    {"action_rt",     "Ready / Aim",        -SDL_BUTTON_RIGHT},
    {"action_r3",     "Enhanced Vision",    SDL_SCANCODE_V},
    {"dpad_up",       "Map",                SDL_SCANCODE_M},
    {"dpad_down",     "Objectives",         SDL_SCANCODE_J},
    {"dpad_left",     "Equipment",          SDL_SCANCODE_TAB},
    {"dpad_right",    "Code Breaker",       SDL_SCANCODE_B},
    {"action_start",  "Pause",              SDL_SCANCODE_ESCAPE},
    {"action_back",   "Secondary",          SDL_SCANCODE_BACKSPACE},
}};

std::mutex g_lock;
std::array<int, kCount> g_bindings = [] {
    std::array<int, kCount> a{};
    for (int i = 0; i < kCount; ++i) a[size_t(i)] = kMeta[size_t(i)].default_binding;
    return a;
}();

}  // namespace

int DefaultBinding(Action action) {
    const int i = int(action);
    return (i >= 0 && i < kCount) ? kMeta[size_t(i)].default_binding : 0;
}

int Get(Action action) {
    const int i = int(action);
    if (i < 0 || i >= kCount) return 0;
    std::lock_guard lock(g_lock);
    return g_bindings[size_t(i)];
}

int Set(Action action, int binding) {
    const int idx = int(action);
    if (idx < 0 || idx >= kCount || (binding != 0 && !IsBindable(binding))) return -1;
    std::lock_guard lock(g_lock);
    const int old = g_bindings[size_t(idx)];
    if (old == binding) return -1;

    int conflict = -1;
    if (binding != 0) {
        for (int i = 0; i < kCount; ++i) {
            if (i != idx && g_bindings[size_t(i)] == binding) {
                conflict = i;
                g_bindings[size_t(i)] = old; // clean swap on conflict
                break;
            }
        }
    }
    g_bindings[size_t(idx)] = binding;
    return conflict;
}

void Reset(Action action) {
    Set(action, DefaultBinding(action));
}

void ResetAll() {
    std::lock_guard lock(g_lock);
    for (int i = 0; i < kCount; ++i) g_bindings[size_t(i)] = kMeta[size_t(i)].default_binding;
}

bool IsDefault(Action action) {
    return Get(action) == DefaultBinding(action);
}

const char* ActionKey(Action action) {
    const int i = int(action);
    return (i >= 0 && i < kCount) ? kMeta[size_t(i)].key : "";
}

const char* ActionLabel(Action action) {
    const int i = int(action);
    return (i >= 0 && i < kCount) ? kMeta[size_t(i)].label : "";
}

const char* BindingLabel(int binding) {
    if (binding == 0) return "Unbound";
    if (binding < 0) {
        switch (-binding) {
        case SDL_BUTTON_LEFT:   return "LMB";
        case SDL_BUTTON_RIGHT:  return "RMB";
        case SDL_BUTTON_MIDDLE: return "MMB";
        case SDL_BUTTON_X1:     return "Mouse 4";
        case SDL_BUTTON_X2:     return "Mouse 5";
        default:                return "Mouse";
        }
    }
    switch (binding) {
    case SDL_SCANCODE_SPACE:     return "Space";
    case SDL_SCANCODE_LCTRL:     return "Left Ctrl";
    case SDL_SCANCODE_RCTRL:     return "Right Ctrl";
    case SDL_SCANCODE_LSHIFT:    return "Left Shift";
    case SDL_SCANCODE_RSHIFT:    return "Right Shift";
    case SDL_SCANCODE_LALT:      return "Left Alt";
    case SDL_SCANCODE_RALT:      return "Right Alt";
    case SDL_SCANCODE_ESCAPE:    return "Escape";
    case SDL_SCANCODE_RETURN:    return "Enter";
    case SDL_SCANCODE_TAB:       return "Tab";
    case SDL_SCANCODE_BACKSPACE: return "Backspace";
    case SDL_SCANCODE_UP:        return "Up";
    case SDL_SCANCODE_DOWN:      return "Down";
    case SDL_SCANCODE_LEFT:      return "Left";
    case SDL_SCANCODE_RIGHT:     return "Right";
    default: {
        const char* name = SDL_GetScancodeName(SDL_Scancode(binding));
        return (name && name[0]) ? name : "?";
    }
    }
}

const char* ActionBindingLabel(Action action) {
    return BindingLabel(Get(action));
}

input::DesktopBindings ToDesktopBindings() {
    std::lock_guard lock(g_lock);
    auto b = [&](Action a) { return g_bindings[size_t(a)]; };
    return input::DesktopBindings{
        .buttons = {b(Action::DpadUp), b(Action::DpadDown), b(Action::DpadLeft), b(Action::DpadRight),
                    b(Action::ActionStart), b(Action::ActionBack), 0, b(Action::ActionR3)},
        .analog = {b(Action::ActionA), b(Action::ActionB), b(Action::ActionX), b(Action::ActionY),
                   b(Action::ActionBlack), b(Action::ActionWhite), b(Action::ActionLT), b(Action::ActionRT)},
        .left_stick = {b(Action::MoveFwd), b(Action::MoveBack), b(Action::MoveLeft), b(Action::MoveRight)},
    };
}

void Load(const void* toml_table) {
    std::lock_guard lock(g_lock);
    for (int i = 0; i < kCount; ++i) g_bindings[size_t(i)] = kMeta[size_t(i)].default_binding;
    if (!toml_table) return;
    const auto& root = *static_cast<const toml::table*>(toml_table);
    const auto* tbl = root["keyboard_bindings"].as_table();
    if (!tbl) return;

    std::array<int, kCount> next = g_bindings;
    for (int i = 0; i < kCount; ++i) {
        if (auto v = (*tbl)[kMeta[size_t(i)].key].value<int64_t>()) {
            const int code = int(*v);
            if (code == 0 || IsBindable(code)) next[size_t(i)] = code;
        }
    }
    g_bindings = next;
}

void Save(void* toml_table) {
    if (!toml_table) return;
    auto& root = *static_cast<toml::table*>(toml_table);
    std::array<int, kCount> snap;
    {
        std::lock_guard lock(g_lock);
        snap = g_bindings;
    }
    toml::table tbl;
    for (int i = 0; i < kCount; ++i) {
        tbl.insert_or_assign(kMeta[size_t(i)].key, int64_t(snap[size_t(i)]));
    }
    root.insert_or_assign("keyboard_bindings", std::move(tbl));
}

bool IsBindable(int binding) {
    if (binding < 0) return binding >= -SDL_BUTTON_X2;
    return binding > 0 && binding < SDL_SCANCODE_COUNT;
}

}  // namespace kbm_bindings
