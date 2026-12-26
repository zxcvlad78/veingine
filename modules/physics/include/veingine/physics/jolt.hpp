#pragma once
#include "veingine/physics/backend.hpp"

namespace veingine::physics {
// Optional Jolt implementation. No Jolt types cross the public API.
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
Backend3D jolt_backend();
#endif
} // namespace veingine::physics
