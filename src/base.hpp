#pragma once
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace rts {
struct Error {
    char message[512];
};
[[noreturn]] inline void fail(const char *format, ...) {
    Error e{};
    va_list args;
    va_start(args, format);
    vsnprintf(e.message, sizeof(e.message), format, args);
    va_end(args);
    throw e;
}
template <class T> struct Array {
    T *data{};
    size_t size{}, capacity{};
};
template <class T> inline T *begin(Array<T> &a) { return a.data; }
template <class T> inline const T *begin(const Array<T> &a) { return a.data; }
template <class T> inline T *end(Array<T> &a) { return a.size ? a.data + a.size : a.data; }
template <class T> inline const T *end(const Array<T> &a) { return a.size ? a.data + a.size : a.data; }
template <class T> inline T min_value(T a, T b) { return a < b ? a : b; }
template <class T> inline T max_value(T a, T b) { return a > b ? a : b; }
template <class T> inline T clamp_value(T a, T lo, T hi) { return min_value(max_value(a, lo), hi); }
template <class T> void reserve(Array<T> &a, size_t n) {
    static_assert(__is_trivially_copyable(T), "Array requires trivial value types");
    if (n <= a.capacity)
        return;
    const size_t grown = a.capacity > SIZE_MAX / 2 ? n : max_value(n, max_value(size_t(8), a.capacity * 2));
    if (grown > SIZE_MAX / sizeof(T))
        fail("allocation overflow");
    void *memory = realloc(a.data, grown * sizeof(T));
    if (!memory)
        fail("out of memory");
    a.data = static_cast<T *>(memory);
    a.capacity = grown;
}
template <class T> void resize(Array<T> &a, size_t n) {
    reserve(a, n);
    for (size_t i = a.size; i < n; ++i)
        a.data[i] = T{};
    a.size = n;
}
template <class T> void push(Array<T> &a, T value) {
    reserve(a, a.size + 1);
    a.data[a.size++] = value;
}
template <class T> void clear(Array<T> &a) { a.size = 0; }
template <class T> void release(Array<T> &a) {
    free(a.data);
    a = {};
}
template <class T> Array<T> copy_array(const Array<T> &a) {
    Array<T> out{};
    resize(out, a.size);
    if (a.size)
        memcpy(out.data, a.data, a.size * sizeof(T));
    return out;
}
template <class T> bool contains(const Array<T> &a, T x) {
    for (const auto &item : a)
        if (item == x)
            return true;
    return false;
}
template <class T> void swap_value(T &a, T &b) {
    T t = a;
    a = b;
    b = t;
}
inline bool same(const char *a, const char *b) { return strcmp(a, b) == 0; }
inline void copy_string(char *dst, size_t capacity, const char *src) {
    const size_t n = strlen(src);
    if (n >= capacity)
        fail("string too long");
    memcpy(dst, src, n + 1);
}
inline bool token(FILE *f, char (&out)[256]) {
    const int r = fscanf(f, "%255s", out);
    if (r == 1) {
        if (strlen(out) == 255)
            fail("token too long");
        return true;
    }
    if (feof(f))
        return false;
    fail("invalid input");
}
inline void required_token(FILE *f, char (&out)[256]) {
    if (!token(f, out))
        fail("unexpected end of file");
}
inline int number(const char *text, int lo, int hi) {
    errno = 0;
    char *endptr = nullptr;
    long n = strtol(text, &endptr, 10);
    if (errno || endptr == text || *endptr || n < lo || n > hi)
        fail("invalid integer: %s", text);
    return static_cast<int>(n);
}
inline int integer(FILE *f, int lo, int hi) {
    char t[256];
    required_token(f, t);
    return number(t, lo, hi);
}
inline FILE *open_file(const char *path, const char *mode) {
    FILE *f = fopen(path, mode);
    if (!f)
        fail("cannot open %s", path);
    return f;
}
} // namespace rts
