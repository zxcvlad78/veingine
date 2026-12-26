#include "veingine/renderer3d/components.hpp"
#include "app.hpp"
#include "veingine/graphics/device.hpp"
#include <dirent.h>
#include <errno.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::editor {
void message(App &a, const char *s) { snprintf(a.status, sizeof(a.status), "%s", s); }
bool copy(char *dst, size_t cap, const char *s) {
    if (!s || strlen(s) >= cap)
        return false;
    memcpy(dst, s, strlen(s) + 1);
    return true;
}
bool join(char *dst, size_t cap, const char *dir, const char *name) {
    if (!dir || !name || !*dir)
        return false;
    size_t len = strlen(dir);
    int n = snprintf(dst, cap, "%s%s%s", dir, dir[len - 1] == '/' ? "" : "/", name);
    return n >= 0 && size_t(n) < cap;
}
static bool suffix(const char *s, const char *tail) {
    size_t n = strlen(s), m = strlen(tail);
    return n >= m && !strcmp(s + n - m, tail);
}
static int theme_order(const void *x, const void *y) {
    return strcmp(static_cast<const ThemeEntry *>(x)->filename, static_cast<const ThemeEntry *>(y)->filename);
}
bool catalog(App &a, const char *dir, const char *chosen) {
    auto *d = opendir(dir);
    if (!d) {
        fprintf(stderr, "Theme directory: %s\n", dir);
        return false;
    }
    while (auto *entry = readdir(d)) {
        if (!suffix(entry->d_name, ".theme"))
            continue;
        if (a.theme_count == theme_limit) {
            closedir(d);
            fprintf(stderr, "Theme limit exceeded\n");
            return false;
        }
        char path[PATH_MAX];
        ThemeError e{};
        ThemeEntry t{};
        if (!join(path, sizeof(path), dir, entry->d_name) ||
            !copy(t.filename, sizeof(t.filename), entry->d_name))
            continue;
        if (!theme_load(path, &t.theme, &e)) {
            fprintf(stderr, "%s:%u: %s\n", path, e.line, e.message);
            continue;
        }
        a.themes[a.theme_count++] = t;
    }
    closedir(d);
    qsort(a.themes, a.theme_count, sizeof(ThemeEntry), theme_order);
    if (!a.theme_count)
        return false;
    const char *want = chosen ? chosen : "adwaita-dark.theme";
    for (uint32_t i = 0; i < a.theme_count; ++i) {
        if (!strcmp(want, a.themes[i].filename) || !strcmp(want, a.themes[i].theme.name)) {
            a.theme_index = i;
            return true;
        }
    }
    if (!chosen) {
        fprintf(stderr, "Default Adwaita Dark is absent; select --theme explicitly\n");
        return false;
    }
    ThemeError e{};
    ThemeEntry t{};
    if (a.theme_count == theme_limit || !theme_load(chosen, &t.theme, &e)) {
        fprintf(stderr, "Theme: %s\n", e.message);
        return false;
    }
    const char *base = strrchr(chosen, '/');
    base = base ? base + 1 : chosen;
    if (!copy(t.filename, sizeof(t.filename), base))
        return false;
    a.theme_index = a.theme_count;
    a.themes[a.theme_count++] = t;
    return true;
}
bool build_font(App &a, const char *path) {
    FcConfig *fc = nullptr;
    FcPattern *match = nullptr;
    if (!path) {
        fc = FcInitLoadConfigAndFonts();
        FcPattern *p = fc ? FcNameParse(reinterpret_cast<const FcChar8 *>("Adwaita Sans")) : nullptr;
        if (p) {
            FcConfigSubstitute(fc, p, FcMatchPattern);
            FcDefaultSubstitute(p);
            FcResult r;
            match = FcFontMatch(fc, p, &r);
            FcPatternDestroy(p);
        }
        FcChar8 *f = nullptr;
        if (match && FcPatternGetString(match, FC_FILE, 0, &f) == FcResultMatch)
            path = reinterpret_cast<const char *>(f);
    }
    const ui::UiCodepointRange ranges[] = {{32, 126}, {0x400, 0x4ff}, {0x2022, 0x2022}, {0x2212, 0x2212}};
    bool ok = path && ui::ui_font_build(&a.atlas, {path, 24, 1024, 512, 512, ranges, 4, '?'}) == ui::UI_OK;
    if (ok)
        fprintf(stdout, "Editor font: %s\n", path);
    if (match)
        FcPatternDestroy(match);
    if (fc)
        FcConfigDestroy(fc);
    return ok;
}
bool switch_theme(App &a, uint32_t index) {
    if (index >= a.theme_count)
        return false;
    for (uint32_t i = 0; i < a.theme_count; ++i)
        a.theme_names[i] = a.themes[i].theme.name;
    EditorUi *ui = editor_ui_create({a.max_objects,
                                     &a.atlas.font,
                                     &a.themes[index].theme,
                                     a.font_texture.id,
                                     {.5f / a.atlas.width, .5f / a.atlas.height},
                                     a.theme_names,
                                     a.theme_count,
                                     index,
                                     a.doc,
                                     veingine::assets::asset_catalog_paths(a.assets),
                                     veingine::assets::asset_catalog_count(a.assets)});
    if (!ui)
        return false;
    int w{}, h{}, pw{}, ph{};
    if (!platform::window_sizes(a.window, &w, &h, &pw, &ph) || !editor_ui_layout(ui, w, h) ||
        editor_ui_viewport(ui).width < 64 || editor_ui_viewport(ui).height < 64) {
        editor_ui_destroy(ui);
        return false;
    }
    if (!viewport_set_theme(a.viewport, a.themes[index].theme.palette)) {
        editor_ui_destroy(ui);
        return false;
    }
    editor_ui_tool(ui, a.active_tool);
    editor_ui_destroy(a.ui);
    a.ui = ui;
    a.theme_index = index;
    a.theme_menu = false;
    a.asset_menu = false;
    a.has_layout = false;
    close_field(a);
    return true;
}
bool dirty(const App &a) { return veingine::level::document_content_state(a.doc) != a.saved_content_state; }
bool changed_ok(App &a, bool success, const char *good, const char *fail) {
    message(a, success ? good : fail);
    if (a.selected) {
        veingine::level::Object o{};
        if (!veingine::level::document_get(a.doc, a.selected, &o))
            a.selected = 0;
    }
    return success;
}
veingine::level::Document *create_document(const App &a) {
    uint32_t count{};
    const veingine::schema::Schema *schemas = a.schemas ? veingine::schema::schema_file_data(a.schemas, &count) : nullptr;
    const uint32_t authored = veingine::level::document_authored_archetype_capacity(a.max_objects, schemas, count);
    // The viewport can add a runtime MeshRenderer to any authored signature.
    if (!authored || authored > UINT32_MAX - 4)
        return nullptr;
    return veingine::level::document_create(a.max_objects, a.history, 2, veingine::renderer3d::runtime_component_count, authored + 4, schemas, count);
}
static bool new_doc(App &a, graphics::RenderError &err) {
    auto *d = create_document(a);
    if (!d)
        return false;
    // Keep authored scene and history alive until the candidate viewport binds.
    const uint32_t candidate_index=a.runtime_index^1u;
    auto &runtime=a.runtimes[candidate_index];
    runtime={};
    if (!viewport_bind(a.viewport, d, &runtime, &err)) {
        veingine::level::document_destroy(d);
        runtime={};
        return false;
    }
    veingine::level::document_destroy(a.doc);
    a.runtimes[a.runtime_index]={};
    a.runtime_index=candidate_index;
    a.doc = d;
    a.selected = 0;
    a.previous_failed = 0;
    a.document_path[0] = a.draft_path[0] = 0;
    a.save_confirmation={};
    a.saved_content_state = veingine::level::document_content_state(d);
    a.dirty_close = false;
    close_field(a);
    a.has_layout = false;
    return true;
}
static bool confirm_discard(App &a, ActionKind kind) {
    if (!dirty(a))
        return true;
    if (a.pending == kind) {
        a.pending = ActionKind::none;
        return true;
    }
    a.pending = kind;
    message(a, "Unsaved changes. Repeat this action to discard them.");
    return false;
}
static bool same_target(const struct stat &a,const struct stat &b){
    return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
           a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
           a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec&&
           a.st_mode==b.st_mode;
}
static void save_scene(App &a,ActionKind action){
    const bool save_as=action==ActionKind::save_as||!a.document_path[0];
    const char *target=save_as?a.draft_path:a.document_path;
    if(!*target){
        begin_field(a,Field::file);
        message(a,"Enter a scene file path, then Save As (or Save for an untitled scene)");
        return;
    }
    const bool different=!a.document_path[0]||strcmp(target,a.document_path);
    bool create_new=false;
    if(different){
        struct stat info{};
        if(lstat(target,&info)==0){
            if(!S_ISREG(info.st_mode)){
                a.pending=ActionKind::none;a.save_confirmation={};
                message(a,"Save As rejected: target is not a regular file");return;
            }
            auto &confirm=a.save_confirmation;
            const auto generation=veingine::level::document_world_generation(a.doc);
            const auto revision=veingine::level::document_revision(a.doc);
            if(a.pending!=action||strcmp(confirm.path,target)||confirm.generation!=generation||
               confirm.revision!=revision||!same_target(confirm.target,info)){
                confirm={};
                if(!copy(confirm.path,sizeof(confirm.path),target))return;
                confirm.target=info;confirm.generation=generation;confirm.revision=revision;
                a.pending=action;
                message(a,action==ActionKind::save_as?
                    "Save As target exists. Repeat Save As to replace it.":
                    "Target exists. Repeat Save to replace it.");
                return;
            }
        }else if(errno==ENOENT)create_new=true;
        else{
            a.pending=ActionKind::none;a.save_confirmation={};
            message(a,"Save As target could not be inspected");return;
        }
    }
    a.pending=ActionKind::none;a.save_confirmation={};
    const bool ok=create_new?veingine::level::document_save_new(a.doc,target):
                              veingine::level::document_save(a.doc,target);
    if(!ok){message(a,"Save failed; previous file unchanged");return;}
    // Only publish the new working path after the file publication succeeds.
    if(different)copy(a.document_path,sizeof(a.document_path),target);
    a.saved_content_state=veingine::level::document_content_state(a.doc);
    a.dirty_close=false;
    message(a,different?"Scene saved as new working file":
             strcmp(a.document_path,a.draft_path)?"Current scene saved; Open / Save As path unchanged":"Scene saved");
}
bool inside(ui::UiRect r, float x, float y) {
    return r.width > 0 && r.height > 0 && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}
void cancel_asset_choice(App &a){
    viewport_asset_release(a.viewport,&a.asset_choice.lease);
    a.asset_choice={};
}
void poll_asset_choice(App &a){
    auto &choice=a.asset_choice;
    if(!choice.lease.handle.generation||choice.accepted)return;
    if(!a.doc||choice.generation!=veingine::level::document_world_generation(a.doc)||
        choice.revision!=veingine::level::document_revision(a.doc)||choice.selected!=a.selected||
        choice.focus!=a.focus||strcmp(choice.entry,a.entry)){
        cancel_asset_choice(a);
        message(a,"Asset assignment canceled: selection or property changed");
        return;
    }
    uint32_t schema_index{},property_index{};
    const auto *descriptor=editor_ui_property_at(a.ui,a.focus,&schema_index,&property_index)?
        veingine::level::document_schema(a.doc,schema_index):nullptr;
    if(!descriptor||property_index>=descriptor->property_count){
        cancel_asset_choice(a);
        message(a,"Asset assignment canceled: property unavailable");
        return;
    }
    const auto result=viewport_asset_poll(a.viewport,descriptor->properties[property_index],choice.path,choice.lease);
    if(result.status==schema::AssetReferenceStatus::waiting)return;
    if(result.status!=schema::AssetReferenceStatus::ok){
        cancel_asset_choice(a);
        message(a,"Asset could not be decoded by the selected resource loader; property unchanged");
        return;
    }
    if(!copy(a.entry,sizeof(a.entry),choice.path)){cancel_asset_choice(a);return;}
    a.cursor=strlen(a.entry);a.all_selected=false;
    if(!apply_field(a)){
        copy(a.entry,sizeof(a.entry),choice.entry);
        a.cursor=strlen(a.entry);
        cancel_asset_choice(a);
        return;
    }
    // The following scene draw can retain the same ready asset, avoiding
    // release/redecode between validated assignment and renderer binding.
    choice.accepted=true;
}
void act(App &a, Action action, const ui::UiInput &in, graphics::RenderError &error) {
    if (a.theme_menu && action.kind != ActionKind::theme && action.kind != ActionKind::theme_choose) {
        if (action.kind != ActionKind::none || in.left_released) {
            a.theme_menu = false;
            editor_ui_theme_menu(a.ui, false);
        }
        return;
    }
    if (a.asset_menu && action.kind != ActionKind::assets && action.kind != ActionKind::asset_choose &&
        action.kind != ActionKind::refresh_assets && action.kind != ActionKind::reload_meshes) {
        if (action.kind != ActionKind::none || in.left_released) {
            a.asset_menu = false;
            editor_ui_asset_menu(a.ui, false);
        }
        return;
    }
    if (action.kind == ActionKind::none)
        return;
    if(action.kind!=ActionKind::asset_choose)cancel_asset_choice(a);
    if (viewport_gizmo_active(a.viewport))
        viewport_gizmo_end(a.viewport, a.doc, false);
    if (action.kind != a.pending){
        a.pending = ActionKind::none;
        a.save_confirmation={};
    }
    if(a.focus==Field::file&&(action.kind==ActionKind::open||action.kind==ActionKind::save||action.kind==ActionKind::save_as)
       &&!apply_field(a))return;
    if (action.kind != ActionKind::field && action.kind != ActionKind::assets &&
        action.kind != ActionKind::asset_choose && a.focus != Field::none)
        close_field(a);
    const uint64_t before_revision = veingine::level::document_revision(a.doc);
    switch (action.kind) {
    case ActionKind::create_document:
        if (confirm_discard(a, action.kind))
            changed_ok(a, new_doc(a, error), "New scene", "Could not create document");
        break;
    case ActionKind::open:
        if (!*a.draft_path) {
            begin_field(a, Field::file);
            message(a, "Enter scene file path, then Open");
            break;
        }
        if (confirm_discard(a, action.kind)) {
            auto *candidate = create_document(a);
            const uint32_t candidate_index=a.runtime_index^1u;
            auto &runtime=a.runtimes[candidate_index];
            runtime={};
            if (candidate && veingine::level::document_load(candidate, a.draft_path) &&
                viewport_bind(a.viewport, candidate, &runtime, &error)) {
                veingine::level::document_destroy(a.doc);
                a.runtimes[a.runtime_index]={};
                a.runtime_index=candidate_index;
                a.doc = candidate;
                copy(a.document_path,sizeof(a.document_path),a.draft_path);
                a.pending=ActionKind::none;a.save_confirmation={};
                a.has_layout = false;
                a.selected = 0;
                a.previous_failed = 0;
                a.saved_content_state = veingine::level::document_content_state(a.doc);
                a.dirty_close = false;
                message(a, "Scene opened");
            } else {
                veingine::level::document_destroy(candidate);
                runtime={};
                message(a, "Open failed; current scene and Save destination unchanged");
            }
        }
        break;
    case ActionKind::save:
    case ActionKind::save_as:
        save_scene(a,action.kind);
        break;
    case ActionKind::undo:
        changed_ok(a, veingine::level::document_undo(a.doc), "Undo", "Nothing to undo");
        break;
    case ActionKind::redo:
        changed_ok(a, veingine::level::document_redo(a.doc), "Redo", "Nothing to redo");
        break;
    case ActionKind::theme:
        a.theme_menu = !a.theme_menu;
        editor_ui_theme_menu(a.ui, a.theme_menu);
        break;
    case ActionKind::theme_choose:
        changed_ok(a, switch_theme(a, action.value), "Theme switched", "Theme could not be applied");
        break;
    case ActionKind::assets:
        a.asset_menu = !a.asset_menu;
        editor_ui_asset_menu(a.ui, a.asset_menu);
        break;
    case ActionKind::refresh_assets: {
        char diagnostic[256]{};
        auto *candidate = veingine::assets::asset_catalog_create(a.asset_root, a.max_assets, a.asset_depth, entry_capacity,
                                               diagnostic, sizeof(diagnostic));
        if (!candidate) {
            message(a, diagnostic[0] ? diagnostic : "Asset refresh failed");
            break;
        }
        auto *old = a.assets;
        a.assets = candidate;
        if (switch_theme(a, a.theme_index)) {
            veingine::assets::asset_catalog_destroy(old);
            a.asset_menu = true;
            editor_ui_asset_menu(a.ui, true);
            message(a, "Asset catalog refreshed");
        } else {
            a.assets = old;
            veingine::assets::asset_catalog_destroy(candidate);
            message(a, "Asset refresh exceeds UI capacity; original retained");
        }
        break;
    }
    case ActionKind::asset_choose: {
        const auto count = veingine::assets::asset_catalog_count(a.assets);
        const char *const *paths = veingine::assets::asset_catalog_paths(a.assets);
        a.asset_menu = false;
        editor_ui_asset_menu(a.ui, false);
        if (!paths || action.value >= count)
            break;
        const char *path = paths[action.value];
        uint32_t schema{}, property{};
        const veingine::schema::Schema *desc = nullptr;
        cancel_asset_choice(a);
        const veingine::schema::Property *field=nullptr;
        if(editor_ui_property_at(a.ui,a.focus,&schema,&property)&&
           (desc=veingine::level::document_schema(a.doc,schema))&&property<desc->property_count)
            field=&desc->properties[property];
        if(!field||!field->asset_kind||!viewport_asset_kind_supported(a.viewport,field->asset_kind)){
            if(SDL_SetClipboardText(path))message(a,field&&field->asset_kind?
                "No editor loader for this resource kind; path copied, property unchanged":
                "Select an asset-reference property; path copied, property unchanged");
            else message(a,"Could not copy asset path");
            break;
        }
        auto &choice=a.asset_choice;
        if(!a.selected||!copy(choice.path,sizeof(choice.path),path)||!copy(choice.entry,sizeof(choice.entry),a.entry)){
            cancel_asset_choice(a);message(a,"Invalid asset reference path; property unchanged");break;
        }
        const auto result=viewport_asset_request(a.viewport,*field,choice.path,&choice.lease);
        if(result.status!=veingine::schema::AssetReferenceStatus::ok){
            cancel_asset_choice(a);message(a,"Asset request rejected; property unchanged");break;
        }
        choice.generation=veingine::level::document_world_generation(a.doc);
        choice.revision=veingine::level::document_revision(a.doc);
        choice.selected=a.selected;choice.focus=a.focus;
        message(a,"Validating asset; property unchanged until loader succeeds");
        break;
    }
    case ActionKind::component_add:
        changed_ok(a, veingine::level::document_component_add(a.doc, a.selected, action.value), "Component added",
                   "Cannot add component");
        break;
    case ActionKind::component_remove:
        changed_ok(a, veingine::level::document_component_remove(a.doc, a.selected, action.value), "Component removed",
                   "Cannot remove required or absent component");
        break;
    case ActionKind::duplicate: {
        veingine::level::ObjectId duplicate{};
        if (veingine::level::document_duplicate(a.doc, a.selected, &duplicate)) {
            a.selected = duplicate;
            message(a, "Entity and components duplicated");
        } else
            message(a, "Could not duplicate entity");
        break;
    }
    case ActionKind::reload_meshes:
        message(a,viewport_reload_assets(a.viewport)?"Scene mesh reload queued":"Mesh reload unavailable");
        break;
    case ActionKind::gizmo_translate:
        viewport_gizmo_mode(a.viewport, GizmoMode::translate);
        a.active_tool = action.kind;
        editor_ui_tool(a.ui, action.kind);
        message(a, "Move: drag an axis handle");
        break;
    case ActionKind::gizmo_rotate:
        viewport_gizmo_mode(a.viewport, GizmoMode::rotate);
        a.active_tool = action.kind;
        editor_ui_tool(a.ui, action.kind);
        message(a, "Rotate: drag an axis ring");
        break;
    case ActionKind::gizmo_scale:
        viewport_gizmo_mode(a.viewport, GizmoMode::scale);
        a.active_tool = action.kind;
        editor_ui_tool(a.ui, action.kind);
        message(a, "Scale: drag an axis handle");
        break;
    case ActionKind::add:
    case ActionKind::add_child: {
        veingine::level::Object o{};
        if (action.kind == ActionKind::add_child) {
            if (!a.selected) {
                message(a, "Select a parent first");
                break;
            }
            o.parent = a.selected;
        }
        copy(o.name, sizeof(o.name), "Entity");
        o.transform = scene::Transform{};
        veingine::level::ObjectId id{};
        if (veingine::level::document_add(a.doc, o, &id)) {
            a.selected = id;
            message(a, "Entity added");
        } else
            message(a, "Could not add entity");
        break;
    }
    case ActionKind::remove:
        if (a.selected)
            changed_ok(a, veingine::level::document_remove(a.doc, a.selected), "Entity removed",
                       "Remove child entities first");
        break;
    case ActionKind::select:
        a.selected = editor_ui_row_id(a.ui, action.value);
        message(a, "Entity selected");
        break;
    case ActionKind::field:
        begin_field(a, Field(action.value));
        break;
    case ActionKind::viewport:
        if (a.has_layout && inside(a.last_view, in.mouse.x, in.mouse.y)) {
            float x = (in.mouse.x - a.last_view.x) * a.last_pixel_w / a.last_view.width;
            float y = (in.mouse.y - a.last_view.y) * a.last_pixel_h / a.last_view.height;
            a.selected = viewport_pick(a.viewport, x, y);
            veingine::level::Object selected{};
            if (a.selected && !veingine::level::document_get(a.doc, a.selected, &selected))
                a.selected = 0;
            message(a, a.selected ? "Entity selected in viewport" : "Selection cleared");
        }
        break;
    case ActionKind::focus:
        changed_ok(a, viewport_focus(a.viewport, a.doc, a.selected), "Focused entity",
                   "Cannot focus entity at this camera precision");
        break;
    default:
        break;
    }
    if (veingine::level::document_revision(a.doc) != before_revision) {
        a.pending = ActionKind::none;
        a.save_confirmation={};
        a.dirty_close = false;
    }
}
bool snapshot(int w, int h, const char *path, graphics::RenderError &e) {
    if (w <= 0 || h <= 0 || w > INT_MAX / 4 || size_t(w) > SIZE_MAX / 4 / size_t(h))
        return false;
    size_t n = size_t(w) * h * 4;
    auto *p = static_cast<uint8_t *>(malloc(n));
    if (!p)
        return false;
    bool ok = graphics::read_rgba({0, 0, w, h}, p, n, &e);
    if (ok && path) {
        auto *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, p, w * 4);
        ok = s && SDL_FlipSurface(s, SDL_FLIP_VERTICAL) && SDL_SaveBMP(s, path);
        if (s)
            SDL_DestroySurface(s);
    }
    if (ok) {
        size_t varied = 0;
        for (size_t i = 4; i < n; i += 4)
            varied += memcmp(p, p + i, 3) != 0;
        ok = varied > 1000;
    }
    free(p);
    return ok;
}
void cleanup(App &a) {
    cancel_asset_choice(a);
    editor_ui_destroy(a.ui);
    viewport_destroy(a.viewport);
    veingine::level::document_destroy(a.doc);
    veingine::schema::schema_file_destroy(a.schemas);
    veingine::assets::asset_catalog_destroy(a.assets);
    ui_gl::ui_gl_destroy(&a.gl_ui);
    graphics::texture_destroy(&a.font_texture);
    platform::window_close(&a.window);
    ui::ui_font_destroy(&a.atlas);
}

} // namespace veingine::editor
