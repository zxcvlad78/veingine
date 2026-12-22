#pragma once
#include "veingine/scene/transform.hpp"
namespace veingine::scene {
struct Hierarchy;
enum HierarchyStatus { HIERARCHY_OK, HIERARCHY_INVALID, HIERARCHY_LIMIT, HIERARCHY_CYCLE };
struct HierarchyStats {
    uint32_t nodes;
    size_t allocated_bytes;
};
Hierarchy *hierarchy_create(uint32_t max_transforms);
void hierarchy_destroy(Hierarchy *);
HierarchyStats hierarchy_stats(const Hierarchy *);
// Recompute world matrices; no allocation after create. Broken/stale parents,
// missing required components and cycles reject the complete update.
HierarchyStatus hierarchy_update(Hierarchy *, ecs::EcsWorld *, const SceneComponents &);
} // namespace veingine::scene
