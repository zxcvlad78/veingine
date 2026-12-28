#pragma once
#include "view.hpp"
#include "mount.hpp"
#include "../../examples/ui_input.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include "veingine/graphics/texture.hpp"
namespace veingine::tools::viewer {
struct Options {MaterialPreviewKinds material_kinds{};const char *pack{},*font{},*font_file{},*smoke{},*capture{},*switch_key{},*ops_root{},*ops_capture{},*picker_capture{},*list_capture{},*rig_key{},*wrong_rig_key{},*convert_root{},*convert_capture{},*atlas_key{},*wrong_atlas_key{},*bad_clip_key{},*material_invalid_key{},*material_missing_key{};};
struct App {
    MaterialPreviewKinds material_kinds{};
    platform::Window window{};platform::WindowError window_error{};graphics::RenderError error{};
    Mount *mount{};ui::UiFontAtlas font{};graphics::Texture font_texture{};ui_gl::UiGlRenderer renderer{};
    ui::UiContext *ctx{};Browser empty_browser{};Preview empty_preview{};View view{};PackageJob package_job{};
    examples::UiEventState input{};
    int w{},h{},pw{},ph{};
    uint64_t preview_ns{};bool window_focused{};
};
bool init(App &,const Options &);
void cleanup(App &);
bool sizes(App &);
ui::UiRect viewport(const App &);
bool dispatch(App &,const ui::UiInput &);
bool draw(App &);
bool interactive(App &);
bool smoke(App &,const Options &);
bool material_smoke(App &,const Options &);
}
