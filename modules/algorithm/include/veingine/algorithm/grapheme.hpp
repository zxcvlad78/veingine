#pragma once
#include "veingine/algorithm/utf8.hpp"
#include "veingine/algorithm/detail/grapheme_data.hpp"

namespace veingine::algorithm {
// Unicode 15.1 extended grapheme cluster segmentation, UAX #29.
// Streaming state is independent of text storage and allocates nothing.
struct GraphemeState {
    detail::GraphemeBreak previous{};
    bool started{};
    bool regional_odd{};
    bool pictograph_extend{};
    bool pictograph_zwj{};
    bool indic_consonant{};
    bool indic_linker{};
};

namespace detail {
inline uint8_t grapheme_properties(uint32_t cp) {
    // All ASCII properties fit this exact partition of the pinned UCD.
    if (cp < 0x80) {
        if (cp == 0x0d) return uint8_t(GraphemeBreak::CR);
        if (cp == 0x0a) return uint8_t(GraphemeBreak::LF);
        return cp < 0x20 || cp == 0x7f ? uint8_t(GraphemeBreak::Control) : 0;
    }
    size_t low = 0, high = sizeof(grapheme_ranges) / sizeof(grapheme_ranges[0]);
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        const auto &range = grapheme_ranges[mid];
        if (cp < range.first) high = mid;
        else if (cp > range.last) low = mid + 1;
        else return range.properties;
    }
    return 0;
}
inline bool grapheme_control(GraphemeBreak value) {
    return value == GraphemeBreak::CR || value == GraphemeBreak::LF || value == GraphemeBreak::Control;
}
inline bool grapheme_break_before(const GraphemeState &state, GraphemeBreak current,
                                  IndicBreak indic, bool pictographic) {
    using G = GraphemeBreak;
    const auto prev = state.previous;
    if (!state.started) return true;                                    // GB1
    if (prev == G::CR && current == G::LF) return false;                // GB3
    if (grapheme_control(prev) || grapheme_control(current)) return true; // GB4/5
    if (prev == G::L && (current == G::L || current == G::V || current == G::LV || current == G::LVT)) return false; // GB6
    if ((prev == G::LV || prev == G::V) && (current == G::V || current == G::T)) return false; // GB7
    if ((prev == G::LVT || prev == G::T) && current == G::T) return false; // GB8
    if (current == G::Extend || current == G::ZWJ || current == G::SpacingMark || prev == G::Prepend) return false; // GB9/9a/9b
    if (indic == IndicBreak::Consonant && state.indic_linker) return false; // GB9c
    if (pictographic && state.pictograph_zwj) return false;             // GB11
    if (current == G::Regional_Indicator && state.regional_odd) return false; // GB12/13
    return true; // GB999
}
struct GraphemeProperties {
    GraphemeBreak gcb;
    IndicBreak indic;
    bool pictograph;
};
inline GraphemeProperties grapheme_decode_properties(uint32_t cp) {
    const uint8_t props = grapheme_properties(cp);
    return {static_cast<GraphemeBreak>(props & 0x0f),
            static_cast<IndicBreak>((props >> 4) & 3), (props & 0x40) != 0};
}
}

inline bool grapheme_push(GraphemeState &state, uint32_t cp) {
    using G = detail::GraphemeBreak;
    using I = detail::IndicBreak;
    const auto [current,indic,pictographic] = detail::grapheme_decode_properties(cp);
    const bool boundary = detail::grapheme_break_before(state,current,indic,pictographic);
    state.regional_odd = current == G::Regional_Indicator && !state.regional_odd;
    state.pictograph_zwj = current == G::ZWJ && state.pictograph_extend;
    state.pictograph_extend = pictographic || (current == G::Extend && state.pictograph_extend);
    if (indic == I::Consonant) {
        state.indic_consonant = true;
        state.indic_linker = false;
    } else if (indic == I::Linker) {
        state.indic_linker = state.indic_consonant;
    } else if (indic != I::Extend) {
        state.indic_consonant = state.indic_linker = false;
    }
    state.previous = current;
    state.started = true;
    return boundary;
}

// Start from an established cluster boundary; length is a bounded byte span.
// No rescan from the start is needed when traversing sequential clusters.
inline size_t grapheme_next(const char *text, size_t length, size_t offset) {
    if (!text || offset >= length) return length;
    const auto first = static_cast<uint8_t>(text[offset]);
    if (first < 0x80 && offset + 1 < length &&
        static_cast<uint8_t>(text[offset + 1]) < 0x80)
        return offset + (first == '\r' && text[offset + 1] == '\n' ? 2 : 1);
    GraphemeState state{};
    while (offset < length) {
        const auto scalar = utf8_scalar(text + offset, length - offset);
        if (!scalar.width) {
            if (state.started) return offset;
            return offset + 1;
        }
        const bool started = state.started;
        if (grapheme_push(state, scalar.value) && started) return offset;
        offset += scalar.width;
    }
    return length;
}

namespace detail {
struct ReverseScalar {
    size_t start;
    GraphemeProperties properties;
    bool valid;
};
// Find the scalar containing byte offset-1. For malformed input the byte
// consumes one position, exactly like the forward cursor.
inline ReverseScalar grapheme_reverse_scalar(const char *text, size_t length, size_t offset) {
    size_t start = offset - 1;
    while (start && offset - start < 4 &&
           (static_cast<uint8_t>(text[start]) & 0xc0) == 0x80) --start;
    const auto scalar = utf8_scalar(text + start,length - start);
    if (!scalar.width || scalar.width < offset - start) return {offset - 1,{},false};
    return {start,grapheme_decode_properties(scalar.value),true};
}
// A local pair may prove a boundary without knowing the earlier context.
// Pass the strongest possible joining state to the SAME forward rule kernel;
// if even that state breaks, this is a safe resynchronization point.
inline bool grapheme_definite_break(const ReverseScalar &left, const ReverseScalar &right) {
    if (!left.valid || !right.valid) return true;
    const auto l=left.properties;
    const auto r=right.properties;
    GraphemeState possible{};
    possible.started=true;
    possible.previous=l.gcb;
    possible.regional_odd=l.gcb==GraphemeBreak::Regional_Indicator;
    possible.pictograph_zwj=l.gcb==GraphemeBreak::ZWJ;
    possible.indic_linker=l.indic==IndicBreak::Extend||l.indic==IndicBreak::Linker;
    return grapheme_break_before(possible,r.gcb,r.indic,r.pictograph);
}
inline size_t grapheme_scan_start(const char *text,size_t length,size_t offset) {
    auto right=grapheme_reverse_scalar(text,length,offset);
    bool found=false;
    while(right.start){
        const auto left=grapheme_reverse_scalar(text,length,right.start);
        if(grapheme_definite_break(left,right)){
            // Two established boundaries leave the previous cluster
            // available even if offset lies inside the last cluster.
            if(found)return right.start;
            found=true;
        }
        right=left;
    }
    return 0;
}
}

struct GraphemeBounds { size_t floor, ceil, previous; };
// Find adjacent boundaries from a provably safe local start; even inside a scalar.
// Worst case (unbounded joining context) is a bounded linear scan, not quadratic.
// previous is strictly before floor when floor is an exact boundary.
inline GraphemeBounds grapheme_bounds(const char *text, size_t length, size_t offset) {
    if (!text || !offset || !length) return {};
    if (offset > length) offset = length;
    // Printable ASCII preceded by ASCII is a single cluster, including
    // when the caret is at the line end. Non-ASCII neighbours need context.
    const auto prev = static_cast<uint8_t>(text[offset - 1]);
    if (prev >= 0x20 && prev < 0x7f &&
        (offset == 1 || static_cast<uint8_t>(text[offset - 2]) < 0x80) &&
        (offset == length || static_cast<uint8_t>(text[offset]) < 0x80))
        return {offset, offset, offset - 1};
    size_t start = detail::grapheme_scan_start(text,length,offset), previous = start;
    while (start < offset) {
        const size_t end = grapheme_next(text, length, start);
        if (end > offset) return {start, end, previous};
        previous = start;
        start = end;
    }
    return {start, start, previous};
}
}
