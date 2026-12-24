#include "editor_ui_internal.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::editor {
using namespace ui;
using namespace ecs;
using namespace ui_detail;
namespace {
bool same_action(Action a, Action b) { return a.kind == b.kind && a.value == b.value; }
} // namespace
EditorUi *editor_ui_create(const UiBuild &build) {
    if (!build.font || !build.theme || !build.white_texture || !build.max_objects ||
        build.max_objects > 4096 || !build.theme_names || !build.theme_count || build.theme_count > 32 ||
        build.active_theme >= build.theme_count || !build.document ||
        (build.asset_count && !build.asset_paths))
        return nullptr;
    const uint32_t schema_count = veingine::level::document_schema_count(build.document);
    if (!schema_count)
        return nullptr;
    uint64_t field_count = first_property_field;
    uint64_t node_count =
        uint64_t(build.max_objects) + build.theme_count + build.asset_count + fixed_node_budget;
    if (node_count > max_ui_nodes)
        return nullptr;
    for (uint32_t i = 0; i < build.asset_count; ++i)
        if (!build.asset_paths[i])
            return nullptr;
    for (uint32_t i = 0; i < schema_count; ++i) {
        const auto *schema = veingine::level::document_schema(build.document, i);
        if (!schema || !veingine::schema::schema_valid(*schema))
            return nullptr;
        for (uint32_t j = 0; j < schema->property_count; ++j)
            if (schema->properties[j].type == veingine::schema::PropertyType::text &&
                schema->properties[j].text_capacity > entry_capacity)
                return nullptr;
        field_count += schema->property_count;
        node_count += 6 + uint64_t(schema->property_count) * 3;
        // Bound memory and all derived draw-buffer arithmetic for hostile descriptors.
        if (node_count > max_ui_nodes || field_count > UINT32_MAX)
            return nullptr;
    }
    // Every schema and property consumes at least one of the checked nodes.
    static_assert(max_ui_nodes <= SIZE_MAX / sizeof(FieldView) &&
                  max_ui_nodes <= SIZE_MAX / sizeof(SchemaView));
    auto *d = static_cast<EditorUi *>(calloc(1, sizeof(EditorUi)));
    if (!d)
        return nullptr;
    d->ok = true;
    d->layout_dirty = d->input_dirty = d->draw_dirty = true;
    d->active_tool = ActionKind::gizmo_translate;
    d->capacity = build.max_objects;
    d->theme = build.theme;
    d->font = build.font;
    d->rows = static_cast<Row *>(calloc(build.max_objects, sizeof(Row)));
    d->hierarchy = static_cast<HierarchyItem *>(calloc(build.max_objects, sizeof(HierarchyItem)));
    d->theme_names = build.theme_names;
    d->theme_count = build.theme_count;
    d->active_theme = build.active_theme;
    d->asset_paths = build.asset_paths;
    d->asset_count = build.asset_count;
    d->schema_count = schema_count;
    d->field_count = uint32_t(field_count);
    d->fields = static_cast<FieldView *>(calloc(d->field_count, sizeof(FieldView)));
    d->schemas = static_cast<SchemaView *>(calloc(schema_count, sizeof(SchemaView)));
    if (!d->fields || (schema_count && !d->schemas)) {
        editor_ui_destroy(d);
        return nullptr;
    }
    uint32_t first = first_property_field;
    for (uint32_t i = 0; i < schema_count; ++i) {
        d->schemas[i].first_field = first;
        d->schemas[i].property_count = veingine::level::document_schema(build.document, i)->property_count;
        first += d->schemas[i].property_count;
    }
    const uint32_t max_nodes = uint32_t(node_count);
    d->world = ecs_create({max_nodes, ui_component_count()+1, 64});
    d->tree = ui_tree_create({max_nodes, 8, build.theme->metrics.row_height * 2});
    // White sampler is the font atlas's reserved opaque pixel.
    // The app sets white_uv using actual atlas dimensions after creation via UiBuild below.
    d->context = ui_create({max_nodes * 192, max_nodes * 4, 24, build.white_texture,
                            theme_ui_style(*build.theme), build.white_uv});
    if (!d->world || !d->tree || !d->context || !d->rows || !d->hierarchy ||
        ui_register_components(d->world, &d->ids) != ECS_OK ||
        ecs_register(d->world, {sizeof(Clickable), alignof(Clickable), ECS_SPARSE}, &d->clickable) !=
            ECS_OK) {
        editor_ui_destroy(d);
        return nullptr;
    }
    snprintf(d->theme_text, sizeof(d->theme_text), "Theme: %s", d->theme->name);
    construct(*d, build.document);
    if (!d->ok) {
        editor_ui_destroy(d);
        return nullptr;
    }
    return d;
}
void editor_ui_destroy(EditorUi *d) {
    if (!d)
        return;
    ui_destroy(d->context);
    ui_tree_destroy(d->tree);
    ecs_destroy(d->world);
    free(d->rows);
    free(d->hierarchy);
    free(d->fields);
    free(d->schemas);
    free(d);
}
bool editor_ui_theme_menu(EditorUi *d, bool visible) {
    if (!d)
        return false;
    display(*d, d->theme_menu, visible);
    if (visible)
        display(*d, d->asset_menu, false);
    return d->ok;
}
bool editor_ui_asset_menu(EditorUi *d, bool visible) {
    if (!d)
        return false;
    display(*d, d->asset_menu, visible);
    if (visible)
        display(*d, d->theme_menu, false);
    return d->ok;
}
void editor_ui_tool(EditorUi *d, ActionKind tool) {
    if (d && d->active_tool != tool &&
        (tool == ActionKind::gizmo_translate || tool == ActionKind::gizmo_rotate ||
         tool == ActionKind::gizmo_scale)) {
        d->active_tool = tool;
        d->input_dirty = true;
    }
}
bool editor_ui_layout(EditorUi *d, int width, int height) {
    if (!d || !d->ok || width <= 0 || height <= 0)
        return false;
    if (!d->layout_dirty && width == d->width && height == d->height)
        return true;
    if (ui_tree_layout(d->tree, d->world, d->ids, {0, 0, float(width), float(height)}) != TREE_OK)
        return false;
    d->width = width;
    d->height = height;
    d->layout_dirty = false;
    d->input_dirty = d->draw_dirty = true;
    ++d->stats.layouts;
    return true;
}
bool editor_ui_input(EditorUi *d, const UiInput &in, Action *clicked) {
    if (!d || !clicked)
        return false;
    *clicked = {};
    if (!d->input_dirty && !d->layout_dirty && !in.left_pressed && !in.left_released && !in.wheel_y &&
        in.mouse.x == d->last_mouse.x && in.mouse.y == d->last_mouse.y && in.left_down == d->last_down)
        return d->ok;
    if (ui_tree_interact(d->tree, in) != TREE_OK)
        return false;
    ++d->stats.interactions;
    d->last_mouse = in.mouse;
    d->last_down = in.left_down;
    // Clear transient pressed/released/clicked outputs on the next input.
    d->input_dirty = in.left_pressed || in.left_released;
    if (in.wheel_y)
        d->layout_dirty = true;
    EcsQuery q{};
    EcsBatch b{};
    EcsComponent ids[] = {d->clickable};
    if (ecs_query_begin(d->world, {ids, 1}, {}, &q) != ECS_OK)
        return false;
    EcsStatus result;
    const auto &c = d->theme->palette;
    while ((result = ecs_query_next(&q, &b)) == ECS_OK)
        for (uint32_t i = 0; i < b.count; ++i) {
            auto e = b.entities[i];
            auto *a = static_cast<const Clickable *>(ecs_get_const(d->world, e, d->clickable));
            auto *state = static_cast<const Interaction *>(ecs_get_const(d->world, e, d->ids.interaction));
            if (!a || !state)
                return false;
            if (state->clicked)
                *clicked = a->action;
            if (a->tone == Tone::viewport)
                continue;
            const auto *computed =
                static_cast<const ComputedNode *>(ecs_get_const(d->world, e, d->ids.computed));
            if (!computed || !computed->laid_out || !computed->visible || computed->clip.width <= 0 ||
                computed->clip.height <= 0)
                continue;
            UiColor color = a->tone == Tone::flat || a->tone == Tone::row || a->tone == Tone::theme_row
                                ? UiColor{}
                            : a->tone == Tone::suggested ? c.accent
                                                         : c.control;
            const bool selected = a->action.kind == d->active_tool ||
                                  (a->tone == Tone::theme_row && a->action.value == d->active_theme) ||
                                  (a->tone == Tone::row && a->action.value < d->row_count &&
                                   d->rows[a->action.value].id == d->selected);
            const bool focused = a->tone == Tone::field && a->action.value == uint32_t(d->focus);
            if (selected || (focused && d->all_selected))
                color = c.selected;
            else if (a->tone != Tone::suggested && state->held)
                color = c.pressed;
            else if (a->tone != Tone::suggested && state->hovered)
                color = c.hover;
            const auto *old =
                static_cast<const BackgroundColor *>(ecs_get_const(d->world, e, d->ids.background));
            BackgroundColor bg{color};
            if (!old || memcmp(old, &bg, sizeof(bg)))
                set(*d, e, d->ids.background, &bg);
            if (a->tone == Tone::field) {
                BorderColor border{focused ? c.accent : c.border};
                const auto *old_border =
                    static_cast<const BorderColor *>(ecs_get_const(d->world, e, d->ids.border));
                if (!old_border || memcmp(&old_border->color, &border.color, sizeof(UiColor)))
                    set(*d, e, d->ids.border, &border);
            }
        }
    return result == ECS_END && d->ok;
}
UiRect editor_ui_viewport(const EditorUi *d) {
    if (!d)
        return {};
    auto *p = static_cast<const ComputedNode *>(ecs_get_const(d->world, d->viewport, d->ids.computed));
    return p ? p->content : UiRect{};
}
namespace {
EcsEntity action_entity(const EditorUi *d, Action action) {
    if (!d)
        return {};
    EcsQuery q{};
    EcsBatch b{};
    if (ecs_query_begin(d->world, {&d->clickable, 1}, {}, &q) != ECS_OK)
        return {};
    while (ecs_query_next(&q, &b) == ECS_OK)
        for (uint32_t i = 0; i < b.count; ++i) {
            const auto *a =
                static_cast<const Clickable *>(ecs_get_const(d->world, b.entities[i], d->clickable));
            if (a && same_action(a->action, action))
                return b.entities[i];
        }
    return {};
}
UiRect clipped(UiRect r, UiRect clip) {
    const float x = fmaxf(r.x, clip.x), y = fmaxf(r.y, clip.y);
    return {x, y, fmaxf(0, fminf(r.x + r.width, clip.x + clip.width) - x),
            fmaxf(0, fminf(r.y + r.height, clip.y + clip.height) - y)};
}
} // namespace
UiRect editor_ui_action_rect(const EditorUi *d, Action action) {
    const auto e = action_entity(d, action);
    if (!e.generation)
        return {};
    const auto *n = static_cast<const ComputedNode *>(ecs_get_const(d->world, e, d->ids.computed));
    return n && n->laid_out && n->visible ? clipped(n->rect, n->clip) : UiRect{};
}
bool editor_ui_reveal_action(EditorUi *d, Action action) {
    auto e = action_entity(d, action);
    if (!e.generation)
        return false;
    const auto *target = static_cast<const ComputedNode *>(ecs_get_const(d->world, e, d->ids.computed));
    if (!target || !target->laid_out || !target->visible || target->rect.width <= 0 ||
        target->rect.height <= 0)
        return false;
    const auto r = target->rect;
    const auto visible = clipped(r, target->clip);
    if (visible.width >= r.width && visible.height >= r.height)
        return true;
    while (e.generation) {
        const auto *parent = static_cast<const Parent *>(ecs_get_const(d->world, e, d->ids.parent));
        if (!parent)
            return false;
        e = parent->entity;
        if (!e.generation)
            break;
        const auto *computed = static_cast<const ComputedNode *>(ecs_get_const(d->world, e, d->ids.computed));
        auto *scroll = static_cast<ScrollPosition *>(ecs_get(d->world, e, d->ids.scroll));
        if (!computed || !scroll || !computed->laid_out)
            continue;
        const auto box = clipped(computed->content, computed->clip);
        if (box.width <= 0 || box.height <= 0)
            return false;
        auto move = [](float current, float max, float a, float size, float b, float extent) {
            float delta = 0;
            if (size > extent || a < b)
                delta = a - b;
            else if (a + size > b + extent)
                delta = a + size - b - extent;
            return fminf(max, fmaxf(0, current + delta));
        };
        const float x = move(computed->scroll.x, computed->max_scroll.x, r.x, r.width, box.x, box.width);
        const float y = move(computed->scroll.y, computed->max_scroll.y, r.y, r.height, box.y, box.height);
        if (scroll->x != x || scroll->y != y) {
            scroll->x = x;
            scroll->y = y;
            d->layout_dirty = true;
        }
        return true;
    }
    return visible.width > 0 && visible.height > 0;
}
EditorUiStats editor_ui_stats(const EditorUi *d) { return d ? d->stats : EditorUiStats{}; }
bool editor_ui_draw(EditorUi *d, uint32_t tex, const UiInput &in, UiDrawData *out) {
    if (!d || !d->ok || !out || !tex || d->layout_dirty)
        return false;
    if (d->last_texture != tex) {
        ImageNode image{tex, {0, 1, 1, -1}, {0, 0}, {1, 1, 1, 1}};
        set(*d, d->viewport, d->ids.image, &image);
        d->last_texture = tex;
    }
    if (!d->draw_dirty)
        return ui_draw_data(d->context, out) == UI_OK;
    if (!d->ok || ui_begin(d->context, {0, 0, float(d->width), float(d->height)}, in) != UI_OK ||
        ui_tree_draw(d->tree, d->context) != TREE_OK || ui_end(d->context) != UI_OK ||
        ui_draw_data(d->context, out) != UI_OK)
        return false;
    d->draw_dirty = false;
    ++d->stats.draw_streams;
    return true;
}

} // namespace veingine::editor
