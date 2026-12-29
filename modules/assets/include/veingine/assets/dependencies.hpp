#pragma once
#include "veingine/assets/server.hpp"

namespace veingine::assets {

// Optional owner-side dependency notification storage, reserved once when
// the application knows its actual group/edge budget. No refs or callbacks.
// No per-slot allocation; an unenabled server owns no dependency arrays.
AssetStatus asset_dependency_enable(AssetServer *,uint32_t max_groups,uint32_t max_edges);

struct AssetDependencyGroup {
    uint64_t owner{};
    uint32_t slot{},generation{};
};
// A group is an explicitly owned, mutable set of borrowed exact ready
// handles. Create empty, add each dependency (duplicates are idempotent).
// A failed add changes nothing; caller may release a partially built group.
// No removal except release; no implicit retention or loader scheduling.
AssetStatus asset_dependency_group_create(AssetServer *,AssetDependencyGroup *out);
AssetStatus asset_dependency_group_add(AssetServer *,AssetDependencyGroup,AssetHandle);
AssetStatus asset_dependency_group_release(AssetServer *,AssetDependencyGroup);

// Read on the owner or its existing immutable read phase. Membership and
// revision are valid only while the group and dependencies remain live.
// Successful publication of a member advances revision; final retirement
// of any member permanently invalidates the group. Zero means invalid,
// foreign, retired or exhausted. A new generation is never the old group.
// Adding a distinct member advances the revision; duplicate adds do not.
uint64_t asset_dependency_group_revision(const AssetServer *,AssetDependencyGroup);
bool asset_dependency_group_contains(const AssetServer *,AssetDependencyGroup,AssetHandle);
struct AssetDependencyStats { uint32_t groups,edges,max_groups,max_edges; };
AssetDependencyStats asset_dependency_stats(const AssetServer *);

} // namespace veingine::assets
