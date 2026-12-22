#pragma once
#include <stdint.h>

namespace veingine::loop {

// Provided by the POSIX backend. Inject arbitrary monotonic drivers on other platforms.
bool loop_monotonic_now(void *user, uint64_t *out);
bool loop_sleep_until(void *user, uint64_t absolute_ns);

} // namespace veingine::loop
