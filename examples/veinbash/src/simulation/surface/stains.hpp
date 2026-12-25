#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::examples::veinbash::surface {
// Pure authoritative logical state; no scene, decal, actor, RNG or audio.
// A catalog pair explicitly permits retention. Missing pairs do not stain.
// Units are integer microlitres and nanoseconds at full normalized rainfall.
// Zero drying/washing rates disable that effect. Rates are authored gameplay
// approximations, not a physical fluid dynamics model.
struct StainRule {
    uint32_t fluid,surface,capacity_ul;
    uint64_t dry_ns_per_ul,wash_rain_ns_per_ul;
};
struct StainConfig {
    uint32_t columns,rows,subcells_per_axis,fluid_count,surface_count,max_marks;
    size_t byte_budget;
    const StainRule *rules;uint32_t rule_count; // strictly sorted by fluid,surface; borrowed immutable catalog
};
inline constexpr uint32_t no_fluid=UINT32_MAX;
struct StainKey {uint32_t cell,subcell,fluid;}; // cell and subcell row-major; fluid authored ordinal
struct StainEvent {StainKey key;uint32_t surface,volume_ul;};
// One authoritative batch per simulation instant. Rain fraction is the exact
// residual of normalized Q16 exposure integration (denominator UINT16_MAX).
struct StainClock {
    uint64_t simulation_ns{},rain_ns{},last_batch_ns{};
    uint16_t rain_fraction{};bool has_batch{};
};
// Canonical durable/visible sample at the supplied StainClock, not an ECS
// handle or raw struct wire image. The enclosing adapter must bind authored
// fluid/surface ordinals to exact content keys/fingerprint (future ECSDB).
struct StainRecord {
    StainKey key;uint32_t surface,volume_ul,wet_ul;
    uint64_t dry_remainder_ns,wash_remainder_ns,last_deposit_ns;
};
struct StainApplyStats {uint32_t merged{},inserted{},skipped{},dropped{},evicted{};};
struct StainState;
bool stain_config_valid(const StainConfig &);
StainState *stain_create(const StainConfig &);
void stain_destroy(StainState *);
size_t stain_allocated_bytes(const StainState *);
uint32_t stain_count(const StainState *);
StainClock stain_clock(const StainState *);
// Finite normalized environment rain -> exact integer exposure input.
bool stain_rain_quantize(float,uint16_t *);
// O(1) clock advancement plus O(log capacity) for each mark actually washed
// out. No traversal of units, terrain cells or unexpired marks. No allocation.
bool stain_advance(StainState *,uint64_t dt_ns,uint16_t rain_q16);
// Actual committed inputs only. Caller aggregates one mutable scratch batch
// per current simulation instant. Sorts/coalesces scratch in place; no input
// retained. All malformed records/conflicting surfaces reject before state
// changes. Missing rule/no_fluid/zero volume are normal no-op events. Merge
// existing keys first; excess volume saturates and fresh retained volume can
// rewet old dry stain. At capacity, retain marks with latest wash-expiry,
// then newest deposit, then greatest canonical key; deterministic eviction.
// A successful batch (including empty) consumes this instant; replay rejects.
bool stain_apply(StainState *,StainEvent *,uint32_t count,StainApplyStats *out=nullptr);
// Lazy read at current clock. No allocation or mutation. Missing/unretained
// marks return false. Capture emits exact key-sorted records; caller owns
// bounded output storage. Query count using null out and capacity 0.
bool stain_find(const StainState *,StainKey,StainRecord *);
bool stain_capture(const StainState *,StainRecord *,uint32_t capacity,uint32_t *count,StainClock *);
// Creates an unpublished candidate only; malformed/unordered/duplicate rows
// or invalid clocks return null and never mutate any current state.
StainState *stain_restore(const StainConfig &,const StainClock &,const StainRecord *,uint32_t count);
// Cold ownership/index consistency check for tests and diagnostics.
bool stain_valid(const StainState *);
// Optional read-side observer/index. Disabled dedicated worlds allocate no
// index or per-mark cache. Callback only marks a dirty cell, may not reenter
// or mutate the state, and cannot fail the authoritative operation.
using StainChanged=void (*)(void *,uint32_t cell);
using StainVisitor=bool (*)(void *,const StainRecord &);
bool stain_observe(StainState *,size_t byte_budget,StainChanged,void *);
void stain_unobserve(StainState *);
size_t stain_observer_bytes(const StainState *);
// Query one committed cell from the optional sparse index, current exact
// evaluated rows in unspecified traversal order. Caller must filter fog.
bool stain_visit_cell(const StainState *,uint32_t cell,StainVisitor,void *);
}
