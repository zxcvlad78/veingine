#include "world.hpp"
#include "content.hpp"
#include "map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::examples::veinbash {
namespace {
bool static_paths(TerrainMap *map, const Content &content) {
    if (content.path_count && !content.paths)
        return false;
    const uint32_t columns = map_columns(map), rows = map_rows(map);
    const double cell_size = map_cell_size(map);
    const double half_w = columns * cell_size / 2, half_d = rows * cell_size / 2;
    for (uint32_t i = 0; i < content.path_count; ++i) {
        const auto &p = content.paths[i];
        uint32_t endpoint{};
        if (!p.cost || !isfinite(p.width) || p.width <= 0 ||
            !map_world_to_cell(map, p.x0, p.z0, &endpoint) || !map_world_to_cell(map, p.x1, p.z1, &endpoint))
            return false;
        const double dx = double(p.x1) - p.x0, dz = double(p.z1) - p.z0;
        const double length2 = dx * dx + dz * dz, radius = double(p.width) / 2;
        if (!(length2 > 0))
            return false;
        // Conservative bounding rectangle; exact capsule test below.
        const uint32_t x0 = uint32_t(fmax(0., floor((fmin(p.x0, p.x1) - radius + half_w) / cell_size)));
        const uint32_t x1 = uint32_t(fmin(columns, ceil((fmax(p.x0, p.x1) + radius + half_w) / cell_size)));
        const uint32_t z0 = uint32_t(fmax(0., floor((fmin(p.z0, p.z1) - radius + half_d) / cell_size)));
        const uint32_t z1 = uint32_t(fmin(rows, ceil((fmax(p.z0, p.z1) + radius + half_d) / cell_size)));
        for (uint32_t z = z0; z < z1; ++z)
            for (uint32_t x = x0; x < x1; ++x) {
                const uint32_t cell = x + z * columns;
                uint16_t cost{};
                if (!map_cell_cost(map, cell, &cost))
                    return false;
                if (!cost || cost <= p.cost)
                    continue;
                float px{}, pz{};
                if (!map_cell_center(map, cell, &px, &pz))
                    return false;
                const double cx = double(px) - p.x0, cz = double(pz) - p.z0;
                const double t = fmax(0., fmin(1., (cx * dx + cz * dz) / length2));
                const double ax = cx - t * dx, az = cz - t * dz;
                if (ax * ax + az * az <= radius * radius && !map_set_cost(map, cell, p.cost))
                    return false;
            }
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
        const auto &building = content.buildings[start.building];
        if (!map_footprint_clear(map, start.x, start.z, building.width, building.depth) ||
            !map_foundation_clear(map,start.x,start.z,building.width,building.depth,building.foundation_max_height_delta))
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
bool world_create(World *out, const Content *content, WorldConfig config) {
    if (!out || out->ecs || !content || !content->buildings || !content->building_count ||
        !isfinite(content->map_width) || !isfinite(content->map_depth) ||
        content->map_width <= 0 || content->map_depth <= 0)
        return false;
    World next{};
    next.content = content;
    next.ecs = ecs::ecs_create(config.ecs);
    next.max_entities = config.ecs.max_entities;
    if (!next.ecs) return false;
    next.map = map_create(content->terrain, config.terrain_bytes);
    if (!next.map || !static_obstacles(next.map, *content) || !static_paths(next.map, *content) ||
        !static_crossings_clear(next.map,content->terrain) || scene::scene_register(next.ecs, &next.scene) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Player), alignof(Player), ecs::ECS_ARCHETYPE},
                          &next.player) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Building), alignof(Building), ecs::ECS_ARCHETYPE},
                          &next.building) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Actor), alignof(Actor), ecs::ECS_ARCHETYPE},
                          &next.actor) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(MoveOrder), alignof(MoveOrder), ecs::ECS_ARCHETYPE},
                          &next.movement) != ecs::ECS_OK ||
        ecs::ecs_require(next.ecs, next.building, next.scene.local) != ecs::ECS_OK ||
        ecs::ecs_require(next.ecs, next.actor, next.scene.local) != ecs::ECS_OK ||
        ecs::ecs_require(next.ecs, next.actor, next.movement) != ecs::ECS_OK) {
        map_destroy(next.map);
        ecs::ecs_destroy(next.ecs);
        return false;
    }
    *out = next;
    return true;
}
void world_destroy(World *world) {
    if (!world) return;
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
bool same(ecs::EcsEntity a,ecs::EcsEntity b){return a.index==b.index&&a.generation==b.generation;}
PlacementStatus check_placement(const World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,
                                bool headquarters,uint32_t *resolved,float *elevation_out) {
    if (!world || !world->ecs || !isfinite(x) || !isfinite(z)) return PLACEMENT_INVALID;
    const auto *player = static_cast<const Player *>(ecs::ecs_get_const(world->ecs, owner, world->player));
    if (!player || player->starting_building >= world->content->building_count) return PLACEMENT_INVALID;
    if(headquarters){
        if(player->headquarters.generation)return PLACEMENT_ALREADY_PLACED;
        definition=player->starting_building;
    }else{
        const auto *hq=static_cast<const Building *>(ecs::ecs_get_const(world->ecs,player->headquarters,world->building));
        if(!hq||!same(hq->owner,owner)||!hq->finished||hq->hp<=0||definition==player->starting_building||
           definition>=world->content->building_count)return PLACEMENT_INVALID;
    }
    const auto &def = world->content->buildings[definition];
    // Use double for bounds and distances to avoid overflow of finite float inputs.
    const double half_width = double(def.width) * .5, half_depth = double(def.depth) * .5;
    if (fabs(double(x)) + half_width > double(world->content->map_width) * .5 ||
        fabs(double(z)) + half_depth > double(world->content->map_depth) * .5)
        return PLACEMENT_OUTSIDE_MAP;

    const ecs::EcsComponent types[] = {world->scene.local, world->building};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(world->ecs, {types, 2}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t transform_stride{}, building_stride{};
        const auto *positions = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, types[0], &transform_stride));
        const auto *buildings = static_cast<const Building *>(ecs::ecs_batch_column(&batch, types[1], &building_stride));
        if (!positions || !buildings || transform_stride != sizeof(scene::Transform) || building_stride != sizeof(Building))
            return PLACEMENT_INVALID;
        for (uint32_t i = 0; i < batch.count; ++i) {
            if (buildings[i].definition >= world->content->building_count) return PLACEMENT_INVALID;
            const auto &other = world->content->buildings[buildings[i].definition];
            const auto &p = positions[i].translation;
            if (fabs(double(x) - p.x) < half_width + double(other.width) * .5 &&
                fabs(double(z) - p.z) < half_depth + double(other.depth) * .5)
                return PLACEMENT_OCCUPIED;
        }
    }
    if (status != ecs::ECS_END) return PLACEMENT_INVALID;
    float elevation{};
    if (!map_footprint_clear(world->map, x, z, def.width, def.depth) ||
        !map_foundation_clear(world->map,x,z,def.width,def.depth,def.foundation_max_height_delta) ||
        !map_sample(world->map,x,z,&elevation)) return PLACEMENT_BLOCKED;
    // Initial placement also rejects a footprint containing a live actor.
    const ecs::EcsComponent actors[] = {world->scene.local, world->actor};
    if (ecs::ecs_query_begin(world->ecs, {actors, 2}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t ps{}, as{};
        const auto *pos = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, actors[0], &ps));
        const auto *units = static_cast<const Actor *>(ecs::ecs_batch_column(&batch, actors[1], &as));
        if (!pos || !units || ps != sizeof(scene::Transform) || as != sizeof(Actor)) return PLACEMENT_INVALID;
        for (uint32_t i = 0; i < batch.count; ++i) {
            if (units[i].definition >= world->content->actor_count) return PLACEMENT_INVALID;
            const float diameter = world->content->actors[units[i].definition].radius * 2;
            if (map_footprints_share_cells(world->map, x, z, def.width, def.depth,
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
                               bool headquarters,ecs::EcsEntity *out) {
    if(!out)return PLACEMENT_INVALID;
    *out={};float elevation{};
    const auto checked=check_placement(world,owner,definition,x,z,headquarters,&definition,&elevation);
    if(checked!=PLACEMENT_OK)return checked;
    const auto &def=world->content->buildings[definition];
    ecs::EcsEntity entity{};
    if (ecs::ecs_spawn(world->ecs, {&world->building, 1}, &entity) != ecs::ECS_OK)
        return PLACEMENT_LIMIT;
    const Building building{definition, owner, def.hp, headquarters};
    scene::Transform transform{};
    transform.translation = {x, elevation, z};
    const Player updated{definition, entity};
    if (ecs::ecs_set(world->ecs, entity, world->building, &building) != ecs::ECS_OK ||
        ecs::ecs_set(world->ecs, entity, world->scene.local, &transform) != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_INVALID;
    }
    if (!map_block_footprint(world->map, x, z, def.width, def.depth, true)) {
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_LIMIT;
    }
    if (headquarters && ecs::ecs_set(world->ecs, owner, world->player, &updated) != ecs::ECS_OK) {
        map_block_footprint(world->map, x, z, def.width, def.depth, false);
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_INVALID;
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
    return place_building(world,owner,0,x,z,true,out);
}
PlacementStatus world_place_building(World *world,ecs::EcsEntity owner,uint32_t definition,float x,float z,ecs::EcsEntity *out) {
    return place_building(world,owner,definition,x,z,false,out);
}
bool world_remove_building(World *world, ecs::EcsEntity entity) {
    if (!world || !world->ecs) return false;
    const auto *building = static_cast<const Building *>(ecs::ecs_get_const(world->ecs, entity, world->building));
    const auto *pos = static_cast<const scene::Transform *>(ecs::ecs_get_const(world->ecs, entity, world->scene.local));
    if (!building || !pos || building->definition >= world->content->building_count) return false;
    const auto &def = world->content->buildings[building->definition];
    const auto x = pos->translation.x, z = pos->translation.z;
    if (!map_block_footprint(world->map, x, z, def.width, def.depth, false)) return false;
    if (ecs::ecs_despawn(world->ecs, entity) != ecs::ECS_OK) {
        map_block_footprint(world->map, x, z, def.width, def.depth, true);
        return false;
    }
    return true;
}
} // namespace veingine::examples::veinbash
