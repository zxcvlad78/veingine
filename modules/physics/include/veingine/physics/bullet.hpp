#pragma once
#include "veingine/physics/backend.hpp"

namespace veingine::physics {
// Available when the optional Bullet backend is built. No Bullet headers leak.
#if defined(VEINGINE_PHYSICS_HAS_BULLET)
Backend3D bullet_backend();
#endif

} // namespace veingine::physics
