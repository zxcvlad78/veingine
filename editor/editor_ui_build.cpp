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
namespace ui_detail {
static void add(EditorUi &d, EcsEntity e, EcsComponent id, const void *value) {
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
static EcsEntity node(EditorUi &d, EcsEntity p, int32_t order, Node n) {
    EcsEntity e{};
    if (d.ok)
        d.ok = ui_node_spawn(d.world, d.ids, n, {p, order}, &e) == ECS_OK;
    return e;
}
static void paint(EditorUi &d, EcsEntity e, UiColor color, float radius = 0, bool border = false) {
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
static void text(EditorUi &d, EcsEntity e, const char *value, UiColor color, float size,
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
static Node horizontal(float gap = 0) {
    Node n{};
    n.flex_direction = FlexDirection::Row;
    n.column_gap = px(gap);
    n.align_items = Align::Center;
    return n;
}
static Node vertical(float gap = 0) {
    Node n{};
    n.flex_direction = FlexDirection::Column;
    n.row_gap = px(gap);
    return n;
}
static Node fixed_height(float h) {
    Node n{};
    n.height = px(h);
    n.flex_shrink = 0;
    return n;
}
static EcsEntity label(EditorUi &d, EcsEntity p, int order, const char *value, UiColor color, float size,
                float height) {
    Node n = fixed_height(height);
    n.overflow_x = Overflow::Clip;
    auto e = node(d, p, order, n);
    text(d, e, value, color, size);
    return e;
}
static void clickable(EditorUi &d, EcsEntity e, Action a, Tone tone) {
    Interaction in{};
    Clickable b{a, tone};
    add(d, e, d.ids.interaction, &in);
    add(d, e, d.clickable, &b);
}
static EcsEntity button(EditorUi &d, EcsEntity p, int order, const char *value, Action a, Tone tone, float width = 0,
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
static EcsEntity field(EditorUi &d, EcsEntity p, int order, Field id, float width = 0) {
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
static void schema_panel(EditorUi &d, EcsEntity parent, int32_t order, const veingine::schema::Schema &schema,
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
    button(d, d.asset_menu, 1, "Refresh catalog", {ActionKind::refresh_assets, 0}, Tone::control, 0, false);
    button(d, d.asset_menu, 2, "Reload scene meshes", {ActionKind::reload_meshes, 0}, Tone::control, 0, false);
    if (!d.asset_count)
        label(d, d.asset_menu, 3, "No assets", c.muted, m.font_size, m.row_height);
    for (uint32_t i = 0; i < d.asset_count; ++i) {
        auto row = button(d, d.asset_menu, int32_t(i) + 3, d.asset_paths[i], {ActionKind::asset_choose, i},
                          Tone::flat, 0, false);
        TextLayout align{TextAlign::Left, true};
        set(d, row, d.ids.text_layout, &align);
    }
}
} // namespace ui_detail

} // namespace veingine::editor
