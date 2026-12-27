#include "simulation/anatomy.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "simulation/world/path_cells.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/schema/asset.hpp"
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
bool static_objects(World &w,const Content &content) {
    auto *map=w.map;
    if ((content.object_count && !content.objects) || (content.start_count && !content.starts))
        return false;
    for (uint32_t i=0;i<content.object_count;++i) {
        const auto &o=content.objects[i];const auto *prefab=map_object_prefab(content,o);
        uint32_t cell{};float y{};Footprint shape{};
        if ((o.prefab!=UINT32_MAX&&(!prefab||prefab_motion(*prefab)))||
            (!prefab&&(!o.mesh||!*o.mesh))||!isfinite(o.scale)||o.scale<=0||!isfinite(o.yaw)||
            !map_object_shape(content,o,&shape)||!map_world_to_cell(map,o.x,o.z,&cell)||!map_sample(map,o.x,o.z,&y))return false;
        const bool blocking=shape.width!=0||shape.depth!=0;
        TerrainCellRect cells{};
        if(blocking&&!map_footprint_cells(map,o.x,o.z,shape.width,shape.depth,&cells))return false;
        // The entity owns the same transform and footprint used by harvesting,
        // placement and presentation. No second client-side object is spawned.
        const ecs::EcsComponent ids[]{w.scene.local,w.map_object,w.occupancy,w.footprint};
        auto &entity=w.map_objects[i];scene::Transform tr{};
        tr.translation={o.x,y,o.z};tr.scale={o.scale,o.scale,o.scale};tr.rotation={0,sinf(o.yaw*.5f),0,cosf(o.yaw*.5f)};
        const MapObjectRef ref{i};
        if(!world_identity_prepare(w,1))return false;
        const auto spawned=prefab?world_spawn_prefab(w,*prefab,{ids,blocking?3u:2u},1,&entity):
            ecs::ecs_spawn(w.ecs,{ids,blocking?4u:2u},&entity);
        if(spawned!=ecs::ECS_OK||ecs::ecs_set(w.ecs,entity,w.scene.local,&tr)!=ecs::ECS_OK||
           ecs::ecs_set(w.ecs,entity,w.map_object,&ref)!=ecs::ECS_OK)return false;
        if(blocking){
            const PlacedFootprint stamp{cells,true};
            if(ecs::ecs_set(w.ecs,entity,w.footprint,&shape)!=ecs::ECS_OK||
               ecs::ecs_set(w.ecs,entity,w.occupancy,&stamp)!=ecs::ECS_OK||
               !map_replace_occupancy(map,nullptr,&cells))return false;
        }
        if(!world_identity_publish(w,&entity,1))return false;
    }
    // Starts are checked against the exact same effective footprint raster
    // as actor movement and buildings, after static geometry is installed.
    for (uint32_t i = 0; i < content.start_count; ++i) {
        const auto &start = content.starts[i];
        if (start.building >= content.building_count||prefab_motion(*content.buildings[start.building]))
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
bool metadata_schema(const schema::Schema *s){return s==&identity_schema||s==&mesh_schema||s==&appearance_schema||s==&cargo_visible_schema||s==&attack_damage_profile_schema||s==&locomotion_profile_schema||s==&armor_profile_schema;}
bool register_bundle_payloads(World &w,uint32_t limit){
    uint32_t native_count{},custom_count{};
    const auto *native=prefab_schemas(&native_count,w.content->physical_inventory_profile,w.content->storage_grid_profile);
    const auto *custom=schema::schema_bundle_data(w.content->schema_bundle,&custom_count);
    if(!custom||!custom_count||custom_count>limit||size_t(native_count)>SIZE_MAX/sizeof(schema::ComponentSpec))return false;
    auto *specs=static_cast<schema::ComponentSpec *>(calloc(native_count,sizeof(schema::ComponentSpec)));
    if(!specs)return false;
    size_t bytes=0;uint32_t n=0;
    auto account=[&](const schema::Schema &s){
        if(!schema::schema_valid(s)||s.storage.size>SIZE_MAX-bytes||s.storage.alignment-1>SIZE_MAX-bytes-s.storage.size)return false;
        bytes+=s.storage.size+s.storage.alignment-1;return true;
    };
    bool ok=true;
    for(uint32_t i=0;ok&&i<native_count;++i)if(!metadata_schema(native[i])){
        if(n==limit-custom_count||!account(*native[i]))ok=false;
        else specs[n++]={native[i],nullptr,0};
    }
    for(uint32_t i=0;ok&&i<custom_count;++i)ok=account(*custom[i]);
    // Data-defined components may require other custom schemas, never
    // implicit native gameplay capabilities. Native systems still depend on
    // explicit prefab authoring/classification validated by Content.
    if(ok)w.prefab_database=schema::schema_bundle_register_combined(w.content->schema_bundle,w.ecs,specs,n,nullptr,0,bytes);
    free(specs);
    if(!w.prefab_database)return false;
    struct NativeId {const schema::Schema *schema;ecs::EcsComponent *id;};
    const NativeId native_ids[]{{&health_schema,&w.health},{&motion_schema,&w.motion},{&vision_schema,&w.vision},
        {&attack_schema,&w.attack},{&footprint_schema,&w.footprint},{&inventory_capacity_schema,&w.inventory_capacity},
        {&interaction_access_schema,&w.interaction_access},{&item_mass_schema,&w.item_mass},{&instance_item_schema,&w.instance_item},{&durability_schema,&w.durability}};
    for(const auto &entry:native_ids){
        const auto *binding=ecsdb::database_find(w.prefab_database,entry.schema->key);
        if(!binding||binding->schema!=entry.schema)return false;
        *entry.id=binding->component;
    }
    if(w.content->physical_inventory_profile){
        const auto *physical=ecsdb::database_find(w.prefab_database,physical_inventory_schema.key);
        const auto *lift=ecsdb::database_find(w.prefab_database,body_lift_schema.key);
        if(!physical||physical->schema!=&physical_inventory_schema||!lift||lift->schema!=&body_lift_schema)return false;
        w.physical_inventory=physical->component;w.body_lift=lift->component;
    }
    if(w.content->storage_grid_profile){
        const auto *grid=ecsdb::database_find(w.prefab_database,storage_grid_schema.key);
        if(!grid||grid->schema!=&storage_grid_schema)return false;
        w.storage_grid=grid->component;
    }
    w.prefab_draft=ecsdb::draft_create(w.prefab_database);
    return w.prefab_draft!=nullptr;
}
bool register_prefab_payloads(World &w,uint32_t limit){
    if(w.content->schema_bundle)return register_bundle_payloads(w,limit);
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
        add(&attack_schema,&w.attack)&&add(&footprint_schema,&w.footprint)&&
        add(&inventory_capacity_schema,&w.inventory_capacity)&&add(&interaction_access_schema,&w.interaction_access);
    if(ok&&w.content->physical_inventory_profile)ok=add(&physical_inventory_schema,&w.physical_inventory)&&add(&body_lift_schema,&w.body_lift);
    if(ok&&w.content->storage_grid_profile)ok=add(&storage_grid_schema,&w.storage_grid);
    for(uint32_t i=0;ok&&i<w.content->prefab_count;++i){const auto &p=w.content->prefabs[i];
        for(uint32_t j=0;ok&&j<p.component_count;++j){
            const auto *schema=p.components[j].schema;
            auto *id=schema==&item_mass_schema?&w.item_mass:schema==&instance_item_schema?&w.instance_item:schema==&durability_schema?&w.durability:nullptr;
            ok=add(schema,id);
        }
    }
    if(ok)w.prefab_database=ecsdb::database_create(w.ecs,bindings,count,bytes);
    free(bindings);
    if(!w.prefab_database)return false;
    w.prefab_draft=ecsdb::draft_create(w.prefab_database);
    return w.prefab_draft!=nullptr;
}
}
ecs::EcsEntity world_map_object(const World &w,uint32_t index){
    if(!w.content||!w.map_objects||index>=w.content->object_count)return {};
    const auto entity=w.map_objects[index];
    const auto *ref=static_cast<const MapObjectRef *>(ecs::ecs_get_const(w.ecs,entity,w.map_object));
    return ref&&ref->index==index?entity:ecs::EcsEntity{};
}
const PlacedFootprint *world_placed_footprint(const World &w,ecs::EcsEntity e){
    return static_cast<const PlacedFootprint *>(ecs::ecs_get_const(w.ecs,e,w.occupancy));
}
bool world_prepare_occupancy_release(const World &w,ecs::EcsEntity e,MapOccupancyChange *out){
    const auto *stamp=world_placed_footprint(w,e);
    return stamp&&stamp->active&&map_prepare_occupancy_change(w.map,&stamp->cells,nullptr,out);
}
bool world_commit_occupancy_release(World &w,ecs::EcsEntity e,const MapOccupancyChange &tx){
    auto *stamp=static_cast<PlacedFootprint *>(ecs::ecs_get(w.ecs,e,w.occupancy));
    const auto &a=tx.previous;
    if(!stamp||!stamp->active||!tx.had_previous||tx.has_next||
       a.x0!=stamp->cells.x0||a.x1!=stamp->cells.x1||a.z0!=stamp->cells.z0||a.z1!=stamp->cells.z1||
       !map_commit_occupancy_change(w.map,tx))return false;
    stamp->active=false;return true;
}
ecs::EcsEntity world_owner(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const Owner *>(ecs::ecs_get_const(w.ecs,e,w.owner));return v?v->owner:ecs::EcsEntity{};}
const PrefabDefinition *world_prefab(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const PrefabRef *>(ecs::ecs_get_const(w.ecs,e,w.prefab));return v?v->definition:nullptr;}
const Corpse *world_corpse(const World &w,ecs::EcsEntity e){return static_cast<const Corpse *>(ecs::ecs_get_const(w.ecs,e,w.corpse));}
namespace {
bool positive_or_absent_health(const World &w,ecs::EcsEntity e){
    const auto *v=static_cast<const Health *>(ecs::ecs_get_const(w.ecs,e,w.health));return !v||v->hp>0;
}
}
bool world_alive(const World &w,ecs::EcsEntity e){return positive_or_absent_health(w,e)&&ecs::ecs_alive(w.ecs,e)&&!world_corpse(w,e);}
bool world_finished(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const ConstructionState *>(ecs::ecs_get_const(w.ecs,e,w.construction_state));return !v||v->finished;}
const ActorView *world_body_view(const World &w,ecs::EcsEntity e,ActorView *out){
    const auto *p=world_prefab(w,e);uint32_t index{};
    if(!out||!p||(!world_motion(w,e)&&!world_corpse(w,e))||!content_find_actor(*w.content,p->id,&index))return nullptr;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,e,w.scene.local));
    const auto *v=static_cast<const IndividualAppearance *>(ecs::ecs_get_const(w.ecs,e,w.appearance));
    *out={index,world_owner(w,e),t?t->scale.x:1.f,v?v->appearance_seed:0,v?v->appearance_code:UINT64_MAX};return out;
}
const ActorView *world_actor_view(const World &w,ecs::EcsEntity e,ActorView *out){return world_motion(w,e)?world_body_view(w,e,out):nullptr;}
const BuildingView *world_building_view(const World &w,ecs::EcsEntity e,BuildingView *out){
    const auto *p=world_prefab(w,e);uint32_t index{};
    if(!out||!p||!ecs::ecs_has(w.ecs,e,w.footprint)||!ecs::ecs_has(w.ecs,e,w.construction_state)||!content_find_building(*w.content,p->id,&index))return nullptr;
    *out={index,world_owner(w,e),world_finished(w,e)};return out;
}
float world_health(const World &w,ecs::EcsEntity e){const auto *v=static_cast<const Health *>(ecs::ecs_get_const(w.ecs,e,w.health));return v?v->hp:0.f;}
const InventoryCapacity *world_inventory_capacity(const World &w,ecs::EcsEntity e){return static_cast<const InventoryCapacity *>(ecs::ecs_get_const(w.ecs,e,w.inventory_capacity));}
bool world_physical_inventory(const World &w,ecs::EcsEntity e){return w.physical_inventory!=UINT32_MAX&&ecs::ecs_has(w.ecs,e,w.physical_inventory);}
const BodyLift *world_body_lift(const World &w,ecs::EcsEntity e){return w.body_lift==UINT32_MAX?nullptr:static_cast<const BodyLift *>(ecs::ecs_get_const(w.ecs,e,w.body_lift));}
const InteractionAccess *world_interaction_access(const World &w,ecs::EcsEntity e){return static_cast<const InteractionAccess *>(ecs::ecs_get_const(w.ecs,e,w.interaction_access));}
const Motion *world_motion(const World &w,ecs::EcsEntity e){return world_corpse(w,e)?nullptr:static_cast<const Motion *>(ecs::ecs_get_const(w.ecs,e,w.motion));}
const Motion *world_live_motion(const World &w,ecs::EcsEntity e){
    // A generation-checked Motion proves existence; world_motion already
    // rejects retained bodies. Health is optional, not a required component.
    const auto *motion=world_motion(w,e);
    return motion&&positive_or_absent_health(w,e)?motion:nullptr;
}
const Attack *world_attack(const World &w,ecs::EcsEntity e){return static_cast<const Attack *>(ecs::ecs_get_const(w.ecs,e,w.attack));}
namespace {
ecs::EcsStatus prepare_prefab_draft(World &w,const PrefabDefinition &p,ecs::EcsTypes extras,ecs::EcsTypes *composition,uint32_t *effective_out){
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
    const auto effective=mobility_component_for(w,p);
    if(prefab_locomotion_profile(p)&&effective==UINT32_MAX)return ecs::ECS_INVALID;
    const uint32_t additional=effective==UINT32_MAX?1:2;
    if(extras.count>w.spawn_extra_capacity||additional>w.spawn_extra_capacity-extras.count||!w.spawn_extras)return ecs::ECS_LIMIT;
    auto *ids=w.spawn_extras;uint32_t n=0;bool inserted=false;
    for(uint32_t i=0;i<extras.count;++i){const auto id=extras.ids[i];if(id==w.prefab||(i&&extras.ids[i-1]>=id))return ecs::ECS_INVALID;
        if(!inserted&&w.prefab<id){ids[n++]=w.prefab;inserted=true;}ids[n++]=id;}
    if(!inserted)ids[n++]=w.prefab;
    if(effective!=UINT32_MAX){
        uint32_t at=n;while(at&&ids[at-1]>effective){ids[at]=ids[at-1];--at;}
        if(at&&ids[at-1]==effective)return ecs::ECS_INVALID;
        ids[at]=effective;++n;
    }
    *composition={ids,n};*effective_out=effective;return ecs::ECS_OK;
}
}
ecs::EcsStatus world_reserve_prefab(World &w,const PrefabDefinition &p,ecs::EcsTypes extras,uint32_t capacity){
    ecs::EcsTypes composition{};uint32_t effective{};
    const auto rc=prepare_prefab_draft(w,p,extras,&composition,&effective);
    return rc==ecs::ECS_OK?ecsdb::draft_reserve_with(w.prefab_draft,composition,capacity):rc;
}
ecs::EcsStatus world_spawn_prefab(World &w,const PrefabDefinition &p,ecs::EcsTypes extras,uint32_t count,ecs::EcsEntity *out){
    ecs::EcsTypes composition{};uint32_t effective{};
    const auto rc=prepare_prefab_draft(w,p,extras,&composition,&effective);
    if(rc!=ecs::ECS_OK)return rc;
    const auto result=ecsdb::draft_spawn_many_with(w.prefab_draft,composition,count,out);
    if(result!=ecs::ECS_OK)return result;
    const PrefabRef ref{&p};
    for(uint32_t i=0;i<count;++i)if(ecs::ecs_set(w.ecs,out[i],w.prefab,&ref)!=ecs::ECS_OK){for(uint32_t j=0;j<count;++j)ecs::ecs_despawn(w.ecs,out[j]);return ecs::ECS_INVALID;}
    if(effective!=UINT32_MAX)for(uint32_t i=0;i<count;++i)mobility_mark_dirty(w,out[i]);
    return ecs::ECS_OK;
}
bool world_create(World *out, const Content *content, WorldConfig config) {
    if (!out || out->ecs || !content || (content->building_count&&!content->buildings) ||
        content->object_count>config.ecs.max_entities||size_t(content->object_count)>SIZE_MAX/sizeof(ecs::EcsEntity)||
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
    if(next.map){
        const size_t cells=map_cell_count(next.map),words=cells/64+(cells%64!=0),used=map_allocated_bytes(next.map);
        if(words<=SIZE_MAX/sizeof(uint64_t)&&used<=config.terrain_bytes&&words*sizeof(uint64_t)<=config.terrain_bytes-used){
            next.placement_bits=static_cast<uint64_t *>(calloc(words,sizeof(uint64_t)));
            if(next.placement_bits){next.placement_words=words;next.placement_stats.snapshot_bytes=words*sizeof(uint64_t);}
        }
    }
    if(content->object_count)next.map_objects=static_cast<ecs::EcsEntity *>(calloc(content->object_count,sizeof(ecs::EcsEntity)));
    if (!next.spawn_extras||!next.map||(content->object_count&&!next.map_objects)||
        scene::scene_register(next.ecs, &next.scene) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Player), alignof(Player), ecs::ECS_ARCHETYPE},
                          &next.player) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs,{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE},&next.owner)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(PrefabRef),alignof(PrefabRef),ecs::ECS_ARCHETYPE},&next.prefab)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(IndividualAppearance),alignof(IndividualAppearance),ecs::ECS_ARCHETYPE},&next.appearance)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(ConstructionState),alignof(ConstructionState),ecs::ECS_ARCHETYPE},&next.construction_state)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(MoveOrder),alignof(MoveOrder),ecs::ECS_ARCHETYPE},&next.movement)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(MapObjectRef),alignof(MapObjectRef),ecs::ECS_ARCHETYPE},&next.map_object)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(PlacedFootprint),alignof(PlacedFootprint),ecs::ECS_SPARSE},&next.occupancy)!=ecs::ECS_OK||
        ecs::ecs_register(next.ecs,{sizeof(Corpse),alignof(Corpse),ecs::ECS_SPARSE},&next.corpse)!=ecs::ECS_OK||
        !world_identity_create(next,config.identity_bytes)||
        !register_prefab_payloads(next,config.ecs.max_components)||
        ecs::ecs_require(next.ecs,next.motion,next.scene.local)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.motion,next.movement)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.footprint,next.scene.local)!=ecs::ECS_OK||
        ecs::ecs_require(next.ecs,next.vision,next.scene.local)!=ecs::ECS_OK||
        !static_objects(next,*content)||!static_paths(next.map,*content)||!static_crossings_clear(next.map,content->terrain)) {
        free(next.placement_bits);free(next.map_objects);free(next.spawn_extras);ecsdb::draft_destroy(next.prefab_draft);ecsdb::database_destroy(next.prefab_database);
        world_identity_destroy(next);map_destroy(next.map);
        ecs::ecs_destroy(next.ecs);
        return false;
    }
    *out = next;
    return true;
}
void world_destroy(World *world) {
    if (!world) return;
    mobility_destroy(world->mobility);anatomy_destroy(world->anatomy);
    free(world->placement_bits);free(world->map_objects);free(world->spawn_extras);ecsdb::draft_destroy(world->prefab_draft);ecsdb::database_destroy(world->prefab_database);
    world_identity_destroy(*world);map_destroy(world->map);
    ecs::ecs_destroy(world->ecs);
    *world = {};
}
ecs::EcsStatus world_add_player(World *world, uint32_t definition, ecs::EcsEntity *out) {
    if (out) *out = {};
    if (!world || !world->ecs || !out || definition >= world->content->building_count)
        return ecs::ECS_INVALID;
    if(!world_identity_prepare(*world,1))return ecs::ECS_LIMIT;
    ecs::EcsEntity entity{};
    auto status = ecs::ecs_spawn(world->ecs, {&world->player, 1}, &entity);
    if (status != ecs::ECS_OK) return status;
    const Player value{definition, {}};
    status = ecs::ecs_set(world->ecs, entity, world->player, &value);
    if (status != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return status;
    }
    if(!world_identity_publish(*world,&entity,1)){ecs::ecs_despawn(world->ecs,entity);return ecs::ECS_INVALID;}
    *out = entity;
    return ecs::ECS_OK;
}
namespace {
void count_visits(uint64_t &total,uint64_t n){total=n>UINT64_MAX-total?UINT64_MAX:total+n;}
bool overlaps(TerrainCellRect a,TerrainCellRect b){return a.x0<b.x1&&b.x0<a.x1&&a.z0<b.z1&&b.z0<a.z1;}
// Both direct and batch checks share authoritative live native footprint
// rasterization. Dead, unremoved physical bodies continue to occupy cells.
// A malformed native radius terminates at the same row for both paths.
template<typename Visit> PlacementStatus scan_actor_cells(const World &world,Visit visit){
    const ecs::EcsComponent actors[]{world.scene.local,world.motion};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus status{};uint64_t visits=0;
    if(ecs::ecs_query_begin(world.ecs,{actors,2},{},&query)!=ecs::ECS_OK)return PLACEMENT_INVALID;
    auto done=[&](PlacementStatus result){count_visits(world.placement_stats.actor_visits,visits);return result;};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t ps{},ms{};
        const auto *pos=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,actors[0],&ps));
        const auto *motion=static_cast<const Motion *>(ecs::ecs_batch_column_const(&batch,actors[1],&ms));
        if(!pos||!motion||ps!=sizeof(scene::Transform)||ms!=sizeof(Motion))return done(PLACEMENT_INVALID);
        for(uint32_t i=0;i<batch.count;++i){
            if(world_corpse(world,batch.entities[i]))continue; // retained bodies do not claim navigation cells
            ++visits;const float diameter=actor_collision_radius(world,batch.entities[i])*2;
            if(!isfinite(diameter))return done(PLACEMENT_INVALID);
            TerrainCellRect rect{};
            if(map_footprint_cells(world.map,pos[i].translation.x,pos[i].translation.z,diameter,diameter,&rect)&&visit(rect))
                return done(PLACEMENT_OCCUPIED);
        }
    }
    return done(status==ecs::ECS_END?PLACEMENT_OK:PLACEMENT_INVALID);
}
template<typename Visit> bool visit_rect_words(const TerrainMap *map,TerrainCellRect rect,Visit visit){
    const uint64_t columns=map_columns(map);
    for(uint32_t z=rect.z0;z<rect.z1;++z){
        const uint64_t first=uint64_t(z)*columns+rect.x0,end=uint64_t(z)*columns+rect.x1;
        for(uint64_t at=first;at<end;){
            const uint32_t shift=uint32_t(at&63);const uint64_t length=(end-at)<(64-shift)?end-at:64-shift;
            const uint64_t mask=length==64?UINT64_MAX:((UINT64_C(1)<<length)-1)<<shift;
            if(visit(size_t(at>>6),mask))return true;
            at+=length;
        }
    }
    return false;
}
PlacementStatus actor_placement(const World &world,TerrainCellRect rect,bool preview){
    if(preview&&world.placement_snapshot_ready){
        if(visit_rect_words(world.map,rect,[&](size_t i,uint64_t mask){return (world.placement_bits[i]&mask)!=0;}))return PLACEMENT_OCCUPIED;
        return world.placement_actors_valid?PLACEMENT_OK:PLACEMENT_INVALID;
    }
    return scan_actor_cells(world,[&](TerrainCellRect other){return overlaps(rect,other);});
}
PlacementStatus check_placement(const World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,
                                bool headquarters,uint32_t *resolved,float *elevation_out,bool preview) {
    if (!world || !world->ecs || !isfinite(x) || !isfinite(z)) return PLACEMENT_INVALID;
    const auto *player = static_cast<const Player *>(ecs::ecs_get_const(world->ecs, owner, world->player));
    if (!player || player->starting_building >= world->content->building_count) return PLACEMENT_INVALID;
    if(headquarters){
        if(player->headquarters_placed)return PLACEMENT_ALREADY_PLACED;
        definition=player->starting_building;
    }else{
        BuildingView hq_data{};const auto *hq=world_building_view(*world,player->headquarters,&hq_data);
        if(!hq||(hq->owner != owner)||!hq->finished||!world_alive(*world,player->headquarters)||definition==player->starting_building||
           definition>=world->content->building_count)return PLACEMENT_INVALID;
    }
    const auto &def = *world->content->buildings[definition];
    // Static placement installs an immutable map stamp. Mobile prefabs use
    // actor spawn and conservative circular collision until a moving rectangle solver exists.
    if(prefab_motion(def))return PLACEMENT_INVALID;
    // Use double for bounds and distances to avoid overflow of finite float inputs.
    const double half_width = double(prefab_width(def)) * .5, half_depth = double(prefab_depth(def)) * .5;
    if (fabs(double(x)) + half_width > double(world->content->map_width) * .5 ||
        fabs(double(z)) + half_depth > double(world->content->map_depth) * .5)
        return PLACEMENT_OUTSIDE_MAP;

    // Only installed construction sites/buildings participate in this
    // continuous overlap check. Other map objects contribute their exact
    // terrain stamp below, and mobile objects use the motion query.
    const ecs::EcsComponent types[] = {world->scene.local,world->construction_state,world->footprint};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(world->ecs, {types, 3}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t transform_stride{}, building_stride{};
        const auto *positions = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, types[0], &transform_stride));
        const auto *buildings = static_cast<const Footprint *>(ecs::ecs_batch_column_const(&batch, types[2], &building_stride));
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
    TerrainCellRect cells{};
    if(!map_footprint_cells(world->map,x,z,prefab_width(def),prefab_depth(def),&cells))return PLACEMENT_INVALID;
    const auto actor_status=actor_placement(*world,cells,preview);
    if(actor_status!=PLACEMENT_OK)return actor_status;
    if(ecs::ecs_entity_count(world->ecs)>=world->max_entities)return PLACEMENT_LIMIT;
    if(resolved)*resolved=definition;
    if(elevation_out)*elevation_out=elevation;
    return PLACEMENT_OK;
}
PlacementStatus place_building(World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,
                               bool headquarters,WorldPlacementSetup setup,ecs::EcsEntity *out) {
    if(!out||!world||world->placement_batch_active||bool(setup.prepare)!=bool(setup.rollback))return PLACEMENT_INVALID;
    *out={};float elevation{};
    const auto checked=check_placement(world,owner,definition,x,z,headquarters,&definition,&elevation,false);
    if(checked!=PLACEMENT_OK)return checked;
    if(!world_identity_prepare(*world,1))return PLACEMENT_LIMIT;
    const auto &def=*world->content->buildings[definition];
    ecs::EcsEntity entity{};
    const ecs::EcsComponent extras[]{world->owner,world->construction_state,world->occupancy};
    if (world_spawn_prefab(*world,def,{extras,3},1,&entity) != ecs::ECS_OK)
        return PLACEMENT_LIMIT;
    const Owner ownership{owner};const ConstructionState construction{headquarters};
    scene::Transform transform{};
    transform.translation = {x, elevation, z};
    const Player updated{definition, entity, true};
    if (ecs::ecs_set(world->ecs,entity,world->owner,&ownership)!=ecs::ECS_OK||
        ecs::ecs_set(world->ecs,entity,world->construction_state,&construction)!=ecs::ECS_OK||
        ecs::ecs_set(world->ecs, entity, world->scene.local, &transform) != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_INVALID;
    }
    if(!world_identity_can_publish(*world,&entity,1)){ecs::ecs_despawn(world->ecs,entity);return PLACEMENT_INTERNAL;}
    auto rollback=[&](PlacementStatus reason){
        if(setup.rollback&&!setup.rollback(setup.context,entity))return PLACEMENT_INTERNAL;
        return ecs::ecs_despawn(world->ecs,entity)==ecs::ECS_OK?reason:PLACEMENT_INTERNAL;
    };
    if(setup.prepare){
        const auto result=setup.prepare(setup.context,entity);
        if(result!=PLACEMENT_OK)return rollback(result);
    }
    TerrainCellRect cells{};MapOccupancyChange tx{};
    auto *stamp=static_cast<PlacedFootprint *>(ecs::ecs_get(world->ecs,entity,world->occupancy));
    auto *player=headquarters?static_cast<Player *>(ecs::ecs_get(world->ecs,owner,world->player)):nullptr;
    if(!stamp||(headquarters&&(!player||player->headquarters_placed)))return rollback(PLACEMENT_INVALID);
    if(!map_footprint_cells(world->map,x,z,prefab_width(def),prefab_depth(def),&cells)||
       !map_prepare_occupancy_change(world->map,nullptr,&cells,&tx)||!map_commit_occupancy_change(world->map,tx))
        return rollback(PLACEMENT_LIMIT);
    // All values were acquired after the potentially structural setup. No
    // fallible/structural operation remains between stamp and HQ publication.
    *stamp={cells,true};if(player)*player=updated;
    if(!world_identity_publish(*world,&entity,1))return PLACEMENT_INTERNAL;
    *out = entity;
    return PLACEMENT_OK;
}
 } // namespace
bool world_placement_batch(World *world,PlacementBatchRead read,void *context){
    if(!world||!world->ecs||!read||world->placement_batch_active||!ecs::ecs_lock_structure(world->ecs))return false;
    world->placement_batch_active=true;
    if(world->placement_bits){
        memset(world->placement_bits,0,world->placement_words*sizeof(uint64_t));
        count_visits(world->placement_stats.snapshot_builds,1);
        const auto result=scan_actor_cells(*world,[&](TerrainCellRect rect){
            visit_rect_words(world->map,rect,[&](size_t i,uint64_t mask){world->placement_bits[i]|=mask;return false;});return false;
        });
        // If a malformed actor follows earlier occupants, keep the prefix:
        // their occupied status still takes precedence, just like live scan.
        world->placement_actors_valid=result==PLACEMENT_OK;
        world->placement_snapshot_ready=true;
    }
    read(context);
    world->placement_snapshot_ready=false;world->placement_batch_active=false;
    ecs::ecs_unlock_structure(world->ecs);return true;
}
PlacementPreviewStats world_placement_stats(const World &world){return world.placement_stats;}
PlacementStatus world_check_headquarters_placement(const World *world,ecs::EcsEntity owner,float x,float z){
    return check_placement(world,owner,0,x,z,true,nullptr,nullptr,true);
}
PlacementStatus world_check_building_placement(const World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z){
    return check_placement(world,owner,definition,x,z,false,nullptr,nullptr,true);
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
    MapOccupancyChange tx{};
    if(!building||!world_prepare_occupancy_release(*world,entity,&tx))return false;
    // Despawn can fail while structure is locked; the terrain remains exact.
    // Preparation and commit are owner-thread and no map mutation occurs in
    // ECS despawn, so no fallible allocation follows the entity removal.
    const auto owner=building->owner;
    if(ecs::ecs_despawn(world->ecs,entity)!=ecs::ECS_OK)return false;
    if(!map_commit_occupancy_change(world->map,tx))return false;
    // The permanent placement decision survives loss, but its dead native
    // handle is never used as a sentinel (and must never reach a save).
    auto *player=static_cast<Player *>(ecs::ecs_get(world->ecs,owner,world->player));
    if(player&&player->headquarters==entity)player->headquarters={};
    return true;
}
} // namespace veingine::examples::veinbash
