#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
namespace veingine::ui::tree_detail {
namespace {
// Layout already indexed every Node. Sparse UI capabilities can be gathered
// from their dense pools instead of probing every missing component per node.
// When a pool is larger than this tree, probe only the indexed nodes.
template<class T, bool Write, class Assign>
bool gather(UiTree *t, ecs::EcsComponent id, Assign assign) {
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(t->world, {&id, 1}, {}, &q) != ecs::ECS_OK || q.version != t->version)
        return false;
    ecs::EcsBatch b{};
    const auto status = ecs::ecs_query_next(&q, &b);
    if (status == ecs::ECS_END)
        return true;
    if (status != ecs::ECS_OK)
        return false;
    size_t stride{};
    auto *column = [&] {
        if constexpr (Write)
            return static_cast<T *>(ecs::ecs_batch_column(&b, id, &stride));
        else
            return static_cast<const T *>(ecs::ecs_batch_column_const(&b, id, &stride));
    }();
    if (!column || stride != sizeof(T))
        return false;
    if (b.count > t->count) {
        for (uint32_t i = 0; i < t->count; ++i) {
            auto &r = t->records[i];
            auto *value = [&] {
                if constexpr (Write)
                    return static_cast<T *>(ecs::ecs_get(t->world, r.entity, id));
                else
                    return static_cast<const T *>(ecs::ecs_get_const(t->world, r.entity, id));
            }();
            if (value && !assign(r, value))
                return false;
        }
    } else {
        for (uint32_t i = 0; i < b.count; ++i) {
            const auto n = record_index(t, b.entities[i]);
            if (n != none && !assign(t->records[n], column + i))
                return false;
        }
    }
    return true;
}
template<class T>
bool bind(UiTree *t, ecs::EcsComponent id, const T *Record::*member) {
    return gather<T, false>(t, id, [member](Record &r, const T *value) {
        r.*member = value;
        return true;
    });
}
template<class T>
bool bind(UiTree *t, ecs::EcsComponent id, T *Record::*member) {
    return gather<T, true>(t, id, [member](Record &r, T *value) {
        r.*member = value;
        return true;
    });
}
bool validate(UiTree *t, Record &r) {
    auto *world = t->world;
    const auto &ids = t->ids;
    const auto e = r.entity;
    if (r.tooltip) {
        float scale{};
        if (!r.tooltip->text.bytes || !r.tooltip->text.length || !text_scale(&r.tooltip->font, &scale))
            return false;
        const float line=r.tooltip->font.font->line_height*scale;
        if(!isfinite(line)||line<=0||!isfinite(r.tooltip->max_width)||r.tooltip->max_width<0)return false;
    }
    if (r.slider) {
        if (!r.interaction || !r.focus || !slider_valid(*r.slider))
            return false;
        r.disabled = r.disabled || r.slider->minimum == r.slider->maximum;
        if (const auto *style = static_cast<const SliderStyle *>(ecs::ecs_get_const(world, e, ids.slider_style));
            style && !slider_style_valid(*style))
            return false;
    }
    if ((r.drag_source && (!r.interaction || !drag_source_valid(*r.drag_source))) ||
        (r.drop_target && (!r.interaction || !drop_target_valid(*r.drop_target))))
        return false;
    if (r.virtual_list && (!r.scroll || !virtual_list_valid(*r.virtual_list) ||
        r.node->overflow_y != Overflow::Scroll || r.node->overflow_x == Overflow::Scroll ||
        r.node->display == Display::Grid))
        return false;
    // One state reducer per control; group containers cannot also be inputs.
    const unsigned controls = unsigned(r.slider != nullptr) + unsigned(r.text_field != nullptr) +
        unsigned(r.checkbox != nullptr) + unsigned(r.radio != nullptr) + unsigned(r.combo != nullptr);
    if (controls > 1 || (r.radio_group && controls) || ((r.drag_source || r.drop_target) && (controls || r.radio_group)))
        return false;
    if (r.focus && r.focus->activate_on_keys && (!r.interaction || controls || r.radio_group))
        return false;
    if (r.checkbox || r.radio || r.combo) {
        if (!r.interaction || !r.focus)
            return false;
        if (const auto *skin = static_cast<const ChoiceStyle *>(ecs::ecs_get_const(world, e, ids.choice_style));
            skin && !choice_style_valid(*skin))
            return false;
    }
    if (r.combo) {
        float scale{};
        if (ecs_has(world, e, ids.text) ||
            !text_scale(static_cast<const TextFont *>(ecs::ecs_get_const(world, e, ids.text_font)), &scale))
            return false;
    }
    if (r.text_field && (!r.interaction || !r.focus || ecs_has(world, e, ids.text) || !text_field_valid(t, r)))
        return false;
    if (r.popup) {
        ++t->popup_count;
        if (r.node->position_type != PositionType::Absolute || r.popup->placement > PopupPlacement::Above ||
            r.popup->align > PopupAlign::End || !isfinite(r.popup->gap) || r.popup->gap < 0)
            return false;
        if (anchored_popup(r) && (!r.parent_entity.generation ||
            r.node->left.unit != Unit::Auto || r.node->right.unit != Unit::Auto ||
            r.node->top.unit != Unit::Auto || r.node->bottom.unit != Unit::Auto ||
            r.node->margin.top.value != 0 || r.node->margin.right.value != 0 ||
            r.node->margin.bottom.value != 0 || r.node->margin.left.value != 0))
            return false;
        t->has_anchored_popup|=anchored_popup(r);
        r.visible = r.visible && r.popup->open;
    }
    return true;
}
}
bool collect_optional(UiTree *t) {
    const auto &ids = t->ids;
    if (!t->count)
        return true;
    if (!bind(t, ids.tooltip, &Record::tooltip) || !bind(t, ids.grid, &Record::grid) ||
        !bind(t, ids.placement, &Record::placement) || !bind(t, ids.scroll, &Record::scroll) ||
        !bind(t, ids.interaction, &Record::interaction) || !bind(t, ids.focus, &Record::focus) ||
        !bind(t, ids.slider, &Record::slider) || !bind(t, ids.text_field, &Record::text_field) ||
        !bind(t, ids.checkbox, &Record::checkbox) || !bind(t, ids.radio_group, &Record::radio_group) ||
        !bind(t, ids.radio_button, &Record::radio) || !bind(t, ids.combo_box, &Record::combo) ||
        !bind(t, ids.drag_source, &Record::drag_source) || !bind(t, ids.drop_target, &Record::drop_target) ||
        !bind(t, ids.virtual_list, &Record::virtual_list) || !bind(t, ids.virtual_row, &Record::virtual_row) ||
        !bind(t, ids.popup, &Record::popup) ||
        !gather<Scrollbar,false>(t,ids.scrollbar,[t](Record &r,const Scrollbar *){r.scrollbar=true;++t->scrollbar_count;return true;}) ||
        !gather<Visibility, false>(t, ids.visibility, [](Record &r, const Visibility *value) {
            r.visible = value->visible;
            return true;
        }) ||
        !gather<Disabled, false>(t, ids.disabled, [](Record &r, const Disabled *value) {
            r.disabled = value->disabled;
            return true;
        }) ||
        !gather<Frame, false>(t, ids.frame, [](Record &, const Frame *value) {
            return ui_frame_valid(*value);
        }))
        return false;
    for (uint32_t i = 0; i < t->count; ++i)
        if (!validate(t, t->records[i]))
            return false;
    return true;
}
}
