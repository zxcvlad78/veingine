#include "veingine/loop/clock.hpp"
#include <errno.h>
#include <time.h>

namespace veingine::loop {
static constexpr uint64_t ns_per_second = UINT64_C(1000000000);

bool loop_monotonic_now(void *, uint64_t *out) {
    if (!out)
        return false;
    timespec stamp{};
    if (clock_gettime(CLOCK_MONOTONIC, &stamp) || stamp.tv_sec < 0 || stamp.tv_nsec < 0 ||
        static_cast<uint64_t>(stamp.tv_nsec) >= ns_per_second)
        return false;
    const uint64_t seconds = static_cast<uint64_t>(stamp.tv_sec);
    const uint64_t nanos = static_cast<uint64_t>(stamp.tv_nsec);
    if (seconds > (UINT64_MAX - nanos) / ns_per_second)
        return false;
    *out = seconds * ns_per_second + nanos;
    return true;
}
bool loop_sleep_until(void *, uint64_t absolute_ns) {
    const uint64_t whole = absolute_ns / ns_per_second;
    const time_t seconds = static_cast<time_t>(whole);
    if (seconds < 0 || static_cast<uint64_t>(seconds) != whole)
        return false;
    const timespec deadline{seconds, static_cast<long>(absolute_ns % ns_per_second)};
    int result{};
    do {
        result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, nullptr);
    } while (result == EINTR);
    return result == 0;
}
} // namespace veingine::loop
