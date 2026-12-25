#pragma once
#include "simulation/world/world.hpp"
#include "veingine/ecsdb/snapshot.hpp"
namespace veingine::examples::veinbash {
// Optional native portable identity index. NetworkIdentity lives in ECS; the
// bounded hash index only accelerates lookup and never authorizes commands.
// IDs are monotonic within an authoritative match, independent of ECS handles.
bool world_identity_create(World &,size_t budget);
void world_identity_destroy(World &);
bool world_identity_enabled(const World &);
// Owner-thread publication protocol: prepare capacity/counter before creating
// entities, validate their zeroed identity components before fallible setup,
// then publish after setup/terrain commit. Setup must not publish other IDs.
// credit may consume only a previously admitted obligation from the same
// transaction. Remaining obligations always protect handle and ID capacity.
bool world_identity_prepare(World &,uint32_t count,uint32_t credit=0);
bool world_identity_can_publish(const World &,const ecs::EcsEntity *,uint32_t count,uint32_t credit=0);
bool world_identity_publish(World &,const ecs::EcsEntity *,uint32_t count,uint32_t credit=0);
// Future portable entities promised by authoritative physical custody.
// A retiring source may credit one reusable handle, never an issued ID.
uint32_t world_identity_reserved(const World &);
bool world_identity_reservation_room(const World &,uint32_t count,uint32_t credit=0,ecs::EcsEntity retiring={});
// Owner-thread commit after successful preflight; no fallible allocation.
// The inventory's actual grips are the only current users of this budget.
void world_identity_reservation_add(World &);
void world_identity_reservation_remove(World &);
uint64_t world_identity(const World &,ecs::EcsEntity);
// Stable arbitration for addressed matches; legacy isolated worlds without
// a portable identity index retain the original local handle order.
uint64_t world_arbitration_key(const World &,ecs::EcsEntity);
ecs::EcsEntity world_resolve_identity(const World &,uint64_t);
// Cold save boundary. Collect every live addressed entity, sorted by stable ID,
// and the issued high-water mark including identities of despawned entities.
// Caller owns row storage; scratch rows are unspecified on failure.
bool world_identity_collect(const World &,ecsdb::SnapshotEntity *rows,uint32_t capacity,
                            uint32_t *count,uint64_t *issued);
// Restore into an unpublished candidate only, after all entities have been
// created with their exact identity component membership. Input rows use
// candidate-local handles obtained during decode, never handles from the file.
// Every identity component must occur exactly once. Caller scratch requires
// ceil(max_entities/64) words. No allocation; malformed input changes neither
// candidate identity components nor its index. Subsequent publication starts
// above the saved watermark, never reusing an ID of a deleted entity.
bool world_identity_restore(World &,const ecsdb::SnapshotEntity *rows,uint32_t count,
                            uint64_t issued,uint64_t *scratch,size_t scratch_words);
} // namespace veingine::examples::veinbash
