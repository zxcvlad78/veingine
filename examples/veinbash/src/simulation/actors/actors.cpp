#include "simulation/world/world_identity.hpp"
#include "simulation/actors/actor_detail.hpp"
#include "simulation/actors/mobility.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/net/replication.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
float actor_collision_radius(const PrefabDefinition &def,float scale){
    if(!prefab_motion(def)||!isfinite(scale)||scale<prefab_scale_min(def)||scale>prefab_scale_max(def))return NAN;
    if(const auto *shape=prefab_footprint(def)){
        // A mobile authored rectangle is represented by its enclosing physical
        // circle; never silently ignore a larger footprint or stamp terrain.
        if(double(prefab_radius(def))<hypot(double(shape->width)*.5,double(shape->depth)*.5))return NAN;
    }
    const double r=double(prefab_radius(def))*scale;
    return isfinite(r)&&r>0&&r<FLT_MAX*.5?float(r):NAN;
}
float actor_collision_radius(const World &w,ecs::EcsEntity e){
    const auto *motion=world_motion(w,e);
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,e,w.scene.local));
    if(!motion||!t)return NAN;
    const double r=double(motion->radius)*fmaxf(t->scale.x,t->scale.z);
    return isfinite(r)&&r>0&&r<FLT_MAX*.5?float(r):NAN;
}
float actor_max_collision_radius(const PrefabDefinition &def){
    return actor_collision_radius(def,prefab_scale_max(def));
}
namespace {
uint64_t mix_seed(uint64_t seed){
    // SplitMix64 finalizer. Stable deterministic sampling, no global RNG.
    seed=(seed^(seed>>30))*UINT64_C(0xbf58476d1ce4e5b9);
    seed=(seed^(seed>>27))*UINT64_C(0x94d049bb133111eb);
    return seed^(seed>>31);
}
uint64_t appearance_seed(const ActorSpawn &spawn,uint64_t serial){
    return spawn.appearance_seed?spawn.appearance_seed:mix_seed(serial);
}
float spawn_scale(const PrefabDefinition &def,const ActorSpawn &spawn,uint64_t seed){
    if(!isfinite(spawn.body_scale)||spawn.body_scale<0||
       !isfinite(prefab_scale_min(def))||!isfinite(prefab_scale_max(def))||!(prefab_scale_min(def)>0)||prefab_scale_min(def)>prefab_scale_max(def))return NAN;
    if(spawn.body_scale)return spawn.body_scale>=prefab_scale_min(def)&&spawn.body_scale<=prefab_scale_max(def)?spawn.body_scale:NAN;
    if(prefab_scale_min(def)==prefab_scale_max(def))return prefab_scale_min(def);
    const double u=double(mix_seed(seed)>>11)*0x1p-53;
    return float(double(prefab_scale_min(def))+(double(prefab_scale_max(def))-prefab_scale_min(def))*u);
}
}
namespace detail {
float conservative_radius(double value) {
    if (!isfinite(value) || value < 0 || value >= FLT_MAX) return NAN;
    return nextafterf(float(value), INFINITY);
}
bool collect(Actors *a) {
    auto &w = *a->world;
    a->count = 0;
    a->max_radius = 0;
    a->has_route = false;
    const bool addressed=w.identities!=nullptr;if(addressed&&!world_identity_enabled(w))return false;
    const ecs::EcsComponent ids[]{w.scene.local,w.movement,w.motion};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w.ecs, {ids, 3}, {}, &query) != ecs::ECS_OK) return false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t ps{}, os{},hs{},ms{},owners_stride{},id_stride{};
        const auto *identity=addressed?static_cast<const net::NetworkIdentity *>(ecs::ecs_batch_column_const(&batch,w.network_identity,&id_stride)):nullptr;
        if(addressed&&(!identity||id_stride!=sizeof(*identity)))return false;
        auto *transforms = static_cast<scene::Transform *>(ecs::ecs_batch_column(&batch, ids[0], &ps));
        const auto *owners=static_cast<const Owner *>(ecs::ecs_batch_column(&batch,w.owner,&owners_stride));
        auto *orders=static_cast<MoveOrder *>(ecs::ecs_batch_column(&batch,w.movement,&os));
        const auto *health=static_cast<const Health *>(ecs::ecs_batch_column(&batch,w.health,&hs));
        const auto *motion=static_cast<const Motion *>(ecs::ecs_batch_column(&batch,w.motion,&ms));
        size_t mobility_stride{};const auto *effective=w.mobility?static_cast<const EffectiveMotion *>(ecs::ecs_batch_column_const(&batch,w.effective_motion,&mobility_stride)):nullptr;
        if(effective&&mobility_stride!=sizeof(*effective))return false;
        if(!motion||(health&&hs!=sizeof(Health))||(owners&&owners_stride!=sizeof(Owner))||ms!=sizeof(Motion))return false;
        if (!transforms || !orders || ps != sizeof(scene::Transform) ||
            os != sizeof(MoveOrder)) return false;
        for (uint32_t i = 0; i < batch.count; ++i) {
            if((health&&health[i].hp<=0)||world_corpse(w,batch.entities[i]))continue;
            if(a->count==a->config.max_actors)return false;
            const float radius=float(double(motion[i].radius)*fmaxf(transforms[i].scale.x,transforms[i].scale.z));
            const auto &p = transforms[i].translation;
            if (!isfinite(p.x) || !isfinite(p.z) || !isfinite(radius) || radius <= 0) return false;
            const auto entity=batch.entities[i];
            const uint64_t priority=addressed?identity[i].id:(uint64_t(entity.index)<<32)|entity.generation;
            if(!priority)return false;
            const uint32_t row = a->count++;
            a->rows[row] = {entity, transforms+i,orders+i,owners?owners[i].owner:ecs::EcsEntity{},radius,effective?effective[i].speed:motion[i].speed,priority};
            a->old_positions[row] = {row, p.x, p.z};
            a->max_radius = fmaxf(a->max_radius, radius);
            a->has_route |= orders[i].route.generation != 0;
        }
    }
    return status == ecs::ECS_END;
}
bool rebuild(Actors *a, const spatial::Point *points, uint32_t count) {
    return spatial::grid_rebuild(a->grid, points, count) == spatial::SPATIAL_OK;
}
struct SpawnCheck { const Actors *a; uint32_t row; };
static bool nonoverlapping(const spatial::Point *p, void *opaque) {
    const auto &q = *static_cast<const SpawnCheck *>(opaque);
    if (p->key == q.row) return true;
    const auto &candidate = q.a->old_positions[q.row];
    const double dx = double(p->x) - candidate.x, dz = double(p->z) - candidate.z;
    const double r = double(q.a->rows[q.row].radius) + q.a->rows[p->key].radius;
    return dx * dx + dz * dz >= r * r;
}
bool candidate_overlaps(const Actors *a, uint32_t index, uint32_t count) {
    if (index >= count) return true;
    const auto &p = a->old_positions[index];
    SpawnCheck check{a, index};
    const auto r = conservative_radius(double(a->rows[index].radius) + a->max_radius);
    const auto visit = spatial::grid_visit_radius(a->grid, p.x, p.z, r, nonoverlapping, &check);
    return visit.status != spatial::SPATIAL_OK || visit.stopped;
}
} // namespace detail
namespace {
template <typename T> T *allocate(uint32_t count) {
    if (!count || size_t(count) > SIZE_MAX / sizeof(T)) return nullptr;
    return static_cast<T *>(calloc(count, sizeof(T)));
}
}
uint32_t actor_body_limit(const ActorRuntimeConfig &config){return config.max_bodies?config.max_bodies:config.max_actors;}
Actors *actors_create(World *w, ActorRuntimeConfig config) {
    config.max_bodies=actor_body_limit(config);
    if (!w || !w->ecs || !w->map || !w->content || !config.max_actors ||
        config.max_actors > w->max_entities ||config.max_bodies<config.max_actors||config.max_bodies>w->max_entities|| !config.max_routes || !config.max_flow_bytes ||
        !config.estimated_move_cost) return nullptr;
    const double cell=map_cell_size(w->map);
    if(!(cell>0)||!isfinite(cell))return nullptr;
    const bool legacy=config.detour_near_metres==0&&config.detour_max_metres==0;
    const double near_metres=legacy?2*cell:config.detour_near_metres;
    const double max_metres=legacy?4*cell:config.detour_max_metres;
    const double near_ring=ceil(near_metres/cell),max_ring=ceil(max_metres/cell);
    if(!isfinite(near_ring)||!isfinite(max_ring)||!(near_metres>0)||
       near_metres>max_metres||max_ring>detour_ring_limit)return nullptr;
    constexpr size_t row_bytes = sizeof(ActorRow) + 2 * sizeof(spatial::Point) + sizeof(MoveState) +
                                 sizeof(uint8_t) + sizeof(ecs::EcsEntity);
    if (size_t(config.max_routes) > (SIZE_MAX - sizeof(Actors)) / sizeof(RouteSlot) ||
        size_t(config.max_actors) > (SIZE_MAX - sizeof(Actors) - size_t(config.max_routes) * sizeof(RouteSlot)) / row_bytes ||
        size_t(config.max_routes) > SIZE_MAX / config.max_flow_bytes) return nullptr;
    auto *a = static_cast<Actors *>(calloc(1, sizeof(Actors)));
    if (!a) return nullptr;
    a->world = w;
    a->config = config;
    a->detour_near_ring=uint32_t(near_ring);
    a->detour_max_ring=uint32_t(max_ring);
    a->egress_metres=max_metres;
    a->last_map_revision = map_revision(w->map);
    const auto &t = w->content->terrain;
    a->grid = spatial::grid_create({-w->content->map_width * .5f, -w->content->map_depth * .5f,
                                   t.cell_size, t.columns, t.rows, config.max_actors});
    a->rows = allocate<ActorRow>(config.max_actors);
    a->old_positions = allocate<spatial::Point>(config.max_actors);
    a->proposed = allocate<spatial::Point>(config.max_actors);
    a->states = allocate<MoveState>(config.max_actors);
    a->accepted = allocate<uint8_t>(config.max_actors);
    a->routes = allocate<RouteSlot>(config.max_routes);
    a->spawned = allocate<ecs::EcsEntity>(config.max_actors);
    if (!a->grid || !a->rows || !a->old_positions || !a->proposed || !a->states || !a->accepted ||
        !a->routes || !a->spawned) { actors_destroy(a); return nullptr; }
    a->stats.scratch_bytes = sizeof(Actors) + size_t(config.max_actors) * row_bytes +
                             size_t(config.max_routes) * sizeof(RouteSlot);
    a->stats.spatial_bytes = spatial::grid_stats(a->grid).allocated_bytes;
    a->stats.terrain_bytes = map_allocated_bytes(w->map);
    if(ecs::ecs_reserve_sparse(w->ecs,w->corpse,config.max_bodies)!=ecs::ECS_OK){actors_destroy(a);return nullptr;}
    return a;
}
void actors_destroy(Actors *a) {
    if (!a) return;
    if (a->routes) for (uint32_t i = 0; i < a->config.max_routes; ++i) flow_destroy(a->routes[i].field);
    spatial::grid_destroy(a->grid);
    free(a->rows); free(a->old_positions); free(a->proposed); free(a->states); free(a->accepted);
    free(a->routes); free(a->spawned); free(a->formation_members); free(a->access_claims); free(a);
}
ActorRuntimeStats actors_stats(const Actors *a) { return a ? a->stats : ActorRuntimeStats{}; }
bool actors_refresh_population(Actors *a){
    if(!a||a->access_batch||!detail::collect(a))return false;
    auto &w=*a->world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    uint32_t bodies=0,corpses=0,pending=0;
    if(ecs::ecs_query_begin(w.ecs,{&w.motion,1},{&w.corpse,1},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        if(b.count>w.max_entities-bodies)return false;
        bodies+=b.count;
    }
    if(rc!=ecs::ECS_END||ecs::ecs_query_begin(w.ecs,{&w.corpse,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *c=static_cast<const Corpse *>(ecs::ecs_batch_column_const(&b,w.corpse,&stride));
        if(!c||stride!=sizeof(Corpse)||b.count>w.max_entities-corpses)return false;
        for(uint32_t i=0;i<b.count;++i)pending+=c[i].retirement_pending;
        corpses+=b.count;
    }
    if(rc!=ecs::ECS_END||corpses>w.max_entities-bodies)return false;
    a->stats.actors=a->count;a->stats.bodies=bodies+corpses;a->stats.corpses=corpses;a->stats.retirement_pending=pending;
    return a->stats.bodies<=a->config.max_bodies;
}
bool actors_retire_bodies(Actors *a,const ecs::EcsEntity *dead,uint32_t count,uint64_t tick){
    if(!a||!dead||!count||!tick||a->access_batch)return false;
    auto &w=*a->world;
    ecs::EcsComponent remove[3]{w.movement,w.motion,w.effective_motion};
    if(remove[1]<remove[0]){const auto tmp=remove[0];remove[0]=remove[1];remove[1]=tmp;}
    for(uint32_t i=0;i<count;++i){
        const auto e=dead[i];
        if(!ecs::ecs_alive(w.ecs,e)||world_alive(w,e)||world_corpse(w,e)||
           !ecs::ecs_has(w.ecs,e,w.movement)||!ecs::ecs_has(w.ecs,e,w.motion))return false;
        const MoveOrder stopped{};
        if(ecs::ecs_set(w.ecs,e,w.movement,&stopped)!=ecs::ECS_OK)return false;
        Corpse state{tick,false};
        // Capacity and sparse index page were reserved before body admission.
        if(ecs::ecs_add(w.ecs,e,w.corpse,&state)!=ecs::ECS_OK)return false;
        const uint32_t remove_count=w.mobility&&ecs::ecs_has(w.ecs,e,w.effective_motion)?3:2;
        // EffectiveMotion is registered after the native world components.
        if(ecs::ecs_remove_many(w.ecs,e,{remove,remove_count})!=ecs::ECS_OK){
            // OOM or a retained mod dependency cannot invalidate the death.
            // Both native fields remain present but are inert.
            state.retirement_pending=true;
            if(ecs::ecs_set(w.ecs,e,w.corpse,&state)!=ecs::ECS_OK)return false;
        }
    }
    a->access_ready=false;
    return actors_refresh_population(a);
}

static ActorStatus spawn(Actors *a,const ActorSpawn *spawns,uint32_t count,ActorSpawnSetup setup,ecs::EcsEntity *out) {
    if(setup.prepare&&(!setup.rollback||count!=1))return ACTORS_INVALID;
    if (!a || a->access_batch || !spawns || !count || !out || !actors_refresh_population(a)) return ACTORS_INVALID;
    if (count > a->config.max_actors - a->count||count>a->config.max_bodies-a->stats.bodies||count>UINT64_MAX-a->appearance_serial) return ACTORS_LIMIT;
    auto &w = *a->world;
    if(!world_identity_prepare(w,count))return ACTORS_LIMIT;
    const uint32_t live = a->count, total = live + count;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &spawn = spawns[i];
        if (!ecs::ecs_has(w.ecs, spawn.owner, w.player) || spawn.definition >= w.content->actor_count ||
            !isfinite(spawn.x) || !isfinite(spawn.z)) return ACTORS_INVALID;
        const auto &def=*w.content->actors[spawn.definition];
        const auto *appearance=prefab_appearance(def);
        const auto *layout=appearance?appearance_layout_find(a->config.appearances,a->config.appearance_count,appearance->race):nullptr;
        if((layout&&!layout->combinations)||(spawn.appearance_code!=UINT64_MAX&&spawn.appearance_code>=(layout?layout->combinations:1)))return ACTORS_INVALID;
        const auto seed=appearance_seed(spawn,a->appearance_serial+i+1);
        const float scale=spawn_scale(def,spawn,seed);
        const auto radius=actor_collision_radius(def,scale);
        if(!isfinite(radius))return ACTORS_INVALID;
        if (!map_footprint_clear(w.map, spawn.x, spawn.z, radius * 2, radius * 2)) return ACTORS_OCCUPIED;
        const uint32_t row = live + i;
        a->rows[row] = {};
        a->rows[row].radius = radius;
        a->old_positions[row] = {row, spawn.x, spawn.z};
        a->max_radius = fmaxf(a->max_radius, radius);
    }
    if (!detail::rebuild(a, a->old_positions, total)) return ACTORS_INVALID;
    for (uint32_t i = live; i < total; ++i)
        if (detail::candidate_overlaps(a, i, total)) return ACTORS_OCCUPIED;
    uint32_t spawned=0;
    while(spawned<count){
        const auto definition=spawns[spawned].definition;uint32_t end=spawned+1;
        while(end<count&&spawns[end].definition==definition)++end;
        const ecs::EcsComponent extras[]{w.owner,w.appearance};
        const auto status=world_spawn_prefab(w,*w.content->actors[definition],{extras,2},end-spawned,a->spawned+spawned);
        if(status!=ecs::ECS_OK){for(uint32_t j=0;j<spawned;++j)ecs::ecs_despawn(w.ecs,a->spawned[j]);return status==ecs::ECS_LIMIT||status==ecs::ECS_MEMORY?ACTORS_LIMIT:ACTORS_INVALID;}
        spawned=end;
    }
    for(uint32_t i=0;i<count;++i)if(ecs::ecs_reserve_sparse_range(w.ecs,w.corpse,a->spawned[i].index,1)!=ecs::ECS_OK){
        for(uint32_t j=0;j<count;++j)ecs::ecs_despawn(w.ecs,a->spawned[j]);
        return ACTORS_LIMIT;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const auto &spawn = spawns[i];
        scene::Transform transform{};
        float elevation{};
        if (!map_sample(w.map,spawn.x,spawn.z,&elevation)) {
            for (uint32_t j = 0; j < count; ++j) ecs::ecs_despawn(w.ecs, a->spawned[j]);
            return ACTORS_INVALID;
        }
        transform.translation = {spawn.x, elevation, spawn.z};
        const auto &def=*w.content->actors[spawn.definition];
        const auto seed=appearance_seed(spawn,a->appearance_serial+i+1);
        const float scale=spawn_scale(def,spawn,seed);
        transform.scale={scale,scale,scale};
        const auto *appearance_def=prefab_appearance(def);
        const auto *layout=appearance_def?appearance_layout_find(a->config.appearances,a->config.appearance_count,appearance_def->race):nullptr;
        const uint64_t code=spawn.appearance_code==UINT64_MAX?(layout?seed%layout->combinations:0):spawn.appearance_code;
        const Owner owner{spawn.owner};const IndividualAppearance appearance{seed,code};
        const MoveOrder idle{};
        if (ecs::ecs_set(w.ecs,a->spawned[i],w.owner,&owner)!=ecs::ECS_OK||
            ecs::ecs_set(w.ecs,a->spawned[i],w.appearance,&appearance)!=ecs::ECS_OK||
            ecs::ecs_set(w.ecs, a->spawned[i], w.scene.local, &transform) != ecs::ECS_OK ||
            ecs::ecs_set(w.ecs,a->spawned[i],w.movement,&idle)!=ecs::ECS_OK) {
            for (uint32_t j = 0; j < count; ++j) ecs::ecs_despawn(w.ecs, a->spawned[j]);
            return ACTORS_INVALID;
        }
    }
    if(!world_identity_can_publish(w,a->spawned,count)){
        for(uint32_t j=0;j<count;++j)ecs::ecs_despawn(w.ecs,a->spawned[j]);
        return ACTORS_INTERNAL;
    }
    if(setup.prepare&&!setup.prepare(setup.context,a->spawned[0])){
        const auto newborn=a->spawned[0];
        if(!setup.rollback(setup.context,newborn)||ecs::ecs_despawn(w.ecs,newborn)!=ecs::ECS_OK)return ACTORS_INTERNAL;
        return ACTORS_SETUP_REJECTED;
    }
    if(!world_identity_publish(w,a->spawned,count))return ACTORS_INTERNAL;
    memcpy(out, a->spawned, size_t(count) * sizeof(ecs::EcsEntity));
    a->stats.actors = total;a->stats.bodies+=count;
    a->appearance_serial+=count;
    return ACTORS_OK;
}
ActorStatus actors_spawn(Actors *a,const ActorSpawn *spawns,uint32_t count,ecs::EcsEntity *out){
    return spawn(a,spawns,count,{},out);
}
ActorStatus actors_spawn_with(Actors *a,const ActorSpawn &definition,ActorSpawnSetup setup,ecs::EcsEntity *out){
    if(!setup.prepare||!setup.rollback)return ACTORS_INVALID;
    return spawn(a,&definition,1,setup,out);
}
} // namespace veingine::examples::veinbash
