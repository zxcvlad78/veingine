#pragma once
#include "simulation/world/world.hpp"

namespace veingine::examples::veinbash {
// Portable native link projection for save restoration. No raw entity handles
// or catalog indices survive. Each row describes exactly one Owner or Player
// component (both on one entity is invalid for this simulation). A lost HQ has
// headquarters=0, headquarters_placed=true; no stale-handle sentinel.
// A fixed schema text bound is explicit: capture rejects an oversized key.
struct WorldSaveLink {
    uint64_t id{},owner{},headquarters{};
    char starting_building[128]{};
    bool headquarters_placed{};
};
extern const schema::Schema world_save_link_schema;
// Caller supplies bounded output; rows sorted by id, count zero on failure.
// Scratch rows unspecified until success. Only authoritative links captured.
bool world_save_links_collect(const World &,WorldSaveLink *rows,uint32_t capacity,uint32_t *count);
// Unpublished candidate only, after exact composition and stable identities
// are restored. Every Owner/Player row and every target must resolve against
// the candidate. Validate schema, membership, content keys and HQ ownership
// for the whole candidate before any mutation; never add components implicitly.
bool world_save_links_restore(World &,const WorldSaveLink *rows,uint32_t count);
} // namespace veingine::examples::veinbash
