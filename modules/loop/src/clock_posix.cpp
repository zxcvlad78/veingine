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
#if defined(VEINGINE_LOOP_CLOCK_NANOSLEEP)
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
#else
    // POSIX systems without TIMER_ABSTIME sleep (including macOS) still
    // use exactly the same monotonic absolute deadline. Re-read the clock
    // after any wakeup instead of accumulating relative sleep drift.
    for (;;) {
        uint64_t now{};
        if (!loop_monotonic_now(nullptr, &now))
            return false;
        if (now >= absolute_ns)
            return true;
        const uint64_t remaining = absolute_ns - now;
        const uint64_t whole = remaining / ns_per_second;
        const time_t seconds = static_cast<time_t>(whole);
        if (seconds < 0 || static_cast<uint64_t>(seconds) != whole)
            return false;
        const timespec delay{seconds, static_cast<long>(remaining % ns_per_second)};
        if (nanosleep(&delay, nullptr) < 0 && errno != EINTR)
            return false;
    }
#endif
}
} // namespace veingine::loop
