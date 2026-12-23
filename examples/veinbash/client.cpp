#include "actors.hpp"
#include "logistics.hpp"
#include "construction.hpp"
#include "recruitment.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/renderer3d/post.hpp"
#include "client_assets.hpp"
#include "client_actor_visuals.hpp"
#include "veingine/animation/player.hpp"
#include "client_terrain.hpp"
#include "client_water.hpp"
#include "client_profile.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace r3 = renderer3d;
namespace gfx = graphics;
namespace pl = platform;
namespace ug = ui_gl;
namespace {
constexpr int default_width = 1280, default_height = 800;
struct PlayerView {
    ecs::EcsEntity entity, headquarters;
    const StartSite *start;
};
struct Client {
    ClientAssets assets{};
    const Content *content{};
    const ClientConfig *config{};
    World world{};
    Actors *actors{};
    EconomyDefinitions economy{};
    Logistics *logistics{};
    Construction *construction{};
    Recruitment *recruitment{};
    jobs::JobPool jobs{};
    scene::Hierarchy *hierarchy{};
    r3::RenderComponents render_ids{};
    ecs::EcsComponent lod_id{};
    r3::LodStats lod_stats{};
    ActorVisualComponents actor_visual_ids{};
    r3::RenderScratch *render{};
    r3::ShadowPass *shadow{};
    r3::PostPass *post{};
    gfx::RenderTarget hdr{};
    ClientProfile profile{};
    r3::LitProgram lit{};
    PlayerView *players{};
    uint32_t *owner_index{};
    ecs::EcsEntity camera{}, light{}, first_actor{};
    ecs::EcsEntity *selection{},*pending_sites{},*new_actors{};
    ecs::EcsEntity selected_building{},delivery_target{},haul_source{};
    uint32_t selected{},pending_count{},created_sites{},build_definition{UINT32_MAX},recipe_choice{UINT32_MAX},haul_resource{UINT32_MAX},recruitment_choice{UINT32_MAX},tool_choice{UINT32_MAX},rendered_actors{};
    pl::Window window{};
    gfx::RenderError error{};
    pl::WindowError window_error{};
    ui::UiFontAtlas font{};
    gfx::Texture font_texture{};
    ui::UiContext *hud{};
    ug::UiGlRenderer hud_gl{};
    SDL_Scancode keys[8]{},production_keys[PRODUCTION_CONTROL_COUNT]{};
    r3::View3D view{};
    r3::Matrix4 vp{};
    float cx{}, cz{}, height{}, mx{}, my{}, press_x{}, press_y{}, target_x{}, target_z{};
    float start_x{}, start_z{};
    int w = default_width, h = default_height, pw = default_width, ph = default_height;
    bool running{true}, smoke{}, visible_smoke{}, failed{}, dragging{}, placing{true}, view_valid{}, target_valid{},
        smoke_commanded{}, smoke_skin_animated{};
    uint64_t last_draw_ns{}, min_draw_interval_ns{UINT64_MAX};
    uint32_t paced_draws{};
    char status[160]{};
};
bool same(ecs::EcsEntity a, ecs::EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
void status(Client &c, const char *s) { snprintf(c.status, sizeof(c.status), "%s", s); }
float clamp(float x, float low, float high) { return fminf(high, fmaxf(low, x)); }
scene::Transform *local(Client &c, ecs::EcsEntity e) {
    return static_cast<scene::Transform *>(ecs::ecs_get(c.world.ecs, e, c.world.scene.local));
}
const Actor *actor(Client &c, ecs::EcsEntity e) {
    return static_cast<const Actor *>(ecs::ecs_get_const(c.world.ecs, e, c.world.actor));
}

ui::UiColor color(const float p[3], float a = 1) { return {p[0], p[1], p[2], a}; }
bool file_path(char *out, size_t cap, const char *root, const char *name) {
    if (!root || !*root || !name || !*name)
        return false;
    int n = snprintf(out, cap, "%s%s%s", root, root[strlen(root) - 1] == '/' ? "" : "/", name);
    return n >= 0 && size_t(n) < cap;
}
bool attach_lod(Client &c,ecs::EcsEntity e,assets::AssetHandle mesh){
    uint32_t set{};
    if(!client_mesh_lod(c.assets,mesh,&set))return true;
    const r3::MeshLod lod{set};
    return ecs::ecs_add(c.world.ecs,e,c.lod_id,&lod)==ecs::ECS_OK;
}
bool attach(Client &c, ecs::EcsEntity entity, assets::AssetHandle mesh, assets::AssetHandle material, uint32_t faction) {
    r3::MeshRenderer draw{};
    draw.mesh = mesh;
    draw.material = material;
    if (faction < c.config->player_count)
        memcpy(draw.team_color, c.config->players[faction].tint, 3 * sizeof(float));
    return ecs::ecs_add(c.world.ecs, entity, c.render_ids.mesh, &draw) == ecs::ECS_OK && attach_lod(c,entity,mesh);
}
bool renderable_transform(Client &c,assets::AssetHandle mesh,assets::AssetHandle material,const scene::Transform &t){
    ecs::EcsEntity e{};
    if(ecs::ecs_spawn(c.world.ecs,{&c.render_ids.mesh,1},&e)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw{};draw.mesh=mesh;draw.material=material;
    return ecs::ecs_set(c.world.ecs,e,c.render_ids.mesh,&draw)==ecs::ECS_OK &&
           ecs::ecs_set(c.world.ecs,e,c.world.scene.local,&t)==ecs::ECS_OK && attach_lod(c,e,mesh);
}
bool renderable(Client &c,assets::AssetHandle mesh,assets::AssetHandle material,float x,float z,float scale,bool ground_anchor=true,float yaw=0){
    scene::Transform t{};float elevation{};
    if(ground_anchor&&!map_sample(c.world.map,x,z,&elevation))return false;
    t.translation={x,elevation,z};t.scale={scale,scale,scale};
    t.rotation={0,sinf(yaw*.5f),0,cosf(yaw*.5f)};
    return renderable_transform(c,mesh,material,t);
}
PlacementStatus placement_preview(Client &c,uint32_t definition,float x,float z,bool initial){
    const auto owner=c.players[c.config->local_player].entity;
    if(definition>=c.content->building_count)return PLACEMENT_INVALID;
    if(!initial&&c.created_sites>=c.config->construction_limit)return PLACEMENT_LIMIT;
    const auto valid=initial?world_check_headquarters_placement(&c.world,owner,x,z):
                             world_check_building_placement(&c.world,owner,definition,x,z);
    if(valid!=PLACEMENT_OK)return valid;
    return logistics_storage_placement_clear(c.logistics,definition,x,z)?PLACEMENT_OK:PLACEMENT_BLOCKED;
}
const char *placement_label(PlacementStatus p){
    switch(p){
    case PLACEMENT_OK:return "AVAILABLE";
    case PLACEMENT_OCCUPIED:return "Occupied by unit or building";
    case PLACEMENT_BLOCKED:return "Terrain or storage access blocked";
    case PLACEMENT_OUTSIDE_MAP:return "Outside map";
    case PLACEMENT_LIMIT:return "Construction limit reached";
    case PLACEMENT_ALREADY_PLACED:return "Headquarters already placed";
    default:return "Invalid placement";
    }
}
bool place(Client &c, unsigned side, float x, float z) {
    const uint32_t definition=c.players[side].start->building;
    if(!logistics_storage_placement_clear(c.logistics,definition,x,z)){status(c,"Storage access blocked or outside map.");return false;}
    ecs::EcsEntity entity{};
    const auto result = world_place_headquarters(&c.world, c.players[side].entity, x, z, &entity);
    if (result != PLACEMENT_OK) {
        switch (result) {
        case PLACEMENT_BLOCKED:
            status(c, "Blocked terrain: choose a clear footprint.");
            break;
        case PLACEMENT_OCCUPIED:
            status(c, "Footprint occupied.");
            break;
        case PLACEMENT_OUTSIDE_MAP:
            status(c, "Footprint outside the map.");
            break;
        default:
            status(c, "Placement rejected.");
            break;
        }
        return false;
    }
    const auto *b = static_cast<const Building *>(ecs::ecs_get_const(c.world.ecs, entity, c.world.building));
    if (!b || b->definition >= c.assets.building_count ||
        logistics_register_building(c.logistics,entity)!=INVENTORY_OK ||
        !attach(c, entity, c.assets.buildings[b->definition], c.assets.building_materials[b->definition], side)) {
        c.failed = true;
        return false; // Authoritative placement succeeded: stop rather than lie about visual state.
    }
    c.players[side].headquarters = entity;
    if (side == c.config->local_player) {
        c.placing = false;
        status(c, "Settlement founded. Select your people and issue movement orders.");
    }
    return true;
}
bool create_world(Client &c) {
    status(c, "Resolve resident content");
    c.content = client_content(c.assets);
    c.config = client_config(c.assets);
    const auto *raw=client_economy(c.assets);
    char error[512]{};
    if (!c.content || !c.config || !raw || !economy_resolve(*raw,*c.content,&c.economy,size_t(c.config->economy_budget_mib)*1024*1024,error,sizeof(error))) {
        fprintf(stderr,"Economy configuration: %s\n",error);return false;
    }
    // Each actor can have a tool and a cargo child. Capacity derives from
    // configured maximum live population, not initial deployment.
    const uint64_t capacity = 3 * uint64_t(c.config->actor_limit) + 2 * uint64_t(c.config->player_count) +
        c.economy.deposit_count + c.assets.scenery_count + c.content->object_count + c.assets.bridge_count + uint64_t(c.assets.water_mesh.generation!=0) + c.config->construction_limit + 4;
    status(c, "Create authoritative ECS world and terrain overlay");
    if (capacity > UINT32_MAX ||
        !world_create(&c.world, c.content,
                      {{uint32_t(capacity), 32, 48}, size_t(c.config->terrain_budget_mib) * 1024 * 1024}))
        return false;
    status(c, "Register renderer components and hierarchy");
    c.hierarchy = scene::hierarchy_create(uint32_t(capacity));
    if (!c.hierarchy || r3::render_register(c.world.ecs, c.world.scene, &c.render_ids) != ecs::ECS_OK||
        r3::lod_register(c.world.ecs,c.render_ids,&c.lod_id)!=ecs::ECS_OK || !actor_visual_register(c.world,&c.actor_visual_ids))
        return false;
    status(c, "Resolve and create configured players");
    c.players = static_cast<PlayerView *>(calloc(c.config->player_count, sizeof(PlayerView)));
    c.owner_index = static_cast<uint32_t *>(calloc(c.world.max_entities, sizeof(uint32_t)));
    if (!c.players || !c.owner_index)
        return false;
    for (uint32_t i = 0; i < c.config->player_count; ++i) {
        uint32_t index{};
        if (!content_find_start(*c.content, c.config->players[i].start, &index))
            return false;
        c.players[i].start = &c.content->starts[index];
        if (world_add_player(&c.world, c.players[i].start->building, &c.players[i].entity) != ecs::ECS_OK)
            return false;
        if (c.players[i].entity.index >= c.world.max_entities)
            return false;
        c.owner_index[c.players[i].entity.index] = i + 1;
    }
    status(c, "Create actor runtime and logistics");
    c.actors = actors_create(&c.world, {c.config->actor_limit, c.config->route_count,
                                        size_t(c.config->flow_budget_mib) * 1024 * 1024,
                                        c.config->estimated_move_cost});
    c.logistics=logistics_create(&c.world,c.actors,&c.economy,{c.config->inventory_stacks,c.config->inventory_terms,
        size_t(c.config->inventory_budget_mib)*1024*1024});
    if(!c.actors||!c.logistics||c.assets.deposit_count!=c.economy.deposit_count)return false;
    c.construction=construction_create(&c.world,c.actors,c.logistics,&c.economy);
    c.recruitment=recruitment_create(&c.world,c.actors,c.logistics,&c.economy);
    c.pending_sites=static_cast<ecs::EcsEntity *>(calloc(c.config->construction_limit,sizeof(ecs::EcsEntity)));
    if(!c.construction||!c.recruitment||(c.config->construction_limit&&!c.pending_sites))return false;
    for(uint32_t i=0;i<c.economy.building_count;++i)
        if(c.economy.buildings[i].construction_ns&&!c.assets.site_meshes[i].generation)return false;
    for(uint32_t i=0;i<c.economy.deposit_count;++i)
        if(!attach(c,logistics_deposit_entity(c.logistics,i),c.assets.deposit_meshes[i],c.assets.deposit_materials[i],UINT32_MAX))return false;
    status(c, "Place configured nonlocal headquarters");
    for (uint32_t i = 0; i < c.config->player_count; ++i)
        if (i != c.config->local_player && !place(c, i, c.players[i].start->x, c.players[i].start->z))
            return false;
    if (c.config->workers &&
        jobs::job_pool_open(&c.jobs, {c.config->workers, size_t(c.config->workers + 1) * 4,
                                      c.config->job_grain, c.config->job_min_items, c.config->job_min_cost})
                .status != jobs::job_ok)
        return false;
    c.selection = static_cast<ecs::EcsEntity *>(calloc(c.config->actor_limit, sizeof(ecs::EcsEntity)));
    c.new_actors = static_cast<ecs::EcsEntity *>(calloc(c.config->actor_limit, sizeof(ecs::EcsEntity)));
    auto *spawns = static_cast<ActorSpawn *>(calloc(c.config->spawn_count, sizeof(ActorSpawn)));
    auto *entities = static_cast<ecs::EcsEntity *>(calloc(c.config->spawn_count, sizeof(ecs::EcsEntity)));
    bool ok = c.actors && c.selection && c.new_actors && spawns && entities;
    for (uint32_t i = 0; ok && i < c.config->spawn_count; ++i) {
        const auto &s = c.config->spawns[i];
        uint32_t index{};
        ok = content_find_actor(*c.content, s.definition, &index);
        spawns[i] = {c.players[s.owner].entity, index, s.x, s.z};
    }
    status(c, "Spawn authored actor deployment");
    if (ok) {
        const auto result = actors_spawn(c.actors, spawns, c.config->spawn_count, entities);
        if (result != ACTORS_OK)
            fprintf(stderr, "Actor deployment status=%u\n", unsigned(result));
        ok = result == ACTORS_OK;
    }
    for (uint32_t i = 0; ok && i < c.config->spawn_count; ++i) {
        const auto faction = c.config->spawns[i].owner;
        ok = logistics_register_actor(c.logistics,entities[i])==INVENTORY_OK &&
            attach(c, entities[i], c.assets.actors[spawns[i].definition], c.assets.actor_materials[spawns[i].definition], faction)&&
            actor_visual_attach(c.world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.logistics),entities[i]);
        if (faction == c.config->local_player && !c.first_actor.generation)
            c.first_actor = entities[i];
    }
    free(spawns);
    free(entities);
    if (!ok)
        return false;
    c.rendered_actors=c.config->spawn_count;
    logistics_finish_bootstrap(c.logistics);
    status(c, "Attach generated terrain mesh");
    if (!renderable(c, c.assets.terrain, c.assets.terrain_material, 0, 0, 1,false))
        return false;
    status(c,"Attach actual water surface and bridge decks");
    if(c.assets.water_mesh.generation&&!renderable(c,c.assets.water_mesh,c.assets.water_material,0,0,1,false))return false;
    const auto *bridges=client_visuals(c.assets);
    if(!bridges||bridges->bridge_count!=c.content->terrain.bridge_count)return false;
    for(uint32_t i=0;i<c.assets.bridge_count;++i){
        const auto &b=c.content->terrain.bridges[i];const auto &art=bridges->bridges[i];
        float x0{},z0{},x1{},z1{};
        if(!terrain_bridge_rect(c.content->terrain,b,&x0,&z0,&x1,&z1))return false;
        scene::Transform t{};t.translation={(x0+x1)*.5f,b.height,(z0+z1)*.5f};
        const float span=b.along_x?x1-x0:z1-z0,lane=b.along_x?z1-z0:x1-x0;
        t.scale={span/art.span,1,lane/art.lane};
        if(!b.along_x){const float sin45=sqrtf(.5f);t.rotation={0,sin45,0,sin45};}
        if(!renderable_transform(c,c.assets.bridge_meshes[i],c.assets.bridge_materials[i],t))return false;
    }
    status(c,"Attach authored world objects");
    for(uint32_t i=0;i<c.content->object_count;++i){
        const auto &object=c.content->objects[i];assets::AssetHandle mesh{},material{};
        if(!client_bound_mesh(c.assets,object.mesh,&mesh,&material)||
           !renderable(c,mesh,material,object.x,object.z,object.scale,true,object.yaw))return false;
    }
    const auto *visual=client_visuals(c.assets);
    if(!visual||visual->scenery_count!=c.assets.scenery_count)return false;
    for(uint32_t i=0;i<visual->scenery_count;++i){
        const auto &s=visual->scenery[i];uint32_t cell{};
        if(!map_world_to_cell(c.world.map,s.x,s.z,&cell)||
           !renderable(c,c.assets.scenery_meshes[i],c.assets.scenery_materials[i],s.x,s.z,s.scale,true,s.yaw))return false;
    }
    status(c, "Create camera and directional light");
    if (ecs::ecs_spawn(c.world.ecs, {&c.render_ids.camera, 1}, &c.camera) != ecs::ECS_OK ||
        ecs::ecs_spawn(c.world.ecs, {&c.render_ids.light, 1}, &c.light) != ecs::ECS_OK)
        return false;
    r3::DirectionalLight light{};
    for(unsigned i=0;i<3;++i)light.color[i]=c.config->colors.light[i]*c.config->sun_intensity;
    memcpy(light.ambient, c.config->colors.ambient, sizeof(light.ambient));
    auto &env=light.environment;
    env.hemisphere=true;
    memcpy(env.sky,c.config->sky,sizeof(env.sky));memcpy(env.ground,c.config->bounce,sizeof(env.ground));
    memcpy(env.rim_color,c.config->rim,sizeof(env.rim_color));memcpy(env.fog_color,c.config->fog,sizeof(env.fog_color));
    env.rim_strength=c.config->rim_strength; env.rim_power=c.config->rim_power;
    env.fog_density=c.config->fog_density; env.fog_height_falloff=c.config->fog_falloff;env.fog_base_height=c.config->fog_base;
    if (ecs::ecs_set(c.world.ecs, c.light, c.render_ids.light, &light) != ecs::ECS_OK)
        return false;
    auto *lt = local(c, c.light);
    if (!lt)
        return false;
    lt->rotation = {c.config->sun_rotation[0],c.config->sun_rotation[1],c.config->sun_rotation[2],c.config->sun_rotation[3]};
    c.cx = c.players[c.config->local_player].start->x;
    c.cz = c.players[c.config->local_player].start->z;
    c.height = c.config->camera_height;
    status(c, "Choose your HQ. Green footprint is valid; confirm suggested site or left click.");
    return true;
}
bool init(Client &c, const char *root, const char *scenario, const char *view, const char *economy, const char *visuals) {
    // Load configuration after creating an owning GL context, then set the
    // authored title. This prevents a second bootstrap asset registry.
    if (!pl::window_open(&c.window, {"Veinbash", c.w, c.h, 3, 3, 0, c.smoke&&!c.visible_smoke, true}, &c.window_error))
        return false;
    status(c, "Preload content, models and client configuration");
    if (!client_assets_create(&c.assets, root, scenario, view, economy, visuals)) return false;
    status(c, "Rasterize the font from confined AssetServer bytes");
    const auto *font_data = static_cast<const assets::RawBytes *>(
        assets::asset_get(c.assets.server, c.assets.font, c.assets.raw_type));
    const ui::UiCodepointRange glyphs[] = {{32, 126}};
    if (!font_data || ui::ui_font_build_memory(&c.font, font_data->bytes, font_data->size,
        {nullptr, 22, 512, 512, 128, glyphs, 1, '?'}) != ui::UI_OK) return false;
    // Atlas owns its raster/glyph data. Release temporary source bytes before
    // creating the world, which borrows content for a frozen read-only phase.
    font_data = nullptr;
    if (assets::asset_release(c.assets.server, c.assets.font) != assets::ASSET_OK) return false;
    c.assets.font = {};
    if (!create_world(c)) return false;
    status(c, "Configure window, camera controls and HUD");
    SDL_SetWindowTitle(c.window.handle, c.config->title);
    SDL_SetWindowSize(c.window.handle, int(c.config->window_width), int(c.config->window_height));
    SDL_SetWindowMinimumSize(c.window.handle, 960, 640);
    for (unsigned i = 0; i < 8; ++i) {
        c.keys[i] = SDL_GetScancodeFromName(c.config->input[i]);
        if (c.keys[i] == SDL_SCANCODE_UNKNOWN)
            return false;
        for(unsigned j=0;j<i;++j)if(c.keys[i]==c.keys[j])return false;
    }
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i){
        c.production_keys[i]=SDL_GetScancodeFromName(c.config->production_input[i]);
        if(c.production_keys[i]==SDL_SCANCODE_UNKNOWN)return false;
        for(const auto key:c.keys)if(key==c.production_keys[i])return false;
        for(unsigned j=0;j<i;++j)if(c.production_keys[j]==c.production_keys[i])return false;
    }
    c.render =
        r3::render_create(c.world.max_entities, c.assets.server, c.assets.mesh_type, c.assets.texture_type,c.assets.material_type,c.config->actor_limit*3);
    c.shadow=r3::shadow_create(c.world.max_entities,int(c.config->shadow_resolution),c.assets.server,c.assets.mesh_type,c.assets.texture_type,&c.error,c.assets.material_type,c.config->actor_limit*3);
    if (!gfx::texture_create(&c.font_texture, int(c.font.width), int(c.font.height),
                            gfx::TextureFormat::mask8, gfx::TextureFilter::linear, c.font.pixels, &c.error))
        return false;
    c.font.font.texture = c.font_texture.id;
    ui::ui_font_release_pixels(&c.font);
    c.hud = ui::ui_create({65536, 4096, 8, c.font_texture.id, {}, {.5f / c.font.width, .5f / c.font.height}});
    c.post = r3::post_create(&c.error);
    const bool ready = c.render && c.shadow && c.post && c.hud && r3::lit_program_create(&c.lit, &c.error) &&
                       ug::ui_gl_create(&c.hud_gl, &c.error);
    if (ready)
        status(c, "Choose your HQ. Green footprint is valid; confirm suggested site or left click.");
    return ready;
}
void cleanup(Client &c) {
    ui::ui_destroy(c.hud);
    if (c.window.context) {
        ug::ui_gl_destroy(&c.hud_gl);
        gfx::texture_destroy(&c.font_texture);
        r3::lit_program_destroy(&c.lit);
        profile_destroy(&c.profile);
        r3::post_destroy(c.post);
        gfx::target_destroy(&c.hdr);
    }
    ui::ui_font_destroy(&c.font);
    r3::shadow_destroy(c.shadow);
    r3::render_destroy(c.render);
    scene::hierarchy_destroy(c.hierarchy);
    if (c.jobs.state)
        jobs::job_pool_close(&c.jobs);
    recruitment_destroy(c.recruitment);
    construction_destroy(c.construction);
    logistics_destroy(c.logistics);
    actors_destroy(c.actors);
    world_destroy(&c.world);
    economy_definitions_destroy(&c.economy);
    free(c.selection);free(c.pending_sites);free(c.new_actors);
    free(c.players);
    free(c.owner_index);
    client_assets_destroy(&c.assets);
    pl::window_close(&c.window);
}
bool camera(Client &c) {
    auto *t = local(c, c.camera);
    if (!t)
        return false;
    const auto &cfg = *c.config;
    const float h = c.height, p = cfg.camera_pitch;
    float elevation{};
    if(!map_sample(c.world.map,c.cx,c.cz,&elevation))return false;
    t->translation = {c.cx, elevation+h, c.cz + h / tanf(p)};
    t->rotation = {-sinf(p * .5f), 0, 0, cosf(p * .5f)};
    const float far_plane = 4 * fmaxf(c.content->map_width, c.content->map_depth) + cfg.max_height * 3;
    r3::Camera3D cam{cfg.camera_fov, float(c.pw) / c.ph, .15f, far_plane};
    c.view = {{t->translation.x, t->translation.y, t->translation.z},
              {c.cx, elevation, c.cz},
              {0, 1, 0},
              cam.vertical_fov,
              cam.aspect,
              cam.near_plane,
              cam.far_plane};
    return ecs::ecs_set(c.world.ecs, c.camera, c.render_ids.camera, &cam) == ecs::ECS_OK &&
           scene::hierarchy_update(c.hierarchy, c.world.ecs, c.world.scene) == scene::HIERARCHY_OK &&
           r3::camera3d_matrix(&c.vp, c.view);
}
bool project(Client &c, scene::Vec3 p, r3::ScreenPoint3D *o) {
    return c.view_valid && r3::project3d(o, c.vp, {p.x, p.y, p.z}, float(c.w), float(c.h)) &&
           o->depth >= -1 && o->depth <= 1;
}
bool project_ground(Client &c,float x,float z,r3::ScreenPoint3D *o,float offset=0) {
    float h{};return map_sample(c.world.map,x,z,&h)&&project(c,{x,h+offset,z},o);
}
bool ground(Client &c, float x, float y, float *gx, float *gz) {
    r3::Ray3D ray{};
    if (!c.view_valid || !r3::camera3d_ray(&ray, c.view, x, y, float(c.w), float(c.h)))return false;
    const float o[]{ray.origin.x,ray.origin.y,ray.origin.z},d[]{ray.direction.x,ray.direction.y,ray.direction.z};
    double t{};
    if(!world_surface_raycast(c.content->terrain,o,d,&t))return false;
    *gx = float(double(o[0])+double(d[0])*t);
    *gz = float(double(o[2])+double(d[2])*t);
    uint32_t cell{};
    return map_world_to_cell(c.world.map, *gx, *gz, &cell);
}
template <typename F> void visit_actors(Client &c, F f) {
    const ecs::EcsComponent ids[]{c.world.scene.local, c.world.actor};
    ecs::EcsQuery q{};
    ecs::EcsBatch b{};
    if (ecs::ecs_query_begin(c.world.ecs, {ids, 2}, {}, &q) != ecs::ECS_OK)
        return;
    while (ecs::ecs_query_next(&q, &b) == ecs::ECS_OK) {
        size_t sa{}, st{};
        auto *values = static_cast<const Actor *>(ecs::ecs_batch_column(&b, c.world.actor, &sa));
        auto *positions =
            static_cast<const scene::Transform *>(ecs::ecs_batch_column(&b, c.world.scene.local, &st));
        if (!values || !positions || sa != sizeof(Actor) || st != sizeof(scene::Transform))
            return;
        for (uint32_t i = 0; i < b.count; ++i)
            f(b.entities[i], values[i], positions[i]);
    }
}
const r3::Mesh3D *actor_mesh(Client &c, const Actor &a) {
    if (a.definition >= c.assets.actor_count)
        return nullptr;
    return static_cast<const r3::Mesh3D *>(
        assets::asset_get(c.assets.server, c.assets.actors[a.definition], c.assets.mesh_type));
}
const r3::Bounds3D *actor_bounds(Client &c,const Actor &a){
    if(a.definition>=c.assets.actor_count)return nullptr;
    const auto &skin=c.assets.skins[a.definition];
    if(skin.rig.generation)return &skin.bounds;
    const auto *mesh=actor_mesh(c,a);
    return mesh&&mesh->has_bounds?&mesh->bounds:nullptr;
}
scene::Vec3 actor_center(Client &c, const Actor &a, const scene::Transform &t) {
    auto p=t.translation;
    const auto *bounds=actor_bounds(c,a);
    if(bounds)p.y+=(bounds->min[1]+bounds->max[1])*.5f;
    return p;
}
bool intersect(const r3::Ray3D &ray, const r3::Bounds3D &bounds, double *distance) {
    const float o[]{ray.origin.x, ray.origin.y, ray.origin.z},
        d[]{ray.direction.x, ray.direction.y, ray.direction.z};
    double near = 0, far = INFINITY;
    for (unsigned i = 0; i < 3; ++i) {
        if (!d[i]) {
            if (o[i] < bounds.min[i] || o[i] > bounds.max[i])
                return false;
            continue;
        }
        double a = (double(bounds.min[i]) - o[i]) / d[i], b = (double(bounds.max[i]) - o[i]) / d[i];
        near = fmax(near, fmin(a, b));
        far = fmin(far, fmax(a, b));
        if (near > far)
            return false;
    }
    *distance = near;
    return true;
}
ecs::EcsEntity pick(Client &c, float x, float y) {
    r3::Ray3D ray{};
    if (!c.view_valid || !r3::camera3d_ray(&ray, c.view, x, y, float(c.w), float(c.h)))
        return {};
    ecs::EcsEntity hit{}, tolerance{};
    double depth = INFINITY;
    float nearest = c.config->pick_radius * c.config->pick_radius;
    visit_actors(c, [&](ecs::EcsEntity e, const Actor &a, const scene::Transform &t) {
        if (!same(a.owner, c.players[c.config->local_player].entity) || a.hp <= 0)
            return;
        const auto *bounds = actor_bounds(c, a);
        const auto *global = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(c.world.ecs, e, c.world.scene.global));
        if (bounds && global) {
            r3::Bounds3D b{};
            double dist{};
            if (r3::bounds_transform(&b, *bounds, global->matrix.values) && intersect(ray, b, &dist) &&
                dist < depth) {
                depth = dist;
                hit = e;
            }
        }
        r3::ScreenPoint3D p{};
        if (project(c, actor_center(c, a, t), &p)) {
            float dx = p.x - x, dy = p.y - y, d = dx * dx + dy * dy;
            if (d < nearest) {
                nearest = d;
                tolerance = e;
            }
        }
    });
    return hit.generation ? hit : tolerance;
}
const Building *owned_building(Client &c,ecs::EcsEntity e){
    const auto *b=static_cast<const Building *>(ecs::ecs_get_const(c.world.ecs,e,c.world.building));
    return b&&same(b->owner,c.players[c.config->local_player].entity)&&b->definition<c.assets.building_count?b:nullptr;
}
template<typename F> void visit_buildings(Client &c,F f){
    const ecs::EcsComponent ids[]{c.world.scene.local,c.world.building};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{ids,2},{},&query)!=ecs::ECS_OK)return;
    while(ecs::ecs_query_next(&query,&batch)==ecs::ECS_OK){
        size_t st{},sb{};
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,ids[0],&st));
        const auto *b=static_cast<const Building *>(ecs::ecs_batch_column(&batch,ids[1],&sb));
        if(!t||!b||st!=sizeof(scene::Transform)||sb!=sizeof(Building))return;
        for(uint32_t i=0;i<batch.count;++i)f(batch.entities[i],b[i],t[i]);
    }
}
ecs::EcsEntity pick_building(Client &c,float x,float y){
    r3::Ray3D ray{};if(!c.view_valid||!r3::camera3d_ray(&ray,c.view,x,y,float(c.w),float(c.h)))return {};
    ecs::EcsEntity hit{};double depth=INFINITY;
    visit_buildings(c,[&](ecs::EcsEntity e,const Building &b,const scene::Transform &){
        if(!same(b.owner,c.players[c.config->local_player].entity)||b.definition>=c.assets.building_count)return;
        const auto h=b.finished?c.assets.buildings[b.definition]:c.assets.site_meshes[b.definition];
        const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(c.assets.server,h,c.assets.mesh_type));
        const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(c.world.ecs,e,c.world.scene.global));
        r3::Bounds3D bounds{};double d{};
        if(mesh&&mesh->has_bounds&&global&&r3::bounds_transform(&bounds,mesh->bounds,global->matrix.values)&&
           intersect(ray,bounds,&d)&&d<depth){depth=d;hit=e;}
    });
    return hit;
}
void cycle_resource(Client &c){
    const auto *b=owned_building(c,c.haul_source);const uint32_t count=c.content->resource_count;
    if(!b||!count){c.haul_resource=UINT32_MAX;return;}
    auto *stock=logistics_inventory(c.logistics);
    const uint32_t start=c.haul_resource<count?c.haul_resource:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);uint64_t qty{};
        if(inventory_quantity(stock,c.haul_source,r,&qty)&&qty){c.haul_resource=r;return;}
    }
    c.haul_resource=UINT32_MAX;
}
bool refresh_recruits(Client &c){
    const uint32_t live=actors_stats(c.actors).actors;
    if(live==c.rendered_actors)return true;
    if(live<c.rendered_actors||live>c.config->actor_limit)return false;
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{&c.world.actor,1},{&c.render_ids.mesh,1},&query)!=ecs::ECS_OK)return false;
    uint32_t count=0;ecs::EcsStatus result{};
    while((result=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        if(batch.count>c.config->actor_limit-count)return false;
        memcpy(c.new_actors+count,batch.entities,size_t(batch.count)*sizeof(ecs::EcsEntity));count+=batch.count;
    }
    if(result!=ecs::ECS_END||count!=live-c.rendered_actors)return false;
    // No ECS structural mutation while a query/batch is borrowed.
    for(uint32_t i=0;i<count;++i){
        const auto e=c.new_actors[i];const auto *a=actor(c,e);
        if(!a||a->definition>=c.assets.actor_count||a->owner.index>=c.world.max_entities)return false;
        const uint32_t encoded=c.owner_index[a->owner.index];
        if(!encoded||encoded>c.config->player_count||!same(a->owner,c.players[encoded-1].entity))return false;
        const uint32_t definition=a->definition;
        if(!attach(c,e,c.assets.actors[definition],c.assets.actor_materials[definition],encoded-1)||
           !actor_visual_attach(c.world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.logistics),e))return false;
    }
    c.rendered_actors=live;
    status(c,"Training completed. New workers need real equipment.");
    return true;
}
void cycle_tool(Client &c){
    const uint32_t count=c.economy.tool_count;
    if(!count){c.tool_choice=UINT32_MAX;return;}
    uint32_t current=count-1;
    for(uint32_t i=0;i<count;++i)if(c.economy.tools[i].resource==c.tool_choice){current=i;break;}
    c.tool_choice=c.economy.tools[(current+1)%count].resource;
}
void cycle_recruitment(Client &c){
    const auto *b=owned_building(c,c.selected_building);const uint32_t count=c.economy.recruitment_count;
    if(!b||!b->finished||!count){c.recruitment_choice=UINT32_MAX;return;}
    const uint32_t start=c.recruitment_choice<count?c.recruitment_choice:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);
        if(c.economy.recruitments[r].building==b->definition){c.recruitment_choice=r;return;}
    }
    c.recruitment_choice=UINT32_MAX;
}
void cycle_recipe(Client &c){
    const auto *b=owned_building(c,c.selected_building);const uint32_t count=c.economy.recipe_count;
    if(!b||!b->finished||!count){c.recipe_choice=UINT32_MAX;return;}
    const uint32_t start=c.recipe_choice<count?c.recipe_choice:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);
        if(c.economy.recipes[r].building==b->definition){c.recipe_choice=r;return;}
    }
    c.recipe_choice=UINT32_MAX;
}
void choose_building(Client &c,ecs::EcsEntity e){
    c.selected=0;c.selected_building=e;
    if(!owned_building(c,e))return;
    c.delivery_target=c.haul_source=e;c.haul_resource=UINT32_MAX;c.recipe_choice=UINT32_MAX;
    cycle_resource(c);cycle_recipe(c);c.recruitment_choice=UINT32_MAX;
}
void cycle_build(Client &c){
    if(c.placing||!c.config->construction_limit)return;
    const uint32_t n=c.economy.building_count;if(!n)return;
    const uint32_t start=c.build_definition<n?c.build_definition:n-1;
    for(uint32_t i=1;i<=n;++i){
        const uint32_t b=uint32_t((uint64_t(start)+i)%n);
        if(c.economy.buildings[b].construction_ns){c.build_definition=b;c.selected_building={};c.selected=0;return;}
    }
    c.build_definition=UINT32_MAX;
}
bool place_site(Client &c,uint32_t definition,float x,float z){
    if(c.created_sites>=c.config->construction_limit||definition>=c.assets.building_count)return false;
    ecs::EcsEntity site{};const uint32_t side=c.config->local_player;
    const auto s=construction_place(c.construction,c.players[side].entity,definition,x,z,&site);
    if(s!=CONSTRUCTION_OK){snprintf(c.status,sizeof(c.status),"Construction placement rejected (%u).",unsigned(s));return false;}
    if(!attach(c,site,c.assets.site_meshes[definition],c.assets.site_materials[definition],side)){
        c.failed=true;return false;
    }
    c.pending_sites[c.pending_count++]=site;++c.created_sites;c.build_definition=UINT32_MAX;
    choose_building(c,site);status(c,"Site placed. Select workers, right-click deposits to supply it.");return true;
}
bool refresh_sites(Client &c){
    for(uint32_t i=0;i<c.pending_count;){
        const auto e=c.pending_sites[i];const auto *b=owned_building(c,e);
        if(!b)return false;
        if(!b->finished){++i;continue;}
        auto *draw=static_cast<r3::MeshRenderer *>(ecs::ecs_get(c.world.ecs,e,c.render_ids.mesh));
        if(!draw)return false;
        draw->mesh=c.assets.buildings[b->definition];draw->material=c.assets.building_materials[b->definition];
        c.pending_sites[i]=c.pending_sites[--c.pending_count];
        status(c,"Construction completed. Select the facility and start a recipe.");
    }
    return true;
}
bool contains(const Client &c, ecs::EcsEntity e) {
    for (uint32_t i = 0; i < c.selected; ++i)
        if (same(c.selection[i], e))
            return true;
    return false;
}
void select_one(Client &c, ecs::EcsEntity e, bool add) {
    c.selected_building={};
    if (!add)
        c.selected = 0;
    if (e.generation && !contains(c, e) && c.selected < c.config->actor_limit)
        c.selection[c.selected++] = e;
}
void select_box(Client &c, float x, float y, bool add) {
    c.selected_building={};
    if (!add)
        c.selected = 0;
    const float l = fminf(c.press_x, x), r = fmaxf(c.press_x, x), t = fminf(c.press_y, y),
                b = fmaxf(c.press_y, y);
    visit_actors(c, [&](ecs::EcsEntity e, const Actor &a, const scene::Transform &tr) {
        if (!same(a.owner, c.players[c.config->local_player].entity) || a.hp <= 0)
            return;
        r3::ScreenPoint3D p{};
        if (project(c, actor_center(c, a, tr), &p) && p.x >= l && p.x <= r && p.y >= t && p.y <= b)
            select_one(c, e, true);
    });
}
void cancel_worker_construction(Client &c,ecs::EcsEntity worker){
    const auto owner=c.players[c.config->local_player].entity;
    for(uint32_t i=0;i<c.pending_count;++i){
        ConstructionTask task{};
        if(construction_task(c.construction,c.pending_sites[i],&task)&&same(task.worker,worker))
            construction_cancel(c.construction,owner,c.pending_sites[i]);
    }
}
bool issue_move(Client &c, float x, float y) {
    const auto owner=c.players[c.config->local_player].entity;
    const auto target=pick_building(c,x,y);
    if(c.selected&&target.generation){
        const auto *b=owned_building(c,target);
        if((SDL_GetModState()&SDL_KMOD_CTRL)&&c.haul_resource<c.content->resource_count&&
           owned_building(c,c.haul_source)&&!same(c.haul_source,target)){
            auto *stock=logistics_inventory(c.logistics);uint64_t quantity{};
            if(!inventory_quantity(stock,c.haul_source,c.haul_resource,&quantity)||!quantity){
                status(c,"Choose an available resource in the source building.");return false;
            }
            cancel_worker_construction(c,c.selection[0]);
            const auto s=logistics_haul(c.logistics,owner,c.selection[0],c.haul_source,target,{c.haul_resource,quantity});
            snprintf(c.status,sizeof(c.status),"Haul order: %s (%u).",s==LOGISTICS_OK?"assigned":"rejected",unsigned(s));
            return s==LOGISTICS_OK;
        }
        if(b&&!b->finished){
            const auto worker=c.selection[0];
            cancel_worker_construction(c,worker);
            logistics_cancel(c.logistics,owner,worker);
            const auto s=construction_assign(c.construction,owner,worker,target);
            snprintf(c.status,sizeof(c.status),"Construction: %s (%u). Supply required stock first.",s==CONSTRUCTION_OK?"assigned":"rejected",unsigned(s));
            return s==CONSTRUCTION_OK;
        }
    }
    float gx{}, gz{};
    LogisticsAccess access{};
    const bool to_storage=target.generation&&c.selected&&logistics_building_access(c.logistics,owner,target,&access);
    if(to_storage){gx=access.x;gz=access.z;}
    if (!c.selected || (!to_storage&&!ground(c, x, y, &gx, &gz))) {
        status(c, "Select people and choose a map destination.");
        return false;
    }
    const auto storage=owned_building(c,c.delivery_target)?c.delivery_target:c.players[c.config->local_player].headquarters;
    // The projected selection is still authority-checked by Logistics. Resource
    // sites are projected from actual data rather than a separate decorative map.
    uint32_t deposit=UINT32_MAX;double nearest=INFINITY;
    for(uint32_t i=0;i<c.economy.deposit_count;++i){
        const auto &d=c.economy.deposits[i];const double dx=double(gx)-d.x,dz=double(gz)-d.z,dist=dx*dx+dz*dz;
        if(dist<=double(d.interact_range)*d.interact_range&&dist<nearest){deposit=i;nearest=dist;}
    }
    if(!to_storage&&deposit!=UINT32_MAX && storage.generation){
        uint32_t assigned=0;
        for(uint32_t i=0;i<c.selected;++i){
            cancel_worker_construction(c,c.selection[i]);
            if(logistics_assign(c.logistics,owner,c.selection[i],logistics_deposit_entity(c.logistics,deposit),storage)==LOGISTICS_OK)++assigned;
        }
        snprintf(c.status,sizeof(c.status),"Gather/deliver assigned: %u/%u. Tool and access required.",assigned,c.selected);
        return assigned>0;
    }
    for(uint32_t i=0;i<c.selected;++i){
        cancel_worker_construction(c,c.selection[i]);logistics_cancel(c.logistics,owner,c.selection[i]);
    }
    const auto result = actors_move(c.actors,owner,c.selection,c.selected,gx,gz);
    if (result != ACTORS_OK) {
        status(c, result == ACTORS_NO_PATH ? "No navigable route to this destination."
                                           : "Movement order rejected.");
        return false;
    }
    c.target_x = gx;
    c.target_z = gz;
    c.target_valid = true;
    status(c, to_storage?"Move to actual storage access. Equip when arrived.":"Movement order issued.");
    return true;
}
ui::UiRect minimap(const Client &c) {
    return {12, float(c.h) - c.config->hud_height + 12, float(c.config->map_side), float(c.config->map_side)};
}
bool inside(ui::UiRect r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}
void pan_to(Client &c, float x, float z) {
    const float w=c.content->map_width*.5f,d=c.content->map_depth*.5f;
    c.cx=clamp(x,-w,nextafterf(w,-INFINITY));
    c.cz=clamp(z,-d,nextafterf(d,-INFINITY));
}
bool found_suggested(Client &c){
    if(!c.placing)return false;
    const auto *start=c.players[c.config->local_player].start;
    pan_to(c,start->x,start->z);
    const auto preflight=placement_preview(c,start->building,start->x,start->z,true);
    if(preflight!=PLACEMENT_OK){status(c,placement_label(preflight));return false;}
    return place(c,c.config->local_player,start->x,start->z);
}
bool view_input(Client &c, float x, float y, bool right) {
    if (!c.view_valid)
        return false;
    const auto map = minimap(c);
    if (inside(map, x, y)) {
        pan_to(c, (x - map.x) / map.width * c.content->map_width - c.content->map_width * .5f,
               (y - map.y) / map.height * c.content->map_depth - c.content->map_depth * .5f);
        return true;
    }
    if (y < c.config->header_height || y > c.h - c.config->hud_height)
        return false;
    if (right){
        if(c.placing){status(c,"Found your headquarters first: use the suggested site or left click a clear footprint.");return false;}
        return issue_move(c,x,y);
    }
    if (c.placing||c.build_definition!=UINT32_MAX) {
        float gx{}, gz{};
        return ground(c, x, y, &gx, &gz) &&
            (c.placing?place(c,c.config->local_player,gx,gz):place_site(c,c.build_definition,gx,gz));
    }
    return false;
}
bool fixed(void *opaque, const loop::LoopTick *step) {
    auto &c = *static_cast<Client *>(opaque);
    if (!actors_tick(c.actors,float(step->step_ns*1e-9),c.jobs.state?&c.jobs:nullptr)){
        status(c,"Actor movement update failed.");c.failed=true;return false;
    }
    if(!logistics_tick(c.logistics,step->step_ns)){
        status(c,"Logistics update failed.");c.failed=true;return false;
    }
    if(!construction_tick(c.construction,step->step_ns)||!refresh_sites(c)){
        status(c,"Construction update failed.");c.failed=true;return false;
    }
    if(!recruitment_tick(c.recruitment,step->step_ns)||!refresh_recruits(c)){
        status(c,"Training update failed.");c.failed=true;return false;
    }
    if(!actor_visual_update(c.world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.logistics),double(step->step_ns)*1e-9)){
        status(c,"Actor animation/equipment update failed.");c.failed=true;return false;
    }
    return true;
}
bool update(void *opaque, const loop::LoopFrame *frame) {
    auto &c = *static_cast<Client *>(opaque);
    if (c.smoke && !c.visible_smoke)
        return true;
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            c.running = false;
            return false;
        }
        if(c.smoke)continue; // visible smoke accepts close/quit, not user gameplay input
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_RESIZED ||
            event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            c.dragging = false;
            c.view_valid = false;
        } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
            c.mx = event.motion.x;
            c.my = event.motion.y;
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            float delta = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
            c.height = clamp(c.height * expf(-c.config->zoom_step * delta), c.config->min_height,
                             c.config->max_height);
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            c.mx = event.button.x;
            c.my = event.button.y;
            if (event.button.button == SDL_BUTTON_LEFT) {
                if (c.placing || c.build_definition!=UINT32_MAX || inside(minimap(c), c.mx, c.my))
                    view_input(c, c.mx, c.my, false);
                else if (c.view_valid && c.my >= c.config->header_height &&
                         c.my < c.h - c.config->hud_height) {
                    c.dragging = true;
                    c.press_x = c.mx;
                    c.press_y = c.my;
                }
            } else if (event.button.button == SDL_BUTTON_RIGHT)
                view_input(c, c.mx, c.my, true);
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT &&
                   c.dragging) {
            c.dragging = false;
            bool add = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
            if (hypotf(event.button.x - c.press_x, event.button.y - c.press_y) > c.config->drag_threshold)
                select_box(c, event.button.x, event.button.y, add);
            else if(event.button.y>=c.config->header_height&&event.button.y<c.h-c.config->hud_height){
                const auto unit=pick(c,event.button.x,event.button.y);
                const auto b=unit.generation?ecs::EcsEntity{}:pick_building(c,event.button.x,event.button.y);
                if(b.generation)choose_building(c,b);
                else select_one(c,unit,add);
            }
        } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            auto key = event.key.scancode;
            if(c.placing&&key==c.keys[7]){found_suggested(c);}
            else if(c.placing&&key!=c.keys[4]&&key!=SDL_SCANCODE_ESCAPE){continue;}
            else if (key == SDL_SCANCODE_ESCAPE) {
                c.selected=0;c.selected_building={};c.build_definition=UINT32_MAX;c.dragging=false;
            } else if(key==c.production_keys[BUILD_CYCLE])cycle_build(c);
            else if(key==c.production_keys[RECIPE_CYCLE]){c.recruitment_choice=UINT32_MAX;cycle_recipe(c);}
            else if(key==c.production_keys[RECIPE_START]){
                const auto s=logistics_recipe_start(c.logistics,c.players[c.config->local_player].entity,c.selected_building,c.recipe_choice);
                snprintf(c.status,sizeof(c.status),"Recipe: %s (%u).",s==LOGISTICS_OK?"started":"rejected",unsigned(s));
            }else if(key==c.production_keys[CARGO_CYCLE])cycle_resource(c);
            else if(key==c.production_keys[RECRUIT_CYCLE])cycle_recruitment(c);
            else if(key==c.production_keys[RECRUIT_START]){
                const auto r=recruitment_start(c.recruitment,c.players[c.config->local_player].entity,c.selected_building,c.recruitment_choice);
                snprintf(c.status,sizeof(c.status),"Training: %s (%u).",r==RECRUITMENT_OK?"started/retried":"rejected",unsigned(r));
            }else if(key==c.production_keys[RECRUIT_CANCEL]){
                const auto r=recruitment_cancel(c.recruitment,c.players[c.config->local_player].entity,c.selected_building);
                snprintf(c.status,sizeof(c.status),"Cancel training: %s (%u).",r==RECRUITMENT_OK?"cancelled":"rejected",unsigned(r));
            }else if(key==c.production_keys[TOOL_CYCLE])cycle_tool(c);
            else if(key==c.production_keys[EQUIP_TOOL]){
                if(!c.selected||!owned_building(c,c.haul_source)||c.tool_choice>=c.content->resource_count)
                    status(c,"Select warehouse, choose tool, move worker to its access, then equip.");
                else{
                    uint32_t equipped=0;LogisticsStatus result=LOGISTICS_INVALID;
                    const auto owner=c.players[c.config->local_player].entity;
                    for(uint32_t i=0;i<c.selected;++i){
                        result=logistics_equip_from_storage(c.logistics,owner,c.selection[i],c.haul_source,c.tool_choice);
                        equipped+=result==LOGISTICS_OK;
                    }
                    snprintf(c.status,sizeof(c.status),"Equipped %u/%u workers (last status %u). Must be at storage access.",equipped,c.selected,unsigned(result));
                }
            }
            else if(key==c.production_keys[LOGISTICS_RETRY]){
                uint32_t resumed=0;const auto owner=c.players[c.config->local_player].entity;
                for(uint32_t i=0;i<c.selected;++i)resumed+=logistics_retry(c.logistics,owner,c.selection[i])==LOGISTICS_OK;
                snprintf(c.status,sizeof(c.status),"Resumed %u/%u paused logistics orders. Existing cargo is preserved.",resumed,c.selected);
            }
            else if (key == c.keys[4]) {
                pan_to(c, c.players[c.config->local_player].start->x,
                       c.players[c.config->local_player].start->z);
            } else if (key == c.keys[5] && c.selected) {
                const auto *t = local(c, c.selection[0]);
                if (t)
                    pan_to(c, t->translation.x, t->translation.z);
            } else if (key == c.keys[6] && c.selected) {
                for(uint32_t i=0;i<c.selected;++i){
                    cancel_worker_construction(c,c.selection[i]);
                    logistics_cancel(c.logistics,c.players[c.config->local_player].entity,c.selection[i]);
                }
                if (actors_stop(c.actors, c.players[c.config->local_player].entity, c.selection,
                                c.selected) == ACTORS_OK) {
                    c.target_valid = false;
                    status(c, "Orders canceled.");
                }
            }
        }
    }
    if(c.smoke)return true;
    const bool *keys = SDL_GetKeyboardState(nullptr);
    float distance = float(frame->delta_ns * 1e-9) * c.config->camera_speed;
    pan_to(c, c.cx + distance * (int(keys[c.keys[1]]) - int(keys[c.keys[0]])),
           c.cz + distance * (int(keys[c.keys[3]]) - int(keys[c.keys[2]])));
    return !c.failed;
}
void text(Client &c, float x, float y, const char *s, ui::UiColor ink, float scale = .8f) {
    ui::ui_text_scaled(c.hud, c.font.font, {x, y}, s, strlen(s), ink, scale);
}
void tile(Client &c, ui::UiRect r, ui::UiColor fill, ui::UiColor edge) {
    ui::ui_fill(c.hud, r, fill);
    ui::ui_border(c.hud, r, 1, edge);
}
void marker(Client &c, float x, float z, ui::UiColor ink) {
    r3::ScreenPoint3D p{};
    if (project_ground(c,x,z,&p,.06f)) {
        ui::ui_fill(c.hud, {p.x - 9, p.y - 1, 18, 2}, ink);
        ui::ui_fill(c.hud, {p.x - 1, p.y - 9, 2, 18}, ink);
    }
}
ui::UiColor owner_color(const Client &c, ecs::EcsEntity owner) {
    if (owner.index < c.world.max_entities && c.owner_index[owner.index]) {
        const uint32_t i = c.owner_index[owner.index] - 1;
        if (i < c.config->player_count && same(owner, c.players[i].entity))
            return color(c.config->players[i].tint);
    }
    return color(c.config->colors.ui_muted);
}
bool hud(Client &c) {
    const auto &p = c.config->colors;
    if (ui::ui_begin(c.hud, {0, 0, float(c.w), float(c.h)}, {}) != ui::UI_OK)
        return false;
    const auto panel = color(p.ui_panel, .98f), accent = color(p.ui_accent), ink = color(p.ui_text),
               muted = color(p.ui_muted), friendly = color(c.config->players[c.config->local_player].tint),
               enemy = color(p.ui_warning);
    // Actual neutral deposits and remaining quantities; native meshes are
    // attached to the same deposit ECS entities.
    auto *stock=logistics_inventory(c.logistics);
    for(uint32_t i=0;i<c.economy.deposit_count;++i){
        const auto &d=c.economy.deposits[i];uint64_t left{};r3::ScreenPoint3D at{};
        if(!inventory_deposit_remaining(stock,logistics_deposit_entity(c.logistics,i),&left)||
            !project_ground(c,d.x,d.z,&at)||at.y<c.config->header_height||at.y>c.h-c.config->hud_height)continue;
        char label[144]{};
        snprintf(label,sizeof(label),"%s: %llu",c.content->resources[d.resource].name,(unsigned long long)left);
        text(c,at.x,at.y,label,left?accent:muted,.75f);
    }
    // Selection indicators are derived from actual actor ECS positions/HP and
    // mesh height, not from separately simulated proxies.
    for (uint32_t i = 0; i < c.selected; ++i) {
        auto e = c.selection[i];
        const auto *a = actor(c, e);
        const auto *t = local(c, e);
        if (!a || !t)
            continue;
        r3::ScreenPoint3D pt{};
        auto v = t->translation;
        const auto *bounds=actor_bounds(c,*a);
        v.y += bounds?bounds->max[1]+.12f:1;
        if (project(c, v, &pt) && pt.y > c.config->header_height && pt.y < c.h - c.config->hud_height) {
            tile(c, {pt.x - 20, pt.y, 40, 5}, panel, accent);
            ui::ui_fill(
                c.hud,
                {pt.x - 19, pt.y + 1, 38 * clamp(a->hp / c.content->actors[a->definition].hp, 0, 1), 3},
                friendly);
        }
        marker(c, t->translation.x, t->translation.z, accent);
    }
    if (c.target_valid)
        marker(c, c.target_x, c.target_z, accent);
    if(c.placing||c.build_definition!=UINT32_MAX){
        const auto *start=c.players[c.config->local_player].start;
        const uint32_t definition=c.placing?start->building:c.build_definition;
        const auto &def=c.content->buildings[definition];
        auto outline=[&](float x,float z,ui::UiColor tint){
            const float dx=def.width*.5f,dz=def.depth*.5f;
            const float xs[]{x-dx,x+dx,x+dx,x-dx},zs[]{z-dz,z-dz,z+dz,z+dz};
            r3::ScreenPoint3D points[4]{};bool all=true;
            for(unsigned i=0;i<4;++i){all&=project_ground(c,xs[i],zs[i],points+i,.08f);marker(c,xs[i],zs[i],tint);}
            if(all)for(unsigned i=0;i<4;++i){
                const auto &p0=points[i],&p1=points[(i+1)%4];
                const uint32_t n=uint32_t(clamp(ceilf(hypotf(p1.x-p0.x,p1.y-p0.y)/3),1,256));
                for(uint32_t j=0;j<=n;++j){
                    const float u=float(j)/n;
                    ui::ui_fill(c.hud,{p0.x+(p1.x-p0.x)*u-1.5f,p0.y+(p1.y-p0.y)*u-1.5f,3,3},tint);
                }
            }
        };
        if(c.placing){
            const auto checked=placement_preview(c,definition,start->x,start->z,true);
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(start->x,start->z,tint);
            r3::ScreenPoint3D pt{};
            if(project_ground(c,start->x,start->z,&pt)){
                char label[144];snprintf(label,sizeof(label),"SUGGESTED HQ [%s]",c.config->input[7]);
                tile(c,{pt.x-8,pt.y-30,175,25},panel,tint);
                text(c,pt.x,pt.y-27,label,tint,.71f);
            }
        }
        float x{},z{};
        if(c.my>c.config->header_height&&c.my<c.h-c.config->hud_height&&ground(c,c.mx,c.my,&x,&z)){
            const auto checked=placement_preview(c,definition,x,z,c.placing);
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(x,z,tint);
            const float label_x=clamp(c.mx+12,0,float(c.w)-280);
            const float label_y=clamp(c.my-30,float(c.config->header_height),float(c.h-c.config->hud_height)-27);
            tile(c,{label_x,label_y,272,25},panel,tint);
            text(c,label_x+6,label_y+2,placement_label(checked),tint,.74f);
        }
    }
    if (c.dragging) {
        ui::UiRect box{fminf(c.press_x, c.mx), fminf(c.press_y, c.my), fabsf(c.mx - c.press_x),
                       fabsf(c.my - c.press_y)};
        if (box.width > 1 && box.height > 1)
            tile(c, box, color(p.ui_accent, .12f), accent);
    }
    tile(c, {0, 0, float(c.w), float(c.config->header_height)}, panel, muted);
    text(c, 16, 7, c.config->scenario_title, accent, 1);
    char line[320];
    auto stats = actors_stats(c.actors);
    snprintf(line, sizeof(line), "People  %u  |  Moving  %u  |  Selected  %u", stats.actors, stats.travelling,
             c.selected);
    text(c, float(c.w) - 390, 9, line, ink, .76f);
    const float y = c.h - c.config->hud_height;
    tile(c, {0, y, float(c.w), float(c.config->hud_height)}, panel, muted);
    const auto map = minimap(c);
    tile(c, map, color(p.ground), muted);
    // Static minimap texels were generated from the actual terrain costs,
    // uploaded once through AssetServer; only mobile blips change each frame.
    const auto *map_texture = static_cast<const gfx::Texture *>(
        assets::asset_get(c.assets.server, c.assets.minimap, c.assets.texture_type));
    if (!map_texture)
        return false;
    ui::ui_image(c.hud, map, {0, 0, 1, 1}, map_texture->id, {1, 1, 1, 1});
    visit_actors(c, [&](ecs::EcsEntity, const Actor &a, const scene::Transform &t) {
        const float px = map.x + (t.translation.x / c.content->map_width + .5f) * map.width,
                    pz = map.y + (t.translation.z / c.content->map_depth + .5f) * map.height;
        ui::ui_fill(c.hud, {px - 1.5f, pz - 1.5f, 3, 3}, owner_color(c, a.owner));
    });
    visit_buildings(c,[&](ecs::EcsEntity,const Building &b,const scene::Transform &t){
        const float px=map.x+(t.translation.x/c.content->map_width+.5f)*map.width,
                    pz=map.y+(t.translation.z/c.content->map_depth+.5f)*map.height;
        ui::ui_fill(c.hud,{px-2.5f,pz-2.5f,5,5},owner_color(c,b.owner));
    });
    float mx = map.x + (c.cx / c.content->map_width + .5f) * map.width,
          mz = map.y + (c.cz / c.content->map_depth + .5f) * map.height;
    ui::ui_border(c.hud, {mx - 10, mz - 7, 20, 14}, 1, accent);
    const float info_x = float(c.config->map_side) + 28;
    const auto *selected_building=owned_building(c,c.selected_building);
    const char *heading=c.placing?"FOUND YOUR SETTLEMENT":
        c.build_definition!=UINT32_MAX?c.content->buildings[c.build_definition].name:
        selected_building?c.content->buildings[selected_building->definition].name:"LOCAL COMMAND";
    text(c,info_x,y+c.config->hud_height*.09f,heading,accent,.94f);
    if(c.placing){
        snprintf(line,sizeof(line),"[%s] Found at suggested site  |  Click green area to choose another",c.config->input[7]);
        text(c,info_x,y+c.config->hud_height*.28f,line,color(p.ui_valid),.83f);
        snprintf(line,sizeof(line),"[%s] Center suggested site  |  Wheel zoom  |  A/D/W/S pan",c.config->input[4]);
        text(c,info_x,y+c.config->hud_height*.51f,line,ink,.72f);
        text(c,info_x,y+c.config->hud_height*.73f,c.status,muted,.68f);
        ui::UiDrawData draw{};
        return ui::ui_end(c.hud)==ui::UI_OK&&ui::ui_draw_data(c.hud,&draw)==ui::UI_OK&&
            ug::ui_gl_draw(&c.hud_gl,draw,c.w,c.h,{0,0,c.pw,c.ph},&c.error);
    }

    if (c.selected) {
        const auto *a = actor(c, c.selection[0]);
        if (a) {
            const auto &d = c.content->actors[a->definition];
            snprintf(line, sizeof(line), "%s  |  HP %.0f / %.0f  |  Speed %.1f m/s", d.name, a->hp, d.hp,
                     d.speed);
            text(c, info_x, y + c.config->hud_height * .32f, line, ink, .78f);
        }
    } else if(!selected_building&&c.build_definition==UINT32_MAX)
        text(c, info_x, y + c.config->hud_height * .32f, c.status, ink, .76f);
    if (c.selected) {
        InventoryTotals totals{};LogisticsTask task{};
        if(inventory_totals(stock,c.selection[0],&totals)){
            const char *tool=totals.equipped<c.content->resource_count?c.content->resources[totals.equipped].name:"none";
            const char *phase="Idle";
            if(logistics_task(c.logistics,c.selection[0],&task)){
                switch(task.phase){
                case LOGISTICS_TO_SOURCE:phase="Travelling to warehouse";break;
                case LOGISTICS_LOADING:phase="Loading cargo";break;
                case LOGISTICS_TO_DEPOSIT:phase="Travelling to deposit";break;
                case LOGISTICS_EXTRACTING:phase="Extracting";break;
                case LOGISTICS_TO_STORAGE:phase="Carrying to storage";break;
                case LOGISTICS_DELIVERING:phase="Unloading";break;
                case LOGISTICS_COMPLETE:phase=task.kind==LOGISTICS_HAUL?"Haul complete":"Deposit complete";break;
                case LOGISTICS_PAUSED:phase="Work paused (retry or cancel)";break;
                }
            }
            if(task.kind==LOGISTICS_HAUL&&task.resource<c.content->resource_count)
                snprintf(line,sizeof(line),"%s | %llu/%llu delivered | %s",c.content->resources[task.resource].name,
                         (unsigned long long)task.delivered,(unsigned long long)task.requested,phase);
            else snprintf(line,sizeof(line),"%s | %llu units %.1f / %.1f kg | %s",tool,(unsigned long long)totals.units,totals.mass_kg,totals.capacity.mass_kg,phase);
            text(c,info_x,y+c.config->hud_height*.52f,line,muted,.70f);
        }else text(c,info_x,y+c.config->hud_height*.52f,c.status,muted,.70f);
    }
    if(c.build_definition!=UINT32_MAX){
        const auto &def=c.economy.buildings[c.build_definition];
        snprintf(line,sizeof(line),"Place site | worker labor %.1fs",double(def.construction_ns)*1e-9);
        text(c,info_x,y+c.config->hud_height*.32f,line,ink,.74f);
        size_t used=0;line[0]=0;
        for(uint32_t i=0;i<def.construction_input_count&&used<sizeof(line)-1;++i){
            const auto term=def.construction_inputs[i];
            const int n=snprintf(line+used,sizeof(line)-used,"%s%s %llu",used?" | ":"Materials: ",
                c.content->resources[term.resource].name,(unsigned long long)term.quantity);
            if(n<0||size_t(n)>=sizeof(line)-used)break;
            used+=size_t(n);
        }
        text(c,info_x,y+c.config->hud_height*.52f,line,muted,.69f);
    }else if(selected_building){
        const auto &def=c.economy.buildings[selected_building->definition];
        if(!selected_building->finished){
            ConstructionTask task{};construction_task(c.construction,c.selected_building,&task);
            snprintf(line,sizeof(line),"Construction %.0f%% | %s",def.construction_ns?100.*double(task.elapsed_ns)/double(def.construction_ns):0.,
                     task.phase==CONSTRUCTION_WORKING?"working":task.phase==CONSTRUCTION_TO_SITE?"worker travelling":"waiting for worker/materials");
            text(c,info_x,y+c.config->hud_height*.32f,line,ink,.74f);
            size_t offset=0;line[0]=0;
            for(uint32_t i=0;i<def.construction_input_count&&offset<sizeof(line)-1;++i){
                const auto &term=def.construction_inputs[i];uint64_t qty{};
                if(!inventory_quantity(stock,c.selected_building,term.resource,&qty))continue;
                const int n=snprintf(line+offset,sizeof(line)-offset,"%s%s %llu/%llu",i?" | ":"",c.content->resources[term.resource].name,
                    (unsigned long long)qty,(unsigned long long)term.quantity);
                if(n<0||size_t(n)>=sizeof(line)-offset)break;
                offset+=size_t(n);
            }
            text(c,info_x,y+c.config->hud_height*.52f,line,muted,.69f);
        }else if(c.recruitment_choice<c.economy.recruitment_count&&
                 c.economy.recruitments[c.recruitment_choice].building==selected_building->definition){
            const auto &def=c.economy.recruitments[c.recruitment_choice];
            RecruitmentTask task{};
            const bool ordered=recruitment_task(c.recruitment,c.selected_building,&task)&&task.recruitment==c.recruitment_choice;
            const char *phase=!ordered?"ready":task.phase==RECRUITMENT_TRAINING?"training":task.phase==RECRUITMENT_WAITING?"waiting/retry":"complete";
            snprintf(line,sizeof(line),"Train %s | %.1fs | %.0f%% %s",c.content->actors[def.actor].name,double(def.duration_ns)*1e-9,
                     ordered?100.*double(task.elapsed_ns)/double(def.duration_ns):0.,phase);
            text(c,info_x,y+c.config->hud_height*.32f,line,ink,.74f);
            size_t used=0;line[0]=0;
            for(uint32_t i=0;i<def.input_count&&used<sizeof(line)-1;++i){
                const auto &term=def.inputs[i];uint64_t qty{};
                if(!inventory_quantity(stock,c.selected_building,term.resource,&qty))continue;
                const int n=snprintf(line+used,sizeof(line)-used,"%s%s %llu/%llu",used?" | ":"IN: ",c.content->resources[term.resource].name,
                    (unsigned long long)qty,(unsigned long long)term.quantity);
                if(n<0||size_t(n)>=sizeof(line)-used)break;
                used+=size_t(n);
            }
            text(c,info_x,y+c.config->hud_height*.52f,line,muted,.69f);
        }else if(c.recipe_choice<c.economy.recipe_count){
            const auto &recipe=c.economy.recipes[c.recipe_choice];RecipeTask task{};
            const bool active=logistics_recipe_task(c.logistics,c.selected_building,&task)&&task.phase==RECIPE_RUNNING;
            snprintf(line,sizeof(line),"Recipe: %s | %.1fs | %s",c.content->resources[recipe.outputs[0].resource].name,
                     double(recipe.duration_ns)*1e-9,active?"processing":"ready to order");
            text(c,info_x,y+c.config->hud_height*.32f,line,ink,.74f);
            size_t offset=0;line[0]=0;
            for(uint32_t i=0;i<recipe.input_count&&offset<sizeof(line)-1;++i){
                const auto &term=recipe.inputs[i];uint64_t qty{};
                if(!inventory_quantity(stock,c.selected_building,term.resource,&qty))continue;
                const int n=snprintf(line+offset,sizeof(line)-offset,"%s%s %llu/%llu",i?" | ":"IN: ",c.content->resources[term.resource].name,
                    (unsigned long long)qty,(unsigned long long)term.quantity);
                if(n<0||size_t(n)>=sizeof(line)-offset)break;
                offset+=size_t(n);
            }
            text(c,info_x,y+c.config->hud_height*.52f,line,muted,.69f);
        }
    }
    if(selected_building&&selected_building->finished){
        size_t used=0;line[0]=0;
        for(uint32_t r=0;r<c.content->resource_count&&used<sizeof(line)-1;++r){
            uint64_t qty{};if(!inventory_quantity(stock,c.selected_building,r,&qty)||!qty)continue;
            const int n=snprintf(line+used,sizeof(line)-used,"%s%s %llu",used?" | ":"Stock: ",c.content->resources[r].name,(unsigned long long)qty);
            if(n<0||size_t(n)>=sizeof(line)-used)break;
            used+=size_t(n);
        }
        if(!used)snprintf(line,sizeof(line),"Stock: empty");
        text(c,info_x,y+c.config->hud_height*.65f,line,muted,.64f);
    }
    InventoryTotals warehouse{};
    const auto headquarters=c.players[c.config->local_player].headquarters;
    if(inventory_totals(stock,headquarters,&warehouse)){
        snprintf(line,sizeof(line),"HQ stock: %llu units / %.1f kg",(unsigned long long)warehouse.units,warehouse.mass_kg);
        text(c,float(c.w)-300,y+c.config->hud_height*.32f,line,ink,.76f);
    }
    snprintf(line, sizeof(line), "%s/%s/%s/%s pan  |  wheel zoom  |  %s site  |  %s focus  |  %s stop",
             c.config->input[0], c.config->input[1], c.config->input[2], c.config->input[3],
             c.config->input[4], c.config->input[5], c.config->input[6]);
    text(c, info_x, y + c.config->hud_height * .74f, line, muted, .68f);
    const auto *destination=owned_building(c,c.delivery_target);
    const char *destination_name=destination?c.content->buildings[destination->definition].name:"HQ";
    const char *resource=c.haul_resource<c.content->resource_count?c.content->resources[c.haul_resource].name:"none";
    snprintf(line,sizeof(line),"To: %s | Haul: %s",destination_name,resource);
    text(c,float(c.w)-345,y+c.config->hud_height*.09f,line,accent,.68f);
    snprintf(line,sizeof(line),"%s Build | %s Recipe | %s Start | %s Cargo",c.config->production_input[BUILD_CYCLE],
             c.config->production_input[RECIPE_CYCLE],c.config->production_input[RECIPE_START],c.config->production_input[CARGO_CYCLE]);
    text(c,float(c.w)-345,y+c.config->hud_height*.58f,line,accent,.66f);
    snprintf(line,sizeof(line),"%s Train | %s Start | %s Cancel",
             c.config->production_input[RECRUIT_CYCLE],c.config->production_input[RECRUIT_START],c.config->production_input[RECRUIT_CANCEL]);
    text(c,float(c.w)-345,y+c.config->hud_height*.74f,line,accent,.65f);
    const char *tool_name=c.tool_choice<c.content->resource_count?c.content->resources[c.tool_choice].name:"none";
    snprintf(line,sizeof(line),"%s Tool: %s | %s Equip | %s Retry",c.config->production_input[TOOL_CYCLE],tool_name,c.config->production_input[EQUIP_TOOL],c.config->production_input[LOGISTICS_RETRY]);
    text(c,float(c.w)-345,y+c.config->hud_height*.88f,line,ink,.66f);
    text(c,info_x,y+c.config->hud_height*.88f,c.status,muted,.59f);
    ui::UiDrawData draw{};
    return ui::ui_end(c.hud) == ui::UI_OK && ui::ui_draw_data(c.hud, &draw) == ui::UI_OK &&
           ug::ui_gl_draw(&c.hud_gl, draw, c.w, c.h, {0, 0, c.pw, c.ph}, &c.error);
}
bool draw(void *opaque, const loop::LoopFrame *) {
    auto &c = *static_cast<Client *>(opaque);
    // Every render entry, including diagnostic captures, obeys the configured cap.
    // Inactive windows need fewer GPU submissions; minimized windows need none.
    const SDL_WindowFlags flags = SDL_GetWindowFlags(c.window.handle);
    const uint32_t hz = !c.smoke && !(flags & SDL_WINDOW_INPUT_FOCUS)
                            ? c.config->background_frame_hz : c.config->frame_hz;
    constexpr uint64_t ns_per_second = 1000000000ULL;
    const uint64_t period = (ns_per_second + hz - 1) / hz;
    uint64_t started = SDL_GetTicksNS();
    if (c.last_draw_ns) {
        while (started - c.last_draw_ns < period) {
            SDL_DelayNS(period - (started - c.last_draw_ns));
            started = SDL_GetTicksNS();
        }
        if (c.smoke && started - c.last_draw_ns < c.min_draw_interval_ns)
            c.min_draw_interval_ns = started - c.last_draw_ns;
    }
    c.last_draw_ns = started;
    if (c.smoke) ++c.paced_draws;
    if ((!c.smoke || c.visible_smoke) && (flags & SDL_WINDOW_MINIMIZED)) {
        c.view_valid = false;
        if(c.visible_smoke){c.running=false;return false;}
        return true;
    }
    if (!pl::window_sizes(c.window, &c.w, &c.h, &c.pw, &c.ph) || c.w <= 0 || c.h <= 0 || c.pw <= 0 ||
        c.ph <= 0) {
        c.view_valid = false;
        return true;
    }
    if (!camera(c)) {
        status(c,"Camera or hierarchy update failed.");
        c.failed = true;
        return false;
    }
    c.view_valid = true;
    if(!r3::lod_update(c.world.ecs,c.render_ids,c.lod_id,c.assets.lod_sets,c.assets.lod_count,c.assets.server,c.assets.mesh_type,c.camera,float(c.ph),c.smoke?&c.lod_stats:nullptr)){
        status(c,"LOD selection failed.");c.failed=true;return false;
    }
    if(c.hdr.width!=c.pw||c.hdr.height!=c.ph){
        gfx::RenderTarget replacement{};
        if(!gfx::target_create(&replacement,c.pw,c.ph,gfx::TargetColorFormat::rgba16f,true,gfx::TextureFilter::nearest,&c.error)){c.failed=true;return false;}
        gfx::target_destroy(&c.hdr);c.hdr=replacement;
    }
    gfx::target_bind(&c.hdr);
    glViewport(0, 0, c.pw, c.ph);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    const auto *bg = c.config->colors.clear;
    glClearColor(bg[0], bg[1], bg[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_FRAMEBUFFER_SRGB); // scene radiance remains linear until post
    const r3::ShadowView sv{{c.cx,c.view.target.y,c.cz},c.config->shadow_extent,c.config->shadow_extent,c.config->shadow_depth,c.config->shadow_bias,true};
    profile_mark(c.profile,ProfileBoundary::start);
    bool ok=r3::shadow_draw(c.shadow,c.world.ecs,c.render_ids,c.light,sv,&c.error);
    profile_mark(c.profile,ProfileBoundary::shadow_end);
    if(ok){
        const auto *result=r3::shadow_result(c.shadow);
        if(!result)ok=false;
        else {auto shadow=*result;shadow.pcf_radius=c.config->shadow_pcf;
            ok=r3::render_draw(c.render,c.world.ecs,c.render_ids,c.camera,c.light,c.lit,&shadow,&c.error);}
    }
    profile_mark(c.profile,ProfileBoundary::color_end);
    r3::Matrix4 projection{};
    const auto &v=c.view;
    const r3::PostSettings post{c.config->exposure,c.config->ao_radius,c.config->ao_strength,c.config->ao_bias,c.config->ao_samples};
    gfx::target_bind(nullptr);
    ok=ok&&r3::projection_perspective(&projection,v.vertical_fov,v.aspect,v.near_plane,v.far_plane)&&
        r3::post_draw(c.post,c.hdr,nullptr,c.pw,c.ph,projection,post,&c.error);
    profile_mark(c.profile,ProfileBoundary::post_end);
    ok=ok&&hud(c);profile_mark(c.profile,ProfileBoundary::ui_end);
    ok=ok&&profile_collect(&c.profile);
    c.failed |= !ok;
    return ok;
}
bool capture(Client &c, const char *path) {
    if (c.pw <= 0 || c.ph <= 0 || c.pw > INT_MAX / 4 || size_t(c.pw) > SIZE_MAX / 4 / size_t(c.ph))
        return false;
    const size_t bytes = size_t(c.pw) * c.ph * 4;
    auto *data = static_cast<uint8_t *>(malloc(bytes));
    bool ok = data && gfx::read_rgba({0, 0, c.pw, c.ph}, data, bytes, &c.error);
    if (ok) {
        size_t varied = 0;
        const int bottom = int(double(c.config->hud_height) * c.ph / c.h);
        const int top = c.ph - int(double(c.config->header_height) * c.ph / c.h);
        if(bottom<0||bottom>=top||top>c.ph){free(data);return false;}
        const auto *reference=data+size_t(bottom)*c.pw*4;
        const int clear[]{reference[0],reference[1],reference[2]};
        for (int y = bottom; y < top; ++y)
            for (int x = 0; x < c.pw; ++x) {
                const size_t index = (size_t(y) * c.pw + x) * 4;
                varied += abs(int(data[index]) - clear[0]) > 2 || abs(int(data[index + 1]) - clear[1]) > 2 ||
                          abs(int(data[index + 2]) - clear[2]) > 2;
            }
        ok = varied > 1000;
    }
    if (ok && path) {
        auto *s = SDL_CreateSurfaceFrom(c.pw, c.ph, SDL_PIXELFORMAT_RGBA32, data, c.pw * 4);
        ok = s && SDL_FlipSurface(s, SDL_FLIP_VERTICAL) && SDL_SaveBMP(s, path);
        if (s)
            SDL_DestroySurface(s);
    }
    free(data);
    return ok;
}
bool smoke_command(Client &c) {
    if (!c.view_valid)
        return false;
    r3::ScreenPoint3D click{};
    if (!project_ground(c,c.players[c.config->local_player].start->x,
                 c.players[c.config->local_player].start->z,&click) ||
        !view_input(c, click.x, click.y, false) || !c.players[c.config->local_player].headquarters.generation)
        return false;
    const auto *a = actor(c, c.first_actor);
    const auto *t = local(c, c.first_actor);
    if (!a || !t)
        return false;
    if (!project(c, actor_center(c, *a, *t), &click))
        return false;
    r3::ScreenPoint3D second{};
    ecs::EcsEntity second_actor{};
    visit_actors(c, [&](ecs::EcsEntity e, const Actor &a, const scene::Transform &t) {
        if (!second_actor.generation && !same(e, c.first_actor) &&
            same(a.owner, c.players[c.config->local_player].entity) &&
            project(c, actor_center(c, a, t), &second) && second.x >= 0 && second.x < c.w &&
            second.y > c.config->header_height && second.y < c.h - c.config->hud_height)
            second_actor = e;
    });
    if (!second_actor.generation)
        return false;
    c.press_x = fminf(click.x, second.x) - 2;
    c.press_y = fminf(click.y, second.y) - 2;
    select_box(c, fmaxf(click.x, second.x) + 2, fmaxf(click.y, second.y) + 2, false);
    if (!contains(c, c.first_actor) || !contains(c, second_actor))
        return false;
    auto picked = pick(c, click.x, click.y);
    if (!same(picked, c.first_actor))
        return false;
    select_one(c, picked, false);
    c.start_x = t->translation.x;
    c.start_z = t->translation.z;
    // Find an open cell near this real actor. No content ID or fixed game
    // coordinates are built into the test.
    uint32_t from{};
    if (!map_world_to_cell(c.world.map, c.start_x, c.start_z, &from))
        return false;
    const uint32_t columns = map_columns(c.world.map), rows = map_rows(c.world.map);
    const int dx[]{-3, 3, 0, 0}, dz[]{0, 0, -3, 3};
    const int sx = int(from % columns), sz = int(from / columns);
    for (unsigned i = 0; i < 4; ++i) {
        int x = sx + dx[i], z = sz + dz[i];
        if (x < 0 || z < 0 || x >= int(columns) || z >= int(rows))
            continue;
        float gx{}, gz{};
        if (!map_cell_center(c.world.map, uint32_t(x) + uint32_t(z) * columns, &gx, &gz))
            continue;
        if (project_ground(c,gx,gz,&click) && click.y > c.config->header_height &&
            click.y < c.h - c.config->hud_height && issue_move(c, click.x, click.y)) {
            c.smoke_commanded = true;
            return true;
        }
    }
    return false;
}
bool smoke_tick(Client &c,uint64_t step_ns){
    if(c.visible_smoke){
        SDL_Event event{};
        while(SDL_PollEvent(&event))if(event.type==SDL_EVENT_QUIT||event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED||
                                       event.type==SDL_EVENT_WINDOW_MINIMIZED){c.running=false;return false;}
    }
    loop::LoopTick tick{};tick.step_ns=step_ns;
    return fixed(&c,&tick);
}
// Diagnostic player orders, not a second movement implementation. Prefer
// reachable non-road ground and keep every actual storage access clear.
bool smoke_park(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,float avoid_x,float avoid_z,float clearance,uint64_t step_ns){
    const auto *a=actor(c,worker);const auto *position=local(c,worker);
    if(!a||!position)return false;
    const auto original=position->translation;
    const float radius=c.content->actors[a->definition].radius,cell=map_cell_size(c.world.map);
    constexpr int ring=5;struct Candidate{float x,z,distance;uint16_t cost;uint32_t key;};
    Candidate options[(ring*2+1)*(ring*2+1)]{};uint32_t count=0;
    for(int dz=-ring;dz<=ring;++dz)for(int dx=-ring;dx<=ring;++dx){
        uint32_t key{};float x{},z{};uint16_t cost{};
        if(!map_world_to_cell(c.world.map,avoid_x+dx*cell,avoid_z+dz*cell,&key)||
           !map_cell_center(c.world.map,key,&x,&z)||!map_cell_cost(c.world.map,key,&cost)||!cost||
           hypotf(x-avoid_x,z-avoid_z)<clearance+radius||
           !map_footprint_clear(c.world.map,x,z,2*radius,2*radius))continue;
        bool occupied=false;
        visit_actors(c,[&](ecs::EcsEntity e,const Actor &other,const scene::Transform &t){
            if(!same(e,worker)&&hypotf(x-t.translation.x,z-t.translation.z)<radius+c.content->actors[other.definition].radius+cell*.5f)occupied=true;
        });
        visit_buildings(c,[&](ecs::EcsEntity e,const Building &other,const scene::Transform &){
            LogisticsAccess p{};
            if(same(other.owner,owner)&&logistics_building_access(c.logistics,owner,e,&p)&&
               hypotf(x-p.x,z-p.z)<p.range+radius+cell)occupied=true;
        });
        for(uint32_t i=0;i<c.economy.deposit_count;++i){const auto &d=c.economy.deposits[i];
            if(hypotf(x-d.x,z-d.z)<d.interact_range+radius+cell)occupied=true;}
        if(!occupied)options[count++]={x,z,hypotf(x-original.x,z-original.z),cost,key};
    }
    qsort(options,count,sizeof(Candidate),[](const void *ptr_a,const void *ptr_b){
        const auto &a=*static_cast<const Candidate *>(ptr_a),&b=*static_cast<const Candidate *>(ptr_b);
        if(a.cost!=b.cost)return a.cost>b.cost?-1:1;
        if(a.distance!=b.distance)return a.distance<b.distance?-1:1;
        return a.key<b.key?-1:a.key>b.key?1:0;
    });
    for(uint32_t i=0;i<count;++i){
        if(actors_move(c.actors,owner,&worker,1,options[i].x,options[i].z)!=ACTORS_OK)continue;
        for(uint64_t j=0;j<20000000000ULL/step_ns;++j){
            if(!smoke_tick(c,step_ns))return false;
            const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,worker,c.world.movement));
            if(m&&m->state==MOVE_ARRIVED)return actors_stop(c.actors,owner,&worker,1)==ACTORS_OK;
            if(!m||m->state==MOVE_BLOCKED||m->state==MOVE_NO_PATH)break;
        }
    }
    actors_stop(c.actors,owner,&worker,1);
    return false;
}
bool smoke_clear_access(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity storage,uint64_t step_ns){
    if(!worker.generation)return true;
    LogisticsAccess p{};
    if(!logistics_building_access(c.logistics,owner,storage,&p))return false;
    if(smoke_park(c,owner,worker,p.x,p.z,p.range+map_cell_size(c.world.map),step_ns))return true;
    fprintf(stderr,"Unable to park previous worker off storage access %.2f %.2f\n",p.x,p.z);
    return false;
}
// Permanent stationary congestion is not magically solved. The scripted RTS
// player may select an idle friendly actor, order it off the blocked corridor,
// and use exactly the same retry API available in the normal UI (L).
bool smoke_clear_traffic(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,uint64_t step_ns){
    const auto *p=local(c,worker);if(!p)return false;
    const auto at=p->translation;const float cell=map_cell_size(c.world.map);
    ecs::EcsEntity blocker{};float nearest=3*cell;
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
        if(same(e,worker)||!same(a.owner,owner)||a.hp<=0)return;
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,e,c.world.movement));
        LogisticsTask task{};
        if(!m||m->route.generation||(logistics_task(c.logistics,e,&task)&&task.phase!=LOGISTICS_COMPLETE))return;
        const float distance=hypotf(t.translation.x-at.x,t.translation.z-at.z);
        if(distance<nearest){nearest=distance;blocker=e;}
    });
    if(!blocker.generation)return false;
    if(!smoke_park(c,owner,blocker,at.x,at.z,3*cell,step_ns))return false;
    const auto result=logistics_retry(c.logistics,owner,worker);
    printf("Veinbash smoke traffic: moved stationary friendly %u off blocked corridor at %.2f,%.2f; retry status %u\n",
           blocker.index,at.x,at.z,unsigned(result));
    return result==LOGISTICS_OK;
}
bool smoke_gather(Client &c,uint64_t step_ns,const char *cargo_capture) {
    auto *stock=logistics_inventory(c.logistics);
    const auto &player=c.players[c.config->local_player];
    uint32_t deposit=UINT32_MAX;ecs::EcsEntity worker{};float nearest=INFINITY;
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
        if(!same(a.owner,player.entity))return;
        InventoryTotals totals{};
        if(!inventory_totals(stock,e,&totals))return;
        for(uint32_t i=0;i<c.economy.deposit_count;++i){
            const auto &d=c.economy.deposits[i];
            if(totals.equipped!=d.required_tool)continue;
            r3::ScreenPoint3D p{};
            if(!project_ground(c,d.x,d.z,&p)||p.x<0||p.x>=c.w||p.y<c.config->header_height||p.y>=c.h-c.config->hud_height)continue;
            const float distance=hypotf(t.translation.x-d.x,t.translation.z-d.z);
            if(distance<nearest){nearest=distance;worker=e;deposit=i;}
        }
    });
    if(!worker.generation||deposit>=c.economy.deposit_count)return false;
    const auto &d=c.economy.deposits[deposit];r3::ScreenPoint3D p{};
    select_one(c,worker,false);
    if(!project_ground(c,d.x,d.z,&p)||!view_input(c,p.x,p.y,true))return false;
    uint64_t before{},quantity{};
    if(!inventory_quantity(stock,player.headquarters,d.resource,&before))return false;
    // A real worker has to gather several units, carry them, and deliver.
    // The test limit is duration, not a bypass of route/work/capacity rules.
    const uint64_t limit=120000000000ULL/step_ns;
    bool loaded_seen=false,captured=false;
    for(uint64_t i=0;i<limit;++i){
        if(!smoke_tick(c,step_ns)||!inventory_quantity(stock,player.headquarters,d.resource,&quantity))return false;
        uint64_t carried{};bool shown{};uint32_t shown_resource{};
        if(!inventory_quantity(stock,worker,d.resource,&carried)||
           !actor_visual_cargo_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown,&shown_resource)||
           shown!=(carried!=0)||(shown&&shown_resource!=d.resource))return false;
        if(carried)loaded_seen=true;
        if(carried&&cargo_capture&&!captured){
            const auto *pos=local(c,worker);if(!pos)return false;
            const float ox=c.cx,oz=c.cz,oh=c.height;
            c.cx=pos->translation.x;c.cz=pos->translation.z;c.height=c.config->min_height;
            captured=draw(&c,nullptr)&&capture(c,cargo_capture);
            c.cx=ox;c.cz=oz;c.height=oh;
            if(!captured)return false;
        }
        if(quantity>before){
            printf("Veinbash gather/deliver: %llu units delivered in %.2fs; real cargo visibility %s\n",
                   (unsigned long long)(quantity-before),double(i+1)*double(step_ns)*1e-9,loaded_seen&&!shown?"PASS":"FAIL");
            return loaded_seen&&!shown&&(!cargo_capture||captured);
        }
        LogisticsTask task{};
        if(!logistics_task(c.logistics,worker,&task)||task.phase==LOGISTICS_PAUSED){
            const auto *position=local(c,worker);
            fprintf(stderr,"Gather smoke paused: %u at %.2f %.2f, site %.2f %.2f\n",unsigned(task.status),position?position->translation.x:0,position?position->translation.z:0,d.x,d.z);return false;}
    }
    return false;
}

// End-to-end optional real-client production diagnostic. All material is
// extracted through normal logistics, site visuals swap only after the actual
// construction task completes, and the recipe creates counted stock.
bool smoke_production(Client &c,uint64_t step_ns,bool haul_outputs){
    const auto owner=c.players[c.config->local_player].entity,headquarters=c.players[c.config->local_player].headquarters;
    auto *stock=logistics_inventory(c.logistics);
    auto tick=[&](){return smoke_tick(c,step_ns);};
    if(c.selected&&
       (logistics_cancel(c.logistics,owner,c.selection[0])!=LOGISTICS_OK||
        (haul_outputs&&!smoke_clear_access(c,owner,c.selection[0],headquarters,step_ns))))return false;
    uint32_t completed_recipes=0;
    for(uint32_t recipe_id=0;recipe_id<c.economy.recipe_count;++recipe_id){
        if(!c.economy.buildings[c.economy.recipes[recipe_id].building].construction_ns)continue;
        const auto &recipe=c.economy.recipes[recipe_id];const auto &definition=c.economy.buildings[recipe.building];
        const auto *hq_transform=local(c,headquarters);if(!hq_transform)return false;
        const auto hq=hq_transform->translation;
        ecs::EcsEntity site{};const float cell=map_cell_size(c.world.map);
        for(unsigned ring=3;ring<12&&!site.generation;++ring)
            for(int dz=-int(ring);dz<=int(ring)&&!site.generation;++dz)
                for(int dx=-int(ring);dx<=int(ring)&&!site.generation;++dx){
                    if(abs(dx)!=int(ring)&&abs(dz)!=int(ring))continue;
                    uint32_t id{};float x{},z{};
                    if(map_world_to_cell(c.world.map,hq.x+float(dx)*cell,hq.z+float(dz)*cell,&id)&&
                       map_cell_center(c.world.map,id,&x,&z)&&place_site(c,recipe.building,x,z))site=c.selected_building;
                    if(c.failed)return false;
                }
        if(!site.generation)return false;
        const auto *st=local(c,site);if(!st)return false;const auto where=st->translation;
        ecs::EcsEntity worker{};
        auto clear_access=[&](ecs::EcsEntity storage){return smoke_clear_access(c,owner,worker,storage,step_ns);};
        auto supply=[&](ResourceAmount amount){
            uint64_t have{};if(!inventory_quantity(stock,site,amount.resource,&have))return false;
            if(have>=amount.quantity)return true;
            uint32_t deposit=UINT32_MAX;float best=INFINITY;worker={};
            visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
                if(!same(a.owner,owner))return;
                InventoryTotals totals{};if(!inventory_totals(stock,e,&totals))return;
                for(uint32_t i=0;i<c.economy.deposit_count;++i){
                    const auto &d=c.economy.deposits[i];
                    if(d.resource!=amount.resource||d.required_tool!=totals.equipped)continue;
                    const float distance=hypotf(t.translation.x-d.x,t.translation.z-d.z)+hypotf(where.x-d.x,where.z-d.z);
                    if(distance<best){best=distance;worker=e;deposit=i;}
                }
            });
            if(!worker.generation||logistics_assign(c.logistics,owner,worker,logistics_deposit_entity(c.logistics,deposit),site)!=LOGISTICS_OK)return false;
            unsigned retries=0;
            for(uint64_t i=0;i<360000000000ULL/step_ns;++i){
                if(!tick()||!inventory_quantity(stock,site,amount.resource,&have))return false;
                if(have>=amount.quantity){logistics_cancel(c.logistics,owner,worker);return true;}
                LogisticsTask t{};if(!logistics_task(c.logistics,worker,&t)||t.phase==LOGISTICS_PAUSED){
                    if(t.status==LOGISTICS_BLOCKED&&retries++<3&&smoke_clear_traffic(c,owner,worker,step_ns))continue;
                    const auto *p=local(c,worker);
                    fprintf(stderr,"Production supply paused: %u resource %u, worker %.2f %.2f\n",unsigned(t.status),amount.resource,
                            p?p->translation.x:0,p?p->translation.z:0);return false;
                }
            }
            return false;
        };
        if(logistics_recipe_start(c.logistics,owner,site,recipe_id)==LOGISTICS_OK)return false;
        for(uint32_t i=0;i<definition.construction_input_count;++i)
            if(!supply(definition.construction_inputs[i])||(i+1<definition.construction_input_count&&!clear_access(site)))return false;
        if(!worker.generation||construction_assign(c.construction,owner,worker,site)!=CONSTRUCTION_OK)return false;
        bool complete=false;
        for(uint64_t i=0;i<(definition.construction_ns+120000000000ULL)/step_ns;++i){
            if(!tick())return false;
            const auto *b=owned_building(c,site);if(b&&b->finished){complete=true;break;}
        }
        if(!complete||!clear_access(site))return false;
        for(uint32_t i=0;i<recipe.input_count;++i)if(!supply(recipe.inputs[i])||!clear_access(site))return false;
        uint64_t before{},quantity{};
        if(!inventory_quantity(stock,site,recipe.outputs[0].resource,&before)||
           logistics_recipe_start(c.logistics,owner,site,recipe_id)!=LOGISTICS_OK)return false;
        for(uint64_t i=0;i<recipe.duration_ns/step_ns+2;++i)if(!tick())return false;
        if(!inventory_quantity(stock,site,recipe.outputs[0].resource,&quantity)||quantity!=before+recipe.outputs[0].quantity)return false;
        choose_building(c,site);c.recipe_choice=recipe_id;c.cx=where.x;c.cz=where.z;
        status(c,"Production completed. Output is stored in the workshop.");
        printf("Veinbash GPU production: actual site built at %.1f %.1f, %llu %s produced PASS\n",where.x,where.z,
               (unsigned long long)(quantity-before),c.content->resources[recipe.outputs[0].resource].name);
        if(haul_outputs){
            uint64_t hq_before{},hq_after{};
            const auto output=recipe.outputs[0];
            if(!inventory_quantity(stock,headquarters,output.resource,&hq_before))return false;
            const auto assigned=logistics_haul(c.logistics,owner,worker,site,headquarters,output);
            if(assigned!=LOGISTICS_OK){fprintf(stderr,"Output haul assignment rejected: %u resource %u\n",unsigned(assigned),output.resource);return false;}
            bool delivered=false;unsigned retries=0;
            for(uint64_t j=0;j<360000000000ULL/step_ns;++j){
                if(!tick()||!inventory_quantity(stock,headquarters,output.resource,&hq_after))return false;
                LogisticsTask haul{};
                if(!logistics_task(c.logistics,worker,&haul)||haul.phase==LOGISTICS_PAUSED){
                    if(haul.status==LOGISTICS_BLOCKED&&retries++<3&&smoke_clear_traffic(c,owner,worker,step_ns))continue;
                    const auto *p=local(c,worker);
                    fprintf(stderr,"Output haul paused: status %u resource %u loaded %llu delivered %llu at %.2f %.2f\n",
                        unsigned(haul.status),output.resource,(unsigned long long)haul.loaded,(unsigned long long)haul.delivered,
                        p?p->translation.x:0,p?p->translation.z:0);
                    return false;
                }
                if(haul.phase==LOGISTICS_COMPLETE){delivered=hq_after==hq_before+output.quantity;break;}
            }
            if(!delivered){fprintf(stderr,"Output haul incomplete: %u resource, HQ delta %llu\n",output.resource,(unsigned long long)(hq_after-hq_before));return false;}
            if(logistics_cancel(c.logistics,owner,worker)!=LOGISTICS_OK||!clear_access(headquarters))return false;
            printf("Veinbash GPU production delivery: %llu %s delivered to HQ PASS\n",
                (unsigned long long)output.quantity,c.content->resources[output.resource].name);
        }
        ++completed_recipes;
    }
    return completed_recipes!=0;
}
bool smoke_training(Client &c,uint64_t step_ns){
    const auto owner=c.players[c.config->local_player].entity,hq=c.players[c.config->local_player].headquarters;
    const auto *b=owned_building(c,hq);
    auto *stock=logistics_inventory(c.logistics);
    if(!b||!b->finished)return false;
    const uint32_t building=b->definition;
    auto affordable=[&](const ResourceAmount *items,uint32_t count){
        for(uint32_t i=0;i<count;++i){uint64_t have{};
            if(!inventory_quantity(stock,hq,items[i].resource,&have)||have<items[i].quantity)return false;}
        return true;
    };
    auto tick=[&](){return smoke_tick(c,step_ns);};
    uint32_t choice=UINT32_MAX;
    for(uint32_t i=0;i<c.economy.recruitment_count;++i){
        const auto &r=c.economy.recruitments[i];
        if(r.building==building&&affordable(r.inputs,r.input_count)&&r.actor<c.assets.actor_count&&
           c.assets.skins[r.actor].equipment_count){choice=i;break;}
    }
    if(choice==UINT32_MAX)return false;
    const auto &def=c.economy.recruitments[choice];
    // Choose a craftable tool whose visual is authored for this body. Prefer a
    // different tool than the starting role to exercise real cross-role equipment.
    const auto &skin=c.assets.skins[def.actor];
    uint32_t recipe=UINT32_MAX,tool=UINT32_MAX;
    for(uint32_t i=0;i<c.economy.recipe_count;++i){
        const auto &r=c.economy.recipes[i];
        if(r.building!=building||!r.output_count||!affordable(r.inputs,r.input_count))continue;
        for(uint32_t j=0;j<skin.equipment_count;++j)if(skin.equipment[j].resource==r.outputs[0].resource){
            if(recipe==UINT32_MAX||r.outputs[0].resource!=c.economy.actors[def.actor].equipped_tool){
                recipe=i;tool=r.outputs[0].resource;
            }
        }
    }
    if(recipe==UINT32_MAX)return false;
    const auto &craft=c.economy.recipes[recipe];uint64_t tool_before{},tool_after{};
    if(!inventory_quantity(stock,hq,tool,&tool_before)||logistics_recipe_start(c.logistics,owner,hq,recipe)!=LOGISTICS_OK)return false;
    for(uint64_t i=0;i<craft.duration_ns/step_ns+2;++i)if(!tick())return false;
    if(!inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity)return false;
    const uint32_t population=actors_stats(c.actors).actors;
    choose_building(c,hq);c.recruitment_choice=choice;
    if(recruitment_start(c.recruitment,owner,hq,choice)!=RECRUITMENT_OK)return false;
    for(uint64_t i=0;i<def.duration_ns/step_ns+2;++i)if(!tick())return false;
    RecruitmentTask task{};
    if(!recruitment_task(c.recruitment,hq,&task)||task.phase!=RECRUITMENT_COMPLETE||
       actors_stats(c.actors).actors!=population+1||!task.spawned.generation){
        fprintf(stderr,"Recruitment smoke failed phase=%u status=%u\n",unsigned(task.phase),unsigned(task.status));return false;
    }
    InventoryTotals totals{};bool shown{};
    if(!inventory_totals(stock,task.spawned,&totals)||totals.units||totals.equipped!=inventory_no_tool||
       !actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||shown||
       logistics_equip_from_storage(c.logistics,owner,task.spawned,hq,tool)!=LOGISTICS_OK||!tick()||
       !actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||!shown||
       !inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity-1)return false;
    select_one(c,task.spawned,false);
    const auto *p=local(c,task.spawned);if(!p)return false;
    c.cx=p->translation.x;c.cz=p->translation.z;
    status(c,"Training completed; tool crafted and physically equipped.");
    printf("Veinbash GPU recruitment: %s trained, %s actually crafted and equipped; population %u -> %u PASS\n",
        c.content->actors[def.actor].name,c.content->resources[tool].name,population,population+1);
    return inventory_integrity(stock);
}

} // namespace
} // namespace veingine::examples::veinbash
int main(int argc, char **argv) {
    using namespace veingine::examples::veinbash;
    bool smoke = false, visible_smoke=false, production_smoke=false, recruitment_smoke=false, profile = false, capture_focus=false;
    const char *motion_prefix=nullptr,*cargo_capture=nullptr;
    float capture_height=0;
    const char *capture_path = nullptr, *root = nullptr, *scenario = "veinbash.lua", *view = "client.lua";
    const char *economy="economy.lua",*visuals="visuals.lua";
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--smoke"))
            smoke = true;
        else if (!strcmp(argv[i], "--visible-smoke"))
            visible_smoke = true;
        else if (!strcmp(argv[i], "--production-smoke"))
            production_smoke = true;
        else if (!strcmp(argv[i], "--recruitment-smoke"))
            recruitment_smoke=production_smoke=true;
        else if (!strcmp(argv[i], "--cargo-capture")&&i+1<argc)
            cargo_capture=argv[++i];
        else if (!strcmp(argv[i], "--profile"))
            profile = true;
        else if(!strcmp(argv[i],"--capture-height")&&i+1<argc){
            char *end{};capture_height=strtof(argv[++i],&end);
            if(!end||*end||!isfinite(capture_height)||capture_height<=0)return 2;
        }
        else if(!strcmp(argv[i],"--capture-focus"))capture_focus=true;
        else if(!strcmp(argv[i],"--capture-motion-prefix")&&i+1<argc)motion_prefix=argv[++i];
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            capture_path = argv[++i];
        else if (!strcmp(argv[i], "--assets") && i + 1 < argc)
            root = argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc)
            scenario = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc)
            view = argv[++i];
        else if(!strcmp(argv[i],"--economy")&&i+1<argc)economy=argv[++i];
        else if(!strcmp(argv[i],"--visuals")&&i+1<argc)visuals=argv[++i];
        else
            return 2;
    }
    if((visible_smoke||production_smoke||profile||capture_height>0||capture_focus||motion_prefix||cargo_capture)&&!smoke)return 2;
    char asset_root[1024]{};
    if (!root) {
        const char *base = SDL_GetBasePath();
        if (!base || !file_path(asset_root, sizeof(asset_root), base, "assets"))
            return 1;
        root = asset_root;
    }
    Client c{};
    c.smoke = smoke;
    c.visible_smoke=visible_smoke;
    if (!init(c, root, scenario, view, economy, visuals)) {
        fprintf(stderr, "Veinbash init: %s %s (%s)\n", c.window_error.message, c.error.message, c.status);
        cleanup(c);
        return 1;
    }
    if(capture_height>0&&(capture_height<c.config->min_height||capture_height>c.config->max_height)){cleanup(c);return 2;}
    if(profile&&!profile_create(&c.profile,size_t(c.config->tick_hz)*2+1)){cleanup(c);return 1;}
    const uint64_t fixed_ns = 1000000000ULL / c.config->tick_hz;
    printf("Veinbash frame cap: %u FPS foreground / %u FPS background (simulation %u Hz)\n",
           c.config->frame_hz, c.config->background_frame_hz, c.config->tick_hz);
    veingine::loop::LoopState state{};
    uint64_t now = SDL_GetTicksNS();
    bool ok = veingine::loop::loop_init(
                  &state, {fixed_ns, fixed_ns * c.config->max_catchup, c.config->max_catchup, 0}, now) ==
              veingine::loop::LOOP_OK;
    uint32_t frames = 0;
    while (ok && c.running) {
        const uint64_t started = SDL_GetTicksNS();
        now = smoke ? now + fixed_ns : started;
        auto result = veingine::loop::loop_frame(&state, now, {&c, fixed, update, draw});
        if (result == veingine::loop::LOOP_STOPPED) {
            ok = !c.failed && !c.running;
            break;
        }
        if (result != veingine::loop::LOOP_OK) {
            ok = false;
            break;
        }
        if (smoke) {
            if (!c.smoke_commanded && !smoke_command(c)) {
                fprintf(stderr, "Veinbash smoke command failed: %s\n", c.status);
                ok = false;
                break;
            }
            const auto *a=actor(c,c.first_actor);
            const auto *ap=static_cast<const veingine::animation::AnimationPlayer *>(veingine::ecs::ecs_get_const(c.world.ecs,c.first_actor,c.actor_visual_ids.animation));
            const auto *pose=static_cast<const r3::SkinRenderer *>(veingine::ecs::ecs_get_const(c.world.ecs,c.first_actor,c.render_ids.skin));
            if(a&&a->definition<c.assets.actor_count&&ap&&pose&&ap->ready&&
               ap->clip==c.assets.skins[a->definition].move_clip&&pose->frame_a!=pose->frame_b)
                c.smoke_skin_animated=true;
            if(motion_prefix&&frames>0){
                const uint32_t interval=c.config->tick_hz/4;
                if(interval&&frames<=3*interval&&frames%interval==0){
                    const auto *t=local(c,c.first_actor);char path[1024]{};
                    const int n=snprintf(path,sizeof(path),"%s-%u.bmp",motion_prefix,frames/interval);
                    if(!t||n<0||size_t(n)>=sizeof(path)){ok=false;break;}
                    const float old_x=c.cx,old_z=c.cz,old_h=c.height;
                    c.cx=t->translation.x;c.cz=t->translation.z;c.height=c.config->min_height;
                    ok=draw(&c,nullptr)&&capture(c,path);
                    c.cx=old_x;c.cz=old_z;c.height=old_h;
                    if(!ok||!draw(&c,nullptr)){ok=false;break;}
                }
            }
            if (++frames >= c.config->tick_hz * 2) {
                auto *t = local(c, c.first_actor);
                auto stats = veingine::renderer3d::render_stats(c.render);
                const float moved =
                    t ? hypotf(t->translation.x - c.start_x, t->translation.z - c.start_z) : 0;
                ok = moved > map_cell_size(c.world.map) &&
                     c.players[c.config->local_player].headquarters.generation && c.selected == 1 &&
                     stats.submitted > 4 && c.smoke_skin_animated && capture(c, nullptr);
                printf("Veinbash GPU: %u visible ECS meshes, %u draw calls; actor moved %.3fm via real "
                       "route; HQ + picking + order %s\n",
                       stats.submitted, stats.draw_calls, moved, ok ? "PASS" : "FAIL");
                if(ok){
                    ok=smoke_gather(c,fixed_ns,cargo_capture);
                    if(ok){
                        auto *stock=logistics_inventory(c.logistics);
                        const auto owner=c.players[c.config->local_player].entity;
                        const auto worker=c.selection[0];InventoryTotals totals{};bool shown{};
                        // Test the same inventory mutation/runtime skin path, then restore
                        // the original equipment before capture and cleanup.
                        ok=inventory_totals(stock,worker,&totals)&&
                           actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&shown&&
                           inventory_unequip(stock,owner,worker)==INVENTORY_OK&&
                           actor_visual_update(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,double(fixed_ns)*1e-9)&&
                           actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&!shown&&
                           inventory_equip(stock,owner,worker,totals.equipped)==INVENTORY_OK&&
                           actor_visual_update(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,double(fixed_ns)*1e-9)&&
                           actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&shown;
                        if(ok)puts("Veinbash GPU skinning: actual movement frames + equipped tool hide/restore PASS");
                    }
                    if(ok&&production_smoke){
                        ok=smoke_production(c,fixed_ns,recruitment_smoke);
                        if(!ok)fprintf(stderr,"Production smoke failed: %s\n",c.status);
                    }
                    if(ok&&recruitment_smoke){
                        ok=smoke_training(c,fixed_ns);
                        if(!ok)fprintf(stderr,"Recruitment smoke failed: %s\n",c.status);
                    }
                    if(capture_focus&&c.selected){const auto *t=local(c,c.selection[0]);if(t){c.cx=t->translation.x;c.cz=t->translation.z;}}
                    if(capture_height>0)c.height=capture_height;
                    ok=ok&&draw(&c,nullptr)&&capture(c,capture_path);
                    if(ok&&c.assets.lod_count){
                        printf("Veinbash LOD: %u/%u reduced; %llu -> %llu managed triangles (all LOD entities)\n",
                               c.lod_stats.reduced,c.lod_stats.entities,
                               (unsigned long long)c.lod_stats.base_triangles,(unsigned long long)c.lod_stats.selected_triangles);
                        ok=c.lod_stats.entities>0&&c.lod_stats.selected_triangles<=c.lod_stats.base_triangles;
                    }
                    if(ok){
                        const auto color=r3::render_stats(c.render),shadow=r3::shadow_stats(c.shadow);
                        printf("Veinbash GPU geometry: %llu color, %llu shadow submitted triangles\n",
                               (unsigned long long)color.triangles,(unsigned long long)shadow.triangles);
                    }
                }
                break;
            }
        } else if (capture_path) {
            ok = capture(c, capture_path);
            capture_path = nullptr;
        }
        if ((smoke || c.view_valid) && !pl::window_present(c.window, &c.window_error)) {
            ok = false;
            break;
        }
    }
    if (smoke && ok && c.running) {
        const uint64_t period = (1000000000ULL + c.config->frame_hz - 1) / c.config->frame_hz;
        ok = c.paced_draws > 1 && c.min_draw_interval_ns >= period;
        printf("Veinbash frame pacing: %u draw starts, minimum %.3f ms (cap %u FPS) %s\n",
               c.paced_draws, double(c.min_draw_interval_ns) * 1e-6,
               c.config->frame_hz, ok ? "PASS" : "FAIL");
    }
    if (!ok)
        fprintf(stderr, "Veinbash: %s %s (%s)\n", c.window_error.message, c.error.message, c.status);
    if(visible_smoke&&!c.running&&ok)puts("Veinbash visible smoke stopped by window close/minimize. No QA acceptance.");
    if(profile&&ok&&c.running)profile_report(&c.profile);
    cleanup(c);
    return ok ? 0 : 1;
}
