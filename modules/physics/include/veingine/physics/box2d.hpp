#pragma once
#include "veingine/physics/backend2d.hpp"
namespace veingine::physics {
#if defined(VEINGINE_PHYSICS_HAS_BOX2D)
Backend2D box2d_backend();
#endif
} // namespace veingine::physics
