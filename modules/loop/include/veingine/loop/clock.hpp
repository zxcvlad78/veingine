#pragma once
#include <stdint.h>

namespace veingine::loop {

// Native POSIX and Windows backends. Both return integer monotonic nanoseconds
// and sleep until an absolute deadline in the same clock domain.
// Inject arbitrary monotonic drivers on unsupported platforms.
bool loop_monotonic_now(void *user, uint64_t *out);
bool loop_sleep_until(void *user, uint64_t absolute_ns);

} // namespace veingine::loop
