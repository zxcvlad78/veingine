#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/skin.hpp"
#include "veingine/renderer3d/lod.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>

namespace a = veingine::assets;
namespace r = veingine::renderer3d;
namespace g = veingine::graphics;
namespace e = veingine::ecs;
namespace s = veingine::scene;
namespace p = veingine::platform;
static g::RenderError error{};
static void check(bool condition, const char *label) {
    if (!condition) {
        fprintf(stderr, "Skin: %s (%s)\n", label, error.message);
        exit(1);
    }
}
static a::AssetHandle request(a::AssetServer *server, a::AssetTypeId type, const char *name,
                              const void *bytes, size_t size) {
    a::AssetHandle h{};
    check(a::asset_request_memory(server, type, name, 0, bytes, size, &h) == a::ASSET_OK, "request");
    const auto start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 3000) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, h, &info) == a::ASSET_OK, "asset info");
        if (!info.pending) {
            check(info.state == a::ASSET_READY, "ready");
            return h;
        }
        SDL_Delay(1);
    }
    check(false, "asset timeout");
    return {};
}
static void write_matrix(uint8_t *&at, float x) {
    const float matrix[]{1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, 0};
    for (float v : matrix) {
        a::write_f32_le(at, v);
        at += 4;
    }
}
static e::EcsEntity spawn(e::EcsWorld *w, const s::SceneComponents &scene, e::EcsComponent type,
                          const void *data, s::Vec3 pos) {
    e::EcsEntity entity{};
    check(e::ecs_spawn(w, {&type, 1}, &entity) == e::ECS_OK && e::ecs_set(w, entity, type, data) == e::ECS_OK,
          "spawn");
    auto *transform = static_cast<s::Transform *>(e::ecs_get(w, entity, scene.local));
    check(transform != nullptr, "required transform");
    transform->translation = pos;
    return entity;
}
static void pixel(int x, int y, bool visible) {
    uint8_t rgba[4]{};
    check(g::read_rgba({x, y, 1, 1}, rgba, sizeof(rgba), &error), "read");
    check(visible ? rgba[0] > 240 && rgba[1] < 5 && rgba[2] < 5 : rgba[0] < 5 && rgba[1] < 5 && rgba[2] < 5,
          "deformed triangle pixel");
}
int main() {
    p::Window window{};
    p::WindowError we{};
    check(p::window_open(&window, {"Skin palette", 64, 64, 3, 3, 0, true, false}, &we), we.message);
    auto *server = a::asset_server_create({nullptr, 8, 4, 8, 1, 128, 4096, 65536, 1024});
    g::TextureAssetSettings texture_settings{g::TextureFormat::rgba8, g::TextureFilter::nearest};
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable,true};
    a::AssetTypeId texture_type{}, mesh_type{}, palette_type{};
    check(server &&
              a::asset_register(server, g::texture_asset_loader(&texture_settings), &texture_type) ==
                  a::ASSET_OK &&
              a::asset_register(server, r::mesh_file_asset_loader(&mesh_settings), &mesh_type) ==
                  a::ASSET_OK &&
              a::asset_register(server, r::skin_palette_asset_loader(), &palette_type) == a::ASSET_OK,
          "register");
    // Two clips with one and two frames, 2 joints: only the second joint translates.
    uint8_t bind[2*skeleton_fixture::record]{};
    skeleton_fixture::layout(bind);
    uint8_t rig[20+sizeof(bind)+2*8+3*2*48]{};
    auto *at=skeleton_fixture::rig_header(rig,bind,2);
    a::write_u32_le(at, 1);
    a::write_f32_le(at + 4, 30);
    at += 8;
    write_matrix(at, 0);
    write_matrix(at, 0);
    a::write_u32_le(at, 2);
    a::write_f32_le(at + 4, 30);
    at += 8;
    write_matrix(at, 0);
    write_matrix(at, .8f);
    write_matrix(at, 0);
    write_matrix(at, -.8f);
    check(at == rig + sizeof(rig), "wire size");
    const auto ph = request(server, palette_type, "test.rig", rig, sizeof(rig));
    const auto *palette = r::skin_palette_asset(server, ph);
    uint32_t first{}, second{}, x{}, y{};
    check(palette && palette->joint_count == 2 && palette->frame_count == 3 && palette->clips[0].sample_rate==30&&palette->clips[1].sample_rate==30&&
              r::skin_palette_frame(*palette, 1, 0, &first) && first == 1 &&
              r::skin_palette_frame(*palette, 1, 1, &second) && second == 2 &&
              r::skin_palette_offsets(*palette, 2, first, second, .5f, &x, &y) && x == 6 && y == 12 &&
              !r::skin_palette_frame(*palette, 0, 1, &x) &&
              !r::skin_palette_offsets(*palette, 3, first, second, .5f, &x, &y) &&
              !r::skin_palette_offsets(*palette, 2, first, 3, .5f, &x, &y),
          "validated clip/offset metadata");
    const a::SkinnedMeshVertex vertices[]{
        {{{{-.18f, -.2f, 0}, {1, 0, 0}, {0, 0, 1}}, {0, 0}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}},
        {{{{.18f, -.2f, 0}, {1, 0, 0}, {0, 0, 1}}, {1, 0}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}},
        {{{{0, .2f, 0}, {1, 0, 0}, {0, 0, 1}}, {.5f, 1}}, {0, 1, 0, 0}, {.25f, .75f, 0, 0}}};
    const uint32_t indices[]{0, 1, 2};
    uint8_t mesh_wire[24+sizeof(bind)+sizeof(vertices)+sizeof(indices)]{};
    check(a::skinned_mesh_asset_encode(mesh_wire, sizeof(mesh_wire), vertices,3,indices,3,2,{bind,sizeof(bind)}),
          "mesh encode");
    const auto mh = request(server, mesh_type, "test.skmesh", mesh_wire, sizeof(mesh_wire));
    const auto *meta=static_cast<const r::Mesh3D *>(a::asset_get(server,mh,mesh_type));
    check(meta&&meta->influence_bounds&&meta->has_bind_bounds&&!meta->has_bounds&&
          meta->influence_bounds[0].used&&meta->influence_bounds[1].used&&meta->skin_weight_min<=1&&meta->skin_weight_max>=1,
          "optional shared joint envelope resident with the actual native GL mesh, not a culling override");

    const uint32_t high_indices[]{0,1,2,0,1,2};
    uint8_t high_wire[24+sizeof(bind)+sizeof(vertices)+sizeof(high_indices)]{};
    check(a::skinned_mesh_asset_encode(high_wire, sizeof(high_wire), vertices, 3,
                                      high_indices,6,2,{bind,sizeof(bind)}), "second level encode");
    const auto high = request(server, mesh_type, "high.skmesh", high_wire, sizeof(high_wire));
    const r::MeshLodLevel levels[]{{high,100},{mh,0}};
    const r::MeshLodSet lod_set{levels,2,{{-1,-.3f,-.1f},{1,.3f,.1f}}};
    check(r::lod_validate(server,mesh_type,lod_set), "same rig-layout LOD set");
    bind[56]='b';bind[sizeof(bind)-1]='a';
    check(a::skinned_mesh_asset_encode(mesh_wire,sizeof(mesh_wire),vertices,3,indices,3,2,{bind,sizeof(bind)}),
          "encode same-count but swapped joint identity");
    const auto mismatched=request(server,mesh_type,"wrong.skmesh",mesh_wire,sizeof(mesh_wire));
    const r::MeshLodLevel wrong_layout[]{{high,100},{mismatched,0}};
    check(!r::lod_validate(server,mesh_type,{wrong_layout,2,lod_set.bounds}),"reject incompatible LOD");

    const r::MeshLodLevel bad_levels[]{{high,0},{mh,0}}, growing_levels[]{{mh,100},{high,0}};
    check(!r::lod_validate(server,mesh_type,{bad_levels,2,lod_set.bounds}) &&
          !r::lod_validate(server,mesh_type,{levels,1,lod_set.bounds}) &&
          !r::lod_validate(server,mesh_type,{growing_levels,2,lod_set.bounds}) &&
          !r::lod_validate(server,palette_type,lod_set), "reject malformed levels/type");

    check(!r::skin_palette_asset(server, mh), "wrong resource type");
    auto *world = e::ecs_create({16, 16, 16});
    s::SceneComponents scene{};
    r::RenderComponents ids{};
    e::EcsComponent lod{};
    auto *hierarchy = s::hierarchy_create(16);
    auto *scratch = r::render_create(16, server, mesh_type, texture_type, {}, 3);
    auto *rigid_capacity=r::render_create(16,server,mesh_type,texture_type);
    auto *skin_capacity=r::render_create(16,server,mesh_type,texture_type,{},16);
    check(rigid_capacity&&skin_capacity&&scratch&&
          r::render_stats(scratch).allocated_bytes==r::render_stats(rigid_capacity).allocated_bytes&&
          r::render_stats(skin_capacity).allocated_bytes-r::render_stats(rigid_capacity).allocated_bytes==
              16*(sizeof(r::SkinInstance3D)-sizeof(r::Instance3D)),
          "rigid and skin staging share one max-sized batch");
    r::render_destroy(rigid_capacity);r::render_destroy(skin_capacity);
    check(world && hierarchy && scratch && s::scene_register(world, &scene) == e::ECS_OK &&
              r::render_register(world, scene, &ids) == e::ECS_OK &&
              r::lod_register(world,ids,&lod)==e::ECS_OK,
          "systems");
    r::Camera3D camera{1, 1, .1f, 20};
    r::DirectionalLight light{{1, 1, 1}, {0, 0, 0}};
    auto eye = spawn(world, scene, ids.camera, &camera, {0, 0, 3});
    auto sun = spawn(world, scene, ids.light, &light, {});
    r::MeshRenderer mesh{};
    mesh.mesh = high;
    const r::SkinRenderer skins[]{{ph, first, second, 0}, {ph, first, second, .5f}, {ph, first, second, 1}};
    e::EcsEntity selected{},actors[3]{};uint32_t actor_count=0;
    for (const auto &skin : skins) {
        const e::EcsComponent components[]{ids.mesh, ids.skin, lod};
        e::EcsEntity actor{};
        check(e::ecs_spawn(world, {components, 3}, &actor) == e::ECS_OK &&
                  e::ecs_set(world, actor, ids.mesh, &mesh) == e::ECS_OK &&
                  e::ecs_set(world, actor, ids.skin, &skin) == e::ECS_OK,
              "skinned actor");
        actors[actor_count++]=actor;
        if(skin.mix==.5f)selected=actor;
    }
    check(s::hierarchy_update(hierarchy, world, scene) == s::HIERARCHY_OK, "hierarchy update");
    r::LodStats lod_stats{};
    check(r::lod_update(world,ids,lod,&lod_set,1,server,mesh_type,eye,64,&lod_stats) &&
          lod_stats.entities==3 && lod_stats.reduced==3 && lod_stats.changed==3 &&
          lod_stats.base_triangles==6 && lod_stats.selected_triangles==3,
          "actual ECS mesh selection and triangle counts");
    check(r::lod_update(world,ids,lod,&lod_set,1,server,mesh_type,eye,64,&lod_stats) &&
          lod_stats.changed==0, "stable LOD only changes mesh when needed");
    auto *shadow=r::shadow_create(16,32,server,mesh_type,texture_type,&error,{},3);
    const r::ShadowView sv{{0,0,0},5,5,5,.001f,true};
    check(shadow && r::shadow_draw(shadow,world,ids,sun,sv,&error) &&
          r::shadow_stats(shadow).triangles==3,"shadow uses selected low mesh");
    r::LitProgram lit{};
    g::RenderTarget target{};
    check(r::lit_program_create(&lit, &error) &&
              g::target_create(&target, 64, 64, true, true, g::TextureFilter::nearest, &error),
          "render targets");
    g::target_bind(&target);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(scratch, world, ids, eye, sun, lit, nullptr, &error), "draw skinned batch");
    check(r::render_stats(scratch).draw_calls==1&&r::render_stats(scratch).submitted==3&&r::render_stats(scratch).triangles==3&&
          r::render_stats(scratch).mesh_lookups==1&&r::render_stats(scratch).palette_lookups==1,
          "one draw, one shared palette lookup, 3 independent samples");
    pixel(20, 31, true);
    pixel(32, 31, true);
    pixel(44, 31, true);
    pixel(8, 31, false);
    // Individually tinted skinned actors with independently sampled poses
    // must keep one draw and the correct deformation / appearance pairing.
    for(uint32_t i=0;i<actor_count;++i){
        auto *m=static_cast<r::MeshRenderer *>(e::ecs_get(world,actors[i],ids.mesh));
        check(m,"actual skin mesh component");m->tint[0]=float(i+1)*.25f;
    }
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(scratch,world,ids,eye,sun,lit,nullptr,&error)&&
          r::render_stats(scratch).draw_calls==1&&r::render_stats(scratch).appearance_instances==3,"colored skinned batch");
    // The first sample translates +0.8 along X, the last -0.8.
    const int xs[]{20,32,44};const int red[]{191,128,64};
    for(uint32_t i=0;i<3;++i){
        uint8_t rgba[4]{};
        check(g::read_rgba({xs[i],31,1,1},rgba,sizeof(rgba),&error),"read colored skin");
        check(abs(int(rgba[0])-red[i])<=1&&rgba[1]<5&&rgba[2]<5,"independent skin pose and color pixel");
    }
    check(r::shadow_draw(shadow,world,ids,sun,sv,&error)&&r::shadow_stats(shadow).triangles==3&&
          r::shadow_stats(shadow).mesh_lookups==1&&r::shadow_stats(shadow).palette_lookups==1,"shadow after appearance upload uses one shared palette lookup");
    for(uint32_t i=0;i<actor_count;++i){
        auto *m=static_cast<r::MeshRenderer *>(e::ecs_get(world,actors[i],ids.mesh));m->tint[0]=1;
    }
    g::target_bind(&target);glViewport(0,0,64,64);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(scratch,world,ids,eye,sun,lit,nullptr,&error)&&r::render_stats(scratch).appearance_instances==0,
          "recover uniform skin batch after shadow pass");
    pixel(20,31,true);pixel(32,31,true);pixel(44,31,true);
    // Explicit secondary view selects only the actual middle actor and its
    // current mix, optionally using the finest mesh without altering world LOD.
    auto *portrait=r::render_create(1,server,mesh_type,texture_type,{},1);
    check(portrait&&selected.generation,"portrait scratch");
    const r::View3D view{{0,0,3},{0,0,0},{0,1,0},1,1,.1f,20};
    const r::DirectionalLightParams lighting{{0,0,1},{1,1,1},{0,0,0},{}};
    const r::RenderItem item{selected,high};
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw_entities(portrait,world,ids,&item,1,view,lighting,lit,&error)&&
          r::render_stats(portrait).submitted==1&&r::render_stats(portrait).triangles==2&&
          r::render_stats(scratch).submitted==3,"explicit portrait list preserves world pass stats");
    const auto *still_low=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,selected,ids.mesh));
    const auto *still_pose=static_cast<const r::SkinRenderer *>(e::ecs_get_const(world,selected,ids.skin));
    check(still_low&&still_low->mesh.slot==mh.slot&&still_low->mesh.generation==mh.generation&&
          still_pose&&still_pose->mix==.5f,"portrait borrows pose, leaves world LOD untouched");
    pixel(32,31,true);pixel(20,31,false);pixel(44,31,false);
    check(!r::render_draw_entities(portrait,world,ids,&item,2,view,lighting,lit,&error),"explicit list bounded before access");
    r::render_destroy(portrait);
    auto *camera_transform=static_cast<s::Transform *>(e::ecs_get(world,eye,scene.local));
    check(camera_transform!=nullptr,"camera transform");
    camera_transform->translation.z=1;
    check(s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK &&
          r::lod_update(world,ids,lod,&lod_set,1,server,mesh_type,eye,64,&lod_stats) &&
          lod_stats.reduced==0 && lod_stats.changed==3 && lod_stats.selected_triangles==6,
          "near camera restores finest detail");
    check(r::shadow_draw(shadow,world,ids,sun,sv,&error) &&
          r::shadow_stats(shadow).triangles==6,"shadow also uses high mesh");
    g::target_bind(&target);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(scratch,world,ids,eye,sun,lit,nullptr,&error) &&
          r::render_stats(scratch).triangles==6,"color pass uses same high mesh");
    auto wrong=*static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,selected,ids.mesh));
    wrong.mesh=mismatched;
    check(e::ecs_set(world,selected,ids.mesh,&wrong)==e::ECS_OK&&
          !r::render_draw(scratch,world,ids,eye,sun,lit,nullptr,&error)&&
          !r::shadow_draw(shadow,world,ids,sun,sv,&error),"both draw passes reject same-count incompatible layout");
    r::shadow_destroy(shadow);
    g::target_destroy(&target);
    r::lit_program_destroy(&lit);
    r::render_destroy(scratch);
    s::hierarchy_destroy(hierarchy);
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
    p::window_close(&window);
    puts("Skin: actual weighted GPU deformation, independent interpolated samples in one ECS draw");
}
