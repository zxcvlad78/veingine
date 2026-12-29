#include "veingine/algorithm/grapheme.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace a = veingine::algorithm;
static void check(bool valid, size_t line, const char *label) {
    if (!valid) {
        fprintf(stderr, "grapheme line %zu: %s\n", line, label);
        exit(1);
    }
}
static size_t encode(uint32_t cp, char *out) {
    if (cp < 128) {
        out[0] = char(cp); return 1;
    }
    const size_t width = cp < 2048 ? 2 : cp < 65536 ? 3 : 4;
    for (size_t i = width - 1; i; --i) {
        out[i] = char(128 + cp % 64); cp /= 64;
    }
    const uint32_t first[] = {0, 0, 192, 224, 240};
    out[0] = char(first[width] + cp);
    return width;
}
// Compare the local reverse optimization against independent streaming
// boundaries over diverse multi-cluster sequences and malformed bytes.
static void differential() {
    const uint32_t corpus[]{0x61,0x20,0x0d,0x0a,0x0416,0x0301,0x0600,
        0x0903,0x0915,0x094d,0x0924,0x1100,0x1161,0x11a8,0xac00,0xac01,
        0x1f1f7,0x1f1fa,0x1f469,0x1f4bb,0x200d,0xfe0f,0x1f3fd,
        0x110000}; // last entry emits an invalid byte
    uint32_t random=0xfedcb123;
    for(size_t trial=0;trial<4096;++trial){
        char text[512]{};
        size_t used=0,breaks[128]{},count=0;
        a::GraphemeState state{};
        for(size_t i=0;i<64;++i){
            random^=random<<13;random^=random>>17;random^=random<<5;
            const auto cp=corpus[random%(sizeof(corpus)/sizeof(*corpus))];
            if(cp==0x110000){
                breaks[count++]=used;text[used++]=char(0xff);state={};
            }else{
                if(a::grapheme_push(state,cp))breaks[count++]=used;
                used+=encode(cp,text+used);
            }
        }
        breaks[count++]=used;
        for(size_t i=1;i<count;++i){
            check(a::grapheme_next(text,used,breaks[i-1])==breaks[i],trial,"mixed next");
            for(size_t p=breaks[i-1];p<breaks[i];++p){
                const auto found=a::grapheme_bounds(text,used,p);
                check(found.floor==breaks[i-1]&&found.ceil==(p==breaks[i-1]?p:breaks[i])&&
                      found.previous==(i>1?breaks[i-2]:0),trial,"mixed reverse");
            }
        }
        const auto end=a::grapheme_bounds(text,used,used);
        check(end.floor==used&&end.ceil==used&&end.previous==breaks[count-2],trial,"mixed end");
    }
}
static void malformed_differential() {
    uint32_t random=0xf9ac12d7;
    for(size_t trial=0;trial<4096;++trial){
        char text[64]{};
        for(auto &byte:text){random^=random<<13;random^=random>>17;random^=random<<5;byte=char(random&0xff);}
        size_t breaks[65]{},count=0;
        a::GraphemeState state{};
        for(size_t at=0;at<sizeof(text);){
            const auto v=a::utf8_scalar(text+at,sizeof(text)-at);
            if(!v.width){breaks[count++]=at++;state={};}
            else{
                if(a::grapheme_push(state,v.value))breaks[count++]=at;
                at+=v.width;
            }
        }
        breaks[count++]=sizeof(text);
        for(size_t i=1;i<count;++i){
            check(a::grapheme_next(text,sizeof(text),breaks[i-1])==breaks[i],trial,"malformed next");
            for(size_t p=breaks[i-1];p<breaks[i];++p){
                const auto found=a::grapheme_bounds(text,sizeof(text),p);
                check(found.floor==breaks[i-1]&&found.ceil==(p==breaks[i-1]?p:breaks[i])&&
                      found.previous==(i>1?breaks[i-2]:0),trial,"malformed reverse");
            }
        }
    }
}
int main(int argc, char **argv) {
    check(argc == 2, 0, "Unicode fixture path");
    FILE *fixture = nullptr;
#if defined(_WIN32)
    check(fopen_s(&fixture, argv[1], "rb") == 0 && fixture != nullptr, 0, "open official fixture");
#else
    fixture = fopen(argv[1], "rb");
    check(fixture != nullptr, 0, "open official fixture");
#endif
    // UCD 15.1 test file lines have at most 439 Unicode characters; room for
    // all UTF-8 bytes and line terminator. Oversize lines fail, not truncate.
    char row[4096];
    size_t lines = 0, cases = 0, scalar_count = 0, boundary_count = 0;
    while (fgets(row, sizeof(row), fixture)) {
        ++lines;
        check(strchr(row, '\n') || feof(fixture), lines, "complete test row");
        if (char *comment = strchr(row, '#')) *comment = 0;
        char bytes[sizeof(row)]{};
        size_t breaks[sizeof(row) / 2]{}, count = 0, length = 0;
        a::GraphemeState state{};
        bool expected = false, have_marker = false;
        // The parsing cursor belongs to this row, not a CRT tokenizer's
        // hidden state. Non-ASCII UCD markers are left unchanged.
        constexpr char separators[] = " \t\r\n";
        for (char *cursor = row;;) {
            cursor += strspn(cursor, separators);
            if (!*cursor) break;
            char *token = cursor;
            cursor += strcspn(cursor, separators);
            if (*cursor) *cursor++ = 0;
            if (!strcmp(token, "\xc3\xb7") || !strcmp(token, "\xc3\x97")) {
                check(!have_marker, lines, "one marker per scalar");
                expected = !strcmp(token, "\xc3\xb7"); have_marker = true;
                if (expected) breaks[count++] = length;
                continue;
            }
            char *end = nullptr;
            const auto cp = strtoul(token, &end, 16);
            check(have_marker && end && !*end && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff), lines, "valid scalar");
            check(a::grapheme_push(state, uint32_t(cp)) == expected, lines, "streaming UAX29 boundary");
            length += encode(uint32_t(cp), bytes + length);
            have_marker = false;
            ++scalar_count;
        }
        if (!length) continue;
        check(have_marker && expected && count >= 2 && breaks[0] == 0 && breaks[count - 1] == length, lines, "start/end boundaries");
        for (size_t i = 1; i < count; ++i) {
            check(a::grapheme_next(bytes, length, breaks[i-1]) == breaks[i], lines, "bounded next");
            for (size_t p = breaks[i-1]; p < breaks[i]; ++p) {
                const auto bounds = a::grapheme_bounds(bytes, length, p);
                check(bounds.floor == breaks[i-1] && bounds.ceil == (p == breaks[i-1] ? p : breaks[i]) &&
                      bounds.previous == (i > 1 ? breaks[i-2] : 0), lines, "adjacent boundaries");
            }
        }
        const auto end = a::grapheme_bounds(bytes, length, length);
        check(end.floor == length && end.ceil == length && end.previous == breaks[count - 2], lines, "end boundary");
        ++cases; boundary_count += count;
    }
    check(!ferror(fixture), lines, "read fixture");
    fclose(fixture);
    // Exact fixture count is pinned to avoid an accidentally empty test.
    check(cases == 1187, lines, "complete Unicode 15.1 conformance suite");
    const char malformed[] = {'a', char(0xff), char(0xcc), char(0x81), 'b', char(0xc0)};
    const size_t expected[] = {0, 1, 2, 4, 5, 6};
    for (size_t i = 1; i < sizeof(expected)/sizeof(*expected); ++i)
        check(a::grapheme_next(malformed, sizeof(malformed), expected[i-1]) == expected[i], 0, "invalid bytes isolate clusters");
    differential();
    malformed_differential();
    printf("Unicode 15.1: %zu cases, %zu scalars, %zu boundaries PASS\n", cases, scalar_count, boundary_count);
    puts("4096 x 64 mixed scalar/invalid-byte sequences and 4096 x 64 arbitrary byte spans PASS");
}
