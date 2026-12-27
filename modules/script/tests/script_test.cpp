#include "veingine/script/native.hpp"
#include "veingine/script/reference.hpp"
#include "veingine/script/vm.hpp"
#include <limits.h>
#include "veingine/threading/thread.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
using namespace veingine::script;

static void check(bool valid, const char *description, const char *error = "") {
    if (!valid) {
        fprintf(stderr, "%s: %s\n", description, error);
        exit(1);
    }
}

struct Sample {
    int calls;
    int input;
    int output;
    int second;
};

static void catch_budget(lua_State *state, void *user) {
    auto *caught = static_cast<int *>(user);
    lua_getglobal(state, "spin");
    *caught = lua_pcall(state, 0, 0, 0);
    if (*caught)
        lua_pop(state, 1);
}
static int twice(lua_State *state) {
    auto *sample = static_cast<Sample *>(script_native_context(state));
    ++sample->calls;
    const int number = static_cast<int>(luaL_checkinteger(state, 1));
    lua_pushinteger(state, 2 * number);
    return 1;
}

struct Captured {
    ScriptRef reference;
    ScriptStatus status;
};

static int capture(lua_State *state) {
    auto *capture = static_cast<Captured *>(script_native_context(state));
    capture->status = script_capture_ref(state, 1, &capture->reference);
    lua_pushboolean(state, capture->status == SCRIPT_OK);
    return 1;
}

static int push_arguments(lua_State *state, void *user) {
    lua_pushinteger(state, static_cast<Sample *>(user)->input);
    return 1;
}

static void read_results(lua_State *state, int count, void *user) {
    check(count == 2 && lua_gettop(state) == 2, "result count");
    auto *sample = static_cast<Sample *>(user);
    sample->output = static_cast<int>(luaL_checkinteger(state, 1));
    sample->second = static_cast<int>(luaL_checkinteger(state, 2));
}

static int invalid_arguments(lua_State *, void *) { return 1; }

static ScriptStatus load(ScriptVm *vm, const char *source, char *error, size_t capacity) {
    return script_load(vm, "test", source, strlen(source), error, capacity);
}

struct ClosingProbe {
    ScriptVm *vm;
    ScriptStatus reentry_status;
    ScriptStatus capture_status;
    int finalizers;
    int nested_calls;
};

static void nested_task(lua_State *, void *user) { ++static_cast<ClosingProbe *>(user)->nested_calls; }

static int closing_finalizer(lua_State *state) {
    auto *probe = static_cast<ClosingProbe *>(script_native_context(state));
    ++probe->finalizers;
    probe->reentry_status = script_protect(probe->vm, nested_task, probe, nullptr, 0);
    ScriptRef captured{};
    probe->capture_status = script_capture_ref(state, 1, &captured);
    return 0;
}

static void trusted_test() {
    char error[512]{};
    check(!script_create({1024 * 1024, 4096, 20000, 1, SCRIPT_TRUSTED}, error, sizeof(error)),
          "trusted mode rejects unenforceable instruction budget");
    check(!script_create({1024 * 1024, 4096, 0}, error, sizeof(error)),
          "default restricted mode requires instruction limit");
    auto *vm = script_create({8 * 1024 * 1024, 4096, 0, 1, SCRIPT_TRUSTED}, error, sizeof(error));
    check(vm, "explicit trusted VM", error);
    Sample sample{};
    check(script_register(vm, "native", "twice", twice, &sample, error, sizeof(error)) == SCRIPT_OK,
          "trusted native registration", error);
    check(script_seal_module(vm, "native", error, sizeof(error)) == SCRIPT_INVALID,
          "trusted cannot promise read-only module", error);
    const char *source =
        "assert(jit.status())\n"
        "assert(type(os.clock)=='function' and type(io.open)=='function')\n"
        "assert(type(debug.sethook)=='function' and type(package.loaded)=='table')\n"
        "assert(type(coroutine.create)=='function' and type(pcall)=='function')\n"
        "assert(require('ffi').new('int[1]',37)[0]==37)\n"
        "assert(assert(loadstring(string.dump(function() return 7 end)))()==7)\n"
        "local util=require('jit.util'); jit.opt.start('hotloop=2')\n"
        "local function work(n) local total=0; for i=1,n do total=total+i end; return total end\n"
        "for i=1,10 do assert(work(5000)==12502500) end\n"
        "assert(util.traceinfo(1)~=nil, 'expected a compiled trace')\n"
        "function step(n) return native.twice(n),work(n) end\n"
        "function failure() error('trusted sentinel') end";
    check(load(vm, source, error, sizeof(error)) == SCRIPT_OK, "trusted JIT compiled trace", error);
    ScriptRef ref{};
    check(script_ref_global(vm, "step", &ref, error, sizeof(error)) == SCRIPT_OK,
          "trusted callback reference", error);
    sample.input = 50000;
    check(script_call_ref(vm, ref, push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
                  SCRIPT_OK &&
              sample.output == 100000 && sample.second == 1250025000,
          "trusted unrestricted work", error);
    check(script_call(vm, "failure", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME &&
              strstr(error, "trusted sentinel"),
          "trusted protected runtime error", error);
    check(load(vm, "local x=string.rep('x',16777216)", error, sizeof(error)) == SCRIPT_MEMORY,
          "trusted tracked Lua allocation exceeds cap", error);
    check(script_call_ref(vm, ref, push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
                  SCRIPT_OK &&
              sample.calls == 2,
          "trusted VM reusable after errors", error);
    check(script_release_ref(vm, ref, error, sizeof(error)) == SCRIPT_OK, "trusted callback release", error);
    check(script_memory_peak(vm) <= 8 * 1024 * 1024, "tracked allocation cap");
    ClosingProbe probe{vm, SCRIPT_OK, SCRIPT_OK, 0, 0};
    check(script_register(vm, "native", "closing", closing_finalizer, &probe, error, sizeof(error)) ==
              SCRIPT_OK,
          "register close finalizer", error);
    check(load(vm,
               "closing_object=newproxy(true); getmetatable(closing_object).__gc=function() "
               "native.closing(function() end) end",
               error, sizeof(error)) == SCRIPT_OK,
          "trusted close finalizer", error);
    script_destroy(vm);
    check(probe.finalizers == 1 && probe.nested_calls == 0 && probe.reentry_status == SCRIPT_INVALID &&
              probe.capture_status == SCRIPT_INVALID,
          "finalizers cannot reenter closing VM");
}

struct BenchData {
    int input;
    uint64_t sum;
};

static int benchmark_arguments(lua_State *state, void *user) {
    lua_pushinteger(state, static_cast<BenchData *>(user)->input);
    return 1;
}

static void benchmark_results(lua_State *state, int count, void *user) {
    check(count == 1, "benchmark result count");
    static_cast<BenchData *>(user)->sum += static_cast<uint64_t>(luaL_checkinteger(state, 1));
}

static uint64_t monotonic_ns() {
    timespec stamp{};
    check(clock_gettime(CLOCK_MONOTONIC, &stamp) == 0, "benchmark clock");
    return static_cast<uint64_t>(stamp.tv_sec) * 1000000000 + static_cast<uint64_t>(stamp.tv_nsec);
}

static void run_benchmark(ScriptPolicy policy) {
    constexpr int warmup = 10000;
    constexpr int count = 100000;
    char error[512]{};
    auto *vm = script_create({8 * 1024 * 1024, 4096, policy == SCRIPT_RESTRICTED ? 20000 : 0, 1, policy},
                             error, sizeof(error));
    check(vm, "benchmark VM", error);
    check(load(vm, "function f(n) local r=n; for i=1,16 do r=r+i end; return r end", error, sizeof(error)) ==
              SCRIPT_OK,
          "benchmark source", error);
    ScriptRef ref{};
    check(script_ref_global(vm, "f", &ref, error, sizeof(error)) == SCRIPT_OK, "benchmark reference", error);
    BenchData data{};
    for (int i = 0; i < warmup; ++i) {
        data.input = i;
        check(script_call_ref(vm, ref, benchmark_arguments, 1, benchmark_results, &data, error,
                              sizeof(error)) == SCRIPT_OK,
              "benchmark warmup", error);
    }
    data.sum = 0;
    const uint64_t begin = monotonic_ns();
    for (int i = 0; i < count; ++i) {
        data.input = i;
        check(script_call_ref(vm, ref, benchmark_arguments, 1, benchmark_results, &data, error,
                              sizeof(error)) == SCRIPT_OK,
              "benchmark callback", error);
    }
    const uint64_t elapsed = monotonic_ns() - begin;
    check(data.sum ==
              static_cast<uint64_t>(count) * (count - 1) / 2 + static_cast<uint64_t>(count) * (16 * 17 / 2),
          "benchmark checksum");
    printf("%s: %d callbacks after %d warmup, %.3f ms total, %.1f ns/callback, peak %zu bytes tracked\n",
           policy == SCRIPT_RESTRICTED ? "restricted" : "trusted JIT", count, warmup, elapsed / 1e6,
           static_cast<double>(elapsed) / count, script_memory_peak(vm));
    script_destroy(vm);
}

static void allocation_stability_test() {
    char error[512]{};
    auto *vm = script_create({1024 * 1024, 4096, 20000, 1}, error, sizeof(error));
    check(vm, "allocation-stability VM", error);
    check(load(vm, "function f() end", error, sizeof(error)) == SCRIPT_OK, "allocation-stability source",
          error);
    ScriptRef ref{};
    check(script_ref_global(vm, "f", &ref, error, sizeof(error)) == SCRIPT_OK,
          "allocation-stability callback", error);
    for (int i = 0; i < 128; ++i)
        check(script_call_ref(vm, ref, nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_OK,
              "allocation-stability warmup", error);
    const size_t peak = script_memory_peak(vm);
    const size_t used = script_memory_used(vm);
    for (int i = 0; i < 10000; ++i)
        check(script_call_ref(vm, ref, nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_OK,
              "allocation-stability repeated", error);
    check(script_memory_peak(vm) == peak && script_memory_used(vm) == used,
          "empty pinned callbacks allocate no tracked bytes after warmup");
    script_destroy(vm);
}

struct ForeignProbe {
    ScriptVm *vm;
    ScriptRef reference;
    int entered;
};
static void foreign_task(lua_State *, void *opaque) { ++static_cast<ForeignProbe *>(opaque)->entered; }

static void *foreign_vm(void *opaque) {
    auto &p = *static_cast<ForeignProbe *>(opaque);
    char err[128]{};
    ScriptRef result{};
    const char source[] = "return function() end";
    check(!script_is_owner(p.vm), "wrong owner identified");
    check(script_protect(p.vm, foreign_task, &p, err, sizeof(err)) == SCRIPT_INVALID &&
              script_load(p.vm, "foreign", source, sizeof(source) - 1, err, sizeof(err)) == SCRIPT_INVALID &&
              script_load_ref(p.vm, "foreign", source, sizeof(source) - 1, &result, err, sizeof(err)) ==
                  SCRIPT_INVALID &&
              script_ref_global(p.vm, "unknown", &result, err, sizeof(err)) == SCRIPT_INVALID &&
              script_call_ref(p.vm, p.reference, nullptr, 0, nullptr, nullptr, err, sizeof(err)) ==
                  SCRIPT_INVALID &&
              script_release_ref(p.vm, p.reference, err, sizeof(err)) == SCRIPT_INVALID &&
              script_call_refs(p.vm, nullptr, 0, nullptr, err, sizeof(err)) == SCRIPT_INVALID &&
              script_seal_module(p.vm, "unknown", err, sizeof(err)) == SCRIPT_INVALID,
          "reject foreign VM access");
    check(!script_memory_used(p.vm) && !script_memory_peak(p.vm) && !script_references_used(p.vm),
          "reject foreign stats reads");
    script_destroy(p.vm);
    return nullptr;
}
static void thread_owner_test() {
    char error[128]{};
    auto *vm = script_create({1 << 20, 4096, 10000, 1}, error, sizeof(error));
    check(vm && script_is_owner(vm), "owner VM created", error);
    const char source[] = "return function() end";
    ForeignProbe probe{vm, {}, 0};
    check(script_load_ref(vm, "owner", source, sizeof(source) - 1, &probe.reference, error, sizeof(error)) ==
              SCRIPT_OK,
          "owner callback", error);
    veingine::threading::Thread thread{};
    check(veingine::threading::thread_start(&thread, foreign_vm, &probe) == 0 && veingine::threading::thread_join(&thread) == 0,
          "probe thread");
    check(!probe.entered && script_references_used(vm) == 1 &&
              script_call_ref(vm, probe.reference, nullptr, 0, nullptr, nullptr, error, sizeof(error)) ==
                  SCRIPT_OK,
          "foreign calls leave owner VM live and unchanged", error);
    check(script_release_ref(vm, probe.reference, error, sizeof(error)) == SCRIPT_OK, "owner release", error);
    script_destroy(vm);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        run_benchmark(SCRIPT_RESTRICTED);
        run_benchmark(SCRIPT_TRUSTED);
        return 0;
    }
    check(argc == 1, "unknown argument");
    thread_owner_test();
    char error[512]{};
    const ScriptLimits limits{1024 * 1024, 4096, 20000, 3};
    check(!script_create({1, 0, 0}, error, sizeof(error)), "invalid limits rejected");
    check(!script_create({1, 1, 1}, error, sizeof(error)), "initial memory limit enforced");
    check(!script_create({4096, 4096, 20000, UINT32_MAX}, error, sizeof(error)),
          "oversized reference capacity rejected");
    for (size_t cap = 4096; cap <= 65536; cap *= 2) {
        auto *small = script_create({cap, 4096, 20000}, error, sizeof(error));
        if (small) {
            check(script_memory_peak(small) <= cap, "initialization cap");
            script_destroy(small);
        }
    }
    auto *vm = script_create(limits, error, sizeof(error));
    check(vm, "script state", error);
    Sample sample{};
    check(script_register(vm, "native", "twice", twice, &sample, error, sizeof(error)) == SCRIPT_OK,
          "register native", error);
    check(script_register(vm, "native", "twice", twice, &sample, error, sizeof(error)) != SCRIPT_OK,
          "duplicate native rejected");
    check(script_register(vm, "sealed", "twice", twice, &sample, error, sizeof(error)) == SCRIPT_OK,
          "register sealed module", error);
    check(script_seal_module(vm, "sealed", error, sizeof(error)) == SCRIPT_OK, "seal module", error);
    const char *source =
        "assert(os == nil and io == nil and ffi == nil and package == nil and require == nil)\n"
        "assert(debug == nil and jit == nil and coroutine == nil and pcall == nil and xpcall == nil)\n"
        "assert(load == nil and loadstring == nil and loadfile == nil and dofile == nil)\n"
        "assert(getmetatable == nil and setmetatable == nil and string.dump == nil)\n"
        "assert(math.random == nil and pairs == nil and next == nil and table.foreach == nil)\n"
        "local state = 0\n"
        "function step(n) state=state+1; return native.twice(n), state end\n"
        "function loop() while true do end end\n"
        "function failure() error('sentinel') end\n"
        "function access() return os.execute('invalid') end\n"
        "function edit_module() sealed.twice=nil end\n"
        "function raw_edit_module() rawset(sealed, 'twice', nil) end\n"
        "function sealed_call() return sealed.twice(1) end\n"
        "assert(type(sealed.twice)=='function')\n"
        "function exhaust() local a={} while true do a[#a+1]=string.rep('x',#a+1024) end end\n"
        "assert(table.concat({'a','b'})=='ab' and math.floor(1.7)==1)";
    check(load(vm, source, error, sizeof(error)) == SCRIPT_OK, "restricted source", error);

    for (int i = 1; i <= 1024; ++i) {
        sample.input = i;
        check(script_call(vm, "step", push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
                  SCRIPT_OK,
              "native repeat", error);
        check(sample.output == 2 * i && sample.second == i && sample.calls == i, "ordered execution");
    }
    check(script_call(vm, "edit_module", nullptr, 0, nullptr, nullptr, error, sizeof(error)) ==
              SCRIPT_RUNTIME,
          "module field write denied", error);
    check(script_call(vm, "raw_edit_module", nullptr, 0, nullptr, nullptr, error, sizeof(error)) ==
              SCRIPT_RUNTIME,
          "module rawset denied", error);
    check(script_seal_module(vm, "native", error, sizeof(error)) == SCRIPT_INVALID,
          "late module sealing denied", error);
    check(script_call(vm, "step", invalid_arguments, 0, nullptr, &sample, error, sizeof(error)) ==
              SCRIPT_RUNTIME,
          "argument stack error", error);
    check(script_call(vm, "step", push_arguments, INT_MAX, nullptr, &sample, error, sizeof(error)) ==
              SCRIPT_RUNTIME,
          "unrepresentable result stack rejected", error);
    check(script_call(vm, "missing", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME,
          "missing global", error);
    check(script_call(vm, "failure", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME &&
              strstr(error, "sentinel"),
          "protected Lua error", error);
    check(script_call(vm, "access", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME,
          "OS access denied", error);
    check(script_call(vm, "loop", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_BUDGET,
          "loop budget", error);
    check(load(vm, "while true do end", error, sizeof(error)) == SCRIPT_BUDGET, "load budget", error);
    check(load(vm, "function spin() while true do end end", error, sizeof(error)) == SCRIPT_OK,
          "native catch setup", error);
    int caught = 0;
    check(script_protect(vm, catch_budget, &caught, error, sizeof(error)) == SCRIPT_BUDGET && caught &&
              strstr(error, "budget"),
          "native caught instruction budget still reported", error);

    check(load(vm, "local =", error, sizeof(error)) == SCRIPT_SYNTAX, "syntax error", error);
    const char bytecode[] = {'\x1b', 'L', 'J'};
    check(script_load(vm, "binary", bytecode, sizeof(bytecode), error, sizeof(error)) == SCRIPT_SYNTAX,
          "bytecode denied", error);
    check(script_load(vm, "oversize", "x", limits.source_bytes + 1, error, sizeof(error)) == SCRIPT_INVALID,
          "source limit", error);
    // Single Lua allocation exceeds budget before the source can exhaust instructions.
    check(load(vm, "local x=string.rep('x', 2097152)", error, sizeof(error)) == SCRIPT_MEMORY,
          "memory budget", error);
    check(script_memory_used(vm) <= limits.memory_bytes && script_memory_peak(vm) <= limits.memory_bytes,
          "allocator cap");
    sample.input = 3;
    check(script_call(vm, "step", push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
              SCRIPT_OK,
          "reuse after errors", error);
    check(sample.output == 6 && sample.second == 1025 && sample.calls == 1025 && !*error, "state recovered");
    Captured captured{};
    check(script_register(vm, "native", "capture", capture, &captured, error, sizeof(error)) == SCRIPT_OK,
          "register capture", error);
    check(load(vm, "local offset=17; assert(native.capture(function(n) return n+offset, offset end))", error,
               sizeof(error)) == SCRIPT_OK &&
              captured.status == SCRIPT_OK,
          "capture anonymous closure", error);
    const ScriptRef closure = captured.reference;
    ScriptRef step{}, loop{}, extra{};
    check(script_ref_global(vm, "step", &step, error, sizeof(error)) == SCRIPT_OK, "pin named callback",
          error);
    check(script_ref_global(vm, "loop", &loop, error, sizeof(error)) == SCRIPT_OK, "pin looping callback",
          error);
    check(script_references_used(vm) == 3, "ref count");
    check(script_ref_global(vm, "failure", &extra, error, sizeof(error)) == SCRIPT_REFERENCE_LIMIT,
          "ref limit", error);
    check(load(vm, "assert(not native.capture(function() end)); step=nil", error, sizeof(error)) ==
                  SCRIPT_OK &&
              captured.status == SCRIPT_REFERENCE_LIMIT,
          "ref capture limit", error);
    for (int i = 1; i <= 1024; ++i) {
        sample.input = i;
        check(script_call_ref(vm, closure, push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
                  SCRIPT_OK,
              "pinned callback repeated", error);
        check(sample.output == i + 17 && sample.second == 17, "callback state and result");
    }
    sample.input = 9;
    check(script_call(vm, "step", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME,
          "global removed", error);
    check(script_call_ref(vm, step, push_arguments, 2, read_results, &sample, error, sizeof(error)) ==
                  SCRIPT_OK &&
              sample.output == 18 && sample.second == 1026,
          "pinned global survives rebinding", error);
    check(script_call_ref(vm, loop, nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_BUDGET,
          "pinned loop budget", error);
    size_t completed{};
    const ScriptInvocation batch[] = {{step, push_arguments, 2, read_results, &sample},
                                      {step, push_arguments, 2, read_results, &sample},
                                      {loop, nullptr, 0, nullptr, nullptr},
                                      {step, push_arguments, 2, read_results, &sample}};
    check(script_call_refs(vm, batch, 2, &completed, error, sizeof(error)) == SCRIPT_OK && completed == 2 &&
              sample.second == 1028,
          "batch successful ordered execution", error);
    check(script_call_refs(vm, batch, 4, &completed, error, sizeof(error)) == SCRIPT_BUDGET &&
              completed == 2 && sample.second == 1030,
          "batch stops at first failure", error);
    auto *foreign = script_create(limits, error, sizeof(error));
    check(foreign, "second VM", error);
    check(script_call_ref(foreign, closure, nullptr, 0, nullptr, nullptr, error, sizeof(error)) ==
              SCRIPT_INVALID,
          "foreign reference denied", error);
    script_destroy(foreign);
    check(script_release_ref(vm, closure, error, sizeof(error)) == SCRIPT_OK, "release callback", error);
    check(script_release_ref(vm, closure, error, sizeof(error)) == SCRIPT_INVALID, "double release rejected",
          error);
    check(script_references_used(vm) == 2, "released slot count");
    check(script_ref_global(vm, "failure", &extra, error, sizeof(error)) == SCRIPT_OK, "reuse slot", error);
    check(extra.slot == closure.slot && extra.generation != closure.generation, "generation changed");
    check(script_call_ref(vm, closure, nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_INVALID,
          "stale callback cannot invoke replacement", error);
    check(script_call_ref(vm, extra, nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME &&
              strstr(error, "sentinel"),
          "pinned error protected", error);
    check(script_release_ref(vm, extra, error, sizeof(error)) == SCRIPT_OK, "release replacement", error);
    check(script_release_ref(vm, step, error, sizeof(error)) == SCRIPT_OK, "release global", error);
    check(script_release_ref(vm, loop, error, sizeof(error)) == SCRIPT_OK, "release loop", error);
    check(script_references_used(vm) == 0, "references all released");
    check(script_memory_peak(vm) <= limits.memory_bytes, "reference memory cap");
    script_destroy(vm);
    auto *recreated = script_create(limits, error, sizeof(error));
    check(recreated, "recreated VM", error);
    check(load(recreated, "function f() end", error, sizeof(error)) == SCRIPT_OK, "recreated source", error);
    ScriptRef fresh{};
    check(script_ref_global(recreated, "f", &fresh, error, sizeof(error)) == SCRIPT_OK, "recreated callback",
          error);
    check(fresh.vm_id != closure.vm_id, "VM identity not recycled");
    check(script_call_ref(recreated, closure, nullptr, 0, nullptr, nullptr, error, sizeof(error)) ==
              SCRIPT_INVALID,
          "destroyed VM handle denied", error);
    script_destroy(recreated);
    trusted_test();
    allocation_stability_test();
    puts("Veingine LuaJIT scripting passed");
}
