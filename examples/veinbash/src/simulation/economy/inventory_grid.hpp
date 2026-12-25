#pragma once
#include "content/economy_capabilities.hpp"
#include <stddef.h>

namespace veingine::examples::veinbash {
// Temporary occupancy projection only. The ledger owns each placement and
// quantity; these words are rebuilt from those records, never persisted.
struct StoragePlacement {uint32_t x,y;bool rotated;};
struct StorageGridScratch {StorageGrid layout;uint64_t *words;size_t word_count;};
bool storage_grid_word_count(StorageGrid,size_t *out);
bool storage_grid_reset(StorageGridScratch);
bool storage_grid_fits(StorageGridScratch,const StorageFootprint &,StoragePlacement);
bool storage_grid_claim(StorageGridScratch,const StorageFootprint &,StoragePlacement);
// Stable row-major traversal, unrotated before rotated at a given position.
// Does not mutate occupancy. Explicit placement uses storage_grid_claim.
bool storage_grid_find(StorageGridScratch,const StorageFootprint &,StoragePlacement *out);
}
