#include "app/app.h"
#include "controller_settings.h"
#include "display_menu.h"
#include "kbm_bindings.h"
#include "mouse_camera.h"
#include "native_options.h"
#include "prompt_icons.h"
#include "typography.h"

namespace {
void LoadAllSettings(const void* table) {
    native_options::LoadGameSettings(table);
    mouse_camera::LoadSettings(table);
    controller_settings::LoadSettings(table);
    kbm_bindings::Load(table);
}
void SaveAllSettings(void* table) {
    native_options::SaveGameSettings(table);
    mouse_camera::SaveSettings(table);
    controller_settings::SaveSettings(table);
    kbm_bindings::Save(table);
}
}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Headhunter: Redemption",     // window and splash
    .short_title = L"Headhunter: Redemption", // message boxes
    .name = L"headhunter",                   // window classes, crash dumps, handover event
    .log = "headhunter",                    // log file prefix
    .settings = "settings.toml",            // in userdata beside the exe
    .splash = L"splash",                    // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "HeadhunterRedemption"}},  // each recompiled xbe and its exe, for title launches
    .options = {{"fps_counter", &display_menu::fpsCounter, nullptr}},
    .load = LoadAllSettings,                // reads more from the settings file's toml::table
    .save = SaveAllSettings,                // writes more into it
    .init = display_menu::Initialize,
    .loaded = nullptr,                      // image in memory, before its entry point runs
    .window = [](void*) { prompt_icons::LoadAssets(); },  // the game window is up
    .message = nullptr,                     // window messages first; true takes it
    .ui = display_menu::Draw,
    .pad = display_menu::FilterPad,
    .rumble = controller_settings::FilterRumble,
    .take_button_prompts = prompt_icons::TakePrompts,
    .draw_button_prompts = prompt_icons::DrawPrompts,
    .host_aspect = [] { return app::Widescreen() ? app::TargetAspect() : 0.f; },
    .preserve_guest_vs_constants = true,
    .post_process_on_swap = true,
    .language = native_options::XboxLanguageId,
    .preparation_header = "Headhunter: Redemption",
    .preparation_title = "Headhunter: Redemption",
};

namespace {
struct HeadhunterShaderHooks final : gpu::ShaderHooks {
    uint8_t TextureFlags(const gpu::State& s, int stage, const gpu::TextureDesc& d) const override {
        return typography::Classify(s, stage, d);
    }

    std::string Fetched(const gpu::TexInfo& tex, int stage) const override {
        return typography::Reconstruct(tex, stage);
    }
};

const HeadhunterShaderHooks kShaderHooks;
const bool kShaderHooksInstalled = [] {
    gpu::g_shader_hooks = &kShaderHooks;
    return true;
}();
}  // namespace
