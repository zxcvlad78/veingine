#pragma once
#include <stdint.h>
namespace veingine::physics {
struct CompoundConfig {
    uint32_t max_compounds{},max_children{},max_children_per_body{}; // actual native roots and active child descriptors; all zero disables
};
using CompoundConfig3D=CompoundConfig;
} // namespace veingine::physics
