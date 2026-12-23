#include "simulation/world/world.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "simulation/world/path_cells.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
bool static_paths(TerrainMap *map, const Content &content) {
    if(content.path_count&&!content.paths)return false;
    for(uint32_t i=0;i<content.path_count;++i){
        const auto &path=content.paths[i];
        if(!visit_path_cells(map,path,[&](uint32_t cell){
            uint16_t cost{};
            if(!map_cell_cost(map,cell,&cost))return false;
            return !cost||cost<=path.cost||map_set_cost(map,cell,path.cost);
        }))return false;
    }
    return true;
}
bool static_obstacles(TerrainMap *map, const Content &content) {
    if ((content.object_count && !content.objects) || (content.start_count && !content.starts))
        return false;
    for (uint32_t i = 0; i < content.object_count; ++i) {
        const auto &o = content.objects[i];
        uint32_t cell{};
        if (!o.mesh || !*o.mesh || !isfinite(o.scale) || o.scale <= 0 || !isfinite(o.yaw) ||
            !map_world_to_cell(map, o.x, o.z, &cell))
            return false;
        if (o.width == 0 && o.depth == 0)
            continue;
        if (!map_block_footprint(map, o.x, o.z, o.width, o.depth, true))
            return false;
    }
    // Starts are checked against the exact same effective footprint raster
    // as actor movement and buildings, after static geometry is installed.
    for (uint32_t i = 0; i < content.start_count; ++i) {
        const auto &start = content.starts[i];
        if (start.building >= content.building_count)
            return false;
        const auto &building = *content.buildings[start.building];
        if (!map_footprint_clear(map, start.x, start.z, prefab_width(building), prefab_depth(building)) ||
            !map_foundation_clear(map,start.x,start.z,prefab_width(building),prefab_depth(building),prefab_foundation_max_height_delta(building)))
            return false;
    }
    return true;
}
// Initial authored blockers may not silently seal either approach or deck.
// Dynamic gameplay can later close/reopen them through normal overlay rules.
bool static_crossings_clear(const TerrainMap *map,const TerrainDefinition &def) {
    for(uint32_t i=0;i<def.bridge_count;++i){
        const auto &b=def.bridges[i];
        const uint32_t x0=b.x0-(b.along_x?1u:0u),x1=b.x1+(b.along_x?1u:0u);
        const uint32_t z0=b.z0-(b.along_x?0u:1u),z1=b.z1+(b.along_x?0u:1u);
        for(uint32_t z=z0;z<z1;++z)
            for(uint32_t x=x0;x<x1;++x){
                uint16_t cost{};
                if(!map_cell_cost(map,x+z*def.columns,&cost)||!cost)return false;
            }
    }
    return true;
}
} // namespace
namespace {
// Immutable presentation text remains in the content arena, rather than
// consuming half a kilobyte per live entity. All actual stat payloads and
// additional user-defined schemas (including tags) bind directly to ECS.
bool metadata_schema(const schema::Schema *s){return s==&identity_schema||s==&mesh_schema||s==&appearance_schema;}
bool register_prefab_payloads(World &w,uint32_t limit){
    if(!limit||size_t(limit)>SIZE_MAX/sizeof(ecsdb::Binding))return false;
    auto *bindings=static_cast<ecsdb::Binding *>(calloc(limit,sizeof(ecsdb::Binding)));
    if(!bindings)return false;
    uint32_t count=0;size_t bytes=0;
    auto add=[&](const schema::Schema *s,ecs::EcsComponent *id=nullptr){
        if(!s||metadata_schema(s))return s!=nullptr;
        for(uint32_t i=0;i<count;++i)if(bindings[i].schema==s){if(id)*id=bindings[i].component;return true;}
        if(count==limit||!schema::schema_valid(*s)||s->storage.size>SIZE_MAX-bytes||
           s->storage.alignment-1>SIZE_MAX-bytes-s->storage.size)return false;
        ecs::EcsComponent c{};
        if(ecs::ecs_register(w.ecs,s->storage,&c)!=ecs::ECS_OK)return false;
        bindings[count++]={s,c};bytes+=s->storage.size+s->storage.alignment-1;
        if(id)*id=c;
        return true;
    };
    bool ok=add(&health_schema,&w.health)&&add(&motion_schema,&w.motion)&&add(&vision_schema,&w.vision)&&
        add(&attack_schema,&w.attack)&&add(&footprint_schema,&w.footprint);
    for(uint32_t i=0;ok&&i<w.content->prefab_count;++i){const auto &p=w.content->prefabs[i];
        for(uint32_t j=0;ok&&j<p.component_count;++j)ok=add(p.components[j].schema);
    }
    if(ok)w.prefab_database=ecsdb::database_create(w.ecs,bindings,count,bytes);
    free(bindings);
    if(!w.prefab_database)return false;
    w.prefab_draft=ecsdb::draft_create(w.prefab_database);
    return w.prefab_draft!=nullptr;
}
}
ecs::EcsEntity world_owner(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const Owner *>(ecs::ecs_get_const(w.ecs,e,w.owner));return v?v->owner:ecs::EcsEntity{};}
const PrefabDefinition *world_prefab(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const PrefabRef *>(ecs::ecs_get_const(w.ecs,e,w.prefab));return v?v->definition:nullptr;}
bool world_alive(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const Health *>(ecs::ecs_get_const(w.ecs,e,w.health));return ecs::ecs_alive(w.ecs,e)&&(!v||v->hp>0);}
bool world_finished(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const ConstructionState *>(ecs::ecs_get_const(w.ecs,e,w.construction_state));return !v||v->finished;}
const ActorView *world_actor_view(const World &w,ecs::EcsEntity e,ActorView *out){
    const auto *p=world_prefab(w,e);uint32_t index{};
    if(!out||!p||!world_motion(w,e)||!content_find_actor(*w.content,p->id,&index))return nullptr;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,e,w.scene.local));
    const auto *v=static_cast<const IndividualAppearance *>(ecs::ecs_get_const(w.ecs,e,w.appearance));
    *out={index,world_owner(w,e),t?t->scale.x:1.f,v?v->appearance_seed:0,v?v->appearance_code:UINT64_MAX};return out;
}
const BuildingView *world_building_view(const World &w,ecs::EcsEntity e,BuildingView *out){
    const auto *p=world_prefab(w,e);uint32_t index{};
    if(!out||!p||!ecs::ecs_has(w.ecs,e,w.footprint)||!content_find_building(*w.content,p->id,&index))return nullptr;
    *out={index,world_owner(w,e),world_finished(w,e)};return out;
}
float world_health(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const Health *>(ecs::ecs_get_const(w.ecs,e,w.health));return v?v->hp:0.f;}
const Motion *world_motion(const World &w,ecs::EcsEntity e){return static_cast<const Motion *>(ecs::ecs_get_const(w.ecs,e,w.motion));}
const Attack *world_attack(const World &w,ecs::EcsEntity e){return static_cast<const Attack *>(ecs::ecs_get_const(w.ecs,e,w.attack));}
ecs::EcsStatus world_spawn_prefab(World &w,const PrefabDefinition &p,ecs::EcsTypes extras,uint32_t count,ecs::EcsEntity *out){
    if(!w.prefab_draft||!w.prefab_database)return ecs::ECS_INVALID;
    ecsdb::draft_reset(w.prefab_draft);
    for(uint32_t i=0;i<p.component_count;++i){
        const auto &v=p.components[i];if(metadata_schema(v.schema))continue;
        uint32_t lo=0,hi=ecsdb::database_count(w.prefab_database);
        while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(ecsdb::database_binding(w.prefab_database,mid)->schema->key,v.schema->key)<0)lo=mid+1;else hi=mid;}
        const auto *binding=ecsdb::database_binding(w.prefab_database,lo);
        if(!binding||binding->schema!=v.schema||!ecsdb::draft_set_native(w.prefab_draft,lo,v.schema->storage.size?v.value:nullptr))return ecs::ECS_INVALID;
    }
    // Every prefab instance has one immutable local origin. Extras are
    // runtime-only native IDs; union without per-entity allocations.
    if(extras.count&&!extras.ids)return ecs::ECS_INVALID;
    if(extras.count>=w.spawn_extra_capacity||!w.spawn_extras)return ecs::ECS_LIMIT;
    auto *ids=w.spawn_extras;uint32_t n=0;bool inserted=false;
    for(uint32_t i=0;i<extras.count;++i){const auto id=extras.ids[i];if(id==w.prefab||(i&&extras.ids[i-1]>=id))return ecs::ECS_INVALID;
        if(!inserted&&w.prefab<id){ids[n++]=w.prefab;inserted=true;}ids[n++]=id;}
    if(!inserted)ids[n++]=w.prefab;
    const auto result=ecsdb::draft_spawn_many_with(w.prefab_draft,{ids,n},count,out);
    if(result!=ecs::ECS_OK)return result;
    const PrefabRef ref{&p};
    for(uint32_t i=0;i<count;++i)if(ecs::ecs_set(w.ecs,out[i],w.prefab,&ref)!=ecs::ECS_OK){for(uint32_t j=0;j<count;++j)ecs::ecs_despawn(w.ecs,out[j]);return ecs::ECS_INVALID;}
    return ecs::ECS_OK;
}
bool world_create(World *out, const Content *content, WorldConfig config) {
    if (!out || out->ecs || !content || (content->building_count&&!content->buildings) ||
        !isfinite(content->map_width) || !isfinite(content->map_depth) ||
        content->map_width <= 0 || content->map_depth <= 0)
        return false;
    World next{};
    next.content = content;
    next.ecs = ecs::ecs_create(config.ecs);
    next.max_entities = config.ecs.max_entities;
    if (!next.ecs) return false;
    next.spawn_extra_capacity=config.ecs.max_components;
    next.spawn_extras=static_cast<ecs::EcsComponent *>(calloc(next.spawn_extra_capacity,sizeof(ecs::EcsComponent)));
    next.map = map_create(content->terrain, config.terrain_bytes);
    if (!next.spawn_extras||!next.map || !static_obstacles(next.map, *content) || !static_paths(next.map, *content) ||
        !static_crossings_clear(next.map,content->terrain) || scene::scene_register(next.ecs, &next.scene) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Player), alignof(Player), ecs::ECS_ARCHETYPE},
                          &next.player) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs,{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE},&next.owner)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(PrefabRef),alignof(PrefabRef),ecs::ECS_ARCHETYPE},&next.prefab)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(IndividualAppearance),alignof(IndividualAppearance),ecs::ECS_ARCHETYPE},&next.appearance)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(ConstructionState),alignof(ConstructionState),ecs::ECS_ARCHETYPE},&next.construction_state)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(MoveOrder),alignof(MoveOrder),ecs::ECS_ARCHETYPE},&next.movement)!=ecs::ECS_OK||
        !register_prefab_payloads(next,config.ecs.max_components)||
        ecs::ecs_require(next.ecs,next.motion,next.scene.local)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.motion,next.movement)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.footprint,next.scene.local)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.vision,next.scene.local)!=ecs::ECS_OK) {
        free(next.spawn_extras);ecsdb::draft_destroy(next.prefab_draft);ecsdb::database_destroy(next.prefab_database);
        map_destroy(next.map);
        ecs::ecs_destroy(next.ecs);
        return false;
    }
    *out = next;
    return true;
}
void world_destroy(World *world) {
    if (!world) return;
    free(world->spawn_extras);ecsdb::draft_destroy(world->prefab_draft);ecsdb::database_destroy(world->prefab_database);
    map_destroy(world->map);
    ecs::ecs_destroy(world->ecs);
    *world = {};
}
ecs::EcsStatus world_add_player(World *world, uint32_t definition, ecs::EcsEntity *out) {
    if (out) *out = {};
    if (!world || !world->ecs || !out || definition >= world->content->building_count)
        return ecs::ECS_INVALID;
    ecs::EcsEntity entity{};
    auto status = ecs::ecs_spawn(world->ecs, {&world->player, 1}, &entity);
    if (status != ecs::ECS_OK) return status;
    const Player value{definition, {}};
    status = ecs::ecs_set(world->ecs, entity, world->player, &value);
    if (status != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return status;
    }
    *out = entity;
    return ecs::ECS_OK;
}
namespace {
PlacementStatus check_placement(const World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,
                                bool headquarters,uint32_t *resolved,float *elevation_out) {
    if (!world || !world->ecs || !isfinite(x) || !isfinite(z)) return PLACEMENT_INVALID;
    const auto *player = static_cast<const Player *>(ecs::ecs_get_const(world->ecs, owner, world->player));
    if (!player || player->starting_building >= world->content->building_count) return PLACEMENT_INVALID;
    if(headquarters){
        if(player->headquarters.generation)return PLACEMENT_ALREADY_PLACED;
        definition=player->starting_building;
    }else{
        BuildingView hq_data{};const auto *hq=world_building_view(*world,player->headquarters,&hq_data);
        if(!hq||(hq->owner != owner)||!hq->finished||world_health(*world,player->headquarters)<=0||definition==player->starting_building||
           definition>=world->content->building_count)return PLACEMENT_INVALID;
    }
    const auto &def = *world->content->buildings[definition];
    // Use double for bounds and distances to avoid overflow of finite float inputs.
    const double half_width = double(prefab_width(def)) * .5, half_depth = double(prefab_depth(def)) * .5;
    if (fabs(double(x)) + half_width > double(world->content->map_width) * .5 ||
        fabs(double(z)) + half_depth > double(world->content->map_depth) * .5)
        return PLACEMENT_OUTSIDE_MAP;

    const ecs::EcsComponent types[] = {world->scene.local, world->footprint};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(world->ecs, {types, 2}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t transform_stride{}, building_stride{};
        const auto *positions = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, types[0], &transform_stride));
        const auto *buildings = static_cast<const Footprint *>(ecs::ecs_batch_column(&batch, types[1], &building_stride));
        if (!positions || !buildings || transform_stride != sizeof(scene::Transform) || building_stride != sizeof(Footprint))
            return PLACEMENT_INVALID;
        for (uint32_t i = 0; i < batch.count; ++i) {
            const auto &other=buildings[i];
            const auto &p = positions[i].translation;
            if (fabs(double(x) - p.x) < half_width + double(other.width) * .5 &&
                fabs(double(z) - p.z) < half_depth + double(other.depth) * .5)
                return PLACEMENT_OCCUPIED;
        }
    }
    if (status != ecs::ECS_END) return PLACEMENT_INVALID;
    float elevation{};
    if (!map_footprint_clear(world->map, x, z, prefab_width(def), prefab_depth(def)) ||
        !map_foundation_clear(world->map,x,z,prefab_width(def),prefab_depth(def),prefab_foundation_max_height_delta(def)) ||
        !map_sample(world->map,x,z,&elevation)) return PLACEMENT_BLOCKED;
    // Initial placement also rejects a footprint containing a live actor.
    const ecs::EcsComponent actors[] = {world->scene.local, world->motion};
    if (ecs::ecs_query_begin(world->ecs, {actors, 2}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t ps{}, as{};
        const auto *pos = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, actors[0], &ps));
        const auto *units = static_cast<const Motion *>(ecs::ecs_batch_column(&batch, actors[1], &as));
        if (!pos || !units || ps != sizeof(scene::Transform) || as != sizeof(Motion)) return PLACEMENT_INVALID;
        for (uint32_t i = 0; i < batch.count; ++i) {
            const float diameter=actor_collision_radius(*world,batch.entities[i])*2;
            if(!isfinite(diameter))return PLACEMENT_INVALID;
            if (map_footprints_share_cells(world->map, x, z, prefab_width(def), prefab_depth(def),
                                           pos[i].translation.x, pos[i].translation.z, diameter, diameter))
                return PLACEMENT_OCCUPIED;
        }
    }
    if (status != ecs::ECS_END) return PLACEMENT_INVALID;
    if(ecs::ecs_stats(world->ecs).entities>=world->max_entities)return PLACEMENT_LIMIT;
    if(resolved)*resolved=definition;
    if(elevation_out)*elevation_out=elevation;
    return PLACEMENT_OK;
}
PlacementStatus place_building(World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,
                               bool headquarters,WorldPlacementSetup setup,ecs::EcsEntity *out) {
    if(!out||bool(setup.prepare)!=bool(setup.rollback))return PLACEMENT_INVALID;
    *out={};float elevation{};
    const auto checked=check_placement(world,owner,definition,x,z,headquarters,&definition,&elevation);
    if(checked!=PLACEMENT_OK)return checked;
    const auto &def=*world->content->buildings[definition];
    ecs::EcsEntity entity{};
    const ecs::EcsComponent extras[]{world->owner,world->construction_state};
    if (world_spawn_prefab(*world,def,{extras,2},1,&entity) != ecs::ECS_OK)
        return PLACEMENT_LIMIT;
    const Owner ownership{owner};const ConstructionState construction{headquarters};
    scene::Transform transform{};
    transform.translation = {x, elevation, z};
    const Player updated{definition, entity};
    if (ecs::ecs_set(world->ecs,entity,world->owner,&ownership)!=ecs::ECS_OK||
        ecs::ecs_set(world->ecs,entity,world->construction_state,&construction)!=ecs::ECS_OK||
        ecs::ecs_set(world->ecs, entity, world->scene.local, &transform) != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_INVALID;
    }
    auto rollback=[&](PlacementStatus reason){
        if(setup.rollback&&!setup.rollback(setup.context,entity))return PLACEMENT_INTERNAL;
        return ecs::ecs_despawn(world->ecs,entity)==ecs::ECS_OK?reason:PLACEMENT_INTERNAL;
    };
    if(setup.prepare){
        const auto result=setup.prepare(setup.context,entity);
        if(result!=PLACEMENT_OK)return rollback(result);
    }
    if(!map_block_footprint(world->map,x,z,prefab_width(def),prefab_depth(def),true))return rollback(PLACEMENT_LIMIT);
    if(headquarters&&ecs::ecs_set(world->ecs,owner,world->player,&updated)!=ecs::ECS_OK){
        if(!map_block_footprint(world->map,x,z,prefab_width(def),prefab_depth(def),false))return PLACEMENT_INTERNAL;
        return rollback(PLACEMENT_INVALID);
    }
    *out = entity;
    return PLACEMENT_OK;
}
 } // namespace
PlacementStatus world_check_headquarters_placement(const World *world,ecs::EcsEntity owner,float x,float z){
    return check_placement(world,owner,0,x,z,true,nullptr,nullptr);
}
PlacementStatus world_check_building_placement(const World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z){
    return check_placement(world,owner,definition,x,z,false,nullptr,nullptr);
}
PlacementStatus world_place_headquarters(World *world,ecs::EcsEntity owner,float x,float z,ecs::EcsEntity *out) {
    return place_building(world,owner,0,x,z,true,{},out);
}
PlacementStatus world_place_building(World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,ecs::EcsEntity *out) {
    return place_building(world,owner,definition,x,z,false,{},out);
}
PlacementStatus world_place_headquarters_with(World *world,ecs::EcsEntity owner,float x,float z,WorldPlacementSetup setup,ecs::EcsEntity *out){
    return place_building(world,owner,0,x,z,true,setup,out);
}
PlacementStatus world_place_building_with(World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,WorldPlacementSetup setup,ecs::EcsEntity *out){
    return place_building(world,owner,definition,x,z,false,setup,out);
}
bool world_remove_building(World *world, ecs::EcsEntity entity) {
    if (!world || !world->ecs) return false;
    BuildingView data{};const auto *building=world_building_view(*world,entity,&data);
    const auto *pos = static_cast<const scene::Transform *>(ecs::ecs_get_const(world->ecs, entity, world->scene.local));
    if (!building || !pos || building->definition >= world->content->building_count) return false;
    const auto *shape=static_cast<const Footprint *>(ecs::ecs_get_const(world->ecs,entity,world->footprint));
    if(!shape)return false;
    const auto x=pos->translation.x,z=pos->translation.z;
    if (!map_block_footprint(world->map,x,z,shape->width,shape->depth,false)) return false;
    if (ecs::ecs_despawn(world->ecs, entity) != ecs::ECS_OK) {
        map_block_footprint(world->map,x,z,shape->width,shape->depth,true);
        return false;
    }
    return true;
}
} // namespace veingine::examples::veinbash
