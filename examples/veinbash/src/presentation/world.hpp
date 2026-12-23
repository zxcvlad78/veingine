#pragma once
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"

namespace veingine::examples::veinbash {
// Independent namespace of local entity handles. Borrowed authority must
// remain alive until destroy. Call on the main thread between match ticks.
struct PresentationLink { ecs::EcsEntity authority{},proxy{}; };
struct PresentationWorld {
    ecs::EcsWorld *ecs{};
    scene::SceneComponents scene{};
    scene::Hierarchy *hierarchy{};
    const ecs::EcsWorld *authority{};
    scene::SceneComponents authority_scene{};
    ecs::EcsComponent authority_link{};
    PresentationLink *links{},*retired{};
    uint32_t retired_count{},retired_capacity{};
    uint32_t authority_capacity{};
};
bool presentation_create(PresentationWorld *,const ecs::EcsWorld *authority,
                         const scene::SceneComponents &,ecs::EcsConfig);
void presentation_destroy(PresentationWorld *);
ecs::EcsStatus presentation_bind(PresentationWorld &,ecs::EcsEntity authority,ecs::EcsEntity *proxy);
// Unbind supports stale authority handles so callers can clean up after a
// removal. Immediate children must be unbound/despawned first.
ecs::EcsStatus presentation_unbind(PresentationWorld &,ecs::EcsEntity authority);
ecs::EcsEntity presentation_proxy(const PresentationWorld &,ecs::EcsEntity authority);
ecs::EcsEntity presentation_authority(const PresentationWorld &,ecs::EcsEntity proxy);
// Copy live authoritative root TRS. Stale roots become invisible, not
// associated with the next generation. The owner consumes the bounded retired
// snapshot after sync and explicitly unbinds each root and its own attachments.
bool presentation_sync(PresentationWorld &);
} // namespace veingine::examples::veinbash
