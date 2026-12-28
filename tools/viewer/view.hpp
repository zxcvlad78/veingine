#pragma once
#include "model.hpp"
#include "preview.hpp"
#include "package_panel.hpp"
#include "skinned_panel.hpp"
#include "atlas_panel.hpp"
#include "../common/ui_widgets.hpp"
#include "../path_picker/picker.hpp"
#include "veingine/ui/tree.hpp"

namespace veingine::tools::viewer {
inline constexpr uint32_t max_visible_rows=64;

enum class ViewMode {browse,package,conversion};
struct View {
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiComponents ids{};
    const ui::UiFont *font{};
    Browser *browser{};
    Preview *preview{};
    tools::widgets::Palette colors{};
    ecs::EcsEntity root{},browse_body{},browse_tab{},package_tab{},conversion_tab{},search{},summary{},list{},list_bar{},rows[max_visible_rows]{},previous{},next{},
        heading{},key{},meta{},status{},preview_frame{},image{};
    uint64_t row_binds{},layout_passes{};
    char query[256]{},summary_text[128]{},meta_text[128]{},status_text[128]{};
    PackagePanel packages{};
    SkinnedPanel skinned{};
    AtlasPanel atlas{};
    path_picker::Picker picker{};
    ViewMode mode{};
    bool dirty=true,orbit_drag{};
    ui::UiPoint orbit_mouse{};
};
bool view_create(View *,const ui::UiFont *,Browser *,Preview *);
void view_destroy(View *);
bool view_layout(View &,ui::UiRect);
bool view_input(View &,const ui::UiInput &);
// Rebind every borrowed string and image token before previous mount destruction.
bool view_install_mount(View &,Browser *,Preview *,const char *path);
}
