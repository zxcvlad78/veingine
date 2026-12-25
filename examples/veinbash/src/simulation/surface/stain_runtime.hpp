#pragma once
#include "content/stain_content.hpp"
namespace veingine::examples::veinbash {
struct World;
struct TerrainDefinition;
struct StainSurfaceLocation {double x,z;float plane_y;uint32_t surface;bool flat;};
// The sole canonical terrain classifier for staging, save validation and
// presentation. Keeps the same v2 authored subcell representative.
bool stain_surface_location(const TerrainDefinition &,const StainContent &,uint32_t cell,uint32_t subcell,StainSurfaceLocation *);
struct StainRuntime;
// One fixed owner-thread staging buffer, at most one event per eligible
// typed impact. The authored total budget includes the scratch and state.
StainRuntime *stain_runtime_create(const StainContent &,const World &,uint32_t event_capacity);
void stain_runtime_destroy(StainRuntime *);
// Position is the actual victim world location; no collision-contact claim.
bool stain_runtime_stage(StainRuntime *,float x,float z,uint32_t fluid,uint32_t volume_ul);
// Called once only at end of a successful authoritative fixed tick.
bool stain_runtime_commit(StainRuntime *,uint64_t dt_ns,float rain);
// Only an unpublished empty restore candidate. On failure it must be destroyed.
// Validate the exact fixed-tick clock and actual canonical terrain surface before
// installing a new bounded state; no extra full-size state allocation.
bool stain_runtime_restore(StainRuntime *,uint64_t tick,uint64_t step_ns,const surface::StainClock &,
                           const surface::StainRecord *,uint32_t count);
bool stain_runtime_clock_matches(const StainRuntime *,uint64_t tick,uint64_t step_ns);
bool stain_runtime_observe(StainRuntime *,size_t bytes,surface::StainChanged,void *);
void stain_runtime_unobserve(StainRuntime *);
const surface::StainState *stain_runtime_state(const StainRuntime *);
}
