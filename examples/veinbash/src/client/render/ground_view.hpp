#pragma once
#include "veingine/ecs/types.hpp"
#include <stdint.h>

namespace veingine::renderer3d {struct RenderComponents;}
namespace veingine::examples::veinbash {
struct PresentationWorld;struct World;struct ClientAssets;struct InventoryLedger;
// Per-local-world bounded scratch and one sparse proxy component. No inventory
// mirror; exact native ground entity + identity remains authority.
struct GroundPresentation {
    ecs::EcsComponent component{UINT32_MAX};
    ecs::EcsEntity *retire{};
    uint32_t capacity{};
};
using GroundVisibility=bool (*)(void *,float,float);
bool ground_view_create(GroundPresentation &,PresentationWorld &,uint32_t capacity);
void ground_view_destroy(GroundPresentation &);
bool ground_view_update(GroundPresentation &,PresentationWorld &,const World &,
                        const renderer3d::RenderComponents &,ecs::EcsComponent lod,
                        const ClientAssets &,const InventoryLedger *,GroundVisibility,void *);
}
