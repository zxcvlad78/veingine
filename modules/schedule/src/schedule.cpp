#include "veingine/schedule/schedule.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::schedule {
static constexpr uint32_t none = UINT32_MAX;
struct Edge {
    SystemId after;
    uint32_t next; // next outgoing edge from the same source
};
struct Batch {
    Phase phase;
    uint32_t begin, end;
    bool parallel_safe;
    uint64_t estimated_cost;
};
enum class RunResult:uint8_t { Failed,Ok,AccessViolation,CallbackException };
struct Schedule {
    ecs::EcsWorld *world;
    jobs::JobPool *pool;
    ScheduleConfig config;
    SystemDesc *systems;
    Access *access;
    Edge *edges;
    SystemId *order;
    uint32_t *head;                          // first outgoing edge per system, none if absent
    uint32_t *indegree, *latest_predecessor; // position+1, zero means no predecessor
    RunResult *result;
    Batch *batches;
    uint32_t system_count, access_count, edge_count, batch_count;
    uint32_t phase_begin[3], phase_end[3];
    size_t bytes;
    bool compiled, running;
    ScheduleStats stats;
    ScheduleStatus last;
};
static bool valid_phase(Phase p) { return p <= Phase::Render; }
static bool account(size_t &n, size_t count, size_t bytes) {
    if (count > (SIZE_MAX - n) / bytes)
        return false;
    n += count * bytes;
    return true;
}
Schedule *schedule_create(ecs::EcsWorld *world, jobs::JobPool *pool, ScheduleConfig cfg) {
    if (!world || !cfg.max_systems)
        return nullptr;
    size_t bytes = sizeof(Schedule);
    if (!account(bytes, cfg.max_systems,
                 sizeof(SystemDesc) + sizeof(SystemId) + 3 * sizeof(uint32_t) + sizeof(RunResult) +
                     sizeof(Batch)) ||
        !account(bytes, cfg.max_accesses, sizeof(Access)) ||
        !account(bytes, cfg.max_order_edges, sizeof(Edge)))
        return nullptr;
    auto *s = static_cast<Schedule *>(calloc(1, sizeof(Schedule)));
    if (!s)
        return nullptr;
    s->world = world;
    s->pool = pool;
    s->config = cfg;
    s->bytes = bytes;
    const size_t n = cfg.max_systems;
    s->systems = static_cast<SystemDesc *>(malloc(n * sizeof(SystemDesc)));
    s->access =
        cfg.max_accesses ? static_cast<Access *>(malloc(size_t(cfg.max_accesses) * sizeof(Access))) : nullptr;
    s->edges = cfg.max_order_edges ? static_cast<Edge *>(malloc(size_t(cfg.max_order_edges) * sizeof(Edge)))
                                   : nullptr;
    s->order = static_cast<SystemId *>(malloc(n * sizeof(SystemId)));
    s->indegree = static_cast<uint32_t *>(malloc(n * sizeof(uint32_t)));
    s->head = static_cast<uint32_t *>(malloc(n * sizeof(uint32_t)));
    s->latest_predecessor = static_cast<uint32_t *>(malloc(n * sizeof(uint32_t)));
    s->result = static_cast<RunResult *>(malloc(n * sizeof(RunResult)));
    s->batches = static_cast<Batch *>(malloc(n * sizeof(Batch)));
    if (!s->systems || !s->order || !s->indegree || !s->head || !s->latest_predecessor || !s->result ||
        !s->batches || (cfg.max_accesses && !s->access) || (cfg.max_order_edges && !s->edges)) {
        schedule_destroy(s);
        return nullptr;
    }
    s->stats.failed_system = UINT32_MAX;
    return s;
}
void schedule_destroy(Schedule *s) {
    if (!s || s->running)
        return;
    free(s->systems);
    free(s->access);
    free(s->edges);
    free(s->order);
    free(s->indegree);
    free(s->head);
    free(s->latest_predecessor);
    free(s->result);
    free(s->batches);
    free(s);
}
ScheduleStatus schedule_add(Schedule *s, SystemDesc d, SystemId *out) {
    if (!s || !out || !d.run || !valid_phase(d.phase) || (d.access_count && !d.access))
        return SCHEDULE_INVALID;
    if (s->running)
        return SCHEDULE_BUSY;
    if (s->system_count == s->config.max_systems || d.access_count > s->config.max_accesses - s->access_count)
        return SCHEDULE_LIMIT;
    for (uint32_t i = 0; i < d.access_count; ++i) {
        ecs::EcsComponentDesc component{};
        if (!ecs::ecs_component_desc(s->world, d.access[i].component, &component) ||
            d.access[i].mode > AccessMode::Write || (i && d.access[i - 1].component >= d.access[i].component))
            return SCHEDULE_INVALID;
    }
    const auto offset = s->access_count;
    if (d.access_count) {
        memcpy(s->access + offset, d.access, size_t(d.access_count) * sizeof(Access));
        d.access = s->access + offset;
    } else
        d.access = nullptr;
    s->access_count += d.access_count;
    const SystemId id = s->system_count++;
    s->systems[id] = d;
    s->head[id] = none;
    s->compiled = false;
    *out = id;
    return SCHEDULE_OK;
}
ScheduleStatus schedule_before(Schedule *s, SystemId before, SystemId after) {
    if (!s || before >= s->system_count || after >= s->system_count || before == after ||
        s->systems[before].phase != s->systems[after].phase)
        return SCHEDULE_INVALID;
    if (s->running)
        return SCHEDULE_BUSY;
    for (uint32_t i = s->head[before]; i != none; i = s->edges[i].next)
        if (s->edges[i].after == after)
            return SCHEDULE_OK;
    if (s->edge_count == s->config.max_order_edges)
        return SCHEDULE_LIMIT;
    s->edges[s->edge_count] = {after, s->head[before]};
    s->head[before] = s->edge_count++;
    s->compiled = false;
    return SCHEDULE_OK;
}
static bool conflict(const SystemDesc &a, const SystemDesc &b) {
    if (!a.parallel_safe || !b.parallel_safe)
        return true;
    uint32_t i = 0, j = 0;
    while (i < a.access_count && j < b.access_count) {
        const auto x = a.access[i], y = b.access[j];
        if (x.component < y.component)
            ++i;
        else if (x.component > y.component)
            ++j;
        else {
            if (x.mode == AccessMode::Write || y.mode == AccessMode::Write)
                return true;
            ++i;
            ++j;
        }
    }
    return false;
}
static bool compatible(const Schedule *s, const Batch &batch, SystemId id) {
    const auto &d = s->systems[id];
    if (!batch.parallel_safe || !d.parallel_safe || batch.phase != d.phase)
        return false;
    // Every predecessor is already placed. A single latest position proves
    // whether any predecessor belongs to the current batch.
    if (s->latest_predecessor[id] > batch.begin)
        return false;
    if (d.access_count)
        for (uint32_t i = batch.begin; i < batch.end; ++i) {
            const auto other = s->order[i];
            if (conflict(s->systems[other], d))
                return false;
        }
    return true;
}
ScheduleStatus schedule_compile(Schedule *s) {
    if (!s)
        return SCHEDULE_INVALID;
    if (s->running)
        return SCHEDULE_BUSY;
    if (s->compiled)
        return SCHEDULE_OK;
    memset(s->indegree, 0, size_t(s->system_count) * sizeof(uint32_t));
    memset(s->latest_predecessor, 0, size_t(s->system_count) * sizeof(uint32_t));
    for (uint32_t i = 0; i < s->edge_count; ++i)
        ++s->indegree[s->edges[i].after];
    s->batch_count = 0;
    uint32_t used = 0;
    for (uint32_t p = 0; p < 3; ++p) {
        const auto phase = static_cast<Phase>(p);
        s->phase_begin[p] = s->batch_count;
        for (;;) {
            SystemId next = UINT32_MAX;
            bool pending = false;
            for (SystemId i = 0; i < s->system_count; ++i) {
                if (s->indegree[i] == none || s->systems[i].phase != phase)
                    continue;
                pending = true;
                if (!s->indegree[i]) {
                    next = i;
                    break;
                }
            }
            if (!pending)
                break;
            if (next == UINT32_MAX)
                return SCHEDULE_CYCLE;
            s->order[used] = next;
            const auto &d = s->systems[next];
            if (s->batch_count > s->phase_begin[p] && compatible(s, s->batches[s->batch_count - 1], next)) {
                auto &b = s->batches[s->batch_count - 1];
                ++b.end;
                if (d.estimated_cost < b.estimated_cost)
                    b.estimated_cost = d.estimated_cost;
            } else
                s->batches[s->batch_count++] = {phase, used, used + 1, d.parallel_safe, d.estimated_cost};
            // Indegree cannot equal none for a real vertex (at most N-1
            // distinct incoming edges). Reuse it as the placed marker.
            s->indegree[next] = none;
            ++used;
            for (uint32_t i = s->head[next]; i != none; i = s->edges[i].next) {
                const auto after = s->edges[i].after;
                --s->indegree[after];
                s->latest_predecessor[after] = used;
            }
        }
        s->phase_end[p] = s->batch_count;
    }
    s->compiled = true;
    return SCHEDULE_OK;
}
struct BatchRun {
    Schedule *schedule;
    const SystemFrame *frame;
    uint32_t begin;
};
static RunResult invoke_system(const SystemDesc &d,ecs::EcsWorld *world,const SystemFrame &frame) {
    try {
        return d.run(world,frame,d.user)?RunResult::Ok:RunResult::Failed;
    } catch (...) {
        return RunResult::CallbackException;
    }
}
static void run_range(void *opaque, size_t begin, size_t end) {
    const auto &run = *static_cast<const BatchRun *>(opaque);
    auto *s = run.schedule;
    for (size_t i = begin; i < end; ++i) {
        const auto id = s->order[run.begin + i];
        const auto &d = s->systems[id];
        auto &result=s->result[run.begin+i];
#ifdef VEINGINE_ECS_CHECK_ACCESS
        if(d.parallel_safe){
            ecs::EcsAccessScope scope{};
            if(!ecs::ecs_access_begin(&scope,s->world,d.access,d.access_count)){result=RunResult::AccessViolation;continue;}
            const auto outcome=invoke_system(d,s->world,*run.frame);
            result=ecs::ecs_access_end(&scope)?outcome:RunResult::AccessViolation;
            continue;
        }
#endif
        result=invoke_system(d,s->world,*run.frame);
    }
}
static ScheduleStatus finish(Schedule *s, ScheduleStatus status) {
    s->running = false;
    return s->last = status;
}
ScheduleStatus schedule_run(Schedule *s, const SystemFrame &supplied) {
    if (!s)
        return SCHEDULE_INVALID;
    if (s->running)
        return SCHEDULE_BUSY;
    if (!valid_phase(supplied.phase) || (supplied.phase == Phase::Fixed ? (!supplied.tick || supplied.frame)
                                                                        : (!supplied.frame || supplied.tick)))
        return s->last = SCHEDULE_INVALID;
    if (!s->compiled)
        return s->last = SCHEDULE_UNCOMPILED;
    s->running = true;
    auto frame = supplied;
    frame.jobs = s->pool;
    s->stats.last_systems = s->stats.last_parallel_batches = s->stats.last_serial_batches = 0;
    s->stats.failed_system = UINT32_MAX;
    const auto phase = static_cast<uint32_t>(frame.phase);
    for (uint32_t i = s->phase_begin[phase]; i < s->phase_end[phase]; ++i) {
        const auto b = s->batches[i];
        const size_t count = b.end - b.begin;
        BatchRun run{s, &frame, b.begin};
        if (b.parallel_safe) {
            if (!ecs::ecs_lock_structure(s->world))
                return finish(s, SCHEDULE_BUSY);
            jobs::JobStats stats{};
            if (jobs::job_would_parallel(s->pool, count, b.estimated_cost, jobs::job_auto)) {
                const auto r = jobs::job_parallel_for(s->pool, count, b.estimated_cost, jobs::job_auto,
                                                      run_range, &run, &stats);
                if (r.status != jobs::job_ok) {
                    ecs::ecs_unlock_structure(s->world);
                    return finish(s, SCHEDULE_JOB_ERROR);
                }
            } else {
#ifdef VEINGINE_ECS_CHECK_ACCESS
                // Checked callbacks must not dispatch unscoped nested ECS
                // API work to another pool thread. Serial jobs wrapper makes
                // ordinary frame.jobs nested ranges execute on this thread.
                if(s->pool&&s->pool->state){
                    const auto r=jobs::job_parallel_for(s->pool,count,b.estimated_cost,jobs::job_serial,run_range,&run,&stats);
                    if(r.status!=jobs::job_ok){ecs::ecs_unlock_structure(s->world);return finish(s,SCHEDULE_JOB_ERROR);}
                }else
#endif
                    run_range(&run,0,count);
            }
            ecs::ecs_unlock_structure(s->world);
            if (stats.parallel)
                ++s->stats.last_parallel_batches;
            else
                ++s->stats.last_serial_batches;
        } else {
            run_range(&run, 0, count); // exclusive singleton
            ++s->stats.last_serial_batches;
        }
        s->stats.last_systems += static_cast<uint32_t>(count);
        for (uint32_t j = b.begin; j < b.end; ++j)
            if (s->result[j]!=RunResult::Ok) {
                s->stats.failed_system = s->order[j];
                return finish(s,s->result[j]==RunResult::AccessViolation?SCHEDULE_ACCESS_VIOLATION:
                    s->result[j]==RunResult::CallbackException?SCHEDULE_CALLBACK_EXCEPTION:SCHEDULE_STOP);
            }
    }
    return finish(s, SCHEDULE_OK);
}
ScheduleStats schedule_stats(const Schedule *s) {
    if (!s)
        return {};
    auto result = s->stats;
    result.systems = s->system_count;
    result.batches = s->compiled ? s->batch_count : 0;
    result.allocated_bytes = s->bytes;
    return result;
}
ScheduleStatus schedule_last_status(const Schedule *s) { return s ? s->last : SCHEDULE_INVALID; }
static bool fixed(void *opaque, const loop::LoopTick *tick) {
    return schedule_run(static_cast<Schedule *>(opaque), {Phase::Fixed, tick, nullptr, nullptr}) ==
           SCHEDULE_OK;
}
static bool update(void *opaque, const loop::LoopFrame *frame) {
    return schedule_run(static_cast<Schedule *>(opaque), {Phase::Update, nullptr, frame, nullptr}) ==
           SCHEDULE_OK;
}
static bool render(void *opaque, const loop::LoopFrame *frame) {
    return schedule_run(static_cast<Schedule *>(opaque), {Phase::Render, nullptr, frame, nullptr}) ==
           SCHEDULE_OK;
}
loop::LoopCallbacks schedule_callbacks(Schedule *s) { return {s, fixed, update, render}; }
} // namespace veingine::schedule
