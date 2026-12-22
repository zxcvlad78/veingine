#pragma once
#include "veingine/ui/types.hpp"
namespace veingine::ui_ecs {
enum class Unit : uint8_t { Auto, Px, Percent, Vw, Vh };
struct Val {
    float value{};
    Unit unit = Unit::Auto;
};
constexpr Val px(float v) { return {v, Unit::Px}; }
constexpr Val percent(float v) { return {v, Unit::Percent}; }
constexpr Val vw(float v) { return {v, Unit::Vw}; }
constexpr Val vh(float v) { return {v, Unit::Vh}; }
struct Edges {
    Val top, right, bottom, left;
};
constexpr Edges all(Val v) { return {v, v, v, v}; }
enum class Display : uint8_t { Flex, Grid, None };
enum class FlexDirection : uint8_t { Row, Column, RowReverse, ColumnReverse };
enum class Align : uint8_t { Auto, Start, End, Center, Stretch };
enum class Justify : uint8_t { Start, End, Center, SpaceBetween, SpaceAround, SpaceEvenly };
enum class PositionType : uint8_t { Relative, Absolute };
enum class Overflow : uint8_t { Visible, Clip, Scroll };
// Plain ECS component, layout only. No drawing or editor-specific types.
struct Node {
    Val width, height, min_width, min_height, max_width, max_height;
    Val left, right, top, bottom;
    Edges margin, padding, border;
    Val row_gap, column_gap, flex_basis;
    float flex_grow = 0, flex_shrink = 1, aspect_ratio = 0;
    Display display = Display::Flex;
    FlexDirection flex_direction = FlexDirection::Row;
    Align align_items = Align::Stretch, align_self = Align::Auto, justify_items = Align::Stretch,
          justify_self = Align::Auto;
    Justify justify_content = Justify::Start;
    PositionType position_type = PositionType::Relative;
    Overflow overflow_x = Overflow::Visible, overflow_y = Overflow::Visible;
};
enum class TrackUnit : uint8_t { Auto, Px, Percent, Fr };
struct GridTrack {
    float value{};
    TrackUnit unit = TrackUnit::Auto;
};
constexpr GridTrack track_px(float v) { return {v, TrackUnit::Px}; }
constexpr GridTrack fr(float v) { return {v, TrackUnit::Fr}; }
constexpr GridTrack track_percent(float v) { return {v, TrackUnit::Percent}; }
struct GridTemplate {
    const GridTrack *columns;
    uint32_t column_count;
    const GridTrack *rows;
    uint32_t row_count;
};
// Zero-based, UINT32_MAX for automatic placement. Explicit spans must fit declared grid.
struct GridPlacement {
    uint32_t column = UINT32_MAX, row = UINT32_MAX, column_span = 1, row_span = 1;
};
} // namespace veingine::ui_ecs
