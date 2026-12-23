#include "actor_detail.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace detail {
bool same(ecs::EcsEntity lhs, ecs::EcsEntity rhs) {
    return lhs.index == rhs.index && lhs.generation == rhs.generation;
}
float conservative_radius(double value) {
    if (!isfinite(value) || value < 0 || value >= FLT_MAX) return NAN;
    return nextafterf(float(value), INFINITY);
}
bool collect(Actors *a) {
    auto &w = *a->world;
    a->count = 0;
    a->max_radius = 0;
    a->has_route = false;
    const ecs::EcsComponent ids[]{w.scene.local, w.actor, w.movement};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w.ecs, {ids, 3}, {}, &query) != ecs::ECS_OK) return false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        if (batch.count > a->config.max_actors - a->count) return false;
        size_t ps{}, as{}, os{};
        auto *transforms = static_cast<scene::Transform *>(ecs::ecs_batch_column(&batch, ids[0], &ps));
        const auto *actors = static_cast<const Actor *>(ecs::ecs_batch_column(&batch, ids[1], &as));
        auto *orders = static_cast<MoveOrder *>(ecs::ecs_batch_column(&batch, ids[2], &os));
        if (!transforms || !actors || !orders || ps != sizeof(scene::Transform) || as != sizeof(Actor) ||
            os != sizeof(MoveOrder)) return false;
        for (uint32_t i = 0; i < batch.count; ++i) {
            if (actors[i].definition >= w.content->actor_count) return false;
            const float radius = w.content->actors[actors[i].definition].radius;
            const auto &p = transforms[i].translation;
            if (!isfinite(p.x) || !isfinite(p.z) || !isfinite(radius) || radius <= 0) return false;
            const uint32_t row = a->count++;
            a->rows[row] = {batch.entities[i], transforms + i, actors + i, orders + i, radius};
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
Actors *actors_create(World *w, ActorRuntimeConfig config) {
    if (!w || !w->ecs || !w->map || !w->content || !config.max_actors ||
        config.max_actors > w->max_entities || !config.max_routes || !config.max_flow_bytes ||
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
ActorStatus actors_spawn(Actors *a, const ActorSpawn *spawns, uint32_t count, ecs::EcsEntity *out) {
    if (!a || a->access_batch || !spawns || !count || !out || !detail::collect(a)) return ACTORS_INVALID;
    if (count > a->config.max_actors - a->count) return ACTORS_LIMIT;
    auto &w = *a->world;
    const uint32_t live = a->count, total = live + count;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &spawn = spawns[i];
        if (!ecs::ecs_has(w.ecs, spawn.owner, w.player) || spawn.definition >= w.content->actor_count ||
            !isfinite(spawn.x) || !isfinite(spawn.z)) return ACTORS_INVALID;
        const auto radius = w.content->actors[spawn.definition].radius;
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
    const auto status = ecs::ecs_spawn_many(w.ecs, {&w.actor, 1}, count, a->spawned);
    if (status != ecs::ECS_OK) return status == ecs::ECS_LIMIT || status == ecs::ECS_MEMORY ? ACTORS_LIMIT : ACTORS_INVALID;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &spawn = spawns[i];
        scene::Transform transform{};
        float elevation{};
        if (!map_sample(w.map,spawn.x,spawn.z,&elevation)) {
            for (uint32_t j = 0; j < count; ++j) ecs::ecs_despawn(w.ecs, a->spawned[j]);
            return ACTORS_INVALID;
        }
        transform.translation = {spawn.x, elevation, spawn.z};
        const Actor actor{spawn.definition, spawn.owner, w.content->actors[spawn.definition].hp};
        const MoveOrder idle{};
        if (ecs::ecs_set(w.ecs, a->spawned[i], w.actor, &actor) != ecs::ECS_OK ||
            ecs::ecs_set(w.ecs, a->spawned[i], w.scene.local, &transform) != ecs::ECS_OK ||
            ecs::ecs_set(w.ecs,a->spawned[i],w.movement,&idle)!=ecs::ECS_OK) {
            for (uint32_t j = 0; j < count; ++j) ecs::ecs_despawn(w.ecs, a->spawned[j]);
            return ACTORS_INVALID;
        }
    }
    memcpy(out, a->spawned, size_t(count) * sizeof(ecs::EcsEntity));
    a->stats.actors = total;
    return ACTORS_OK;
}
bool actors_discard_unpublished(Actors *a,ecs::EcsEntity e){
    if(!a||a->access_batch||!ecs::ecs_has(a->world->ecs,e,a->world->actor))return false;
    const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(a->world->ecs,e,a->world->movement));
    if(!m||m->state!=MOVE_IDLE||m->route.generation||!a->stats.actors)return false;
    if(ecs::ecs_despawn(a->world->ecs,e)!=ecs::ECS_OK)return false;
    --a->stats.actors;
    return true;
}
} // namespace veingine::examples::veinbash
