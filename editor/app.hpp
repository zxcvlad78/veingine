#pragma once
#include "veingine/level/document.hpp"
#include "veingine/assets/catalog.hpp"
#include "editor_ui.hpp"
#include "theme.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include "viewport.hpp"
#include <sys/stat.h>
namespace veingine::editor {
constexpr uint32_t default_object_limit = 128, default_history_limit = 128, theme_limit = 32;
constexpr size_t entry_capacity = 512;
struct ThemeEntry {
    Theme theme;
    char filename[256];
};
struct PendingAssetChoice {
    schema::AssetReferenceLease lease{};
    uint64_t generation{}, revision{};
    veingine::level::ObjectId selected{};
    Field focus{};
    char path[entry_capacity]{}, entry[entry_capacity]{};
    bool accepted{};
};
struct SaveConfirmation {
    char path[entry_capacity]{};
    uint64_t generation{},revision{};
    struct stat target{};
};
struct App {
    platform::Window window{};
    graphics::Texture font_texture{};
    ui::UiFontAtlas atlas{};
    ui_gl::UiGlRenderer gl_ui{};
    veingine::level::Document *doc{};
    veingine::schema::SchemaFile *schemas{};
    veingine::assets::AssetCatalog *assets{};
    const char *asset_root{};
    uint32_t max_assets{}, asset_depth{};
    ActionKind active_tool{};
    Viewport *viewport{};
    ViewportRuntime runtimes[2]{}; // current and staging document companions
    uint32_t runtime_index{};
    PendingAssetChoice asset_choice{};
    EditorUi *ui{};
    ThemeEntry themes[theme_limit]{};
    const char *theme_names[theme_limit]{};
    uint32_t theme_count{}, theme_index{}, max_objects{}, history{};
    veingine::level::ObjectId selected{};
    Field focus{};
    char entry[entry_capacity]{}, original_entry[entry_capacity]{}, document_path[entry_capacity]{},
        draft_path[entry_capacity]{}, status[256]{};
    SaveConfirmation save_confirmation{};
    size_t cursor{};
    bool all_selected{}, running{true}, dirty_close{}, has_layout{}, theme_menu{}, asset_menu{};
    uint32_t previous_failed{}, previous_reload_failed{};
    ActionKind pending{};
    uint64_t saved_content_state{};
    ui::UiRect last_view{};
    int last_pixel_w{}, last_pixel_h{};
};

veingine::level::Document *create_document(const App &);
void message(App &, const char *);
bool copy(char *, size_t, const char *);
bool join(char *, size_t, const char *, const char *);
bool catalog(App &, const char *dir, const char *chosen);
bool build_font(App &, const char *path);
bool switch_theme(App &, uint32_t index);
bool dirty(const App &);
bool changed_ok(App &, bool, const char *good, const char *fail);
void close_field(App &);
bool parse_u64(const char *, uint64_t *);
void begin_field(App &, Field);
void insert_text(App &, const char *);
bool apply_field(App &);
bool inside(ui::UiRect, float x, float y);
void cancel_asset_choice(App &);
void poll_asset_choice(App &);
void act(App &, Action, const ui::UiInput &, graphics::RenderError &);
void key(App &, const SDL_KeyboardEvent &, graphics::RenderError &);
bool snapshot(int w, int h, const char *path, graphics::RenderError &);
void cleanup(App &);
bool smoke_input_events(App &);
bool smoke_step(App &, int frame, ui::UiInput *, graphics::RenderError &, uint32_t initial_count,
                veingine::level::ObjectId first);
} // namespace veingine::editor
