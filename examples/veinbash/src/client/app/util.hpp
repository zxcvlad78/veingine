#pragma once
#include "client/app/state.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace veingine::examples::veinbash::client {
inline void status(Client &c, const char *s) { snprintf(c.status, sizeof(c.status), "%s", s); }
inline float clamp(float x, float low, float high) { return fminf(high, fmaxf(low, x)); }
// The ECS Player is the sole authority, including loss vs. never placed.
inline const Player *local_player_state(const Client &c) {
    if (!c.config || !c.match || !c.match->players || !c.match->world.ecs ||
        c.local_player>=c.match->player_count) return nullptr;
    return static_cast<const Player *>(ecs::ecs_get_const(
        c.match->world.ecs, c.match->players[c.local_player].entity, c.match->world.player));
}
inline ecs::EcsEntity local_headquarters(const Client &c) {
    const auto *player=local_player_state(c);
    return player ? player->headquarters : ecs::EcsEntity{};
}
inline bool needs_headquarters(const Client &c) {
    const auto *player=local_player_state(c);return !player||!player->headquarters_placed;
}
inline const scene::Transform *local(const Client &c,ecs::EcsEntity e) {
    return static_cast<const scene::Transform *>(ecs::ecs_get_const(c.match->world.ecs,e,c.match->world.scene.local));
}
inline scene::Transform *view_local(Client &c,ecs::EcsEntity e) {
    return static_cast<scene::Transform *>(ecs::ecs_get(c.present.ecs,e,c.present.scene.local));
}
inline bool view_visible(const Client &c,ecs::EcsEntity authority) {
    return scene::scene_visible(c.present.ecs,presentation_proxy(c.present,authority),c.present.scene);
}
inline const ActorView *actor(Client &c,ecs::EcsEntity e,ActorView *out){return world_actor_view(c.match->world,e,out);}
inline bool actor(Client &c,ecs::EcsEntity e){return world_motion(c.match->world,e)!=nullptr;}

inline ui::UiColor color(const float p[3], float a = 1) { return {p[0], p[1], p[2], a}; }
inline bool file_path(char *out, size_t cap, const char *root, const char *name) {
    if (!root || !*root || !name || !*name)
        return false;
    int n = snprintf(out, cap, "%s%s%s", root, root[strlen(root) - 1] == '/' ? "" : "/", name);
    return n >= 0 && size_t(n) < cap;
}
} // namespace veingine::examples::veinbash::client
