#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/texture.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace r = veingine::renderer3d;
namespace a = veingine::assets;
namespace e = veingine::ecs;
namespace s = veingine::scene;
namespace g = veingine::graphics;
namespace p = veingine::platform;
static g::RenderError error{};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "shadow GPU: %s (%s)\n", label, error.message);
        exit(1);
    }
}
static a::AssetHandle quad(a::AssetServer *server, a::AssetTypeId type, const char *key, float size,
                           unsigned frames) {
    r::Vertex3D verts[12]{};
    for (unsigned frame = 0; frame < frames; ++frame) {
        const float h = size * .5f, x = float(frame) * .2f;
        const float p[6][3]{{x - h, 0, -h}, {x - h, 0, h}, {x + h, 0, h},
                            {x - h, 0, -h}, {x + h, 0, h}, {x + h, 0, -h}};
        for (unsigned i = 0; i < 6; ++i)
            verts[frame * 6 + i] = {{p[i][0], p[i][1], p[i][2]}, {1, 1, 1}, {0, 1, 0}};
    }
    unsigned char bytes[16 + sizeof(verts)]{};
    const size_t n = a::mesh_asset_size(6, frames, 0, false);
    a::AssetHandle handle{};
    check(n <= sizeof(bytes) && a::mesh_asset_encode(bytes, n, verts, 6, frames, nullptr, 0, false) &&
              a::asset_request_memory(server, type, key, 0, bytes, n, &handle) == a::ASSET_OK,
          "request quad mesh");
    const auto started = SDL_GetTicks();
    while (SDL_GetTicks() - started < 3000) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, handle, &info) == a::ASSET_OK, "mesh info");
        if (!info.pending) {
            check(info.state == a::ASSET_READY, "mesh uploaded");
            return handle;
        }
        SDL_Delay(1);
    }
    check(false, "mesh timeout");
    return {};
}
static void wait_asset(a::AssetServer *server, a::AssetHandle handle) {
    const auto started = SDL_GetTicks();
    while (SDL_GetTicks() - started < 3000) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, handle, &info) == a::ASSET_OK, "asset info");
        if (!info.pending) {
            check(info.state == a::ASSET_READY, "asset resident");
            return;
        }
        SDL_Delay(1);
    }
    check(false, "asset timeout");
}
static a::AssetHandle cutout_mesh(a::AssetServer *server, a::AssetTypeId type) {
    const r::TexturedVertex3D verts[]{{{{-.45f, 0, -.45f}, {1, 1, 1}, {0, 1, 0}}, {0, 0}},
                                      {{{-.45f, 0, .45f}, {1, 1, 1}, {0, 1, 0}}, {0, 1}},
                                      {{{.45f, 0, .45f}, {1, 1, 1}, {0, 1, 0}}, {1, 1}},
                                      {{{-.45f, 0, -.45f}, {1, 1, 1}, {0, 1, 0}}, {0, 0}},
                                      {{{.45f, 0, .45f}, {1, 1, 1}, {0, 1, 0}}, {1, 1}},
                                      {{{.45f, 0, -.45f}, {1, 1, 1}, {0, 1, 0}}, {1, 0}}};
    uint8_t bytes[16 + sizeof(verts)]{};
    const size_t size = a::mesh_asset_size(6, 1, 0, true);
    a::AssetHandle h{};
    check(size <= sizeof(bytes) && a::mesh_asset_encode(bytes, size, verts, 6, 1, nullptr, 0, true) &&
              a::asset_request_memory(server, type, "cutout/mesh.mesh", 0, bytes, size, &h) == a::ASSET_OK,
          "cutout mesh");
    wait_asset(server, h);
    return h;
}
static a::AssetHandle skin_mesh(a::AssetServer *server, a::AssetTypeId type) {
    const float xy[6][2]{{-.45f, -.45f}, {-.45f, .45f}, {.45f, .45f},
                         {-.45f, -.45f}, {.45f, .45f},  {.45f, -.45f}};
    a::SkinnedMeshVertex vertices[6]{};
    for (unsigned i = 0; i < 6; ++i)
        vertices[i] = {{{{xy[i][0], 0, xy[i][1]}, {1, 1, 1}, {0, 1, 0}}, {0, 0}}, {0, 0, 0, 0}, {1, 0, 0, 0}};
    uint8_t bind[skeleton_fixture::record]{};
    skeleton_fixture::layout(bind);
    uint8_t bytes[24+sizeof(bind)+sizeof(vertices)]{};
    a::AssetHandle h{};
    check(a::skinned_mesh_asset_encode(bytes, sizeof(bytes), vertices,6,nullptr,0,1,{bind,sizeof(bind)})&&
              a::asset_request_memory(server, type, "skinned/quad.skmesh", 0, bytes, sizeof(bytes), &h) ==
                  a::ASSET_OK,
          "skinned quad");
    wait_asset(server, h);
    return h;
}
static a::AssetHandle skin_palette(a::AssetServer *server, a::AssetTypeId type) {
    // One joint, two authored affine baked frames. Frame1 moves +0.8m X.
    uint8_t bind[skeleton_fixture::record]{};
    skeleton_fixture::layout(bind);
    uint8_t bytes[20+sizeof(bind)+8+96]{};
    auto *p=skeleton_fixture::rig_header(bytes,bind,1);
    const float identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    a::write_u32_le(p, 2);
    a::write_f32_le(p + 4, 1);
    p += 8;
    for (unsigned f = 0; f < 2; ++f)
        for (unsigned i = 0; i < 12; ++i) {
            a::write_f32_le(p, i == 3 ? .8f * float(f) : identity[i]);
            p += 4;
        }
    a::AssetHandle h{};
    check(a::asset_request_memory(server, type, "skinned/palette", 0, bytes, sizeof(bytes), &h) ==
              a::ASSET_OK,
          "palette asset");
    wait_asset(server, h);
    return h;
}
static a::AssetHandle cutout_texture(a::AssetServer *server, a::AssetTypeId type) {
    uint8_t bytes[16]{};
    a::write_u32_le(bytes, 2);
    a::write_u32_le(bytes + 4, 1);
    const uint8_t rgba[]{255, 255, 255, 0, 255, 255, 255, 255};
    memcpy(bytes + 8, rgba, sizeof(rgba));
    a::AssetHandle h{};
    check(a::asset_request_memory(server, type, "cutout/alpha", 0, bytes, sizeof(bytes), &h) == a::ASSET_OK,
          "cutout texture");
    wait_asset(server, h);
    return h;
}
static a::AssetHandle material_asset(a::AssetServer *server, a::AssetTypeId type, const char *key,
                                     const r::PbrMaterialAsset &descriptor) {
    const size_t size = r::pbr_material_asset_size();
    auto *bytes = malloc(size);
    a::AssetHandle handle{};
    check(bytes && r::pbr_material_asset_encode(bytes, size, descriptor) &&
              a::asset_request_memory(server, type, key, 0, bytes, size, &handle) == a::ASSET_OK,
          "request material descriptor");
    free(bytes);
    wait_asset(server, handle);
    return handle;
}
static a::AssetHandle array_asset(a::AssetServer *server, a::AssetTypeId type, const char *key,
                                  uint32_t layers) {
    uint8_t pixels[16]{};
    const a::TextureArrayData data{1, 1, layers, 4, pixels, size_t(layers) * 4};
    uint8_t bytes[12 + sizeof(pixels)]{};
    const size_t size = a::texture_array_native_size(1, 1, layers, 4);
    a::AssetHandle handle{};
    check(size <= sizeof(bytes) && a::texture_array_encode_native(data, bytes, size) &&
              a::asset_request_memory(server, type, key, 0, bytes, size, &handle) == a::ASSET_OK,
          "request layer array");
    wait_asset(server, handle);
    return handle;
}
static e::EcsEntity spawn(e::EcsWorld *w, const r::RenderComponents &ids, e::EcsComponent component,
                          const void *value, s::Vec3 translation, s::Quaternion rotation = {0, 0, 0, 1}) {
    e::EcsEntity entity{};
    s::Transform t{};
    t.translation = translation;
    t.rotation = rotation;
    check(e::ecs_spawn(w, {&component, 1}, &entity) == e::ECS_OK &&
              e::ecs_set(w, entity, component, value) == e::ECS_OK &&
              e::ecs_set(w, entity, ids.scene.local, &t) == e::ECS_OK,
          "ECS entity");
    return entity;
}
static float depth_at(const r::DirectionalShadow &shadow, r::Vec3 p, unsigned tile=0) {
    r::Matrix4 vp{};
    check(!shadow.cascades||tile<shadow.cascades->count,"depth sample tile range");
    memcpy(vp.values,shadow.cascades?shadow.cascades->matrices[tile].values:shadow.view_projection,sizeof(vp.values));
    const int width=shadow.cascades?shadow.target->height:shadow.target->width;
    r::ScreenPoint3D pt{};
    check(r::project3d(&pt, vp, p, float(width), float(shadow.target->height)),
          "project shadow sample");
    glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow.target->framebuffer);
    float depth = 0;
    glReadPixels(int(pt.x)+int(tile)*width, shadow.target->height - 1 - int(pt.y), 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT,
                 &depth);
    check(glGetError() == GL_NO_ERROR, "depth readback");
    return depth;
}
static void color_at(const g::RenderTarget &target, const r::Matrix4 &vp, r::Vec3 p, uint8_t pixel[4]) {
    r::ScreenPoint3D pt{};
    check(r::project3d(&pt, vp, p, float(target.width), float(target.height)), "project color sample");
    check(g::read_rgba({int(pt.x), target.height - 1 - int(pt.y), 1, 1}, pixel, 4, &error), "color readback");
}
int main() {
    p::Window window{};
    p::WindowError we{};
    check(p::window_open(&window, {"Directional shadow regression", 256, 256, 3, 3, 0, true, false}, &we),
          we.message);
    auto *server = a::asset_server_create({nullptr, 24, 8, 4, 1, 128, 1024 * 1024, 4 * 1024 * 1024, 4096});
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable};
    g::TextureAssetSettings texture_settings{g::TextureFormat::rgba8, g::TextureFilter::nearest};
    g::TextureAssetSettings srgb_settings{g::TextureFormat::srgb8_alpha8, g::TextureFilter::nearest};
    a::AssetTypeId mesh_type{}, texture_type{}, material_type{}, srgb_array_type{}, linear_array_type{},
        srgb_type{}, palette_type{};
    check(
        server &&
            a::asset_register(server, r::mesh_file_asset_loader(&mesh_settings), &mesh_type) == a::ASSET_OK &&
            a::asset_register(server, r::skin_palette_asset_loader(), &palette_type) == a::ASSET_OK &&
            a::asset_register(server, g::texture_asset_loader(&texture_settings), &texture_type) ==
                a::ASSET_OK &&
            a::asset_register(server, r::pbr_material_asset_loader(), &material_type) == a::ASSET_OK &&
            a::asset_register(server, g::texture_asset_loader(&srgb_settings), &srgb_type) == a::ASSET_OK &&
            a::asset_register(server, g::texture_array_asset_loader(&srgb_settings), &srgb_array_type) ==
                a::ASSET_OK &&
            a::asset_register(server, g::texture_array_asset_loader(&texture_settings), &linear_array_type) ==
                a::ASSET_OK,
        "assets");
    const auto floor = quad(server, mesh_type, "floor.mesh", 6, 1);
    const auto blocker = quad(server, mesh_type, "blocker.mesh", .9f, 2);
    r::PbrMaterialAsset absent_dependency{};
    absent_dependency.albedo = floor; // deliberately not a texture
    const auto material = material_asset(server, material_type, "material/missing", absent_dependency);
    r::PbrMaterialAsset layered{};
    layered.layer_blend.enabled = true;
    layered.layer_albedo = floor; // deliberately a mesh, not a texture array
    const auto linear = array_asset(server, linear_array_type, "array/linear", 4);
    const auto gamma = array_asset(server, srgb_array_type, "array/srgb", 4);
    const auto short_array = array_asset(server, linear_array_type, "array/short", 3);
    layered.layer_orm = linear;
    layered.layer_normal = linear;
    const auto missing_array = material_asset(server, material_type, "material/missing-array", layered);
    layered.layer_albedo = gamma;
    layered.layer_normal = short_array;
    const auto invalid_array = material_asset(server, material_type, "material/short-array", layered);
    layered.layer_normal = linear;
    const auto valid_layered = material_asset(server, material_type, "material/valid-layered", layered);
    const auto alpha_mesh = cutout_mesh(server, mesh_type);
    r::PbrMaterialAsset alpha_descriptor{};
    alpha_descriptor.albedo = cutout_texture(server, srgb_type);
    alpha_descriptor.alpha_cutoff = .5f;
    alpha_descriptor.double_sided = true;
    const auto alpha_material =
        material_asset(server, material_type, "material/alpha-cutout", alpha_descriptor);
    r::PbrMaterialAsset bent_descriptor{};
    bent_descriptor.bend={.7f,-1,1,0,1,{1,0}};
    const auto bent_material=material_asset(server,material_type,"material/bend",bent_descriptor);
    const auto skin_geometry = skin_mesh(server, mesh_type);
    const auto palette = skin_palette(server, palette_type);

    auto *world = e::ecs_create({16, 16, 16});
    s::SceneComponents scene{};
    r::RenderComponents ids{};
    auto *hierarchy = s::hierarchy_create(16);
    check(world && hierarchy && s::scene_register(world, &scene) == e::ECS_OK &&
              r::render_register(world, scene, &ids) == e::ECS_OK,
          "world");
    r::MeshRenderer receiver{};
    receiver.mesh = floor;
    const auto floor_entity=spawn(world, ids, ids.mesh, &receiver, {0, 0, 0});
    r::MeshRenderer caster{};
    caster.mesh = blocker;
    caster.frame_a = 0;
    caster.frame_b = 1;
    caster.frame_mix = .5f;
    const auto first = spawn(world, ids, ids.mesh, &caster, {-1, 1, 0});
    const auto second = spawn(world, ids, ids.mesh, &caster, {1, 1, 0});
    spawn(world, ids, ids.mesh, &caster, {100, 1, 0});
    const auto hidden = spawn(world, ids, ids.mesh, &caster, {0, 1, 0});
    s::Visibility invisible{false};
    check(e::ecs_add(world, hidden, scene.visibility, &invisible) == e::ECS_OK, "hidden caster");
    const r::Camera3D camera{1.0f, 1, .1f, 30};
    const float pitch = atan2f(3, 6);
    auto camera_entity =
        spawn(world, ids, ids.camera, &camera, {0, 3, 6}, {-sinf(pitch * .5f), 0, 0, cosf(pitch * .5f)});
    const r::DirectionalLight light{{.85f, .85f, .85f}, {.10f, .10f, .10f}};
    constexpr float half_sqrt = .7071067811865475f;
    auto light_entity = spawn(world, ids, ids.light, &light, {0, 0, 0}, {-half_sqrt, 0, 0, half_sqrt});
    check(s::hierarchy_update(hierarchy, world, scene) == s::HIERARCHY_OK, "scene globals");
    auto *shadow = r::shadow_create(6,128,server,mesh_type,texture_type,&error,material_type,2,6);
    auto *render = r::render_create(6, server, mesh_type, texture_type, material_type);
    r::LitProgram lit{};
    g::RenderTarget target{};
    check(shadow && render && r::lit_program_create(&lit, &error) &&
              g::target_create(&target, 256, 256, true, true, g::TextureFilter::nearest, &error),
          "GPU resources");
    const r::ShadowView view{{0, 0, 0}, 8, 8, 8, .002f, true};
    check(!r::shadow_result(shadow), "unrendered resource invalid");
    // Deliberately hostile caller state: this pass owns its depth settings but
    // must return framebuffer, viewport, shader/mesh bindings and GL state.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.framebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glViewport(3, 4, 50, 60);
    glUseProgram(lit.id);
    GLuint sentinel_vao{}, sentinel_buffer{};
    glGenVertexArrays(1, &sentinel_vao);
    glGenBuffers(1, &sentinel_buffer);
    glBindVertexArray(sentinel_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sentinel_buffer);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_CLIP_DISTANCE0);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_GREATER);
    glClearDepth(.25);
    glDepthRange(.2, .8);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    check(r::shadow_draw(shadow, world, ids, light_entity, view, &error), "directional depth pass");
    const auto *done = r::shadow_result(shadow);
    const auto stats = r::shadow_stats(shadow);
    check(done && done->target->color == 0 && done->target->depth && stats.submitted == 3 &&
              stats.culled == 2 && stats.draw_calls == 2 && stats.unavailable == 0,
          "depth-only output, cull and instance grouping");
    GLint draw_binding{}, read_binding{}, viewport[4]{}, current{}, func{}, mode[2]{}, vao{}, buffer{};
    GLboolean mask{};
    GLdouble clear{}, range[2]{};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_binding);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_binding);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_DEPTH_FUNC, &func);
    glGetIntegerv(GL_POLYGON_MODE, mode);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &mask);
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &clear);
    glGetDoublev(GL_DEPTH_RANGE, range);
    check(draw_binding == int(target.framebuffer) && read_binding == 0 && viewport[0] == 3 &&
              viewport[1] == 4 && viewport[2] == 50 && viewport[3] == 60 && current == int(lit.id) &&
              vao == int(sentinel_vao) && buffer == int(sentinel_buffer) && func == GL_GREATER &&
              mode[0] == GL_LINE && !mask && fabs(clear - .25) < 1e-6 && fabs(range[0] - .2) < 1e-6 &&
              fabs(range[1] - .8) < 1e-6 && !glIsEnabled(GL_DEPTH_TEST) && glIsEnabled(GL_SCISSOR_TEST) &&
              glIsEnabled(GL_CULL_FACE) && glIsEnabled(GL_RASTERIZER_DISCARD) &&
              glIsEnabled(GL_CLIP_DISTANCE0),
          "caller GL state restored");
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteVertexArrays(1, &sentinel_vao);
    glDeleteBuffers(1, &sentinel_buffer);
    glDisable(GL_CLIP_DISTANCE0);
    glDisable(GL_RASTERIZER_DISCARD);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDepthRange(0, 1);
    glClearDepth(1);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_DEPTH_TEST);
    const float occluded_depth = depth_at(*done, {-.9f, 0, .2f}), plain_depth = depth_at(*done, {0, 0, 1.5f}),
                clear_depth = depth_at(*done, {3.7f, 0, 3.7f});
    check(occluded_depth < plain_depth - .05f && plain_depth < .99f && clear_depth > .99f,
          "actual depth geometry and untouched texels");
    r::Matrix4 camera_vp{};
    check(r::camera3d_matrix(&camera_vp, {{0, 3, 6}, {0, 0, 0}, {0, 1, 0}, camera.vertical_fov, 1, .1f, 30}),
          "camera projection");
    uint8_t shadowed[4]{}, unshadowed[4]{}, plain_shadow[4]{}, plain_lit[4]{};
    auto color_pass = [&](const r::DirectionalShadow *resource, uint8_t shadow_pixel[4],
                          uint8_t lit_pixel[4]) {
        g::target_bind(&target);
        glViewport(0, 0, 256, 256);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(render, world, ids, camera_entity, light_entity, lit, resource, &error),
              "color pass");
        color_at(target, camera_vp, {-.9f, 0, .2f}, shadow_pixel);
        color_at(target, camera_vp, {0, 0, 1.5f}, lit_pixel);
    };
    color_pass(done, shadowed, plain_shadow);
    color_pass(nullptr, unshadowed, plain_lit);
    check(int(unshadowed[0]) - int(shadowed[0]) > 15 && abs(int(plain_lit[0]) - int(plain_shadow[0])) <= 2,
          "shadow darkens actual receiver only, unoccluded receiver unchanged");
    // Actual two-slice depth atlas, near and far receivers cast by separate
    // resident ECS meshes. Existing single pass remains independent.
    auto *atlas=r::shadow_create(6,128,server,mesh_type,texture_type,&error,material_type,2,6,2);
    check(atlas&&r::shadow_stats(atlas).allocated_bytes==stats.allocated_bytes,"atlas shares bounded CPU staging");
    check(!r::shadow_create(6,INT32_MAX,server,mesh_type,texture_type,&error,material_type,2,6,2),
        "atlas size overflow refused");
    const r::View3D atlas_camera{{0,3,6},{0,0,0},{0,1,0},camera.vertical_fov,1,.1f,30};
    r::CascadeShadowView cascades{2,{6.7f,14},4,.3f,.002f,true};
    s::Transform moved{};
    moved.translation={-1,1,1.8f};
    check(e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK,"move near caster");
    moved.translation={1,1,-1.8f};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
        s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"move far caster");
    glScissor(7,11,19,23);glEnable(GL_SCISSOR_TEST);
    check(r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error),"actual atlas pass");
    GLint scissor[4]{};
    glGetIntegerv(GL_SCISSOR_BOX,scissor);
    check(glIsEnabled(GL_SCISSOR_TEST)&&scissor[0]==7&&scissor[1]==11&&scissor[2]==19&&scissor[3]==23,
        "atlas restores caller scissor box and enable");
    glDisable(GL_SCISSOR_TEST);
    const auto *atlas_result=r::shadow_result(atlas);
    check(atlas_result&&atlas_result->cascades&&atlas_result->target->width==256&&atlas_result->target->height==128&&
        r::shadow_stats(atlas).submitted>=4&&r::shadow_stats(atlas).triangles==2*r::shadow_stats(atlas).submitted,
        "actual atlas tiles and aggregated triangle counters");
    float tile_depth[128*128];
    glBindFramebuffer(GL_READ_FRAMEBUFFER,atlas_result->target->framebuffer);
    for(int i=0;i<2;++i){
        glReadPixels(i*128,0,128,128,GL_DEPTH_COMPONENT,GL_FLOAT,tile_depth);
        unsigned occupied=0,empty=0;
        for(float depth:tile_depth){occupied+=depth<.999f;empty+=depth==1;}
        check(occupied&&empty,"each actual tile has geometry and clear depth");
    }
    auto atlas_color=[&](const r::DirectionalShadow *resource,uint8_t near_pixel[4],uint8_t far_pixel[4]){
        g::target_bind(&target);glViewport(0,0,256,256);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(render,world,ids,camera_entity,light_entity,lit,resource,&error),"atlas color pass");
        color_at(target,camera_vp,{-.9f,0,2.0f},near_pixel);
        color_at(target,camera_vp,{1.1f,0,-1.6f},far_pixel);
    };
    uint8_t near_lit[4],far_lit[4],near_shadow[4],far_shadow[4];
    atlas_color(nullptr,near_lit,far_lit);
    auto filtered=*atlas_result;
    filtered.pcf_radius=1;
    atlas_color(&filtered,near_shadow,far_shadow);
    fprintf(stderr,"atlas near %u -> %u far %u -> %u\n",near_lit[0],near_shadow[0],far_lit[0],far_shadow[0]);
    check(int(near_lit[0])-near_shadow[0]>15&&int(far_lit[0])-far_shadow[0]>15,
        "near/far shadow from actual different tiles");
    filtered.receiver_plane={.005f,.5f,true};
    atlas_color(&filtered,near_shadow,far_shadow);
    check(int(near_lit[0])-near_shadow[0]>15&&int(far_lit[0])-far_shadow[0]>15,
        "world receiver bias retains actual near and far shadows");
    // Genuine orthographic camera with the same near/far receivers.
    // Refit both native tiles (including an actual overlap) and sample
    // the rendered color at the corresponding world-space points.
    auto ortho_camera=camera;ortho_camera.vertical_fov=0;ortho_camera.orthographic_height=8;
    auto ortho_atlas=atlas_camera;ortho_atlas.vertical_fov=0;ortho_atlas.orthographic_height=8;
    auto ortho_cascades=cascades;ortho_cascades.transition_fraction=.15f;
    const auto perspective_vp=camera_vp;
    check(e::ecs_set(world,camera_entity,ids.camera,&ortho_camera)==e::ECS_OK&&
          r::camera3d_matrix(&camera_vp,ortho_atlas)&&
          r::shadow_draw_cascades(atlas,world,ids,light_entity,ortho_atlas,ortho_cascades,&error),
          "actual orthographic overlap atlas");
    auto ortho_filtered=*r::shadow_result(atlas);ortho_filtered.pcf_radius=1;
    atlas_color(nullptr,near_lit,far_lit);
    atlas_color(&ortho_filtered,near_shadow,far_shadow);
    printf("ortho atlas near %u -> %u far %u -> %u\n",near_lit[0],near_shadow[0],far_lit[0],far_shadow[0]);
    check(int(near_lit[0])-near_shadow[0]>15&&int(far_lit[0])-far_shadow[0]>15,
          "orthographic real near/far shadow from two actual tiles");
    check(e::ecs_set(world,camera_entity,ids.camera,&camera)==e::ECS_OK&&
          r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error),
          "restore perspective atlas");
    camera_vp=perspective_vp;
    const auto pbr_receiver=material_asset(server,material_type,"material/atlas-receiver",{});
    auto pbr_floor=receiver;pbr_floor.material=pbr_receiver;
    // Actual oblique receiver triangle, no other caster. Compare a grid
    // spanning both depth slices to the true unshadowed reference; fixed
    // low normalized bias creates false self-occlusion on this same floor.
    const float slope=.6f;
    s::Transform tilted{};
    tilted.rotation={0,0,sinf(slope*.5f),cosf(slope*.5f)};
    check(e::ecs_set(world,floor_entity,scene.local,&tilted)==e::ECS_OK&&
          e::ecs_add(world,first,scene.visibility,&invisible)==e::ECS_OK&&
          e::ecs_add(world,second,scene.visibility,&invisible)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"actual tilted floor fixture");
    auto floor_point=[&](float x,float z){return r::Vec3{x*cosf(slope),x*sinf(slope),z};};
    constexpr unsigned side=256;
    uint8_t reference[side*side*4],legacy[side*side*4],corrected[side*side*4];
    auto read_plane=[&](const r::DirectionalShadow *resource,uint8_t *pixels){
        g::target_bind(&target);glViewport(0,0,side,side);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(render,world,ids,camera_entity,light_entity,lit,resource,&error)&&
              g::read_rgba({0,0,side,side},pixels,sizeof(reference),&error),"read actual receiver image");
    };
    auto pixel_index=[&](float x,float z){
        r::ScreenPoint3D pt{};
        check(r::project3d(&pt,camera_vp,floor_point(x,z),float(side),float(side))&&
              pt.x>=0&&pt.x<side&&pt.y>=0&&pt.y<side,"actual receiver sample in frame");
        return 4*(size_t(side-1-unsigned(pt.y))*side+unsigned(pt.x));
    };
    auto compare_plane=[&](uint32_t radius,const char *label){
        unsigned before=0,after=0,near_count=0,far_count=0;
        uint64_t before_error=0,after_error=0;
        for(int x=-10;x<=10;++x)for(int z=-10;z<=10;++z){
            const auto idx=pixel_index(.16f*x,.16f*z);
            check(reference[idx]>20,"actual lit sloped receiver pixel");
            const int d0=abs(int(reference[idx])-int(legacy[idx])),d1=abs(int(reference[idx])-int(corrected[idx]));
            before+=d0>4;after+=d1>4;before_error+=d0;after_error+=d1;
            const auto p=floor_point(.16f*x,.16f*z);
            const auto &metadata=*r::shadow_result(atlas)->cascades;
            const float depth=(p.x-metadata.eye.x)*metadata.forward.x+(p.y-metadata.eye.y)*metadata.forward.y+
                              (p.z-metadata.eye.z)*metadata.forward.z;
            if(depth<=metadata.far_depth[0])++near_count;else ++far_count;
        }
        printf("receiver plane %s radius=%u near=%u far=%u false pixels %u -> %u error %llu -> %llu\n",
            label,radius,near_count,far_count,before,after,(unsigned long long)before_error,(unsigned long long)after_error);
        check(near_count&&far_count&&before>100&&after<=5&&after_error<before_error/20,
              "per-texel correction removes false actual self-shadow across slices");
    };
    auto tilted_view=cascades;tilted_view.bias=.00001f;
    check(r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,tilted_view,&error),"sloped actual atlas");
    read_plane(nullptr,reference);
    auto plane_shadow=*r::shadow_result(atlas);
    const uint32_t radii[]{0,1,4};
    for(uint32_t radius:radii){
        plane_shadow.pcf_radius=radius;plane_shadow.receiver_plane={};
        read_plane(&plane_shadow,legacy);
        plane_shadow.receiver_plane={.005f,1.f,true};
        read_plane(&plane_shadow,corrected);
        compare_plane(radius,"legacy material");
    }
    check(e::ecs_set(world,floor_entity,ids.mesh,&pbr_floor)==e::ECS_OK&&
          r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,tilted_view,&error),
          "real PBR sloped floor");
    read_plane(nullptr,reference);
    plane_shadow=*r::shadow_result(atlas);plane_shadow.pcf_radius=4;
    read_plane(&plane_shadow,legacy);
    plane_shadow.receiver_plane={.005f,1.f,true};
    read_plane(&plane_shadow,corrected);
    compare_plane(4,"PBR material");
    check(e::ecs_set(world,floor_entity,ids.mesh,&receiver)==e::ECS_OK,"restore legacy material");
    read_plane(nullptr,reference);
    auto single_view=view;single_view.bias=tilted_view.bias;
    check(r::shadow_draw(shadow,world,ids,light_entity,single_view,&error),"actual single map tilted floor");
    auto single_plane=*r::shadow_result(shadow);single_plane.pcf_radius=1;
    read_plane(&single_plane,legacy);
    single_plane.receiver_plane={.005f,1.f,true};
    read_plane(&single_plane,corrected);
    compare_plane(1,"single map");
    // A real receiver crossing both light-depth clip planes. A wide PCF
    // kernel extrapolates some neighboring points beyond the depth volume:
    // these must be lit, not compare against the cleared far-depth value.
    auto thin_view=single_view;thin_view.depth=.8f;
    check(r::shadow_draw(shadow,world,ids,light_entity,thin_view,&error),"actual clipped sloped floor");
    auto thin=*r::shadow_result(shadow);thin.pcf_radius=4;
    thin.receiver_plane={.005f,.5f,true};
    read_plane(&thin,corrected);
    unsigned border_points=0,border_false=0;
    const int signs[]{-1,1};
    for(int sign:signs)for(int x=60;x<=69;++x)for(int z=-8;z<=8;++z){
        const auto idx=pixel_index(sign*.01f*x,.1f*z);
        border_false+=abs(int(reference[idx])-int(corrected[idx]))>4;
        ++border_points;
    }
    printf("receiver plane actual depth clip border %u false pixels of %u\n",border_false,border_points);
    check(!border_false,"plane PCF across both light-depth boundaries stays lit");
    // Real shallow blocker at 4cm above the receiver. Capture its shadow
    // with genuine depth geometry, then hide only the blocker for the color
    // probe so the actual receiver beneath it can be inspected.
    s::Transform shallow=tilted;
    const auto contact=floor_point(-.9f,0);
    shallow.translation={contact.x,contact.y+.04f,contact.z};
    shallow.scale={1,1,1.5f};
    check(e::ecs_remove(world,first,scene.visibility)==e::ECS_OK&&
          e::ecs_set(world,first,scene.local,&shallow)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK&&
          r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,tilted_view,&error)&&
          e::ecs_add(world,first,scene.visibility,&invisible)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"real shallow contact caster");
    plane_shadow=*r::shadow_result(atlas);plane_shadow.pcf_radius=0;
    plane_shadow.receiver_plane={.005f,1.f,true};
    read_plane(&plane_shadow,corrected);
    const auto contact_index=pixel_index(-.8f,0);
    printf("receiver plane shallow contact %u -> %u\n",reference[contact_index],corrected[contact_index]);
    check(int(reference[contact_index])-corrected[contact_index]>20,"4cm actual contact shadow survives");
    unsigned contact_near=0,contact_far=0;
    int darkest=255,brightest=0;
    const auto &contact_cascades=*plane_shadow.cascades;
    for(int z=-12;z<=16;++z){
        const float local_z=.025f*z;
        const auto idx=pixel_index(-.8f,local_z);
        const auto point=floor_point(-.8f,local_z);
        const float depth=(point.x-contact_cascades.eye.x)*contact_cascades.forward.x+
                          (point.y-contact_cascades.eye.y)*contact_cascades.forward.y+
                          (point.z-contact_cascades.eye.z)*contact_cascades.forward.z;
        if(depth<=contact_cascades.far_depth[0])++contact_near;else ++contact_far;
        check(int(reference[idx])-corrected[idx]>20,"4cm contact survives across actual split");
        if(corrected[idx]<darkest)darkest=corrected[idx];
        if(corrected[idx]>brightest)brightest=corrected[idx];
    }
    printf("receiver plane actual contact split sweep %u near/%u far, brightness %d..%d\n",
           contact_near,contact_far,darkest,brightest);
    check(contact_near&&contact_far&&brightest-darkest<=2,"actual hard contact continuous across split fixture");
    // Actual moving shallow blocker, two different texel footprints.
    // Probe on either side of the real split within +/-4cm camera depth.
    // Both maps are rendered from ECS geometry in every case.
    auto overlap_view=tilted_view;overlap_view.transition_fraction=.15f;

    const auto probe_caster=[&](const r::CascadeShadowView &settings,uint8_t *pixels,uint32_t radius){
        check(e::ecs_remove(world,first,scene.visibility)==e::ECS_OK&&
              e::ecs_set(world,first,scene.local,&shallow)==e::ECS_OK&&
              s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK&&
              r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,settings,&error)&&
              e::ecs_add(world,first,scene.visibility,&invisible)==e::ECS_OK&&
              s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"actual moving overlap caster");
        auto sample=*r::shadow_result(atlas);sample.pcf_radius=radius;
        sample.receiver_plane={.005f,1.f,true};
        read_plane(&sample,pixels);
    };
    const bool pbr_modes[]{false,true};
    const float fractions[]{.075f,.15f};
    for(float fraction:fractions){
        overlap_view.transition_fraction=fraction;
        for(bool use_pbr:pbr_modes){
            check(e::ecs_set(world,floor_entity,ids.mesh,use_pbr?&pbr_floor:&receiver)==e::ECS_OK,
                  "actual overlap receiver material");
            uint64_t seam_sum[2]{};
            unsigned seam_max[2]{},seam_count=0;
            for(int motion=-2;motion<=2;++motion){
                const float local_x=-.9f+.07f*motion;
                const auto center=floor_point(local_x,0);
                shallow.translation={center.x,center.y+.04f,center.z};
                probe_caster(tilted_view,legacy,4);
                probe_caster(overlap_view,corrected,4);
                const auto &metadata=*r::shadow_result(atlas)->cascades;
                check(metadata.blend_depths[0][0]<metadata.far_depth[0]&&metadata.blend_depths[0][1]>metadata.far_depth[0],
                      "actual overlapping fitted depth");
                for(int x=-16;x<=16;++x){
                    const float xx=local_x+.04f*x;
                    const auto point=floor_point(xx,0);
                    const float depth=(point.x-metadata.eye.x)*metadata.forward.x+
                        (point.y-metadata.eye.y)*metadata.forward.y+(point.z-metadata.eye.z)*metadata.forward.z;
                    const float z0=(metadata.far_depth[0]-.04f-depth)/metadata.forward.z;
                    const float z1=(metadata.far_depth[0]+.04f-depth)/metadata.forward.z;
                    const auto i0=pixel_index(xx,z0),i1=pixel_index(xx,z1);
                    const unsigned steps[]{unsigned(abs(int(legacy[i0])-int(legacy[i1]))),
                                           unsigned(abs(int(corrected[i0])-int(corrected[i1])))};
                    for(unsigned mode=0;mode<2;++mode){
                        seam_sum[mode]+=steps[mode];if(steps[mode]>seam_max[mode])seam_max[mode]=steps[mode];
                    }
                    ++seam_count;
                }
            }
            printf("moving real soft shadow split fraction %.3f %s %u sample pairs, total brightness jump %llu -> %llu, max %u -> %u\n",
                   fraction,use_pbr?"PBR":"legacy",seam_count,(unsigned long long)seam_sum[0],(unsigned long long)seam_sum[1],seam_max[0],seam_max[1]);
            check(seam_sum[0]>100&&seam_sum[1]<seam_sum[0]*.7&&seam_max[1]<seam_max[0],
                  "actual soft transition reduces split discontinuity");
        }
    }
    check(e::ecs_set(world,floor_entity,ids.mesh,&receiver)==e::ECS_OK,"restore actual legacy receiver");
    // Contact still dark with hard sampling in the actual blended volume.
    probe_caster(overlap_view,corrected,0);
    check(int(reference[pixel_index(-.66f,0)])-corrected[pixel_index(-.66f,0)]>20,
          "actual blended contact survives");
    auto malformed_overlap=*r::shadow_result(atlas)->cascades;
    malformed_overlap.blend_depths[0][1]=malformed_overlap.far_depth[1];
    auto bad_overlap=*r::shadow_result(atlas);bad_overlap.cascades=&malformed_overlap;
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&bad_overlap,&error),
          "borrowed overlap escapes next slice rejected");
    malformed_overlap=*r::shadow_result(atlas)->cascades;
    malformed_overlap.blend_depths[1][0]=1;malformed_overlap.blend_depths[1][1]=2;
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&bad_overlap,&error),
          "last tile cannot blend beyond atlas");
    // Restore the original contact fixture for original receiver regressions.
    shallow.translation={contact.x,contact.y+.04f,contact.z};
    probe_caster(tilted_view,corrected,0);
    plane_shadow=*r::shadow_result(atlas);plane_shadow.receiver_plane={.005f,1.f,true};
    auto malformed_plane=plane_shadow;malformed_plane.receiver_plane.world_bias=NAN;
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&malformed_plane,&error),
          "invalid world bias rejected");
    malformed_plane=plane_shadow;malformed_plane.receiver_plane.max_correction=1e20f;
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&malformed_plane,&error),
          "unrepresentable correction rejected");
    auto nonaffine=*plane_shadow.cascades;
    nonaffine.matrices[0].values[3]=.01f;
    malformed_plane=plane_shadow;malformed_plane.cascades=&nonaffine;
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&malformed_plane,&error),
          "receiver plane rejects nonaffine borrowed projection");
    s::Transform restored_floor{};
    moved.translation={-1,1,1.8f};
    check(e::ecs_set(world,floor_entity,scene.local,&restored_floor)==e::ECS_OK&&
          e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK&&
          e::ecs_remove(world,first,scene.visibility)==e::ECS_OK&&
          e::ecs_remove(world,second,scene.visibility)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"restore actual near/far atlas fixture");
    // A real PBR material uses the same visibility function, with a
    // resident descriptor and one material cache across all atlas tiles.
    check(e::ecs_set(world,floor_entity,ids.mesh,&pbr_floor)==e::ECS_OK&&
        r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
        r::shadow_stats(atlas).material_lookups==1&&r::shadow_stats(atlas).material_resolutions==1,
        "PBR atlas shares one actual material resolution across tiles");
    uint8_t pbr_near_lit[4],pbr_far_lit[4],pbr_near_shadow[4],pbr_far_shadow[4];
    filtered=*r::shadow_result(atlas);filtered.pcf_radius=1;
    atlas_color(nullptr,pbr_near_lit,pbr_far_lit);atlas_color(&filtered,pbr_near_shadow,pbr_far_shadow);
    check(int(pbr_near_lit[0])-pbr_near_shadow[0]>15&&int(pbr_far_lit[0])-pbr_far_shadow[0]>15,
        "PBR receiver samples actual near and far tiles");
    check(e::ecs_set(world,floor_entity,ids.mesh,&receiver)==e::ECS_OK,"restore legacy receiver");
    // All four shader/atlas slots get actual depth rendering; the real
    // near and far floor samples now select the second and third slices.
    auto *four=r::shadow_create(6,128,server,mesh_type,texture_type,&error,material_type,2,6,4);
    const r::CascadeShadowView four_view{4,{4,6.7f,9,14},4,.3f,.002f,true};
    check(four&&r::shadow_draw_cascades(four,world,ids,light_entity,atlas_camera,four_view,&error),
        "actual four-tile atlas");
    auto four_result=*r::shadow_result(four);four_result.pcf_radius=1;
    atlas_color(&four_result,near_shadow,far_shadow);
    check(int(near_lit[0])-near_shadow[0]>15&&int(far_lit[0])-far_shadow[0]>15,
        "actual second and third cascade shader selection");
    auto four_overlap=four_view;four_overlap.transition_fraction=.15f;
    check(r::shadow_draw_cascades(four,world,ids,light_entity,atlas_camera,four_overlap,&error),
          "actual overlapped four-tile atlas");
    four_result=*r::shadow_result(four);four_result.pcf_radius=1;
    four_result.receiver_plane={.005f,.5f,true};
    atlas_color(&four_result,near_shadow,far_shadow);
    check(int(near_lit[0])-near_shadow[0]>15&&int(far_lit[0])-far_shadow[0]>15,
          "actual second and third overlap-capable cascade shadows");
    four_overlap.transition_fraction=.5f;
    check(!r::shadow_draw_cascades(four,world,ids,light_entity,atlas_camera,four_overlap,&error)&&
          !r::shadow_result(four),"invalid transition invalidates actual completed atlas");
    r::shadow_destroy(four);
    // A deliberately adversarial neighboring tile: first is fully lit and
    // second completely occluded. Move the actual near receiver to the
    // first tile's last texel. PCF taps outside its tile must stay lit.
    auto edge=*atlas_result->cascades;
    r::ShadowView edge_view{{-.9f,0,2.0f},32,32,32,.002f,false};
    check(r::shadow_view_projection(&edge.matrices[0],{0,1,0},edge_view,128),"PCF edge projection");
    edge.matrices[0].values[12]+=1-1.f/128;
    g::target_bind(atlas_result->target);
    glDepthMask(GL_TRUE);glEnable(GL_SCISSOR_TEST);
    glScissor(0,0,128,128);glClearDepth(1);glClear(GL_DEPTH_BUFFER_BIT);
    glScissor(128,0,128,128);glClearDepth(0);glClear(GL_DEPTH_BUFFER_BIT);
    glClearDepth(1);glDisable(GL_SCISSOR_TEST);
    filtered.cascades=&edge;filtered.pcf_radius=4;
    atlas_color(&filtered,near_shadow,far_shadow);
    check(abs(int(near_lit[0])-near_shadow[0])<=2&&int(far_lit[0])-far_shadow[0]>15,
        "9x9 atlas PCF at tile boundary never samples dark neighbor");
    filtered.receiver_plane={.005f,.5f,true};
    atlas_color(&filtered,near_shadow,far_shadow);
    check(abs(int(near_lit[0])-near_shadow[0])<=2&&int(far_lit[0])-far_shadow[0]>15,
        "receiver-plane 9x9 PCF never samples the hostile neighboring tile");
    // Supplemental hostile tiles: the blend deliberately samples two
    // independent comparison results. First all-lit tile's edge has only
    // lit/border taps, second all-dark tile's center has only dark taps.
    const r::Vec3 near_point{-.9f,0,2.f};
    const float near_depth=(near_point.x-edge.eye.x)*edge.forward.x+
        (near_point.y-edge.eye.y)*edge.forward.y+(near_point.z-edge.eye.z)*edge.forward.z;
    edge.far_depth[0]=near_depth;
    edge.blend_depths[0][0]=near_depth-.5f;edge.blend_depths[0][1]=near_depth+.5f;
    check(r::shadow_view_projection(&edge.matrices[1],{0,1,0},edge_view,128),"independent dark tile center");
    atlas_color(&filtered,near_shadow,far_shadow);
    // Allow a pixel-center camera-depth displacement from exact 50/50.
    check(near_shadow[0]>110&&near_shadow[0]<160,
          "actual overlapping PCF blends independently isolated comparison results");
    edge.far_depth[0]=edge.near_depth;
    g::target_bind(&target);
    check(!r::render_draw(render,world,ids,camera_entity,light_entity,lit,&filtered,&error),
        "invalid borrowed atlas metadata rejected by color path");
    cascades.far_depth[1]=cascades.far_depth[0];
    check(!r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
        !r::shadow_result(atlas),"failed atlas cannot publish old resource");
    cascades.far_depth[1]=14;
    cascades.far_depth[0]=.5f;
    auto *limited_atlas=r::shadow_create(1,32,server,mesh_type,texture_type,&error,material_type,0,1,2);
    check(limited_atlas&&!r::shadow_draw_cascades(limited_atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
        !r::shadow_result(limited_atlas)&&strstr(error.message,"scratch limit"),
        "bounded union capacity failure never publishes partial atlas");
    r::shadow_destroy(limited_atlas);
    // Two disjoint light volumes, one mesh per tile with the same draw key.
    // A one-caster *union* budget fails before any partial atlas publication;
    // a two-caster budget succeeds with a real singleton draw in each tile.
    const r::View3D disjoint_camera{{0,0,3},{0,0,2},{0,1,0},.2f,1,.1f,30};
    const r::CascadeShadowView disjoint_view{2,{4,30},0,.05f,.002f,true};
    check(e::ecs_add(world,floor_entity,scene.visibility,&invisible)==e::ECS_OK,
          "hide unrelated floor for disjoint atlas");
    moved.translation={0,0,2.5f};
    check(e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK,"move exclusive near caster");
    moved.translation={0,0,-24};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"move exclusive far caster");
    auto *union_atlas=r::shadow_create(2,128,server,mesh_type,texture_type,&error,material_type,0,1,2);
    check(union_atlas&&r::shadow_draw_cascades(union_atlas,world,ids,light_entity,disjoint_camera,disjoint_view,&error),
          "two unique casters fit bounded union");
    const auto union_stats=r::shadow_stats(union_atlas);
    fprintf(stderr,"disjoint atlas: %u submissions, %u culled, %u draws, %llu mesh lookups\n",
            union_stats.submitted,union_stats.culled,union_stats.draw_calls,(unsigned long long)union_stats.mesh_lookups);
    check(union_stats.submitted==2&&union_stats.culled==8&&union_stats.draw_calls==2&&
          !union_stats.unavailable&&union_stats.mesh_lookups==1,
          "one actual traversal and two exclusive singleton draws");
    check(depth_at(*r::shadow_result(union_atlas),{0,0,2.5f},0)<.99f&&
          depth_at(*r::shadow_result(union_atlas),{0,0,-24},1)<.99f,
          "selected singleton transform reaches the actual tile");
    auto *one_caster=r::shadow_create(1,128,server,mesh_type,texture_type,&error,material_type,0,1,2);
    check(one_caster&&!r::shadow_draw_cascades(one_caster,world,ids,light_entity,disjoint_camera,disjoint_view,&error)&&
          !r::shadow_result(one_caster)&&strstr(error.message,"scratch limit"),
          "disjoint tiles require two union slots even though each fits one");
    auto invalid_caster=caster;
    invalid_caster.mesh=alpha_descriptor.albedo; // resident texture is not a mesh
    check(e::ecs_set(world,first,ids.mesh,&invalid_caster)==e::ECS_OK&&
          r::shadow_draw_cascades(one_caster,world,ids,light_entity,disjoint_camera,disjoint_view,&error),
          "unavailable mesh does not consume union capacity");
    const auto unavailable_stats=r::shadow_stats(one_caster);
    check(unavailable_stats.submitted==1&&unavailable_stats.culled==7&&unavailable_stats.unavailable==2&&
          unavailable_stats.draw_calls==1,"missing mesh counted once per tile, actual far singleton retained");
    invalid_caster=caster;
    invalid_caster.albedo=floor; // mesh is not a legacy texture
    check(e::ecs_set(world,first,ids.mesh,&invalid_caster)==e::ECS_OK&&
          r::shadow_draw_cascades(one_caster,world,ids,light_entity,disjoint_camera,disjoint_view,&error),
          "missing dependency skips actual intersected tile only");
    const auto dependency_stats=r::shadow_stats(one_caster);
    check(dependency_stats.submitted==1&&dependency_stats.culled==8&&dependency_stats.unavailable==1&&
          dependency_stats.albedo_lookups==1,"missing albedo preserves per-tile culling and unavailable statistics");
    check(e::ecs_set(world,first,ids.mesh,&caster)==e::ECS_OK&&
          !r::shadow_draw_cascades(one_caster,world,ids,light_entity,disjoint_camera,disjoint_view,&error)&&
          !r::shadow_result(one_caster),"failed retry invalidates previous completed atlas");
    r::shadow_destroy(one_caster);r::shadow_destroy(union_atlas);
    check(e::ecs_remove(world,floor_entity,scene.visibility)==e::ECS_OK,"restore floor visibility");
    cascades.far_depth[0]=6.7f;
    moved.translation={-1,1,0};
    check(e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK,"restore near caster");
    moved.translation={1,1,0};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
        s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"restore far caster");
    auto unavailable = caster;
    unavailable.albedo = floor; // deliberately wrong asset type: no color material is available
    check(e::ecs_set(world, first, ids.mesh, &unavailable) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).unavailable == 1 && r::shadow_stats(shadow).submitted == 2 &&
              fabs(depth_at(*r::shadow_result(shadow), {-.9f, 0, .2f}) - plain_depth) < .01f,
          "unavailable color material does not cast an invisible shadow");
    unavailable = caster;
    unavailable.material = material;
    check(e::ecs_set(world, first, ids.mesh, &unavailable) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).unavailable == 1 && r::shadow_stats(shadow).submitted == 2 &&
              fabs(depth_at(*r::shadow_result(shadow), {-.9f, 0, .2f}) - plain_depth) < .01f,
          "unavailable shared PBR texture does not cast invisible shadow");
    check(e::ecs_set(world,second,ids.mesh,&unavailable)==e::ECS_OK&&
          r::shadow_draw(shadow,world,ids,light_entity,view,&error)&&
          r::shadow_stats(shadow).unavailable==2&&r::shadow_stats(shadow).submitted==1&&
          r::shadow_stats(shadow).material_lookups==1&&r::shadow_stats(shadow).material_resolutions==1&&
          r::shadow_stats(shadow).material_dependency_lookups==1,
          "shared missing material dependency is resolved once in shadow pass");
    check(e::ecs_set(world,second,ids.mesh,&caster)==e::ECS_OK,"restore second caster after unavailable material");
    unavailable.material = missing_array;
    check(e::ecs_set(world, first, ids.mesh, &unavailable) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).unavailable == 1 && r::shadow_stats(shadow).submitted == 2 &&
              fabs(depth_at(*r::shadow_result(shadow), {-.9f, 0, .2f}) - plain_depth) < .01f,
          "unavailable layered PBR array does not cast invisible shadow");
    unavailable.material = invalid_array;
    check(e::ecs_set(world, first, ids.mesh, &unavailable) == e::ECS_OK &&
              !r::shadow_draw(shadow, world, ids, light_entity, view, &error) && !r::shadow_result(shadow),
          "resident array with invalid layer count rejected");
    unavailable.material = valid_layered;
    check(e::ecs_set(world, first, ids.mesh, &unavailable) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).submitted == 3 && r::shadow_stats(shadow).unavailable == 0 &&
              fabs(depth_at(*r::shadow_result(shadow), {-.9f, 0, .2f}) - occluded_depth) < .01f,
          "valid layered caster restores shadow");
    r::MeshRenderer alpha_caster{};
    alpha_caster.mesh = alpha_mesh;
    alpha_caster.material = alpha_material;
    check(e::ecs_set(world, first, ids.mesh, &alpha_caster) == e::ECS_OK &&
              e::ecs_set(world, second, ids.mesh, &alpha_caster) == e::ECS_OK,
          "set cutout instances");
    GLuint saved_texture{};
    glGenTextures(1, &saved_texture);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, saved_texture);
    glActiveTexture(GL_TEXTURE3);
    check(r::shadow_draw(shadow,world,ids,light_entity,view,&error)&&r::shadow_stats(shadow).material_lookups==1&&
          r::shadow_stats(shadow).material_resolutions==1&&r::shadow_stats(shadow).material_dependency_lookups==1,
          "draw alpha casters using one shared material/dependency resolution");
    GLint saved_unit{}, saved_binding{};
    glGetIntegerv(GL_ACTIVE_TEXTURE, &saved_unit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_binding);
    check(saved_unit == GL_TEXTURE3 && GLuint(saved_binding) == saved_texture,
          "restore caller texture state");
    glDeleteTextures(1, &saved_texture);
    const auto *alpha_shadow = r::shadow_result(shadow);
    check(r::shadow_stats(shadow).draw_calls == 2 && r::shadow_stats(shadow).submitted == 3 &&
              fabs(depth_at(*alpha_shadow, {-1.25f, 0, 0}) - plain_depth) < .01f &&
              fabs(depth_at(*alpha_shadow, {-.75f, 0, 0}) - occluded_depth) < .01f &&
              fabs(depth_at(*alpha_shadow, {.75f, 0, 0}) - plain_depth) < .01f &&
              fabs(depth_at(*alpha_shadow, {1.25f, 0, 0}) - occluded_depth) < .01f,
          "instanced cutout preserves transparent holes and opaque depth");
    check(r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
        r::shadow_stats(atlas).material_lookups==1&&r::shadow_stats(atlas).material_resolutions==1,
        "actual cutout atlas shares material dependencies");
    const auto *alpha_atlas=r::shadow_result(atlas);
    const float atlas_plain=depth_at(*alpha_atlas,{0,0,0},1);
    check(fabsf(depth_at(*alpha_atlas,{-1.25f,0,0},1)-atlas_plain)<.01f&&
        depth_at(*alpha_atlas,{-.75f,0,0},1)<atlas_plain-.01f,
        "atlas reproduces actual alpha holes and opaque caster");

    // Blended materials must not leave their opaque silhouette in a depth-only atlas.
    auto glass_descriptor=alpha_descriptor;glass_descriptor.alpha_cutoff=0;glass_descriptor.alpha_blend=true;
    const auto glass_material=material_asset(server,material_type,"material/straight-alpha",glass_descriptor);
    auto glass_caster=alpha_caster;glass_caster.material=glass_material;
    check(e::ecs_set(world,first,ids.mesh,&glass_caster)==e::ECS_OK&&
          r::shadow_draw(shadow,world,ids,light_entity,view,&error)&&
          r::shadow_stats(shadow).submitted==2&&
          fabs(depth_at(*r::shadow_result(shadow),{-.75f,0,0})-plain_depth)<.01f&&
          fabs(depth_at(*r::shadow_result(shadow),{1.25f,0,0})-occluded_depth)<.01f,
          "blended caster skipped; cutout still casts");
    check(r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
          fabsf(depth_at(*r::shadow_result(atlas),{-.75f,0,0},1)-atlas_plain)<.01f,
          "blended caster skipped in cascades");
    check(e::ecs_set(world,first,ids.mesh,&alpha_caster)==e::ECS_OK&&a::asset_release(server,glass_material)==a::ASSET_OK,
          "restore cutout caster");
    auto layered_caster=caster;layered_caster.material=valid_layered;
    check(e::ecs_set(world,second,ids.mesh,&layered_caster)==e::ECS_OK&&
          r::shadow_draw(shadow,world,ids,light_entity,view,&error)&&
          r::shadow_stats(shadow).submitted==3&&r::shadow_stats(shadow).material_lookups==2&&
          r::shadow_stats(shadow).material_resolutions==2&&
          fabs(depth_at(*r::shadow_result(shadow),{-.75f,0,0})-occluded_depth)<.01f,
          "two independent resident PBR materials resolve once in the same shadow pass");
    alpha_caster.tint[3] = .25f;
    check(e::ecs_set(world, second, ids.mesh, &alpha_caster) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).draw_calls == 3 &&
              fabs(depth_at(*r::shadow_result(shadow), {1.25f, 0, 0}) - plain_depth) < .01f &&
              fabs(depth_at(*r::shadow_result(shadow), {-.75f, 0, 0}) - occluded_depth) < .01f,
          "alpha tint separates instance groups and removes fully discarded shadow");
    check(e::ecs_set(world, second, ids.mesh, &caster) == e::ECS_OK, "restore second caster");
    r::MeshRenderer posed{};
    posed.mesh = skin_geometry;
    const r::SkinRenderer pose_a{palette, 0, 1, .5f}, pose_b{palette, 1, 1, 0};
    check(e::ecs_set(world, first, ids.mesh, &posed) == e::ECS_OK &&
              e::ecs_set(world, second, ids.mesh, &posed) == e::ECS_OK &&
              e::ecs_add(world, first, ids.skin, &pose_a) == e::ECS_OK &&
              e::ecs_add(world, second, ids.skin, &pose_b) == e::ECS_OK,
          "skinned ECS casters");
    check(s::hierarchy_update(hierarchy, world, scene) == s::HIERARCHY_OK, "refresh skinned transforms");
    check(r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).draw_calls==2&&r::shadow_stats(shadow).submitted==3&&r::shadow_stats(shadow).palette_lookups==1,
          "different animation frames share one palette draw and lookup");
    auto *limited_skin = r::shadow_create(6, 32, server, mesh_type, texture_type, &error, material_type, 1);
    check(limited_skin && !r::shadow_draw(limited_skin, world, ids, light_entity, view, &error) &&
              !r::shadow_result(limited_skin),
          "explicit skinned caster capacity enforced");
    r::shadow_destroy(limited_skin);
    const auto *posed_shadow = r::shadow_result(shadow);
    check(fabs(depth_at(*posed_shadow, {-1.25f, 0, 0}) - plain_depth) < .01f &&
              fabs(depth_at(*posed_shadow, {-.4f, 0, 0}) - occluded_depth) < .01f &&
              fabs(depth_at(*posed_shadow, {1.0f, 0, 0}) - plain_depth) < .01f &&
              fabs(depth_at(*posed_shadow, {2.0f, 0, 0}) - occluded_depth) < .01f,
          "actual animated shadow geometry matches two offset poses");
    check(r::shadow_draw_cascades(atlas,world,ids,light_entity,atlas_camera,cascades,&error)&&
        r::shadow_stats(atlas).palette_lookups==1,"actual skinned atlas shares palette resolution");
    const auto *skin_atlas=r::shadow_result(atlas);
    check(fabsf(depth_at(*skin_atlas,{-1.25f,0,0},1)-atlas_plain)<.01f&&
        depth_at(*skin_atlas,{-.4f,0,0},1)<atlas_plain-.01f&&
        depth_at(*skin_atlas,{2.0f,0,0},1)<atlas_plain-.01f,
        "atlas casts actual independently animated poses");

    // Skinned asset bind bounds alone are not suitable for animated culling.
    // Fixture geometry spans +/- .45; baked joint translation reaches +.8 X.
    auto bounded_pose=posed;
    bounded_pose.has_bounds=true;
    bounded_pose.bounds={{-.45f,0,-.45f},{1.25f,0,.45f}};
    check(e::ecs_set(world,first,ids.mesh,&bounded_pose)==e::ECS_OK&&
          e::ecs_set(world,second,ids.mesh,&bounded_pose)==e::ECS_OK,"authored full-animation bounds");
    check(e::ecs_add(world,floor_entity,scene.visibility,&invisible)==e::ECS_OK,
          "hide unrelated floor for disjoint skin atlas");
    moved.translation={0,0,2.5f};
    check(e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK,"move exclusive near skin");
    moved.translation={0,0,-24};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"move exclusive far skin");
    auto *skin_budget=r::shadow_create(2,128,server,mesh_type,texture_type,&error,material_type,1,1,2);
    check(skin_budget&&r::shadow_draw_cascades(skin_budget,world,ids,light_entity,disjoint_camera,disjoint_view,&error)&&
          r::shadow_stats(skin_budget).submitted==2&&r::shadow_stats(skin_budget).draw_calls==2&&
          r::shadow_stats(skin_budget).palette_lookups==1,"one skin slot per tile, two unique skins across atlas");
    moved.translation={0,0,2.5f};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK&&
          !r::shadow_draw_cascades(skin_budget,world,ids,light_entity,disjoint_camera,disjoint_view,&error)&&
          !r::shadow_result(skin_budget)&&strstr(error.message,"skinned shadow scratch limit"),
          "same tile exceeds skin slot budget and invalidates atlas");
    r::shadow_destroy(skin_budget);
    moved.translation={-1,1,0};
    check(e::ecs_set(world,first,scene.local,&moved)==e::ECS_OK,"restore near skin");
    moved.translation={1,1,0};
    check(e::ecs_set(world,second,scene.local,&moved)==e::ECS_OK&&
          e::ecs_set(world,first,ids.mesh,&posed)==e::ECS_OK&&
          e::ecs_set(world,second,ids.mesh,&posed)==e::ECS_OK&&
          e::ecs_remove(world,floor_entity,scene.visibility)==e::ECS_OK&&
          s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"restore far skin and floor");
    auto missing_pose = pose_a;
    missing_pose.palette = floor;
    check(e::ecs_set(world, first, ids.skin, &missing_pose) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) &&
              r::shadow_stats(shadow).unavailable == 1,
          "wrong native palette type skips caster");
    auto invalid_pose = pose_a;
    invalid_pose.frame_b = 2;
    check(e::ecs_set(world, first, ids.skin, &invalid_pose) == e::ECS_OK &&
              !r::shadow_draw(shadow, world, ids, light_entity, view, &error) && !r::shadow_result(shadow),
          "invalid palette frame rejects shadow");
    check(e::ecs_remove(world, first, ids.skin) == e::ECS_OK &&
              e::ecs_remove(world, second, ids.skin) == e::ECS_OK &&
              e::ecs_set(world, second, ids.mesh, &caster) == e::ECS_OK &&
              e::ecs_set(world, first, ids.mesh, &caster) == e::ECS_OK &&
              s::hierarchy_update(hierarchy, world, scene) == s::HIERARCHY_OK,
          "restore rigid casters");
    auto bad = caster;
    bad.frame_b = 2;
    check(e::ecs_set(world, first, ids.mesh, &bad) == e::ECS_OK &&
              !r::shadow_draw(shadow, world, ids, light_entity, view, &error) && !r::shadow_result(shadow),
          "invalid frame rejected and stale shadow invalidated");
    check(e::ecs_set(world, first, ids.mesh, &caster) == e::ECS_OK &&
              r::shadow_draw(shadow, world, ids, light_entity, view, &error) && r::shadow_result(shadow),
          "corrected frame restores shadow");
    glEnable(GLenum(0xdead)); // caller error must invalidate the result before changing GL state
    check(!r::shadow_draw(shadow, world, ids, light_entity, view, &error) && !r::shadow_result(shadow) &&
              strstr(error.message, "pending OpenGL") && glGetError() == GL_NO_ERROR,
          "pending caller GL error reported without stale publication");
    check(r::shadow_draw(shadow, world, ids, light_entity, view, &error) && r::shadow_result(shadow),
          "retry after pending error");
    auto bent_caster=caster;bent_caster.material=bent_material;
    check(e::ecs_set(world,first,ids.mesh,&bent_caster)==e::ECS_OK&&
          e::ecs_set(world,second,ids.mesh,&bent_caster)==e::ECS_OK&&
          r::shadow_draw(shadow,world,ids,light_entity,view,&error,.25),
          "draw bend casters at phase A");
    const auto bend_a=depth_at(*r::shadow_result(shadow),{-1.58f,0,0});
    check(r::shadow_stats(shadow).draw_calls==2&&fabs(bend_a-occluded_depth)<.01f&&
          r::shadow_draw(shadow,world,ids,light_entity,view,&error,.75),
          "instanced bend casts moved depth at phase A");
    check(fabs(depth_at(*r::shadow_result(shadow),{-1.58f,0,0})-plain_depth)<.01f&&
          fabs(depth_at(*r::shadow_result(shadow),{-.58f,0,0})-occluded_depth)<.01f,
          "bend shadow actually moves at phase B");
    check(r::shadow_draw(shadow,world,ids,light_entity,view,&error,1.25)&&
          fabs(depth_at(*r::shadow_result(shadow),{-1.58f,0,0})-bend_a)<.001f&&
          !r::shadow_draw(shadow,world,ids,light_entity,view,&error,NAN)&&!r::shadow_result(shadow),
          "periodic bend depth and nonfinite time rejection");
    check(e::ecs_set(world,first,ids.mesh,&caster)==e::ECS_OK&&
          e::ecs_set(world,second,ids.mesh,&caster)==e::ECS_OK,"restore casters before capacity test");
    auto *small = r::shadow_create(1, 32, server, mesh_type, texture_type, &error);
    check(small && !r::shadow_draw(small, world, ids, light_entity, view, &error) && !r::shadow_result(small),
          "bounded scratch rejects overflow");
    r::shadow_destroy(small);
    r::shadow_destroy(atlas);
    r::shadow_destroy(shadow);
    r::render_destroy(render);
    r::lit_program_destroy(&lit);
    g::target_destroy(&target);
    s::hierarchy_destroy(hierarchy);
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
    p::window_close(&window);
    printf("Directional shadow GPU: depth occluded %.4f, floor %.4f; receiver brightness %u -> %u, plain %u "
           "-> %u; %u draws/%u instances; GL state and failures verified.\n",
           occluded_depth, plain_depth, unshadowed[0], shadowed[0], plain_lit[0], plain_shadow[0],
           stats.draw_calls, stats.submitted);
}
