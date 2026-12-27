#pragma once
#include "veingine/physics/backend2d.hpp"
namespace veingine::physics {
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
Backend2D box2d3_backend();
#endif
} // namespace veingine::physics
