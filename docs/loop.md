# Main loop

Independent module `modules/loop`, target `veingine::loop`. No dependencies
on graphics, ECS or jobs. The owner chooses which work belongs inside fixed
simulation, variable update and render callbacks. Jobs can be scheduled in
those callbacks, with the caller responsible for finishing relevant writes
before the next simulation/render phase.

## Timing contract

- All timestamps and durations are unsigned 64-bit **monotonic nanoseconds**.
  Supply a positive fixed step, frame-delta cap and maximum fixed ticks/frame.
  A frame period of zero explicitly disables pacing.
- Each frame subtracts the previous timestamp and clamps the elapsed duration.
  Accepted duration plus retained fractional accumulator determines whole ticks.
  The loop runs no more than the configured maximum, discards excess whole
  ticks, and preserves the fractional remainder. Quotient/remainder arithmetic
  avoids overflowing a direct sum of elapsed time and pending debt.
- `clamped_ns` accounts for time rejected by the delta limit;
  `catchup_dropped_ns` accounts for whole ticks rejected by the tick limit.
  `dropped_ns` is their sum, per-frame and cumulative. For an uninterrupted
  active simulation without manual stepping, elapsed time equals simulated
  time + fractional accumulator + cumulative dropped time. Pause transitions
  and explicit cancellation intentionally suspend this relationship.
- Each fixed callback runs sequentially with a constant `step_ns` and
  post-step `tick_index`/`simulation_ns` (one-based index). After all fixed
  ticks, update runs once and render runs once. A frame index is also one-based.
  They receive raw duration, clamped variable duration, fixed tick count,
  drop diagnostics and interpolation alpha in `[0,1)`. The engine does not
  automatically interpolate game data.
- The nanosecond step is exact as configured. Frequencies not expressible as an
  integer number of nanoseconds (such as exactly 60 Hz) use the chosen rounded
  step; this is not a rational-rate or wall-clock synchronization guarantee.
- Backward timestamps and counter overflow are rejected before user callbacks
  for a manual frame. No frame or output is written on those failures. Counter
  preflight reserves room for all planned ticks even if a callback would stop
  early. A pacing driver can fail **after** a successfully processed frame,
  for example when an absolute deadline cannot be represented.

## Lifecycle and pacing

The driver `now` and `sleep_until` callbacks use the same reentry guard as frame callbacks. A stop request from `now` does not execute another frame or sleep; resetting or recursively running the same LoopState from a driver callback is rejected.

Zero-initialize caller-owned `LoopState` before first initialization. State
and callbacks belong to one owner thread; do not modify state fields directly,
reenter it, or throw exceptions from callbacks. A callback returning false
stops after that callback (true continues); `loop_stop` can also be used from
an owner-thread callback. Previously completed ticks count even if the frame
is canceled. Planned but unexecuted ticks due to explicit stop are canceled,
not counted as overload debt. Reinitialize outside the frame to start a new
loop after stop. A null callback is a no-op, not an instruction to skip its
phase's time accounting.

`loop_pause(state, paused, now_ns)` rebases the clock when toggling pause,
preserving fractional debt. During pause frames still run variable update
and render with clamped variable delta, but do not accrue simulation debt
or simulation-drop statistics. Any elapsed time intentionally skipped at
the pause transition is not catch-up debt. `loop_step` advances exactly one
fixed tick while paused without variable callbacks or altering the input clock.
Transitions and reinitialization from inside a frame are rejected.

Manual `loop_frame` accepts arbitrary monotonic timestamps. `loop_run` uses
the user-supplied clock and optional absolute sleeper. It schedules a deadline
at each frame's actual start + configured period, sleeps only if work
finishes before the deadline, and proceeds immediately on overruns. It never
deliberately busy-spins for a deadline. An injected sleeper claiming success
without reaching the deadline is rejected. Unpaced mode explicitly allows
the caller to run as fast as its callbacks or external presentation allow.
The run limit is optional (zero means stop/error-driven); the final bounded
frame does not sleep. Drivers and callbacks remain caller-owned; the core's
frame/step/run scheduling does not allocate memory or create threads.

The Linux/POSIX clock backend uses `CLOCK_MONOTONIC` and absolute
`clock_nanosleep` (retries interrupted sleeps). Other platforms can inject
their own monotonic clock and absolute sleeper. The core itself does not
include platform APIs. There is no implicit OS event poll, swap/vsync,
thread-priority change, or frame limiter in addition to the configured driver.

## Example

```cpp
using namespace veingine::loop;
uint64_t initial{};
LoopState state{};
if (!loop_monotonic_now(nullptr, &initial)) return 1;
if (loop_init(&state, {fixed_step_ns, max_frame_delta_ns,
                       max_ticks_per_frame, frame_period_ns}, initial) != LOOP_OK)
    return 1;
LoopCallbacks callbacks{app, fixed_update, variable_update, render};
LoopDriver driver{nullptr, loop_monotonic_now, loop_sleep_until};
LoopStatus result = loop_run(&state, driver, callbacks);
```

All symbols live in `veingine::loop`. Public headers are split by responsibility:
- `veingine/loop/callbacks.hpp`: fixed tick, frame and callback signatures.
- `veingine/loop/core.hpp`: configuration, state and manual frame/step/stop/pause.
- `veingine/loop/driver.hpp`: injected clock/sleeper and continuous loop driver.
- `veingine/loop/clock.hpp`: optional POSIX monotonic clock and sleeper.
The example relies on the Linux/POSIX backend; the fixed/update/render
functions are defined by the application and return true to continue.

## Verification

```sh
cmake -S modules/loop -B /tmp/veingine_loop -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veingine_loop --parallel 1
ctest --test-dir /tmp/veingine_loop --output-on-failure -j1
```

The test covers synthetic jitter and repeated timestamps, backward clock
reads, integer overflow and rounding of maximal interpolation alpha, independent
10,000-frame reference accounting, ordered callbacks, pause and manual step,
reentry/cancellation, fake-clock deadline pacing and overruns (including
premature sleeper failure), and the actual Linux/POSIX five-frame paced loop.
No workload performance or real game FPS is claimed.
