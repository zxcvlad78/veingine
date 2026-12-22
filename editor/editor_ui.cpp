#include "editor_ui.hpp"
#include "transform_fields.hpp"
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
constexpr size_t field_count = size_t(Field::count);
constexpr size_t entry_capacity = 512;
enum class Tone : uint8_t { flat, control, suggested, field, row, theme_row, viewport };
struct Clickable {
    Action action;
    Tone tone;
};
struct Row {
    EcsEntity entity;
    ObjectId id;
    char text[96];
};
struct HierarchyItem {
    ObjectId id, parent;
    uint32_t parent_index, first, last, next;
};
constexpr uint32_t none = UINT32_MAX;
struct FieldView {
    EcsEntity entity;
    char text[entry_capacity];
};
} // namespace
struct EditorUi {
    EcsWorld *world{};
    UiTree *tree{};
    UiContext *context{};
    UiComponents ids{};
    EcsComponent clickable{};
    const Theme *theme{};
    const UiFont *font{};
    EcsEntity viewport{}, title{}, status{}, count_label{}, selection_label{};
    EcsEntity list{}, theme_button{}, theme_menu{};
    Row *rows{};
    HierarchyItem *hierarchy{};
    const char *const *theme_names{};
    uint32_t theme_count{}, active_theme{};
    FieldView fields[field_count]{};
    uint32_t capacity{}, row_count{};
    ObjectId selected{};
    Field focus{};
    size_t cursor{};
    bool all_selected{};
    int width{}, height{};
    char title_text[96]{}, status_text[256]{}, count_text[64]{}, selection_text[128]{}, theme_text[96]{};
    uint64_t revision{};
    const Document *previous_doc{};
    bool initialized{}, ok{true};
};
namespace {
bool same_action(Action a, Action b) { return a.kind == b.kind && a.value == b.value; }
void add(EditorUi &d, EcsEntity e, EcsComponent id, const void *value) {
    if (d.ok)
        d.ok = ecs_add(d.world, e, id, value) == ECS_OK;
}
void set(EditorUi &d, EcsEntity e, EcsComponent id, const void *value) {
    if (d.ok)
        d.ok = ecs_set(d.world, e, id, value) == ECS_OK;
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
EcsEntity button(EditorUi &d, EcsEntity p, int order, const char *value, Action a, Tone tone,
                 float width = 0) {
    const auto &m = d.theme->metrics;
    const auto &c = d.theme->palette;
    Node n = fixed_height(m.row_height);
    n.padding = {px(0), px(m.padding), px(0), px(m.padding)};
    if (width > 0) {
        n.width = px(width);
        n.flex_shrink = 0;
    } else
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
void section(EditorUi &d, EcsEntity p, int order, const char *label_text, Field first) {
    const auto &m = d.theme->metrics;
    const auto &c = d.theme->palette;
    Node group = vertical(m.spacing * .4f);
    group.flex_shrink = 0;
    auto e = node(d, p, order, group);
    label(d, e, 0, label_text, c.text, m.font_size, m.row_height * .72f);
    Node row = horizontal(m.spacing * .5f);
    row.flex_shrink = 0;
    row.height = px(m.row_height);
    auto r = node(d, e, 1, row);
    const char *names[] = {"X", "Y", "Z"};
    for (uint32_t i = 0; i < 3; ++i) {
        Node sub = horizontal(m.spacing * .25f);
        sub.flex_grow = 1;
        sub.height = px(m.row_height);
        auto s = node(d, r, int32_t(i), sub);
        Node axis = fixed_height(m.row_height);
        axis.width = px(m.font_size * .9f);
        auto a = node(d, s, 0, axis);
        text(d, a, names[i], c.muted, m.font_size);
        field(d, s, 1, Field(uint32_t(first) + i));
    }
}
void construct(EditorUi &d) {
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
    button(d, h, 3, "Undo", {ActionKind::undo, 0}, Tone::flat, m.font_size * 4);
    button(d, h, 4, "Redo", {ActionKind::redo, 0}, Tone::flat, m.font_size * 4);
    Node title = fixed_height(m.row_height);
    title.flex_grow = 1;
    title.min_width = px(0);
    title.overflow_x = Overflow::Clip;
    d.title = node(d, h, 5, title);
    text(d, d.title, d.title_text, c.text, m.font_size * 1.12f, TextAlign::Center);
    d.theme_button = button(d, h, 6, d.theme_text, {ActionKind::theme, 0}, Tone::control, m.font_size * 12);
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
    button(d, lt, 2, "−", {ActionKind::remove, 0}, Tone::control, m.row_height);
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
    Node vt = horizontal(m.spacing);
    vt.height = px(m.row_height + m.spacing);
    vt.flex_shrink = 0;
    vt.padding = {px(0), px(m.padding), px(0), px(m.padding)};
    vt.border.bottom = px(m.border_width);
    auto bar = node(d, center, 0, vt);
    paint(d, bar, c.header, 0, true);
    Node caption = fixed_height(m.row_height);
    caption.flex_grow = 1;
    auto vtitle = node(d, bar, 0, caption);
    text(d, vtitle, "3D Viewport", c.text, m.font_size);
    button(d, bar, 1, "Focus  (F)", {ActionKind::focus, 0}, Tone::flat, m.font_size * 7);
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
    Node card = vertical(m.spacing * .35f);
    card.flex_shrink = 0;
    card.padding = all(px(m.padding * .65f));
    auto object = node(d, right, 2, card);
    paint(d, object, c.card, m.radius);
    label(d, object, 0, "Entity name", c.muted, m.font_size * .92f, m.row_height * .65f);
    field(d, object, 1, Field::name);
    label(d, object, 2, "Parent ID (0 = root)", c.muted, m.font_size * .92f, m.row_height * .65f);
    field(d, object, 3, Field::parent);
    label(d, object, 4, "Mesh asset (relative path)", c.muted, m.font_size * .92f, m.row_height * .65f);
    field(d, object, 5, Field::mesh);
    auto transform = node(d, right, 3, card);
    paint(d, transform, c.card, m.radius);
    label(d, transform, 0, "Transform", c.text, m.font_size * 1.08f, m.row_height * .85f);
    section(d, transform, 1, "Translation", Field::tx);
    section(d, transform, 2, "Rotation (degrees)", Field::rx);
    section(d, transform, 3, "Scale", Field::sx);
    Node bottom = horizontal(m.spacing);
    bottom.height = px(m.row_height + m.spacing);
    bottom.flex_shrink = 0;
    bottom.padding = {px(m.spacing * .25f), px(m.padding), px(m.spacing * .25f), px(m.padding)};
    bottom.border.top = px(m.border_width);
    auto footer = node(d, r, 2, bottom);
    paint(d, footer, c.header, 0, true);
    Node filelabel = fixed_height(m.row_height);
    filelabel.width = px(m.font_size * 5);
    auto fl = node(d, footer, 0, filelabel);
    text(d, fl, "Scene file", c.muted, m.font_size * .92f);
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
        button(d, d.theme_menu, int32_t(i), d.theme_names[i], {ActionKind::theme_choose, i}, Tone::theme_row);
}
void copy(char *dst, size_t cap, const char *source) { snprintf(dst, cap, "%s", source ? source : ""); }
void display_field(EditorUi &d, Field id, const char *value, const char *entry) {
    auto &v = d.fields[size_t(id)];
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
        snprintf(v.text, sizeof(v.text), "%.*s|%s", int(cursor - start), entry + start, entry + cursor);
    } else
        copy(v.text, sizeof(v.text), value);
    set_text(d, v.entity, v.text);
}
void float_field(EditorUi &d, Field f, float value, const char *entry) {
    char b[64];
    snprintf(b, sizeof(b), "%.9g", double(value));
    display_field(d, f, b, entry);
}
} // namespace
EditorUi *editor_ui_create(const UiBuild &build) {
    if (!build.font || !build.theme || !build.white_texture || !build.max_objects ||
        build.max_objects > 4096 || !build.theme_names || !build.theme_count || build.theme_count > 32 ||
        build.active_theme >= build.theme_count)
        return nullptr;
    auto *d = static_cast<EditorUi *>(calloc(1, sizeof(EditorUi)));
    if (!d)
        return nullptr;
    d->ok = true;
    d->capacity = build.max_objects;
    d->theme = build.theme;
    d->font = build.font;
    d->rows = static_cast<Row *>(calloc(build.max_objects, sizeof(Row)));
    d->hierarchy = static_cast<HierarchyItem *>(calloc(build.max_objects, sizeof(HierarchyItem)));
    d->theme_names = build.theme_names;
    d->theme_count = build.theme_count;
    d->active_theme = build.active_theme;
    const uint32_t max_nodes = build.max_objects + build.theme_count + 160;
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
    construct(*d);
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
    free(d);
}
bool editor_ui_sync(EditorUi *d, const Document *doc, ObjectId selected, Field focus, const char *entry,
                    size_t cursor, bool all_selected, const char *path, const char *status, bool dirty) {
    if (!d || !d->ok || !doc)
        return false;
    d->selected = selected;
    d->focus = focus;
    d->cursor = cursor;
    d->all_selected = all_selected;
    const char *name = path && *path ? path : "Untitled";
    if (const char *slash = strrchr(name, '/'))
        name = slash + 1;
    // Keep a complete UTF-8 scalar at the bounded title buffer boundary.
    size_t title_bytes = strlen(name);
    if (title_bytes > 60) {
        title_bytes = 60;
        while (title_bytes && ((uint8_t(name[title_bytes]) & 0xc0) == 0x80))
            --title_bytes;
    }
    snprintf(d->title_text, sizeof(d->title_text), "%.*s%s  |  Veingine Editor", int(title_bytes), name,
             dirty ? "  •" : "");
    copy(d->status_text, sizeof(d->status_text), status);
    snprintf(d->count_text, sizeof(d->count_text), "%u entities", document_count(doc));
    set_text(*d, d->title, d->title_text);
    set_text(*d, d->status, d->status_text);
    set_text(*d, d->count_label, d->count_text);
    if (d->previous_doc != doc || d->revision != document_revision(doc) || !d->initialized) {
        d->row_count = document_count(doc);
        if (d->row_count > d->capacity)
            return false;
        // A compact, derived hierarchy index built only on document revisions;
        // object data remain in the document ECS. Link children in stable-ID order,
        // then walk preorder without recursion or per-frame allocation.
        for (uint32_t i = 0; i < d->row_count; ++i) {
            Object o{};
            if (!document_object_at(doc, i, &o))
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
                Object o{};
                if (!document_get(doc, item.id, &o))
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
        d->revision = document_revision(doc);
        d->previous_doc = doc;
        d->initialized = true;
    }
    Object o{};
    const bool valid = selected && document_get(doc, selected, &o);
    if (valid)
        snprintf(d->selection_text, sizeof(d->selection_text), "Entity #%llu", (unsigned long long)o.id);
    else
        copy(d->selection_text, sizeof(d->selection_text), "No entity selected");
    set_text(*d, d->selection_label, d->selection_text);
    display_field(*d, Field::file, path, entry);
    display_field(*d, Field::name, valid ? o.name : "", entry);
    display_field(*d, Field::mesh, valid ? o.mesh : "", entry);
    char parent[32]{};
    if (valid)
        snprintf(parent, sizeof(parent), "%llu", (unsigned long long)o.parent);
    display_field(*d, Field::parent, parent, entry);
    if (valid) {
        float euler[3];
        quaternion_euler(o.transform.rotation, euler);
        const float values[] = {o.transform.translation.x,
                                o.transform.translation.y,
                                o.transform.translation.z,
                                euler[0],
                                euler[1],
                                euler[2],
                                o.transform.scale.x,
                                o.transform.scale.y,
                                o.transform.scale.z};
        for (size_t i = 0; i < 9; ++i)
            float_field(*d, Field(size_t(Field::tx) + i), values[i], entry);
    } else
        for (size_t i = size_t(Field::tx); i < field_count; ++i)
            display_field(*d, Field(i), "", entry);
    return d->ok;
}
bool editor_ui_theme_menu(EditorUi *d, bool visible) {
    if (!d)
        return false;
    auto *stored = static_cast<Node *>(ecs_get(d->world, d->theme_menu, d->ids.node));
    if (!stored)
        return false;
    Node n = *stored;
    n.display = visible ? Display::Flex : Display::None;
    set(*d, d->theme_menu, d->ids.node, &n);
    return d->ok;
}
bool editor_ui_layout(EditorUi *d, int width, int height) {
    if (!d || !d->ok || width <= 0 || height <= 0)
        return false;
    d->width = width;
    d->height = height;
    return ui_tree_layout(d->tree, d->world, d->ids, {0, 0, float(width), float(height)}) == TREE_OK;
}
bool editor_ui_input(EditorUi *d, const UiInput &in, Action *clicked) {
    if (!d || !clicked)
        return false;
    *clicked = {};
    if (ui_tree_interact(d->tree, in) != TREE_OK)
        return false;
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
            UiColor color = a->tone == Tone::flat || a->tone == Tone::row || a->tone == Tone::theme_row
                                ? UiColor{}
                            : a->tone == Tone::suggested ? c.accent
                                                         : c.control;
            const bool selected = (a->tone == Tone::theme_row && a->action.value == d->active_theme) ||
                                  (a->tone == Tone::row && a->action.value < d->row_count &&
                                   d->rows[a->action.value].id == d->selected);
            const bool focused = a->tone == Tone::field && a->action.value == uint32_t(d->focus);
            if (selected || (focused && d->all_selected))
                color = c.selected;
            else if (a->tone != Tone::suggested && state->held)
                color = c.pressed;
            else if (a->tone != Tone::suggested && state->hovered)
                color = c.hover;
            BackgroundColor bg{color};
            set(*d, e, d->ids.background, &bg);
            if (a->tone == Tone::field) {
                BorderColor border{focused ? c.accent : c.border};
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
UiRect editor_ui_action_rect(const EditorUi *d, Action action) {
    if (!d)
        return {};
    EcsQuery q{};
    EcsBatch b{};
    EcsComponent ids[] = {d->clickable};
    if (ecs_query_begin(d->world, {ids, 1}, {}, &q) != ECS_OK)
        return {};
    while (ecs_query_next(&q, &b) == ECS_OK)
        for (uint32_t i = 0; i < b.count; ++i) {
            auto *a = static_cast<const Clickable *>(ecs_get_const(d->world, b.entities[i], d->clickable));
            if (a && same_action(a->action, action)) {
                auto *n = static_cast<const ComputedNode *>(
                    ecs_get_const(d->world, b.entities[i], d->ids.computed));
                return n ? n->rect : UiRect{};
            }
        }
    return {};
}
ObjectId editor_ui_row_id(const EditorUi *d, uint32_t index) {
    return d && index < d->row_count ? d->rows[index].id : 0;
}
bool editor_ui_draw(EditorUi *d, uint32_t tex, const UiInput &in, UiDrawData *out) {
    if (!d || !out || !tex)
        return false;
    ImageNode image{tex, {0, 1, 1, -1}, {0, 0}, {1, 1, 1, 1}};
    set(*d, d->viewport, d->ids.image, &image);
    return d->ok && ui_begin(d->context, {0, 0, float(d->width), float(d->height)}, in) == UI_OK &&
           ui_tree_draw(d->tree, d->context) == TREE_OK && ui_end(d->context) == UI_OK &&
           ui_draw_data(d->context, out) == UI_OK;
}
bool editor_ui_field_value(const EditorUi *d, Field id, char *out, size_t cap) {
    if (!d || !out || !cap || id == Field::none || id >= Field::count)
        return false;
    const char *value = d->fields[size_t(id)].text;
    if (strlen(value) >= cap)
        return false;
    copy(out, cap, value);
    return true;
}
} // namespace veingine::editor
