#include "veingine/loop/core.hpp"
#include "veingine/loop/driver.hpp"
#include <math.h>

namespace veingine::loop {

static bool add(uint64_t a, uint64_t b, uint64_t *out) {
    if (b > UINT64_MAX - a)
        return false;
    *out = a + b;
    return true;
}
static bool multiply(uint64_t a, uint64_t b, uint64_t *out) {
    if (b && a > UINT64_MAX / b)
        return false;
    *out = a * b;
    return true;
}
static uint64_t minimum(uint64_t a, uint64_t b) { return a < b ? a : b; }

LoopStatus loop_init(LoopState *state, LoopConfig config, uint64_t initial_ns) {
    if (!state || state->in_frame || !config.fixed_step_ns || !config.max_frame_delta_ns ||
        !config.max_ticks_per_frame)
        return LOOP_INVALID;
    *state = {};
    state->config = config;
    state->last_ns = initial_ns;
    state->initialized = true;
    return LOOP_OK;
}
void loop_stop(LoopState *state) {
    if (state && state->initialized)
        state->stopped = true;
}

static double interpolation(uint64_t fraction, uint64_t step) {
    const double ratio = static_cast<double>(fraction) / static_cast<double>(step);
    // For steps near UINT64_MAX, conversion to double can round step-1 to step.
    return ratio < 1.0 ? ratio : nextafter(1.0, 0.0);
}
static void execute_tick(LoopState *state, LoopCallbacks callbacks) {
    ++state->stats.ticks;
    state->stats.simulation_ns += state->config.fixed_step_ns;
    const LoopTick tick{state->stats.ticks, state->config.fixed_step_ns, state->stats.simulation_ns};
    if (callbacks.fixed && !callbacks.fixed(callbacks.user, &tick))
        state->stopped = true;
}

LoopStatus loop_frame(LoopState *state, uint64_t now_ns, LoopCallbacks callbacks, LoopFrame *out) {
    if (!state || !state->initialized || state->in_frame)
        return LOOP_INVALID;
    if (state->stopped)
        return LOOP_STOPPED;
    if (now_ns < state->last_ns)
        return LOOP_CLOCK_REGRESSION;
    const LoopConfig &config = state->config;
    const uint64_t raw = now_ns - state->last_ns;
    const uint64_t delta = minimum(raw, config.max_frame_delta_ns);
    uint64_t fraction = state->accumulator_ns;
    uint64_t ticks = 0, clamped = 0, catchup = 0, dropped = 0;
    if (!state->paused) {
        clamped = raw - delta;
        // Quotient/remainder avoids overflowing raw nanoseconds plus existing debt.
        uint64_t whole = delta / config.fixed_step_ns;
        const uint64_t remainder = delta % config.fixed_step_ns;
        const uint64_t gap = config.fixed_step_ns - fraction;
        if (remainder >= gap) {
            ++whole;
            fraction = remainder - gap;
        } else {
            fraction += remainder;
        }
        ticks = minimum(whole, config.max_ticks_per_frame);
        if (!multiply(whole - ticks, config.fixed_step_ns, &catchup) || !add(clamped, catchup, &dropped))
            return LOOP_OVERFLOW;
    }
    // Check cumulative counters before running user code. No partial frame on overflow.
    LoopStats future = state->stats;
    uint64_t simulated{};
    if (!multiply(ticks, config.fixed_step_ns, &simulated) || !add(future.frames, 1, &future.frames) ||
        !add(future.ticks, ticks, &future.ticks) ||
        !add(future.simulation_ns, simulated, &future.simulation_ns) ||
        !add(future.dropped_ns, dropped, &future.dropped_ns) ||
        !add(future.clamped_ns, clamped, &future.clamped_ns) ||
        !add(future.catchup_dropped_ns, catchup, &future.catchup_dropped_ns))
        return LOOP_OVERFLOW;

    state->last_ns = now_ns;
    state->accumulator_ns = fraction;
    state->stats.frames = future.frames;
    state->stats.dropped_ns = future.dropped_ns;
    state->stats.clamped_ns = future.clamped_ns;
    state->stats.catchup_dropped_ns = future.catchup_dropped_ns;
    state->in_frame = true;
    uint32_t executed = 0;
    while (executed < ticks && !state->stopped) {
        execute_tick(state, callbacks);
        ++executed;
    }
    const LoopFrame frame{state->stats.frames,
                          state->stats.ticks,
                          state->stats.simulation_ns,
                          raw,
                          delta,
                          executed,
                          dropped,
                          clamped,
                          catchup,
                          interpolation(fraction, config.fixed_step_ns),
                          state->paused};
    if (!state->stopped && callbacks.update && !callbacks.update(callbacks.user, &frame))
        state->stopped = true;
    if (!state->stopped && callbacks.render && !callbacks.render(callbacks.user, &frame))
        state->stopped = true;
    state->in_frame = false;
    if (out)
        *out = frame;
    return state->stopped ? LOOP_STOPPED : LOOP_OK;
}

LoopStatus loop_pause(LoopState *state, bool paused, uint64_t now_ns) {
    if (!state || !state->initialized || state->in_frame)
        return LOOP_INVALID;
    if (state->stopped)
        return LOOP_STOPPED;
    if (now_ns < state->last_ns)
        return LOOP_CLOCK_REGRESSION;
    if (state->paused != paused) {
        state->paused = paused;
        state->last_ns = now_ns;
    }
    return LOOP_OK;
}

LoopStatus loop_step(LoopState *state, LoopCallbacks callbacks) {
    if (!state || !state->initialized || state->in_frame)
        return LOOP_INVALID;
    if (state->stopped)
        return LOOP_STOPPED;
    if (!state->paused)
        return LOOP_INVALID;
    if (state->stats.ticks == UINT64_MAX ||
        state->config.fixed_step_ns > UINT64_MAX - state->stats.simulation_ns)
        return LOOP_OVERFLOW;
    state->in_frame = true;
    execute_tick(state, callbacks);
    state->in_frame = false;
    return state->stopped ? LOOP_STOPPED : LOOP_OK;
}

// Clock callbacks run on the same owner thread as frame callbacks. Prevent
// accidental reentry/reset of the state while the driver is measuring a frame.
static bool driver_now(LoopState *state, LoopDriver driver, uint64_t *out) {
    state->in_frame = true;
    const bool ok = driver.now(driver.user, out);
    state->in_frame = false;
    return ok;
}
static bool driver_sleep(LoopState *state, LoopDriver driver, uint64_t deadline) {
    state->in_frame = true;
    const bool ok = driver.sleep_until(driver.user, deadline);
    state->in_frame = false;
    return ok;
}

LoopStatus loop_run(LoopState *state, LoopDriver driver, LoopCallbacks callbacks, uint64_t max_frames) {
    if (!state || !state->initialized || state->in_frame || !driver.now ||
        (state->config.frame_period_ns && !driver.sleep_until))
        return LOOP_INVALID;
    if (state->stopped)
        return LOOP_STOPPED;
    uint64_t frames = 0;
    uint64_t last_observed = state->last_ns;
    uint64_t not_before = 0;
    while (!state->stopped) {
        uint64_t start{};
        if (!driver_now(state, driver, &start))
            return LOOP_CLOCK_ERROR;
        if (state->stopped)
            return LOOP_STOPPED;
        if (start < last_observed)
            return LOOP_CLOCK_REGRESSION;
        if (start < not_before)
            return LOOP_CLOCK_ERROR;
        not_before = 0;
        last_observed = start;
        LoopStatus status = loop_frame(state, start, callbacks);
        if (status != LOOP_OK)
            return status;
        if (max_frames && ++frames == max_frames)
            return LOOP_OK;
        if (state->config.frame_period_ns) {
            uint64_t finish{}, deadline{};
            if (!add(start, state->config.frame_period_ns, &deadline))
                return LOOP_OVERFLOW;
            if (!driver_now(state, driver, &finish))
                return LOOP_CLOCK_ERROR;
            if (state->stopped)
                return LOOP_STOPPED;
            if (finish < start)
                return LOOP_CLOCK_REGRESSION;
            last_observed = finish;
            // Do not spin or sleep after an overrun. Rebase next deadline on actual frame start.
            if (finish < deadline) {
                if (!driver_sleep(state, driver, deadline))
                    return LOOP_CLOCK_ERROR;
                // A successful sleeper must reach its absolute deadline.
                not_before = deadline;
            }
        }
    }
    return LOOP_STOPPED;
}

} // namespace veingine::loop
