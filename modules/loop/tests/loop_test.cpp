#include "veingine/loop/clock.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/loop/driver.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#if defined(VEINGINE_LOOP_POSIX)
#include <signal.h>
#include <sys/time.h>
#endif

using namespace veingine::loop;

static void check(bool valid, const char *description) {
    if (!valid) {
        fprintf(stderr, "loop: %s\n", description);
        exit(1);
    }
}
static bool near(double a, double b) { return fabs(a - b) < 1e-12; }

struct Trace {
    LoopState *state;
    uint64_t ticks, updates, renders;
    uint64_t stop_tick;
    bool stop_update, stop_render, reenter;
    uint64_t step_ns;
};
static bool fixed(void *user, const LoopTick *tick) {
    auto &trace = *static_cast<Trace *>(user);
    ++trace.ticks;
    check(tick->tick_index == trace.ticks && tick->step_ns == trace.step_ns &&
              tick->simulation_ns == trace.ticks * trace.step_ns,
          "fixed tick order and integer simulation time");
    if (trace.reenter) {
        check(loop_init(trace.state, {1, 1, 1, 0}, 0) == LOOP_INVALID, "reinitialize inside callback denied");
        check(loop_frame(trace.state, trace.state->last_ns, {}) == LOOP_INVALID, "recursive frame denied");
        check(loop_pause(trace.state, true, trace.state->last_ns) == LOOP_INVALID,
              "pause inside callback denied");
        check(loop_step(trace.state, {}) == LOOP_INVALID, "recursive manual step denied");
    }
    return trace.stop_tick != tick->tick_index;
}
static bool update(void *user, const LoopFrame *frame) {
    auto &trace = *static_cast<Trace *>(user);
    ++trace.updates;
    check(frame->tick_index == trace.ticks && frame->simulation_ns == trace.ticks * trace.step_ns,
          "update sees most recent fixed state");
    if (trace.stop_update)
        loop_stop(trace.state);
    return true;
}
static bool render(void *user, const LoopFrame *frame) {
    auto &trace = *static_cast<Trace *>(user);
    ++trace.renders;
    check(trace.updates == trace.renders && frame->tick_index == trace.ticks, "render follows update");
    return !trace.stop_render;
}
static LoopCallbacks callbacks(Trace &trace) { return {&trace, fixed, update, render}; }

static void jitter() {
    LoopState state{};
    check(loop_init(&state, {10, 50, 3, 0}, 100) == LOOP_OK, "valid config");
    Trace trace{&state, 0, 0, 0, 0, false, false, true, 10};
    LoopFrame frame{};
    check(loop_frame(&state, 100, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 0 &&
              frame.frame_index == 1 && near(frame.alpha, 0),
          "initial frame");
    check(loop_frame(&state, 106, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 0 &&
              near(frame.alpha, .6),
          "fractional frame");
    check(loop_frame(&state, 111, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 1 &&
              near(frame.alpha, .1),
          "accumulated tick");
    check(loop_frame(&state, 139, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 2 &&
              near(frame.alpha, .9),
          "jitter catchup");
    check(loop_frame(&state, 200, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 3 &&
              frame.raw_delta_ns == 61 && frame.delta_ns == 50 && frame.clamped_ns == 11 &&
              frame.catchup_dropped_ns == 20 && frame.dropped_ns == 31 && near(frame.alpha, .9),
          "clamp and max catchup debt");
    check(state.stats.frames == 5 && state.stats.ticks == 6 && state.stats.simulation_ns == 60 &&
              state.stats.dropped_ns == 31 && state.stats.clamped_ns == 11 &&
              state.stats.catchup_dropped_ns == 20 &&
              state.stats.simulation_ns + state.accumulator_ns + state.stats.dropped_ns == 100 &&
              trace.updates == 5 && trace.renders == 5,
          "accounting and order");
    uint64_t previous_frame = frame.frame_index;
    check(loop_frame(&state, 199, callbacks(trace), &frame) == LOOP_CLOCK_REGRESSION &&
              state.stats.frames == 5 && state.last_ns == 200 && frame.frame_index == previous_frame,
          "clock regression leaves state and output unchanged");
    check(loop_frame(&state, 200, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 0 &&
              frame.delta_ns == 0 && near(frame.alpha, .9),
          "equal timestamp");
}
static void pause_and_stop() {
    LoopState state{};
    check(loop_init(&state, {10, 50, 3, 0}, 0) == LOOP_OK, "pause init");
    Trace trace{&state, 0, 0, 0, 0, false, false, false, 10};
    LoopFrame frame{};
    check(loop_step(&state, callbacks(trace)) == LOOP_INVALID, "step requires pause");
    check(loop_frame(&state, 5, callbacks(trace), &frame) == LOOP_OK && near(frame.alpha, .5),
          "pause remainder");
    check(loop_pause(&state, true, 15) == LOOP_OK, "pause transition");
    check(loop_frame(&state, 1000, callbacks(trace), &frame) == LOOP_OK && frame.paused &&
              frame.fixed_ticks == 0 && frame.delta_ns == 50 && !frame.dropped_ns && near(frame.alpha, .5),
          "paused UI frame no simulation debt");
    check(loop_step(&state, callbacks(trace)) == LOOP_OK && trace.ticks == 1 && trace.updates == 2 &&
              trace.renders == 2 && state.stats.frames == 2 && near(frame.alpha, .5),
          "manual fixed step only");
    check(loop_pause(&state, false, 999) == LOOP_CLOCK_REGRESSION && state.paused, "pause regression atomic");
    check(loop_pause(&state, false, 1005) == LOOP_OK, "resume rebases");
    check(loop_frame(&state, 1009, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 0 &&
              near(frame.alpha, .9),
          "resume no paused debt");
    check(loop_frame(&state, 1010, callbacks(trace), &frame) == LOOP_OK && frame.fixed_ticks == 1 &&
              near(frame.alpha, 0) && trace.ticks == 2,
          "resume preserved fraction");
    trace.stop_update = true;
    check(loop_frame(&state, 1010, callbacks(trace), &frame) == LOOP_STOPPED && trace.updates == 5 &&
              trace.renders == 4,
          "stop update skips render");
    check(loop_frame(&state, 1020, callbacks(trace)) == LOOP_STOPPED &&
              loop_pause(&state, true, 1020) == LOOP_STOPPED && loop_step(&state, {}) == LOOP_STOPPED,
          "terminal stop");

    check(loop_init(&state, {10, 50, 3, 0}, 0) == LOOP_OK, "reinit stopped");
    trace = {&state, 0, 0, 0, 2, false, false, false, 10};
    check(loop_frame(&state, 30, callbacks(trace), &frame) == LOOP_STOPPED && frame.fixed_ticks == 2 &&
              state.stats.ticks == 2 && state.stats.simulation_ns == 20 && !trace.updates && !trace.renders,
          "false fixed callback cancels remaining callbacks");
    check(loop_init(&state, {10, 50, 3, 0}, 0) == LOOP_OK, "render stop init");
    trace = {&state, 0, 0, 0, 0, false, true, false, 10};
    check(loop_frame(&state, 10, callbacks(trace), &frame) == LOOP_STOPPED && trace.renders == 1,
          "false render stops");
}
static void bounds() {
    LoopState state{};
    check(loop_init(&state, {0, 10, 1, 0}, 0) == LOOP_INVALID &&
              loop_init(&state, {10, 0, 1, 0}, 0) == LOOP_INVALID &&
              loop_init(&state, {10, 10, 0, 0}, 0) == LOOP_INVALID && !state.initialized,
          "invalid config atomic");
    check(loop_frame(&state, 0, {}) == LOOP_INVALID, "uninitialized rejected");
    check(loop_init(&state, {UINT64_MAX, UINT64_MAX, 1, 0}, 0) == LOOP_OK, "max-ns initialization");
    LoopFrame frame{};
    check(loop_frame(&state, UINT64_MAX - 1, {}, &frame) == LOOP_OK && frame.alpha < 1 && frame.alpha > .99 &&
              frame.fixed_ticks == 0,
          "alpha never rounds to one");
    check(loop_frame(&state, UINT64_MAX, {}, &frame) == LOOP_OK && frame.fixed_ticks == 1 &&
              state.stats.simulation_ns == UINT64_MAX && near(frame.alpha, 0),
          "max timestamp exact tick");
    check(loop_pause(&state, true, UINT64_MAX) == LOOP_OK && loop_step(&state, {}) == LOOP_OVERFLOW &&
              state.stats.ticks == 1,
          "simulation counter overflow before callbacks");
    check(loop_init(&state, {1, UINT64_MAX, 1, 0}, 0) == LOOP_OK, "max debt init");
    check(loop_frame(&state, UINT64_MAX, {}, &frame) == LOOP_OK && frame.fixed_ticks == 1 &&
              frame.catchup_dropped_ns == UINT64_MAX - 1 && state.stats.dropped_ns == UINT64_MAX - 1,
          "large delta bounded one tick");
}
struct FakeClock {
    uint64_t time, work, sleeps, last_deadline;
    bool fail_now, fail_sleep;
    uint64_t updates;
};
static bool fake_now(void *user, uint64_t *out) {
    auto &clock = *static_cast<FakeClock *>(user);
    if (clock.fail_now)
        return false;
    *out = clock.time;
    return true;
}
static bool fake_sleep(void *user, uint64_t deadline) {
    auto &clock = *static_cast<FakeClock *>(user);
    check(deadline > clock.time, "sleep only if deadline remains");
    ++clock.sleeps;
    clock.last_deadline = deadline;
    if (clock.fail_sleep)
        return false;
    clock.time = deadline;
    return true;
}
static bool fake_work(void *user, const LoopFrame *) {
    auto &clock = *static_cast<FakeClock *>(user);
    ++clock.updates;
    clock.time += clock.work;
    return true;
}
struct ClockSequence {
    uint64_t time[3];
    uint32_t index;
};
static bool sequence_now(void *user, uint64_t *now) {
    auto &sequence = *static_cast<ClockSequence *>(user);
    if (sequence.index >= 3)
        return false;
    *now = sequence.time[sequence.index++];
    return true;
}
static bool unused_sleep(void *, uint64_t) { return false; }
static bool premature_sleep(void *, uint64_t) { return true; }
static void driver() {
    LoopState state{};
    FakeClock clock{0, 3, 0, 0, false, false, 0};
    LoopDriver d{&clock, fake_now, fake_sleep};
    LoopCallbacks work{&clock, nullptr, fake_work, nullptr};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK && loop_run(&state, d, work, 3) == LOOP_OK &&
              clock.updates == 3 && clock.sleeps == 2 && clock.last_deadline == 20 && clock.time == 23 &&
              state.stats.ticks == 2,
          "absolute deadline pacing, no final sleep");
    clock = {0, 15, 0, 0, false, false, 0};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK && loop_run(&state, d, work, 3) == LOOP_OK &&
              !clock.sleeps && state.stats.ticks == 3,
          "overrunning frames skip sleep");
    clock = {0, 0, 0, 0, true, false, 0};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, d, work, 3) == LOOP_CLOCK_ERROR && !state.stats.frames,
          "now failure");
    clock = {0, 0, 0, 0, false, true, 0};
    check(loop_run(&state, d, work, 3) == LOOP_CLOCK_ERROR && state.stats.frames == 1,
          "sleep failure after processed frame");
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, {&clock, fake_now, nullptr}, work, 1) == LOOP_INVALID,
          "pacing requires sleeper");
    clock = {0, 15, 0, 0, false, false, 0};
    check(loop_init(&state, {10, 50, 4, 0}, 0) == LOOP_OK &&
              loop_run(&state, {&clock, fake_now, nullptr}, work, 3) == LOOP_OK && clock.sleeps == 0 &&
              state.stats.ticks == 3,
          "explicit unpaced driver");
    ClockSequence sequence{{0, 5, 4}, 0};
    check(loop_init(&state, {10, 50, 4, 4}, 0) == LOOP_OK &&
              loop_run(&state, {&sequence, sequence_now, unused_sleep}, {}, 3) == LOOP_CLOCK_REGRESSION &&
              state.stats.frames == 1,
          "backward clock between finish and next frame");
    clock = {0, 0, 0, 0, false, false, 0};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, {&clock, fake_now, premature_sleep}, work, 3) == LOOP_CLOCK_ERROR &&
              state.stats.frames == 1,
          "premature sleeper rejected instead of spinning");
    clock = {UINT64_MAX - 5, 0, 0, 0, false, false, 0};
    check(loop_init(&state, {10, 50, 4, 10}, clock.time) == LOOP_OK &&
              loop_run(&state, d, work, 2) == LOOP_OVERFLOW && state.stats.frames == 1 && !clock.sleeps,
          "pacing deadline overflow");
}
struct ReentrantClock {
    LoopState *state;
    uint64_t time;
    unsigned reads, sleeps, stop_read;
};
static bool reentrant_now(void *user, uint64_t *out);
static bool reentrant_sleep(void *user, uint64_t deadline);
static void verify_driver_guard(ReentrantClock &clock) {
    auto *state = clock.state;
    check(loop_init(state, {1, 1, 1, 0}, 0) == LOOP_INVALID &&
              loop_frame(state, state->last_ns, {}) == LOOP_INVALID &&
              loop_run(state, {&clock, reentrant_now, reentrant_sleep}, {}, 1) == LOOP_INVALID &&
              loop_pause(state, true, state->last_ns) == LOOP_INVALID &&
              loop_step(state, {}) == LOOP_INVALID,
          "clock callback cannot mutate or recursively drive loop");
}
static bool reentrant_now(void *user, uint64_t *out) {
    auto &clock = *static_cast<ReentrantClock *>(user);
    verify_driver_guard(clock);
    if (++clock.reads == clock.stop_read)
        loop_stop(clock.state);
    *out = clock.time;
    return true;
}
static bool reentrant_sleep(void *user, uint64_t deadline) {
    auto &clock = *static_cast<ReentrantClock *>(user);
    verify_driver_guard(clock);
    ++clock.sleeps;
    clock.time = deadline;
    return true;
}
static void driver_reentry() {
    LoopState state{};
    ReentrantClock clock{&state, 0, 0, 0, 0};
    LoopDriver d{&clock, reentrant_now, reentrant_sleep};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, d, {}, 2) == LOOP_OK && state.stats.frames == 2 &&
              state.stats.ticks == 1 && clock.reads == 3 && clock.sleeps == 1 && !state.in_frame,
          "driver callbacks blocked without corrupting outer loop");
    clock = {&state, 0, 0, 0, 2};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, d, {}, 2) == LOOP_STOPPED && state.stats.frames == 1 &&
              !clock.sleeps && !state.in_frame,
          "stop in finish clock callback skips pacing wait");
    clock = {&state, 0, 0, 0, 1};
    check(loop_init(&state, {10, 50, 4, 10}, 0) == LOOP_OK &&
              loop_run(&state, d, {}, 2) == LOOP_STOPPED && !state.stats.frames && !state.in_frame,
          "stop in starting clock callback skips frame");
}
static uint32_t random_state = 0x9e3779b9;
static uint32_t random_u32() {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}
static void random_schedules() {
    LoopState state{};
    check(loop_init(&state, {17, 100, 4, 0}, 0) == LOOP_OK, "random init");
    uint64_t now = 0, ticks = 0, acc = 0, clamp = 0, catchup = 0;
    for (uint32_t i = 0; i < 10000; ++i) {
        uint64_t delta = random_u32() % 241;
        now += delta;
        uint64_t accepted = delta > 100 ? 100 : delta;
        clamp += delta - accepted;
        acc += accepted;
        uint64_t whole = acc / 17;
        acc %= 17;
        uint64_t performed = whole > 4 ? 4 : whole;
        ticks += performed;
        catchup += (whole - performed) * 17;
        LoopFrame frame{};
        check(loop_frame(&state, now, {}, &frame) == LOOP_OK && frame.fixed_ticks == performed &&
                  state.stats.ticks == ticks && state.stats.clamped_ns == clamp &&
                  state.stats.catchup_dropped_ns == catchup && state.accumulator_ns == acc &&
                  near(frame.alpha, static_cast<double>(acc) / 17),
              "random reference schedule");
    }
    check(state.stats.simulation_ns + state.accumulator_ns + state.stats.dropped_ns == now,
          "no integer drift under jitter");
}

#if defined(VEINGINE_LOOP_POSIX)
static volatile sig_atomic_t clock_interrupted;
static void clock_alarm(int) { clock_interrupted = 1; }
#endif
#if defined(VEINGINE_LOOP_POSIX) || defined(VEINGINE_LOOP_WINDOWS)
static void real_clock() {
    uint64_t begin{}, finish{};
    check(loop_monotonic_now(nullptr, &begin), "native monotonic clock");
    LoopState state{};
    constexpr uint64_t period = 2000000;
    check(loop_init(&state, {1000000, 100000000, 100, period}, begin) == LOOP_OK, "real init");
    check(loop_run(&state, {nullptr, loop_monotonic_now, loop_sleep_until}, {}, 5) == LOOP_OK &&
              state.stats.frames == 5,
          "real paced run");
    check(loop_monotonic_now(nullptr, &finish) && finish >= begin && finish - begin >= 4 * period,
          "real absolute sleep reaches deadline");
    check(!loop_monotonic_now(nullptr, nullptr) && loop_sleep_until(nullptr, begin),
          "invalid clock output and already elapsed deadline");

    // Check sub-timer-unit rounding and repeated absolute deadlines on the
    // native backend; neither becomes an early successful wait.
    const uint64_t delays[]{1,101,1000000};
    for(uint64_t delay:delays){
        check(loop_monotonic_now(nullptr,&begin)&&loop_sleep_until(nullptr,begin+delay)&&
              loop_monotonic_now(nullptr,&finish)&&finish>=begin+delay,"native short deadline");
    }
#if defined(VEINGINE_LOOP_POSIX)
    // Interrupt a real sleep; both POSIX implementations must retry without
    // returning before the absolute deadline or depending on wall time.
    struct sigaction action{}, previous{};
    action.sa_handler = clock_alarm;
    check(sigemptyset(&action.sa_mask) == 0 && sigaction(SIGALRM, &action, &previous) == 0,
          "install clock interruption");
    itimerval timer{};
    timer.it_value.tv_usec = 2000;
    clock_interrupted = 0;
    check(loop_monotonic_now(nullptr, &begin) && setitimer(ITIMER_REAL, &timer, nullptr) == 0,
          "arm clock interruption");
    constexpr uint64_t interrupted_ns = 20000000;
    check(loop_sleep_until(nullptr, begin + interrupted_ns) &&
          loop_monotonic_now(nullptr, &finish) && finish >= begin + interrupted_ns &&
          clock_interrupted, "interrupted sleep completes absolute deadline");
    timer = {};
    check(setitimer(ITIMER_REAL, &timer, nullptr) == 0 && sigaction(SIGALRM, &previous, nullptr) == 0,
          "restore clock interruption");
#endif
}
#endif
int main() {
    jitter();
    pause_and_stop();
    bounds();
    driver();
    driver_reentry();
    random_schedules();
#if defined(VEINGINE_LOOP_POSIX) || defined(VEINGINE_LOOP_WINDOWS)
    real_clock();
#endif
    puts("Veingine main loop tests passed");
}
