#include "veingine/renderer3d/shadow.hpp"
#include "render_resources.hpp"
#include "bend_shader.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/algorithm/group_sort.hpp"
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
static_assert(max_shadow_cascades<=8); // one byte of per-caster membership
struct ShadowKey {
    Mesh3D *mesh;
    uint32_t index, frame_a, frame_b;
    float mix;
    GLuint alpha_texture;
    float alpha_cutoff, alpha_tint;
    const PbrBend *bend;
    const SkinPalette *palette;
    uint32_t skin_a, skin_b;
    float skin_mix;
    uint8_t tiles; // one bit per actual intersected shadow volume
};
int compare(const ShadowKey &a, const ShadowKey &b) {
    if (a.mesh != b.mesh)
        return uintptr_t(a.mesh) < uintptr_t(b.mesh) ? -1 : 1;
    if (a.palette != b.palette)
        return uintptr_t(a.palette) < uintptr_t(b.palette) ? -1 : 1;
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
    if(a.bend!=b.bend)return uintptr_t(a.bend)<uintptr_t(b.bend)?-1:1;
    return 0;
}
struct ShadowProgram {
    uint32_t id{};
    GLint light_vp{-1}, model{-1}, mix{-1}, instanced{-1};
    GLint albedo{-1}, textured{-1}, alpha_cutoff{-1}, alpha_tint{-1};
    GLint skin_enabled{-1}, palette{-1},bend_params{-1},bend_wave{-1};
};
bool program_create(ShadowProgram &p, graphics::RenderError *e) {
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=3) in vec3 next_position;
layout(location=5) in mat4 instance_transform;
layout(location=9) in vec2 uv_in;
layout(location=10) in uvec4 joints;
layout(location=11) in vec4 weights;
layout(location=12) in uvec2 skin_frames;
layout(location=13) in float skin_mix;
uniform mat4 light_vp,model;
uniform float frame_mix;
uniform bool instanced,skin_enabled;
uniform samplerBuffer skin_palette;
out vec2 uv;
)" VEIN_BEND_GLSL R"(
vec4 skin_position(vec3 position){
    vec4 rows[3]=vec4[3](vec4(0.),vec4(0.),vec4(0.));
    for(int j=0;j<4;++j){
        if(weights[j]==0.)continue;
        uint offset=joints[j]*3u;
        for(uint r=0u;r<3u;++r) rows[r]+=weights[j]*mix(texelFetch(skin_palette,int(skin_frames.x+offset+r)),texelFetch(skin_palette,int(skin_frames.y+offset+r)),skin_mix);
    }
    vec4 p=vec4(position,1.);
    return vec4(dot(rows[0],p),dot(rows[1],p),dot(rows[2],p),1.);
}
void main(){
    uv=uv_in;
    vec4 p=skin_enabled?skin_position(position):vec4(mix(position,next_position,frame_mix),1.0);
    mat4 transform=instanced?instance_transform:model;
    vec2 ignored;
    p.xyz+=bend_offset(transform,p.y,ignored);
    gl_Position=light_vp*transform*p;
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
    p.skin_enabled = glGetUniformLocation(p.id, "skin_enabled");
    p.palette = glGetUniformLocation(p.id, "skin_palette");
    p.bend_params=glGetUniformLocation(p.id,"bend_params");
    p.bend_wave=glGetUniformLocation(p.id,"bend_wave");
    if (!gl_ok(e, "shadow program uniforms"))
        return false;
    return (p.light_vp >= 0 && p.model >= 0 && p.mix >= 0 && p.instanced >= 0 && p.albedo >= 0 &&
            p.textured >= 0 && p.alpha_cutoff >= 0 && p.alpha_tint >= 0 && p.skin_enabled >= 0 &&
            p.palette >= 0 && p.bend_params>=0 && p.bend_wave>=0) ||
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
    GLint read{}, draw{}, viewport[4]{}, scissor[4]{}, program{}, vao{}, array{}, depth_func{}, polygon_mode[2]{};
    GLboolean depth_mask{}, enabled[sizeof(changed_enables) / sizeof(changed_enables[0])]{};
    GLdouble depth_range[2]{}, depth_clear{};
    GLint active_texture{}, texture0{}, palette10{};
    GLint clip_count{};
    uint64_t clip_mask{};
};
bool save_state(SavedState &s, graphics::RenderError *e) {
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s.read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.draw);
    glGetIntegerv(GL_VIEWPORT, s.viewport);
    glGetIntegerv(GL_SCISSOR_BOX, s.scissor);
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
    glActiveTexture(GL_TEXTURE10);
    glGetIntegerv(GL_TEXTURE_BINDING_BUFFER, &s.palette10);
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
void setup(const graphics::RenderTarget &target, const SavedState &state, int tile, int tiles) {
    graphics::target_bind(&target);
    glViewport(tile * target.height, 0, target.height, target.height);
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
    if (tiles > 1) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(tile * target.height, 0, target.height, target.height);
    }
    glClear(GL_DEPTH_BUFFER_BIT);
}
bool restore(const SavedState &s, graphics::RenderError *e) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(s.read));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(s.draw));
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glScissor(s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3]);
    glUseProgram(GLuint(s.program));
    glBindVertexArray(GLuint(s.vao));
    glBindBuffer(GL_ARRAY_BUFFER, GLuint(s.array));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, GLuint(s.texture0));
    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_BUFFER, GLuint(s.palette10));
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
bool shadow_ground_extent(float *out, const View3D &view, float w, float h, float top, float bottom,
                          float ground_y, Vec3 center, float margin, float max_extent) {
    if (!out || !positive(w) || !positive(h) || !isfinite(top) || !isfinite(bottom) || top < 0 ||
        bottom <= top || bottom > h || !isfinite(ground_y) || !finite(center) ||
        !isfinite(margin) || margin < 0 || !positive(max_extent))
        return false;
    const double height = double(ground_y) - view.eye.y;
    if (!isfinite(height) || height == 0)
        return false;
    double radius = 0;
    const float rows[]{top, bottom}, columns[]{0.0f, w};
    for (float y : rows) {
        for (float x : columns) {
            Ray3D ray{};
            if (!camera3d_ray(&ray, view, x, y, w, h) || ray.direction.y == 0)
                return false;
            const double t = height / ray.direction.y;
            if (!(t > 0) || !isfinite(t))
                return false;
            // Relative coordinates in double precision avoid rounding the
            // large world-space intersection back to a float before fitting.
            const double dx = (double(ray.origin.x) - center.x) + t * ray.direction.x;
            const double dz = (double(ray.origin.z) - center.z) + t * ray.direction.z;
            const double dy = double(ground_y) - center.y;
            const double r = hypot(hypot(dx, dz), dy);
            if (!isfinite(r))
                return false;
            if (r > radius)
                radius = r;
        }
    }
    // With forward intersections at all the corners, the whole screen
    // rectangle maps projectively to a convex quadrilateral on the plane.
    // The maximum distance from center is therefore attained at a corner.
    const double required = 2 * (radius + margin);
    if (!(required > 0) || required > max_extent)
        return false;
    float fitted = float(required);
    if (double(fitted) < required)
        fitted = nextafterf(fitted, max_extent);
    if (!positive(fitted) || fitted > max_extent)
        return false;
    *out = fitted;
    return true;
}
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
    uint32_t max{}, max_skinned{}, tiles{};
    const assets::AssetServer *assets{};
    assets::AssetTypeId mesh_type{}, texture_type{}, material_type{};
    ShadowKey *keys{};
    Instance3D *instances{};
    void *batch{}; // shared scratch, max(rigid capacity, skin capacity) in bytes
    detail::MaterialStorage materials{};
    graphics::RenderTarget target{};
    ShadowProgram program{};
    RenderStats stats{};
    DirectionalShadow result{};
    ShadowCascades cascades{};
    bool ready{};
};
ShadowPass *shadow_create(uint32_t max, int resolution, const assets::AssetServer *server,
                          assets::AssetTypeId mesh_type, assets::AssetTypeId texture_type,
                          graphics::RenderError *e, assets::AssetTypeId material_type, uint32_t max_skinned,
                          uint32_t material_cache_entries, uint32_t tiles) {
    constexpr size_t max_stride = sizeof(ShadowKey) + sizeof(Instance3D) + sizeof(SkinInstance3D);
    if (!tiles || tiles > max_shadow_cascades || resolution > INT_MAX / int(tiles) ||
        !max || max_skinned > max || max > uint32_t(INT_MAX) || resolution <= 0 || !server ||
        !assets::asset_type_matches(server, mesh_type, mesh_asset_type_tag()) ||
        !assets::asset_type_matches(server, texture_type, graphics::texture_asset_type_tag()) ||
        (material_type.index &&
         !assets::asset_type_matches(server, material_type, pbr_material_asset_type_tag())) ||
        (!material_type.index && (material_type.owner||material_cache_entries)) ||
        size_t(max) > (SIZE_MAX - sizeof(ShadowPass)) / max_stride) {
        render_fail(e, "invalid shadow pass capacity or mesh type");
        return nullptr;
    }
    if (!gl_begin(e))
        return nullptr;
    GLint limit{}, viewport_limit[2]{};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, viewport_limit);
    if (!gl_ok(e, "shadow atlas limit")) return nullptr;
    if (resolution * int(tiles) > limit || resolution > viewport_limit[0] || resolution > viewport_limit[1]) {
        render_fail(e, "shadow atlas exceeds texture or viewport limit");
        return nullptr;
    }
    auto *s = static_cast<ShadowPass *>(calloc(1, sizeof(ShadowPass)));
    if (!s) {
        render_fail(e, "shadow pass allocation failed");
        return nullptr;
    }
    s->max = max;
    s->tiles = tiles;
    s->max_skinned = max_skinned;
    s->assets = server;
    s->mesh_type = mesh_type;
    s->texture_type = texture_type;
    s->material_type = material_type;
    const size_t rigid_bytes = size_t(max) * sizeof(Instance3D),
                 skin_bytes = size_t(max_skinned) * sizeof(SkinInstance3D);
    const size_t batch_bytes = rigid_bytes > skin_bytes ? rigid_bytes : skin_bytes;
    s->stats.allocated_bytes =
        sizeof(ShadowPass) + size_t(max) * (sizeof(ShadowKey) + sizeof(Instance3D)) + batch_bytes;
    if(!detail::material_storage_create(&s->materials,material_cache_entries,max,&s->stats.allocated_bytes)){
        render_fail(e,"shadow material cache allocation failed");shadow_destroy(s);return nullptr;
    }
    s->keys = static_cast<ShadowKey *>(malloc(size_t(max) * sizeof(ShadowKey)));
    s->instances = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    s->batch = malloc(batch_bytes);
    if (!s->keys || !s->instances || !s->batch) {
        render_fail(e, "shadow pass scratch allocation failed");
        shadow_destroy(s);
        return nullptr;
    }
    if (!graphics::target_create(&s->target, resolution * int(tiles), resolution, false, true,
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
    free(s->batch);
    detail::material_storage_destroy(&s->materials);
    free(s);
}
RenderStats shadow_stats(const ShadowPass *s) { return s ? s->stats : RenderStats{}; }
const DirectionalShadow *shadow_result(const ShadowPass *s) { return s && s->ready ? &s->result : nullptr; }
static bool begin_draw(ShadowPass *s, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity light,
                       Vec3 *direction, graphics::RenderError *e,double visual_seconds,const PbrWind *wind) {
    if (!s)
        return render_fail(e, "invalid shadow pass");
    s->ready = false;
    s->stats = {0, 0, 0, 0, s->stats.allocated_bytes};
    if (!w || !s->program.id || !s->target.depth || !detail::render_components_valid(w, ids)||
        !isfinite(visual_seconds)||visual_seconds<0||(wind&&!pbr_wind_valid(*wind)))
        return render_fail(e, "invalid shadow world or components");
    const auto *l = static_cast<const DirectionalLight *>(ecs::ecs_get_const(w, light, ids.light));
    const auto *g =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, light, ids.scene.global));
    if (!l || !g || !scene::matrix_affine(g->matrix))
        return render_fail(e, "missing shadow light");
    const auto dir = scene::transform_vector(g->matrix, {0, 0, 1});
    *direction = {dir.x, dir.y, dir.z};
    return true;
}
static bool add_visits(uint32_t &total,uint32_t visits,graphics::RenderError *e) {
    if(visits>UINT32_MAX-total)return render_fail(e,"shadow atlas statistics overflow");
    total+=visits;
    return true;
}
// Resolve each committed caster once; each draw tile consumes this bounded union.
static bool collect_casters(ShadowPass *s, ecs::EcsWorld *w, const RenderComponents &ids,
                            const Matrix4 *matrices, uint32_t &count, bool &sorted,
                            graphics::RenderError *e) {
    Frustum frustums[max_shadow_cascades]{};
    for(uint32_t tile=0;tile<s->tiles;++tile)
        if(!frustum_create(&frustums[tile],matrices[tile].values))
            return render_fail(e,"invalid shadow light volume");
    detail::PassResources resources{};
    detail::material_cache_begin(resources.materials,s->materials);
    ecs::EcsQuery q{};
    ecs::EcsBatch b{};
    count=0;
    uint32_t skinned_count[max_shadow_cascades]{};
    if (ecs::ecs_query_begin(w, {&ids.mesh, 1}, {}, &q) != ecs::ECS_OK)
        return render_fail(e, "shadow mesh query");
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t ms{}, gs{}, ss{};
        const auto *skins = static_cast<const SkinRenderer *>(ecs::ecs_batch_column_const(&b, ids.skin, &ss));
        if (skins && ss != sizeof(SkinRenderer))
            return render_fail(e, "invalid shadow skin column");
        const auto *renderers = static_cast<const MeshRenderer *>(ecs::ecs_batch_column_const(&b, ids.mesh, &ms));
        const auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column_const(&b, ids.scene.global, &gs));
        if (!renderers || !transforms || ms != sizeof(MeshRenderer) || gs != sizeof(scene::GlobalTransform))
            return render_fail(e, "shadow mesh missing global transform");
        scene::VisibilityBatch visibility{};
        const bool prepared=scene::scene_visibility_batch(b,ids.scene,&visibility);
        for (uint32_t i = 0; i < b.count; ++i) {
            const auto &m = renderers[i];
            const auto &mat = transforms[i].matrix;
            if (!(prepared?scene::scene_visible_at(visibility,i):scene::scene_visible(w,b.entities[i],ids.scene))) {
                if(!add_visits(s->stats.culled,s->tiles,e))return false;
                continue;
            }
            const auto *mesh=detail::typed_lookup(resources.meshes,s->assets,m.mesh,s->mesh_type,s->stats.mesh_lookups);
            if (!mesh) {
                if(!add_visits(s->stats.unavailable,s->tiles,e))return false;
                continue;
            }
            if (!detail::mesh_geometry_valid(m, *mesh, mat))
                return render_fail(e, "invalid shadow mesh component");
            const auto *bounds = m.has_bounds ? &m.bounds : mesh->has_bounds ? &mesh->bounds : nullptr;
            auto *material_slot=m.material.generation&&s->material_type.index?
                &detail::material_lookup(resources.materials,s->assets,m.material,s->material_type,s->stats):nullptr;
            const auto *material=material_slot?material_slot->asset:nullptr;
            const PbrBend *bend=material&&material->bend.amplitude>0?&material->bend:nullptr;
            Bounds3D expanded{};
            if(bend){
                if(mesh->joint_count||(bounds&&!pbr_bend_bounds(&expanded,*bounds,*bend)))
                    return render_fail(e,"invalid bent shadow bounds");
                if(bounds)bounds=&expanded;
            }
            uint8_t mask=0;
            uint32_t visits=0;
            for(uint32_t tile=0;tile<s->tiles;++tile){
                if(!bounds||frustum_visible(frustums[tile],*bounds,mat.values)){
                    mask|=uint8_t(1u<<tile);
                    ++visits;
                }
            }
            if(!add_visits(s->stats.culled,s->tiles-visits,e))return false;
            if(!mask)continue;
            // Match the color pass's publication policy. A mesh omitted because
            // a required material dependency is unavailable must not cast an
            // invisible silhouette onto visible geometry.
            if(m.albedo.generation&&!detail::typed_lookup(resources.albedo,s->assets,m.albedo,s->texture_type,s->stats.albedo_lookups)){
                if(!add_visits(s->stats.unavailable,visits,e))return false;
                continue;
            }
            GLuint alpha_texture = 0;
            float alpha_cutoff = 0, alpha_tint = 1;
            if (m.material.generation) {
                if (m.albedo.generation || !s->material_type.index)
                    return render_fail(e, "invalid shared shadow material reference");
                if (!material) {
                    if(!add_visits(s->stats.unavailable,visits,e))return false;
                    continue;
                }
                const auto &cache=detail::material_resolve(*material_slot,s->assets,s->stats);
                if(cache.unavailable){if(!add_visits(s->stats.unavailable,visits,e))return false;continue;}
                if(!cache.valid||(cache.needs_uv&&!mesh->textured))
                    return render_fail(e,"invalid shared shadow material");
                // Straight-alpha materials do not cast an opaque depth silhouette.
                if(cache.value.pbr.alpha_blend){if(!add_visits(s->stats.culled,visits,e))return false;continue;}
                alpha_cutoff=cache.value.pbr.alpha_cutoff;
                if (alpha_cutoff > 0) {
                    if (!isfinite(m.tint[3]) || m.tint[3] < 0 || m.tint[3] > 1)
                        return render_fail(e, "invalid alpha caster tint");
                    alpha_tint = m.tint[3];
                    alpha_texture=cache.value.albedo?cache.value.albedo->id:0;
                }
            }
            const SkinPalette *palette{};
            uint32_t skin_a{}, skin_b{};
            float skin_mix{};
            const SkinRenderer *skin = skins ? &skins[i] : nullptr;
            if (mesh->joint_count) {
                if (!skin)
                    return render_fail(e, "skinned shadow mesh missing pose");
                bool unavailable{};
                if(!detail::resolve_skin(resources.palettes,s->assets,*mesh,*skin,&palette,&skin_a,&skin_b,&unavailable,s->stats)){
                    if (unavailable) {
                        if(!add_visits(s->stats.unavailable,visits,e))return false;
                        continue;
                    }
                    return render_fail(e, "invalid skinned shadow pose");
                }
                for(uint32_t tile=0;tile<s->tiles;++tile){
                    if(!(mask&(1u<<tile)))continue;
                    if(skinned_count[tile]==s->max_skinned)
                        return render_fail(e,"skinned shadow scratch limit");
                    ++skinned_count[tile];
                }
                skin_mix = skin->mix;
            } else if (skin)
                return render_fail(e, "skin component on rigid shadow mesh");
            if (count == s->max)
                return render_fail(e, "shadow scratch limit");
            s->keys[count] = {const_cast<Mesh3D *>(mesh),
                              count,
                              m.frame_a,
                              m.frame_b,
                              palette ? 0.0f : m.frame_mix,
                              alpha_texture,
                              alpha_cutoff,
                              alpha_tint,
                              bend,
                              palette,
                              skin_a,
                              skin_b,
                              skin_mix,
                              mask};
            memcpy(s->instances[count++].transform, mat.values, sizeof(mat.values));
        }
    }
    if (status != ecs::ECS_END)
        return render_fail(e, "stale shadow mesh query");
    sorted=algorithm::group_sort(
        s->keys,count,[](const ShadowKey &a,const ShadowKey &b){return compare(a,b);});
    return true;
}
static bool draw_tile(ShadowPass *s,const Matrix4 &vp,uint32_t tile,uint32_t count,bool sorted,
                      graphics::RenderError *e,double visual_seconds,const PbrWind *wind) {
    const uint8_t bit=uint8_t(1u<<tile);
    if (!gl_begin(e))
        return false;
    SavedState state{};
    if (!save_state(state, e))
        return false;
    setup(s->target, state, int(tile), int(s->tiles));
    bool ok = gl_ok(e, "shadow depth target setup");
    if (ok) {
        glUseProgram(s->program.id);
        glUniformMatrix4fv(s->program.light_vp, 1, GL_FALSE, vp.values);
        glUniform1i(s->program.albedo, 0);
        glUniform1i(s->program.palette, 10);
        glActiveTexture(GL_TEXTURE0);
        ok = gl_ok(e, "shadow projection");
    }
    const float identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (uint32_t i = 0; ok && i < count;) {
        auto &key = s->keys[i];
        uint32_t end = i + 1;
        while (end < count && !compare(key, s->keys[end]))
            ++end;
        uint32_t first=i,selected=end-i;
        if(s->tiles>1){
            selected=0;
            for(uint32_t j=i;j<end;++j){
                if(!(s->keys[j].tiles&bit))continue;
                if(!selected)first=j;
                ++selected;
            }
        }
        if(!selected){i=end;continue;}
        const bool skinned = key.palette != nullptr;
        const bool instanced = skinned || selected > 1;
        ok = mesh_select_frames(key.mesh, key.frame_a, key.frame_b, e);
        if (ok && instanced) {
            if (skinned) {
                auto *batch = static_cast<SkinInstance3D *>(s->batch);
                uint32_t n=0;
                for(uint32_t j=first;j<end;++j){
                    const auto &k=s->keys[j];
                    if(k.tiles&bit)batch[n++]={s->instances[k.index],k.skin_a,k.skin_b,k.skin_mix};
                }
                ok=mesh_upload_skin_instances(key.mesh,batch,selected,graphics::BufferUsage::stream,e);
            }else if(sorted||selected!=end-i){
                auto *batch=static_cast<Instance3D *>(s->batch);
                uint32_t n=0;
                for(uint32_t j=first;j<end;++j)
                    if(s->keys[j].tiles&bit)batch[n++]=s->instances[s->keys[j].index];
                ok=mesh_upload_instances(key.mesh,batch,selected,graphics::BufferUsage::stream,e);
            }else
                ok=mesh_upload_instances(key.mesh,s->instances+i,selected,graphics::BufferUsage::stream,e);
        }
        if (!ok)
            break;
        glUniformMatrix4fv(s->program.model, 1, GL_FALSE,
                           instanced ? identity : s->instances[s->keys[first].index].transform);
        glUniform1i(s->program.skin_enabled, skinned);
        if (skinned) {
            glActiveTexture(GL_TEXTURE10);
            glBindTexture(GL_TEXTURE_BUFFER, key.palette->texture);
            glActiveTexture(GL_TEXTURE0);
        }
        glUniform1f(s->program.mix, key.mix);
        glUniform1i(s->program.instanced, instanced);
        glUniform1f(s->program.alpha_cutoff, key.alpha_cutoff);
        glUniform1f(s->program.alpha_tint, key.alpha_tint);
        detail::bend_uniforms(s->program.bend_params,s->program.bend_wave,key.bend,visual_seconds,wind);
        glUniform1i(s->program.textured, key.alpha_texture != 0);
        if (key.alpha_texture)
            glBindTexture(GL_TEXTURE_2D, key.alpha_texture);
        if (instanced)
            mesh_draw_instances(*key.mesh, Primitive::triangles);
        else
            mesh_draw(*key.mesh, Primitive::triangles);
        ok = gl_ok(e, "shadow depth draw");
        if (ok) {
            const uint64_t triangles=detail::mesh_triangle_count(*key.mesh);
            if(triangles>(UINT64_MAX-s->stats.triangles)/selected)
                ok=render_fail(e,"shadow atlas triangle statistics overflow");
            else if(add_visits(s->stats.draw_calls,1,e)&&add_visits(s->stats.submitted,selected,e))
                s->stats.triangles+=triangles*selected;
            else ok=false;
        }
        i = end;
    }
    // Preserve original operation diagnostic on failure unless restoration
    // also fails, which is more important for the caller's next pass.
    const bool restored = restore(state, e);
    if (!ok || !restored)
        return false;
    return true;
}
bool shadow_draw(ShadowPass *s, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity light,
                 const ShadowView &view, graphics::RenderError *e,double visual_seconds,const PbrWind *wind) {
    Vec3 direction{};
    if (!begin_draw(s,w,ids,light,&direction,e,visual_seconds,wind)) return false;
    Matrix4 vp{};
    if (s->tiles != 1 || !shadow_view_projection(&vp,direction,view,s->target.height))
        return render_fail(e,"invalid single shadow volume or atlas");
    uint32_t count{};
    bool sorted{};
    if(!collect_casters(s,w,ids,&vp,count,sorted,e)||
        !draw_tile(s,vp,0,count,sorted,e,visual_seconds,wind))return false;
    s->result = {};
    s->result.target = &s->target;
    memcpy(s->result.view_projection,vp.values,sizeof(vp.values));
    s->result.bias = view.bias;
    s->ready = true;
    return true;
}
bool shadow_draw_cascades(ShadowPass *s, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity light,
                          const View3D &camera,const CascadeShadowView &view,graphics::RenderError *e,
                          double visual_seconds,const PbrWind *wind) {
    Vec3 direction{};
    if (!begin_draw(s,w,ids,light,&direction,e,visual_seconds,wind)) return false;
    if (s->tiles < 2 || s->tiles != view.count ||
        !shadow_cascade_fit(&s->cascades,camera,direction,view,s->target.height))
        return render_fail(e,"invalid cascaded shadow volume or atlas");
    uint32_t count{};
    bool sorted{};
    if(!collect_casters(s,w,ids,s->cascades.matrices,count,sorted,e))return false;
    for(uint32_t tile=0;tile<s->tiles;++tile)
        if(!draw_tile(s,s->cascades.matrices[tile],tile,count,sorted,e,visual_seconds,wind))return false;
    s->result={};
    s->result.target=&s->target;
    s->result.bias=view.bias;
    s->result.cascades=&s->cascades;
    s->ready=true;
    return true;
}
} // namespace veingine::renderer3d
