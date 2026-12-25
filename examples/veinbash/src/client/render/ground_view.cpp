#include "client/render/ground_view.hpp"
#include "client/assets/assets.hpp"
#include "presentation/world.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/inventory.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/renderer3d/components.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/scene/visibility.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

namespace veingine::examples::veinbash {
namespace {
namespace r3=renderer3d;
// Cached visual binding and native revision ONLY. No resource quantity
// or bag contents are stored in the renderer.
struct GroundProxy {uint64_t identity,revision;uint32_t resource;};
const scene::Transform *pose(const World &w,ecs::EcsEntity e){
    return static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,e,w.scene.local));
}
bool visible_pose(const scene::Transform *t,GroundVisibility visible,void *context,bool *out){
    if(!t||!isfinite(t->translation.x)||!isfinite(t->translation.y)||!isfinite(t->translation.z))return false;
    *out=visible(context,t->translation.x,t->translation.z);return true;
}
bool actual_resource(const InventoryLedger *stock,ecs::EcsEntity e,uint64_t observed_revision,uint32_t *resource){
    GroundItemView item{};GroundStackView stack{};
    const bool unique=inventory_ground_view(stock,e,&item);
    const bool commodity=inventory_ground_stack_view(stock,e,&stack);
    if(unique==commodity)return false;
    if(unique){
        if(item.item.entity!=e||item.revision!=observed_revision)return false;
        *resource=item.item.resource;
    }else{
        if(stack.entity!=e||!stack.amount.quantity||stack.revision!=observed_revision)return false;
        *resource=stack.amount.resource;
    }
    return true;
}
bool retire_hidden(GroundPresentation &g,PresentationWorld &p,const World &w,
                   ecs::EcsComponent ground,GroundVisibility visible,void *context){
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(p.ecs,{&g.component,1},{},&query)!=ecs::ECS_OK)return false;
    uint32_t retired=0;ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t stride{};
        const auto *states=static_cast<const GroundProxy *>(ecs::ecs_batch_column_const(&batch,g.component,&stride));
        if(!states||stride!=sizeof(*states))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto proxy=batch.entities[i];
            const auto *authority=static_cast<const ecs::EcsEntity *>(ecs::ecs_get_const(p.ecs,proxy,p.authority_link));
            if(!authority||!authority->generation)return false;
            bool show=false;
            if(ecs::ecs_alive(w.ecs,*authority)&&ecs::ecs_has(w.ecs,*authority,ground)){
                // Fog before reading identity, resource or inventory views.
                if(!visible_pose(pose(w,*authority),visible,context,&show))return false;
                if(show&&world_identity(w,*authority)!=states[i].identity)show=false;
            }
            if(!show){
                if(retired>=g.capacity)return false;
                g.retire[retired++]=*authority;
            }
        }
    }
    if(status!=ecs::ECS_END)return false;
    // Existing presentation linker supports stale generations. Structural
    // writes happen only after query ends.
    for(uint32_t i=0;i<retired;++i)
        if(presentation_unbind(p,g.retire[i])!=ecs::ECS_OK)return false;
    return true;
}
bool attach_ground(GroundPresentation &g,PresentationWorld &p,const r3::RenderComponents &ids,
        ecs::EcsComponent lod,const ClientAssets &assets,ecs::EcsEntity authority,
        uint64_t identity,uint64_t revision,uint32_t resource){
    const auto *model=client_ground_model(assets,resource);
    if(!model||!model->mesh.generation||!model->material.generation){
        fprintf(stderr,"Visible ground resource has no authored model: %u\n",resource);return false;
    }
    ecs::EcsEntity proxy{};
    if(presentation_bind(p,authority,&proxy)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw{};draw.mesh=model->mesh;draw.material=model->material;
    const GroundProxy state{identity,revision,resource};
    uint32_t set{};
    const bool use_lod=client_mesh_lod(assets,model->mesh,&set);
    const r3::MeshLod level{set};
    if(ecs::ecs_add(p.ecs,proxy,ids.mesh,&draw)==ecs::ECS_OK&&
       (!use_lod||ecs::ecs_add(p.ecs,proxy,lod,&level)==ecs::ECS_OK)&&
       ecs::ecs_add(p.ecs,proxy,g.component,&state)==ecs::ECS_OK)return true;
    presentation_unbind(p,authority);return false;
}
}
bool ground_view_create(GroundPresentation &g,PresentationWorld &p,uint32_t capacity){
    if(g.retire||g.capacity||g.component!=UINT32_MAX||!p.ecs)return false;
    if(!capacity)return true;
    if(capacity>p.authority_capacity||size_t(capacity)>size_t(PTRDIFF_MAX)/sizeof(ecs::EcsEntity))return false;
    auto *retire=static_cast<ecs::EcsEntity *>(calloc(capacity,sizeof(ecs::EcsEntity)));
    if(!retire)return false;
    const ecs::EcsComponentDesc state{sizeof(GroundProxy),alignof(GroundProxy),ecs::ECS_SPARSE};
    ecs::EcsComponent component{};
    if(ecs::ecs_register(p.ecs,state,&component)!=ecs::ECS_OK){free(retire);return false;}
    g.component=component;g.retire=retire;g.capacity=capacity;return true;
}
void ground_view_destroy(GroundPresentation &g){free(g.retire);g={};}
bool ground_view_update(GroundPresentation &g,PresentationWorld &p,const World &w,
                        const r3::RenderComponents &ids,ecs::EcsComponent lod,
                        const ClientAssets &assets,const InventoryLedger *stock,GroundVisibility visible,void *context){
    if(!g.capacity)return !g.retire&&g.component==UINT32_MAX;
    if(!stock||!visible||!g.retire||g.component==UINT32_MAX||p.authority!=w.ecs)return false;
    const auto ground=inventory_ground_component(stock);
    if(ground==UINT32_MAX||!retire_hidden(g,p,w,ground,visible,context))return false;
    // Pure sparse driver: visits only actual canonical ground locations,
    // never inventories or the whole entity pool. Authority read-only;
    // presentation can add proxy components without invalidating this query.
    ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus status{};
    if(ecs::ecs_query_begin(w.ecs,{&ground,1},{},&query)!=ecs::ECS_OK)return false;
    uint32_t count=0;
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        if(batch.count>g.capacity-count)return false;
        count+=batch.count;
        for(uint32_t i=0;i<batch.count;++i){
            const auto e=batch.entities[i];const auto *t=pose(w,e);bool show{};
            if(!visible_pose(t,visible,context,&show))return false;
            if(!show)continue;
            uint64_t revision{};const auto identity=world_identity(w,e);
            if(!identity||!inventory_ground_revision(stock,e,&revision))return false;
            const auto proxy=presentation_proxy(p,e);
            const auto *state=proxy.generation?static_cast<const GroundProxy *>(ecs::ecs_get_const(p.ecs,proxy,g.component)):nullptr;
            if(proxy.generation&&!state)return false;
            // Existing link still denotes the same actual ground entity.
            // No asset requests, quantity reads, mesh or proxy writes on
            // unchanged revisions. presentation_sync copies live root TRS.
            if(state&&state->identity==identity&&state->revision==revision)continue;
            uint32_t resource{};
            if(!actual_resource(stock,e,revision,&resource))return false;
            if(!state){
                if(!attach_ground(g,p,ids,lod,assets,e,identity,revision,resource))return false;
            }else{
                // Canonical resource identity immutable for lifetime. A
                // partial pickup changes revision, not the mesh/material/LOD.
                if(state->identity!=identity||state->resource!=resource)return false;
                const GroundProxy next{identity,revision,resource};
                if(ecs::ecs_set(p.ecs,proxy,g.component,&next)!=ecs::ECS_OK||
                   ecs::ecs_set(p.ecs,proxy,p.scene.local,t)!=ecs::ECS_OK)return false;
            }
        }
    }
    return status==ecs::ECS_END;
}
}
