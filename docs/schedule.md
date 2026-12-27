# ECS schedule

Independent CMake module `veingine::schedule`: ECS world + loop + jobs.
Each system is a function on the same world, a phase (Fixed, Update, Render),
typed access metadata and borrowed application context. No global scene
registry, virtual systems or per-frame allocation.

- `schedule_add` copies sorted unique component access declarations.
  Write/Read conflicts are conservative; two readers can run concurrently.
  Mark a system parallel-safe only if its actual component accesses match
  declarations and any external resources are independent. GPU/SDL/Lua VM
  access and structural changes use exclusive owner-thread systems unless
  those resources' own contracts allow concurrency.
- `schedule_before` expresses same-phase dependencies. Compile uses a stable,
  registration-ordered topological sort; cycles reject the schedule, not
  arbitrarily break edges. Adjacent compatible systems share batches, with
  barriers between conflicts, explicit dependencies and exclusive systems.
- Parallel work uses the existing bounded JobPool and its auto policy:
  min item count, estimated caller work units, configured grain/cost. If the
  policy would not dispatch, run directly on caller (nested efficient
  data-parallel jobs remain available). No repeated simulation for timing.
  Use measured workload policy, not an unconditional parallel flag. Concurrent
  batches use conservative minimum estimated cost across their systems.
- A structural lock spans each nonstructural group even in serial mode.
  ECS rejects structural mutations; disjoint data writes are permitted.
  The scheduler is not a sandbox: access metadata is a correctness contract,
  not enforced for arbitrary C++ pointer accesses. Never destroy the world,
  close its job pool or unlock the structure inside a system.
- Callback false stops later batches, records the failing system, and
  unwinds the structural lock; systems in the already-dispatched group
  complete. No rollback of simulation effects. Owner thread may recompile
  between frames; adding systems/order edges invalidates compiled schedule.
- `schedule_callbacks` integrates with the existing main loop. Fixed callbacks
  run only for actual fixed ticks, update/render once per frame including
  paused frames as specified by loop. Each phase receives the matching
  immutable loop data; no implicit fixed tick on rendering.

```cpp
// Register component IDs, create world, optional pool.
veingine::schedule::Schedule *schedule =
    veingine::schedule::schedule_create(world, pool, {max_systems, max_accesses, max_edges});
// schedule_add(...), schedule_before(...), schedule_compile(...);
// loop_frame(..., schedule_callbacks(schedule)); then destroy schedule before world/pool.
```

See examples/loop_jobs for actual calibrated per-table computations executed
through this schedule. Unit test covers parallel independent writes, barriers,
reversed explicit order, structural lock, phase order, cycle rejection and
callback failure.

### Native system callback failures

A native C++ exception from a system is reported as
`SCHEDULE_CALLBACK_EXCEPTION` with the first failed system in stable batch
order. Checked ECS access scope is ended even after a throw, and the
structural lock is released after the current batch drains. A detected
access violation takes precedence in the checked build. Later batches do
not execute. Effects already committed by a callback are not rolled back
or retried; the caller decides how to recover from failed simulation work.
The schedule and job pool can be reused after the failure. Native
callbacks remain trusted, including honoring all access-scope lifetimes.
