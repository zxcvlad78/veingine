#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::algorithm {
struct Utf8Scalar {
    uint32_t value;
    uint8_t width;
};

// Decode one Unicode scalar from a bounded byte span. Width zero means
// invalid input or an empty span; valid U+0000 has width one.
// No text, filename, control character or recovery policy here.
inline Utf8Scalar utf8_scalar(const char *text, size_t available) {
    if (!text || !available)
        return {};
    const auto first = static_cast<uint8_t>(text[0]);
    if (first < 0x80)
        return {first, 1};
    if (first < 0xc2 || first > 0xf4 || available < 2)
        return {};
    const auto second = static_cast<uint8_t>(text[1]);
    if ((second & 0xc0) != 0x80)
        return {};
    if (first < 0xe0)
        return {uint32_t(first & 0x1f) << 6 | uint32_t(second & 0x3f), 2};
    // The second octet excludes overlong sequences, surrogates and
    // values beyond the Unicode scalar range.
    if (available < 3 || (first == 0xe0 && second < 0xa0) ||
        (first == 0xed && second >= 0xa0))
        return {};
    const auto third = static_cast<uint8_t>(text[2]);
    if ((third & 0xc0) != 0x80)
        return {};
    const uint32_t middle = uint32_t(second & 0x3f) << 6 | uint32_t(third & 0x3f);
    if (first < 0xf0)
        return {uint32_t(first & 0x0f) << 12 | middle, 3};
    if (available < 4 || (first == 0xf0 && second < 0x90) ||
        (first == 0xf4 && second >= 0x90))
        return {};
    const auto fourth = static_cast<uint8_t>(text[3]);
    if ((fourth & 0xc0) != 0x80)
        return {};
    return {uint32_t(first & 7) << 18 | middle << 6 | uint32_t(fourth & 0x3f), 4};
}
}
