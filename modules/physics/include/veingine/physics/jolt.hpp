#pragma once
#include "veingine/physics/backend.hpp"

namespace veingine::physics {
// Optional Jolt implementation. No Jolt types cross the public API.
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
Backend3D jolt_backend();
// Required task/range capacity and actual helpers borrowed from an existing
// pool. The pinned SDK caps total concurrency; zero helpers stays serial.
uint32_t jolt_required_job_capacity(uint32_t additional_workers);
#endif
} // namespace veingine::physics
