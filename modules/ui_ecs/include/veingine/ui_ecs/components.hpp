#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/ui/box.hpp"
#include "veingine/ui/font.hpp"
namespace veingine::ui_ecs {
struct Parent {
    ecs::EcsEntity entity{};
    int32_t order{};
}; // generation zero = root; order then entity index
struct BackgroundColor {
    ui::UiColor color;
};
struct BorderColor {
    ui::UiColor color;
};
struct BorderRadius {
    ui::UiCorners corners;
};
struct Text {
    const char *bytes;
    size_t length;
}; // borrowed immutable UTF-8
struct TextFont {
    const ui::UiFont *font;
    float size{};
}; // 0 uses atlas native size
struct TextColor {
    ui::UiColor color;
};
enum class TextAlign : uint8_t { Left, Center, Right };
struct TextLayout {
    TextAlign align = TextAlign::Left;
    bool vertical_center = false;
};
struct ImageNode {
    ui::UiTexture texture;
    ui::UiRect uv{0, 0, 1, 1};
    ui::UiPoint intrinsic;
    ui::UiColor tint{1, 1, 1, 1};
};
struct Visibility {
    bool visible = true;
}; // false hides drawing and descendants, still occupies layout
struct ScrollPosition {
    float x, y;
}; // typed scroll offset, clamped to content range
// Optional: attach to make a node pickable. System writes state, client sets colors or executes actions.
struct Interaction {
    bool hovered, held, pressed, released, clicked;
};
struct ComputedNode {
    ui::UiRect rect, content, clip;
    ui::UiPoint scroll, max_scroll;
    bool visible, laid_out;
};
} // namespace veingine::ui_ecs
