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
veingine::level::ObjectId editor_ui_row_id(const EditorUi *d, uint32_t index) {
    return d && index < d->row_count ? d->rows[index].id : 0;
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
