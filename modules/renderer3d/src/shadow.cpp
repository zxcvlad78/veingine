#include "veingine/renderer3d/shadow.hpp"
#include "render_validation.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/detail/sort.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/scene/visibility.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::renderer3d {
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
namespace {
bool finite(Vec3 p) { return isfinite(p.x) && isfinite(p.y) && isfinite(p.z); }
bool unit(Vec3 p, Vec3 *out) {
    const double n = hypot(hypot(double(p.x), p.y), p.z);
    if (!(n > 0) || !isfinite(n))
        return false;
    *out = {float(p.x / n), float(p.y / n), float(p.z / n)};
    return true;
}
bool positive(float v) { return isfinite(v) && v > 0; }
bool valid_view(const ShadowView &v) {
    return finite(v.center) && positive(v.width) && positive(v.height) && positive(v.depth) &&
           isfinite(v.bias) && v.bias >= 0 && v.bias <= 1;
}
double dot_row(const Matrix4 &m, unsigned row, Vec3 p) {
    return double(m.values[row]) * p.x + double(m.values[4 + row]) * p.y + double(m.values[8 + row]) * p.z;
}
struct ShadowKey {
    Mesh3D *mesh;
    uint32_t index, frame_a, frame_b;
    float mix;
    GLuint alpha_texture;
    float alpha_cutoff, alpha_tint;
};
int compare(const ShadowKey &a, const ShadowKey &b) {
    if (a.mesh != b.mesh)
        return uintptr_t(a.mesh) < uintptr_t(b.mesh) ? -1 : 1;
    if (a.frame_a != b.frame_a)
        return a.frame_a < b.frame_a ? -1 : 1;
    if (a.frame_b != b.frame_b)
        return a.frame_b < b.frame_b ? -1 : 1;
    if (a.mix != b.mix)
        return a.mix < b.mix ? -1 : 1;
    if (a.alpha_texture != b.alpha_texture)
        return a.alpha_texture < b.alpha_texture ? -1 : 1;
    if (a.alpha_cutoff != b.alpha_cutoff)
        return a.alpha_cutoff < b.alpha_cutoff ? -1 : 1;
    if (a.alpha_tint != b.alpha_tint)
        return a.alpha_tint < b.alpha_tint ? -1 : 1;
    return 0;
}
struct ShadowProgram {
    uint32_t id{};
    GLint light_vp{-1}, model{-1}, mix{-1}, instanced{-1};
    GLint albedo{-1}, textured{-1}, alpha_cutoff{-1}, alpha_tint{-1};
};
bool program_create(ShadowProgram &p, graphics::RenderError *e) {
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=3) in vec3 next_position;
layout(location=5) in mat4 instance_transform;
layout(location=9) in vec2 uv_in;
uniform mat4 light_vp,model;
uniform float frame_mix;
uniform bool instanced;
out vec2 uv;
void main(){
    uv=uv_in;
    gl_Position=light_vp*(instanced?instance_transform:model)*vec4(mix(position,next_position,frame_mix),1.0);
})";
    const char *fs = R"(#version 330 core
in vec2 uv;
uniform sampler2D albedo;
uniform bool textured;
uniform float alpha_cutoff,alpha_tint;
void main(){
    if(alpha_cutoff>0.0 && (textured?texture(albedo,uv).a:1.0)*alpha_tint<alpha_cutoff) discard;
})";
    if (!graphics::shader_link_source(vs, fs, &p.id, e))
        return false;
    p.light_vp = glGetUniformLocation(p.id, "light_vp");
    p.model = glGetUniformLocation(p.id, "model");
    p.mix = glGetUniformLocation(p.id, "frame_mix");
    p.instanced = glGetUniformLocation(p.id, "instanced");
    p.albedo = glGetUniformLocation(p.id, "albedo");
    p.textured = glGetUniformLocation(p.id, "textured");
    p.alpha_cutoff = glGetUniformLocation(p.id, "alpha_cutoff");
    p.alpha_tint = glGetUniformLocation(p.id, "alpha_tint");
    if (!gl_ok(e, "shadow program uniforms"))
        return false;
    return (p.light_vp >= 0 && p.model >= 0 && p.mix >= 0 && p.instanced >= 0 && p.albedo >= 0 &&
            p.textured >= 0 && p.alpha_cutoff >= 0 && p.alpha_tint >= 0) ||
           render_fail(e, "shadow shader missing uniforms");
}
// Depth pass must not inherit scissor/rasterizer state from color or UI passes.
// Attachment draw/read buffers belong to their FBO; binding restores those.
// Backend mesh VAOs and instance buffers remain ordinary resource caches.
constexpr GLenum changed_enables[]{
    GL_DEPTH_TEST,         GL_CULL_FACE,   GL_SCISSOR_TEST,        GL_STENCIL_TEST,
    GL_RASTERIZER_DISCARD, GL_DEPTH_CLAMP, GL_POLYGON_OFFSET_FILL, GL_SAMPLE_ALPHA_TO_COVERAGE,
    GL_SAMPLE_COVERAGE,    GL_SAMPLE_MASK};
struct SavedState {
    GLint read{}, draw{}, viewport[4]{}, program{}, vao{}, array{}, depth_func{}, polygon_mode[2]{};
    GLboolean depth_mask{}, enabled[sizeof(changed_enables) / sizeof(changed_enables[0])]{};
    GLdouble depth_range[2]{}, depth_clear{};
    GLint active_texture{}, texture0{};
    GLint clip_count{};
    uint64_t clip_mask{};
};
bool save_state(SavedState &s, graphics::RenderError *e) {
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s.read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.draw);
    glGetIntegerv(GL_VIEWPORT, s.viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s.array);
    glGetIntegerv(GL_DEPTH_FUNC, &s.depth_func);
    glGetIntegerv(GL_POLYGON_MODE, s.polygon_mode);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &s.depth_mask);
    glGetDoublev(GL_DEPTH_RANGE, s.depth_range);
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &s.depth_clear);
    for (size_t i = 0; i < sizeof(changed_enables) / sizeof(changed_enables[0]); ++i)
        s.enabled[i] = glIsEnabled(changed_enables[i]);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &s.active_texture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture0);
    glActiveTexture(GLenum(s.active_texture));
    glGetIntegerv(GL_MAX_CLIP_DISTANCES, &s.clip_count);
    if (!gl_ok(e, "shadow state capture"))
        return false;
    if (s.clip_count < 0 || s.clip_count > 64)
        return render_fail(e, "unsupported number of clip distances");
    for (GLint i = 0; i < s.clip_count; ++i)
        if (glIsEnabled(GL_CLIP_DISTANCE0 + GLenum(i)))
            s.clip_mask |= UINT64_C(1) << i;
    return gl_ok(e, "shadow clip state capture");
}
void setup(const graphics::RenderTarget &target, const SavedState &state) {
    graphics::target_bind(&target);
    glViewport(0, 0, target.width, target.height);
    for (auto cap : changed_enables)
        glDisable(cap);
    for (GLint i = 0; i < state.clip_count; ++i)
        if (state.clip_mask & (UINT64_C(1) << i))
            glDisable(GL_CLIP_DISTANCE0 + GLenum(i));
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDepthRange(0, 1);
    glClearDepth(1);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glClear(GL_DEPTH_BUFFER_BIT);
}
bool restore(const SavedState &s, graphics::RenderError *e) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(s.read));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(s.draw));
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glUseProgram(GLuint(s.program));
    glBindVertexArray(GLuint(s.vao));
    glBindBuffer(GL_ARRAY_BUFFER, GLuint(s.array));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, GLuint(s.texture0));
    glActiveTexture(GLenum(s.active_texture));
    glDepthMask(s.depth_mask);
    glDepthFunc(GLenum(s.depth_func));
    glDepthRange(s.depth_range[0], s.depth_range[1]);
    glClearDepth(s.depth_clear);
    glPolygonMode(GL_FRONT_AND_BACK, GLenum(s.polygon_mode[0])); // core profile
    for (size_t i = 0; i < sizeof(changed_enables) / sizeof(changed_enables[0]); ++i)
        if (s.enabled[i])
            glEnable(changed_enables[i]);
        else
            glDisable(changed_enables[i]);
    for (GLint i = 0; i < s.clip_count; ++i)
        if (s.clip_mask & (UINT64_C(1) << i))
            glEnable(GL_CLIP_DISTANCE0 + GLenum(i));
    return gl_ok(e, "shadow state restoration");
}
} // namespace
bool shadow_view_projection(Matrix4 *out, Vec3 towards, const ShadowView &v, int resolution) {
    if (!out || !valid_view(v) || resolution <= 0 || !finite(towards))
        return false;
    Vec3 direction{};
    if (!unit(towards, &direction))
        return false;
    // Choose the least parallel cardinal up vector to avoid singular bases.
    const float x = fabsf(direction.x), y = fabsf(direction.y), z = fabsf(direction.z);
    const Vec3 up = x <= y && x <= z ? Vec3{1, 0, 0} : y <= z ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
    Matrix4 orientation{}, projection{};
    if (!view_look_at(&orientation, {0, 0, 0}, {-direction.x, -direction.y, -direction.z}, up) ||
        !projection_orthographic(&projection, -v.width * .5f, v.width * .5f, -v.height * .5f, v.height * .5f,
                                 -v.depth * .5f, v.depth * .5f))
        return false;
    // Build orientation around origin, then translate by a double-precision
    // projected center. No center+direction subtraction at large coordinates.
    for (unsigned row = 0; row < 3; ++row) {
        double center = dot_row(orientation, row, v.center);
        if (v.stabilize && row < 2) {
            const double texel = double(row == 0 ? v.width : v.height) / resolution;
            center = round(center / texel) * texel;
        }
        if (!isfinite(center) || fabs(center) > FLT_MAX)
            return false;
        orientation.values[12 + row] = float(-center);
    }
    const auto vp = matrix_multiply(projection, orientation);
    for (float a : vp.values)
        if (!isfinite(a))
            return false;
    *out = vp;
    return true;
}
struct ShadowPass {
    uint32_t max{};
    const assets::AssetServer *assets{};
    assets::AssetTypeId mesh_type{}, texture_type{}, material_type{};
    ShadowKey *keys{};
    Instance3D *instances{}, *sorted{};
    graphics::RenderTarget target{};
    ShadowProgram program{};
    RenderStats stats{};
    DirectionalShadow result{};
    bool ready{};
};
ShadowPass *shadow_create(uint32_t max, int resolution, const assets::AssetServer *server,
                          assets::AssetTypeId mesh_type, assets::AssetTypeId texture_type,
                          graphics::RenderError *e, assets::AssetTypeId material_type) {
    constexpr size_t stride = sizeof(ShadowKey) + 2 * sizeof(Instance3D);
    if (!max || max > uint32_t(INT_MAX) || resolution <= 0 || !server ||
        !assets::asset_type_matches(server, mesh_type, mesh_asset_type_tag()) ||
        !assets::asset_type_matches(server, texture_type, graphics::texture_asset_type_tag()) ||
        (material_type.index &&
         !assets::asset_type_matches(server, material_type, pbr_material_asset_type_tag())) ||
        (!material_type.index && material_type.owner) ||
        size_t(max) > (SIZE_MAX - sizeof(ShadowPass)) / stride) {
        render_fail(e, "invalid shadow pass capacity or mesh type");
        return nullptr;
    }
    if (!gl_begin(e))
        return nullptr;
    auto *s = static_cast<ShadowPass *>(calloc(1, sizeof(ShadowPass)));
    if (!s) {
        render_fail(e, "shadow pass allocation failed");
        return nullptr;
    }
    s->max = max;
    s->assets = server;
    s->mesh_type = mesh_type;
    s->texture_type = texture_type;
    s->material_type = material_type;
    s->stats.allocated_bytes = sizeof(ShadowPass) + size_t(max) * stride;
    s->keys = static_cast<ShadowKey *>(malloc(size_t(max) * sizeof(ShadowKey)));
    s->instances = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    s->sorted = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    if (!s->keys || !s->instances || !s->sorted) {
        render_fail(e, "shadow pass scratch allocation failed");
        shadow_destroy(s);
        return nullptr;
    }
    if (!graphics::target_create(&s->target, resolution, resolution, false, true,
                                 graphics::TextureFilter::nearest, e) ||
        !program_create(s->program, e)) {
        shadow_destroy(s);
        return nullptr;
    }
    return s;
}
void shadow_destroy(ShadowPass *s) {
    if (!s)
        return;
    graphics::shader_destroy(&s->program.id);
    graphics::target_destroy(&s->target);
    free(s->keys);
    free(s->instances);
    free(s->sorted);
    free(s);
}
RenderStats shadow_stats(const ShadowPass *s) { return s ? s->stats : RenderStats{}; }
const DirectionalShadow *shadow_result(const ShadowPass *s) { return s && s->ready ? &s->result : nullptr; }
namespace {
struct ReadyCache {
    const PbrMaterialAsset *material{};
    bool valid{}, unavailable{}, needs_uv{};
    GLuint alpha_texture{};
    float alpha_cutoff{};
};
bool texture_ready(const ShadowPass &s, assets::AssetHandle h) {
    return !h.generation || assets::asset_get(s.assets, h, s.texture_type) != nullptr;
}
void resolve_material(const ShadowPass &s, const PbrMaterialAsset &material, ReadyCache *cache) {
    if (cache->material == &material)
        return;
    *cache = {};
    cache->material = &material;
    Material3D resolved{};
    cache->valid = detail::resolve_pbr_material(s.assets, material, &resolved, &cache->unavailable);
    if (cache->valid) {
        cache->alpha_cutoff = resolved.pbr.alpha_cutoff;
        cache->alpha_texture = cache->alpha_cutoff > 0 && resolved.albedo ? resolved.albedo->id : 0;
        cache->needs_uv = resolved.albedo || resolved.orm || resolved.normal || resolved.emissive_map ||
                          resolved.team_mask ||
                          (resolved.layer_blend.enabled && !resolved.layer_blend.world_uv);
    }
}
} // namespace
bool shadow_draw(ShadowPass *s, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity light,
                 const ShadowView &view, graphics::RenderError *e) {
    if (!s)
        return render_fail(e, "invalid shadow pass");
    s->ready = false;
    s->stats = {0, 0, 0, 0, s->stats.allocated_bytes};
    if (!w || !s->program.id || !s->target.depth || !detail::render_components_valid(w, ids))
        return render_fail(e, "invalid shadow world or components");
    const auto *l = static_cast<const DirectionalLight *>(ecs::ecs_get_const(w, light, ids.light));
    const auto *g =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, light, ids.scene.global));
    if (!l || !g || !scene::matrix_affine(g->matrix))
        return render_fail(e, "missing shadow light");
    const auto dir = scene::transform_vector(g->matrix, {0, 0, 1});
    Matrix4 vp{};
    Frustum frustum{};
    if (!shadow_view_projection(&vp, {dir.x, dir.y, dir.z}, view, s->target.width) ||
        !frustum_create(&frustum, vp.values))
        return render_fail(e, "invalid shadow light volume");
    ecs::EcsQuery q{};
    ecs::EcsBatch b{};
    uint32_t count = 0;
    if (ecs::ecs_query_begin(w, {&ids.mesh, 1}, {}, &q) != ecs::ECS_OK)
        return render_fail(e, "shadow mesh query");
    ecs::EcsStatus status{};
    ReadyCache cache{};
    while ((status = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t ms{}, gs{};
        const auto *renderers = static_cast<const MeshRenderer *>(ecs::ecs_batch_column(&b, ids.mesh, &ms));
        const auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column(&b, ids.scene.global, &gs));
        if (!renderers || !transforms || ms != sizeof(MeshRenderer) || gs != sizeof(scene::GlobalTransform))
            return render_fail(e, "shadow mesh missing global transform");
        for (uint32_t i = 0; i < b.count; ++i) {
            const auto &m = renderers[i];
            const auto &mat = transforms[i].matrix;
            if (!scene::scene_visible(w, b.entities[i], ids.scene)) {
                ++s->stats.culled;
                continue;
            }
            const auto *mesh =
                static_cast<const Mesh3D *>(assets::asset_get(s->assets, m.mesh, s->mesh_type));
            if (!mesh) {
                ++s->stats.unavailable;
                continue;
            }
            if (!detail::mesh_geometry_valid(m, *mesh, mat))
                return render_fail(e, "invalid shadow mesh component");
            const auto *bounds = m.has_bounds ? &m.bounds : mesh->has_bounds ? &mesh->bounds : nullptr;
            if (bounds && !frustum_visible(frustum, *bounds, mat.values)) {
                ++s->stats.culled;
                continue;
            }
            // Match the color pass's publication policy. A mesh omitted because
            // a required material dependency is unavailable must not cast an
            // invisible silhouette onto visible geometry.
            if (!texture_ready(*s, m.albedo)) {
                ++s->stats.unavailable;
                continue;
            }
            GLuint alpha_texture = 0;
            float alpha_cutoff = 0, alpha_tint = 1;
            if (m.material.generation) {
                if (m.albedo.generation || !s->material_type.index)
                    return render_fail(e, "invalid shared shadow material reference");
                const auto *material = static_cast<const PbrMaterialAsset *>(
                    assets::asset_get(s->assets, m.material, s->material_type));
                if (!material) {
                    ++s->stats.unavailable;
                    continue;
                }
                resolve_material(*s, *material, &cache);
                if (cache.unavailable) {
                    ++s->stats.unavailable;
                    continue;
                }
                if (!cache.valid || (cache.needs_uv && !mesh->textured))
                    return render_fail(e, "invalid shared shadow material");
                alpha_cutoff = cache.alpha_cutoff;
                if (alpha_cutoff > 0) {
                    if (!isfinite(m.tint[3]) || m.tint[3] < 0 || m.tint[3] > 1)
                        return render_fail(e, "invalid alpha caster tint");
                    alpha_tint = m.tint[3];
                    alpha_texture = cache.alpha_texture;
                }
            }
            if (count == s->max)
                return render_fail(e, "shadow scratch limit");
            s->keys[count] = {const_cast<Mesh3D *>(mesh),
                              count,
                              m.frame_a,
                              m.frame_b,
                              m.frame_mix,
                              alpha_texture,
                              alpha_cutoff,
                              alpha_tint};
            memcpy(s->instances[count++].transform, mat.values, sizeof(mat.values));
        }
    }
    if (status != ecs::ECS_END)
        return render_fail(e, "stale shadow mesh query");
    const bool sorted = graphics::detail::sort(
        s->keys, count, [](const ShadowKey &a, const ShadowKey &b) { return compare(a, b) < 0; });
    if (sorted)
        for (uint32_t i = 0; i < count; ++i)
            s->sorted[i] = s->instances[s->keys[i].index];
    const auto *instances = sorted ? s->sorted : s->instances;
    if (!gl_begin(e))
        return false;
    SavedState state{};
    if (!save_state(state, e))
        return false;
    setup(s->target, state);
    bool ok = gl_ok(e, "shadow depth target setup");
    if (ok) {
        glUseProgram(s->program.id);
        glUniformMatrix4fv(s->program.light_vp, 1, GL_FALSE, vp.values);
        glUniform1i(s->program.albedo, 0);
        glActiveTexture(GL_TEXTURE0);
        ok = gl_ok(e, "shadow projection");
    }
    const float identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (uint32_t i = 0; ok && i < count;) {
        auto &key = s->keys[i];
        uint32_t end = i + 1;
        while (end < count && !compare(key, s->keys[end]))
            ++end;
        const bool instanced = end - i > 1;
        ok = mesh_select_frames(key.mesh, key.frame_a, key.frame_b, e);
        if (ok && instanced)
            ok = mesh_upload_instances(key.mesh, instances + i, end - i, graphics::BufferUsage::stream, e);
        if (!ok)
            break;
        glUniformMatrix4fv(s->program.model, 1, GL_FALSE, instanced ? identity : instances[i].transform);
        glUniform1f(s->program.mix, key.mix);
        glUniform1i(s->program.instanced, instanced);
        glUniform1f(s->program.alpha_cutoff, key.alpha_cutoff);
        glUniform1f(s->program.alpha_tint, key.alpha_tint);
        glUniform1i(s->program.textured, key.alpha_texture != 0);
        if (key.alpha_texture)
            glBindTexture(GL_TEXTURE_2D, key.alpha_texture);
        if (instanced)
            mesh_draw_instances(*key.mesh, Primitive::triangles);
        else
            mesh_draw(*key.mesh, Primitive::triangles);
        ok = gl_ok(e, "shadow depth draw");
        if (ok) {
            ++s->stats.draw_calls;
            s->stats.submitted += end - i;
        }
        i = end;
    }
    // Preserve original operation diagnostic on failure unless restoration
    // also fails, which is more important for the caller's next pass.
    const bool restored = restore(state, e);
    if (!ok || !restored)
        return false;
    s->result.target = &s->target;
    memcpy(s->result.view_projection, vp.values, sizeof(vp.values));
    s->result.bias = view.bias;
    s->ready = true;
    return true;
}
} // namespace veingine::renderer3d
