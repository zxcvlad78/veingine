#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
namespace veingine::ui {
TreeStatus ui_tree_interact(UiTree *t, const ui::UiInput &input) {
    if (!tree_detail::current(t))
        return TREE_STALE;
    if (!isfinite(input.mouse.x) || !isfinite(input.mouse.y) || !isfinite(input.wheel_y))
        return TREE_INVALID;
    ecs::EcsEntity hot{};
    bool active_present = false;
    ScrollPosition *wheel = nullptr;
    float wheel_max = 0;
    bool wheel_x = false;
    for (uint32_t index = t->count; index > 0; --index) {
        auto &r = t->records[t->preorder[index - 1]];
        auto *interaction = static_cast<Interaction *>(ecs::ecs_get(t->world, r.entity, t->ids.interaction));
        auto &n = r.computed;
        if (interaction) {
            *interaction = {};
            if (n.laid_out && n.visible) {
                if (tree_detail::same(r.entity, t->active))
                    active_present = true;
                if (!hot.generation && detail::contains(detail::intersection(n.rect, n.clip), input.mouse))
                    hot = r.entity;
            }
        }
        if (!wheel && input.wheel_y && t->config.scroll_step > 0 && n.laid_out && n.visible &&
            detail::contains(detail::intersection(n.rect, n.clip), input.mouse)) {
            auto *scroll = static_cast<ScrollPosition *>(ecs::ecs_get(t->world, r.entity, t->ids.scroll));
            if (scroll && (n.max_scroll.y > 0 || n.max_scroll.x > 0)) {
                wheel = scroll;
                wheel_x = n.max_scroll.y <= 0;
                wheel_max = wheel_x ? n.max_scroll.x : n.max_scroll.y;
            }
        }
    }
    if (!active_present)
        t->active = {};
    bool press = input.left_pressed && !t->active.generation && hot.generation;
    if (press)
        t->active = hot;
    if (hot.generation) {
        auto *state = static_cast<Interaction *>(ecs::ecs_get(t->world, hot, t->ids.interaction));
        state->hovered = true;
    }
    if (t->active.generation) {
        auto *state = static_cast<Interaction *>(ecs::ecs_get(t->world, t->active, t->ids.interaction));
        if (state) {
            state->pressed = press;
            state->held = input.left_down;
            state->released = input.left_released;
            state->clicked = input.left_released && tree_detail::same(hot, t->active);
        }
    }
    if (input.left_released || !input.left_down)
        t->active = {};
    if (wheel) {
        float &offset = wheel_x ? wheel->x : wheel->y;
        const double current = fmin(wheel_max, fmax(0, offset));
        offset = float(fmin(wheel_max, fmax(0, current - double(input.wheel_y) * t->config.scroll_step)));
    }
    return TREE_OK;
}
TreeStatus ui_tree_draw(UiTree *t, ui::UiContext *ctx) {
    if (!ctx)
        return TREE_INVALID;
    if (!tree_detail::current(t)) {
        detail::fail(ctx, UI_INVALID);
        return TREE_STALE;
    }
    if (!detail::active_frame(ctx))
        return TREE_INVALID;
    for (uint32_t i = 0; i < t->count; ++i) {
        const auto &r = t->records[t->preorder[i]];
        const auto &n = r.computed;
        if (!n.visible || !n.laid_out || n.clip.width <= 0 || n.clip.height <= 0)
            continue;
        auto visible = detail::intersection(n.rect, n.clip);
        if (visible.width <= 0 || visible.height <= 0)
            continue;
        if (!ui::ui_push_clip(ctx, n.clip))
            return TREE_DRAW_ERROR;
        const auto *bg =
            static_cast<const BackgroundColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.background));
        const auto *border =
            static_cast<const BorderColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.border));
        bool ok = true;
        if (bg || border) {
            const auto *radius =
                static_cast<const BorderRadius *>(ecs::ecs_get_const(t->world, r.entity, t->ids.radius));
            float pw = r.parent == none ? t->viewport.width : t->records[r.parent].computed.content.width;
            auto b = r.node->border;
            ui::UiEdgeWidths widths{
                tree_detail::length(t, b.top, pw, 0), tree_detail::length(t, b.right, pw, 0),
                tree_detail::length(t, b.bottom, pw, 0), tree_detail::length(t, b.left, pw, 0)};
            ok = ui::ui_box(ctx, n.rect, bg ? bg->color : ui::UiColor{},
                            border ? border->color : ui::UiColor{}, widths,
                            radius ? radius->corners : ui::UiCorners{});
        }
        if (ok)
            if (auto *im =
                    static_cast<const ImageNode *>(ecs::ecs_get_const(t->world, r.entity, t->ids.image)))
                ok = ui::ui_image(ctx, n.content, im->uv, im->texture, im->tint);
        if (ok)
            if (auto *text = static_cast<const Text *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text))) {
                auto *font =
                    static_cast<const TextFont *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_font));
                auto *color =
                    static_cast<const TextColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_color));
                auto *layout = static_cast<const TextLayout *>(
                    ecs::ecs_get_const(t->world, r.entity, t->ids.text_layout));
                if (!font || !font->font || !isfinite(font->size) || font->size < 0 ||
                    (layout && layout->align > TextAlign::Right))
                    ok = false;
                else {
                    float native = font->font->nominal_size > 0 ? font->font->nominal_size
                                                                : font->font->line_height,
                          scale = font->size > 0 && native > 0 ? font->size / native : 1;
                    ui::UiPoint pos{n.content.x, n.content.y};
                    if (layout && (layout->align != TextAlign::Left || layout->vertical_center)) {
                        auto measured = ui::ui_measure_text(*font->font, text->bytes, text->length);
                        measured.x *= scale;
                        measured.y *= scale;
                        float spare = fmaxf(0, n.content.width - measured.x);
                        if (layout->align == TextAlign::Center)
                            pos.x += spare * .5f;
                        else if (layout->align == TextAlign::Right)
                            pos.x += spare;
                        if (layout->vertical_center)
                            pos.y += fmaxf(0, (n.content.height - measured.y) * .5f);
                    }
                    ok = ui::ui_text_scaled(ctx, *font->font, pos, text->bytes, text->length,
                                            color ? color->color : ctx->config.style.text, scale);
                }
            }
        bool popped = ui::ui_pop_clip(ctx);
        if (!ok || !popped) {
            detail::fail(ctx, UI_INVALID);
            return TREE_DRAW_ERROR;
        }
    }
    return TREE_OK;
}
} // namespace veingine::ui
