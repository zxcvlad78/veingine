#pragma once
#include "client_state.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace veingine::examples::veinbash::client {
inline bool same(ecs::EcsEntity a, ecs::EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
inline void status(Client &c, const char *s) { snprintf(c.status, sizeof(c.status), "%s", s); }
inline float clamp(float x, float low, float high) { return fminf(high, fmaxf(low, x)); }
inline scene::Transform *local(Client &c, ecs::EcsEntity e) {
    return static_cast<scene::Transform *>(ecs::ecs_get(c.world.ecs, e, c.world.scene.local));
}
inline const Actor *actor(Client &c, ecs::EcsEntity e) {
    return static_cast<const Actor *>(ecs::ecs_get_const(c.world.ecs, e, c.world.actor));
}

inline ui::UiColor color(const float p[3], float a = 1) { return {p[0], p[1], p[2], a}; }
inline bool file_path(char *out, size_t cap, const char *root, const char *name) {
    if (!root || !*root || !name || !*name)
        return false;
    int n = snprintf(out, cap, "%s%s%s", root, root[strlen(root) - 1] == '/' ? "" : "/", name);
    return n >= 0 && size_t(n) < cap;
}
} // namespace veingine::examples::veinbash::client
