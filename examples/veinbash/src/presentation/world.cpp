#include "presentation/world.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/scene/visibility.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash {
namespace {
const scene::Transform *root_pose(const PresentationWorld &p,ecs::EcsEntity actor){
    const auto *parent=static_cast<const scene::Parent *>(
        ecs::ecs_get_const(p.authority,actor,p.authority_scene.parent));
    return parent&&!parent->entity.generation?static_cast<const scene::Transform *>(
        ecs::ecs_get_const(p.authority,actor,p.authority_scene.local)):nullptr;
}
}
bool presentation_create(PresentationWorld *out,const ecs::EcsWorld *authority,
                         const scene::SceneComponents &scene_ids,ecs::EcsConfig config){
    if(!out||out->ecs||!ecs::ecs_config(authority).max_entities||
       !scene::scene_components_valid(authority,scene_ids))return false;
    PresentationWorld p{};
    p.authority=authority;p.authority_scene=scene_ids;p.authority_capacity=ecs::ecs_config(authority).max_entities;
    if(size_t(p.authority_capacity)>size_t(PTRDIFF_MAX)/sizeof(PresentationLink))return false;
    p.ecs=ecs::ecs_create(config);
    p.hierarchy=scene::hierarchy_create(config.max_entities);
    p.links=static_cast<PresentationLink *>(calloc(p.authority_capacity,sizeof(PresentationLink)));
    // The reverse lookup deliberately indexes every authority slot, but the
    // retired snapshot cannot contain more than the actual view entity count.
    p.retired_capacity=p.authority_capacity<config.max_entities?p.authority_capacity:config.max_entities;
    p.retired=static_cast<PresentationLink *>(calloc(p.retired_capacity,sizeof(PresentationLink)));
    const ecs::EcsComponentDesc link{sizeof(ecs::EcsEntity),alignof(ecs::EcsEntity),ecs::ECS_ARCHETYPE};
    if(!p.ecs||!p.hierarchy||!p.links||!p.retired||scene::scene_register(p.ecs,&p.scene)!=ecs::ECS_OK||
       ecs::ecs_register(p.ecs,link,&p.authority_link)!=ecs::ECS_OK){
        presentation_destroy(&p);return false;
    }
    *out=p;return true;
}
void presentation_destroy(PresentationWorld *p){
    if(!p)return;
    scene::hierarchy_destroy(p->hierarchy);ecs::ecs_destroy(p->ecs);free(p->links);free(p->retired);*p={};
}
ecs::EcsEntity presentation_proxy(const PresentationWorld &p,ecs::EcsEntity actor){
    if(!p.links||actor.index>=p.authority_capacity||!ecs::ecs_alive(p.authority,actor))return {};
    const auto &link=p.links[actor.index];
    return link.authority==actor&&ecs::ecs_alive(p.ecs,link.proxy)?link.proxy:ecs::EcsEntity{};
}
ecs::EcsEntity presentation_authority(const PresentationWorld &p,ecs::EcsEntity proxy){
    const auto *actor=static_cast<const ecs::EcsEntity *>(ecs::ecs_get_const(p.ecs,proxy,p.authority_link));
    return actor&&presentation_proxy(p,*actor)==proxy?*actor:ecs::EcsEntity{};
}
ecs::EcsStatus presentation_bind(PresentationWorld &p,ecs::EcsEntity actor,ecs::EcsEntity *proxy){
    if(!proxy||!p.links||actor.index>=p.authority_capacity)return ecs::ECS_INVALID;
    if(!ecs::ecs_alive(p.authority,actor))return ecs::ECS_STALE;
    const auto *pose=root_pose(p,actor);
    if(!pose)return ecs::ECS_INVALID;
    auto &link=p.links[actor.index];
    if(link.proxy.generation){
        if(link.authority!=actor||!ecs::ecs_alive(p.ecs,link.proxy))return ecs::ECS_STALE;
        *proxy=link.proxy;return ecs::ECS_OK;
    }
    const scene::Visibility shown{true};const auto root=*pose;
    const ecs::EcsComponent types[]{p.scene.local,p.scene.visibility,p.authority_link};
    const void *values[]{&root,&shown,&actor};
    ecs::EcsEntity child{};
    const auto status=ecs::ecs_spawn_many_values(p.ecs,{types,3},values,1,&child);
    if(status!=ecs::ECS_OK)return status;
    link={actor,child};*proxy=child;return ecs::ECS_OK;
}
ecs::EcsStatus presentation_unbind(PresentationWorld &p,ecs::EcsEntity actor){
    if(!actor.generation||!p.links||actor.index>=p.authority_capacity)return ecs::ECS_INVALID;
    auto &link=p.links[actor.index];
    if(link.authority!=actor||!ecs::ecs_alive(p.ecs,link.proxy))return ecs::ECS_STALE;
    // Rare lifecycle operation, not a frame-path scan. Never strand a child
    // with an invalid scene parent if its owning system forgot to detach it.
    ecs::EcsQuery query{};ecs::EcsBatch rows{};
    const auto begun=ecs::ecs_query_begin(p.ecs,{&p.scene.parent,1},{},&query);
    if(begun!=ecs::ECS_OK)return begun;
    ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&rows))==ecs::ECS_OK){
        size_t stride{};
        const auto *parents=static_cast<const scene::Parent *>(ecs::ecs_batch_column_const(&rows,p.scene.parent,&stride));
        if(!parents||stride!=sizeof(*parents))return ecs::ECS_INVALID;
        for(uint32_t i=0;i<rows.count;++i)if(parents[i].entity==link.proxy)return ecs::ECS_INVALID;
    }
    if(status!=ecs::ECS_END)return status;
    status=ecs::ecs_despawn(p.ecs,link.proxy);
    if(status==ecs::ECS_OK)link={};
    return status;
}
bool presentation_sync(PresentationWorld &p){
    if(!p.ecs||!p.links||!p.retired)return false;
    p.retired_count=0;
    ecs::EcsQuery query{};ecs::EcsBatch rows{};
    if(ecs::ecs_query_begin(p.ecs,{&p.authority_link,1},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&rows))==ecs::ECS_OK){
        size_t as{},ts{};
        const auto *actors=static_cast<const ecs::EcsEntity *>(ecs::ecs_batch_column_const(&rows,p.authority_link,&as));
        auto *poses=static_cast<scene::Transform *>(ecs::ecs_batch_column(&rows,p.scene.local,&ts));
        if(!actors||!poses||as!=sizeof(*actors)||ts!=sizeof(*poses))return false;
        for(uint32_t i=0;i<rows.count;++i){
            if(actors[i].index>=p.authority_capacity)return false;
            const auto &link=p.links[actors[i].index];
            if(link.authority!=actors[i]||link.proxy!=rows.entities[i])return false;
            if(!ecs::ecs_alive(p.authority,actors[i])){
                auto *visibility=static_cast<scene::Visibility *>(ecs::ecs_get(p.ecs,rows.entities[i],p.scene.visibility));
                if(!visibility)return false;
                if(p.retired_count>=p.retired_capacity)return false;
                visibility->visible=false;
                p.retired[p.retired_count++]=link;
                continue;
            }
            const auto *pose=root_pose(p,actors[i]);
            if(!pose)return false;
            poses[i]=*pose;
        }
    }
    return status==ecs::ECS_END;
}
} // namespace veingine::examples::veinbash
