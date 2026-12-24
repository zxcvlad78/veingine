#pragma once
#include "projection.hpp"
namespace veingine::examples::veinbash::server::detail {
struct ProjectionRows {
    ecsdb::SnapshotEntity *entities, *deposits;
    uint32_t entity_limit,own{}, foreign{}, deposit_count{};
};
// Fresh selection and explicitly invalidated batch selection share the same
// native candidate scan and stable-ID limits. No duplicate game state.
struct ProjectionIndex;
bool projection_collect(const MatchRuntime &,uint32_t player,ProjectionRows *);
ProjectionIndex *projection_index_create();
void projection_index_destroy(ProjectionIndex *);
void projection_index_invalidate(ProjectionIndex *);
bool projection_collect_batch(ProjectionIndex *,const MatchRuntime &,uint32_t player,ProjectionRows *);
ProjectionIndexStats projection_index_stats(const ProjectionIndex *);
}
