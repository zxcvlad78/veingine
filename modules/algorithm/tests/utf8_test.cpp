#include "veingine/algorithm/utf8.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace a = veingine::algorithm;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "utf8: %s\n", label);
        exit(1);
    }
}
// Encode by base-64 division independently of the decoder.
static size_t encode(uint32_t cp, char *out) {
    if (cp < 128) {
        out[0] = char(cp);
        return 1;
    }
    const size_t width = cp < 2048 ? 2 : cp < 65536 ? 3 : 4;
    for (size_t i = width - 1; i; --i) {
        out[i] = char(128 + cp % 64);
        cp /= 64;
    }
    const uint32_t first[] = {0, 0, 192, 224, 240};
    out[0] = char(first[width] + cp);
    return width;
}
int main() {
    check(!a::utf8_scalar(nullptr, 9).width && !a::utf8_scalar("", 0).width, "empty/null");
    size_t count = 0;
    for (uint32_t cp = 0; cp <= 0x10ffff; ++cp) {
        char bytes[4]{};
        const size_t width = encode(cp, bytes);
        const auto scalar = a::utf8_scalar(bytes, width);
        if (cp >= 0xd800 && cp <= 0xdfff) {
            check(!scalar.width, "surrogates rejected");
            continue;
        }
        check(scalar.value == cp && scalar.width == width, "exact scalar");
        for (size_t prefix = 0; prefix < width; ++prefix)
            check(!a::utf8_scalar(bytes, prefix).width, "truncated scalar");
        ++count;
    }
    const char malformed[][4] = {
        {char(0x80)}, {char(0xbf)}, {char(0xc0), char(0x80)},
        {char(0xc1), char(0xbf)}, {char(0xe0), char(0x9f), char(0xbf)},
        {char(0xf0), char(0x8f), char(0xbf), char(0xbf)},
        {char(0xf4), char(0x90), char(0x80), char(0x80)},
        {char(0xf5), char(0x80), char(0x80), char(0x80)},
        {char(0xff)}, {char(0xc2), 'a'}, {char(0xe1), char(0x80), 0},
        {char(0xf1), char(0x80), char(0x80), '/'}
    };
    for (const auto &bytes : malformed)
        check(!a::utf8_scalar(bytes, sizeof(bytes)).width, "invalid sequence");
    const char text[] = {'\0', char(0xef), char(0xbf), char(0xbd), 'X'};
    check(a::utf8_scalar(text, sizeof(text)).width == 1 &&
          a::utf8_scalar(text, sizeof(text)).value == 0, "valid NUL");
    check(a::utf8_scalar(text + 1, sizeof(text) - 1).value == 0xfffd &&
          a::utf8_scalar(text + 1, sizeof(text) - 1).width == 3, "valid replacement");
    check(a::utf8_scalar(text + 4, 1).value == 'X', "exact next scalar");
    printf("utf8: %zu Unicode scalars, all truncated prefixes and malformed boundaries PASS\n", count);
}
