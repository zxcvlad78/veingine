#include "editor_ui.hpp"
#include "veingine/ecs/component.hpp"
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
namespace {
constexpr uint32_t first_property_field = 2;
constexpr uint32_t fixed_node_budget = 64, max_ui_nodes = 16384;
constexpr size_t entry_capacity = 512;
enum class Tone : uint8_t { flat, control, suggested, field, row, theme_row, viewport };
struct Clickable {
    Action action;
    Tone tone;
};
struct Row {
    EcsEntity entity;
    veingine::level::ObjectId id;
    char text[96];
};
struct HierarchyItem {
    veingine::level::ObjectId id, parent;
    uint32_t parent_index, first, last, next;
};
constexpr uint32_t none = UINT32_MAX;
struct FieldView {
    EcsEntity entity;
    uint32_t schema, property;
    char value[entry_capacity];
    char text[entry_capacity + 1]; // Editing display includes a caret.
};
struct SchemaView {
    EcsEntity card, properties, add_button, remove_button;
    uint32_t first_field, property_count;
    bool present;
};
} // namespace
struct EditorUi {
    EcsWorld *world{};
    UiTree *tree{};
    UiContext *context{};
    const Theme *theme{};
    const UiFont *font{};
    Row *rows{};
    HierarchyItem *hierarchy{};
    const char *const *theme_names{}, *const *asset_paths{};
    FieldView *fields{};
    SchemaView *schemas{};
    veingine::level::ObjectId selected{};
    size_t cursor{};
    uint64_t revision{};
    const veingine::level::Document *previous_doc{};
    EcsComponent clickable{};
    uint32_t theme_count{}, active_theme{}, asset_count{}, field_count{}, schema_count{}, capacity{},
        row_count{};
    Field focus{};
    int width{}, height{};
    EcsEntity viewport{}, title{}, status{}, count_label{}, selection_label{};
    EcsEntity list{}, theme_button{}, theme_menu{}, asset_menu{}, duplicate{};
    UiComponents ids{};
    ActionKind active_tool{ActionKind::gizmo_translate};
    bool all_selected{}, initialized{}, ok{true};
    bool layout_dirty{true}, input_dirty{true}, draw_dirty{true};
    UiPoint last_mouse{};
    bool last_down{};
    uint32_t last_texture{};
    EditorUiStats stats{};
    char count_text[64]{}, title_text[96]{}, theme_text[96]{}, selection_text[128]{}, status_text[256]{};
};
namespace {
bool same_action(Action a, Action b) { return a.kind == b.kind && a.value == b.value; }
void add(EditorUi &d, EcsEntity e, EcsComponent id, const void *value) {
    if (d.ok)
        d.ok = ecs_add(d.world, e, id, value) == ECS_OK;
}
void set(EditorUi &d, EcsEntity e, EcsComponent id, const void *value) {
    if (d.ok) {
        d.ok = ecs_set(d.world, e, id, value) == ECS_OK;
        if (d.ok) {
            d.draw_dirty = true;
            if (id == d.ids.node || id == d.ids.text || id == d.ids.scroll)
                d.layout_dirty = true;
        }
    }
}
EcsEntity node(EditorUi &d, EcsEntity p, int32_t order, Node n) {
    EcsEntity e{};
    if (d.ok)
        d.ok = ui_node_spawn(d.world, d.ids, n, {p, order}, &e) == ECS_OK;
    return e;
}
void paint(EditorUi &d, EcsEntity e, UiColor color, float radius = 0, bool border = false) {
    BackgroundColor b{color};
    add(d, e, d.ids.background, &b);
    if (radius > 0) {
        BorderRadius r{{radius, radius, radius, radius}};
        add(d, e, d.ids.radius, &r);
    }
    if (border) {
        BorderColor c{d.theme->palette.border};
        add(d, e, d.ids.border, &c);
    }
}
void text(EditorUi &d, EcsEntity e, const char *value, UiColor color, float size,
          TextAlign align = TextAlign::Left) {
    Text t{value, strlen(value)};
    TextFont f{d.font, size};
    TextColor c{color};
    TextLayout l{align, true};
    add(d, e, d.ids.text, &t);
    add(d, e, d.ids.text_font, &f);
    add(d, e, d.ids.text_color, &c);
    add(d, e, d.ids.text_layout, &l);
}
void set_text(EditorUi &d, EcsEntity e, const char *value) {
    Text t{value, strlen(value)};
    set(d, e, d.ids.text, &t);
}
Node horizontal(float gap = 0) {
    Node n{};
    n.flex_direction = FlexDirection::Row;
    n.column_gap = px(gap);
    n.align_items = Align::Center;
    return n;
}
Node vertical(float gap = 0) {
    Node n{};
    n.flex_direction = FlexDirection::Column;
    n.row_gap = px(gap);
    return n;
}
Node fixed_height(float h) {
    Node n{};
    n.height = px(h);
    n.flex_shrink = 0;
    return n;
}
EcsEntity label(EditorUi &d, EcsEntity p, int order, const char *value, UiColor color, float size,
                float height) {
    Node n = fixed_height(height);
    n.overflow_x = Overflow::Clip;
    auto e = node(d, p, order, n);
    text(d, e, value, color, size);
    return e;
}
void clickable(EditorUi &d, EcsEntity e, Action a, Tone tone) {
    Interaction in{};
    Clickable b{a, tone};
    add(d, e, d.ids.interaction, &in);
    add(d, e, d.clickable, &b);
}
EcsEntity button(EditorUi &d, EcsEntity p, int order, const char *value, Action a, Tone tone, float width = 0,
                 bool grow = true) {
    const auto &m = d.theme->metrics;
    const auto &c = d.theme->palette;
    Node n = fixed_height(m.row_height);
    n.overflow_x = Overflow::Clip;
    n.padding = {px(0), px(m.padding), px(0), px(m.padding)};
    if (width > 0) {
        n.width = px(width);
        n.flex_shrink = 0;
    } else if (grow)
        n.flex_grow = 1;
    auto e = node(d, p, order, n);
    paint(d, e,
          tone == Tone::suggested                           ? c.accent
          : (tone == Tone::flat || tone == Tone::theme_row) ? UiColor{}
                                                            : c.control,
          m.radius);
    text(d, e, value, tone == Tone::suggested ? c.accent_text : c.text, m.font_size, TextAlign::Center);
    clickable(d, e, a, tone);
    return e;
}
EcsEntity field(EditorUi &d, EcsEntity p, int order, Field id, float width = 0) {
    const auto &m = d.theme->metrics;
    Node n = fixed_height(m.row_height);
    n.padding = {px(0), px(m.padding * .65f), px(0), px(m.padding * .65f)};
    n.border = all(px(m.border_width));
    n.overflow_x = Overflow::Clip;
    if (width > 0)
        n.width = px(width);
    else
        n.flex_grow = 1;
    auto e = node(d, p, order, n);
    paint(d, e, d.theme->palette.control, m.radius, true);
    auto &view = d.fields[size_t(id)];
    view.entity = e;
    text(d, e, view.text, d.theme->palette.text, m.font_size);
    clickable(d, e, {ActionKind::field, uint32_t(id)}, Tone::field);
    return e;
}
void display(EditorUi &d, EcsEntity e, bool visible) {
    if (!e.generation)
        return;
    auto *stored = static_cast<Node *>(ecs_get(d.world, e, d.ids.node));
    if (!stored) {
        d.ok = false;
        return;
    }
    const auto desired = visible ? Display::Flex : Display::None;
    if (stored->display != desired) {
        Node n = *stored;
        n.display = desired;
        set(d, e, d.ids.node, &n);
    }
}
void schema_panel(EditorUi &d, EcsEntity parent, int32_t order, const veingine::schema::Schema &schema,
                  uint32_t index) {
    const auto &m = d.theme->metrics;
    const auto &c = d.theme->palette;
    auto &view = d.schemas[index];
    Node card = vertical(m.spacing * .35f);
    card.flex_shrink = 0;
    card.padding = all(px(m.padding * .65f));
    view.card = node(d, parent, order, card);
    paint(d, view.card, c.card, m.radius);
    Node header = horizontal(m.spacing * .4f);
    header.height = px(m.row_height);
    header.flex_shrink = 0;
    auto h = node(d, view.card, 0, header);
    Node title = fixed_height(m.row_height);
    title.flex_grow = 1;
    title.min_width = px(0);
    title.overflow_x = Overflow::Clip;
    auto heading = node(d, h, 0, title);
    text(d, heading, schema.label, c.text, m.font_size * 1.08f);
    if (!schema.required) {
        view.add_button =
            button(d, h, 1, "Add", {ActionKind::component_add, index}, Tone::control, m.font_size * 4);
        view.remove_button =
            button(d, h, 2, "Remove", {ActionKind::component_remove, index}, Tone::control, m.font_size * 5);
    }
    Node props = vertical(m.spacing * .3f);
    props.flex_shrink = 0;
    view.properties = node(d, view.card, 1, props);
    for (uint32_t j = 0; j < schema.property_count; ++j) {
        const auto &property = schema.properties[j];
        Node row = horizontal(m.spacing * .45f);
        row.height = px(m.row_height);
        row.flex_shrink = 0;
        auto r = node(d, view.properties, int32_t(j), row);
        Node title = fixed_height(m.row_height);
        title.width = percent(44);
        title.flex_shrink = 0;
        title.overflow_x = Overflow::Clip;
        auto l = node(d, r, 0, title);
        text(d, l, property.label, c.muted, m.font_size * .92f);
        const uint32_t id = view.first_field + j;
        d.fields[id].schema = index;
        d.fields[id].property = j;
        field(d, r, 1, Field(id));
    }
    display(d, view.card, false);
    display(d, view.remove_button, false);
    display(d, view.properties, false);
}
void construct(EditorUi &d, const veingine::level::Document *document) {
    const auto &m = d.theme->metrics;
    const auto &c = d.theme->palette;
    Node root = vertical();
    root.width = percent(100);
    root.height = percent(100);
    auto r = node(d, {}, 0, root);
    paint(d, r, c.background);
    Node header = horizontal(m.spacing * .5f);
    header.height = px(m.header_height);
    header.padding = {px(m.spacing * .5f), px(m.padding), px(m.spacing * .5f), px(m.padding)};
    header.flex_shrink = 0;
    header.border.bottom = px(m.border_width);
    auto h = node(d, r, 0, header);
    paint(d, h, c.header, 0, true);
    button(d, h, 0, "New", {ActionKind::create_document, 0}, Tone::flat, m.font_size * 4);
    button(d, h, 1, "Open", {ActionKind::open, 0}, Tone::flat, m.font_size * 4);
    button(d, h, 2, "Save", {ActionKind::save, 0}, Tone::suggested, m.font_size * 4);
    button(d, h, 3, "Save As", {ActionKind::save_as, 0}, Tone::flat, m.font_size * 5.5f);
    button(d, h, 4, "Undo", {ActionKind::undo, 0}, Tone::flat, m.font_size * 4);
    button(d, h, 5, "Redo", {ActionKind::redo, 0}, Tone::flat, m.font_size * 4);
    Node title = fixed_height(m.row_height);
    title.flex_grow = 1;
    title.min_width = px(0);
    title.overflow_x = Overflow::Clip;
    d.title = node(d, h, 6, title);
    text(d, d.title, d.title_text, c.text, m.font_size * 1.12f, TextAlign::Center);
    button(d, h, 7, "Assets", {ActionKind::assets, 0}, Tone::control, m.font_size * 6);
    d.theme_button = button(d, h, 8, d.theme_text, {ActionKind::theme, 0}, Tone::control, m.font_size * 12);
    Node main = horizontal(0);
    main.flex_grow = 1;
    main.min_height = px(0);
    main.align_items = Align::Stretch;
    auto body = node(d, r, 1, main);
    Node side = vertical(m.spacing);
    side.width = px(m.font_size * 17);
    side.flex_shrink = 0;
    side.padding = all(px(m.padding));
    side.border.right = px(m.border_width);
    auto left = node(d, body, 0, side);
    paint(d, left, c.sidebar, 0, true);
    Node toolbar = horizontal(m.spacing * .45f);
    toolbar.height = px(m.row_height);
    toolbar.flex_shrink = 0;
    auto lt = node(d, left, 0, toolbar);
    Node heading = fixed_height(m.row_height);
    heading.flex_grow = 1;
    auto title_left = node(d, lt, 0, heading);
    text(d, title_left, "Scene", c.text, m.font_size * 1.18f);
    button(d, lt, 1, "+", {ActionKind::add, 0}, Tone::control, m.row_height);
    button(d, lt, 2, "Child", {ActionKind::add_child, 0}, Tone::control, m.font_size * 3.8f);
    button(d, lt, 3, "−", {ActionKind::remove, 0}, Tone::control, m.row_height);
    d.count_label = label(d, left, 1, d.count_text, c.muted, m.font_size * .9f, m.row_height * .78f);
    Node list = vertical(m.spacing * .25f);
    list.flex_grow = 1;
    list.min_height = px(0);
    list.overflow_y = Overflow::Scroll;
    d.list = node(d, left, 2, list);
    ScrollPosition scroll{};
    add(d, d.list, d.ids.scroll, &scroll);
    for (uint32_t i = 0; i < d.capacity; ++i) {
        Node n = fixed_height(m.row_height);
        n.padding = all(px(m.spacing * .6f));
        n.display = Display::None;
        n.overflow_x = Overflow::Clip;
        auto &row = d.rows[i];
        row.entity = node(d, d.list, int32_t(i), n);
        paint(d, row.entity, UiColor{}, m.radius);
        text(d, row.entity, row.text, c.text, m.font_size);
        clickable(d, row.entity, {ActionKind::select, i}, Tone::row);
    }
    Node middle = vertical(0);
    middle.flex_grow = 1;
    middle.min_width = px(m.font_size * 12);
    auto center = node(d, body, 1, middle);
    paint(d, center, c.content);
    Node vt = vertical(m.spacing * .3f);
    vt.height = px(m.row_height * 2 + m.spacing);
    vt.flex_shrink = 0;
    vt.padding = {px(0), px(m.padding), px(0), px(m.padding)};
    vt.border.bottom = px(m.border_width);
    auto bar = node(d, center, 0, vt);
    paint(d, bar, c.header, 0, true);
    Node top = horizontal(m.spacing);
    top.height = px(m.row_height);
    top.flex_shrink = 0;
    auto top_bar = node(d, bar, 0, top);
    Node caption = fixed_height(m.row_height);
    caption.flex_grow = 1;
    caption.min_width = px(0);
    caption.overflow_x = Overflow::Clip;
    auto vtitle = node(d, top_bar, 0, caption);
    text(d, vtitle, "3D Viewport", c.text, m.font_size);
    button(d, top_bar, 1, "Focus  (F)", {ActionKind::focus, 0}, Tone::flat, m.font_size * 7);
    Node tools = horizontal(m.spacing * .45f);
    tools.height = px(m.row_height);
    tools.flex_shrink = 0;
    auto tool_bar = node(d, bar, 1, tools);
    button(d, tool_bar, 0, "Move (G)", {ActionKind::gizmo_translate, 0}, Tone::control);
    button(d, tool_bar, 1, "Rotate (R)", {ActionKind::gizmo_rotate, 0}, Tone::control);
    button(d, tool_bar, 2, "Scale (S)", {ActionKind::gizmo_scale, 0}, Tone::control);
    Node vp{};
    vp.flex_grow = 1;
    vp.min_height = px(0);
    vp.min_width = px(0);
    vp.overflow_x = Overflow::Clip;
    vp.overflow_y = Overflow::Clip;
    d.viewport = node(d, center, 1, vp);
    paint(d, d.viewport, c.viewport);
    ImageNode image{d.font->texture, {0, 1, 1, -1}, {0, 0}, {1, 1, 1, 1}};
    add(d, d.viewport, d.ids.image, &image);
    clickable(d, d.viewport, {ActionKind::viewport, 0}, Tone::viewport);
    Node controls = fixed_height(m.row_height);
    controls.padding = {px(0), px(m.padding), px(0), px(m.padding)};
    auto instructions = node(d, center, 2, controls);
    paint(d, instructions, c.header);
    text(d, instructions, "Right: Orbit    Middle: Pan    Wheel: Zoom    Click: Select", c.muted,
         m.font_size * .9f, TextAlign::Center);
    Node inspector = vertical(m.spacing * .7f);
    inspector.width = px(m.font_size * 22);
    inspector.flex_shrink = 0;
    inspector.padding = all(px(m.padding));
    inspector.border.left = px(m.border_width);
    inspector.overflow_y = Overflow::Scroll;
    auto right = node(d, body, 2, inspector);
    paint(d, right, c.sidebar, 0, true);
    add(d, right, d.ids.scroll, &scroll);
    label(d, right, 0, "Inspector", c.text, m.font_size * 1.18f, m.row_height);
    d.selection_label = label(d, right, 1, d.selection_text, c.muted, m.font_size * .9f, m.row_height * .75f);
    d.duplicate =
        button(d, right, 2, "Duplicate entity", {ActionKind::duplicate, 0}, Tone::control, 0, false);
    display(d, d.duplicate, false);
    for (uint32_t i = 0; i < d.schema_count; ++i)
        schema_panel(d, right, int32_t(i) + 3, *veingine::level::document_schema(document, i), i);
    Node bottom = horizontal(m.spacing);
    bottom.height = px(m.row_height + m.spacing);
    bottom.flex_shrink = 0;
    bottom.padding = {px(m.spacing * .25f), px(m.padding), px(m.spacing * .25f), px(m.padding)};
    bottom.border.top = px(m.border_width);
    auto footer = node(d, r, 2, bottom);
    paint(d, footer, c.header, 0, true);
    Node filelabel = fixed_height(m.row_height);
    filelabel.width = px(m.font_size * 10);
    auto fl = node(d, footer, 0, filelabel);
    text(d, fl, "Open / Save As path", c.muted, m.font_size * .92f);
    field(d, footer, 1, Field::file, m.font_size * 30);
    Node st = fixed_height(m.row_height);
    st.flex_grow = 1;
    st.overflow_x = Overflow::Clip;
    d.status = node(d, footer, 2, st);
    text(d, d.status, d.status_text, c.muted, m.font_size * .92f);
    // Last root child is an absolute popover, above the workspace in paint/hit order.
    Node menu = vertical(m.spacing * .3f);
    menu.position_type = PositionType::Absolute;
    menu.top = px(m.header_height + m.spacing);
    menu.right = px(m.padding);
    menu.width = px(m.font_size * 17);
    menu.max_height = vh(65);
    menu.padding = all(px(m.spacing));
    menu.border = all(px(m.border_width));
    menu.overflow_y = Overflow::Scroll;
    menu.display = Display::None;
    d.theme_menu = node(d, r, 3, menu);
    paint(d, d.theme_menu, c.card, m.radius, true);
    add(d, d.theme_menu, d.ids.scroll, &scroll);
    for (uint32_t i = 0; i < d.theme_count; ++i)
        button(d, d.theme_menu, int32_t(i), d.theme_names[i], {ActionKind::theme_choose, i}, Tone::theme_row,
               0, false);
    menu.width = px(m.font_size * 26);
    d.asset_menu = node(d, r, 4, menu);
    paint(d, d.asset_menu, c.card, m.radius, true);
    add(d, d.asset_menu, d.ids.scroll, &scroll);
    label(d, d.asset_menu, 0, "Project assets", c.text, m.font_size, m.row_height);
    button(d, d.asset_menu, 1, "Refresh assets", {ActionKind::refresh_assets, 0}, Tone::control, 0, false);
    if (!d.asset_count)
        label(d, d.asset_menu, 2, "No assets", c.muted, m.font_size, m.row_height);
    for (uint32_t i = 0; i < d.asset_count; ++i) {
        auto row = button(d, d.asset_menu, int32_t(i) + 2, d.asset_paths[i], {ActionKind::asset_choose, i},
                          Tone::flat, 0, false);
        TextLayout align{TextAlign::Left, true};
        set(d, row, d.ids.text_layout, &align);
    }
}
void copy(char *dst, size_t cap, const char *source) { snprintf(dst, cap, "%s", source ? source : ""); }
void update_text(EditorUi &d, EcsEntity e, char *dst, size_t cap, const char *src) {
    if (strcmp(dst, src ? src : "") != 0) {
        copy(dst, cap, src);
        set_text(d, e, dst);
    }
}

void display_field(EditorUi &d, Field id, const char *entry) {
    const uint32_t index = uint32_t(id);
    if (!d.fields || index >= d.field_count) {
        d.ok = false;
        return;
    }
    auto &v = d.fields[index];
    char rendered[sizeof(v.text)]{};
    if (d.focus == id && entry) {
        const size_t cursor = d.cursor < strlen(entry) ? d.cursor : strlen(entry);
        size_t start = 0;
        const auto *computed =
            static_cast<const ComputedNode *>(ecs_get_const(d.world, v.entity, d.ids.computed));
        if (computed && computed->content.width > 0 && d.font->nominal_size > 0) {
            const float scale = d.theme->metrics.font_size / d.font->nominal_size;
            float prefix = ui_measure_text(*d.font, entry, cursor).x * scale;
            const auto *caret = ui_font_glyph(*d.font, '|');
            const float caret_width = caret ? caret->advance * scale : d.theme->metrics.font_size * .5f;
            const float available = fmaxf(0, computed->content.width - caret_width);
            while (start < cursor && prefix > available) {
                uint32_t cp = ui_utf8_next(entry, cursor, &start);
                if (const auto *g = ui_font_glyph(*d.font, cp))
                    prefix -= g->advance * scale;
            }
        }
        snprintf(rendered, sizeof(rendered), "%.*s|%s", int(cursor - start), entry + start, entry + cursor);
    } else
        copy(rendered, sizeof(rendered), v.value);
    if (strcmp(v.text, rendered)) {
        copy(v.text, sizeof(v.text), rendered);
        set_text(d, v.entity, v.text);
    }
}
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
    d->world = ecs_create({max_nodes, 32, 64});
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
bool editor_ui_sync(EditorUi *d, const veingine::level::Document *doc, veingine::level::ObjectId selected,
                    Field focus, const char *entry, size_t cursor, bool all_selected, const char *document_path,const char *draft_path,
                    const char *status, bool dirty) {
    if (!d || !d->ok || !doc || veingine::level::document_schema_count(doc) != d->schema_count ||
        uint32_t(focus) >= d->field_count)
        return false;
    const auto previous_focus = d->focus;
    const bool inspector_changed = !d->initialized || d->previous_doc != doc ||
                                   d->revision != veingine::level::document_revision(doc) ||
                                   d->selected != selected;
    if (d->selected != selected || previous_focus != focus || d->all_selected != all_selected)
        d->input_dirty = true;
    d->selected = selected;
    d->focus = focus;
    d->cursor = cursor;
    d->all_selected = all_selected;
    const char *name = document_path && *document_path ? document_path : "Untitled";
    if (const char *slash = strrchr(name, '/'))
        name = slash + 1;
    // Keep a complete UTF-8 scalar at the bounded title buffer boundary.
    size_t title_bytes = strlen(name);
    if (title_bytes > 60) {
        title_bytes = 60;
        while (title_bytes && ((uint8_t(name[title_bytes]) & 0xc0) == 0x80))
            --title_bytes;
    }
    char title[sizeof(d->title_text)]{}, count_text[sizeof(d->count_text)]{},
        status_text[sizeof(d->status_text)]{};
    snprintf(title, sizeof(title), "%.*s%s  |  Veingine Editor", int(title_bytes), name, dirty ? "  •" : "");
    copy(status_text, sizeof(status_text), status);
    snprintf(count_text, sizeof(count_text), "%u entities", veingine::level::document_count(doc));
    update_text(*d, d->title, d->title_text, sizeof(d->title_text), title);
    update_text(*d, d->status, d->status_text, sizeof(d->status_text), status_text);
    update_text(*d, d->count_label, d->count_text, sizeof(d->count_text), count_text);
    if (d->previous_doc != doc || d->revision != veingine::level::document_revision(doc) || !d->initialized) {
        d->row_count = veingine::level::document_count(doc);
        if (d->row_count > d->capacity)
            return false;
        // A compact, derived hierarchy index built only on document revisions;
        // object data remain in the document ECS. Link children in stable-ID order,
        // then walk preorder without recursion or per-frame allocation.
        for (uint32_t i = 0; i < d->row_count; ++i) {
            veingine::level::Object o{};
            if (!veingine::level::document_object_at(doc, i, &o))
                return false;
            d->hierarchy[i] = {o.id, o.parent, none, none, none, none};
        }
        uint32_t first_root = none, last_root = none;
        for (uint32_t i = 0; i < d->row_count; ++i) {
            auto &item = d->hierarchy[i];
            uint32_t *first = &first_root, *last = &last_root;
            if (item.parent) {
                uint32_t lo = 0, hi = d->row_count;
                while (lo < hi) {
                    uint32_t mid = lo + (hi - lo) / 2;
                    if (d->hierarchy[mid].id < item.parent)
                        lo = mid + 1;
                    else
                        hi = mid;
                }
                if (lo == d->row_count || d->hierarchy[lo].id != item.parent)
                    return false;
                item.parent_index = lo;
                first = &d->hierarchy[lo].first;
                last = &d->hierarchy[lo].last;
            }
            if (*last != none)
                d->hierarchy[*last].next = i;
            else
                *first = i;
            *last = i;
        }
        uint32_t current = first_root, depth = 0;
        for (uint32_t i = 0; i < d->capacity; ++i) {
            auto &row = d->rows[i];
            const bool visible = i < d->row_count;
            auto *stored = static_cast<Node *>(ecs_get(d->world, row.entity, d->ids.node));
            if (!stored)
                return false;
            Node n = *stored;
            n.display = visible ? Display::Flex : Display::None;
            if (visible) {
                if (current == none)
                    return false;
                const auto &item = d->hierarchy[current];
                veingine::level::Object o{};
                if (!veingine::level::document_get(doc, item.id, &o))
                    return false;
                row.id = item.id;
                n.padding.left = px(d->theme->metrics.spacing * .6f +
                                    fminf(float(depth), 12) * d->theme->metrics.font_size);
                snprintf(row.text, sizeof(row.text), "%s  [%llu]", o.name, (unsigned long long)o.id);
                if (item.first != none) {
                    current = item.first;
                    ++depth;
                } else {
                    while (current != none && d->hierarchy[current].next == none) {
                        current = d->hierarchy[current].parent_index;
                        if (depth)
                            --depth;
                    }
                    if (current != none)
                        current = d->hierarchy[current].next;
                }
            } else
                row.id = 0;
            set(*d, row.entity, d->ids.node, &n);
            set_text(*d, row.entity, row.text);
        }
        if (current != none)
            return false;
        d->revision = veingine::level::document_revision(doc);
        d->previous_doc = doc;
        d->initialized = true;
    }
    if (inspector_changed) {
        veingine::level::Object o{};
        const bool valid = selected && veingine::level::document_get(doc, selected, &o);
        char selection[sizeof(d->selection_text)]{};
        if (valid)
            snprintf(selection, sizeof(selection), "Entity #%llu", (unsigned long long)selected);
        else
            copy(selection, sizeof(selection), "No entity selected");
        update_text(*d, d->selection_label, d->selection_text, sizeof(d->selection_text), selection);
        display(*d, d->duplicate, valid);
        for (uint32_t i = 0; i < d->schema_count; ++i) {
            auto &view = d->schemas[i];
            const auto *schema = veingine::level::document_schema(doc, i);
            if (!schema || schema->property_count != view.property_count)
                return false;
            view.present = valid && veingine::level::document_component_present(doc, selected, i);
            display(*d, view.card, valid);
            display(*d, view.add_button, valid && !view.present);
            display(*d, view.remove_button, valid && view.present);
            display(*d, view.properties, valid && view.present);
            for (uint32_t j = 0; j < view.property_count && view.present; ++j) {
                const auto field_id = view.first_field + j;
                auto &field_view = d->fields[field_id];
                if (!veingine::level::document_property_text(doc, selected, i, j, field_view.value,
                                                             sizeof(field_view.value)))
                    return false;
                display_field(*d, Field(field_id), entry);
            }
        }
    }
    auto &file = d->fields[uint32_t(Field::file)];
    copy(file.value, sizeof(file.value), draft_path);
    display_field(*d, Field::file, entry);
    if (!inspector_changed) {
        if (previous_focus != focus && uint32_t(previous_focus) >= first_property_field)
            display_field(*d, previous_focus, entry);
        if (uint32_t(focus) >= first_property_field)
            display_field(*d, focus, entry);
    }
    return d->ok;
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
veingine::level::ObjectId editor_ui_row_id(const EditorUi *d, uint32_t index) {
    return d && index < d->row_count ? d->rows[index].id : 0;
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
bool editor_ui_property_at(const EditorUi *d, Field id, uint32_t *schema, uint32_t *property) {
    const uint32_t n = uint32_t(id);
    if (!d || !schema || !property || n < first_property_field || n >= d->field_count)
        return false;
    *schema = d->fields[n].schema;
    *property = d->fields[n].property;
    return true;
}
Field editor_ui_find_field(const EditorUi *d, uint32_t schema, uint32_t property) {
    if (!d || schema >= d->schema_count || property >= d->schemas[schema].property_count)
        return Field::none;
    return Field(d->schemas[schema].first_field + property);
}
bool editor_ui_field_value(const EditorUi *d, Field id, char *out, size_t cap) {
    const uint32_t n = uint32_t(id);
    if (!d || !out || !cap || !n || n >= d->field_count ||
        (n >= first_property_field && !d->schemas[d->fields[n].schema].present))
        return false;
    const char *value = d->fields[n].value;
    if (strlen(value) >= cap)
        return false;
    copy(out, cap, value);
    return true;
}
} // namespace veingine::editor
