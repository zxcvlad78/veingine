#include "actor_detail.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <math.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t no_waypoint = UINT32_MAX; // sentinel, never a valid terrain cell
// Scratch flag bits, not gameplay state. A successful proposal carries whether
// it landed exactly on its current waypoint into the publication phase.
constexpr uint8_t proposal_valid = 1, proposal_reached_waypoint = 2;
// Endpoints originate as finite binary32 world coordinates. Their differences
// and squared sum are far inside binary64 range; no hypot overflow scaling
// is needed in this hot loop.
double length(double x, double z) { return sqrt(x * x + z * z); }
bool owns(const World &w, ecs::EcsEntity owner, ecs::EcsEntity entity, float *radius) {
    const auto *actor = static_cast<const Actor *>(ecs::ecs_get_const(w.ecs, entity, w.actor));
    if (!actor || !detail::same(actor->owner, owner) || actor->definition >= w.content->actor_count ||
        !ecs::ecs_has(w.ecs, entity, w.movement)) return false;
    if (radius) *radius = w.content->actors[actor->definition].radius;
    return true;
}
RouteSlot *route_slot(Actors *a, RouteHandle handle) {
    if (!handle.generation || handle.index >= a->config.max_routes) return nullptr;
    auto &s = a->routes[handle.index];
    return s.generation == handle.generation ? &s : nullptr;
}
void mark_active(Actors *a) {
    for (uint32_t i = 0; i < a->config.max_routes; ++i) a->routes[i].active = false;
    for (uint32_t i = 0; i < a->count; ++i)
        if (auto *slot = route_slot(a, a->rows[i].order->route)) slot->active = true;
}
// Caller owns the world/map. Cache only shared
// target+clearance pairs; unused slots retain allocated scratch for reuse.
ActorStatus acquire_route(Actors *a, uint32_t goal, float radius, RouteHandle *out) {
    const uint64_t revision = map_revision(a->world->map);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0; i < a->config.max_routes; ++i) {
        auto &route = a->routes[i];
        if (route.generation && route.goal == goal && route.radius == radius) {
            if (route.revision != revision) {
                if (!detail::collect(a)) return ACTORS_INVALID;
                route.valid = flow_build(route.field, a->world->map, goal, radius);
                route.revision = revision;
                for (uint32_t j = 0; j < a->count; ++j)
                    if (a->rows[j].order->route.index == i &&
                        a->rows[j].order->route.generation == route.generation)
                        a->rows[j].order->waypoint = no_waypoint;
            }
            if (!route.valid) return ACTORS_NO_PATH;
            *out = {i, route.generation};
            return ACTORS_OK;
        }
        if (!route.generation && free_slot == UINT32_MAX) free_slot = i;
    }
    // Free slots and same-goal cache hits never scan the population. Only a
    // full cache needs to reconcile live orders before reclaiming a field.
    if (free_slot == UINT32_MAX) {
        if (!detail::collect(a)) return ACTORS_INVALID;
        mark_active(a);
        for (uint32_t i = 0; i < a->config.max_routes; ++i)
            if (!a->routes[i].active && a->routes[i].generation != UINT32_MAX) { free_slot = i; break; }
    }
    if (free_slot == UINT32_MAX) return ACTORS_LIMIT;
    auto &route = a->routes[free_slot];
    if (!route.field) {
        route.field = flow_create(map_cell_count(a->world->map), a->config.max_flow_bytes);
        if (!route.field) return ACTORS_LIMIT;
        a->stats.route_bytes += flow_allocated_bytes(route.field);
    }
    ++route.generation;
    route.goal = goal; route.radius = radius; route.revision = revision;
    route.valid = flow_build(route.field, a->world->map, goal, radius);
    if (!route.valid) return ACTORS_NO_PATH;
    *out = {free_slot, route.generation};
    return ACTORS_OK;
}
// Squared minimal distance of two points moving linearly over the same tick.
// A stationary other actor is represented by b==b_end.
bool paths_overlap(const spatial::Point &a, const spatial::Point &a_end,
                   const spatial::Point &b, const spatial::Point &b_end, double radius) {
    const double x = double(a.x) - b.x, z = double(a.z) - b.z;
    const double vx = (double(a_end.x) - a.x) - (double(b_end.x) - b.x);
    const double vz = (double(a_end.z) - a.z) - (double(b_end.z) - b.z);
    const double speed2 = vx * vx + vz * vz;
    const double t = speed2 > 0 ? fmax(0., fmin(1., -(x * vx + z * vz) / speed2)) : 0.;
    const double cx = x + vx * t, cz = z + vz * t;
    return cx * cx + cz * cz < radius * radius;
}
bool identical_position(const spatial::Point &a, const spatial::Point &b) { return a.x == b.x && a.z == b.z; }
struct Visit { const Actors *a; uint32_t row; bool proposals; };
bool less_entity(ecs::EcsEntity a, ecs::EcsEntity b) {
    return a.index < b.index || (a.index == b.index && a.generation < b.generation);
}
bool nonconflicting(const spatial::Point *other, void *opaque) {
    const auto &v = *static_cast<const Visit *>(opaque);
    const uint32_t j = uint32_t(other->key), i = v.row;
    if (i == j) return true;
    if (v.proposals && !less_entity(v.a->rows[j].entity, v.a->rows[i].entity)) return true;
    const auto &b = v.a->old_positions[j];
    const auto &b_end = v.proposals ? v.a->proposed[j] : b;
    return !paths_overlap(v.a->old_positions[i], v.a->proposed[i], b, b_end,
                          double(v.a->rows[i].radius) + v.a->rows[j].radius);
}
struct TickContext { Actors *a; double dt; };
void plan_moves(void *opaque, size_t begin, size_t end) {
    const auto &ctx = *static_cast<const TickContext *>(opaque);
    auto *a = ctx.a;
    for (size_t n = begin; n < end; ++n) {
        const uint32_t i = uint32_t(n);
        auto &row = a->rows[i];
        const auto &p = a->old_positions[i];
        a->proposed[i] = p;
        a->accepted[i] = 0;
        a->states[i] = row.order->state;
        if (!row.order->route.generation) continue;
        const auto *route = route_slot(a, row.order->route);
        if (!route) { a->states[i] = MOVE_STALE; continue; }
        if (!route->valid) { a->states[i] = MOVE_NO_PATH; continue; }
        uint32_t cell{}, next{};
        if (!map_world_to_cell(a->world->map, p.x, p.z, &cell)) { a->states[i] = MOVE_NO_PATH; continue; }
        const auto flow = flow_next(route->field, a->world->map, cell, &next);
        if (flow == FlowStatus::unreachable || flow == FlowStatus::invalid) {
            a->states[i] = MOVE_NO_PATH; continue;
        }
        if (flow == FlowStatus::stale) { a->states[i] = MOVE_STALE; continue; }
        float x{}, z{};
        uint32_t waypoint = row.order->waypoint;
        bool have_center = false;
        if (waypoint == no_waypoint) {
            // Finish entering the current cell before following the next
            // orthogonal edge. Never cut a corner through a blocked cell.
            if (!map_cell_center(a->world->map, cell, &x, &z)) { a->states[i] = MOVE_STALE; continue; }
            waypoint = (p.x == x && p.z == z) ? next : cell;
            have_center = waypoint == cell;
            row.order->waypoint = waypoint;
        }
        if (!have_center && !map_cell_center(a->world->map, waypoint, &x, &z)) { a->states[i] = MOVE_STALE; continue; }
        const double dx = double(x) - p.x, dz = double(z) - p.z, distance = length(dx, dz);
        if (distance == 0) {
            row.order->waypoint = no_waypoint;
            a->states[i] = waypoint == route->goal ? MOVE_ARRIVED : MOVE_TRAVELLING;
            continue;
        }
        const double budget = double(a->world->content->actors[row.actor->definition].speed) * ctx.dt;
        if (budget <= 0) { a->states[i] = MOVE_BLOCKED; continue; }
        auto &proposal = a->proposed[i];
        if (distance <= budget) { proposal.x = x; proposal.z = z; }
        else { proposal.x = float(double(p.x) + dx * (budget / distance));
               proposal.z = float(double(p.z) + dz * (budget / distance)); }
        if (identical_position(p, proposal)) { a->states[i] = MOVE_BLOCKED; continue; }
        const double step_x = double(proposal.x) - p.x, step_z = double(proposal.z) - p.z;
        const float mid_x = float(double(p.x) + step_x * .5), mid_z = float(double(p.z) + step_z * .5);
        // Conservative swept footprint in terrain cells (including radius).
        const float swept_w = detail::conservative_radius(2. * row.radius + fabs(step_x) +
            2. * fabs(double(mid_x) - (double(p.x) + step_x * .5)));
        const float swept_d = detail::conservative_radius(2. * row.radius + fabs(step_z) +
            2. * fabs(double(mid_z) - (double(p.z) + step_z * .5)));
        if (!map_footprint_clear(a->world->map, mid_x, mid_z, swept_w, swept_d)) {
            proposal = p; a->states[i] = MOVE_BLOCKED; continue;
        }
        const double step = length(step_x, step_z);
        const double midpoint_error = length(double(mid_x) - (double(p.x) + step_x * .5),
                                            double(mid_z) - (double(p.z) + step_z * .5));
        const float radius = detail::conservative_radius(double(row.radius) + a->max_radius + step * .5 + midpoint_error);
        Visit visit{a, i, false};
        const auto result = spatial::grid_visit_radius(a->grid, mid_x, mid_z, radius, nonconflicting, &visit);
        if (result.status != spatial::SPATIAL_OK || result.stopped) {
            proposal = p; a->states[i] = MOVE_BLOCKED; continue;
        }
        const bool reached = proposal.x == x && proposal.z == z;
        a->states[i] = reached && waypoint == route->goal ? MOVE_ARRIVED : MOVE_TRAVELLING;
        a->accepted[i] = proposal_valid | (reached ? proposal_reached_waypoint : 0);
    }
}
void resolve_moves(void *opaque, size_t begin, size_t end) {
    auto *a = static_cast<Actors *>(opaque);
    for (size_t n = begin; n < end; ++n) {
        const uint32_t i = uint32_t(n);
        if (!a->accepted[i]) continue;
        const auto &p = a->proposed[i];
        const auto step = length(double(p.x) - a->old_positions[i].x, double(p.z) - a->old_positions[i].z);
        const float radius = detail::conservative_radius(double(a->rows[i].radius) + a->max_radius + step + a->max_step);
        Visit visit{a, i, true};
        const auto result = spatial::grid_visit_radius(a->grid, p.x, p.z, radius, nonconflicting, &visit);
        if (result.status != spatial::SPATIAL_OK || result.stopped) {
            a->accepted[i] = 0;
            a->states[i] = MOVE_BLOCKED;
        }
    }
}
bool dispatch(Actors *a, jobs::JobPool *pool, jobs::JobRangeFn fn, void *context) {
    if (!a->count) return true;
    if (!pool) { fn(context, 0, a->count); return true; }
    return jobs::job_parallel_for(pool, a->count, a->config.estimated_move_cost,
                                  jobs::job_auto, fn, context).status == jobs::job_ok;
}
bool update_routes(Actors *a) {
    const uint64_t revision = map_revision(a->world->map);
    if (a->last_map_revision == revision) return true;
    a->last_map_revision = revision;
    mark_active(a);
    for (uint32_t i = 0; i < a->config.max_routes; ++i) {
        auto &route = a->routes[i];
        route.replanned = route.active && route.revision != revision;
        if (!route.replanned) continue;
        route.valid = flow_build(route.field, a->world->map, route.goal, route.radius);
        route.revision = revision;
    }
    // One dense pass even when many fields were rebuilt; no route × actors scan.
    for (uint32_t j = 0; j < a->count; ++j)
        if (auto *route = route_slot(a, a->rows[j].order->route); route && route->replanned)
            a->rows[j].order->waypoint = no_waypoint;
    return true;
}
} // namespace
ActorStatus actors_move(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count,
                        float x, float z) {
    if (!a || !units || !count || !ecs::ecs_has(a->world->ecs, owner, a->world->player))
        return ACTORS_INVALID;
    if (count > a->config.max_actors) return ACTORS_INVALID;
    float radius = 0;
    for (uint32_t i = 0; i < count; ++i) {
        float member_radius{};
        if (!owns(*a->world, owner, units[i], &member_radius)) return ACTORS_INVALID;
        radius = fmaxf(radius, member_radius);
    }
    uint32_t goal{};
    if (!map_world_to_cell(a->world->map, x, z, &goal)) return ACTORS_NO_PATH;
    RouteHandle route{};
    const auto status = acquire_route(a, goal, radius, &route);
    if (status != ACTORS_OK) return status;
    const MoveOrder order{route, no_waypoint, MOVE_TRAVELLING};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK)
            return ACTORS_INVALID;
    return ACTORS_OK;
}
ActorStatus actors_stop(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count) {
    if (!a || !units || !count || !ecs::ecs_has(a->world->ecs, owner, a->world->player)) return ACTORS_INVALID;
    for (uint32_t i = 0; i < count; ++i) if (!owns(*a->world, owner, units[i], nullptr)) return ACTORS_INVALID;
    const MoveOrder order{};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK) return ACTORS_INVALID;
    return ACTORS_OK;
}
bool actors_tick(Actors *a, float dt, jobs::JobPool *pool) {
    if (!a || !isfinite(dt) || dt <= 0 || !ecs::ecs_lock_structure(a->world->ecs)) return false;
    bool ok = detail::collect(a);
    if (ok && !a->has_route) {
        auto &stats = a->stats;
        stats.actors = a->count;
        stats.travelling = stats.moved = stats.blocked = stats.arrived = stats.unreachable = 0;
        for (uint32_t i = 0; i < a->count; ++i) {
            stats.arrived += a->rows[i].order->state == MOVE_ARRIVED;
            stats.blocked += a->rows[i].order->state == MOVE_BLOCKED;
            stats.unreachable += a->rows[i].order->state == MOVE_NO_PATH;
        }
        ecs::ecs_unlock_structure(a->world->ecs);
        return true;
    }
    if (ok) ok = detail::rebuild(a, a->old_positions, a->count) && update_routes(a);
    TickContext context{a, dt};
    if (ok) ok = dispatch(a, pool, plan_moves, &context);
    if (ok) {
        double max_step = 0;
        for (uint32_t i = 0; i < a->count; ++i)
            if (a->accepted[i]) max_step = fmax(max_step, length(double(a->proposed[i].x) - a->old_positions[i].x,
                                                               double(a->proposed[i].z) - a->old_positions[i].z));
        a->max_step = detail::conservative_radius(max_step);
        if (max_step > 0) ok = detail::rebuild(a, a->proposed, a->count) && dispatch(a, pool, resolve_moves, a);
    }
    if (ok) {
        auto &stats = a->stats;
        stats.actors = a->count;
        stats.travelling = stats.moved = stats.blocked = stats.arrived = stats.unreachable = 0;
        for (uint32_t i = 0; i < a->count; ++i) {
            auto &row = a->rows[i];
            if (a->accepted[i]) {
                const auto &p = a->proposed[i];
                float elevation{};
                if (!map_sample(a->world->map,p.x,p.z,&elevation)) { ok=false; break; }
                row.transform->translation = {p.x,elevation,p.z};
                ++stats.moved;
                if (a->accepted[i] & proposal_reached_waypoint) row.order->waypoint = no_waypoint;
            }
            row.order->state = a->states[i];
            switch (row.order->state) {
            case MOVE_TRAVELLING: ++stats.travelling; break;
            case MOVE_BLOCKED: ++stats.blocked; break;
            case MOVE_NO_PATH: ++stats.unreachable; break;
            case MOVE_ARRIVED: ++stats.arrived; row.order->route = {}; break;
            case MOVE_STALE: row.order->route = {}; break;
            case MOVE_IDLE: break;
            }
        }
    }
    ecs::ecs_unlock_structure(a->world->ecs);
    return ok;
}
} // namespace veingine::examples::veinbash
