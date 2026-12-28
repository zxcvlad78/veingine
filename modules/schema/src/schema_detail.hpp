#pragma once
#include "veingine/schema/schema.hpp"
#include <string.h>

namespace veingine::schema::detail {
// Shared private descriptor primitives. Authored file and native/wire paths
// use the identical scalar width, key and lexical rules. No file ownership,
// storage, or registry state is present here.
struct Width {
    size_t size, alignment;
};
static inline Width width(const Property &p) {
    if (p.type != PropertyType::text && (p.text_capacity || p.asset_kind))
        return {};
    switch (p.type) {
    case PropertyType::f32:
        return {sizeof(float), alignof(float)};
    case PropertyType::f64:
        return {sizeof(double), alignof(double)};
    case PropertyType::i32:
        return {sizeof(int32_t), alignof(int32_t)};
    case PropertyType::u32:
        return {sizeof(uint32_t), alignof(uint32_t)};
    case PropertyType::i64:
        return {sizeof(int64_t), alignof(int64_t)};
    case PropertyType::u64:
        return {sizeof(uint64_t), alignof(uint64_t)};
    case PropertyType::boolean:
        return {sizeof(bool), alignof(bool)};
    case PropertyType::text:
        return {p.text_capacity, alignof(char)};
    }
    return {};
}
static_assert(sizeof(bool) == 1 && sizeof(float) == 4 && sizeof(double) == 8);
static inline bool digit(char c) { return c >= '0' && c <= '9'; }
static inline bool key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '-' || c == '.';
}
static inline bool key_valid(const char *s) {
    if (!s || !*s)
        return false;
    for (; *s; ++s)
        if (!key_char(*s))
            return false;
    return true;
}
static inline bool decimal(const char *s, bool floating, bool allow_minus, bool *nonzero = nullptr) {
    if (!s || !*s)
        return false;
    if (*s == '+' || (*s == '-' && allow_minus))
        ++s;
    bool digits = false, nz = false;
    while (digit(*s)) {
        digits = true;
        nz |= *s++ != '0';
    }
    if (floating && *s == '.') {
        ++s;
        while (digit(*s)) {
            digits = true;
            nz |= *s++ != '0';
        }
    }
    if (!digits)
        return false;
    if (floating && (*s == 'e' || *s == 'E')) {
        ++s;
        if (*s == '+' || *s == '-')
            ++s;
        if (!digit(*s))
            return false;
        while (digit(*s))
            ++s;
    }
    if (nonzero)
        *nonzero = nz;
    return *s == 0;
}
static inline bool power2(size_t n) { return n && !(n & (n - 1)); }
static inline bool equal(const char *a, const char *b) { return !strcmp(a, b); }

} // namespace veingine::schema::detail
