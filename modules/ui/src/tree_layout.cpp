#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <float.h>
#include <math.h>
#include <string.h>
namespace veingine::ui::tree_detail {
float length(const UiTree *t, Val v, float available, float automatic) {
    double x = automatic;
    switch (v.unit) {
    case Unit::Auto:
        break;
    case Unit::Px:
        x = v.value;
        break;
    case Unit::Percent:
        x = double(v.value) * available / 100;
        break;
    case Unit::Vw:
        x = double(v.value) * t->viewport.width / 100;
        break;
    case Unit::Vh:
        x = double(v.value) * t->viewport.height / 100;
        break;
    }
    return fabs(x) <= FLT_MAX ? float(x) : NAN;
}

namespace {
struct Sides {
    float top, right, bottom, left;
};
static bool val_ok(Val v, bool negative = false) {
    return v.unit <= Unit::Vh && isfinite(v.value) && (negative || v.value >= 0);
}
static bool edges_ok(Edges e, bool negative = false) {
    return val_ok(e.top, negative) && val_ok(e.right, negative) && val_ok(e.bottom, negative) &&
           val_ok(e.left, negative);
}
static bool node_ok(const Node &n) {
    return val_ok(n.width) && val_ok(n.height) && val_ok(n.min_width) && val_ok(n.min_height) &&
           val_ok(n.max_width) && val_ok(n.max_height) && val_ok(n.left, true) && val_ok(n.right, true) &&
           val_ok(n.top, true) && val_ok(n.bottom, true) && edges_ok(n.margin, true) && edges_ok(n.padding) &&
           edges_ok(n.border) && val_ok(n.row_gap) && val_ok(n.column_gap) && val_ok(n.flex_basis) &&
           isfinite(n.flex_grow) && n.flex_grow >= 0 && isfinite(n.flex_shrink) && n.flex_shrink >= 0 &&
           isfinite(n.aspect_ratio) && n.aspect_ratio >= 0 && n.display <= Display::None &&
           n.flex_direction <= FlexDirection::ColumnReverse && n.align_items <= Align::Stretch &&
           n.align_self <= Align::Stretch && n.justify_items <= Align::Stretch &&
           n.justify_self <= Align::Stretch && n.justify_content <= Justify::SpaceEvenly &&
           n.position_type <= PositionType::Absolute && n.overflow_x <= Overflow::Scroll &&
           n.overflow_y <= Overflow::Scroll;
}
static Sides sides(const UiTree *t, Edges e, float width) {
    return {length(t, e.top, width, 0), length(t, e.right, width, 0), length(t, e.bottom, width, 0),
            length(t, e.left, width, 0)};
}
static float horizontal(Sides e) { return e.left + e.right; }
static float vertical(Sides e) { return e.top + e.bottom; }
static bool finite(Sides e) {
    return isfinite(e.top) && isfinite(e.right) && isfinite(e.bottom) && isfinite(e.left) &&
           isfinite(horizontal(e)) && isfinite(vertical(e));
}
static bool row(const Node &n) {
    return n.flex_direction == FlexDirection::Row || n.flex_direction == FlexDirection::RowReverse;
}
static bool reverse(const Node &n) {
    return n.flex_direction == FlexDirection::RowReverse || n.flex_direction == FlexDirection::ColumnReverse;
}
static bool flow(const Record &r) {
    return r.node->display != Display::None && r.node->position_type == PositionType::Relative;
}
static Val dimension(const Node &n, bool x) { return x ? n.width : n.height; }
static Val minimum(const Node &n, bool x) { return x ? n.min_width : n.min_height; }
static Val maximum(const Node &n, bool x) { return x ? n.max_width : n.max_height; }
static float min_size(UiTree *t, const Node &n, bool x, float available) {
    return length(t, minimum(n, x), available, 0);
}
static float max_size(UiTree *t, const Node &n, bool x, float available) {
    float lo = min_size(t, n, x, available), hi = length(t, maximum(n, x), available, FLT_MAX);
    return isfinite(lo) && isfinite(hi) ? fmaxf(lo, hi) : NAN;
}
static float clamp_size(UiTree *t, const Node &n, bool x, float available, float size) {
    float lo = min_size(t, n, x, available), hi = length(t, maximum(n, x), available, FLT_MAX);
    if (!isfinite(lo) || !isfinite(hi) || !isfinite(size))
        return NAN;
    return fmaxf(lo, fminf(fmaxf(lo, hi), fmaxf(0, size)));
}
static float preferred(UiTree *t, const Record &r, bool x, float available) {
    return clamp_size(t, *r.node, x, available,
                      length(t, dimension(*r.node, x), available, x ? r.intrinsic.x : r.intrinsic.y));
}
static float natural_size(UiTree *t, const Record &r, bool x) {
    Val v = dimension(*r.node, x);
    float natural = x ? r.intrinsic.x : r.intrinsic.y;
    return clamp_size(t, *r.node, x, 0,
                      v.unit == Unit::Percent || v.unit == Unit::Auto ? natural : length(t, v, 0, natural));
}
static void aspect(const Node &n, float &w, float &h) {
    if (n.aspect_ratio > 0) {
        if (n.width.unit == Unit::Auto && n.height.unit != Unit::Auto)
            w = h * n.aspect_ratio;
        else if (n.height.unit == Unit::Auto && n.width.unit != Unit::Auto)
            h = w / n.aspect_ratio;
    }
}
static ui::UiRect content_box(const UiTree *t, ui::UiRect r, const Node &n, float parent_width) {
    auto p = sides(t, n.padding, parent_width), b = sides(t, n.border, parent_width);
    if (!finite(p) || !finite(b))
        return {NAN, 0, 0, 0};
    float left = fminf(r.width, p.left + b.left), right = fminf(r.width - left, p.right + b.right),
          top = fminf(r.height, p.top + b.top), bottom = fminf(r.height - top, p.bottom + b.bottom);
    return {r.x + left, r.y + top, r.width - left - right, r.height - top - bottom};
}
static bool track_ok(const GridTrack &g) {
    return g.unit <= TrackUnit::Fr && isfinite(g.value) && g.value >= 0;
}
static TreeStatus grid_validate(const UiTree *t, const Record &r) {
    if (!r.grid || !r.grid->columns || !r.grid->rows || !r.grid->column_count || !r.grid->row_count)
        return TREE_INVALID;
    if (r.grid->column_count > t->config.max_grid_tracks || r.grid->row_count > t->config.max_grid_tracks)
        return TREE_LIMIT;
    for (uint32_t i = 0; i < r.grid->column_count; ++i)
        if (!track_ok(r.grid->columns[i]))
            return TREE_INVALID;
    for (uint32_t i = 0; i < r.grid->row_count; ++i)
        if (!track_ok(r.grid->rows[i]))
            return TREE_INVALID;
    return TREE_OK;
}
// Packed row bitsets: spans are checked/marked a machine word at a time.
static size_t grid_words(uint32_t cols) { return (size_t(cols) - 1) / 64 + 1; }
static uint64_t span_mask(uint32_t word, uint32_t first, uint32_t last) {
    const uint32_t lo = word == first / 64 ? first % 64 : 0;
    const uint32_t hi = word == last / 64 ? last % 64 : 63;
    return (UINT64_MAX << lo) & (UINT64_MAX >> (63 - hi));
}
static bool area_free(const UiTree *t, uint32_t cols, uint32_t row, uint32_t col, uint32_t rs, uint32_t cs) {
    const uint32_t last = col + cs - 1;
    const size_t words = grid_words(cols);
    for (uint32_t y = row; y < row + rs; ++y) {
        const auto *bits = t->occupied + size_t(y) * words;
        for (uint32_t w = col / 64; w <= last / 64; ++w)
            if (bits[w] & span_mask(w, col, last))
                return false;
    }
    return true;
}
static void mark(UiTree *t, uint32_t cols, const Record &r) {
    const uint32_t last = r.cell.col + r.cell.col_span - 1;
    const size_t words = grid_words(cols);
    for (uint32_t y = r.cell.row; y < r.cell.row + r.cell.row_span; ++y) {
        auto *bits = t->occupied + size_t(y) * words;
        for (uint32_t w = r.cell.col / 64; w <= last / 64; ++w)
            bits[w] |= span_mask(w, r.cell.col, last);
    }
}
static TreeStatus place_grid(UiTree *t, Record &p) {
    auto status = grid_validate(t, p);
    if (status != TREE_OK)
        return status;
    uint32_t cols = p.grid->column_count, rows = p.grid->row_count;
    memset(t->occupied, 0, grid_words(cols) * rows * sizeof(uint64_t));
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        r.cell = {};
        if (!flow(r))
            continue;
        GridPlacement g = r.placement ? *r.placement : GridPlacement{};
        if (!g.column_span || !g.row_span || g.column_span > cols || g.row_span > rows ||
            (g.column != none && g.column > cols - g.column_span) ||
            (g.row != none && g.row > rows - g.row_span))
            return TREE_INVALID;
        r.cell.row_span = g.row_span;
        r.cell.col_span = g.column_span;
        r.cell.row = g.row;
        r.cell.col = g.column;
        if (g.row != none && g.column != none) {
            r.cell.placed = true;
            mark(t, cols, r);
        }
    }
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        if (!flow(r) || r.cell.placed)
            continue;
        uint32_t y0 = r.cell.row == none ? 0 : r.cell.row,
                 y1 = r.cell.row == none ? rows - r.cell.row_span : r.cell.row,
                 x0 = r.cell.col == none ? 0 : r.cell.col,
                 x1 = r.cell.col == none ? cols - r.cell.col_span : r.cell.col;
        for (uint32_t y = y0; y <= y1 && !r.cell.placed; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
                if (area_free(t, cols, y, x, r.cell.row_span, r.cell.col_span)) {
                    r.cell.row = y;
                    r.cell.col = x;
                    r.cell.placed = true;
                    mark(t, cols, r);
                    break;
                }
        if (!r.cell.placed)
            return TREE_LIMIT;
    }
    return TREE_OK;
}
static float tracks(UiTree *t, Record &p, bool x, float available, float parent_width, float gap,
                    bool intrinsic, float *sizes, float *offsets) {
    const auto *g = x ? p.grid->columns : p.grid->rows;
    uint32_t n = x ? p.grid->column_count : p.grid->row_count;
    if (!isfinite(gap))
        return NAN;
    double fractions = 0;
    for (uint32_t i = 0; i < n; ++i) {
        auto track = g[i];
        sizes[i] = track.unit == TrackUnit::Px ? track.value
                   : track.unit == TrackUnit::Percent && !intrinsic
                       ? float(double(track.value) * available / 100)
                       : 0;
        if (!isfinite(sizes[i]))
            return NAN;
        if (track.unit == TrackUnit::Fr)
            fractions += track.value;
    }
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        const auto &r = t->records[i];
        if (!flow(r))
            continue;
        uint32_t begin = x ? r.cell.col : r.cell.row, span = x ? r.cell.col_span : r.cell.row_span;
        auto m = sides(t, r.node->margin, parent_width);
        float want = (intrinsic ? natural_size(t, r, x) : preferred(t, r, x, available)) +
                     (x ? horizontal(m) : vertical(m));
        if (!isfinite(want))
            return NAN;
        double have = double(gap) * (span - 1);
        uint32_t flexible = 0;
        for (uint32_t k = begin; k < begin + span; ++k) {
            have += sizes[k];
            if (g[k].unit == TrackUnit::Auto || (intrinsic && g[k].unit == TrackUnit::Fr))
                ++flexible;
        }
        if (flexible && want > have) {
            float add = float((want - have) / flexible);
            for (uint32_t k = begin; k < begin + span; ++k)
                if (g[k].unit == TrackUnit::Auto || (intrinsic && g[k].unit == TrackUnit::Fr))
                    sizes[k] += add;
        }
    }
    double total = double(gap) * (n - 1);
    for (uint32_t i = 0; i < n; ++i)
        total += sizes[i];
    if (!intrinsic && fractions > 0) {
        double free = fmax(0, double(available) - total);
        for (uint32_t i = 0; i < n; ++i)
            if (g[i].unit == TrackUnit::Fr)
                sizes[i] = float(free * g[i].value / fractions);
    }
    total = 0;
    for (uint32_t i = 0; i < n; ++i) {
        offsets[i] = float(total);
        total += sizes[i];
        if (!isfinite(total) || total > FLT_MAX)
            return NAN;
        if (i + 1 < n) {
            total += gap;
            if (total > FLT_MAX)
                return NAN;
        }
    }
    offsets[n] = float(total);
    return float(total);
}
static TreeStatus intrinsic(UiTree *t, Record &r) {
    const auto &n = *r.node;
    if (!node_ok(n))
        return TREE_INVALID;
    if (r.scroll && (!isfinite(r.scroll->x) || !isfinite(r.scroll->y)))
        return TREE_INVALID;
    if (n.display == Display::None) {
        r.intrinsic = {};
        return TREE_OK;
    }
    ui::UiPoint size{};
    if(r.text_field){
        float scale{};
        const auto *font=static_cast<const TextFont *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_font));
        if(!text_scale(font,&scale))return TREE_INVALID;
        size.y=font->font->line_height*scale;
        if(!isfinite(size.y)||size.y<=0)return TREE_INVALID;
    }
    if (auto *text = static_cast<const Text *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text))) {
        auto *font = static_cast<const TextFont *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_font));
        float scale{};
        if (!text_scale(font, &scale) || (text->length && !text->bytes))
            return TREE_INVALID;
        const auto *align =
            static_cast<const TextLayout *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_layout));
        if (align && (align->align > TextAlign::Right || (align->ellipsize&&align->wrap_words)))
            return TREE_INVALID;
        size = ui::ui_measure_text(*font->font, text->bytes, text->length);
        size.x *= scale;
        size.y *= scale;
        if (!isfinite(size.x) || !isfinite(size.y) || size.y <= 0)
            return TREE_INVALID;
    }
    if (auto *image = static_cast<const ImageNode *>(ecs::ecs_get_const(t->world, r.entity, t->ids.image))) {
        if (!isfinite(image->intrinsic.x) || !isfinite(image->intrinsic.y) || image->intrinsic.x < 0 ||
            image->intrinsic.y < 0)
            return TREE_INVALID;
        size.x = fmaxf(size.x, image->intrinsic.x);
        size.y = fmaxf(size.y, image->intrinsic.y);
    }
    float gx = length(t, n.column_gap, 0, 0), gy = length(t, n.row_gap, 0, 0);
    if(r.virtual_list){
        // Logical list length must never inflate the allocated viewport.
    }else if (n.display == Display::Grid) {
        auto status = place_grid(t, r);
        if (status != TREE_OK)
            return status;
        const float w = tracks(t, r, true, 0, 0, gx, true, t->columns, t->column_offsets),
                    h = tracks(t, r, false, 0, 0, gy, true, t->rows, t->row_offsets);
        if (!isfinite(w) || !isfinite(h))
            return TREE_INVALID;
        size.x = fmaxf(size.x, w);
        size.y = fmaxf(size.y, h);
    } else {
        bool x = row(n);
        double main = 0, cross = 0;
        uint32_t count = 0;
        for (uint32_t i = r.first; i != none; i = t->records[i].next) {
            auto &child = t->records[i];
            if (!flow(child))
                continue;
            auto m = sides(t, child.node->margin, 0);
            double a = (x ? natural_size(t, child, true) : natural_size(t, child, false)) +
                       (x ? horizontal(m) : vertical(m));
            double z = (x ? natural_size(t, child, false) : natural_size(t, child, true)) +
                       (x ? vertical(m) : horizontal(m));
            if (!isfinite(a) || !isfinite(z))
                return TREE_INVALID;
            main += a;
            cross = fmax(cross, z);
            ++count;
        }
        if (count > 1)
            main += (count - 1) * double(x ? gx : gy);
        if (x) {
            size.x = fmaxf(size.x, float(main));
            size.y = fmaxf(size.y, float(cross));
        } else {
            size.y = fmaxf(size.y, float(main));
            size.x = fmaxf(size.x, float(cross));
        }
    }
    auto p = sides(t, n.padding, 0), b = sides(t, n.border, 0);
    size.x += horizontal(p) + horizontal(b);
    size.y += vertical(p) + vertical(b);
    // Percentage sizes are resolved top-down; intrinsic tracks use natural size for auto/percent.
    if (n.width.unit != Unit::Auto && n.width.unit != Unit::Percent)
        size.x = length(t, n.width, 0, size.x);
    if (n.height.unit != Unit::Auto && n.height.unit != Unit::Percent)
        size.y = length(t, n.height, 0, size.y);
    aspect(n, size.x, size.y);
    if (!isfinite(size.x) || !isfinite(size.y) || size.x < 0 || size.y < 0)
        return TREE_INVALID;
    r.intrinsic = size;
    return TREE_OK;
}
static Align effective(Align value, Align parent) {
    return value == Align::Auto ? (parent == Align::Auto ? Align::Stretch : parent) : value;
}
static float align_offset(Align a, float free) {
    return a == Align::End ? free : a == Align::Center ? free * .5f : 0;
}
static float offset(UiTree *t, Val start, Val end, float available) {
    return start.unit != Unit::Auto ? length(t, start, available, 0)
           : end.unit != Unit::Auto ? -length(t, end, available, 0)
                                    : 0;
}
static void relative(UiTree *t, Record &r, ui::UiRect base) {
    r.assigned.x += offset(t, r.node->left, r.node->right, base.width);
    r.assigned.y += offset(t, r.node->top, r.node->bottom, base.height);
}
static TreeStatus absolute(UiTree *t, Record &r, ui::UiRect base, bool root) {
    auto &n = *r.node;
    auto m = sides(t, n.margin, base.width);
    if (!finite(m))
        return TREE_INVALID;
    float aw = fmaxf(0, base.width - horizontal(m)), ah = fmaxf(0, base.height - vertical(m));
    float l = length(t, n.left, base.width, 0), rr = length(t, n.right, base.width, 0),
          top = length(t, n.top, base.height, 0), bottom = length(t, n.bottom, base.height, 0);
    float w = length(t, n.width, base.width, root ? aw : r.intrinsic.x),
          h = length(t, n.height, base.height, root ? ah : r.intrinsic.y);
    if (n.position_type == PositionType::Absolute && n.width.unit == Unit::Auto &&
        n.left.unit != Unit::Auto && n.right.unit != Unit::Auto)
        w = aw - l - rr;
    if (n.position_type == PositionType::Absolute && n.height.unit == Unit::Auto &&
        n.top.unit != Unit::Auto && n.bottom.unit != Unit::Auto)
        h = ah - top - bottom;
    aspect(n, w, h);
    w = clamp_size(t, n, true, base.width, w);
    h = clamp_size(t, n, false, base.height, h);
    float x = base.x + m.left, y = base.y + m.top;
    if (n.position_type == PositionType::Absolute) {
        x += n.left.unit != Unit::Auto ? l : n.right.unit != Unit::Auto ? aw - w - rr : 0;
        y += n.top.unit != Unit::Auto ? top : n.bottom.unit != Unit::Auto ? ah - h - bottom : 0;
    } else {
        x += offset(t, n.left, n.right, base.width);
        y += offset(t, n.top, n.bottom, base.height);
    }
    r.assigned = {x, y, w, h};
    return detail::rect_valid(r.assigned) ? TREE_OK : TREE_INVALID;
}
static TreeStatus flex(UiTree *t, Record &p, ui::UiRect box) {
    const Node &n = *p.node;
    bool x = row(n), rev = reverse(n);
    float avail = x ? box.width : box.height, other = x ? box.height : box.width,
          gap = length(t, x ? n.column_gap : n.row_gap, avail, 0);
    if (!isfinite(gap))
        return TREE_INVALID;
    double total = 0;
    uint32_t count = 0;
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        if (!flow(r))
            continue;
        auto m = sides(t, r.node->margin, box.width);
        if (!finite(m))
            return TREE_INVALID;
        r.flex = {};
        r.flex.margin_start = x ? (rev ? m.right : m.left) : (rev ? m.bottom : m.top);
        r.flex.margin_end = x ? (rev ? m.left : m.right) : (rev ? m.top : m.bottom);
        r.flex.cross_start = x ? m.top : m.left;
        r.flex.cross_end = x ? m.bottom : m.right;
        r.flex.min_main = min_size(t, *r.node, x, avail);
        r.flex.max_main = max_size(t, *r.node, x, avail);
        float natural = preferred(t, r, x, avail);
        r.flex.base = clamp_size(t, *r.node, x, avail, length(t, r.node->flex_basis, avail, natural));
        r.flex.main = r.flex.base;
        r.flex.frozen = false;
        total += r.flex.main + r.flex.margin_start + r.flex.margin_end;
        ++count;
        if (!isfinite(r.flex.base) || !isfinite(r.flex.min_main) || !isfinite(r.flex.max_main))
            return TREE_INVALID;
    }
    total += count > 1 ? double(gap) * (count - 1) : 0;
    double free = double(avail) - total;
    bool grow = free > 0;
    // Redistribute free space after min/max constraints clamp flex items. All scratch is preallocated.
    for (uint32_t pass = 0; pass < count && fabs(free) > 1e-4; ++pass) {
        double weights = 0;
        for (uint32_t i = p.first; i != none; i = t->records[i].next) {
            auto &r = t->records[i];
            if (!flow(r) || r.flex.frozen)
                continue;
            r.flex.weight = grow ? r.node->flex_grow : double(r.node->flex_shrink) * r.flex.base;
            weights += r.flex.weight;
        }
        if (weights <= 0 || !isfinite(weights))
            break;
        double used = 0;
        bool frozen = false;
        for (uint32_t i = p.first; i != none; i = t->records[i].next) {
            auto &r = t->records[i];
            if (!flow(r) || r.flex.frozen)
                continue;
            double wanted = double(r.flex.main) + free * r.flex.weight / weights;
            float clamped = float(fmax(r.flex.min_main, fmin(r.flex.max_main, wanted)));
            used += double(clamped) - r.flex.main;
            r.flex.main = clamped;
            if (wanted < r.flex.min_main || wanted > r.flex.max_main) {
                r.flex.frozen = true;
                frozen = true;
            }
        }
        free -= used;
        if (!frozen)
            break;
    }
    double occupied = count > 1 ? double(gap) * (count - 1) : 0;
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        if (flow(r))
            occupied += r.flex.main + r.flex.margin_start + r.flex.margin_end;
    }
    float extra = float(fmax(0, double(avail) - occupied)), cursor = 0, between = gap;
    switch (n.justify_content) {
    case Justify::End:
        cursor = extra;
        break;
    case Justify::Center:
        cursor = extra * .5f;
        break;
    case Justify::SpaceBetween:
        if (count > 1)
            between += extra / (count - 1);
        break;
    case Justify::SpaceAround:
        if (count) {
            between += extra / count;
            cursor = extra / (2 * count);
        }
        break;
    case Justify::SpaceEvenly:
        between += extra / (count + 1);
        cursor = extra / (count + 1);
        break;
    case Justify::Start:
        break;
    }
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        if (r.node->display == Display::None)
            continue;
        if (!flow(r)) {
            auto s = absolute(t, r, box, false);
            if (s != TREE_OK)
                return s;
            continue;
        }
        Align align = effective(r.node->align_self, n.align_items);
        float available = fmaxf(0, other - r.flex.cross_start - r.flex.cross_end);
        float cross = preferred(t, r, !x, other);
        if (dimension(*r.node, !x).unit == Unit::Auto) {
            if (r.node->aspect_ratio > 0)
                cross = x ? r.flex.main / r.node->aspect_ratio : r.flex.main * r.node->aspect_ratio;
            else if (align == Align::Stretch)
                cross = available;
        }
        cross = clamp_size(t, *r.node, !x, other, cross);
        cursor += r.flex.margin_start;
        float mainpos = rev ? avail - cursor - r.flex.main : cursor;
        float crosspos = r.flex.cross_start + align_offset(align, available - cross);
        cursor += r.flex.main + r.flex.margin_end + between;
        r.assigned = x ? ui::UiRect{box.x + mainpos, box.y + crosspos, r.flex.main, cross}
                       : ui::UiRect{box.x + crosspos, box.y + mainpos, cross, r.flex.main};
        relative(t, r, box);
        if (!detail::rect_valid(r.assigned))
            return TREE_INVALID;
    }
    return TREE_OK;
}
static TreeStatus grid(UiTree *t, Record &p, ui::UiRect box) {
    const Node &n = *p.node;
    float gx = length(t, n.column_gap, box.width, 0), gy = length(t, n.row_gap, box.height, 0);
    if (!isfinite(gx) || !isfinite(gy))
        return TREE_INVALID;
    float width = tracks(t, p, true, box.width, box.width, gx, false, t->columns, t->column_offsets),
          height = tracks(t, p, false, box.height, box.width, gy, false, t->rows, t->row_offsets);
    if (!isfinite(width) || !isfinite(height))
        return TREE_INVALID;
    for (uint32_t i = p.first; i != none; i = t->records[i].next) {
        auto &r = t->records[i];
        if (r.node->display == Display::None)
            continue;
        if (!flow(r)) {
            auto s = absolute(t, r, box, false);
            if (s != TREE_OK)
                return s;
            continue;
        }
        uint32_t end_col = r.cell.col + r.cell.col_span - 1, end_row = r.cell.row + r.cell.row_span - 1;
        ui::UiRect cell{box.x + t->column_offsets[r.cell.col], box.y + t->row_offsets[r.cell.row],
                        t->column_offsets[end_col] + t->columns[end_col] - t->column_offsets[r.cell.col],
                        t->row_offsets[end_row] + t->rows[end_row] - t->row_offsets[r.cell.row]};
        auto m = sides(t, r.node->margin, box.width);
        if (!finite(m))
            return TREE_INVALID;
        float aw = fmaxf(0, cell.width - horizontal(m)), ah = fmaxf(0, cell.height - vertical(m));
        Align ax = effective(r.node->justify_self, n.justify_items),
              ay = effective(r.node->align_self, n.align_items);
        float w = preferred(t, r, true, cell.width), h = preferred(t, r, false, cell.height);
        if (r.node->width.unit == Unit::Auto && ax == Align::Stretch)
            w = aw;
        if (r.node->height.unit == Unit::Auto && ay == Align::Stretch)
            h = ah;
        aspect(*r.node, w, h);
        w = clamp_size(t, *r.node, true, cell.width, w);
        h = clamp_size(t, *r.node, false, cell.height, h);
        r.assigned = {cell.x + m.left + align_offset(ax, aw - w), cell.y + m.top + align_offset(ay, ah - h),
                      w, h};
        relative(t, r, cell);
        if (!detail::rect_valid(r.assigned))
            return TREE_INVALID;
    }
    return TREE_OK;
}
static ui::UiRect child_clip(const Record &p) {
    auto clip = p.computed.clip, content = p.computed.content;
    auto overlap = detail::intersection(clip, content);
    if (p.node->overflow_x != Overflow::Visible) {
        clip.x = overlap.x;
        clip.width = overlap.width;
    }
    if (p.node->overflow_y != Overflow::Visible) {
        clip.y = overlap.y;
        clip.height = overlap.height;
    }
    return clip;
}
// Returns whether a real, visible portion of the anchored overlay can be
// placed on either side. Use the actual inherited clipping region, not
// a second independent viewport or a synthetic portal.
static bool place_anchored_popup(Record &r,const Record &parent,UiRect clip){
    const auto anchor=detail::intersection(parent.computed.rect,clip);
    auto &rect=r.assigned;
    if(!parent.computed.visible||anchor.width<=0||anchor.height<=0||rect.width<=0||rect.height<=0)return false;
    const auto &p=*r.popup;
    const double gap=p.gap, bottom=double(anchor.y)+anchor.height;
    const double above=double(anchor.y)-clip.y-gap;
    const double below=double(clip.y)+clip.height-bottom-gap;
    if(above<=0&&below<=0)return false;
    bool use_below=p.placement==PopupPlacement::Below;
    const double preferred=use_below?below:above, opposite=use_below?above:below;
    if(preferred<rect.height&&opposite>preferred)use_below=!use_below;
    const double extra=double(anchor.width)-rect.width;
    double x=anchor.x;
    if(p.align==PopupAlign::Center)x+=extra*.5;
    else if(p.align==PopupAlign::End)x+=extra;
    x=fmax(double(clip.x),fmin(x,double(clip.x)+clip.width-rect.width));
    const double y=use_below?bottom+gap:double(anchor.y)-gap-rect.height;
    if(fabs(x)>FLT_MAX||fabs(y)>FLT_MAX)return false;
    rect.x=float(x);rect.y=float(y);
    if(!detail::rect_valid(rect))return false;
    const auto visible=detail::intersection(rect,clip);
    return visible.width>0&&visible.height>0;
}
} // namespace
bool text_scale(const TextFont *font, float *scale) {
    if (!font || !font->font || !detail::font_metrics_valid(*font->font) || !isfinite(font->size) ||
        font->size < 0)
        return false;
    const float native = font->font->nominal_size > 0 ? font->font->nominal_size : font->font->line_height;
    *scale = font->size > 0 ? font->size / native : 1;
    return isfinite(*scale) && *scale > 0;
}
// Specialize only the position pass, using the validated sparse capability
// collected once per tree. No per-node placement checks on ordinary trees.
template<bool Anchored>
static TreeStatus positions(UiTree *t) {
    for (uint32_t i = 0; i < t->count; ++i) {
        auto &r = t->records[t->preorder[i]];
        auto &n = *r.node;
        if (n.display == Display::None || (r.virtual_row&&r.virtual_item==none) || (r.parent != none && !t->records[r.parent].computed.laid_out)) {
            r.computed = {};
            continue;
        }
        const Record *p = r.parent == none ? nullptr : t->records + r.parent;
        ui::UiRect parent_content = p ? p->computed.content : t->viewport;
        if (!p) {
            auto status = absolute(t, r, t->viewport, true);
            if (status != TREE_OK)
                return status;
        }
        const auto clip=p?child_clip(*p):t->viewport;
        if constexpr(Anchored)if(anchored_popup(r)&&(!p||!place_anchored_popup(r,*p,clip))){
            r.computed={};
            continue;
        }
        r.computed = {r.assigned,
                      content_box(t, r.assigned, n, parent_content.width),
                      clip,
                      {},
                      {},
                      r.visible && (!p || p->computed.visible),
                      true};
        if (!detail::rect_valid(r.computed.content) || !detail::rect_valid(r.computed.clip))
            return TREE_INVALID;
        if(r.virtual_list){
            const auto status=virtual_list_layout(t,r);if(status!=TREE_OK)return status;
            continue;
        }
        auto status = n.display == Display::Grid ? grid(t, r, r.computed.content)
                      : r.first != none          ? flex(t, r, r.computed.content)
                                                 : TREE_OK;
        if (status != TREE_OK)
            return status;
        float right = r.computed.content.x + r.computed.content.width,
              bottom = r.computed.content.y + r.computed.content.height;
        for (uint32_t child = r.first; child != none; child = t->records[child].next) {
            const auto &v = t->records[child];
            if constexpr(Anchored)if(anchored_popup(v))continue;
            if (v.node->display != Display::None) {
                right = fmaxf(right, v.assigned.x + v.assigned.width);
                bottom = fmaxf(bottom, v.assigned.y + v.assigned.height);
            }
        }
        auto &c = r.computed;
        float max_x = fmaxf(0, right - c.content.x - c.content.width),
              max_y = fmaxf(0, bottom - c.content.y - c.content.height);
        if (!isfinite(max_x) || !isfinite(max_y))
            return TREE_INVALID;
        c.max_scroll = {n.overflow_x == Overflow::Scroll ? max_x : 0,
                        n.overflow_y == Overflow::Scroll ? max_y : 0};
        if (r.scroll)
            c.scroll = {fminf(c.max_scroll.x, fmaxf(0, r.scroll->x)),
                        fminf(c.max_scroll.y, fmaxf(0, r.scroll->y))};
        for (uint32_t child = r.first; child != none; child = t->records[child].next) {
            auto &v = t->records[child];
            if constexpr(Anchored)if(anchored_popup(v))continue; // placed from current parent geometry in preorder
            v.assigned.x -= c.scroll.x;
            v.assigned.y -= c.scroll.y;
            if (v.node->display != Display::None && !detail::rect_valid(v.assigned))
                return TREE_INVALID;
        }
    }
    return TREE_OK;
}
TreeStatus layout(UiTree *t) {
    for (uint32_t i = t->count; i > 0; --i) {
        auto &r = t->records[t->preorder[i - 1]];
        auto status = intrinsic(t, r);
        if (status != TREE_OK)
            return status;
    }
    return t->has_anchored_popup?positions<true>(t):positions<false>(t);
}
} // namespace veingine::ui::tree_detail
