#pragma once
#include "content/stain_content.hpp"
#include "simulation/surface/stain_runtime.hpp"
namespace veingine::examples::veinbash {
struct StainView;
struct StainViewConfig {uint32_t visible_limit,dirty_limit;size_t bytes;};
struct StainViewStats {uint64_t revision,cell_reads,due_reads,rebuilds;size_t bytes;uint32_t count;bool overflow;};
// View holds only currently visible selected records; canonical smallest
// keys are retained when the separately authored visual cap is exceeded.
// A sparse authority observation index is opt-in and charged to this budget.
StainView *stain_view_create(StainRuntime *,const StainContent &,uint32_t cell_count,StainViewConfig);
void stain_view_destroy(StainView *);
// Piggyback the existing fog grid publication. No reads of hidden records.
bool stain_view_visibility(StainView *,uint32_t cell,bool visible);
// Between successful ticks; unchanged frame/clock does no mark traversal.
bool stain_view_refresh(StainView *);
const surface::StainRecord *stain_view_rows(const StainView *,uint32_t *count);
StainViewStats stain_view_stats(const StainView *);
}
