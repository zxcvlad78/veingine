#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>

namespace veingine::examples {
// Nearest-rank percentile of sorted samples (count > 0, percentile 1..100).
// Split the multiplication so even SIZE_MAX samples cannot overflow.
inline size_t percentile_index(size_t count, unsigned percentile) {
    return count / 100 * percentile + ((count % 100) * percentile + 99) / 100 - 1;
}
template <typename T> inline int compare_samples(const void *a, const void *b) {
    const T x = *static_cast<const T *>(a), y = *static_cast<const T *>(b);
    return (x > y) - (x < y);
}
// Strict decimal only (no sign, whitespace or wraparound). The caller sets
// the accepted bound and whether zero is meaningful. Never modify out on error.
inline bool bounded_decimal(const char *text, uint32_t max, uint32_t *out) {
    if (!text || !*text || !out)
        return false;
    uint32_t value = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9')
            return false;
        const uint32_t digit = static_cast<uint32_t>(*text - '0');
        if (value > max / 10 || (value == max / 10 && digit > max % 10))
            return false;
        value = value * 10 + digit;
    }
    *out = value;
    return true;
}
inline bool monotonic_ns(uint64_t *out) {
    timespec stamp{};
    constexpr uint64_t nanoseconds_per_second = UINT64_C(1000000000);
    if (!out || clock_gettime(CLOCK_MONOTONIC, &stamp) || stamp.tv_sec < 0 || stamp.tv_nsec < 0 ||
        static_cast<uint64_t>(stamp.tv_nsec) >= nanoseconds_per_second)
        return false;
    const uint64_t seconds = static_cast<uint64_t>(stamp.tv_sec),
                   nanos = static_cast<uint64_t>(stamp.tv_nsec);
    if (seconds > (UINT64_MAX - nanos) / nanoseconds_per_second)
        return false;
    *out = seconds * nanoseconds_per_second + nanos;
    return true;
}
inline bool elapsed_ns(uint64_t start, uint64_t *out) {
    uint64_t finish{};
    if (!out || !monotonic_ns(&finish) || finish < start)
        return false;
    *out = finish - start;
    return true;
}
} // namespace veingine::examples
