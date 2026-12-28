#pragma once
#include "veingine/physics/backend2d.hpp"
namespace veingine::physics {
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
Backend2D box2d3_backend();
// Both task and range capacity for the pinned SDK, given additional pool
// workers (not including caller). Zero means unsupported worker count.
uint32_t box2d3_required_job_capacity(uint32_t additional_workers);
#endif
} // namespace veingine::physics
