// Standalone pad regression. Run with ctest -R hh_display_input.
#include "../src/game/display_menu.cpp"
#include <cassert>
#include <cstdlib>

// Phase 8.7 removed the overlay. Only native binding capture suppresses pads.
namespace native_options {
static bool capturing = false;
bool IsCapturing() { return capturing; }
}

int main() {
    using namespace display_menu;
    const input::Pad held{.connected = true, .buttons = 16, .analog = {255, 255}, .lx = 20000};
    const input::Pad neutral{.connected = true};
    auto poll = [](int port, input::Pad pad) {
        FilterPad(port, pad);
        return pad;
    };
    assert(poll(0, held) == held);
    native_options::capturing = true;
    for (int port = 0; port < 4; ++port) {
        assert(poll(port, held) == neutral);
        assert(poll(port, {}) == input::Pad{});
    }
    native_options::capturing = false;
    for (int port = 0; port < 4; ++port) {
        assert(poll(port, held) == held);
        assert(poll(port, neutral) == neutral);
    }
}

// No desktop events or log sink in the standalone pad regression.
namespace input {
bool ControlActive(int, bool) { return false; }
void SetRelativeMouseRequested(bool) {}
bool ConsumeMouseDelta(float& dx, float& dy) { dx = dy = 0; return false; }
float ConsumeMouseWheel() { return 0; }
}
namespace logx {
void Write(Level, const char*, ...) {}
}

#ifdef _WIN32
// lld-link requires these references even for discarded menu and drawing code.
namespace app {
Settings& Get() { std::abort(); }
DisplayApplyResult LastDisplayApply() { std::abort(); }
void ApplyDisplay() { std::abort(); }
void Save() { std::abort(); }
Mode Output() { std::abort(); }
}
namespace input {
void SetDesktopBindings(const DesktopBindings&) { std::abort(); }
}
namespace ImGui {
ImGuiIO& GetIO() { std::abort(); }
ImDrawList* GetForegroundDrawList() { std::abort(); }
ImFont* GetFont() { std::abort(); }
}
void ImDrawList::AddRectFilled(const ImVec2&, const ImVec2&, ImU32, float, ImDrawFlags) { std::abort(); }
void ImDrawList::AddText(ImFont*, float, const ImVec2&, ImU32, const char*, const char*, float, const ImVec4*) {
    std::abort();
}
#endif
