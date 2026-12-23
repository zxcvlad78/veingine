#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::examples::veinbash {
inline bool text_valid(const char *text, size_t n) {
    if (!n)
        return false;
    const auto *p = reinterpret_cast<const uint8_t *>(text);
    for (size_t i = 0; i < n;) {
        const uint8_t first = p[i++];
        uint32_t cp = first, minimum = 0;
        unsigned rest = 0;
        if (first < 0x80) {
        } else if (first >= 0xc2 && first <= 0xdf) {
            cp = first & 0x1f;
            minimum = 0x80;
            rest = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            cp = first & 0x0f;
            minimum = 0x800;
            rest = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            cp = first & 7;
            minimum = 0x10000;
            rest = 3;
        } else
            return false;
        if (rest > n - i)
            return false;
        for (unsigned j = 0; j < rest; ++j) {
            const uint8_t next = p[i++];
            if ((next & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (next & 0x3f);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || cp < 0x20 ||
            (cp >= 0x7f && cp <= 0x9f))
            return false;
    }
    return true;
}
inline bool path_valid(const char *text, size_t n) {
    if (!text_valid(text, n))
        return false;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && (text[i] == '\\' || text[i] == ':'))
            return false;
        if (i == n || text[i] == '/') {
            const size_t count = i - start;
            if (!count || (count == 1 && text[start] == '.') ||
                (count == 2 && text[start] == '.' && text[start + 1] == '.'))
                return false;
            start = i + 1;
        }
    }
    return true;
}
}
