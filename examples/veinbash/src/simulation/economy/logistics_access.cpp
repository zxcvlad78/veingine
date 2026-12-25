#include "simulation/economy/logistics_detail.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::examples::veinbash {
namespace logistics_detail {
bool deposit_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    const auto *index = get<uint32_t>(l, t.deposit, l->deposit_index);
    return index&&*index==t.deposit_index&&*index<l->defs->deposit_count&&
           logistics_deposit_entity(l,*index)==t.deposit&&logistics_deposit_access(l,*index,p);
}
static bool building_access(const InteractionAccess &def,const scene::Transform &tr,LogisticsAccess *p){
    // Building placement is currently unrotated. Use actual local transform
    // for author-defined access offset even when a client later rotates it.
    scene::Matrix4 m{};
    if (!scene::transform_matrix(tr, &m))
        return false;
    const auto target = scene::transform_point(m, {def.offset_x, 0, def.offset_z});
    if (!isfinite(target.x) || !isfinite(target.z) || !isfinite(def.range) || def.range <= 0)
        return false;
    *p = {target.x, target.z, def.range};
    return true;
}
bool building_point(const Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity entity, LogisticsAccess *p,const InteractionAccess *work) {
    const auto *tr=get<scene::Transform>(l,entity,l->world->scene.local);
    const auto *access=work?work:world_interaction_access(*l->world,entity);
    return live_owner(l,owner)&&world_owner(*l->world,entity)==owner&&world_alive(*l->world,entity)&&tr&&access&&building_access(*access,*tr,p);
}
bool storage_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    return building_point(l, t.owner, t.storage, p);
}
bool source_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    return t.kind == LOGISTICS_HAUL ? building_point(l, t.owner, t.deposit, p) : deposit_point(l, t, p);
}
bool near(const Logistics *l, ecs::EcsEntity actor, LogisticsAccess p) {
    const auto *tr = get<scene::Transform>(l, actor, l->world->scene.local);
    if (!tr)
        return false;
    const double x = double(tr->translation.x) - p.x, z = double(tr->translation.z) - p.z;
    return x * x + z * z <= double(p.range) * p.range;
}
} // namespace logistics_detail
using namespace logistics_detail;
bool logistics_storage_placement_clear(const Logistics *l, uint32_t definition, float x, float z) {
    if (!l || definition >= l->defs->building_count || !isfinite(x) || !isfinite(z))
        return false;
    const auto *map = l->world->map;
    const auto &content = *l->world->content;
    const auto &candidate = *content.buildings[definition];
    // Keep each physical deposit's occupied cell clear. This is common
    // authoritative placement preflight for HQ and construction, not a UI
    // check driven by stale authored coordinates.
    const float cell_size = map_cell_size(map);
    for (uint32_t i = 0; i < l->defs->deposit_count; ++i) {
        const auto &d=l->defs->deposits[i];
        // Harvestable object footprints are already checked by the actual
        // map overlay. Passable vegetation must not become an invisible wall.
        if(d.object_index!=UINT32_MAX)continue;
        uint64_t remaining{};
        if(!inventory_deposit_remaining(l->stock,l->deposits[i],&remaining))return false;
        if(!remaining)continue;
        const auto *tr = get<scene::Transform>(l, l->deposits[i], l->world->scene.local);
        uint32_t cell{};
        float dx{}, dz{};
        if (!tr || !map_world_to_cell(map, tr->translation.x, tr->translation.z, &cell) ||
            !map_cell_center(map, cell, &dx, &dz) ||
            map_footprints_share_cells(map, x, z, prefab_width(candidate), prefab_depth(candidate),
                                      dx, dz, cell_size, cell_size))
            return false;
    }
    // Storage paths are shared by all actors with cargo capacity. Match the
    // conservative square clearance used by the movement/flow field.
    float diameter = 0;
    for (uint32_t i = 0; i < l->defs->actor_count; ++i)
        if (l->defs->actors[i]->capacity||prefab_physical_inventory(*content.actors[i]))
            diameter = fmaxf(diameter, actor_max_collision_radius(*content.actors[i])*2);
    if (!diameter)
        diameter = map_cell_size(map); // no configured cargo actors; preserve goal cell
    // A foundation may not seal the last physically usable harvesting
    // position of a neighbouring solid source. A radius-clear cell must
    // remain reachable in the local access circle after hypothetical raster
    // overlay; no new blockers are installed during UI preflight.
    const double size=map_cell_size(map);
    const uint32_t cols=map_columns(map),rows=map_rows(map);
    for(uint32_t i=0;i<l->defs->deposit_count;++i){
        const auto &deposit=l->defs->deposits[i];
        if(deposit.object_index==UINT32_MAX)continue;
        const auto entity=l->deposits[i];const auto *stamp=world_placed_footprint(*l->world,entity);
        if(!stamp||!stamp->active)continue;
        LogisticsAccess point{};if(!logistics_deposit_access(l,i,&point))return false;
        const double reach=double(point.range)+diameter*.5+size;
        if(fabs(double(x)-point.x)>double(prefab_width(candidate))*.5+reach||
           fabs(double(z)-point.z)>double(prefab_depth(candidate))*.5+reach)continue;
        uint64_t remaining{};
        if(!inventory_deposit_remaining(l->stock,l->deposits[i],&remaining))return false;
        if(!remaining)continue;
        const double cx=double(point.x)/size+cols*.5,cz=double(point.z)/size+rows*.5;
        const double extent=point.range/size;
        const uint32_t x0=uint32_t(fmax(0.,floor(cx-extent))),x1=uint32_t(fmin(cols-1.,floor(cx+extent)));
        const uint32_t z0=uint32_t(fmax(0.,floor(cz-extent))),z1=uint32_t(fmin(rows-1.,floor(cz+extent)));
        for(uint32_t actor=0;actor<l->defs->actor_count;++actor){
            if(!l->defs->actors[actor]->capacity&&!prefab_physical_inventory(*content.actors[actor]))continue;
            const float width=actor_max_collision_radius(*content.actors[actor])*2;
            bool legal=false,preserved=false;
            for(uint32_t iz=z0;iz<=z1&&!preserved;++iz)for(uint32_t ix=x0;ix<=x1&&!preserved;++ix){
                float px{},pz{};
                if(!map_cell_center(map,ix+iz*cols,&px,&pz)||hypot(double(px)-point.x,double(pz)-point.z)>point.range||
                   !map_footprint_clear(map,px,pz,width,width))continue;
                legal=true;
                preserved=!map_footprints_share_cells(map,x,z,prefab_width(candidate),prefab_depth(candidate),px,pz,width,width);
            }
            if(legal&&!preserved)return false;
        }
    }
    auto access_clear = [&](const InteractionAccess *def,const scene::Transform &tr,bool own){
        if(!def)
            return true;
        LogisticsAccess p{};
        uint32_t goal{};
        float gx{}, gz{};
        if (!building_access(*def,tr,&p) || !map_world_to_cell(map, p.x, p.z, &goal) ||
            !map_cell_center(map, goal, &gx, &gz))
            return false;
        // Actors navigate to cell centers, not the exact authored offset.
        // Assure that arrival is within the real interaction range.
        if (own && (hypot(double(gx) - p.x, double(gz) - p.z) > p.range ||
                    !map_footprint_clear(map, gx, gz, diameter, diameter)))
            return false;
        return !map_footprints_share_cells(map, x, z, prefab_width(candidate), prefab_depth(candidate),
                                           gx, gz, diameter, diameter);
    };
    scene::Transform transform{};
    transform.translation = {x, 0, z};
    const auto &plan=*l->defs->buildings[definition];
    if(!access_clear(plan.access,transform,true)||!access_clear(plan.work_access,transform,true))
        return false;
    const ecs::EcsComponent types[]{l->world->scene.local,l->world->interaction_access};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(l->world->ecs,{types,2},{&l->world->corpse,1},&query)!=ecs::ECS_OK)return false;
    ecs::EcsStatus result{};
    while((result=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t ts{},as{};
        const auto *transforms=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,types[0],&ts));
        const auto *access=static_cast<const InteractionAccess *>(ecs::ecs_batch_column_const(&batch,types[1],&as));
        if(!transforms||!access||ts!=sizeof(scene::Transform)||as!=sizeof(InteractionAccess))return false;
        for(uint32_t i=0;i<batch.count;++i){
            if(!access_clear(access+i,transforms[i],false))return false;
            BuildingView b{};
            if(world_building_view(*l->world,batch.entities[i],&b)&&!b.finished&&b.definition<l->defs->building_count&&
               !access_clear(l->defs->buildings[b.definition]->work_access,transforms[i],false))return false;
        }
    }
    return result == ecs::ECS_END;
}
bool logistics_building_access(const Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity building,
                               LogisticsAccess *out) {
    return l && out && building_point(l, owner, building, out);
}
bool logistics_construction_access(const Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity site,LogisticsAccess *out){
    BuildingView b{};
    if(!l||!out||!world_building_view(*l->world,site,&b)||b.finished||b.definition>=l->defs->building_count||
       !l->defs->buildings[b.definition]->construction_ns)return false;
    return building_point(l,owner,site,out,l->defs->buildings[b.definition]->work_access);
}
ecs::EcsEntity logistics_deposit_entity(const Logistics *l, uint32_t i) {
    return l && i < l->defs->deposit_count ? l->deposits[i] : ecs::EcsEntity{};
}
bool logistics_deposit_index(const Logistics *l,ecs::EcsEntity entity,uint32_t *out){
    if(!l||!out)return false;
    const auto *actual=get<uint32_t>(l,entity,l->deposit_index);
    if(!actual||*actual>=l->defs->deposit_count||l->deposits[*actual]!=entity)return false;
    *out=*actual;return true;
}
bool logistics_deposit_access(const Logistics *l,uint32_t index,LogisticsAccess *out){
    if(!l||!out||index>=l->defs->deposit_count)return false;
    const auto entity=l->deposits[index];
    const auto *tr=get<scene::Transform>(l,entity,l->world->scene.local);
    const auto *actual=get<uint32_t>(l,entity,l->deposit_index);
    const float range=l->defs->deposits[index].interact_range;
    if(!tr||!actual||*actual!=index||!isfinite(tr->translation.x)||!isfinite(tr->translation.z)||!isfinite(range)||range<=0)return false;
    *out={tr->translation.x,tr->translation.z,range};return true;
}
} // namespace veingine::examples::veinbash
