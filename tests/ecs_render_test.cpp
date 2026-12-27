#include "veingine/assets/mesh.hpp"
#include "veingine/assets/texture.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

using namespace veingine::scene;
using namespace veingine::ecs;
using namespace veingine::graphics;
using namespace veingine::platform;
namespace assets = veingine::assets;
namespace renderer2d = veingine::renderer2d;
namespace renderer3d = veingine::renderer3d;
static RenderError error{};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Render ECS: %s (%s)\n", label, error.message);
        exit(1);
    }
}
static void ready(assets::AssetServer *server, assets::AssetHandle h) {
    const auto deadline = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < deadline) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, h, &info) == assets::ASSET_OK, "asset info");
        if (!info.pending) {
            check(info.state == assets::ASSET_READY, "asset ready");
            return;
        }
        SDL_Delay(1);
    }
    check(false, "asset timeout");
}
static EcsEntity spawn(EcsWorld *w, const SceneComponents &ids, EcsComponent type, const void *data,
                       Vec3 pos) {
    EcsEntity e{};
    check(ecs_spawn(w, {&type, 1}, &e) == ECS_OK && ecs_set(w, e, type, data) == ECS_OK,
          "spawn component with required transform");
    auto *t = static_cast<Transform *>(ecs_get(w, e, ids.local));
    check(t && t->scale.x == 1 && t->rotation.w == 1, "default transform");
    t->translation = pos;
    return e;
}
static void pixel(int x, int y, int red, int green, int blue) {
    unsigned char rgba[4]{};
    check(read_rgba({x, y, 1, 1}, rgba, 4, &error), "read pixel");
    check(abs(int(rgba[0]) - red) <= 1 && abs(int(rgba[1]) - green) <= 1 && abs(int(rgba[2]) - blue) <= 1,
          "pixel color");
}
static const char *capture_prefix{};
static void capture_stage(const char *stage){
    if(!capture_prefix)return;
    char path[512]{};
    const int n=snprintf(path,sizeof(path),"%s-%s.rgba",capture_prefix,stage);
    check(n>0&&size_t(n)<sizeof(path),"capture path");
    uint8_t bytes[64*64*4]{};
    check(read_rgba({0,0,64,64},bytes,sizeof(bytes),&error),"capture actual frame");
    FILE *file=fopen(path,"wb");check(file,"open frame capture");
    const auto written=fwrite(bytes,1,sizeof(bytes),file);const int closed=fclose(file);
    check(written==sizeof(bytes)&&!closed,"write frame capture");
}
int main(int argc,char **argv) {
    check(argc==1||argc==2,"optional capture prefix");
    if(argc==2)capture_prefix=argv[1];
    Window window{};
    WindowError we{};
    check(window_open(&window, {"ECS renderer test", 64, 64, 3, 3, 0, true, false}, &we), we.message);
    RenderTarget target{};
    check(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &error), "target");
    auto *world = ecs_create({32, 32, 32});
    SceneComponents scene{};
    renderer2d::RenderComponents ids2{};
    renderer3d::RenderComponents ids3{};
    auto *hierarchy = hierarchy_create(32);
    auto *server = assets::asset_server_create({nullptr, 10, 8, 8, 1, 128, 1 << 20, 2 << 20, 4096});
    TextureAssetSettings texture_settings{TextureFormat::rgba8, TextureFilter::nearest};
    TextureAssetSettings srgb_settings{TextureFormat::srgb8_alpha8, TextureFilter::nearest};
    TextureAssetSettings mask_settings{TextureFormat::mask8, TextureFilter::nearest};
    renderer3d::MeshAssetSettings mesh_settings{BufferUsage::immutable};
    assets::AssetTypeId texture_type{}, mesh_type{}, mesh_file_type{}, material_type{}, srgb_type{},
        mask_type{}, srgb_array_type{}, linear_array_type{};
    check(server &&
              assets::asset_register(server, texture_asset_loader(&texture_settings), &texture_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, renderer3d::mesh_asset_loader(&mesh_settings), &mesh_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, renderer3d::mesh_file_asset_loader(&mesh_settings),
                                     &mesh_file_type) == assets::ASSET_OK &&
              assets::asset_register(server, renderer3d::pbr_material_asset_loader(), &material_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, texture_asset_loader(&srgb_settings), &srgb_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, texture_asset_loader(&mask_settings), &mask_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, texture_array_asset_loader(&srgb_settings), &srgb_array_type) ==
                  assets::ASSET_OK &&
              assets::asset_register(server, texture_array_asset_loader(&texture_settings),
                                     &linear_array_type) == assets::ASSET_OK,
          "asset types");
    check(!renderer2d::render_create(32, server, mesh_type) &&
              !renderer3d::render_create(32, server, texture_type, mesh_type),
          "wrong native asset types");
    const assets::AssetTypeId foreign{0, texture_type.index};
    check(!renderer2d::render_create(32, server, foreign) &&
              !renderer3d::render_create(32, server, mesh_type, foreign),
          "foreign native asset types");
    auto *render2 = renderer2d::render_create(32, server, texture_type);
    check(!renderer3d::render_create(32,server,mesh_type,texture_type,{},0,2),"material cache needs a typed material registry");
    // Ten server slots: collision-free fixture capacity; smaller cache tested below.
    auto *render3 = renderer3d::render_create(32,server,mesh_type,texture_type,material_type,0,10);
    check(world && hierarchy && render2 && render3 && scene_register(world, &scene) == ECS_OK,
          "register scene");
    SceneComponents forged_scene = scene;
    check(ecs_register(world, {sizeof(Transform) * 2, alignof(Transform), ECS_ARCHETYPE},
                       &forged_scene.local) == ECS_OK,
          "forged oversized scene local descriptor");
    const uint32_t registered = ecs_stats(world).components;
    check(renderer2d::render_register(world, forged_scene, &ids2) == ECS_INVALID &&
              renderer3d::render_register(world, forged_scene, &ids3) == ECS_INVALID &&
              ecs_stats(world).components == registered,
          "reject oversized scene default before registration");
    forged_scene = scene;
    forged_scene.global = scene.local;
    check(renderer2d::render_register(world, forged_scene, &ids2) == ECS_INVALID &&
              renderer3d::render_register(world, forged_scene, &ids3) == ECS_INVALID &&
              ecs_stats(world).components == registered,
          "reject duplicate scene descriptors");
    forged_scene = scene;
    check(ecs_register(world, {sizeof(Transform), 1, ECS_ARCHETYPE}, &forged_scene.local) == ECS_OK &&
              renderer2d::render_register(world, forged_scene, &ids2) == ECS_INVALID &&
              renderer3d::render_register(world, forged_scene, &ids3) == ECS_INVALID,
          "reject misaligned scene descriptor");
    check(renderer2d::render_register(world, scene, &ids2) == ECS_OK &&
              renderer3d::render_register(world, scene, &ids3) == ECS_OK,
          "register render components");
    auto bytes = renderer2d::render_stats(render2).allocated_bytes;
    renderer3d::Camera3D c3{1.0f, 1, .1f, 50};
    renderer3d::DirectionalLight light{{1, 1, 1}, {0, 0, 0}};
    auto camera3 = spawn(world, scene, ids3.camera, &c3, {0, 0, 3});
    auto sun = spawn(world, scene, ids3.light, &light, {0, 0, 0});
    renderer3d::LitProgram lit{};
    const renderer3d::Vertex3D verts[]{
        {{-.3f, -.3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},  {{.3f, -.3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{0, .3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},      {{-.5f, -.4f, -.2f}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{.6f, -.4f, .1f}, {.1f, .2f, .9f}, {0, 0, 1}}, {{0, .5f, .3f}, {.1f, .2f, .9f}, {0, 0, 1}}};
    uint8_t mesh_wire[16 + sizeof(verts)]{};
    assets::AssetHandle mesh{};
    check(assets::mesh_asset_encode(mesh_wire, sizeof(mesh_wire), verts, 3, 2, nullptr, 0, false) &&
              assets::asset_request_memory(server, mesh_type, "test/triangle", 0, mesh_wire,
                                           sizeof(mesh_wire), &mesh) == assets::ASSET_OK &&
              renderer3d::lit_program_create(&lit, &error),
          "mesh asset and shader");
    ready(server, mesh);
    const auto *raw = static_cast<const renderer3d::Mesh3D *>(assets::asset_get(server, mesh, mesh_type));
    check(raw && raw->has_bounds && raw->frames == 2 && raw->bounds.min[0] == -.5f &&
              raw->bounds.min[1] == -.4f && raw->bounds.min[2] == -.2f && raw->bounds.max[0] == .6f &&
              raw->bounds.max[1] == .5f && raw->bounds.max[2] == .3f,
          "native bounds include every animation frame");
    assets::AssetHandle native_file{}, obj_file{};
    const char obj[] = "v -2 0 0\nv 3 0 0\nv 0 4 0\nf 1 2 3\n";
    check(assets::asset_request_memory(server, mesh_file_type, "native.mesh", 0, mesh_wire, sizeof(mesh_wire),
                                       &native_file) == assets::ASSET_OK &&
              assets::asset_request_memory(server, mesh_file_type, "import.obj", 0, obj, sizeof(obj) - 1,
                                           &obj_file) == assets::ASSET_OK,
          "format-aware mesh requests");
    ready(server, native_file);
    ready(server, obj_file);
    const auto *native =
        static_cast<const renderer3d::Mesh3D *>(assets::asset_get(server, native_file, mesh_file_type));
    const auto *imported =
        static_cast<const renderer3d::Mesh3D *>(assets::asset_get(server, obj_file, mesh_file_type));
    check(native && native->has_bounds && native->bounds.max[2] == .3f && imported && imported->has_bounds &&
              imported->vertex_count == 3 && imported->bounds.min[0] == -2 && imported->bounds.max[0] == 3 &&
              imported->bounds.max[1] == 4,
          "native and imported assets publish plain Mesh3D bounds");
    check(assets::asset_release(server, native_file) == assets::ASSET_OK &&
              assets::asset_release(server, obj_file) == assets::ASSET_OK,
          "release format-aware assets");
    renderer3d::MeshRenderer m{};
    m.mesh = mesh; // no authored override: cull using native resource bounds
    auto left = spawn(world, scene, ids3.mesh, &m, {-.7f, 0, 0});
    auto right = spawn(world, scene, ids3.mesh, &m, {.7f, 0, 0});
    const auto distant=spawn(world, scene, ids3.mesh, &m, {100, 0, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "transform scene");
    target_bind(&target);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error), "render 3d");
    auto forged3 = ids3;
    forged3.camera = ids3.light;
    check(!renderer3d::render_draw(render3, world, forged3, camera3, sun, lit, nullptr, &error),
          "reject forged render3 component IDs");
    auto stats3 = renderer3d::render_stats(render3);
    check(stats3.submitted==2&&stats3.culled==1&&stats3.draw_calls==1&&stats3.mesh_lookups==1,"3d culling, instancing and exact shared mesh lookup");
    pixel(18, 31, 26, 51, 230);
    pixel(46, 31, 26, 51, 230);
    pixel(32, 31, 0, 0, 0);
    auto *left_material = static_cast<renderer3d::MeshRenderer *>(ecs_get(world, left, ids3.mesh));
    auto *right_material = static_cast<renderer3d::MeshRenderer *>(ecs_get(world, right, ids3.mesh));
    check(left_material && right_material, "PBR material components");
    renderer3d::PbrMaterialAsset descriptor{};
    descriptor.alpha_cutoff = .5f;
    descriptor.double_sided = true;
    const size_t material_size = renderer3d::pbr_material_asset_size();
    auto *material_bytes = static_cast<uint8_t *>(malloc(material_size));
    assets::AssetHandle shared{}, metal{};
    check(material_bytes &&
              renderer3d::pbr_material_asset_encode(material_bytes, material_size, descriptor) &&
              assets::asset_request_memory(server, material_type, "test/shared-material", 0, material_bytes,
                                           material_size, &shared) == assets::ASSET_OK,
          "shared PBR material resource");
    ready(server, shared);
    const auto *resident_masked =
        static_cast<const renderer3d::PbrMaterialAsset *>(assets::asset_get(server, shared, material_type));
    check(resident_masked && resident_masked->alpha_cutoff == .5f && resident_masked->double_sided,
          "shared cutout/two-sided fields round-trip");
    left_material->material = right_material->material = shared;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 2 &&
              renderer3d::render_stats(render3).draw_calls==1&&renderer3d::render_stats(render3).material_lookups==1&&
              renderer3d::render_stats(render3).material_resolutions==1,
          "shared PBR material retains instancing and one resolution");
    auto orthographic_camera=c3;orthographic_camera.vertical_fov=0;orthographic_camera.orthographic_height=2.2f;
    auto *camera_transform=static_cast<Transform *>(ecs_get(world,camera3,scene.local));
    check(camera_transform,"camera transform");
    camera_transform->translation.z=1;
    check(ecs_set(world,camera3,ids3.camera,&orthographic_camera)==ECS_OK&&
          hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"orthographic ECS camera");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).submitted==2&&renderer3d::render_stats(render3).culled==1,
          "orthographic PBR/culling");
    uint8_t ortho_left[4]{},ortho_right[4]{},ortho_offcenter[4]{},fog_left[4]{},fog_right[4]{};
    check(read_rgba({12,31,1,1},ortho_left,4,&error)&&read_rgba({52,31,1,1},ortho_right,4,&error)&&
          read_rgba({9,31,1,1},ortho_offcenter,4,&error)&&
          ortho_left[2]>10&&!memcmp(ortho_left,ortho_right,4)&&!memcmp(ortho_left,ortho_offcenter,4),
          "parallel PBR view vector at different pixels");
    auto fog_light=light;fog_light.environment.fog_density=.8f;
    check(ecs_set(world,sun,ids3.light,&fog_light)==ECS_OK,"orthographic fog setup");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          read_rgba({12,31,1,1},fog_left,4,&error)&&read_rgba({52,31,1,1},fog_right,4,&error)&&
          !memcmp(fog_left,fog_right,4),"parallel fog path same distance");
    for(unsigned i=0;i<3;++i)
        check(abs(int(fog_left[i])-int(float(ortho_left[i])*expf(-.8f)+.5f))<=1,
              "actual orthographic fog follows analytic optical depth");
    capture_stage("ortho-fog");
    camera_transform->translation.z=3;
    check(ecs_set(world,sun,ids3.light,&light)==ECS_OK&&ecs_set(world,camera3,ids3.camera,&c3)==ECS_OK&&
          hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"restore legacy camera/light after ortho");
    right_material->tint[3] = .4f;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error)&&
          renderer3d::render_stats(render3).draw_calls==1&&renderer3d::render_stats(render3).appearance_instances==2,
          "ECS varied tint alpha below shared cutoff in one batch");
    pixel(46, 31, 0, 0, 0);
    capture_stage("alpha");
    right_material->tint[3] = 1;
    // Team tint is irrelevant without a mask and must not split this batch.
    right_material->team_color[0] = 0;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).draw_calls == 1&&renderer3d::render_stats(render3).appearance_instances==0,
          "unmasked team tint needs no appearance stream");
    descriptor.metallic = .9f;
    check(renderer3d::pbr_material_asset_encode(material_bytes, material_size, descriptor) &&
              assets::asset_request_memory(server, material_type, "test/metal-material", 0, material_bytes,
                                           material_size, &metal) == assets::ASSET_OK,
          "distinct PBR material resource");
    ready(server, metal);
    right_material->material = metal;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 2 &&
              renderer3d::render_stats(render3).draw_calls==2&&renderer3d::render_stats(render3).material_lookups==2&&
              renderer3d::render_stats(render3).material_resolutions==2,
          "distinct shared material assets split batches and resolve once each");
    uint8_t expected[64*64*4]{},collision[64*64*4]{};
    check(read_rgba({0,0,64,64},expected,sizeof(expected),&error),"read collision-free materials");
    auto *small_cache=renderer3d::render_create(32,server,mesh_type,texture_type,material_type,0,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(small_cache&&renderer3d::render_draw(small_cache,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(small_cache).material_lookups>2&&
          read_rgba({0,0,64,64},collision,sizeof(collision),&error)&&!memcmp(expected,collision,sizeof(expected)),
          "cache collision may re-resolve but never changes actual pixels");
    renderer3d::render_destroy(small_cache);
    // Same slot/generation, foreign owner must not alias a successful lookup.
    right_material->material=shared;right_material->material.owner^=1;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).submitted==1&&renderer3d::render_stats(render3).unavailable==1&&
          renderer3d::render_stats(render3).material_lookups>=2,"foreign material owner rejected despite same slot/generation");
    pixel(46,31,0,0,0);
    // Successful reload retains the handle but must invalidate the previous pass.
    descriptor.metallic=0;descriptor.alpha_cutoff=.75f;
    check(renderer3d::pbr_material_asset_encode(material_bytes,material_size,descriptor)&&
          assets::asset_reload_memory(server,shared,material_bytes,material_size)==assets::ASSET_OK,"reload shared material");
    ready(server,shared);
    right_material->material=shared;right_material->tint[3]=.6f;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).material_resolutions==1,"same-handle material reload seen next frame");
    pixel(46,31,0,0,0);
    right_material->tint[3]=1;right_material->material=metal;
    descriptor.metallic = 2;
    check(!renderer3d::pbr_material_asset_encode(material_bytes, material_size, descriptor),
          "invalid PBR factor rejected before publication");
    check(assets::asset_release(server, metal) == assets::ASSET_OK, "release material");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 1 &&
              renderer3d::render_stats(render3).unavailable == 1,
          "stale material reference skipped");
    left_material->material=metal;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).submitted==0&&renderer3d::render_stats(render3).unavailable==2&&
          renderer3d::render_stats(render3).material_lookups==1,"repeated unavailable material cached only in this pass");
    descriptor.metallic=0;descriptor.alpha_cutoff=.5f;
    assets::AssetHandle fresh_material{};
    check(renderer3d::pbr_material_asset_encode(material_bytes,material_size,descriptor)&&
          assets::asset_request_memory(server,material_type,"test/fresh-material",0,material_bytes,material_size,&fresh_material)==assets::ASSET_OK&&
          fresh_material.slot==metal.slot&&fresh_material.generation!=metal.generation,"actual material slot reuse");
    free(material_bytes);ready(server,fresh_material);right_material->material=fresh_material;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).submitted==1&&renderer3d::render_stats(render3).unavailable==1&&
          renderer3d::render_stats(render3).material_lookups>=2,"stale and fresh same-slot material cannot alias");
    pixel(18,31,0,0,0);
    check(assets::asset_release(server,fresh_material)==assets::ASSET_OK,"release replacement material");
    left_material->material = right_material->material = {};
    right_material->team_color[0] = 1;
    check(assets::asset_release(server, shared) == assets::ASSET_OK, "release shared material");
    // Actual source-over in a linear target with exact emissive colors.
    // Two objects are intentionally supplied near-first and far-first.
    auto *blend_bytes=static_cast<uint8_t *>(malloc(material_size));
    check(blend_bytes,"blend descriptor allocation");
    renderer3d::PbrMaterialAsset blend{};blend.alpha_blend=true;blend.double_sided=true;
    blend.alpha_cutoff=.5f;check(!renderer3d::pbr_material_asset_encode(blend_bytes,material_size,blend),"blend and cutout exclusive");
    blend.alpha_cutoff=0;blend.encode_srgb=true;check(!renderer3d::pbr_material_asset_encode(blend_bytes,material_size,blend),"blend requires linear output");
    blend.encode_srgb=false;
    assets::AssetHandle red_glass{},blue_glass{},green_solid{};
    blend.emissive[0]=1;
    check(renderer3d::pbr_material_asset_encode(blend_bytes,material_size,blend)&&blend_bytes[0]==7&&
          assets::asset_request_memory(server,material_type,"test/red-glass",0,blend_bytes,material_size,&red_glass)==assets::ASSET_OK,"red glass descriptor");
    ready(server,red_glass);
    assets::AssetInfo red_info{};
    check(assets::asset_info(server,red_glass,&red_info)==assets::ASSET_OK,"glass revision");
    const uint8_t bad_headers[][2]{{6,3},{7,4},{8,3}};
    for(const auto &header:bad_headers){
        blend_bytes[0]=header[0];blend_bytes[8]=header[1];
        check(assets::asset_reload_memory(server,red_glass,blend_bytes,material_size)==assets::ASSET_OK,"queue malformed coverage descriptor");
        ready(server,red_glass);assets::AssetInfo rejected{};
        check(assets::asset_info(server,red_glass,&rejected)==assets::ASSET_OK&&rejected.error.status==assets::ASSET_DECODE&&
              rejected.revision==red_info.revision,"invalid version/flag combinations preserve resident material");
    }
    const auto *glass=static_cast<const renderer3d::PbrMaterialAsset *>(assets::asset_get(server,red_glass,material_type));
    check(glass&&glass->alpha_blend&&glass->double_sided&&!glass->alpha_cutoff,"blend descriptor round-trip");
    blend.emissive[0]=0;blend.emissive[2]=1;
    check(renderer3d::pbr_material_asset_encode(blend_bytes,material_size,blend)&&
          assets::asset_request_memory(server,material_type,"test/blue-glass",0,blend_bytes,material_size,&blue_glass)==assets::ASSET_OK,"blue glass descriptor");
    ready(server,blue_glass);
    blend.alpha_blend=false;blend.emissive[2]=0;blend.emissive[1]=1;
    check(renderer3d::pbr_material_asset_encode(blend_bytes,material_size,blend)&&blend_bytes[0]==6&&
          assets::asset_request_memory(server,material_type,"test/green-solid",0,blend_bytes,material_size,&green_solid)==assets::ASSET_OK,"existing version-six descriptor");
    ready(server,green_solid);free(blend_bytes);
    const auto *solid=static_cast<const renderer3d::PbrMaterialAsset *>(assets::asset_get(server,green_solid,material_type));
    check(solid&&!solid->alpha_blend,"legacy v6 remains unblended");
    const auto set_position=[&](EcsEntity e,Vec3 pos){auto *t=static_cast<Transform *>(ecs_get(world,e,scene.local));check(t,"position");t->translation=pos;};
    set_position(left,{0,0,.25f});set_position(right,{0,0,-.25f});
    left_material->material=red_glass;right_material->material=blue_glass;
    left_material->tint[3]=right_material->tint[3]=.5f;
    auto *distant_mesh=static_cast<renderer3d::MeshRenderer *>(ecs_get(world,distant,ids3.mesh));
    check(distant_mesh,"opaque fixture");distant_mesh->material=green_solid;
    set_position(distant,{0,0,0});
    check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"glass transform update");
    renderer3d::DirectionalLightParams dark{{0,0,1},{0,0,0},{0,0,0}};
    renderer3d::View3D glass_view{{0,0,3},{0,0,0},{0,1,0},1,1,.1f,50};
    renderer3d::RenderItem glass_items[]{{left,{}},{right,{}},{distant,{}}};
    glDisable(GL_BLEND);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
    glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT,GL_MAX);
    glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_ZERO,GL_ONE);
    GLint gl_major{},gl_minor{};glGetIntegerv(GL_MAJOR_VERSION,&gl_major);glGetIntegerv(GL_MINOR_VERSION,&gl_minor);
    const bool core_indexed=gl_major>=4;
    const bool indexed=core_indexed||glewGetExtension("GL_ARB_draw_buffers_blend");
    printf("Alpha blend context %d.%d (%s factors)\n",gl_major,gl_minor,core_indexed?"core indexed":indexed?"ARB indexed":"shared");
    if(indexed){
        if(core_indexed){glBlendEquationSeparatei(1,GL_MAX,GL_MIN);glBlendFuncSeparatei(1,GL_ZERO,GL_ONE,GL_ONE,GL_ZERO);}
        else{glBlendEquationSeparateiARB(1,GL_MAX,GL_MIN);glBlendFuncSeparateiARB(1,GL_ZERO,GL_ONE,GL_ONE,GL_ZERO);}
        glEnablei(GL_BLEND,1);
    }
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error)&&renderer3d::render_stats(render3).draw_calls==2,"two sorted glass draws");
    pixel(32,31,128,0,64);capture_stage("blend-front");
    float transparent_depth{};glReadPixels(32,31,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&transparent_depth);
    GLint blend_eq{},blend_src{},alpha_src{};GLboolean depth_write{};
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&blend_eq);glGetIntegerv(GL_BLEND_SRC_RGB,&blend_src);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&alpha_src);glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    check(transparent_depth==1&&depth_write&&glIsEnabled(GL_DEPTH_TEST)&&!glIsEnabledi(GL_BLEND,0)&&
          blend_eq==GL_FUNC_REVERSE_SUBTRACT&&blend_src==GL_ONE&&alpha_src==GL_ZERO,"blend restores state and never writes depth");
    if(indexed){
        GLint eq1{},src1{};glGetIntegeri_v(GL_BLEND_EQUATION_RGB,1,&eq1);glGetIntegeri_v(GL_BLEND_SRC_RGB,1,&src1);
        check(eq1==GL_MAX&&src1==GL_ZERO&&glIsEnabledi(GL_BLEND,1),"other draw buffer blend state preserved");
        glDisablei(GL_BLEND,1);
    }
    // Real draw error after alpha state has been set: an incomplete target
    // must return the original blend/depth state and permit a normal retry.
    GLuint incomplete{};glGenFramebuffers(1,&incomplete);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,incomplete);
    check(!renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error),"incomplete render target rejected");
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&blend_eq);glGetIntegerv(GL_BLEND_SRC_RGB,&blend_src);glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    check(depth_write&&!glIsEnabledi(GL_BLEND,0)&&glIsEnabled(GL_DEPTH_TEST)&&blend_eq==GL_FUNC_REVERSE_SUBTRACT&&blend_src==GL_ONE&&glGetError()==GL_NO_ERROR,"restore blend after actual GL draw error");
    target_bind(&target);glDeleteFramebuffers(1,&incomplete);
    glass_items[0].entity=right;glass_items[1].entity=left;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error),"reversed input order");
    pixel(32,31,128,0,64);
    glass_view.eye.z=-3;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error),"reverse viewing direction");
    pixel(32,31,64,0,128);capture_stage("blend-back");
    glass_view.eye.z=3;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,3,glass_view,dark,lit,&error),"opaque first and occludes far glass");
    pixel(32,31,128,128,0);capture_stage("blend-occluded");
    auto ortho_glass=glass_view;ortho_glass.orthographic_height=2;ortho_glass.vertical_fov=0;
    for(unsigned reversal=0;reversal<2;++reversal){
        ortho_glass.eye.z=reversal?-3.f:3.f;
        for(unsigned order=0;order<2;++order){
            glass_items[0].entity=order?left:right;glass_items[1].entity=order?right:left;
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,ortho_glass,dark,lit,&error),
                  "orthographic directional transparent depth order");
            if(reversal)pixel(32,31,64,0,128);else pixel(32,31,128,0,64);
        }
        capture_stage(reversal?"ortho-blend-back":"ortho-blend-front");
    }
    glass_items[0].entity=right;glass_items[1].entity=left;
    // Equal sort depths use explicit extraction order even on the same mesh.
    set_position(left,{0,0,0});set_position(right,{0,0,0});
    check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"equal depth glass");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error),"blue first equal depth");
    pixel(32,31,128,0,64);
    glass_items[0].entity=left;glass_items[1].entity=right;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,2,glass_view,dark,lit,&error),"red first equal depth");
    pixel(32,31,64,0,128);
    set_position(left,{0,0,.25f});set_position(right,{0,0,-.25f});
    check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"restore distinct depths");
    auto *tight=renderer3d::render_create(3,server,mesh_type,texture_type,material_type);
    auto *too_small=renderer3d::render_create(2,server,mesh_type,texture_type,material_type);
    check(tight&&too_small,"mixed scratch fixtures");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(tight,world,ids3,glass_items,3,glass_view,dark,lit,&error)&&
          renderer3d::render_stats(tight).submitted==3,"front and tail meet at exact capacity");
    pixel(32,31,128,128,0);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(!renderer3d::render_draw(too_small,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(too_small).submitted==0,"mixed collection overflow before submission");
    pixel(32,31,0,0,0);
    renderer3d::render_destroy(tight);renderer3d::render_destroy(too_small);
    const renderer3d::DirectionalLight no_light{{0,0,0},{0,0,0}};
    check(ecs_set(world,sun,ids3.light,&no_light)==ECS_OK,"disable scene light");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).draw_calls==3,"full ECS draw sorts glass against opaque");
    pixel(32,31,128,128,0);
    check(ecs_set(world,sun,ids3.light,&light)==ECS_OK,"restore scene light");
    // Same material, distinct per-instance RGB/alpha. Compare the ordered
    // instanced draw to one independent actual GL draw per object.
    assets::AssetHandle shared_glass{};blend_bytes=static_cast<uint8_t *>(malloc(material_size));
    renderer3d::PbrMaterialAsset colored_blend{};colored_blend.alpha_blend=true;colored_blend.double_sided=true;
    check(blend_bytes&&renderer3d::pbr_material_asset_encode(blend_bytes,material_size,colored_blend)&&
          assets::asset_request_memory(server,material_type,"test/shared-colored-glass",0,blend_bytes,material_size,&shared_glass)==assets::ASSET_OK,"shared colored glass");
    free(blend_bytes);ready(server,shared_glass);
    left_material->material=right_material->material=shared_glass;
    const float left_tint[]{1,0,0,.7f},right_tint[]{0,0,1,.3f};
    memcpy(left_material->tint,left_tint,sizeof(left_tint));memcpy(right_material->tint,right_tint,sizeof(right_tint));
    renderer3d::DirectionalLightParams ambient_glass{{0,0,1},{0,0,0},{1,1,1}};
    uint8_t expected_glass[64*64*4]{},batched_glass[sizeof(expected_glass)]{};
    const auto compare_order=[&](const renderer3d::RenderItem *ordered,const renderer3d::RenderItem *unsorted,const char *label){
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        for(unsigned j=0;j<2;++j)check(renderer3d::render_draw_entities(render3,world,ids3,ordered+j,1,glass_view,ambient_glass,lit,&error),"independent ordered draw");
        check(read_rgba({0,0,64,64},expected_glass,sizeof(expected_glass),&error),"ordered reference pixels");
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(renderer3d::render_draw_entities(render3,world,ids3,unsorted,2,glass_view,ambient_glass,lit,&error)&&
              renderer3d::render_stats(render3).draw_calls==1&&renderer3d::render_stats(render3).appearance_instances==2&&
              read_rgba({0,0,64,64},batched_glass,sizeof(batched_glass),&error)&&
              !memcmp(expected_glass,batched_glass,sizeof(expected_glass)),label);
    };
    const renderer3d::RenderItem near_first[]{{left,{}},{right,{}}},far_first[]{{right,{}},{left,{}}};
    compare_order(far_first,near_first,"same material: front camera sorted exact one draw");
    // Mixed front/tail ranges meeting exactly at the scratch limit still
    // gather the sorted transparent transform and appearance streams.
    auto *tight_batch=renderer3d::render_create(3,server,mesh_type,texture_type,material_type);
    check(tight_batch,"exact shared blend capacity");
    const renderer3d::RenderItem mixed_sequence[]{{distant,{}},{right,{}},{left,{}}};
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    for(const auto &item:mixed_sequence)check(renderer3d::render_draw_entities(tight_batch,world,ids3,&item,1,glass_view,ambient_glass,lit,&error),"mixed reference singleton");
    check(read_rgba({0,0,64,64},expected_glass,sizeof(expected_glass),&error),"mixed full capacity reference");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(tight_batch,world,ids3,glass_items,3,glass_view,ambient_glass,lit,&error)&&
          renderer3d::render_stats(tight_batch).draw_calls==2&&renderer3d::render_stats(tight_batch).appearance_instances==2&&
          read_rgba({0,0,64,64},batched_glass,sizeof(batched_glass),&error)&&!memcmp(expected_glass,batched_glass,sizeof(expected_glass)),"exact mixed capacity preserves depth and color");
    renderer3d::render_destroy(tight_batch);
    // Reproduce the two-glass image before comparing the opposite view.
    compare_order(far_first,near_first,"restore front transparent image");
    uint8_t front_color[4]{};memcpy(front_color,batched_glass+(31*64+32)*4,4);
    glass_view.eye.z=-3;compare_order(near_first,far_first,"same material: rear camera sorted exact one draw");
    check(memcmp(front_color,batched_glass+(31*64+32)*4,4)!=0,"overlapping alpha result depends on order");
    glass_view.eye.z=3;
    set_position(left,{0,0,0});set_position(right,{0,0,0});check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"same-key equal depths");
    compare_order(near_first,near_first,"equal depth preserves first extraction ordering");
    compare_order(far_first,far_first,"equal depth preserves reversed extraction ordering");
    set_position(left,{0,0,.25f});set_position(right,{0,0,-.25f});
    distant_mesh->material=blue_glass;distant_mesh->tint[3]=.5f;
    check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"material gap between same keys");
    const renderer3d::RenderItem separated_order[]{{right,{}},{distant,{}},{left,{}}};
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    for(const auto &item:separated_order)check(renderer3d::render_draw_entities(render3,world,ids3,&item,1,glass_view,ambient_glass,lit,&error),"separated reference draw");
    check(read_rgba({0,0,64,64},expected_glass,sizeof(expected_glass),&error),"separated reference capture");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw_entities(render3,world,ids3,glass_items,3,glass_view,ambient_glass,lit,&error)&&
          renderer3d::render_stats(render3).draw_calls==3&&read_rgba({0,0,64,64},batched_glass,sizeof(batched_glass),&error)&&
          !memcmp(expected_glass,batched_glass,sizeof(expected_glass)),"A/B/A material gap cannot be regrouped");
    check(assets::asset_release(server,shared_glass)==assets::ASSET_OK,"release common glass");
    for(unsigned j=0;j<4;++j)left_material->tint[j]=right_material->tint[j]=distant_mesh->tint[j]=1;
    // Restore pre-fixture draw data and caller defaults used by other tests.
    glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_ONE,GL_ZERO);
    set_position(left,{-.7f,0,0});set_position(right,{.7f,0,0});set_position(distant,{100,0,0});
    left_material->material=right_material->material=distant_mesh->material={};
    left_material->tint[3]=right_material->tint[3]=1;
    check(hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK&&
          assets::asset_release(server,red_glass)==assets::ASSET_OK&&assets::asset_release(server,blue_glass)==assets::ASSET_OK&&
          assets::asset_release(server,green_solid)==assets::ASSET_OK,"glass fixture teardown");
    // Bad mesh payload must not replace the live GPU mesh or the ECS handle.
    mesh_wire[12] = 2;
    check(assets::asset_reload_memory(server, mesh, mesh_wire, sizeof(mesh_wire)) == assets::ASSET_OK,
          "bad mesh reload queued");
    bool failed = false;
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, mesh, &info) == assets::ASSET_OK, "mesh info");
        if (!info.pending) {
            failed = info.state == assets::ASSET_READY && info.revision == 1 &&
                     info.error.status == assets::ASSET_DECODE;
            break;
        }
        SDL_Delay(1);
    }
    raw = static_cast<const renderer3d::Mesh3D *>(assets::asset_get(server, mesh, mesh_type));
    check(failed && raw && raw->has_bounds && raw->bounds.min[0] == -.5f && raw->bounds.max[2] == .3f,
          "failed reload preserves old GPU mesh bounds");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error),
          "render old mesh");
    pixel(18, 31, 26, 51, 230);

    check(ecs_remove(world, right, ids3.mesh) == ECS_OK && ecs_despawn(world, left) == ECS_OK &&
              hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK,
          "remove entities");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 0,
          "removed draws disappear");
    pixel(18, 31, 0, 0, 0);
    pixel(46, 31, 0, 0, 0);

    uint8_t image[]{1, 0, 0, 0, 1, 0, 0, 0, 255, 255, 255, 255};
    assets::AssetHandle texture{};
    renderer2d::SpriteInstanceBatch batch{};
    check(assets::asset_request_memory(server, texture_type, "test/white", 0, image, sizeof(image),
                                       &texture) == assets::ASSET_OK &&
              renderer2d::sprite_instance_batch_create(&batch, &error),
          "sprite asset backend");
    ready(server, texture);
    const renderer3d::TexturedVertex3D textured[]{{{{-.3f, -.3f, 0}, {1, 1, 1}, {0, 0, 1}}, {0, 0}},
                                                  {{{.3f, -.3f, 0}, {1, 1, 1}, {0, 0, 1}}, {1, 0}},
                                                  {{{0, .3f, 0}, {1, 1, 1}, {0, 0, 1}}, {.5f, 1}}};
    const uint32_t indices[]{0, 1, 2};
    uint8_t textured_wire[16 + sizeof(textured) + sizeof(indices)]{};
    assets::AssetHandle textured_mesh{};
    check(assets::mesh_asset_encode(textured_wire, sizeof(textured_wire), textured, 3, 1, indices, 3, true) &&
              assets::asset_request_memory(server, mesh_type, "test/textured", 0, textured_wire,
                                           sizeof(textured_wire), &textured_mesh) == assets::ASSET_OK,
          "textured asset");
    ready(server, textured_mesh);
    renderer3d::MeshRenderer textured_renderer{};
    textured_renderer.mesh = textured_mesh;
    textured_renderer.albedo = texture;
    auto textured_entity = spawn(world, scene, ids3.mesh, &textured_renderer, {0, 0, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "textured transform");
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 1,
          "textured indexed mesh asset");
    pixel(32, 31, 255, 255, 255);
    assets::AssetHandle srgb_texture{}, team_mask{}, masked_material{};
    const uint8_t mask_wire[]{1, 0, 0, 0, 1, 0, 0, 0, 255};
    check(assets::asset_request_memory(server, srgb_type, "test/white-srgb", 0, image, sizeof(image),
                                       &srgb_texture) == assets::ASSET_OK &&
              assets::asset_request_memory(server, mask_type, "test/team-mask", 0, mask_wire,
                                           sizeof(mask_wire), &team_mask) == assets::ASSET_OK,
          "separate sRGB and coverage loader types");
    ready(server, srgb_texture);
    ready(server, team_mask);
    renderer3d::PbrMaterialAsset masked{};
    masked.albedo = srgb_texture;
    masked.team_mask = team_mask;
    material_bytes = static_cast<uint8_t *>(malloc(material_size));
    check(material_bytes && renderer3d::pbr_material_asset_encode(material_bytes, material_size, masked) &&
              assets::asset_request_memory(server, material_type, "test/masked-material", 0, material_bytes,
                                           material_size, &masked_material) == assets::ASSET_OK,
          "shared texture-dependent material");
    free(material_bytes);
    ready(server, masked_material);
    textured_renderer.albedo = {};
    textured_renderer.material = masked_material;
    textured_renderer.team_color[1] = textured_renderer.team_color[2] = 0;
    check(ecs_set(world, textured_entity, ids3.mesh, &textured_renderer) == ECS_OK, "assign masked material");
    textured_renderer.team_color[0] = 0;
    textured_renderer.team_color[2] = 1;
    auto blue_entity = spawn(world, scene, ids3.mesh, &textured_renderer, {.7f, 0, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "masked mesh transforms");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 2 &&
              renderer3d::render_stats(render3).draw_calls == 1&&renderer3d::render_stats(render3).appearance_instances==2&&
              renderer3d::render_stats(render3).appearance_bytes==2*sizeof(renderer3d::InstanceAppearance3D)&&
              renderer3d::render_stats(render3).material_lookups==1&&renderer3d::render_stats(render3).material_resolutions==1&&
              renderer3d::render_stats(render3).material_dependency_lookups==2,
          "separate loader type maps resolve once and masked team colors share one batch");
    capture_stage("team");
    textured_renderer.team_color[0] = 1;
    textured_renderer.team_color[2] = 0;
    check(ecs_set(world, blue_entity, ids3.mesh, &textured_renderer) == ECS_OK, "same team tint");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 2 &&
              renderer3d::render_stats(render3).draw_calls == 1&&renderer3d::render_stats(render3).appearance_instances==0,
          "same shared material and masked team tint use constant uniforms");
    // A material can remain valid as an asset while one dependency disappears.
    check(assets::asset_release(server,team_mask)==assets::ASSET_OK,"release live material dependency");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3,world,ids3,camera3,sun,lit,nullptr,&error)&&
          renderer3d::render_stats(render3).submitted==0&&renderer3d::render_stats(render3).unavailable==2&&
          renderer3d::render_stats(render3).material_resolutions==1&&renderer3d::render_stats(render3).material_dependency_lookups==2,
          "both draws skip newly missing dependency; failed resolve cached within pass");
    pixel(32,31,0,0,0);pixel(46,31,0,0,0);
    check(ecs_despawn(world, blue_entity) == ECS_OK &&
              assets::asset_release(server, masked_material) == assets::ASSET_OK &&
              assets::asset_release(server, srgb_texture) == assets::ASSET_OK,
          "release shared material and texture dependencies");
    // Actual texture alpha multiplies the entity tint alpha. Use known
    // emissive output so RGB and source-over coverage are independently exact.
    const uint8_t alpha_tex_wire[]{1,0,0,0,1,0,0,0,255,255,255,128};
    assets::AssetHandle alpha_tex{},alpha_mat{};
    check(assets::asset_request_memory(server,srgb_type,"test/half-alpha",0,alpha_tex_wire,sizeof(alpha_tex_wire),&alpha_tex)==assets::ASSET_OK,"half alpha texture");
    ready(server,alpha_tex);
    renderer3d::PbrMaterialAsset alpha_asset{};alpha_asset.alpha_blend=true;alpha_asset.albedo=alpha_tex;alpha_asset.emissive[0]=1;
    material_bytes=static_cast<uint8_t *>(malloc(material_size));
    check(material_bytes&&renderer3d::pbr_material_asset_encode(material_bytes,material_size,alpha_asset)&&
          assets::asset_request_memory(server,material_type,"test/textured-glass",0,material_bytes,material_size,&alpha_mat)==assets::ASSET_OK,"textured blend descriptor");
    free(material_bytes);ready(server,alpha_mat);
    const auto *native_alpha=static_cast<const renderer3d::PbrMaterialAsset *>(assets::asset_get(server,alpha_mat,material_type));
    renderer3d::Material3D direct{};
    check(native_alpha&&renderer3d::render_material_resolve(server,*native_alpha,&direct),"resolve direct blend material");
    direct.tint[0]=direct.tint[1]=direct.tint[2]=1;direct.tint[3]=.5f;
    const auto *native_mesh=static_cast<const renderer3d::Mesh3D *>(assets::asset_get(server,textured_mesh,mesh_type));
    renderer3d::Matrix4 direct_vp{};Matrix4 direct_model{};transform_matrix(Transform{},&direct_model);
    const float direct_eye[]{0,0,3};
    check(native_mesh&&renderer3d::camera3d_matrix(&direct_vp,glass_view),"direct glass matrices");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(renderer3d::lit_draw(lit,*native_mesh,direct,dark,nullptr,direct_vp.values,direct_model.values,0,false,&error,direct_eye),"direct textured blend draw");
    pixel(32,31,64,0,0);capture_stage("blend-texture");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glEnablei(GL_BLEND,0);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
    glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT,GL_MAX);glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_ZERO,GL_ONE);
    check(renderer3d::lit_draw(lit,*native_mesh,direct,dark,nullptr,direct_vp.values,direct_model.values,0,false,&error,direct_eye),"direct glass restores initially enabled blend and disabled depth");
    pixel(32,31,64,0,0);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&blend_eq);glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    check(glIsEnabledi(GL_BLEND,0)&&!glIsEnabled(GL_DEPTH_TEST)&&!depth_write&&blend_eq==GL_FUNC_REVERSE_SUBTRACT,"direct glass returns exact caller enables and write mask");
    glDisablei(GL_BLEND,0);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
    glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_ONE,GL_ZERO);
    check(assets::asset_release(server,alpha_mat)==assets::ASSET_OK&&assets::asset_release(server,alpha_tex)==assets::ASSET_OK,"release textured blend fixture");
    const uint8_t layer_colors[]{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    const uint8_t layer_properties[]{255, 255, 0, 0, 255, 255, 0, 255, 255, 255, 0, 128, 255, 255, 0, 128};
    const uint8_t layer_normals[]{128, 128, 255, 255, 128, 128, 255, 255,
                                  128, 128, 255, 255, 128, 128, 255, 255};
    const uint8_t *layer_source[]{layer_colors, layer_properties, layer_normals};
    const assets::AssetTypeId array_types[]{srgb_array_type, linear_array_type, linear_array_type};
    const char *array_paths[]{"test/layer-color", "test/layer-orm", "test/layer-normal"};
    assets::AssetHandle arrays[3]{}, layered_asset{};
    uint8_t array_wire[12 + sizeof(layer_colors)]{};
    for (unsigned i = 0; i < 3; ++i) {
        const assets::TextureArrayData data{1, 1, 4, 4, layer_source[i], sizeof(layer_colors)};
        check(assets::texture_array_encode_native(data, array_wire, sizeof(array_wire)) &&
                  assets::asset_request_memory(server, array_types[i], array_paths[i], 0, array_wire,
                                               sizeof(array_wire), &arrays[i]) == assets::ASSET_OK,
              "native shared material texture arrays");
        ready(server, arrays[i]);
    }
    assets::AssetHandle layer_control{};
    const uint8_t control_wire[]{1, 0, 0, 0, 1, 0, 0, 0, 255, 0, 0, 0};
    check(assets::asset_request_memory(server, texture_type, "test/layer-control", 0, control_wire,
                                       sizeof(control_wire), &layer_control) == assets::ASSET_OK,
          "linear layer control dependency");
    ready(server, layer_control);
    renderer3d::PbrMaterialAsset layered{};
    layered.layer_blend.enabled = true;
    layered.layer_blend.control_strength = .75f;
    layered.layer_blend.control_origin[0] = -1;
    layered.layer_blend.control_extent[0] = 2;
    layered.layer_control = layer_control;
    layered.layer_blend.layers[0].height_min = -1;
    layered.layer_blend.layers[0].height_max = 1;
    for (unsigned i = 1; i < 4; ++i)
        layered.layer_blend.layers[i].weight = 0;
    layered.layer_albedo = arrays[0];
    layered.layer_orm = arrays[1];
    layered.layer_normal = arrays[2];
    material_bytes = static_cast<uint8_t *>(malloc(material_size));
    check(material_bytes && renderer3d::pbr_material_asset_encode(material_bytes, material_size, layered) &&
              assets::asset_request_memory(server, material_type, "test/layered-material", 0, material_bytes,
                                           material_size, &layered_asset) == assets::ASSET_OK,
          "encoded layered shared material");
    ready(server, layered_asset);
    const auto *resident_layered = static_cast<const renderer3d::PbrMaterialAsset *>(
        assets::asset_get(server, layered_asset, material_type));
    check(resident_layered && resident_layered->layer_blend.enabled &&
              resident_layered->layer_blend.layers[0].height_min == -1 &&
              resident_layered->layer_blend.layers[1].weight == 0 &&
              resident_layered->layer_control.generation == layer_control.generation &&
              resident_layered->layer_blend.control_strength == .75f &&
              resident_layered->layer_blend.control_origin[0] == -1,
          "layer rule round-trip");
    layered.albedo = arrays[0]; // Ordinary maps and array maps cannot be mixed.
    check(!renderer3d::pbr_material_asset_encode(material_bytes, material_size, layered),
          "mixed layered descriptor rejected");
    layered.albedo = {};
    layered.alpha_cutoff = .5f;
    check(!renderer3d::pbr_material_asset_encode(material_bytes, material_size, layered),
          "layered alpha cutout rejected");
    layered.alpha_cutoff = 0;
    layered.layer_control = {};
    check(!renderer3d::pbr_material_asset_encode(material_bytes, material_size, layered),
          "enabled control map requires dependency");
    free(material_bytes);
    textured_renderer.material = layered_asset;
    check(ecs_set(world, textured_entity, ids3.mesh, &textured_renderer) == ECS_OK,
          "assign layered material");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 1,
          "resolve separately typed array dependencies and draw layered entity");
    uint8_t layer_pixel[4]{};
    check(read_rgba({32, 31, 1, 1}, layer_pixel, 4, &error) && layer_pixel[0] > layer_pixel[1] + 20 &&
              layer_pixel[0] > layer_pixel[2] + 20,
          "layered ECS pixel is selected red layer");
    check(assets::asset_release(server, arrays[2]) == assets::ASSET_OK, "release array dependency");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(renderer3d::render_draw(render3, world, ids3, camera3, sun, lit, nullptr, &error) &&
              renderer3d::render_stats(render3).submitted == 0 &&
              renderer3d::render_stats(render3).unavailable == 1,
          "stale layered dependency skips drawing");
    check(assets::asset_release(server, layered_asset) == assets::ASSET_OK &&
              assets::asset_release(server, arrays[0]) == assets::ASSET_OK &&
              assets::asset_release(server, arrays[1]) == assets::ASSET_OK &&
              assets::asset_release(server, layer_control) == assets::ASSET_OK,
          "release layered material and arrays/control");
    check(ecs_despawn(world, textured_entity) == ECS_OK &&
              assets::asset_release(server, textured_mesh) == assets::ASSET_OK,
          "release textured asset");

    renderer2d::Camera2D c2{{0, 0}, 1};
    auto camera2 = spawn(world, scene, ids2.camera, &c2, {0, 0, 0});
    renderer2d::Sprite2D s{};
    s.texture = texture;
    s.size = {16, 16};
    s.tint[1] = s.tint[2] = 0;
    auto back = spawn(world, scene, ids2.sprite, &s, {8, 8, 0});
    s.tint[0] = 0;
    s.tint[1] = 1;
    s.order = 1;
    auto front = spawn(world, scene, ids2.sprite, &s, {12, 12, 0});
    spawn(world, scene, ids2.sprite, &s, {100, 100, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "2d transforms");
    glClear(GL_COLOR_BUFFER_BIT);
    // Previous 3D enabled culling; the 2D system must still draw.
    check(renderer2d::render_draw(render2, world, ids2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
          "render 2d");
    auto forged2 = ids2;
    forged2.camera = ids2.sprite;
    check(!renderer2d::render_draw(render2, world, forged2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
          "reject forged render2 component IDs");
    auto stats = renderer2d::render_stats(render2);
    check(stats.submitted == 2 && stats.culled == 1 && stats.draw_calls == 1 && stats.texture_lookups==1 &&
              stats.allocated_bytes == bytes,
          "2d painter-order batching");
    pixel(9, 54, 255, 0, 0);
    pixel(16, 47, 0, 255, 0);
    // Change the painter order repeatedly, then check the overlapping pixel.
    // ECS row order stays unchanged, so the renderer must apply its sorted
    // permutation afresh in every frame, including after reverting the order.
    auto *back_sprite = static_cast<renderer2d::Sprite2D *>(ecs_get(world, back, ids2.sprite));
    auto *front_sprite = static_cast<renderer2d::Sprite2D *>(ecs_get(world, front, ids2.sprite));
    check(back_sprite && front_sprite, "sprite orders");
    // Same slot/generation but another owner must miss the exact handle cache.
    front_sprite->texture.owner^=UINT64_C(1);
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2,world,ids2,camera2,&batch,64,64,{0,0,64,64},&error),"foreign texture render");
    stats=renderer2d::render_stats(render2);
    check(stats.submitted==1&&stats.unavailable==1&&stats.culled==1&&stats.texture_lookups==3,
        "foreign texture owner cannot alias a live cached texture");
    pixel(16,47,255,0,0);
    front_sprite->texture=texture;

    for (unsigned frame = 0; frame < 4; ++frame) {
        back_sprite->order = frame % 2 == 0 ? 2 : 0;
        glClear(GL_COLOR_BUFFER_BIT);
        check(renderer2d::render_draw(render2, world, ids2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
              "repeat reordered sprite draw");
        if (frame % 2 == 0)
            pixel(16, 47, 255, 0, 0);
        else
            pixel(16, 47, 0, 255, 0);
        const auto reordered = renderer2d::render_stats(render2);
        check(reordered.submitted == 2 && reordered.draw_calls == 1 && reordered.texture_lookups==1 && reordered.allocated_bytes == bytes,
              "reordered batch stats unchanged");
    }
    Visibility hidden{false};
    check(ecs_add(world, front, scene.visibility, &hidden) == ECS_OK &&
              hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK,
          "hide sprite");
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2, world, ids2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
          "visibility update");
    pixel(16, 47, 255, 0, 0);
    const Transform root{};
    const auto hidden_parent=spawn(world,scene,scene.local,&root,{0,0,0});
    const Visibility visible{true};const Parent parent{hidden_parent};
    check(ecs_add(world,hidden_parent,scene.visibility,&hidden)==ECS_OK&&
          ecs_set(world,front,scene.visibility,&visible)==ECS_OK&&ecs_set(world,front,scene.parent,&parent)==ECS_OK&&
          hierarchy_update(hierarchy,world,scene)==HIERARCHY_OK,"hidden parent with visible child");
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2,world,ids2,camera2,&batch,64,64,{0,0,64,64},&error)&&
          renderer2d::render_stats(render2).submitted==1&&renderer2d::render_stats(render2).culled==2,
          "batched visibility inherits hidden parent");
    pixel(16,47,255,0,0);
    image[8] = image[9] = image[10] = 128;
    check(assets::asset_reload_memory(server, texture, image, sizeof(image)) == assets::ASSET_OK,
          "texture reload");
    ready(server, texture);
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2, world, ids2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
          "asset handle updated without ECS rewrite");
    pixel(16, 47, 128, 0, 0);
    check(assets::asset_release(server, texture) == assets::ASSET_OK, "release asset");
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2, world, ids2, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error) &&
              renderer2d::render_stats(render2).submitted == 0 &&
              renderer2d::render_stats(render2).unavailable == 2&&renderer2d::render_stats(render2).texture_lookups==1,
          "stale asset skipped");
    pixel(16, 47, 0, 0, 0);
    // Actual same-slot generation reuse must not hit a cached stale handle.
    assets::AssetHandle fresh{};
    image[8]=image[9]=image[10]=200;
    check(assets::asset_request_memory(server,texture_type,"test/white_replacement",0,image,sizeof(image),&fresh)==assets::ASSET_OK,
          "request replacement texture");
    ready(server,fresh);
    check(fresh.slot==texture.slot&&fresh.generation!=texture.generation,"actual texture slot generation reuse");
    auto *live_sprite=static_cast<renderer2d::Sprite2D *>(ecs_get(world,back,ids2.sprite));
    check(live_sprite,"reacquire sprite after structural visibility changes");
    live_sprite->texture=fresh;
    glClear(GL_COLOR_BUFFER_BIT);
    check(renderer2d::render_draw(render2,world,ids2,camera2,&batch,64,64,{0,0,64,64},&error)&&
          renderer2d::render_stats(render2).submitted==1&&renderer2d::render_stats(render2).unavailable==1&&
          renderer2d::render_stats(render2).texture_lookups==2,"stale/reused same slot uses exact generations");
    pixel(16,47,200,0,0);
    check(assets::asset_release(server,fresh)==assets::ASSET_OK,"release replacement texture");
    renderer2d::sprite_instance_batch_destroy(&batch);
    renderer3d::lit_program_destroy(&lit);
    check(assets::asset_release(server, mesh) == assets::ASSET_OK, "release mesh asset");
    renderer2d::render_destroy(render2);
    renderer3d::render_destroy(render3);
    hierarchy_destroy(hierarchy);
    ecs_destroy(world);
    assets::asset_server_destroy(server);
    target_destroy(&target);
    window_close(&window);
    puts("ECS GPU: camera, transform, culling, 2D order and 3D instancing, removal/visibility passed");
}
