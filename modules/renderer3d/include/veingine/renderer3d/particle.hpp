#pragma once
#include "veingine/renderer3d/camera.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/particles/components.hpp"

namespace veingine::renderer3d {
// Camera-facing, world-space rectangular sprite, rotation in radians.
// Atlas UV is {u0,v0,u1,v1}, color is linear RGB + straight alpha.
// All values are finite; size is the full width/height in world units.
struct ParticleSprite {
    Vec3 center;
    float width, height, rotation;
    float uv[4], color[4];
};
struct ParticlePass;
// Persistent bounded CPU sort scratch, VAO and instance buffer; owner GL context.
ParticlePass *particle_pass_create(uint32_t max_sprites, graphics::RenderError *);
void particle_pass_destroy(ParticlePass *);
// One depth-tested, back-to-front instanced draw into the caller's framebuffer.
// Uses an authored RGBA atlas (linear or sRGB); RGB blends source-over,
// destination alpha and scene depth are preserved. Restores touched GL state,
// including draw-buffer-zero blend state, without changing indexed peers.
// No allocation, no GL submission for count==0; caller retains atlas.
// No CPU physics or gameplay state is owned by renderer.
bool particle_pass_draw(ParticlePass *, const graphics::Texture &, const View3D &, const Matrix4 &vp,
                        const ParticleSprite *, uint32_t count, graphics::RenderError *);
// Opt-in: reject exact zero-alpha and conservatively outside lateral clip
// planes before sorting/upload. All source rows are still validated.
// Retains uncertain and Z-only rejected sprites; depth clipping is native GL.
// Submitted reports the retained count; no GL submission when it is zero.
bool particle_pass_draw_visible(ParticlePass *, const graphics::Texture &, const View3D &, const Matrix4 &vp,
                                const ParticleSprite *, uint32_t count, graphics::RenderError *);
uint32_t particle_pass_submitted(const ParticlePass *);
bool particle_sprite_valid(const ParticleSprite &);
// Extract actual presentation ECS rows into caller-owned sprite scratch.
// Expired rows are skipped; invalid data or insufficient capacity return
// false with zero count (scratch may have been written). No ECS mutation.
bool particle_extract_sprites(ecs::EcsWorld *,const particles::Components &,ParticleSprite *out,
                              uint32_t capacity,uint32_t *count);
} // namespace veingine::renderer3d
