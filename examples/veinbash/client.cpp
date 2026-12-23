#include "actors.hpp"
#include "fog.hpp"
#include "placement_snap.hpp"
#include "navigation.hpp"
#include "veingine/scene/visibility.hpp"
#include "logistics.hpp"
#include "construction.hpp"
#include "combat.hpp"
#include "orders.hpp"
#include "recruitment.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/renderer3d/post.hpp"
#include "client_assets.hpp"
#include "client_hud.hpp"
#include "client_selection.hpp"
#include "client_actor_visuals.hpp"
#include "client_portrait.hpp"
#include "client_audio.hpp"
#include "client_weather_fx.hpp"
#include "environment.hpp"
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
constexpr uint32_t hud_vertex_budget=65536; // bounded UI draw storage
struct PlayerView {
    ecs::EcsEntity entity, headquarters;
    const StartSite *start;
};
struct Client {
    ClientAssets assets{};
    ClientPortrait portrait{};
    ClientAudio *audio{};
    ClientWeatherFx weather_fx{};
    EnvironmentRuntime environment{};
    const EnvironmentConfig *environment_config{};
    const Content *content{};
    const ClientConfig *config{};
    World world{};
    Fog *fog{};
    gfx::Texture fog_texture{},minimap_marks{};
    uint8_t *fog_pixels{},*map_marks{},*map_marks_previous{};
    uint64_t fog_uploaded{};
    r3::Bounds3D *deposit_bounds{};uint8_t *deposit_bounds_valid{},*deposit_seen{};bool deposit_bounds_ready{};
    Actors *actors{};
    EconomyDefinitions economy{};
    Logistics *logistics{};
    Construction *construction{};
    Combat *combat{};
    Orders *orders{};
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
    Selection selection{};
    ecs::EcsEntity *pending_sites{},*new_actors{},*command_members{};
    uint8_t *gather_tools{};bool gather_no_tool{};
    ecs::EcsEntity selected_building{},delivery_target{},haul_source{};
    uint32_t selected_deposit{UINT32_MAX};
    uint32_t selection_offset{},pending_count{},created_sites{},build_definition{UINT32_MAX},recipe_choice{UINT32_MAX},haul_resource{UINT32_MAX},recruitment_choice{UINT32_MAX},tool_choice{UINT32_MAX},rendered_actors{},inventory_offset{};
    pl::Window window{};
    gfx::RenderError error{};
    pl::WindowError window_error{};
    ui::UiFontAtlas font{};
    gfx::Texture font_texture{};
    ui::UiContext *hud{};
    ug::UiGlRenderer hud_gl{};
    CursorRole cursor_role{CURSOR_DEFAULT};
    HudAction command_mode{HUD_ACTION_COUNT},choice_mode{HUD_ACTION_COUNT};
    uint32_t choice_offset{};
    SDL_Scancode snap_toggle_key{};bool snap_enabled{true};
    SDL_Scancode keys[8]{},production_keys[PRODUCTION_CONTROL_COUNT]{},group_keys[max_control_groups]{};
    uint32_t last_group{UINT32_MAX};uint64_t last_group_ns{};
    bool minimap_drag{},target_hostile{};
    r3::View3D view{};
    r3::Matrix4 vp{};
    float cx{}, cz{}, height{}, mx{-1}, my{-1}, press_x{}, press_y{}, target_x{}, target_z{};
    float start_x{}, start_z{}, target_age{};
    int w = default_width, h = default_height, pw = default_width, ph = default_height;
    bool running{true}, smoke{}, visible_smoke{}, failed{}, dragging{}, placing{true}, view_valid{}, target_valid{},
        smoke_commanded{}, smoke_skin_animated{};
    uint64_t last_draw_ns{}, min_draw_interval_ns{UINT64_MAX};
    uint64_t smoke_audio_contacts{},smoke_audio_footfalls{};
    double visual_seconds{};
    uint32_t paced_draws{};
    const char *work_capture_prefix{},*resource_capture{},*selection_capture{},*combat_capture{};uint64_t captured_work_clips{};
    char status[160]{};
};
bool fog_present(Client &);
float current_sight(const Client &c){const auto *sample=environment_sample(c.environment);return sample?sample->tone.sight:1.f;}
// Presentation reads the actual selected entity; no copy of the world's model.
ecs::EcsEntity portrait_subject(const Client &c){
    if(c.placing||c.build_definition!=UINT32_MAX)return {};
    if(c.selection.count)return c.selection.entries[0];
    if(c.selected_building.generation)return c.selected_building;
    return c.selected_deposit<c.economy.deposit_count?
        logistics_deposit_entity(c.logistics,c.selected_deposit):ecs::EcsEntity{};
}
bool surveyed(const Client &c,float x,float z){
    return c.fog&&fog_point(c.fog,c.world,c.config->local_player,x,z)==FOG_VISIBLE;
}
bool combat_visible(void *opaque,ecs::EcsEntity owner,ecs::EcsEntity target){
    const auto &c=*static_cast<const Client *>(opaque);
    if(!c.fog||owner.index>=c.world.max_entities)return false;
    const uint32_t encoded=c.owner_index[owner.index];
    if(!encoded||encoded>c.config->player_count)return false;
    const auto p=c.players[encoded-1].entity;
    if(p.index!=owner.index||p.generation!=owner.generation)return false;
    const auto *tr=static_cast<const scene::Transform *>(ecs::ecs_get_const(c.world.ecs,target,c.world.scene.local));
    return tr&&fog_point(c.fog,c.world,encoded-1,tr->translation.x,tr->translation.z)==FOG_VISIBLE;
}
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
    const scene::Visibility shown{true};
    return ecs::ecs_add(c.world.ecs, entity, c.render_ids.mesh, &draw) == ecs::ECS_OK &&
        ecs::ecs_add(c.world.ecs,entity,c.world.scene.visibility,&shown)==ecs::ECS_OK&&attach_lod(c,entity,mesh);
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
    if(c.fog&&!surveyed(c,x,z))return PLACEMENT_UNSEEN;
    if(!initial&&c.created_sites>=c.config->construction_limit)return PLACEMENT_LIMIT;
    const auto valid=initial?world_check_headquarters_placement(&c.world,owner,x,z):
                             world_check_building_placement(&c.world,owner,definition,x,z);
    if(valid!=PLACEMENT_OK)return valid;
    return logistics_storage_placement_clear(c.logistics,definition,x,z)?PLACEMENT_OK:PLACEMENT_BLOCKED;
}
PlacementChoice snap_placement(Client &c,uint32_t definition,float x,float z,bool initial){
    if(!c.snap_enabled)return {x,z,placement_preview(c,definition,x,z,initial)};
    struct Context {Client *c;uint32_t definition;bool initial;} context{&c,definition,initial};
    return placement_snap(c.world.map,x,z,c.config->placement_snap_radius,[](void *opaque,float px,float pz){
        const auto &v=*static_cast<Context *>(opaque);
        return placement_preview(*v.c,v.definition,px,pz,v.initial);
    },&context);
}
const char *placement_label(PlacementStatus p){
    switch(p){
    case PLACEMENT_OK:return "AVAILABLE";
    case PLACEMENT_OCCUPIED:return "Occupied by unit or building";
    case PLACEMENT_BLOCKED:return "Terrain or storage access blocked";
    case PLACEMENT_OUTSIDE_MAP:return "Outside map";
    case PLACEMENT_LIMIT:return "Construction limit reached";
    case PLACEMENT_UNSEEN:return "Explore this area first";
    case PLACEMENT_ALREADY_PLACED:return "Headquarters already placed";
    default:return "Invalid placement";
    }
}
bool place(Client &c, unsigned side, float x, float z) {
    const uint32_t definition=c.players[side].start->building;
    if(c.fog&&side==c.config->local_player&&!surveyed(c,x,z)){status(c,"Explore this area first.");return false;}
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
    if(c.fog&&!fog_update(c.fog,c.world,current_sight(c))){c.failed=true;return false;}
    if (side == c.config->local_player) {
        c.placing = false;
        status(c, "Settlement founded. Select your people and issue movement orders.");
    }
    return true;
}
bool apply_environment(Client &c){
    const auto *sample=environment_sample(c.environment);
    if(!sample||!c.config||!c.light.generation)return false;
    r3::DirectionalLight light{};auto &env=light.environment;env.hemisphere=true;
    for(unsigned i=0;i<3;++i){
        light.color[i]=c.config->colors.light[i]*c.config->sun_intensity*sample->tone.direct[i];
        light.ambient[i]=c.config->colors.ambient[i]*sample->tone.ambient[i];
        env.sky[i]=c.config->sky[i]*sample->tone.sky[i];
        env.ground[i]=c.config->bounce[i]*sample->tone.ground[i];
        env.fog_color[i]=c.config->fog[i]*sample->tone.fog_color[i];
        env.rim_color[i]=c.config->rim[i]*sample->tone.sky[i];
    }
    env.rim_strength=c.config->rim_strength;env.rim_power=c.config->rim_power;
    env.fog_density=c.config->fog_density*sample->tone.fog_density;
    env.fog_height_falloff=c.config->fog_falloff;env.fog_base_height=c.config->fog_base;
    float q[4]{};auto *transform=local(c,c.light);
    if(!transform||!environment_light_rotation(*sample,q))return false;
    transform->rotation={q[0],q[1],q[2],q[3]};
    return ecs::ecs_set(c.world.ecs,c.light,c.render_ids.light,&light)==ecs::ECS_OK;
}
bool create_world(Client &c) {
    status(c, "Resolve resident content");
    c.content = client_content(c.assets);
    c.config = client_config(c.assets);
    c.environment_config=static_cast<const EnvironmentConfig *>(assets::asset_get(c.assets.server,c.assets.environment,c.assets.environment_type));
    const auto *raw=client_economy(c.assets);
    char error[512]{};
    if (!c.content || !c.config || !c.environment_config || !raw || !economy_resolve(*raw,*c.content,&c.economy,size_t(c.config->economy_budget_mib)*1024*1024,error,sizeof(error))) {
        fprintf(stderr,"Economy configuration: %s\n",error);return false;
    }
    // Each actor can have a tool and a cargo child. Capacity derives from
    // configured maximum live population, not initial deployment.
    uint32_t other_objects=0;
    for(uint32_t i=0;i<c.content->object_count;++i)if(!c.content->objects[i].resource)++other_objects;
    const uint64_t capacity = 3 * uint64_t(c.config->actor_limit) + 2 * uint64_t(c.config->player_count) +
        c.economy.deposit_count + c.assets.scenery_count + other_objects + c.assets.bridge_count + uint64_t(c.assets.water_mesh.generation!=0) + c.config->construction_limit + 5 + client_audio_entity_capacity(c.audio);
    status(c, "Create authoritative ECS world and terrain overlay");
    if (capacity > UINT32_MAX ||
        !world_create(&c.world, c.content,
                      {{uint32_t(capacity), 32, 48}, size_t(c.config->terrain_budget_mib) * 1024 * 1024}))
        return false;
    if(!environment_create(&c.environment,c.world.ecs,c.environment_config))return false;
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
                                        c.config->estimated_move_cost,c.config->detour_near_metres,c.config->detour_max_metres});
    c.logistics=logistics_create(&c.world,c.actors,&c.economy,{c.config->inventory_stacks,c.config->inventory_terms,
        size_t(c.config->inventory_budget_mib)*1024*1024});
    c.combat=combat_create(&c.world,c.actors,c.economy.blocked_retry_ns);
    if(!c.actors||!c.logistics||!c.combat||c.assets.deposit_count!=c.economy.deposit_count)return false;
    c.deposit_bounds=static_cast<r3::Bounds3D *>(calloc(c.economy.deposit_count,sizeof(r3::Bounds3D)));
    c.deposit_bounds_valid=static_cast<uint8_t *>(calloc(c.economy.deposit_count,1));
    c.deposit_seen=static_cast<uint8_t *>(calloc(c.economy.deposit_count,1));
    if(c.economy.deposit_count&&(!c.deposit_bounds||!c.deposit_bounds_valid||!c.deposit_seen))return false;
    c.construction=construction_create(&c.world,c.actors,c.logistics,&c.economy);
    c.recruitment=recruitment_create(&c.world,c.actors,c.logistics,&c.economy);
    c.pending_sites=static_cast<ecs::EcsEntity *>(calloc(c.config->construction_limit,sizeof(ecs::EcsEntity)));
    if(!c.construction||!c.recruitment||(c.config->construction_limit&&!c.pending_sites))return false;
    c.orders=orders_create(&c.world,c.actors,c.logistics,c.construction,c.combat,c.config->actor_limit,
                           c.config->order_queue_capacity,size_t(c.config->order_queue_budget_mib)*1024*1024,c.economy.blocked_retry_ns);
    if(!c.orders)return false;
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
    if(!selection_create(&c.selection,c.config->actor_limit,c.world.max_entities,c.config->group_count))return false;
    c.new_actors = static_cast<ecs::EcsEntity *>(calloc(c.config->actor_limit, sizeof(ecs::EcsEntity)));
    c.command_members=static_cast<ecs::EcsEntity *>(calloc(c.config->actor_limit,sizeof(ecs::EcsEntity)));
    c.gather_tools=static_cast<uint8_t *>(calloc(c.content->resource_count,1));
    if(!c.command_members||(c.content->resource_count&&!c.gather_tools))return false;
    for(uint32_t i=0;i<c.economy.deposit_count;++i){
        const auto tool=c.economy.deposits[i].required_tool;
        if(tool==inventory_no_tool)c.gather_no_tool=true;
        else if(tool<c.content->resource_count)c.gather_tools[tool]=1;
    }
    auto *spawns = static_cast<ActorSpawn *>(calloc(c.config->spawn_count, sizeof(ActorSpawn)));
    auto *entities = static_cast<ecs::EcsEntity *>(calloc(c.config->spawn_count, sizeof(ecs::EcsEntity)));
    bool ok = c.actors && c.selection.entries && c.new_actors && spawns && entities;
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
        const auto &object=c.content->objects[i];if(object.resource)continue;assets::AssetHandle mesh{},material{};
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
    if(!apply_environment(c))return false;
    c.cx = c.players[c.config->local_player].start->x;
    c.cz = c.players[c.config->local_player].start->z;
    c.height = c.config->camera_height;
    status(c, "Found HQ first. Choose green ground.");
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
    if (!client_audio_load(&c.audio,c.assets.server)||!create_world(c)) return false;
    if(!client_audio_attach(c.audio,&c.world,c.logistics,c.camera,!c.smoke,&c.economy))return false;
    auto *owners=static_cast<ecs::EcsEntity *>(calloc(c.config->player_count,sizeof(ecs::EcsEntity)));
    if(!owners)return false;
    for(uint32_t i=0;i<c.config->player_count;++i)owners[i]=c.players[i].entity;
    c.fog=fog_create(c.world,owners,c.config->player_count,size_t(c.config->fog_budget_mib)*1024*1024);
    free(owners);
    c.fog_pixels=static_cast<uint8_t *>(malloc(map_cell_count(c.world.map)));
    if(!c.fog||!c.fog_pixels||!fog_update(c.fog,c.world,current_sight(c))||!fog_present(c)||
       !gfx::texture_create(&c.fog_texture,int(map_columns(c.world.map)),int(map_rows(c.world.map)),
          gfx::TextureFormat::mask8,gfx::TextureFilter::linear,c.fog_pixels,&c.error))return false;
    c.fog_uploaded=fog_revision(c.fog,c.config->local_player);
    const size_t marker_bytes=size_t(map_cell_count(c.world.map))*4;
    c.map_marks=static_cast<uint8_t *>(calloc(marker_bytes,1));
    c.map_marks_previous=static_cast<uint8_t *>(calloc(marker_bytes,1));
    if(!c.map_marks||!c.map_marks_previous||
        !gfx::texture_create(&c.minimap_marks,int(map_columns(c.world.map)),int(map_rows(c.world.map)),
          gfx::TextureFormat::rgba8,gfx::TextureFilter::nearest,c.map_marks,&c.error))return false;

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
    c.snap_enabled=c.config->placement_snap_enabled;
    c.snap_toggle_key=SDL_GetScancodeFromName(c.config->snap_toggle_input);
    if(c.snap_toggle_key==SDL_SCANCODE_UNKNOWN||c.snap_toggle_key==SDL_SCANCODE_ESCAPE)return false;
    for(const auto key:c.keys)if(key==c.snap_toggle_key)return false;
    for(const auto key:c.production_keys)if(key==c.snap_toggle_key)return false;
    for(uint32_t i=0;i<c.config->group_count;++i){
        c.group_keys[i]=SDL_GetScancodeFromName(c.config->group_input[i]);
        if(c.group_keys[i]==SDL_SCANCODE_UNKNOWN||c.group_keys[i]==SDL_SCANCODE_ESCAPE||c.group_keys[i]==c.snap_toggle_key)return false;
        for(auto key:c.keys)if(key==c.group_keys[i])return false;
        for(auto key:c.production_keys)if(key==c.group_keys[i])return false;
        for(uint32_t j=0;j<i;++j)if(c.group_keys[i]==c.group_keys[j])return false;
    }
    c.render =
        r3::render_create(c.world.max_entities, c.assets.server, c.assets.mesh_type, c.assets.texture_type,c.assets.material_type,c.config->actor_limit*3);
    c.shadow=r3::shadow_create(c.world.max_entities,int(c.config->shadow_resolution),c.assets.server,c.assets.mesh_type,c.assets.texture_type,&c.error,c.assets.material_type,c.config->actor_limit*3);
    if (!gfx::texture_create(&c.font_texture, int(c.font.width), int(c.font.height),
                            gfx::TextureFormat::mask8, gfx::TextureFilter::linear, c.font.pixels, &c.error))
        return false;
    c.font.font.texture = c.font_texture.id;
    ui::ui_font_release_pixels(&c.font);
    c.hud = ui::ui_create({hud_vertex_budget, 4096, 8, c.font_texture.id, {}, {.5f / c.font.width, .5f / c.font.height}});
    c.post = r3::post_create(&c.error);
    const bool ready = c.render && c.shadow && c.post && c.hud && r3::lit_program_create(&c.lit, &c.error) &&
                       ug::ui_gl_create(&c.hud_gl, &c.error)&&
                       client_portrait_create(&c.portrait,c.assets,c.config->portrait,&c.error)&&
                       client_weather_fx_create(&c.weather_fx,&c.error);
    if (ready){
        if(!c.smoke||c.visible_smoke)SDL_HideCursor();
        status(c, "Found HQ first. Choose green ground.");
    }
    return ready;
}
void cleanup(Client &c) {
    SDL_ShowCursor();free(c.deposit_bounds);free(c.deposit_bounds_valid);free(c.deposit_seen);
    ui::ui_destroy(c.hud);
    if (c.window.context) {
        client_weather_fx_destroy(&c.weather_fx);
        client_portrait_destroy(&c.portrait);
        ug::ui_gl_destroy(&c.hud_gl);
        gfx::texture_destroy(&c.font_texture);
        gfx::texture_destroy(&c.fog_texture);gfx::texture_destroy(&c.minimap_marks);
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
    client_audio_detach(c.audio);
    orders_destroy(c.orders);
    combat_destroy(c.combat);
    recruitment_destroy(c.recruitment);
    construction_destroy(c.construction);
    logistics_destroy(c.logistics);
    actors_destroy(c.actors);
    fog_destroy(c.fog);free(c.fog_pixels);free(c.map_marks);free(c.map_marks_previous);
    world_destroy(&c.world);
    economy_definitions_destroy(&c.economy);
    selection_destroy(&c.selection);free(c.pending_sites);free(c.new_actors);free(c.command_members);free(c.gather_tools);
    free(c.players);
    free(c.owner_index);
    client_assets_destroy(&c.assets);
    client_audio_destroy(c.audio);
    pl::window_close(&c.window);
}
bool camera_view(Client &c) {
    if(c.pw<=0||c.ph<=0)return false;
    const auto &cfg=*c.config;const float h=c.height,p=cfg.camera_pitch;
    // The camera focus belongs to the playable viewport, not to the hidden
    // center underneath the bottom HUD. Solve perspective projection for
    // the ground-plane offset that places the focus at the field center.
    const float ndc=float(int(cfg.hud_height)-int(cfg.header_height))/fmaxf(1,float(c.h));
    const float slope=ndc*tanf(cfg.camera_fov*.5f),sin_pitch=sinf(p);
    const float divisor=sin_pitch-slope*cosf(p);
    const float shift=divisor>0?slope*(h/sin_pitch)/divisor:0;
    const float half=c.content->map_depth*.5f;
    const float target_z=clamp(c.cz+shift,-half,nextafterf(half,-INFINITY));
    float elevation{};if(!map_sample(c.world.map,c.cx,target_z,&elevation))return false;
    const float far_plane=4*fmaxf(c.content->map_width,c.content->map_depth)+cfg.max_height*3;
    c.view={{c.cx,elevation+h,target_z+h/tanf(p)},{c.cx,elevation,target_z},{0,1,0},cfg.camera_fov,float(c.pw)/c.ph,.15f,far_plane};
    return r3::camera3d_matrix(&c.vp,c.view);
}
bool camera_pose(Client &c) {
    auto *t=local(c,c.camera);if(!t||!camera_view(c))return false;
    const float p=c.config->camera_pitch;
    t->translation={c.view.eye.x,c.view.eye.y,c.view.eye.z};
    t->rotation={-sinf(p*.5f),0,0,cosf(p*.5f)};
    const r3::Camera3D cam{c.view.vertical_fov,c.view.aspect,c.view.near_plane,c.view.far_plane};
    return ecs::ecs_set(c.world.ecs,c.camera,c.render_ids.camera,&cam)==ecs::ECS_OK;
}
bool camera_hierarchy(Client &c) {
    if(scene::hierarchy_update(c.hierarchy,c.world.ecs,c.world.scene)!=scene::HIERARCHY_OK)return false;
    // Resource source positions are immutable. Cache conservative world AABBs
    // once, avoiding asset lookups and sparse ECS reads for every cursor ray.
    if(!c.deposit_bounds_ready){
        for(uint32_t i=0;i<c.economy.deposit_count;++i){
            const auto e=logistics_deposit_entity(c.logistics,i);
            const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(c.assets.server,c.assets.deposit_meshes[i],c.assets.mesh_type));
            const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(c.world.ecs,e,c.world.scene.global));
            c.deposit_bounds_valid[i]=mesh&&mesh->has_bounds&&global&&r3::bounds_transform(&c.deposit_bounds[i],mesh->bounds,global->matrix.values);
        }
        c.deposit_bounds_ready=true;
    }
    return true;
}
bool camera(Client &c) { return camera_pose(c)&&camera_hierarchy(c); }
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
ecs::EcsEntity pick(Client &c, float x, float y,double *hit_depth=nullptr,bool hostile=false) {
    if(hit_depth)*hit_depth=INFINITY;
    r3::Ray3D ray{};
    if (!c.view_valid || !r3::camera3d_ray(&ray, c.view, x, y, float(c.w), float(c.h)))
        return {};
    ecs::EcsEntity hit{}, tolerance{};
    double depth = INFINITY;
    float nearest = c.config->pick_radius * c.config->pick_radius;
    visit_actors(c, [&](ecs::EcsEntity e, const Actor &a, const scene::Transform &t) {
        const bool friendly=same(a.owner,c.players[c.config->local_player].entity);
        if(friendly==hostile||a.hp<=0||(hostile&&!surveyed(c,t.translation.x,t.translation.z)))return;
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
    if(hit_depth)*hit_depth=depth;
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
bool fog_present(Client &c){
    const auto owner=c.players[c.config->local_player].entity;
    bool ok=true;
    auto show=[&](ecs::EcsEntity e,bool visible){
        auto *v=static_cast<scene::Visibility *>(ecs::ecs_get(c.world.ecs,e,c.world.scene.visibility));
        if(!v){ok=false;return;}
        v->visible=visible;
    };
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
        show(e,same(a.owner,owner)||surveyed(c,t.translation.x,t.translation.z));
    });
    visit_buildings(c,[&](ecs::EcsEntity e,const Building &b,const scene::Transform &t){
        show(e,same(b.owner,owner)||surveyed(c,t.translation.x,t.translation.z));
    });
    for(uint32_t i=0;i<c.economy.deposit_count;++i){
        const auto &d=c.economy.deposits[i];
        const auto e=logistics_deposit_entity(c.logistics,i);
        const auto visibility=fog_point(c.fog,c.world,c.config->local_player,d.x,d.z);
        if(visibility==FOG_VISIBLE){
            uint64_t left{};
            if(!inventory_deposit_remaining(logistics_inventory(c.logistics),e,&left)){ok=false;continue;}
            c.deposit_seen[i]=left>0;
        }
        // In explored fog draw the last observed static silhouette. Do not
        // consult hidden current stock (which could reveal foreign work).
        show(e,visibility!=FOG_UNKNOWN&&c.deposit_seen[i]);
    }
    const auto revision=fog_revision(c.fog,c.config->local_player);
    if(revision!=c.fog_uploaded){
        const auto *cells=fog_cells(c.fog,c.config->local_player);
        const uint8_t memory=uint8_t(lroundf(c.config->fog_memory_darkness*UINT8_MAX));
        for(uint32_t i=0;i<map_cell_count(c.world.map);++i)
            c.fog_pixels[i]=cells[i]==FOG_UNKNOWN?UINT8_MAX:cells[i]==FOG_EXPLORED?memory:0;
        // Initial upload happens once, thereafter only on a changed grid.
        if(c.fog_texture.id){
            ok=gfx::texture_update(c.fog_texture,c.fog_pixels,map_cell_count(c.world.map),&c.error)&&ok;
            if(ok)c.fog_uploaded=revision;
        }
    }
    return ok;
}
ecs::EcsEntity pick_building(Client &c,float x,float y,double *hit_depth=nullptr){
    if(hit_depth)*hit_depth=INFINITY;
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
    if(hit_depth)*hit_depth=depth;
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
    selection_clear(c.selection);c.selected_deposit=UINT32_MAX;c.selected_building=e;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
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
        if(c.economy.buildings[b].construction_ns){c.build_definition=b;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);return;}
    }
    c.build_definition=UINT32_MAX;
}
bool place_site(Client &c,uint32_t definition,float x,float z){
    if(c.created_sites>=c.config->construction_limit||definition>=c.assets.building_count||!surveyed(c,x,z))return false;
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
bool contains(const Client &c, ecs::EcsEntity e) {return selection_contains(c.selection,e);}
bool selectable(void *ctx,ecs::EcsEntity e){
    auto &c=*static_cast<Client *>(ctx);const auto *a=actor(c,e);
    return a&&a->hp>0&&same(a->owner,c.players[c.config->local_player].entity);
}
void select_one(Client &c, ecs::EcsEntity e, bool add) {
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    if (!add)selection_clear(c.selection);
    if(selectable(&c,e))selection_add(c.selection,e);
}
void select_box(Client &c, float x, float y, bool add) {
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    if (!add)selection_clear(c.selection);
    const float l = fminf(c.press_x, x), r = fmaxf(c.press_x, x), t = fmaxf(c.config->header_height,fminf(c.press_y, y)),
                b = fminf(c.h-c.config->hud_height,fmaxf(c.press_y, y));
    visit_actors(c, [&](ecs::EcsEntity e, const Actor &a, const scene::Transform &tr) {
        if (!same(a.owner, c.players[c.config->local_player].entity) || a.hp <= 0)return;
        r3::ScreenPoint3D p{};
        if (project(c, actor_center(c, a, tr), &p) && p.x >= l && p.x <= r && p.y >= t && p.y <= b)
            selection_add(c.selection,e);
    });
}
void select_type(Client &c,ecs::EcsEntity clicked,bool add){
    const auto *selected=actor(c,clicked);if(!selected||!selectable(&c,clicked))return;
    const uint32_t definition=selected->definition;
    select_one(c,clicked,add);
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
        if(a.definition!=definition||a.hp<=0||!same(a.owner,c.players[c.config->local_player].entity))return;
        r3::ScreenPoint3D p{};
        if(project(c,actor_center(c,a,t),&p)&&p.x>=0&&p.x<c.w&&p.y>=c.config->header_height&&p.y<c.h-c.config->hud_height)
            selection_add(c.selection,e);
    });
    selection_promote(c.selection,clicked);
}
bool deposit_available(Client &c,uint32_t i){
    uint64_t remaining{};
    return i<c.economy.deposit_count&&surveyed(c,c.economy.deposits[i].x,c.economy.deposits[i].z)&&
        inventory_deposit_remaining(logistics_inventory(c.logistics),logistics_deposit_entity(c.logistics,i),&remaining)&&remaining>0;
}
uint32_t pick_deposit(Client &c,float x,float y,double *hit_depth=nullptr){
    if(hit_depth)*hit_depth=INFINITY;
    r3::Ray3D ray{};
    if(!c.view_valid||!r3::camera3d_ray(&ray,c.view,x,y,float(c.w),float(c.h)))return UINT32_MAX;
    uint32_t hit=UINT32_MAX;double depth=INFINITY;
    if(!c.deposit_bounds_ready)return hit;
    for(uint32_t i=0;i<c.economy.deposit_count;++i){
        double d{};
        if(c.deposit_bounds_valid[i]&&intersect(ray,c.deposit_bounds[i],&d)&&d<depth&&deposit_available(c,i)){depth=d;hit=i;}
    }
    if(hit_depth)*hit_depth=depth;
    return hit;
}
void choose_deposit(Client &c,uint32_t i){
    if(!deposit_available(c,i))return;
    c.selected_building={};selection_clear(c.selection);c.selected_deposit=i;
    c.inventory_offset=c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    const auto &d=c.economy.deposits[i];uint64_t left{};
    inventory_deposit_remaining(logistics_inventory(c.logistics),logistics_deposit_entity(c.logistics,i),&left);
    snprintf(c.status,sizeof(c.status),"%s: %llu units. Select workers, right-click this resource.",
             c.content->resources[d.resource].name,(unsigned long long)left);
}
// UI capabilities describe actual authored abilities and inventory. The
// order/work modules remain authoritative and revalidate every submission.
struct ActorCommandFacts {
    bool owned{},move{},attack{},carry{},gather{},retry{};
    uint32_t equipped{inventory_no_tool};
};
ActorCommandFacts actor_command_facts(Client &c,ecs::EcsEntity e){
    ActorCommandFacts f{};
    if(!selectable(&c,e))return f;
    const auto *a=actor(c,e);if(!a||a->definition>=c.content->actor_count)return f;
    const auto &def=c.content->actors[a->definition];f.owned=true;
    f.move=def.speed>0;
    f.attack=def.attack_damage>0&&def.attack_reach>0&&def.attack_period_ns&&def.attack_impact_ns;
    InventoryTotals totals{};
    if(inventory_totals(logistics_inventory(c.logistics),e,&totals)){
        f.equipped=totals.equipped;
        f.carry=totals.capacity.units>0&&totals.capacity.mass_kg>0;
        f.gather=f.carry&&f.move&&(c.gather_no_tool||(f.equipped<c.content->resource_count&&c.gather_tools[f.equipped]));
    }
    LogisticsTask task{};f.retry=logistics_task(c.logistics,e,&task)&&task.phase==LOGISTICS_PAUSED;
    return f;
}
bool eligible_order(const ActorCommandFacts &f,OrderKind kind,uint32_t required_tool){
    if(!f.owned)return false;
    switch(kind){
    case ORDER_MOVE:case ORDER_STORAGE_MOVE:case ORDER_CONSTRUCT:return f.move;
    case ORDER_GATHER:return f.move&&f.carry&&(required_tool==inventory_no_tool||f.equipped==required_tool);
    case ORDER_HAUL:return f.move&&f.carry;
    case ORDER_ATTACK:return f.attack;
    case ORDER_STOP:return true;
    }
    return false;
}
bool submit_order(Client &c,OrderCommand command,bool append,uint32_t count=0,uint32_t deposit_index=UINT32_MAX){
    selection_prune(c.selection,selectable,&c);
    const auto owner=c.players[c.config->local_player].entity;
    if(!c.selection.count){status(c,"Select people first.");return false;}
    const uint32_t selected=c.selection.count;
    if(!count||count>selected)count=selected;
    uint32_t required_tool=inventory_no_tool;
    if(command.kind==ORDER_GATHER){
        if(deposit_index>=c.economy.deposit_count||!same(logistics_deposit_entity(c.logistics,deposit_index),command.source)){
            status(c,"Resource is no longer available.");return false;
        }
        required_tool=c.economy.deposits[deposit_index].required_tool;
    }
    uint32_t eligible=0;
    for(uint32_t i=0;i<selected&&eligible<count;++i){
        const auto e=c.selection.entries[i];
        if(eligible_order(actor_command_facts(c,e),command.kind,required_tool))c.command_members[eligible++]=e;
    }
    if(!eligible){status(c,command.kind==ORDER_GATHER?"No selected unit has a suitable equipped tool.":"No selected unit can perform this order.");return false;}
    const auto r=orders_issue(c.orders,owner,c.command_members,eligible,command,append,combat_visible,&c);
    if(r.status==ORDER_INTERNAL){c.failed=true;return false;}
    if(!r.accepted){
        const char *reason="Order unavailable";
        if(r.status==ORDER_LIMIT)reason="Order queue capacity reached";
        else if(r.status==ORDER_OWNER)reason="Select your own living units";
        else if(command.kind==ORDER_MOVE||command.kind==ORDER_STORAGE_MOVE){
            if(r.native_status==ACTORS_NO_PATH)reason="No navigable route";
            else if(r.native_status==ACTORS_OCCUPIED)reason="Destination occupied";
            else if(r.native_status==ACTORS_LIMIT)reason="All route slots are busy";
        }else if(command.kind==ORDER_CONSTRUCT){
            if(r.native_status==CONSTRUCTION_INSUFFICIENT)reason="Supply construction materials first";
            else if(r.native_status==CONSTRUCTION_BUSY)reason="Construction site already assigned";
        }else if(command.kind==ORDER_GATHER&&r.native_status==LOGISTICS_TOOL)reason="Equip a suitable tool first";
        else if(command.kind==ORDER_ATTACK&&r.native_status==COMBAT_TARGET_LOST)reason="Target no longer visible";
        snprintf(c.status,sizeof(c.status),"%s. Previous orders kept.",reason);return false;
    }
    if(command.kind==ORDER_STOP){c.target_valid=false;status(c,"Orders canceled for selected units.");return true;}
    const char *name=command.kind==ORDER_ATTACK?"Attack":command.kind==ORDER_GATHER?"Gather/deliver":
        command.kind==ORDER_HAUL?"Haul":command.kind==ORDER_CONSTRUCT?"Construction":"Move";
    if(r.accepted<selected)snprintf(c.status,sizeof(c.status),"%s %s for %u/%u units; others kept their orders.",name,append?"queued":"issued",r.accepted,selected);
    else if(!append&&r.native_status)snprintf(c.status,sizeof(c.status),"%s accepted; check the unit's work status.",name);
    else snprintf(c.status,sizeof(c.status),"%s %s for %u unit%s.",name,append?"queued":"issued",r.accepted,r.accepted==1?"":"s");
    c.target_x=command.x;c.target_z=command.z;
    if(const auto *t=local(c,command.kind==ORDER_GATHER?command.source:command.target)){
        c.target_x=t->translation.x;c.target_z=t->translation.z;
    }
    c.target_valid=true;c.target_hostile=command.kind==ORDER_ATTACK;c.target_age=0;
    return true;
}
bool issue_world_order(Client &c,float gx,float gz,ecs::EcsEntity to_storage={},uint32_t picked=UINT32_MAX,bool screen_pick=false,bool append=false){
    selection_prune(c.selection,selectable,&c);
    const auto storage=owned_building(c,c.delivery_target)?c.delivery_target:c.players[c.config->local_player].headquarters;
    uint32_t deposit=picked;double nearest=INFINITY;
    for(uint32_t i=0;!screen_pick&&i<c.economy.deposit_count;++i){
        const auto &d=c.economy.deposits[i];const double dx=double(gx)-d.x,dz=double(gz)-d.z,dist=dx*dx+dz*dz;
        if(deposit_available(c,i)&&dist<=double(d.interact_range)*d.interact_range&&dist<nearest){deposit=i;nearest=dist;}
    }
    if(!to_storage.generation&&deposit!=UINT32_MAX){
        if(!storage.generation){status(c,"Choose an owned delivery building.");return false;}
        return submit_order(c,{ORDER_GATHER,logistics_deposit_entity(c.logistics,deposit),storage,{},gx,gz},append,0,deposit);
    }
    if(to_storage.generation)return submit_order(c,{ORDER_STORAGE_MOVE,{},to_storage,{},gx,gz},append);
    return submit_order(c,{ORDER_MOVE,{},{},{},gx,gz},append);
}
enum class OrderMode { context,move,haul,attack,gather,construct };
bool issue_move(Client &c,float x,float y,OrderMode mode=OrderMode::context,bool append=false){
    const auto owner=c.players[c.config->local_player].entity;
    const bool forced_haul=mode==OrderMode::haul,forced_move=mode==OrderMode::move;
    double building_depth=INFINITY,deposit_depth=INFINITY,enemy_depth=INFINITY;
    auto target=pick_building(c,x,y,&building_depth);
    const auto deposit=pick_deposit(c,x,y,&deposit_depth);
    const auto enemy=pick(c,x,y,&enemy_depth,true);
    if(mode==OrderMode::attack){
        if(!enemy.generation){status(c,"Select a visible enemy.");return false;}
        return submit_order(c,{ORDER_ATTACK,{},enemy},append);
    }
    if(mode==OrderMode::gather){
        if(deposit==UINT32_MAX){status(c,"Select a visible resource matching the equipped tool.");return false;}
        const auto &d=c.economy.deposits[deposit];return issue_world_order(c,d.x,d.z,{},deposit,true,append);
    }
    if(mode==OrderMode::construct){
        const auto *b=owned_building(c,target);
        if(!b||b->finished){status(c,"Choose an owned unfinished construction site.");return false;}
        return submit_order(c,{ORDER_CONSTRUCT,{},target},append,1);
    }
    if(mode==OrderMode::context&&enemy.generation&&c.selection.count&&
       enemy_depth<building_depth&&enemy_depth<deposit_depth)return submit_order(c,{ORDER_ATTACK,{},enemy},append);
    if(mode==OrderMode::context&&deposit!=UINT32_MAX&&deposit_depth<building_depth)target={};
    if(!forced_move&&c.selection.count&&target.generation){
        const auto *b=owned_building(c,target);
        if((forced_haul||(SDL_GetModState()&SDL_KMOD_CTRL))&&c.haul_resource<c.content->resource_count&&
           owned_building(c,c.haul_source)&&!same(c.haul_source,target)){
            auto *stock=logistics_inventory(c.logistics);uint64_t quantity{};
            if(!inventory_quantity(stock,c.haul_source,c.haul_resource,&quantity)||!quantity){
                status(c,"Choose an available resource in the source building.");return false;}
            return submit_order(c,{ORDER_HAUL,c.haul_source,target,{c.haul_resource,quantity}},append,1);
        }
        if(forced_haul){status(c,"Choose a different owned delivery building with actual source cargo.");return false;}
        if(b&&!b->finished)return submit_order(c,{ORDER_CONSTRUCT,{},target},append,1);
    }
    if(forced_haul){status(c,"Click an owned building as the haul destination.");return false;}
    float gx{},gz{};LogisticsAccess access{};
    const bool to_storage=!forced_move&&target.generation&&c.selection.count&&logistics_building_access(c.logistics,owner,target,&access);
    if(to_storage){gx=access.x;gz=access.z;}
    if(!c.selection.count||(!to_storage&&!ground(c,x,y,&gx,&gz))){
        status(c,"Select people and choose a map destination.");return false;}
    return issue_world_order(c,gx,gz,to_storage?target:ecs::EcsEntity{},(to_storage||forced_move)?UINT32_MAX:deposit,true,append);
}
ui::UiRect minimap(const Client &c) {
    return hud_layout(float(c.w),float(c.h),*c.config).map;
}
void pan_to(Client &c, float x, float z) {
    const float w=c.content->map_width*.5f,d=c.content->map_depth*.5f;
    c.cx=clamp(x,-w,nextafterf(w,-INFINITY));
    c.cz=clamp(z,-d,nextafterf(d,-INFINITY));
    if(c.view_valid)c.view_valid=camera_view(c);
}
void focus_selection(Client &c){
    double x=0,z=0;uint32_t n=0;
    for(uint32_t i=0;i<c.selection.count;++i){
        const auto *t=local(c,c.selection.entries[i]);
        if(t){x+=t->translation.x;z+=t->translation.z;++n;}
    }
    if(n){pan_to(c,float(x/n),float(z/n));return;}
    if(const auto *t=local(c,c.selected_building))pan_to(c,t->translation.x,t->translation.z);
    else if(c.selected_deposit<c.economy.deposit_count){const auto &d=c.economy.deposits[c.selected_deposit];pan_to(c,d.x,d.z);}
}
bool group_command(Client &c,uint32_t group,bool ctrl,bool shift){
    selection_prune(c.selection,selectable,&c);
    if(group>=c.selection.group_count)return false;
    if(ctrl){
        if(!selection_store(c.selection,group))return false;
        snprintf(c.status,sizeof(c.status),"Group %s: %u units assigned.",c.config->group_input[group],c.selection.count);
        c.last_group=UINT32_MAX;return true;
    }
    if(!selection_recall(c.selection,group,shift,selectable,&c)){status(c,"Empty control group.");return false;}
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;
    const uint64_t now=SDL_GetTicksNS();
    if(c.last_group==group&&now-c.last_group_ns<=uint64_t(c.config->group_double_click_ms)*1000000)focus_selection(c);
    c.last_group=group;c.last_group_ns=now;
    snprintf(c.status,sizeof(c.status),"Group %s: %u selected.",c.config->group_input[group],c.selection.count);
    return true;
}
void minimap_world(Client &c,ui::UiRect map,float x,float y,float *gx,float *gz){
    const float w=c.content->map_width,d=c.content->map_depth;
    *gx=clamp((x-map.x)/map.width*w-w*.5f,-w*.5f,nextafterf(w*.5f,-INFINITY));
    *gz=clamp((y-map.y)/map.height*d-d*.5f,-d*.5f,nextafterf(d*.5f,-INFINITY));
}
bool found_suggested(Client &c){
    if(!c.placing)return false;
    const auto *start=c.players[c.config->local_player].start;
    pan_to(c,start->x,start->z);
    const auto preflight=placement_preview(c,start->building,start->x,start->z,true);
    if(preflight!=PLACEMENT_OK){status(c,placement_label(preflight));return false;}
    return place(c,c.config->local_player,start->x,start->z);
}
bool player_build_available(Client &c){
    if(c.placing||c.created_sites>=c.config->construction_limit)return false;
    const auto *hq=owned_building(c,c.players[c.config->local_player].headquarters);
    if(!hq||!(hq->hp>0)||!hq->finished)return false;
    for(uint32_t i=0;i<c.economy.building_count;++i)if(c.economy.buildings[i].construction_ns)return true;
    return false;
}
bool actual_resource(Client &c,ecs::EcsEntity container,uint32_t resource){
    uint64_t qty{};
    return container.generation&&resource<c.content->resource_count&&
        inventory_quantity(logistics_inventory(c.logistics),container,resource,&qty)&&qty;
}
bool actual_tool(Client &c,uint32_t resource){
    const auto *source=owned_building(c,c.haul_source);
    if(!source||!(source->hp>0)||!source->finished)return false;
    bool authored=false;
    for(uint32_t i=0;i<c.economy.tool_count;++i)if(c.economy.tools[i].resource==resource){authored=true;break;}
    if(!authored)return false;
    if(actual_resource(c,c.haul_source,resource))return true;
    for(uint32_t i=0;i<c.selection.count;++i)
        if(selectable(&c,c.selection.entries[i])&&actual_resource(c,c.selection.entries[i],resource))return true;
    return false;
}
bool any_actual_tool(Client &c){
    for(uint32_t i=0;i<c.economy.tool_count;++i)if(actual_tool(c,c.economy.tools[i].resource))return true;
    return false;
}
struct CommandCapabilities {
    HudActionMask mask{};
    uint32_t eligible[HUD_ACTION_COUNT]{};
    uint32_t gather_tool{inventory_no_tool};
};
CommandCapabilities command_capabilities(Client &c){
    CommandCapabilities result{};
    auto add=[&](HudAction act,uint32_t count=1){result.mask|=hud_action_bit(act);result.eligible[act]+=count;};
    if(c.placing){add(HUD_FOUND);add(HUD_CENTER);return result;}
    if(c.selection.count){
        const auto *haul_source=owned_building(c,c.haul_source);
        const bool haul=haul_source&&haul_source->hp>0&&actual_resource(c,c.haul_source,c.haul_resource);
        const bool tool=any_actual_tool(c),equip=actual_tool(c,c.tool_choice);
        const bool warehouse_has_tool=equip&&actual_resource(c,c.haul_source,c.tool_choice);
        bool first_gather=true;
        for(uint32_t i=0;i<c.selection.count;++i){
            const auto f=actor_command_facts(c,c.selection.entries[i]);
            if(!f.owned)continue;
            add(HUD_STOP);add(HUD_FOCUS);
            if(f.move){add(HUD_MOVE);if(c.pending_count)add(HUD_CONSTRUCT);}
            if(f.attack)add(HUD_ATTACK);
            if(f.gather){
                add(HUD_GATHER);
                if(first_gather){result.gather_tool=f.equipped;first_gather=false;}
                else if(result.gather_tool!=f.equipped)result.gather_tool=inventory_no_tool;
            }
            if(f.move&&f.carry&&haul)add(HUD_HAUL);
            if(f.carry&&tool)add(HUD_TOOL);
            if(f.carry&&equip&&(warehouse_has_tool||actual_resource(c,c.selection.entries[i],c.tool_choice)))add(HUD_EQUIP);
            if(f.retry)add(HUD_RETRY);
        }
    }else if(const auto *b=owned_building(c,c.selected_building);b&&b->hp>0){
        add(HUD_FOCUS);
        InventoryTotals totals{};
        if(inventory_totals(logistics_inventory(c.logistics),c.selected_building,&totals)&&totals.stacks)add(HUD_CARGO);
        if(b->finished){
            for(uint32_t i=0;i<c.economy.recipe_count;++i)if(c.economy.recipes[i].building==b->definition){add(HUD_RECIPE);break;}
            if(c.recipe_choice<c.economy.recipe_count&&c.economy.recipes[c.recipe_choice].building==b->definition)add(HUD_START_RECIPE);
            for(uint32_t i=0;i<c.economy.recruitment_count;++i)if(c.economy.recruitments[i].building==b->definition){add(HUD_TRAIN);break;}
            if(c.recruitment_choice<c.economy.recruitment_count&&c.economy.recruitments[c.recruitment_choice].building==b->definition)add(HUD_START_TRAIN);
            RecruitmentTask task{};
            if(recruitment_task(c.recruitment,c.selected_building,&task)&&task.phase!=RECRUITMENT_COMPLETE)add(HUD_CANCEL_TRAIN);
            if(any_actual_tool(c))add(HUD_TOOL);
        }
    }else if(local(c,c.selected_building)||c.selected_deposit<c.economy.deposit_count)add(HUD_FOCUS);
    return result;
}
bool action_enabled(Client &c,HudAction act){
    if(act==HUD_BUILD)return player_build_available(c);
    // H remains a global camera shortcut after founding.
    if(act==HUD_CENTER)return true;
    return (command_capabilities(c).mask&hud_action_bit(act))!=0;
}
HudLayout command_layout(Client &c,const CommandCapabilities &caps){
    auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    hud_commands(&layout,caps.mask,player_build_available(c));return layout;
}
HudLayout command_layout(Client &c){return command_layout(c,command_capabilities(c));}
const char *action_name(HudAction a){
    static constexpr const char *names[]{"Move","Stop","Build","Recipe","Produce","Train","Recruit","Cancel","Tool","Equip","Haul","Retry","Found","Cargo","Center","Attack","Gather","Construct","Focus"};
    static_assert(sizeof(names)/sizeof(*names)==HUD_ACTION_COUNT);
    return a<HUD_ACTION_COUNT?names[a]:"";
}
const char *action_help(HudAction a){
    switch(a){
    case HUD_MOVE:return "Move eligible units to ground. Shift+RMB queues.";
    case HUD_GATHER:return "Gather from a resource matching each equipped tool. Shift queues.";
    case HUD_CONSTRUCT:return "Assign one eligible worker to an owned unfinished site.";
    case HUD_FOCUS:return "Center camera on the selection.";
    case HUD_ATTACK:return "Attack a visible enemy; right-click also uses context.";
    case HUD_STOP:return "Stop selected workers; carried stock is preserved.";
    case HUD_BUILD:return "Choose a building type, click a valid site.";
    case HUD_RECIPE:return "Choose real recipes at the selected finished workshop.";
    case HUD_START_RECIPE:return "Start the selected material recipe.";
    case HUD_TRAIN:return "Choose a worker type at the selected training facility.";
    case HUD_START_TRAIN:return "Train a new worker from actual materials.";
    case HUD_CANCEL_TRAIN:return "Cancel training; unused materials remain.";
    case HUD_TOOL:return "Cycle authored tools for physical equipment.";
    case HUD_EQUIP:return "Equip the chosen tool at the selected warehouse access.";
    case HUD_HAUL:return "One eligible unit hauls the chosen finite source stock.";
    case HUD_RETRY:return "Resume a paused logistics order with its existing cargo.";
    case HUD_FOUND:return "Found your headquarters at the suggested valid site.";
    case HUD_CARGO:return "Cycle the actual available resource in the source.";
    case HUD_CENTER:return "Center camera on the suggested headquarters site.";
    default:return "";
    }
}
const char *action_key(const Client &c,HudAction a){
    switch(a){
    case HUD_MOVE:case HUD_GATHER:case HUD_CONSTRUCT:return "RMB";
    case HUD_FOCUS:return c.config->input[5];
    case HUD_ATTACK:return c.config->production_input[ATTACK_CONTROL];
    case HUD_STOP:return c.config->input[6];
    case HUD_BUILD:return c.config->production_input[BUILD_CYCLE];
    case HUD_RECIPE:return c.config->production_input[RECIPE_CYCLE];
    case HUD_START_RECIPE:return c.config->production_input[RECIPE_START];
    case HUD_TRAIN:return c.config->production_input[RECRUIT_CYCLE];
    case HUD_START_TRAIN:return c.config->production_input[RECRUIT_START];
    case HUD_CANCEL_TRAIN:return c.config->production_input[RECRUIT_CANCEL];
    case HUD_TOOL:return c.config->production_input[TOOL_CYCLE];
    case HUD_EQUIP:return c.config->production_input[EQUIP_TOOL];
    case HUD_HAUL:return "Ctrl";
    case HUD_RETRY:return c.config->production_input[LOGISTICS_RETRY];
    case HUD_FOUND:return c.config->input[7];
    case HUD_CARGO:return c.config->production_input[CARGO_CYCLE];
    case HUD_CENTER:return c.config->input[4];
    default:return "";
    }
}
// Direct authored choice menu. The same index lookup drives click and rendering;
// no copied recipe/building data or arbitrary key dispatch.
uint32_t choice_count(const Client &c,HudAction mode){
    switch(mode){case HUD_BUILD:return c.economy.building_count;
    case HUD_RECIPE:return c.economy.recipe_count;
    case HUD_TRAIN:return c.economy.recruitment_count;
    case HUD_TOOL:return c.economy.tool_count;default:return 0;}
}
bool choice_available(Client &c,HudAction mode,uint32_t i){
    const auto *b=owned_building(c,c.selected_building);
    switch(mode){case HUD_BUILD:return i<c.economy.building_count&&c.economy.buildings[i].construction_ns;
    case HUD_RECIPE:return b&&b->finished&&i<c.economy.recipe_count&&c.economy.recipes[i].building==b->definition;
    case HUD_TRAIN:return b&&b->finished&&i<c.economy.recruitment_count&&c.economy.recruitments[i].building==b->definition;
    case HUD_TOOL:return i<c.economy.tool_count&&actual_tool(c,c.economy.tools[i].resource);default:return false;}
}
uint32_t choice_total(Client &c){
    uint32_t total=0;for(uint32_t i=0;i<choice_count(c,c.choice_mode);++i)total+=choice_available(c,c.choice_mode,i);return total;
}
uint32_t choice_index(Client &c,uint32_t ordinal){
    for(uint32_t i=0;i<choice_count(c,c.choice_mode);++i)if(choice_available(c,c.choice_mode,i)&&ordinal--==0)return i;
    return UINT32_MAX;
}
constexpr uint32_t choice_rows=5;
ui::UiRect choice_panel(const Client &c,const HudLayout &layout){
    const float w=fminf(338.f,float(c.w)-20),h=choice_rows*42.f+32;
    return {float(c.w)-w-10,layout.commands_frame.y-h-5,w,h};
}
ui::UiRect choice_cell(ui::UiRect panel,uint32_t row){return {panel.x+12,panel.y+25+row*42,panel.width-24,40};}
bool choose_entry(Client &c,uint32_t i){
    if(!choice_available(c,c.choice_mode,i))return false;
    switch(c.choice_mode){
    case HUD_BUILD:c.build_definition=i;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);
        status(c,"Left-click a green building footprint; right-click to cancel.");break;
    case HUD_RECIPE:c.recipe_choice=i;c.recruitment_choice=UINT32_MAX;break;
    case HUD_TRAIN:c.recruitment_choice=i;break;
    case HUD_TOOL:c.tool_choice=c.economy.tools[i].resource;break;
    default:return false;
    }
    c.choice_mode=HUD_ACTION_COUNT;c.choice_offset=0;return true;
}
bool choice_click(Client &c,const HudLayout &layout,float x,float y){
    if(c.choice_mode==HUD_ACTION_COUNT)return false;
    const auto p=choice_panel(c,layout);
    if(!hud_contains(p,x,y))return false;
    for(uint32_t i=0;i<choice_rows;++i)if(hud_contains(choice_cell(p,i),x,y))
        choose_entry(c,choice_index(c,c.choice_offset+i));
    return true;
}
bool open_choices(Client &c,HudAction action){
    if(!action_enabled(c,action))return false;
    c.command_mode=HUD_ACTION_COUNT;
    if(c.choice_mode==action){c.choice_mode=HUD_ACTION_COUNT;return true;}
    c.choice_mode=action;c.choice_offset=0;return true;
}
bool invoke_action(Client &c,HudAction action){
    if(!action_enabled(c,action)){status(c,action_help(action));return false;}
    c.command_mode=HUD_ACTION_COUNT;c.choice_mode=HUD_ACTION_COUNT;const auto owner=c.players[c.config->local_player].entity;
    switch(action){
    case HUD_MOVE:case HUD_HAUL:case HUD_ATTACK:case HUD_GATHER:case HUD_CONSTRUCT:c.command_mode=action;status(c,action_help(action));return true;
    case HUD_STOP:
        return submit_order(c,{ORDER_STOP},false);
    case HUD_BUILD:cycle_build(c);return true;
    case HUD_RECIPE:c.recruitment_choice=UINT32_MAX;cycle_recipe(c);return true;
    case HUD_START_RECIPE:{const auto r=logistics_recipe_start(c.logistics,owner,c.selected_building,c.recipe_choice);
        snprintf(c.status,sizeof(c.status),"Recipe: %s (%u).",r==LOGISTICS_OK?"started":"rejected",unsigned(r));return r==LOGISTICS_OK;}
    case HUD_CARGO:cycle_resource(c);return true;
    case HUD_TRAIN:cycle_recruitment(c);return true;
    case HUD_START_TRAIN:{const auto r=recruitment_start(c.recruitment,owner,c.selected_building,c.recruitment_choice);
        snprintf(c.status,sizeof(c.status),"Training: %s (%u).",r==RECRUITMENT_OK?"started/retried":"rejected",unsigned(r));return r==RECRUITMENT_OK;}
    case HUD_CANCEL_TRAIN:{const auto r=recruitment_cancel(c.recruitment,owner,c.selected_building);
        snprintf(c.status,sizeof(c.status),"Cancel training: %s (%u).",r==RECRUITMENT_OK?"cancelled":"rejected",unsigned(r));return r==RECRUITMENT_OK;}
    case HUD_TOOL:{
        const uint32_t count=c.economy.tool_count;uint32_t start=count-1;
        for(uint32_t i=0;i<count;++i)if(c.economy.tools[i].resource==c.tool_choice){start=i;break;}
        for(uint32_t i=1;i<=count;++i){const auto r=c.economy.tools[(uint64_t(start)+i)%count].resource;
            if(actual_tool(c,r)){c.tool_choice=r;return true;}}
        return false;
    }
    case HUD_EQUIP:{
        uint32_t equipped=0;LogisticsStatus result=LOGISTICS_INVALID;
        for(uint32_t i=0;i<c.selection.count;++i){
            const auto e=c.selection.entries[i];const auto f=actor_command_facts(c,e);
            if(!f.owned||!f.carry||(!actual_resource(c,c.haul_source,c.tool_choice)&&!actual_resource(c,e,c.tool_choice)))continue;
            result=logistics_equip_from_storage(c.logistics,owner,e,c.haul_source,c.tool_choice);equipped+=result==LOGISTICS_OK;
        }
        snprintf(c.status,sizeof(c.status),"Equipped %u/%u workers (status %u). Must be at storage access.",equipped,c.selection.count,unsigned(result));return equipped!=0;
    }
    case HUD_RETRY:{
        uint32_t resumed=0;for(uint32_t i=0;i<c.selection.count;++i)if(actor_command_facts(c,c.selection.entries[i]).retry)
            resumed+=logistics_retry(c.logistics,owner,c.selection.entries[i])==LOGISTICS_OK;
        snprintf(c.status,sizeof(c.status),"Resumed %u/%u orders; carried cargo preserved.",resumed,c.selection.count);return resumed!=0;
    }
    case HUD_FOUND:return found_suggested(c);
    case HUD_CENTER:pan_to(c,c.players[c.config->local_player].start->x,c.players[c.config->local_player].start->z);return true;
    case HUD_FOCUS:focus_selection(c);return true;
    default:return false;
    }
}
HudAction key_action(const Client &c,SDL_Scancode key){
    if(key==c.keys[4])return HUD_CENTER;
    if(key==c.keys[6])return HUD_STOP;
    if(key==c.keys[7])return HUD_FOUND;
    const HudAction production[]{HUD_BUILD,HUD_RECIPE,HUD_START_RECIPE,HUD_CARGO,HUD_TRAIN,HUD_START_TRAIN,HUD_CANCEL_TRAIN,HUD_TOOL,HUD_EQUIP,HUD_RETRY,HUD_ATTACK};
    static_assert(sizeof(production)/sizeof(*production)==PRODUCTION_CONTROL_COUNT);
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i)if(key==c.production_keys[i])return production[i];
    return HUD_ACTION_COUNT;
}
// The displayed stock uses a shared deterministic slot arrangement. Exact
// inventory quantities come from the ledger on both rendering and clicks.
constexpr float item_size=36,item_gap=5;
uint32_t stock_columns(const HudLayout &layout){return uint32_t(fmaxf(1,floorf((layout.inventory.width+item_gap)/(item_size+item_gap))));}
uint32_t stock_capacity(const HudLayout &layout){return stock_columns(layout)*uint32_t(fmaxf(1,floorf((layout.inventory.height+item_gap)/(item_size+item_gap))));}
ui::UiRect stock_slot(const HudLayout &layout,uint32_t index){
    const uint32_t cols=stock_columns(layout);
    return {layout.inventory.x+float(index%cols)*(item_size+item_gap),layout.inventory.y+float(index/cols)*(item_size+item_gap),item_size,item_size};
}
ecs::EcsEntity displayed_stock(Client &c){
    if(c.selection.count&&actor(c,c.selection.entries[0]))return c.selection.entries[0];
    if(owned_building(c,c.selected_building))return c.selected_building;
    return {};
}
uint32_t stock_offset(Client &c,const HudLayout &layout,ecs::EcsEntity container){
    InventoryTotals totals{};
    if(!container.generation||!inventory_totals(logistics_inventory(c.logistics),container,&totals))return c.inventory_offset=0;
    const uint32_t cap=stock_capacity(layout);
    const uint32_t max=totals.stacks>cap?totals.stacks-cap:0;
    return c.inventory_offset=c.inventory_offset<max?c.inventory_offset:max;
}
bool group_bar_visible(const Client &c){
    if(c.placing)return false;
    for(uint32_t i=0;i<c.selection.group_count;++i)if(c.selection.group_sizes[i])return true;
    return false;
}
uint32_t roster_offset(Client &c,const HudLayout &layout){
    const uint32_t cap=hud_roster_capacity(layout),max=c.selection.count>cap?c.selection.count-cap:0;
    return c.selection_offset=c.selection_offset<max?c.selection_offset:max;
}
bool roster_click(Client &c,const HudLayout &layout,float x,float y){
    if(c.selection.count<2||!hud_contains(layout.roster,x,y))return false;
    const uint32_t offset=roster_offset(c,layout);
    for(uint32_t i=0;i<hud_roster_capacity(layout)&&offset+i<c.selection.count;++i){
        if(!hud_contains(hud_roster_cell(layout,i),x,y))continue;
        const auto e=c.selection.entries[offset+i];
        if(SDL_GetModState()&SDL_KMOD_SHIFT)selection_remove(c.selection,e);
        else {selection_promote(c.selection,e);c.inventory_offset=0;}
        return true;
    }
    return true;
}
bool inventory_scroll(Client &c,float x,float y,float delta){
    const auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    if(c.choice_mode!=HUD_ACTION_COUNT&&hud_contains(choice_panel(c,layout),x,y)){
        const uint32_t total=choice_total(c),max=total>choice_rows?total-choice_rows:0;
        c.choice_offset=uint32_t(fmin(double(max),fmax(0.,double(c.choice_offset)+(delta<0?1.:-1.))));return true;
    }
    if(c.selection.count>1&&hud_contains(layout.roster,x,y)){
        const uint32_t cap=hud_roster_capacity(layout),max=c.selection.count>cap?c.selection.count-cap:0;
        const uint32_t offset=roster_offset(c,layout),cols=hud_roster_columns(layout);
        c.selection_offset=uint32_t(fmin(double(max),fmax(0.,double(offset)+(delta<0?double(cols):-double(cols)))));
        return true;
    }
    if(!hud_contains(layout.inventory_frame,x,y))return false;
    const auto e=displayed_stock(c);
    InventoryTotals totals{};if(!e.generation||!inventory_totals(logistics_inventory(c.logistics),e,&totals))return true;
    const uint32_t cap=stock_capacity(layout),max=totals.stacks>cap?totals.stacks-cap:0,offset=stock_offset(c,layout,e);
    const int64_t next=int64_t(offset)+(delta<0?int64_t(stock_columns(layout)):-int64_t(stock_columns(layout)));
    c.inventory_offset=uint32_t(fmin(double(max),fmax(0.,double(next))));
    return true;
}
bool stock_click(Client &c,float x,float y){
    const auto container=displayed_stock(c);
    if(!container.generation||c.placing||c.build_definition!=UINT32_MAX)return false;
    const auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    auto *stock=logistics_inventory(c.logistics);uint32_t slot=0;const uint32_t offset=stock_offset(c,layout,container);
    for(uint32_t r=0;r<c.content->resource_count;++r){
        uint64_t count{};if(!inventory_quantity(stock,container,r,&count)||!count)continue;
        if(slot++<offset)continue;
        if(slot-offset>stock_capacity(layout))break;
        const auto box=stock_slot(layout,slot-offset-1);
        if(!hud_contains(box,x,y))continue;
        if(owned_building(c,container)){c.haul_source=container;c.haul_resource=r;}
        for(uint32_t i=0;i<c.economy.tool_count;++i)if(c.economy.tools[i].resource==r){c.tool_choice=r;break;}
        snprintf(c.status,sizeof(c.status),"%s: %llu units, %.1f kg. Selected resource.",c.content->resources[r].name,
            (unsigned long long)count,double(count)*c.content->resources[r].unit_mass);
        return true;
    }
    return false;
}
bool view_input(Client &c, float x, float y, bool right) {
    if (!c.view_valid)
        return false;
    const auto layout=command_layout(c);
    if(!right&&hud_contains(layout.global_build,x,y))return open_choices(c,HUD_BUILD);
    if(!right&&choice_click(c,layout,x,y))return true;
    if(right&&c.choice_mode!=HUD_ACTION_COUNT){c.choice_mode=HUD_ACTION_COUNT;return true;}
    const auto group=hud_group_hit(layout,x,y);
    if(!right&&group_bar_visible(c)&&group!=UINT32_MAX&&c.selection.group_sizes[group])
        return group_command(c,group,(SDL_GetModState()&SDL_KMOD_CTRL)!=0,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);
    const auto map = layout.map;
    if (hud_contains(map,x,y)) {
        float gx{},gz{};minimap_world(c,map,x,y,&gx,&gz);
        if(right&&!c.placing&&c.selection.count){c.command_mode=HUD_ACTION_COUNT;return issue_world_order(c,gx,gz,{},UINT32_MAX,true,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);}
        if(!right){pan_to(c,gx,gz);return true;}
        return false;
    }
    if(y>=c.h-c.config->hud_height){
        if(!right){const auto act=hud_hit(layout,x,y);
            if(act==HUD_BUILD||act==HUD_RECIPE||act==HUD_TRAIN||act==HUD_TOOL)return open_choices(c,act);
            if(act!=HUD_ACTION_COUNT)return invoke_action(c,act);
            if(roster_click(c,layout,x,y)||stock_click(c,x,y))return true;}
        return false;
    }
    if(y<c.config->header_height)return false;
    if(!right&&c.command_mode!=HUD_ACTION_COUNT){
        const auto mode=c.command_mode==HUD_ATTACK?OrderMode::attack:c.command_mode==HUD_HAUL?OrderMode::haul:
            c.command_mode==HUD_GATHER?OrderMode::gather:c.command_mode==HUD_CONSTRUCT?OrderMode::construct:OrderMode::move;
        const bool ok=issue_move(c,x,y,mode,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);if(ok)c.command_mode=HUD_ACTION_COUNT;return ok;
    }
    if (right){
        if(c.build_definition!=UINT32_MAX||c.command_mode!=HUD_ACTION_COUNT){
            c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;status(c,"Target mode cancelled.");return true;
        }
        c.command_mode=HUD_ACTION_COUNT;
        if(c.placing){status(c,"Found your headquarters first: use the suggested site or left click a clear footprint.");return false;}
        return issue_move(c,x,y,OrderMode::context,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);
    }
    if (c.placing||c.build_definition!=UINT32_MAX) {
        float gx{},gz{};if(!ground(c,x,y,&gx,&gz))return false;
        const auto player=c.config->local_player,definition=c.placing?c.players[player].start->building:c.build_definition;
        const auto choice=snap_placement(c,definition,gx,gz,c.placing);
        if(choice.status!=PLACEMENT_OK){status(c,placement_label(choice.status));return false;}
        return c.placing?place(c,player,choice.x,choice.z):place_site(c,definition,choice.x,choice.z);
    }
    return false;
}
// Smoke only: verify the actual ECS rig sample and audio dispatch in the
// same fixed tick. Independent check reads authored phases, not the pose helper.
bool smoke_audio_contact_timing(Client &c,const ClientAudioStats &before){
    const auto now=client_audio_stats(c.audio);
    uint64_t extracts{},pickups{},drops{},steps{},contacts{};
    bool valid=true;const auto tick=logistics_tick_id(c.logistics);
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &actor,const scene::Transform &pos){
        if(!valid||actor.hp<=0||!surveyed(c,pos.translation.x,pos.translation.z))return;
        uint32_t feet{};if(actor_visual_footfalls(c.world,c.actor_visual_ids,e,&feet))steps+=feet;
        LogisticsTask task{};
        if(!logistics_task(c.logistics,e,&task)||task.commit.tick!=tick||!task.commit.amount)return;
        if(actor.definition>=c.assets.actor_count){valid=false;return;}
        const auto &skin=c.assets.skins[actor.definition];
        uint32_t clip=skin.handle_clip;double contact=skin.pickup_contact*skin.handle_clip_seconds;
        if(task.commit.kind==LOGISTICS_COMMIT_EXTRACT){
            ++extracts;
            if(task.deposit_index>=c.economy.deposit_count){valid=false;return;}
            const auto tool=c.economy.deposits[task.deposit_index].required_tool;
            for(uint32_t i=0;i<skin.equipment_count;++i)if(skin.equipment[i].resource==tool){
                const auto &eq=skin.equipment[i];clip=eq.work_clip;contact=eq.work_contact*eq.work_clip_seconds;break;
            }
        }else if(task.commit.kind==LOGISTICS_COMMIT_PICKUP)++pickups;
        else if(task.commit.kind==LOGISTICS_COMMIT_DROP){++drops;contact=skin.drop_contact*skin.handle_clip_seconds;}
        else{valid=false;return;}
        const auto *player=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.world.ecs,e,c.actor_visual_ids.animation));
        if(!player||!player->ready||player->clip!=clip||fabs(player->time-contact)>1e-5){
            fprintf(stderr,"Contact timing: clip %u expected %u, time %.6f expected %.6f\n",player?player->clip:UINT32_MAX,clip,player?player->time:-1.,contact);
            valid=false;return;
        }
        ++contacts;
    });
    if(!valid||now.extractions-before.extractions!=extracts||now.pickups-before.pickups!=pickups||
       now.drops-before.drops!=drops||now.footsteps-before.footsteps!=steps)return false;
    c.smoke_audio_contacts+=contacts;c.smoke_audio_footfalls+=steps;return true;
}
bool fixed(void *opaque, const loop::LoopTick *step) {
    auto &c = *static_cast<Client *>(opaque);
    if(!environment_tick(c.environment,step->step_ns)||!apply_environment(c)){
        status(c,"World time or weather update failed.");c.failed=true;return false;
    }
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
    if(!fog_update(c.fog,c.world,current_sight(c))){status(c,"Fog visibility update failed.");c.failed=true;return false;}
    const auto before=c.smoke?client_audio_stats(c.audio):ClientAudioStats{};
    const auto audible=[](void *ctx,float x,float z){return surveyed(*static_cast<Client *>(ctx),x,z);};
    if(!client_audio_tick(c.audio,step->step_ns,audible,&c,false)){
        status(c,"Audio events update failed.");c.failed=true;return false;
    }
    if(!combat_tick(c.combat,step->step_ns,combat_visible,&c)){status(c,"Combat update failed.");c.failed=true;return false;}
    // Present the committed action before a subsequent queued command can replace its task.
    if(!actor_visual_update(c.world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.logistics),double(step->step_ns)*1e-9,c.logistics,&c.economy,c.construction,c.pending_sites,c.pending_count,c.combat)){
        status(c,"Actor animation/equipment update failed.");c.failed=true;return false;
    }
    if(!client_audio_footfalls(c.audio,[](void *ctx,ecs::EcsEntity e,uint32_t *count){
        auto &client=*static_cast<Client *>(ctx);
        return actor_visual_footfalls(client.world,client.actor_visual_ids,e,count);
    },&c,audible,&c)){
        status(c,"Footfall audio update failed.");c.failed=true;return false;
    }
    if(c.smoke&&!smoke_audio_contact_timing(c,before)){status(c,"Audio/rig contact timing mismatch.");c.failed=true;return false;}
    if(!orders_tick(c.orders,step->step_ns,combat_visible,&c)){status(c,"Order queue update failed.");c.failed=true;return false;}
    selection_prune(c.selection,selectable,&c);
    c.visual_seconds+=double(step->step_ns)*1e-9;
    if(c.target_valid){c.target_age+=float(double(step->step_ns)*1e-9);if(c.target_age>=c.config->order_marker_seconds)c.target_valid=false;}
    return true;
}
void input_event(Client &c,const SDL_Event &event){
    if(event.type==SDL_EVENT_WINDOW_MOUSE_LEAVE){c.mx=c.my=-1;SDL_ShowCursor();}
    else if(event.type==SDL_EVENT_WINDOW_MOUSE_ENTER){SDL_GetMouseState(&c.mx,&c.my);SDL_HideCursor();}
    else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        c.dragging = false;c.minimap_drag=false;
        c.view_valid = false;
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        c.mx = event.motion.x;
        c.my = event.motion.y;
        if(c.minimap_drag){float gx{},gz{};minimap_world(c,minimap(c),c.mx,c.my,&gx,&gz);pan_to(c,gx,gz);}
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        float delta = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        if(!inventory_scroll(c,c.mx,c.my,delta)){
            const bool field=c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height;
            float ax{},az{},bx{},bz{};const bool anchor=field&&ground(c,c.mx,c.my,&ax,&az);
            c.height=clamp(c.height*expf(-c.config->zoom_step*delta),c.config->min_height,c.config->max_height);
            if(c.view_valid)c.view_valid=camera_view(c);
            if(anchor&&ground(c,c.mx,c.my,&bx,&bz))pan_to(c,c.cx+ax-bx,c.cz+az-bz);
        }
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        c.mx = event.button.x;
        c.my = event.button.y;
        if (event.button.button == SDL_BUTTON_LEFT) {
            if(hud_contains(minimap(c),c.mx,c.my)){c.minimap_drag=true;view_input(c,c.mx,c.my,false);}
            else if(group_bar_visible(c)&&[&](){const auto g=hud_group_hit(hud_layout(float(c.w),float(c.h),*c.config),c.mx,c.my);return g!=UINT32_MAX&&c.selection.group_sizes[g];}())view_input(c,c.mx,c.my,false);
            else if(c.choice_mode!=HUD_ACTION_COUNT&&hud_contains(choice_panel(c,hud_layout(float(c.w),float(c.h),*c.config)),c.mx,c.my))view_input(c,c.mx,c.my,false);
            else if (c.placing || c.build_definition!=UINT32_MAX || c.command_mode!=HUD_ACTION_COUNT || c.my<c.config->header_height || c.my>=c.h-c.config->hud_height || hud_contains(minimap(c),c.mx,c.my))
                view_input(c, c.mx, c.my, false);
            else if (c.view_valid && c.my >= c.config->header_height &&
                     c.my < c.h - c.config->hud_height) {
                c.dragging = true;
                c.press_x = c.mx;
                c.press_y = c.my;
            }
        } else if (event.button.button == SDL_BUTTON_RIGHT)
            view_input(c, c.mx, c.my, true);
    } else if(event.type==SDL_EVENT_MOUSE_BUTTON_UP&&event.button.button==SDL_BUTTON_LEFT&&c.minimap_drag){
        c.minimap_drag=false;
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT &&
               c.dragging) {
        c.dragging = false;
        bool add = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        if (hypotf(event.button.x - c.press_x, event.button.y - c.press_y) > c.config->drag_threshold)
            select_box(c, event.button.x, event.button.y, add);
        else if(event.button.y>=c.config->header_height&&event.button.y<c.h-c.config->hud_height){
            double actor_depth=INFINITY,building_depth=INFINITY,deposit_depth=INFINITY;
            const auto unit=pick(c,event.button.x,event.button.y,&actor_depth);
            const auto b=pick_building(c,event.button.x,event.button.y,&building_depth);
            const auto source=pick_deposit(c,event.button.x,event.button.y,&deposit_depth);
            // Real ray hits take precedence over a unit merely within the
            // selection tolerance. Preserve nearest visible surface order.
            if(!add&&source!=UINT32_MAX&&deposit_depth<actor_depth&&deposit_depth<=building_depth)choose_deposit(c,source);
            else if(!add&&b.generation&&building_depth<actor_depth)choose_building(c,b);
            else if(unit.generation&&(event.button.clicks>=2||(SDL_GetModState()&SDL_KMOD_CTRL)))select_type(c,unit,add);
            else if(add&&contains(c,unit))selection_remove(c.selection,unit);
            else select_one(c,unit,add);
        }
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        auto key = event.key.scancode;
        if(key==c.snap_toggle_key&&(c.placing||c.build_definition!=UINT32_MAX)){
            c.snap_enabled=!c.snap_enabled;
            status(c,c.snap_enabled?"Grid placement enabled.":"Free placement enabled; obstacles and foundation checks still apply.");
        }else if(key==SDL_SCANCODE_ESCAPE){
            if(c.choice_mode!=HUD_ACTION_COUNT){c.choice_mode=HUD_ACTION_COUNT;}
            else if(c.build_definition!=UINT32_MAX||c.command_mode!=HUD_ACTION_COUNT){
                c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;status(c,"Target mode cancelled.");
            }else{selection_clear(c.selection);c.selected_building={};c.selected_deposit=UINT32_MAX;}
            c.dragging=false;c.minimap_drag=false;
        }else if(key==c.keys[5]){
            focus_selection(c);
        }else{
            uint32_t group=UINT32_MAX;
            for(uint32_t i=0;i<c.config->group_count;++i)if(key==c.group_keys[i]){group=i;break;}
            if(group!=UINT32_MAX)group_command(c,group,(event.key.mod&SDL_KMOD_CTRL)!=0,(event.key.mod&SDL_KMOD_SHIFT)!=0);
            else {const auto act=key_action(c,key);if(act!=HUD_ACTION_COUNT)invoke_action(c,act);}
        }
    }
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
        input_event(c,event);
    }
    if(c.smoke)return true;
    const bool *keys = SDL_GetKeyboardState(nullptr);
    if(SDL_GetWindowFlags(c.window.handle)&SDL_WINDOW_INPUT_FOCUS){
        float dx=float(int(keys[c.keys[1]])-int(keys[c.keys[0]])),dz=float(int(keys[c.keys[3]])-int(keys[c.keys[2]]));
        const float edge=c.config->edge_pan_pixels;
        if(edge>0&&c.mx>=0&&c.my>=0&&!c.minimap_drag&&!c.dragging&&(SDL_GetWindowFlags(c.window.handle)&SDL_WINDOW_MOUSE_FOCUS)){
            if(c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height){
                if(c.mx<edge)dx=-1;else if(c.mx>c.w-edge)dx=1;
            }
            if(c.my<edge)dz=-1;else if(c.my>c.h-edge)dz=1;
        }
        const float length=hypotf(dx,dz);
        if(length>0){const float distance=float(frame->delta_ns*1e-9)*c.config->camera_speed/fmaxf(1,length);pan_to(c,c.cx+distance*dx,c.cz+distance*dz);}
    }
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
bool update_minimap_marks(Client &c){
    const size_t bytes=size_t(map_cell_count(c.world.map))*4;
    memset(c.map_marks,0,bytes);
    const auto owner=c.players[c.config->local_player].entity;
    auto mark=[&](ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t,bool building){
        if(!scene::scene_visible(c.world.ecs,e,c.world.scene))return;
        uint32_t cell{};if(!map_world_to_cell(c.world.map,t.translation.x,t.translation.z,&cell))return;
        // A terrain cell displays at most one marker; owned/structure
        // markers take precedence. No unbounded UI quads for crowds.
        auto *pixel=c.map_marks+size_t(cell)*4;const bool friendly=same(side,owner);
        const uint8_t priority=uint8_t(176+unsigned(friendly)*40+unsigned(building)*39);
        if(pixel[3]>priority)return;
        const auto color=owner_color(c,side);
        pixel[0]=uint8_t(lroundf(clamp(color.r,0,1)*255));pixel[1]=uint8_t(lroundf(clamp(color.g,0,1)*255));
        pixel[2]=uint8_t(lroundf(clamp(color.b,0,1)*255));pixel[3]=priority;
    };
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){if(a.hp>0)mark(e,a.owner,t,false);});
    visit_buildings(c,[&](ecs::EcsEntity e,const Building &b,const scene::Transform &t){if(b.hp>0)mark(e,b.owner,t,true);});
    if(!memcmp(c.map_marks,c.map_marks_previous,bytes))return true;
    if(!gfx::texture_update(c.minimap_marks,c.map_marks,bytes,&c.error))return false;
    memcpy(c.map_marks_previous,c.map_marks,bytes);return true;
}
void minimap_viewport(Client &c,ui::UiRect map,ui::UiColor tint){
    const float xs[]{0,float(c.w),float(c.w),0},ys[]{float(c.config->header_height),float(c.config->header_height),float(c.h-c.config->hud_height),float(c.h-c.config->hud_height)};
    ui::UiPoint points[4]{};
    for(uint32_t i=0;i<4;++i){
        float x{},z{};
        if(!ground(c,xs[i],ys[i],&x,&z)){
            r3::Ray3D ray{};if(!r3::camera3d_ray(&ray,c.view,xs[i],ys[i],float(c.w),float(c.h))||ray.direction.y>=0)return;
            const float distance=(c.view.target.y-ray.origin.y)/ray.direction.y;
            x=ray.origin.x+ray.direction.x*distance;z=ray.origin.z+ray.direction.z*distance;
        }
        points[i]={map.x+clamp(x/c.content->map_width+.5f,0,1)*map.width,
                   map.y+clamp(z/c.content->map_depth+.5f,0,1)*map.height};
    }
    for(uint32_t i=0;i<4;++i){
        const auto a=points[i],b=points[(i+1)%4];
        const float dx=b.x-a.x,dy=b.y-a.y;const uint32_t n=uint32_t(fmaxf(1,ceilf(hypotf(dx,dy))));
        for(uint32_t j=0;j<=n;++j){const float u=float(j)/n;ui::ui_fill(c.hud,{a.x+u*dx-0.5f,a.y+u*dy-0.5f,1,1},tint);}
    }
}
// A continuous world-ground projected ring (not detached screen-space dots).
// Project each sample independently over the real terrain/deck.
void selection_ring(Client &c,float x,float z,float radius,ui::UiColor tint,uint32_t samples){
    if(!(radius>0)||!samples)return;
    const float width=c.config->selection_ring_width;
    const ui::UiColor border{.015f,.025f,.015f,.85f};
    r3::ScreenPoint3D previous{};bool prior=false;
    for(uint32_t i=0;i<=samples;++i){
        const float angle=float(i% samples)*6.28318530718f/samples;
        r3::ScreenPoint3D point{};
        const bool ok=project_ground(c,x+cosf(angle)*radius,z+sinf(angle)*radius,&point,.08f);
        if(ok&&prior){
            const ui::UiPoint a{previous.x,previous.y},b{point.x,point.y};
            ui::ui_line(c.hud,a,b,width+2,border);
            ui::ui_line(c.hud,a,b,width,tint);
        }
        prior=ok;previous=point;
    }
}
// Preview only bounded nearby candidates. Each coloured cell means the
// complete chosen building can actually be placed at this cell centre,
// not that one isolated cell of its foundation happens to be empty.
void placement_grid(Client &c,uint32_t definition,float x,float z,bool initial,const ClientPalette &p){
    uint32_t center{};if(!map_world_to_cell(c.world.map,x,z,&center))return;
    const auto columns=map_columns(c.world.map),rows=map_rows(c.world.map);
    const float cell=map_cell_size(c.world.map),half=cell*.5f;
    const int64_t cx=center%columns,cz=center/columns;
    // At most 441 candidates/13230 UI vertices, even on a finer nav grid.
    // The limit concerns only the preview, never simulation placement.
    constexpr int64_t max_grid_ring=10;
    const int64_t ring=int64_t(fmin(double(max_grid_ring),ceil(double(c.config->placement_grid_radius)/cell)));
    const float radius=c.config->placement_grid_radius;
    for(int64_t dz=-ring;dz<=ring;++dz)for(int64_t dx=-ring;dx<=ring;++dx){
        const auto ix=cx+dx,iz=cz+dz;
        if(ix<0||iz<0||ix>=columns||iz>=rows)continue;
        float px{},pz{};
        if(!map_cell_center(c.world.map,uint32_t(ix)+uint32_t(iz)*columns,&px,&pz)||hypotf(px-x,pz-z)>radius||
           !surveyed(c,px,pz))continue;
        const auto state=placement_preview(c,definition,px,pz,initial);
        const auto tint=state==PLACEMENT_OK?color(p.ui_valid):color(p.ui_warning);
        const float xs[]{px-half,px+half,px+half,px-half},zs[]{pz-half,pz-half,pz+half,pz+half};
        ui::UiPoint points[4]{};bool ok=true;
        for(unsigned j=0;j<4;++j){
            r3::ScreenPoint3D at{};
            if(!project_ground(c,xs[j],zs[j],&at,.075f)){ok=false;break;}
            points[j]={at.x,at.y};
        }
        if(!ok)continue;
        auto fill=tint;fill.a=state==PLACEMENT_OK?.24f:.09f;auto edge=tint;edge.a=state==PLACEMENT_OK?.82f:.36f;
        ui::ui_quad(c.hud,points,fill);
        for(unsigned j=0;j<4;++j)ui::ui_line(c.hud,points[j],points[(j+1)%4],1.2f,edge);
    }
}
bool hud(Client &c) {
    const auto &p = c.config->colors;
    if (!update_minimap_marks(c)||ui::ui_begin(c.hud, {0, 0, float(c.w), float(c.h)}, {}) != ui::UI_OK)
        return false;
    const auto panel = color(p.ui_panel, .98f), accent = color(p.ui_accent), ink = color(p.ui_text),
               muted = color(p.ui_muted), friendly = color(c.config->players[c.config->local_player].tint),
               enemy = color(p.ui_warning);
    auto *stock=logistics_inventory(c.logistics);
    if(c.selected_deposit!=UINT32_MAX&&!deposit_available(c,c.selected_deposit))c.selected_deposit=UINT32_MAX;
    // Inspect only the actual object under the cursor. Dense harvestable forests
    // must not turn into a wall of floating resource labels.
    const uint32_t hovered_deposit=c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height?
        pick_deposit(c,c.mx,c.my):UINT32_MAX;
    c.cursor_role=CURSOR_DEFAULT;
    if(c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height){
        if(c.command_mode==HUD_HAUL)c.cursor_role=CURSOR_HAUL;
        else if(c.command_mode==HUD_MOVE||c.selection.count)c.cursor_role=CURSOR_MOVE;
        else if(hovered_deposit!=UINT32_MAX)c.cursor_role=CURSOR_INSPECT;
        if(c.selection.count&&hovered_deposit!=UINT32_MAX&&(c.command_mode==HUD_ACTION_COUNT||c.command_mode==HUD_GATHER)){
            const auto &d=c.economy.deposits[hovered_deposit];
            bool equipped=false;
            for(uint32_t i=0;i<c.selection.count;++i){
                if(eligible_order(actor_command_facts(c,c.selection.entries[i]),ORDER_GATHER,d.required_tool)){equipped=true;break;}
            }
            c.cursor_role=equipped?CURSOR_GATHER:CURSOR_INVALID;
            if(equipped&&d.required_tool<c.content->resource_count){
                const auto &art=c.config->cursor_art;
                for(uint32_t i=0;i<art.tool_count;++i)
                    if(!strcmp(art.tools[i].key,c.content->resources[d.required_tool].id))c.cursor_role=CursorRole(art.tools[i].tile);
            }
        }
        double enemy_depth=INFINITY,building_depth=INFINITY,source_depth=INFINITY;
        const auto target=pick_building(c,c.mx,c.my,&building_depth);const auto *b=owned_building(c,target);
        const auto hostile=pick(c,c.mx,c.my,&enemy_depth,true);
        if(hovered_deposit!=UINT32_MAX)pick_deposit(c,c.mx,c.my,&source_depth);
        if(b&&c.selection.count&&c.command_mode==HUD_ACTION_COUNT)c.cursor_role=b->finished?CURSOR_MOVE:CURSOR_CONSTRUCT;
        if(c.command_mode==HUD_GATHER&&hovered_deposit==UINT32_MAX)c.cursor_role=CURSOR_INVALID;
        if(c.command_mode==HUD_CONSTRUCT)c.cursor_role=b&&!b->finished?CURSOR_CONSTRUCT:CURSOR_INVALID;
        if(c.command_mode==HUD_ATTACK)c.cursor_role=hostile.generation&&action_enabled(c,HUD_ATTACK)?CURSOR_ATTACK:CURSOR_INVALID;
        else if(c.command_mode==HUD_ACTION_COUNT&&c.selection.count&&hostile.generation&&enemy_depth<building_depth&&enemy_depth<source_depth)
            c.cursor_role=action_enabled(c,HUD_ATTACK)?CURSOR_ATTACK:CURSOR_INVALID;
    }
    if(hovered_deposit!=UINT32_MAX){
        const auto &d=c.economy.deposits[hovered_deposit];uint64_t left{};
        if(inventory_deposit_remaining(stock,logistics_deposit_entity(c.logistics,hovered_deposit),&left)){
            char label[144]{};
            snprintf(label,sizeof(label),"%s: %llu",c.content->resources[d.resource].name,(unsigned long long)left);
            text(c,fminf(c.mx+12,float(c.w)-180),fmaxf(c.my-24,c.config->header_height),label,accent,.8f);
        }
    }
    // Selection indicators are derived from actual actor ECS positions/HP and
    // mesh height, not from separately simulated proxies.
    constexpr uint32_t ring_samples=32;
    constexpr uint32_t ring_budget=hud_vertex_budget/3/(12*(ring_samples+8));
    uint32_t rings=0;
    for (uint32_t i = 0; i < c.selection.count&&rings<ring_budget; ++i) {
        auto e = c.selection.entries[i];
        const auto *a = actor(c, e);
        const auto *t = local(c, e);
        if (!a || !t)continue;
        r3::ScreenPoint3D center{};
        if(!project(c,actor_center(c,*a,*t),&center)||
           !hud_world_marker_visible(center.x,center.y,float(c.w),float(c.h),c.config->header_height,c.config->hud_height,48.f))continue;
        ++rings;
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
        // Warcraft-style continuous green ring at foot level.
        const float radius=c.content->actors[a->definition].radius+c.config->selection_ring_padding;
        selection_ring(c,t->translation.x,t->translation.z,radius,color(p.ui_valid),ring_samples);
    }
    if(c.selected_deposit<c.economy.deposit_count){
        const auto &d=c.economy.deposits[c.selected_deposit];
        float radius=c.config->selection_ring_padding;
        if(d.object_index<c.content->object_count){
            const auto &o=c.content->objects[d.object_index];
            radius+=fmaxf(o.width,o.depth)*.5f;
        }
        if(radius<=c.config->selection_ring_padding&&c.deposit_bounds_valid[c.selected_deposit]){
            const auto &bounds=c.deposit_bounds[c.selected_deposit];
            radius=fmaxf(bounds.max[0]-bounds.min[0],bounds.max[2]-bounds.min[2])*.5f+c.config->selection_ring_padding;
        }
        selection_ring(c,d.x,d.z,radius,accent,ring_samples);
    }
    if(c.target_valid){
        const float u=clamp(c.target_age/c.config->order_marker_seconds,0,1);
        const float radius=map_cell_size(c.world.map)*(.25f+.45f*u);
        constexpr uint32_t segments=24;
        const auto tint=color(c.target_hostile?p.ui_warning:p.ui_valid,1-u);
        for(uint32_t i=0;i<segments;++i){
            const float angle=float(i)*6.28318530718f/segments;r3::ScreenPoint3D point{};
            if(project_ground(c,c.target_x+cosf(angle)*radius,c.target_z+sinf(angle)*radius,&point,.07f))
                ui::ui_fill(c.hud,{point.x-1.6f,point.y-1.6f,3.2f,3.2f},tint);
        }
    }
    if(c.placing||c.build_definition!=UINT32_MAX){
        const auto *start=c.players[c.config->local_player].start;
        const uint32_t definition=c.placing?start->building:c.build_definition;
        const auto &def=c.content->buildings[definition];
        auto outline=[&](float x,float z,ui::UiColor tint){
            const float dx=def.width*.5f,dz=def.depth*.5f;
            const float xs[]{x-dx,x+dx,x+dx,x-dx},zs[]{z-dz,z-dz,z+dz,z+dz};
            r3::ScreenPoint3D points[4]{};bool all=true;
            for(unsigned i=0;i<4;++i){all&=project_ground(c,xs[i],zs[i],points+i,.08f);marker(c,xs[i],zs[i],tint);}
            if(all){
                ui::UiPoint quad[4]{};
                for(unsigned i=0;i<4;++i)quad[i]={points[i].x,points[i].y};
                auto fill=tint;fill.a=.20f;
                ui::ui_quad(c.hud,quad,fill);
                for(unsigned i=0;i<4;++i)ui::ui_line(c.hud,quad[i],quad[(i+1)%4],3,tint);
            }
        };
        if(c.placing){
            const auto checked=placement_preview(c,definition,start->x,start->z,true);
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(start->x,start->z,tint);
            r3::ScreenPoint3D pt{};
            if(project_ground(c,start->x,start->z,&pt)){
                char label[144];snprintf(label,sizeof(label),"SUGGESTED HQ [%s]",c.config->input[7]);
                const ui::UiRect suggested{pt.x-8,pt.y-30,ui::ui_measure_text(c.font.font,label,strlen(label)).x*.71f+16,25};
                const ui::UiRect cursor_label{clamp(c.mx+12,0,float(c.w)-280),
                    clamp(c.my-30,float(c.config->header_height),float(c.h-c.config->hud_height)-27),272,25};
                const bool cursor_in_field=c.my>c.config->header_height&&c.my<c.h-c.config->hud_height;
                const bool overlaps=cursor_in_field&&suggested.x<cursor_label.x+cursor_label.width&&
                    cursor_label.x<suggested.x+suggested.width&&suggested.y<cursor_label.y+cursor_label.height&&
                    cursor_label.y<suggested.y+suggested.height;
                // When aiming at the suggested site its real cursor status
                // takes priority; two overlapping labels are unreadable.
                if(!overlaps){tile(c,suggested,panel,tint);text(c,pt.x,pt.y-27,label,tint,.71f);}
            }
        }
        float x{},z{};
        if(c.my>c.config->header_height&&c.my<c.h-c.config->hud_height&&ground(c,c.mx,c.my,&x,&z)){
            ui::ui_push_clip(c.hud,{0,float(c.config->header_height),float(c.w),float(c.h-c.config->header_height-c.config->hud_height)});
            placement_grid(c,definition,x,z,c.placing,p);
            ui::ui_pop_clip(c.hud);
            const auto picked=snap_placement(c,definition,x,z,c.placing);
            const auto checked=picked.status;
            c.cursor_role=checked==PLACEMENT_OK?CURSOR_CONSTRUCT:CURSOR_INVALID;
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(picked.x,picked.z,tint);
            const float label_x=clamp(c.mx+12,0,float(c.w)-280);
            const float label_y=clamp(c.my-30,float(c.config->header_height),float(c.h-c.config->hud_height)-27);
            tile(c,{label_x,label_y,272,25},panel,tint);
            char label[144]{};
            const float distance=hypotf(picked.x-x,picked.z-z);
            if(checked==PLACEMENT_OK&&c.snap_enabled&&distance>.1f)snprintf(label,sizeof(label),"GRID: AVAILABLE %.1fm [%s]",distance,c.config->snap_toggle_input);
            else if(checked==PLACEMENT_OK)snprintf(label,sizeof(label),"%s: AVAILABLE [%s]",c.snap_enabled?"GRID":"FREE",c.config->snap_toggle_input);
            else snprintf(label,sizeof(label),"%s",placement_label(checked));
            text(c,label_x+6,label_y+2,label,tint,.74f);
        }
    }
    if (c.dragging) {
        ui::UiRect box{fminf(c.press_x, c.mx), fminf(c.press_y, c.my), fabsf(c.mx - c.press_x),
                       fabsf(c.my - c.press_y)};
        if (box.width > 1 && box.height > 1)
            tile(c, box, color(p.ui_accent, .12f), accent);
    }
    const auto capabilities=command_capabilities(c);
    const auto layout=command_layout(c,capabilities);
    const auto &art=c.config->hud_art;
    const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    const auto *map_texture=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.minimap,c.assets.texture_type));
    if(!atlas||!map_texture)return false;
    const ui::UiTexture tex=atlas->id;const ui::UiColor white{1,1,1,1};
    char line[320]{},hover[180]{};
    auto icon=[&](uint32_t tile,ui::UiRect rect,ui::UiColor tint=ui::UiColor{1,1,1,1}){
        hud_sprite(c.hud,tex,art,tile,rect,tint);
    };
    auto resource_icon=[&](uint32_t r){return hud_icon(art.resource_icons,art.resource_count,c.content->resources[r].id,art.fallback);};
    auto actor_icon=[&](uint32_t a){return hud_icon(art.actor_icons,art.actor_count,c.content->actors[a].id,art.fallback);};
    auto building_icon=[&](uint32_t b){return hud_icon(art.building_icons,art.building_count,c.content->buildings[b].id,art.fallback);};
    auto clipped_text=[&](ui::UiRect r,const char *s,ui::UiColor tint,float scale){
        if(r.width<=0||r.height<=0)return;
        const float measured=ui::ui_measure_text(c.font.font,s,strlen(s)).x;
        if(measured>0)scale=fminf(scale,fmaxf(scale*.78f,(r.width-1)/measured));
        if(ui::ui_push_clip(c.hud,r)){text(c,r.x,r.y,s,tint,scale);ui::ui_pop_clip(c.hud);}
    };
    auto bar=[&](ui::UiRect r,float fraction,ui::UiColor fill){
        ui::ui_fill(c.hud,r,{.04f,.04f,.04f,1});
        ui::ui_fill(c.hud,{r.x+1,r.y+1,fmaxf(0,(r.width-2)*clamp(fraction,0,1)),r.height-2},fill);
        ui::ui_border(c.hud,r,1,accent);
    };
    auto item=[&](uint32_t r,ui::UiRect box,uint64_t count,uint64_t required,bool cost){
        icon(resource_icon(r),box);
        if(cost)snprintf(line,sizeof(line),"%llu/%llu",(unsigned long long)count,(unsigned long long)required);
        else snprintf(line,sizeof(line),"%llu",(unsigned long long)count);
        ui::ui_fill(c.hud,{box.x+1,box.y+box.height-13,box.width-2,12},{.02f,.02f,.02f,.9f});
        clipped_text({box.x+2,box.y+box.height-15,box.width-3,15},line,cost&&count<required?enemy:ink,.54f);
        if(hud_contains(box,c.mx,c.my))
            snprintf(hover,sizeof(hover),"%s | %llu units | %.1f kg",c.content->resources[r].name,
                     (unsigned long long)count,double(count)*c.content->resources[r].unit_mass);
    };
    // Top bar: actual HQ stock, no fictional money or unsupported upkeep stat.
    hud_frame(c.hud,tex,art,layout.top);
    const float top_h=layout.top.height,ico=top_h-18;
    const float title_w=fminf(240,float(c.w)*.25f),pop_w=154;
    const float title_end=layout.global_build.width>0?layout.global_build.x-4:title_w;
    clipped_text({12,8,title_end-12,top_h-12},c.config->scenario_title,accent,.91f);
    if(layout.global_build.width>0){
        const auto box=layout.global_build;icon(art.actions[HUD_BUILD],box);
        if(hud_contains(box,c.mx,c.my)||c.choice_mode==HUD_BUILD||c.build_definition!=UINT32_MAX)ui::ui_border(c.hud,box,2,accent);
        const auto *key=action_key(c,HUD_BUILD);
        ui::ui_fill(c.hud,{box.x+2,box.y+2,15,12},{.015f,.015f,.015f,.83f});
        clipped_text({box.x+4,box.y+1,13,14},key,accent,.50f);
    }
    const auto headquarters=c.players[c.config->local_player].headquarters;
    const float resource_w=float(c.w)-title_w-pop_w-12;
    const float stride=c.content->resource_count?resource_w/c.content->resource_count:0;
    for(uint32_t r=0;r<c.content->resource_count;++r){
        const float px=title_w+stride*r;
        if(stride<18)break;
        const float size=fminf(ico,stride*.48f);
        const ui::UiRect box{px,9,size,size};icon(resource_icon(r),box);
        uint64_t qty{};
        if(inventory_quantity(stock,headquarters,r,&qty))snprintf(line,sizeof(line),"%llu",(unsigned long long)qty);
        else snprintf(line,sizeof(line),"-");
        clipped_text({px+size+4,10,stride-size-6,top_h-14},line,ink,.72f);
        if(hud_contains({px,0,stride,top_h},c.mx,c.my))snprintf(hover,sizeof(hover),"%s in headquarters: %s",c.content->resources[r].name,line);
    }
    uint32_t people=0;
    visit_actors(c,[&](ecs::EcsEntity,const Actor &a,const scene::Transform &){if(same(a.owner,c.players[c.config->local_player].entity)&&a.hp>0)++people;});
    icon(art.population,{float(c.w)-pop_w+5,9,ico,ico});
    snprintf(line,sizeof(line),"%u people",people);
    clipped_text({float(c.w)-pop_w+ico+9,10,pop_w-ico-14,top_h-14},line,ink,.74f);
    // Three textured sections leave the game field open, with Warcraft-like
    // minimap, portrait/info, and a compact action bar / icon grid.
    // One coherent stone/metal console with relief dividers, not four
    // individual repeated window boxes. Match the reference RTS layout.
    const float lower_y=layout.map_frame.y,lower_h=layout.map_frame.height;
    hud_frame(c.hud,tex,art,{0,lower_y,float(c.w),lower_h});
    hud_divider(c.hud,tex,art,layout.details_frame.x,lower_y,lower_h);
    hud_divider(c.hud,tex,art,layout.inventory_frame.x,lower_y,lower_h);
    hud_divider(c.hud,tex,art,layout.commands_frame.x,lower_y,lower_h);
    const auto map=layout.map;
    ui::ui_image(c.hud,map,{0,0,1,1},map_texture->id,white);
    ui::ui_image(c.hud,map,{0,0,1,1},c.fog_texture.id,{0,0,0,1});
    ui::ui_image(c.hud,map,{0,0,1,1},c.minimap_marks.id,white);
    minimap_viewport(c,map,accent);
    ui::ui_border(c.hud,map,2,accent);
    const auto *chosen=c.selection.count?actor(c,c.selection.entries[0]):nullptr;
    const auto *building=owned_building(c,c.selected_building);
    const auto *source=c.selected_deposit<c.economy.deposit_count?c.economy.deposits+c.selected_deposit:nullptr;
    uint32_t portrait=art.fallback;float hp=0,max_hp=0;
    const char *heading="SETTLEMENT";
    if(c.placing){const uint32_t d=c.players[c.config->local_player].start->building;portrait=building_icon(d);heading="FOUND YOUR SETTLEMENT";}
    else if(c.build_definition<c.content->building_count){portrait=building_icon(c.build_definition);heading=c.content->buildings[c.build_definition].name;}
    else if(chosen){portrait=actor_icon(chosen->definition);heading=c.content->actors[chosen->definition].name;hp=chosen->hp;max_hp=c.content->actors[chosen->definition].hp;}
    else if(source){portrait=resource_icon(source->resource);heading=c.content->resources[source->resource].name;}
    else if(building){portrait=building_icon(building->definition);heading=c.content->buildings[building->definition].name;hp=building->hp;max_hp=c.content->buildings[building->definition].hp;}
    icon(portrait,layout.portrait);
    if(const auto live=client_portrait_texture(&c.portrait,portrait_subject(c))){
        const auto box=layout.portrait;
        ui::ui_image(c.hud,{box.x+4,box.y+4,box.width-8,box.height-8},{0,1,1,-1},live,white);
    }
    if(max_hp>0){
        const ui::UiRect health{layout.portrait.x+3,layout.portrait.y+layout.portrait.height-19,layout.portrait.width-6,15};
        bar(health,hp/max_hp,color(p.ui_valid));
        snprintf(line,sizeof(line),"%.0f / %.0f",hp,max_hp);
        clipped_text({health.x+3,health.y-1,health.width-6,17},line,ink,.59f);
    }
    const auto d=layout.details;
    if(c.selection.count<=1)clipped_text({d.x,d.y,d.width,24},heading,accent,.94f);
    auto detail=[&](float offset,const char *s,ui::UiColor tint=ui::UiColor{.86f,.86f,.82f,1},float scale=.72f){
        clipped_text({d.x,d.y+offset,d.width,22},s,tint,scale);
    };
    const ResourceAmount *costs=nullptr;uint32_t cost_count=0;ecs::EcsEntity cost_stock{};
    if(c.placing){
        detail(29,"Click Found or choose green ground.",color(p.ui_valid),.76f);
        snprintf(line,sizeof(line),"[%s] Found  |  [%s] Center",c.config->input[7],c.config->input[4]);
        detail(55,line,ink);
        snprintf(line,sizeof(line),"[%s] %s / free placement",c.config->snap_toggle_input,c.snap_enabled?"Grid":"Free");
        detail(83,line,muted);
    }else if(c.build_definition<c.economy.building_count){
        const auto &def=c.economy.buildings[c.build_definition];
        snprintf(line,sizeof(line),"Place a green site | %.1fs worker labor",double(def.construction_ns)*1e-9);detail(26,line,ink);
        snprintf(line,sizeof(line),"[%s] %s mode | right-click cancel",c.config->snap_toggle_input,c.snap_enabled?"Grid":"Free");
        detail(46,line,muted,.66f);costs=def.construction_inputs;cost_count=def.construction_input_count;cost_stock=headquarters;
    }else if(chosen&&c.selection.count>1){
        snprintf(line,sizeof(line),"%u units selected",c.selection.count);
        clipped_text({d.x,d.y,d.width,25},line,accent,.91f);
        const uint32_t offset=roster_offset(c,layout),cap=hud_roster_capacity(layout);
        for(uint32_t i=0;i<cap&&i+offset<c.selection.count;++i){
            const auto e=c.selection.entries[i+offset];const auto *a=actor(c,e);if(!a)continue;
            const auto box=hud_roster_cell(layout,i);icon(actor_icon(a->definition),box);
            bar({box.x+2,box.y+box.height-6,box.width-4,5},a->hp/c.content->actors[a->definition].hp,color(p.ui_valid));
            if(i+offset==0)ui::ui_border(c.hud,box,2,accent);
            if(hud_contains(box,c.mx,c.my))snprintf(hover,sizeof(hover),"%s | HP %.0f | Click: focus, Shift: remove",c.content->actors[a->definition].name,a->hp);
        }
    }else if(chosen){
        InventoryTotals totals{};LogisticsTask task{};
        if(inventory_totals(stock,c.selection.entries[0],&totals)){
            const char *tool=totals.equipped<c.content->resource_count?c.content->resources[totals.equipped].name:"Unarmed";
            snprintf(line,sizeof(line),"%u selected  |  %.1f m/s  |  %s",c.selection.count,c.content->actors[chosen->definition].speed,tool);detail(25,line,ink);
            const auto worker=c.selection.entries[0];
            const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,worker,c.world.movement));
            const char *phase=move&&move->route.generation?(move->state==MOVE_BLOCKED?"Waiting for path":"Moving"):"Idle";
            const char *subject=nullptr;float progress=-1;
            if(logistics_task(c.logistics,worker,&task)){
                switch(task.phase){
                case LOGISTICS_TO_SOURCE:phase="To warehouse";break;case LOGISTICS_LOADING:phase="Loading";break;
                case LOGISTICS_TO_DEPOSIT:phase="To resource";break;case LOGISTICS_EXTRACTING:phase="Gathering";break;
                case LOGISTICS_TO_STORAGE:phase="Carrying";break;case LOGISTICS_DELIVERING:phase="Unloading";break;
                case LOGISTICS_COMPLETE:phase="Order complete";break;case LOGISTICS_PAUSED:phase="Paused: retry";break;
                }
                if(task.queued_access)phase="Waiting for access";
                else if(task.release_pending)phase="Clearing access";
                if(task.resource<c.content->resource_count&&task.phase!=LOGISTICS_COMPLETE)subject=c.content->resources[task.resource].name;
                if(task.phase==LOGISTICS_EXTRACTING&&task.deposit_index<c.economy.deposit_count)
                    progress=float(double(task.elapsed_ns)/c.economy.deposits[task.deposit_index].work_ns);
                else if((task.phase==LOGISTICS_LOADING||task.phase==LOGISTICS_DELIVERING)&&c.economy.handling_ns)
                    progress=float(double(task.elapsed_ns)/c.economy.handling_ns);
            }
            for(uint32_t i=0;i<c.pending_count;++i){
                ConstructionTask construction{};
                if(!construction_task(c.construction,c.pending_sites[i],&construction)||!same(construction.worker,worker))continue;
                const auto *b=owned_building(c,c.pending_sites[i]);if(!b)continue;
                phase=construction.phase==CONSTRUCTION_WORKING?"Building":construction.phase==CONSTRUCTION_TO_SITE?"To building":"Construction paused";
                subject=c.content->buildings[b->definition].name;
                if(construction.phase==CONSTRUCTION_WORKING)
                    progress=float(double(construction.elapsed_ns)/c.economy.buildings[b->definition].construction_ns);
                break;
            }
            CombatTask attack{};
            if(combat_task(c.combat,worker,&attack)){
                const auto *victim=actor(c,attack.target);
                if(victim)subject=c.content->actors[victim->definition].name;
                phase=attack.phase==COMBAT_STRIKING?"Attacking":attack.phase==COMBAT_PURSUING?"Pursuing":attack.phase==COMBAT_COMPLETE?"Attack complete":attack.phase==COMBAT_WAITING?"Waiting for attack access":"Attack paused";
                if(attack.phase==COMBAT_STRIKING&&c.content->actors[chosen->definition].attack_period_ns)
                    progress=float(double(attack.elapsed_ns)/c.content->actors[chosen->definition].attack_period_ns);
            }
            OrderView orders{};
            if(orders_view(c.orders,worker,&orders)&&!orders.active){
                if(orders.last==ORDER_WAITING){phase="Queued: waiting";subject=nullptr;}
                else if(orders.last==ORDER_REJECTED){phase="Order unavailable";subject=nullptr;}
                else if(orders.last==ORDER_INTERRUPTED){phase="Order interrupted";subject=nullptr;}
            }
            if(subject)snprintf(line,sizeof(line),"%s: %s",phase,subject);
            else snprintf(line,sizeof(line),"%s  |  %.1f / %.1f kg",phase,totals.mass_kg,totals.capacity.mass_kg);
            detail(49,line,progress>=0?color(p.ui_valid):muted);
            if(progress>=0)bar({d.x,d.y+76,fminf(180,d.width),9},progress,color(p.ui_valid));
            else if(task.kind==LOGISTICS_HAUL&&task.requested){
                snprintf(line,sizeof(line),"%llu / %llu delivered",(unsigned long long)task.delivered,(unsigned long long)task.requested);detail(68,line,accent,.63f);
            }else{
                const auto destination=owned_building(c,c.delivery_target)?c.delivery_target:c.players[c.config->local_player].headquarters;
                const auto *store=owned_building(c,destination);
                if(store){snprintf(line,sizeof(line),"Deliver to: %s",c.content->buildings[store->definition].name);detail(68,line,accent,.64f);}
                else detail(68,"Inventory: click a tool icon to choose.",accent,.64f);
            }
        }
    }else if(source){
        uint64_t remaining{};
        inventory_deposit_remaining(stock,logistics_deposit_entity(c.logistics,c.selected_deposit),&remaining);
        snprintf(line,sizeof(line),"%llu remaining | %.1f kg",(unsigned long long)remaining,double(remaining)*c.content->resources[source->resource].unit_mass);
        detail(28,line,ink);
        const char *tool=source->required_tool<c.content->resource_count?c.content->resources[source->required_tool].name:"Hands";
        snprintf(line,sizeof(line),"Tool: %s | %.2fs / unit",tool,double(source->work_ns)*1e-9);detail(52,line,muted);
        detail(79,"Choose worker, right-click resource to gather.",accent,.64f);
    }else if(building){
        const auto &def=c.economy.buildings[building->definition];
        float progress=0;bool show_progress=false;
        if(!building->finished){
            ConstructionTask t{};construction_task(c.construction,c.selected_building,&t);
            progress=def.construction_ns?float(double(t.elapsed_ns)/def.construction_ns):0;show_progress=true;
            const char *phase=t.phase==CONSTRUCTION_WORKING?"working":t.phase==CONSTRUCTION_TO_SITE?"worker travelling":"waiting for labor/materials";
            snprintf(line,sizeof(line),"Construction %.0f%% | %s",progress*100,phase);
            costs=def.construction_inputs;cost_count=def.construction_input_count;
        }else if(c.recruitment_choice<c.economy.recruitment_count&&c.economy.recruitments[c.recruitment_choice].building==building->definition){
            const auto &r=c.economy.recruitments[c.recruitment_choice];RecruitmentTask t{};
            const bool ordered=recruitment_task(c.recruitment,c.selected_building,&t)&&t.recruitment==c.recruitment_choice;
            progress=ordered?float(double(t.elapsed_ns)/r.duration_ns):0;show_progress=ordered;
            snprintf(line,sizeof(line),"Train %s | %.1fs | %s",c.content->actors[r.actor].name,double(r.duration_ns)*1e-9,
                !ordered?"ready":t.phase==RECRUITMENT_TRAINING?"training":t.phase==RECRUITMENT_WAITING?"waiting":"complete");
            costs=r.inputs;cost_count=r.input_count;
        }else if(c.recipe_choice<c.economy.recipe_count&&c.economy.recipes[c.recipe_choice].building==building->definition){
            const auto &r=c.economy.recipes[c.recipe_choice];RecipeTask t{};
            const bool ordered=logistics_recipe_task(c.logistics,c.selected_building,&t)&&t.recipe==c.recipe_choice;
            progress=ordered?float(double(t.elapsed_ns)/r.duration_ns):0;show_progress=ordered;
            snprintf(line,sizeof(line),"%s | %.1fs | %s",c.content->resources[r.outputs[0].resource].name,double(r.duration_ns)*1e-9,
                !ordered?"recipe ready":t.phase==RECIPE_RUNNING?"processing":t.phase==RECIPE_PAUSED?"paused":"complete");
            costs=r.inputs;cost_count=r.input_count;
        }else snprintf(line,sizeof(line),"Owned warehouse | %s",building->finished?"ready":"unfinished");
        detail(25,line,ink);
        if(show_progress)bar({d.x,d.y+47,fminf(180,d.width),9},progress,color(p.ui_valid));
        cost_stock=c.selected_building;
        if(!cost_count)detail(65,"Click stock icons to choose cargo.",accent,.64f);
    }else{
        detail(30,"Select your people or a building.",ink,.82f);
        detail(58,"Right-click to move, gather or construct.",muted);
        detail(84,"Use the command grid to build and manage production.",muted);
    }
    // Overlay cost icons on a distinct row. Stock is separate and clickable.
    if(costs&&cost_count){
        constexpr float cell=34,gap=5;
        const float y=d.y+fminf(78.f,fmaxf(56.f,layout.status.y-d.y-39.f));
        for(uint32_t i=0;i<cost_count;++i){
            ui::UiRect box{d.x+float(i)*(cell+gap),y,cell,cell};
            if(box.x+box.width>d.x+d.width)break;
            uint64_t have{};inventory_quantity(stock,cost_stock,costs[i].resource,&have);item(costs[i].resource,box,have,costs[i].quantity,true);
        }
    }
    if(group_bar_visible(c))for(uint32_t i=0;i<layout.group_count;++i){
        const auto rect=layout.group_cells[i];const bool filled=c.selection.group_sizes[i]>0;
        if(!filled)continue;
        icon(art.frame[HUD_SLOT],rect,filled?white:ui::UiColor{.55f,.55f,.55f,1});
        snprintf(line,sizeof(line),"%s:%u",c.config->group_input[i],c.selection.group_sizes[i]);
        clipped_text({rect.x+3,rect.y+4,rect.width-6,rect.height-4},line,filled?accent:muted,.65f);
        if(hud_contains(rect,c.mx,c.my))snprintf(hover,sizeof(hover),"Ctrl-click: assign | Click: recall | Double-click: focus");
    }
    const auto container=displayed_stock(c);
    clipped_text({layout.inventory_frame.x+12,layout.inventory_frame.y+8,layout.inventory_frame.width-24,20},
        source?"RESOURCE":owned_building(c,container)?"WAREHOUSE":"INVENTORY",accent,.70f);
    if(container.generation&&c.build_definition==UINT32_MAX&&!c.placing){
        uint32_t slot=0;const uint32_t offset=stock_offset(c,layout,container),cap=stock_capacity(layout);
        // Empty presentation cells make the stock browser readable. They
        // are not fabricated gameplay inventory slots/capacity.
        for(uint32_t i=0;i<cap;++i)icon(art.frame[HUD_SLOT],stock_slot(layout,i),{.63f,.63f,.63f,1});
        for(uint32_t r=0;r<c.content->resource_count;++r){
            uint64_t count{};if(!inventory_quantity(stock,container,r,&count)||!count)continue;
            if(slot++<offset)continue;
            if(slot-offset>cap)break;
            const auto box=stock_slot(layout,slot-offset-1);
            item(r,box,count,0,false);
            if((owned_building(c,container)&&c.haul_resource==r)||c.tool_choice==r)ui::ui_border(c.hud,box,2,accent);
        }
        InventoryTotals totals{};
        if(inventory_totals(stock,container,&totals)){
            snprintf(line,sizeof(line),"%.1f / %.1f kg",totals.mass_kg,totals.capacity.mass_kg);
            clipped_text({layout.inventory.x,layout.inventory_frame.y+layout.inventory_frame.height-31,layout.inventory.width,20},line,ink,.68f);
            if(totals.stacks>cap){
                snprintf(line,sizeof(line),"%u-%u / %u (scroll)",offset+1,offset+cap<totals.stacks?offset+cap:totals.stacks,totals.stacks);
                clipped_text({layout.inventory.x,layout.inventory_frame.y+layout.inventory_frame.height-47,layout.inventory.width,18},line,muted,.55f);
            }
        }
    }else if(source){
        uint64_t remaining{};
        inventory_deposit_remaining(stock,logistics_deposit_entity(c.logistics,c.selected_deposit),&remaining);
        icon(resource_icon(source->resource),{layout.inventory.x,layout.inventory.y,40,40});
        snprintf(line,sizeof(line),"%llu units",(unsigned long long)remaining);
        clipped_text({layout.inventory.x+46,layout.inventory.y+10,layout.inventory.width-46,24},line,ink,.7f);
        clipped_text({layout.inventory.x,layout.inventory.y+48,layout.inventory.width,24},"World resource",muted,.65f);
    }else{
        clipped_text({layout.inventory.x,layout.inventory.y,layout.inventory.width,20},c.placing?"Found your HQ":"Select unit or store",muted,.68f);
    }
    const auto hover_action=hud_hit(layout,c.mx,c.my);
    uint64_t queued=0;
    for(uint32_t i=0;i<c.selection.count;++i){OrderView v{};if(orders_view(c.orders,c.selection.entries[i],&v))queued+=v.pending;}
    const char *heading_commands=c.placing?"SETTLEMENT":c.selection.count>1?"GROUP ORDERS":c.selection.count?"UNIT ORDERS":
        building?"FACILITY":source?"RESOURCE":"INSPECT";
    if(queued)snprintf(line,sizeof(line),"%s | %llu queued",heading_commands,(unsigned long long)queued);
    else snprintf(line,sizeof(line),"%s",heading_commands);
    clipped_text({layout.commands_frame.x+12,layout.commands_frame.y+8,layout.commands_frame.width-24,20},
        hover_action<HUD_ACTION_COUNT?action_name(hover_action):c.command_mode<HUD_ACTION_COUNT?action_name(c.command_mode):line,accent,.70f);
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i){
        const auto act=HudAction(i);const auto box=layout.command_cells[i];
        if(!(box.width>0))continue;
        uint32_t tile_id=art.actions[i];
        if(act==HUD_GATHER&&capabilities.gather_tool<c.content->resource_count)tile_id=resource_icon(capabilities.gather_tool);
        icon(tile_id,box,white);
        if(hover_action==act||c.command_mode==act)ui::ui_border(c.hud,box,2,accent);
        const auto *key=action_key(c,act);
        const float key_width=fminf(box.width-6,ui::ui_measure_text(c.font.font,key,strlen(key)).x*.50f+6);
        ui::ui_fill(c.hud,{box.x+2,box.y+2,key_width,12},{.015f,.015f,.015f,.83f});
        clipped_text({box.x+5,box.y+1,key_width-3,14},key,accent,.50f);
        if(c.selection.count>1&&capabilities.eligible[i]<c.selection.count){
            char count_label[32]{};snprintf(count_label,sizeof(count_label),"%u/%u",capabilities.eligible[i],c.selection.count);
            ui::ui_fill(c.hud,{box.x+2,box.y+box.height-14,box.width-4,12},{.015f,.015f,.015f,.83f});
            clipped_text({box.x+4,box.y+box.height-15,box.width-8,14},count_label,accent,.49f);
        }
    }
    if(c.choice_mode!=HUD_ACTION_COUNT){
        const auto popup=choice_panel(c,layout);
        hud_frame(c.hud,tex,art,popup);
        const uint32_t total=choice_total(c);
        snprintf(line,sizeof(line),"%s  |  %u available",action_name(c.choice_mode),total);
        clipped_text({popup.x+13,popup.y+5,popup.width-26,20},line,accent,.70f);
        for(uint32_t row=0;row<choice_rows;++row){
            const auto i=choice_index(c,c.choice_offset+row);if(i==UINT32_MAX)break;
            const auto box=choice_cell(popup,row);
            const char *name="";uint32_t tile_id=art.fallback;
            switch(c.choice_mode){
                case HUD_BUILD:name=c.content->buildings[i].name;tile_id=building_icon(i);break;
                case HUD_RECIPE:{const auto &r=c.economy.recipes[i];name=c.content->resources[r.outputs[0].resource].name;tile_id=resource_icon(r.outputs[0].resource);break;}
                case HUD_TRAIN:{const auto &r=c.economy.recruitments[i];name=c.content->actors[r.actor].name;tile_id=actor_icon(r.actor);break;}
                case HUD_TOOL:{const auto r=c.economy.tools[i].resource;name=c.content->resources[r].name;tile_id=resource_icon(r);break;}
                default:break;
            }
            tile(c,box,{.035f,.04f,.04f,.94f},hud_contains(box,c.mx,c.my)?accent:muted);
            icon(tile_id,{box.x+2,box.y+2,36,36});
            clipped_text({box.x+46,box.y+9,box.width-51,25},name,ink,.76f);
        }
    }
    if(const auto *weather=environment_sample(c.environment)){
        const uint32_t minutes=uint32_t(weather->phase*24*60);
        char clock[96]{};
        snprintf(clock,sizeof(clock),"%02u:%02u | %s",(minutes/60)%24,minutes%60,c.environment_config->weather[weather->weather_to].name);
        const ui::UiRect box{12,float(c.config->header_height)+5,190,25};
        tile(c,box,{.035f,.04f,.04f,.86f},muted);
        clipped_text({box.x+7,box.y+3,box.width-14,19},clock,accent,.65f);
    }
    const char *status_text=c.status;char command_hint[256]{};
    if(hover_action<HUD_ACTION_COUNT){
        status_text=action_help(hover_action);
        if(hover_action==HUD_GATHER&&capabilities.gather_tool<c.content->resource_count){
            snprintf(command_hint,sizeof(command_hint),"Gather using %s. Shift+RMB queues.",c.content->resources[capabilities.gather_tool].name);
            status_text=command_hint;
        }else if(c.selection.count>1&&capabilities.eligible[hover_action]){
            snprintf(command_hint,sizeof(command_hint),"%s  Eligible: %u/%u.",status_text,capabilities.eligible[hover_action],c.selection.count);
            status_text=command_hint;
        }
        const float tw=fminf(c.w-32,ui::ui_measure_text(c.font.font,status_text,strlen(status_text)).x*.72f+24);
        const float ty=hover_action==HUD_BUILD?layout.top.height+5:layout.commands_frame.y-37,
            tx=fminf(c.w-tw-8,fmaxf(8,c.mx-tw*.5f));
        tile(c,{tx,ty,tw,32},panel,accent);
        clipped_text({tx+10,ty+5,tw-20,25},status_text,ink,.72f);
    }
    else if(hover[0])status_text=hover;
    tile(c,layout.status,{.028f,.031f,.034f,1},muted);
    clipped_text({layout.status.x+6,layout.status.y+4,layout.status.width-12,layout.status.height-8},status_text,ink,.65f);
    const auto *cursor=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.cursors[c.cursor_role],c.assets.hud_texture_type));
    if(!cursor)return false;
    if(c.mx>=0&&c.my>=0&&c.mx<c.w&&c.my<c.h)
        ui::ui_image(c.hud,{c.mx-float(c.config->cursor_art.hot_x),c.my-float(c.config->cursor_art.hot_y),float(cursor->width),float(cursor->height)},{0,0,1,1},cursor->id,white);
    ui::UiDrawData draw{};
    return ui::ui_end(c.hud)==ui::UI_OK&&ui::ui_draw_data(c.hud,&draw)==ui::UI_OK&&
           ug::ui_gl_draw(&c.hud_gl,draw,c.w,c.h,{0,0,c.pw,c.ph},&c.error);
}
bool draw(void *opaque, const loop::LoopFrame *frame) {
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
    const uint64_t previous_draw=c.last_draw_ns;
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
    if(!fog_present(c)){status(c,"Fog presentation failed.");c.failed=true;return false;}
    if(!camera_pose(c)){status(c,"Camera update failed.");c.failed=true;return false;}
    const double audio_seconds=frame?double(frame->delta_ns)*1e-9:
        previous_draw?double(started-previous_draw)*1e-9:1./hz;
    const auto *weather=environment_sample(c.environment);
    // Set listener and source poses before the single shared ECS hierarchy pass.
    if(!weather||!client_audio_environment(c.audio,weather->night,weather->rain,weather->wind,audio_seconds)){
        status(c,"Audio environment update failed.");c.failed=true;return false;
    }
    if(!camera_hierarchy(c)){status(c,"Hierarchy update failed.");c.failed=true;return false;}
    c.view_valid=true;
    if(!client_audio_frame(c.audio,audio_seconds)){
        status(c,"Audio mixer update failed.");c.failed=true;return false;
    }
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
    glClearColor(bg[0]*weather->tone.clear[0],bg[1]*weather->tone.clear[1],bg[2]*weather->tone.clear[2],1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_FRAMEBUFFER_SRGB); // scene radiance remains linear until post
    const r3::Vec3 shadow_center{c.cx,c.view.target.y,c.cz};
    float shadow_extent=c.config->shadow_extent;
    r3::shadow_ground_extent(&shadow_extent,c.view,float(c.w),float(c.h),float(c.config->header_height),
        float(c.h-c.config->hud_height),c.view.target.y,shadow_center,c.config->shadow_caster_margin,c.config->shadow_extent);
    const r3::ShadowView sv{shadow_center,shadow_extent,shadow_extent,c.config->shadow_depth,c.config->shadow_bias,true};
    profile_mark(c.profile,ProfileBoundary::start);
    const r3::PbrWind wind{weather->wind,{weather->wind_direction[0],weather->wind_direction[1]}};
    bool ok=r3::shadow_draw(c.shadow,c.world.ecs,c.render_ids,c.light,sv,&c.error,c.visual_seconds,&wind);
    profile_mark(c.profile,ProfileBoundary::shadow_end);
    if(ok){
        const auto *result=r3::shadow_result(c.shadow);
        if(!result)ok=false;
        else {auto shadow=*result;shadow.pcf_radius=c.config->shadow_pcf;
            ok=r3::render_draw(c.render,c.world.ecs,c.render_ids,c.camera,c.light,c.lit,&shadow,&c.error,c.visual_seconds,&wind);}
    }
    if(ok){
        auto rain=c.environment_config->rain_fx;
        for(unsigned i=0;i<3;++i)rain.colour[i]=fminf(16.f,rain.colour[i]*weather->tone.sky[i]);
        ok=client_weather_fx_draw(&c.weather_fx,rain,c.vp,c.view,weather->rain,weather->wind,
                                  weather->wind_direction,c.visual_seconds,&c.error);
    }
    profile_mark(c.profile,ProfileBoundary::color_end);
    r3::Matrix4 projection{};
    const auto &v=c.view;
    r3::GroundMask mask{c.fog_texture,{},-c.content->map_width*.5f,-c.content->map_depth*.5f,c.content->map_width,c.content->map_depth};
    ok=ok&&r3::view_look_at(&mask.view,v.eye,v.target,v.up);
    const r3::PostSettings post{c.config->exposure,c.config->ao_radius,c.config->ao_strength,c.config->ao_bias,c.config->ao_samples,&mask};
    gfx::target_bind(nullptr);
    ok=ok&&r3::projection_perspective(&projection,v.vertical_fov,v.aspect,v.near_plane,v.far_plane)&&
        r3::post_draw(c.post,c.hdr,nullptr,c.pw,c.ph,projection,post,&c.error);
    profile_mark(c.profile,ProfileBoundary::post_end);
    const auto selected=portrait_subject(c);
    ok=ok&&client_portrait_draw(&c.portrait,c.world,c.render_ids,c.actor_visual_ids,c.assets,c.lod_id,c.lit,c.post,
        selected,c.selection.count!=0,started,c.visual_seconds,&c.error);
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
void smoke_left_click(Client &c,float x,float y){
    const auto old=SDL_GetModState();SDL_SetModState(SDL_KMOD_NONE);
    SDL_Event event{};event.type=SDL_EVENT_MOUSE_BUTTON_DOWN;event.button.button=SDL_BUTTON_LEFT;
    event.button.x=x;event.button.y=y;event.button.clicks=1;input_event(c,event);
    event.type=SDL_EVENT_MOUSE_BUTTON_UP;input_event(c,event);
    SDL_SetModState(old);
}
bool smoke_facility_commands(Client &c){
    const auto *b=owned_building(c,c.selected_building);
    if(!b)return false;
    bool recipes=false,training=false;
    for(uint32_t i=0;i<c.economy.recipe_count;++i)recipes|=c.economy.recipes[i].building==b->definition;
    for(uint32_t i=0;i<c.economy.recruitment_count;++i)training|=c.economy.recruitments[i].building==b->definition;
    const auto mask=command_capabilities(c).mask;
    const auto unit_only=hud_action_bit(HUD_MOVE)|hud_action_bit(HUD_STOP)|hud_action_bit(HUD_ATTACK)|
        hud_action_bit(HUD_GATHER)|hud_action_bit(HUD_CONSTRUCT)|hud_action_bit(HUD_HAUL)|hud_action_bit(HUD_EQUIP)|hud_action_bit(HUD_RETRY);
    return !(mask&unit_only)&&bool(mask&hud_action_bit(HUD_RECIPE))==(b->finished&&recipes)&&
           bool(mask&hud_action_bit(HUD_TRAIN))==(b->finished&&training);
}
bool smoke_click_action(Client &c,HudAction act){
    const auto layout=command_layout(c);
    const auto box=act==HUD_BUILD?layout.global_build:layout.command_cells[act];
    const float x=box.x+box.width*.5f,y=box.y+box.height*.5f;
    return box.width>0&&hud_hit(layout,x,y)==act&&view_input(c,x,y,false);
}
bool smoke_choose_entry(Client &c,HudAction mode,uint32_t index){
    if(!smoke_click_action(c,mode)||c.choice_mode!=mode)return false;
    uint32_t ordinal=0;
    for(;ordinal<choice_total(c);++ordinal)if(choice_index(c,ordinal)==index)break;
    if(ordinal>=choice_total(c))return false;
    if(ordinal>=choice_rows)c.choice_offset=ordinal-choice_rows+1;
    const auto box=choice_cell(choice_panel(c,hud_layout(float(c.w),float(c.h),*c.config)),ordinal-c.choice_offset);
    return view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,false)&&c.choice_mode==HUD_ACTION_COUNT;
}
bool smoke_fog(Client &c){
    const auto player=c.config->local_player;
    const auto *state=fog_cells(c.fog,player);
    uint32_t unknown=0,visible=0,explored=0,hidden=0;
    for(uint32_t i=0;i<map_cell_count(c.world.map);++i){
        unknown+=state[i]==FOG_UNKNOWN;visible+=state[i]==FOG_VISIBLE;explored+=state[i]==FOG_EXPLORED;
    }
    bool correct=true;const auto owner=c.players[player].entity;
    auto verify=[&](ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t){
        const bool expected=same(side,owner)||surveyed(c,t.translation.x,t.translation.z);
        correct&=scene::scene_visible(c.world.ecs,e,c.world.scene)==expected;
        if(!expected)++hidden;
    };
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){verify(e,a.owner,t);});
    visit_buildings(c,[&](ecs::EcsEntity e,const Building &b,const scene::Transform &t){verify(e,b.owner,t);});
    printf("Veinbash fog: %u visible, %u explored, %u unseen cells, %u hidden foreign entities; %s\n",
           visible,explored,unknown,hidden,correct?"PASS":"FAIL");
    return correct&&visible>0&&unknown>0;
}
bool smoke_command(Client &c) {
    if (!c.view_valid)
        return false;
    r3::ScreenPoint3D click{};
    const auto founding=command_capabilities(c);
    if(founding.mask!=(hud_action_bit(HUD_FOUND)|hud_action_bit(HUD_CENTER))||command_layout(c).global_build.width)return false;
    if(!smoke_click_action(c,HUD_FOUND)||!c.players[c.config->local_player].headquarters.generation)return false;
    if(command_capabilities(c).mask||!command_layout(c).global_build.width)return false;
    puts("Veinbash HUD: founding-only commands and separate player Build PASS");
    const auto *a = actor(c, c.first_actor);
    const auto *t = local(c, c.first_actor);
    if (!a || !t)
        return false;
    const uint32_t first_definition=a->definition;
    const auto initial_pos=t->translation;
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
    auto mouse=[&](uint32_t type,float x,float y,uint8_t button=SDL_BUTTON_LEFT,uint8_t clicks=1){
        SDL_Event event{};event.type=type;event.button.x=x;event.button.y=y;event.button.button=button;event.button.clicks=clicks;
        input_event(c,event);
    };
    auto key=[&](SDL_Scancode code,SDL_Keymod mod){
        SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=code;event.key.mod=mod;input_event(c,event);
    };
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,fminf(click.x,second.x)-2,fminf(click.y,second.y)-2);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP,fmaxf(click.x,second.x)+2,fmaxf(click.y,second.y)+2);
    if(!contains(c,c.first_actor)||!contains(c,second_actor))return false;
    const uint32_t group_size=c.selection.count;
    const auto group_commands=command_capabilities(c);
    const auto faculty=hud_action_bit(HUD_RECIPE)|hud_action_bit(HUD_TRAIN)|hud_action_bit(HUD_START_RECIPE)|hud_action_bit(HUD_START_TRAIN)|hud_action_bit(HUD_CARGO);
    if((group_commands.mask&faculty)||group_commands.eligible[HUD_MOVE]!=group_size||group_commands.eligible[HUD_STOP]!=group_size)return false;
    uint32_t attack_count=0,gather_count=0;
    for(uint32_t i=0;i<group_size;++i){const auto f=actor_command_facts(c,c.selection.entries[i]);attack_count+=f.attack;gather_count+=f.gather;}
    if(group_commands.eligible[HUD_ATTACK]!=attack_count||group_commands.eligible[HUD_GATHER]!=gather_count)return false;
    key(c.group_keys[0],SDL_KMOD_CTRL);
    if(c.selection.group_sizes[0]!=group_size)return false;
    key(SDL_SCANCODE_ESCAPE,SDL_KMOD_NONE);
    if(c.selection.count)return false;
    key(c.group_keys[0],SDL_KMOD_NONE);
    if(c.selection.count!=group_size||!contains(c,c.first_actor)||!contains(c,second_actor))return false;
    // Actual minimap right click dispatches a real group command without relocating
    // the camera. Pick a surveyed open cell near an existing actor.
    const auto map=minimap(c);const auto center_x=c.cx,center_z=c.cz;
    uint32_t origin_cell{};if(!map_world_to_cell(c.world.map,initial_pos.x,initial_pos.z,&origin_cell))return false;
    bool group_order=false;float first_gx{},first_gz{};
    const uint32_t cols=map_columns(c.world.map),group_rows=map_rows(c.world.map);
    for(int dz=-3;dz<=3&&!group_order;++dz)for(int dx=-3;dx<=3&&!group_order;++dx){
        if(!dx&&!dz)continue;
        const int64_t xx=int64_t(origin_cell%cols)+dx,zz=int64_t(origin_cell/cols)+dz;
        if(xx<0||zz<0||xx>=cols||zz>=group_rows)continue;
        float gx{},gz{};uint16_t cost{};
        const uint32_t cell=uint32_t(zz)*cols+uint32_t(xx);
        if(!map_cell_center(c.world.map,cell,&gx,&gz)||!map_cell_cost(c.world.map,cell,&cost)||!cost||!surveyed(c,gx,gz))continue;
        mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,map.x+(gx/c.content->map_width+.5f)*map.width,
              map.y+(gz/c.content->map_depth+.5f)*map.height,SDL_BUTTON_RIGHT);
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,c.first_actor,c.world.movement));
        group_order=m&&m->route.generation;
        if(group_order){first_gx=gx;first_gz=gz;}
    }
    if(!group_order||c.cx!=center_x||c.cz!=center_z)return false;
    const auto prior=*static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,c.first_actor,c.world.movement));
    const auto modifiers=SDL_GetModState();SDL_SetModState(SDL_KMOD_SHIFT);
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,map.x+(first_gx/c.content->map_width+.5f)*map.width,
          map.y+(first_gz/c.content->map_depth+.5f)*map.height,SDL_BUTTON_RIGHT);
    SDL_SetModState(modifiers);
    for(uint32_t i=0;i<c.selection.count;++i){
        OrderView q{};if(!orders_view(c.orders,c.selection.entries[i],&q)||!q.active||q.pending!=1)return false;
    }
    const auto queued=*static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,c.first_actor,c.world.movement));
    if(queued.route.index!=prior.route.index||queued.route.generation!=prior.route.generation)return false;
    if(!smoke_click_action(c,HUD_STOP))return false;
    for(uint32_t i=0;i<c.selection.count;++i){
        OrderView q{};if(!orders_view(c.orders,c.selection.entries[i],&q)||q.active||q.pending)return false;
    }
    puts("Veinbash input: minimap right-click group order, Shift+RMB append, preserved active route and Stop PASS");
    const auto picked=pick(c,click.x,click.y);
    if(!same(picked,c.first_actor))return false;
    SDL_SetModState(SDL_KMOD_SHIFT);
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y);mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y);
    SDL_SetModState(SDL_KMOD_NONE);
    if(contains(c,c.first_actor)||c.selection.count+1!=group_size)return false;
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y,SDL_BUTTON_LEFT,2);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y,SDL_BUTTON_LEFT,2);
    if(!contains(c,c.first_actor))return false;
    for(uint32_t i=0;i<c.selection.count;++i){const auto *member=actor(c,c.selection.entries[i]);if(!member||member->definition!=first_definition)return false;}
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y);mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y);
    if(c.selection.count!=1||!contains(c,c.first_actor))return false;
    puts("Veinbash input: drag selection, Ctrl group assignment, recall, Shift deselection and click PASS");
    c.start_x = initial_pos.x;
    c.start_z = initial_pos.z;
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
            click.y < c.h - c.config->hud_height && smoke_click_action(c,HUD_MOVE)&&view_input(c,click.x,click.y,false)) {
            c.smoke_commanded = true;
            puts("Veinbash HUD: actual Order button + destination PASS");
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
    if(!fixed(&c,&tick))return false;
    if(c.work_capture_prefix){
        ecs::EcsEntity subject{};uint32_t clip{};
        visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &){
            if(subject.generation||a.definition>=c.assets.actor_count)return;
            const auto &skin=c.assets.skins[a.definition];
            const auto *player=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.world.ecs,e,c.actor_visual_ids.animation));
            const auto *pose=static_cast<const r3::SkinRenderer *>(ecs::ecs_get_const(c.world.ecs,e,c.render_ids.skin));
            if(!player||!pose||!player->ready||player->clip>=64||player->clip==skin.idle_clip||player->clip==skin.move_clip||
               player->time<.3||pose->frame_a==pose->frame_b||(c.captured_work_clips&(1ULL<<player->clip)))return;
            subject=e;clip=player->clip;
        });
        if(subject.generation){
            const auto *at=local(c,subject);char path[1024]{};
            const int n=snprintf(path,sizeof(path),"%s-%u.bmp",c.work_capture_prefix,clip+1);
            if(!at||n<0||size_t(n)>=sizeof(path))return false;
            const float ox=c.cx,oz=c.cz,oh=c.height;
            c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
            const bool ok=draw(&c,nullptr)&&capture(c,path);
            c.cx=ox;c.cz=oz;c.height=oh;c.view_valid=camera(c);
            if(!ok||!c.view_valid)return false;
            c.captured_work_clips|=1ULL<<clip;
            printf("Veinbash work animation: actual ECS clip %u, real OpenGL frame PASS\n",clip+1);
        }
    }
    return true;
}
// Use only genuine SDL input and current authored map geometry. This smoke
// runs separately from economy/combat scenes because it changes unit location.
bool smoke_order_fifo(Client &c,uint64_t step_ns,const char *capture_path){
    if(c.selection.count!=1)return false;
    const auto unit=c.selection.entries[0];const auto *a=actor(c,unit);const auto *t=local(c,unit);
    if(!a||!t)return false;
    const auto origin=t->translation;
    const auto &def=c.content->actors[a->definition];
    const auto *map=c.world.map;uint32_t current{};
    const float cell_size=map_cell_size(map);
    if(!map_world_to_cell(map,origin.x,origin.z,&current))return false;
    auto *flow=flow_create(map_cell_count(map),size_t(c.config->flow_budget_mib)*1024*1024);
    if(!flow)return false;
    if(!flow_build(flow,map,current,def.radius)){flow_destroy(flow);return false;}
    struct Point{float x,z;uint64_t rank;};
    Point points[3]{};
    for(auto &point:points)point.rank=UINT64_MAX;
    for(uint32_t cell=0;cell<map_cell_count(map);++cell){
        float x{},z{};uint32_t next{};uint64_t rank{};
        if(!map_cell_center(map,cell,&x,&z)||!map_footprint_clear(map,x,z,2*def.radius,2*def.radius)||
           hypotf(x-origin.x,z-origin.z)<cell_size*2||hypotf(x-origin.x,z-origin.z)>cell_size*6||
           !surveyed(c,x,z))continue;
        const auto route=flow_next(flow,map,cell,&next,&rank);
        if(route!=FlowStatus::step)continue;
        bool occupied=false;
        visit_actors(c,[&](ecs::EcsEntity e,const Actor &body,const scene::Transform &tr){
            if(!same(e,unit)&&hypotf(x-tr.translation.x,z-tr.translation.z)<def.radius+c.content->actors[body.definition].radius+cell_size)occupied=true;
        });
        if(occupied)continue;
        for(unsigned j=0;j<3;++j)if(rank<points[j].rank){
            for(unsigned k=2;k>j;--k)points[k]=points[k-1];
            points[j]={x,z,rank};break;
        }
    }
    flow_destroy(flow);
    if(points[2].rank==UINT64_MAX)return false;
    const auto layout=minimap(c);auto click=[&](Point p,bool append){
        const auto old=SDL_GetModState();SDL_SetModState(append?SDL_KMOD_SHIFT:SDL_KMOD_NONE);
        SDL_Event event{};event.type=SDL_EVENT_MOUSE_BUTTON_DOWN;event.button.button=SDL_BUTTON_RIGHT;
        event.button.x=layout.x+(p.x/c.content->map_width+.5f)*layout.width;
        event.button.y=layout.y+(p.z/c.content->map_depth+.5f)*layout.height;
        event.button.clicks=1;input_event(c,event);SDL_SetModState(old);
    };
    click(points[0],false);
    auto movement=[&](){return static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,unit,c.world.movement));};
    const auto *m=movement();if(!m||!m->route.generation)return false;
    const auto first=*m;
    click(points[1],true);click(points[2],true);
    OrderView q{};
    if(!orders_view(c.orders,unit,&q)||!q.active||q.pending!=2||!movement()||
       movement()->route.index!=first.route.index||movement()->route.generation!=first.route.generation)return false;
    if(capture_path&&(!draw(&c,nullptr)||!capture(c,capture_path)))return false;
    uint32_t previous=2,goal=first.destination,completed=0;
    for(uint64_t i=0;i<60000000000ULL/step_ns;++i){
        const auto before=local(c,unit)->translation;
        if(!smoke_tick(c,step_ns)||!orders_view(c.orders,unit,&q)||!movement())return false;
        const auto after=local(c,unit)->translation;
        if(hypotf(after.x-before.x,after.z-before.z)>float(double(def.speed)*step_ns*1e-9)+1e-4f)return false;
        if(q.pending<previous||(!q.active&&!q.pending)){
            float gx{},gz{};
            if(!map_cell_center(map,goal,&gx,&gz)||hypotf(after.x-gx,after.z-gz)>1e-4f)return false;
            ++completed;previous=q.pending;goal=movement()->destination;
        }
        if(!q.active&&!q.pending)break;
    }
    if(completed!=3||q.last!=ORDER_COMPLETED||q.pending||q.active)return false;
    click(points[0],false);click(points[1],true);
    if(!orders_view(c.orders,unit,&q)||!q.active||q.pending!=1||!smoke_click_action(c,HUD_STOP)||
       !orders_view(c.orders,unit,&q)||q.active||q.pending||movement()->state!=MOVE_IDLE)return false;
    puts("Veinbash GPU queue: 3 real RMB / Shift+RMB destinations, unchanged active route, exact physical arrivals, FIFO and Stop PASS");
    return true;
}
// Dedicated visual diagnostic: time/weather state advances through the real
// fixed-tick environment API; other gameplay is not fast-forwarded for the
// weather search. A short physical actor sequence first proves live portraits.
bool smoke_environment(Client &c,uint64_t step_ns,const char *prefix){
    if(c.selection.count!=1||!c.environment_config)return false;
    auto frame=[&](const char *name){
        char path[1024]{};const char *output=nullptr;
        if(prefix){const int n=snprintf(path,sizeof(path),"%s-%s.bmp",prefix,name);if(n<0||size_t(n)>=sizeof(path))return false;output=path;}
        return draw(&c,nullptr)&&capture(c,output);
    };
    const auto selected=c.selection.entries[0];
    if(!frame("day-0")||!client_portrait_texture(&c.portrait,selected)||!c.portrait.submitted)return false;
    const uint32_t first_refresh=c.portrait.refreshed;
    for(uint64_t i=0;i<500000000ULL/step_ns;++i)if(!smoke_tick(c,step_ns))return false;
    const uint64_t period=(1000000000ULL+c.config->portrait.refresh_hz-1)/c.config->portrait.refresh_hz;
    const uint64_t now=SDL_GetTicksNS();
    if(now>=c.portrait.rendered_ns&&now-c.portrait.rendered_ns<period)SDL_DelayNS(period-(now-c.portrait.rendered_ns));
    if(!frame("day-1")||c.portrait.refreshed<=first_refresh||!client_portrait_texture(&c.portrait,selected))return false;
    auto advance=[&](uint64_t dt){
        if(!environment_tick(c.environment,dt))return false;
        c.visual_seconds+=double(dt)*1e-9;
        return true;
    };
    const uint64_t stride=c.environment.minimum_duration_ns<1000000000ULL?c.environment.minimum_duration_ns:1000000000ULL;
    if(!stride)return false;
    // Search at most four authored days for the deterministic weather/clock.
    const uint64_t day_steps=c.environment_config->day_duration_ns/stride+1;
    if(day_steps>100000)return false;
    auto find=[&](bool rain){
        for(uint64_t i=0;i<4*day_steps;++i){
            const auto *w=environment_sample(c.environment);if(!w)return false;
            if(rain?(w->rain>=.4f&&w->night<.5f):(w->night>=.8f&&w->rain==0.f))return true;
            if(!advance(stride))return false;
        }
        return false;
    };
    auto publish=[&](){return apply_environment(c)&&fog_update(c.fog,c.world,current_sight(c));};
    if(!find(true)||!publish()||!frame("rain-0")||!c.weather_fx.submitted)return false;
    const auto rain=*environment_sample(c.environment);
    const uint64_t motion=stride<350000000ULL?stride:350000000ULL;
    if(!advance(motion)||!publish()||!frame("rain-1")||!c.weather_fx.submitted)return false;
    if(!find(false)||!publish()||!frame("night")||c.weather_fx.submitted)return false;
    const auto *night=environment_sample(c.environment);
    printf("Veinbash GPU environment: live portrait refresh + actual rain %.2f/wind %.2f, night %.2f/sight %.3f, temporal captures PASS\n",rain.rain,rain.wind,night->night,night->tone.sight);
    return true;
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
        // A dormant forest source does not reserve its whole interaction
        // circle. Permanent footprint clearance was checked above; avoid
        // active service lanes and actual occupied actor positions only.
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
bool project_deposit(Client &c,uint32_t i,r3::ScreenPoint3D *point){
    if(!deposit_available(c,i))return false;
    const auto e=logistics_deposit_entity(c.logistics,i);
    const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(c.assets.server,c.assets.deposit_meshes[i],c.assets.mesh_type));
    const auto *t=local(c,e);if(!t||!mesh||!mesh->has_bounds)return false;
    // Probe a few heights on the visible mesh so the UI test goes through
    // real cursor hit-testing, including occluded tree trunks.
    const float heights[]{.5f,.2f,.8f,0.f};
    for(float h:heights){
        auto at=t->translation;at.y+=(mesh->bounds.min[1]+h*(mesh->bounds.max[1]-mesh->bounds.min[1]))*t->scale.y;
        if(project(c,at,point)&&point->x>=0&&point->x<c.w&&point->y>=c.config->header_height&&point->y<c.h-c.config->hud_height&&
           pick_deposit(c,point->x,point->y)==i)return true;
    }
    return false;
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
            if(!project_deposit(c,i,&p))continue;
            const float distance=hypotf(t.translation.x-d.x,t.translation.z-d.z);
            if(distance<nearest){nearest=distance;worker=e;deposit=i;}
        }
    });
    if(!worker.generation||deposit>=c.economy.deposit_count)return false;
    const auto &d=c.economy.deposits[deposit];r3::ScreenPoint3D p{};
    if(!project_deposit(c,deposit,&p))return false;
    smoke_left_click(c,p.x,p.y);
    if(c.selected_deposit!=deposit||c.selection.count){fprintf(stderr,"Resource click selected %u, expected %u\n",c.selected_deposit,deposit);return false;}
    if(command_capabilities(c).mask!=hud_action_bit(HUD_FOCUS)||!command_layout(c).global_build.width)return false;
    puts("Veinbash input: actual left-click selected finite resource; inspection-only commands PASS");
    if(c.resource_capture&&(!draw(&c,nullptr)||!capture(c,c.resource_capture)))return false;
    select_one(c,worker,false);
    const auto unit_commands=command_capabilities(c);
    if(!(unit_commands.mask&hud_action_bit(HUD_GATHER))||unit_commands.gather_tool!=d.required_tool||
       (unit_commands.mask&(hud_action_bit(HUD_RECIPE)|hud_action_bit(HUD_TRAIN)|hud_action_bit(HUD_CARGO))))return false;
    if(c.selection_capture){
        const auto *pos=local(c,worker);if(!pos)return false;
        const float ox=c.cx,oz=c.cz,oh=c.height;
        c.cx=pos->translation.x;c.cz=pos->translation.z;c.height=c.config->min_height;
        const bool ok=draw(&c,nullptr)&&capture(c,c.selection_capture);
        c.cx=ox;c.cz=oz;c.height=oh;c.view_valid=camera(c);
        if(!ok||!c.view_valid)return false;
    }
    ecs::EcsEntity unsuitable{};
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &){
        if(!unsuitable.generation&&!same(e,worker)&&same(a.owner,player.entity)&&a.hp>0&&
           !eligible_order(actor_command_facts(c,e),ORDER_GATHER,d.required_tool))unsuitable=e;
    });
    MoveOrder unchanged{};LogisticsTask old_task{};bool had_task=false;
    if(unsuitable.generation){
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,unsuitable,c.world.movement));
        if(!m)return false;
        unchanged=*m;had_task=logistics_task(c.logistics,unsuitable,&old_task);
        select_one(c,unsuitable,true);
    }
    if(!project_deposit(c,deposit,&p)||!smoke_click_action(c,HUD_GATHER)||!view_input(c,p.x,p.y,false))return false;
    if(unsuitable.generation){
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,unsuitable,c.world.movement));
        LogisticsTask actual{};const bool has=logistics_task(c.logistics,unsuitable,&actual);
        if(!m||m->route.index!=unchanged.route.index||m->route.generation!=unchanged.route.generation||
           m->state!=unchanged.state||has!=had_task||
           (has&&(!same(actual.deposit,old_task.deposit)||!same(actual.storage,old_task.storage)||actual.phase!=old_task.phase)))return false;
        selection_remove(c.selection,unsuitable);
        puts("Veinbash HUD: mixed Gather leaves incompatible actor's authoritative route/task untouched PASS");
    }
    puts("Veinbash HUD: actual equipped-tool Gather action PASS");
    uint64_t before{},quantity{};
    if(!inventory_quantity(stock,player.headquarters,d.resource,&before))return false;
    // A real worker has to gather several units, carry them, and deliver.
    // The test limit is duration, not a bypass of route/work/capacity rules.
    const uint64_t limit=120000000000ULL/step_ns;
    bool loaded_seen=false,captured=false,work_seen=false;
    for(uint64_t i=0;i<limit;++i){
        if(!smoke_tick(c,step_ns)||!inventory_quantity(stock,player.headquarters,d.resource,&quantity))return false;
        uint64_t carried{};bool shown{};uint32_t shown_resource{};
        if(!inventory_quantity(stock,worker,d.resource,&carried)||
           !actor_visual_cargo_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown,&shown_resource)||
           shown!=(carried!=0)||(shown&&shown_resource!=d.resource))return false;
        if(carried)loaded_seen=true;
        LogisticsTask state{};
        if(logistics_task(c.logistics,worker,&state)&&state.phase==LOGISTICS_EXTRACTING){
            const auto *a=actor(c,worker);
            const auto *anim=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.world.ecs,worker,c.actor_visual_ids.animation));
            if(a&&anim&&anim->ready&&a->definition<c.assets.actor_count){
                const auto &skin=c.assets.skins[a->definition];uint32_t clip=skin.handle_clip;
                for(uint32_t j=0;j<skin.equipment_count;++j)if(skin.equipment[j].resource==d.required_tool)clip=skin.equipment[j].work_clip;
                work_seen|=anim->clip==clip;
            }
        }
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
            printf("Veinbash actual harvesting animation: %s\n",work_seen?"PASS":"FAIL");
            return work_seen&&loaded_seen&&!shown&&(!cargo_capture||captured);
        }
        LogisticsTask task{};
        if(!logistics_task(c.logistics,worker,&task)||task.phase==LOGISTICS_PAUSED){
            const auto *position=local(c,worker);
            fprintf(stderr,"Gather smoke paused: %u at %.2f %.2f, site %.2f %.2f\n",unsigned(task.status),position?position->translation.x:0,position?position->translation.z:0,d.x,d.z);return false;}
    }
    return false;
}

bool smoke_combat(Client &c,uint64_t step_ns){
    const auto owner=c.players[c.config->local_player].entity,unit=c.selection.count?c.selection.entries[0]:c.first_actor;
    const auto *a=actor(c,unit);const auto *start=local(c,unit);if(!a||!start)return false;
    const auto &def=c.content->actors[a->definition];
    ecs::EcsEntity target{};double nearest=INFINITY;
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &other,const scene::Transform &t){
        if(same(other.owner,owner)||other.hp<=0)return;
        const double d=hypot(double(t.translation.x)-start->translation.x,double(t.translation.z)-start->translation.z);
        if(d<nearest){nearest=d;target=e;}
    });
    const auto *enemy=local(c,target);if(!target.generation||!enemy)return false;
    // A real player can scout unexplored ground; choose a reachable dry
    // cell within sight of a hostile group, not a teleport or visibility grant.
    const auto where=enemy->translation;
    uint32_t current{};if(!map_world_to_cell(c.world.map,start->translation.x,start->translation.z,&current))return false;
    auto *flow=flow_create(map_cell_count(c.world.map),size_t(c.config->flow_budget_mib)*1024*1024);
    if(!flow)return false;
    if(!flow_build(flow,c.world.map,current,def.radius)){flow_destroy(flow);return false;}
    uint32_t chosen=UINT32_MAX;uint64_t cost=UINT64_MAX;float gx{},gz{};
    const float vision=def.sight*.65f;
    const float min_gap=def.attack_reach+def.radius+map_cell_size(c.world.map);
    for(uint32_t cell=0;cell<map_cell_count(c.world.map);++cell){
        float x{},z{};uint32_t next{};uint64_t distance{};
        if(!map_cell_center(c.world.map,cell,&x,&z))continue;
        const float gap=hypotf(x-where.x,z-where.z);
        if(gap>vision||gap<min_gap||!map_footprint_clear(c.world.map,x,z,def.radius*2,def.radius*2))continue;
        const auto f=flow_next(flow,c.world.map,cell,&next,&distance);
        if((f==FlowStatus::step||f==FlowStatus::reached)&&distance<cost){chosen=cell;cost=distance;gx=x;gz=z;}
    }
    flow_destroy(flow);if(chosen==UINT32_MAX)return false;
    c.cx=gx;c.cz=gz;c.view_valid=camera(c);
    r3::ScreenPoint3D click{};
    if(!c.view_valid||!project_ground(c,gx,gz,&click)||!smoke_click_action(c,HUD_MOVE)||!view_input(c,click.x,click.y,false))return false;
    for(uint64_t i=0;i<120000000000ULL/step_ns;++i){
        if(!smoke_tick(c,step_ns))return false;
        const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.world.ecs,unit,c.world.movement));
        if(!move)return false;
        if(!move->route.generation&&move->state==MOVE_ARRIVED)break;
        if(move->state==MOVE_NO_PATH||move->state==MOVE_STALE)return false;
    }
    c.cx=where.x;c.cz=where.z;c.view_valid=camera(c);
    const auto *visible_target=actor(c,target);const auto *target_position=local(c,target);
    if(!c.view_valid||!visible_target||!target_position||
       !project(c,actor_center(c,*visible_target,*target_position),&click))return false;
    target=pick(c,click.x,click.y,nullptr,true);
    const auto *victim=actor(c,target);if(!target.generation||!victim)return false;
    const float before=victim->hp;
    if(!smoke_click_action(c,HUD_ATTACK)||!view_input(c,click.x,click.y,false))return false;
    bool struck=false,captured=false;
    for(uint64_t i=0;i<90000000000ULL/step_ns;++i){
        if(!smoke_tick(c,step_ns))return false;
        CombatTask work{};victim=actor(c,target);if(!victim||!combat_task(c.combat,unit,&work))return false;
        if(work.phase==COMBAT_PAUSED)return false;
        if(work.phase==COMBAT_STRIKING&&work.elapsed_ns>=def.attack_impact_ns&&c.combat_capture&&!captured){
            const auto *p=local(c,unit),*q=local(c,target);if(!p||!q)return false;
            c.cx=(p->translation.x+q->translation.x)*.5f;c.cz=(p->translation.z+q->translation.z)*.5f;c.height=c.config->min_height;
            captured=draw(&c,nullptr)&&capture(c,c.combat_capture);if(!captured)return false;
        }
        if(victim->hp<before){struck=victim->hp==fmaxf(0,before-def.attack_damage);break;}
    }
    if(!struck||(c.combat_capture&&!captured)||!smoke_click_action(c,HUD_STOP))return false;
    CombatTask stopped{};
    if(combat_task(c.combat,unit,&stopped))return false;
    printf("Veinbash input/combat: scout, actual Attack button + hostile click, %.1f->%.1f HP, Stop PASS\n",before,actor(c,target)->hp);
    return true;
}

// Multiple real workers on one authored source/destination. No diagnostic
// parking/retry/cargo injection; every worker must physically unload at least
// once, and source+carried+warehouse quantities are conserved on every tick.
bool smoke_crowd(Client &c,uint64_t step_ns,const char *cargo_capture){
    constexpr uint32_t count=3; // diagnostic fixture size, not a game cap
    auto *stock=logistics_inventory(c.logistics);
    const auto owner=c.players[c.config->local_player].entity,hq=c.players[c.config->local_player].headquarters;
    uint32_t deposit=UINT32_MAX;ecs::EcsEntity workers[count]{};
    double best=INFINITY;
    for(uint32_t d=0;d<c.economy.deposit_count;++d){
        const auto &def=c.economy.deposits[d];r3::ScreenPoint3D p{};
        if(def.required_tool==inventory_no_tool||!project_deposit(c,d,&p))continue;
        ecs::EcsEntity candidate[count]{};double distances[count]{INFINITY,INFINITY,INFINITY};
        visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){
            if(!same(a.owner,owner)||a.hp<=0)return;
            InventoryTotals totals{};
            if(!inventory_totals(stock,e,&totals)||totals.equipped!=def.required_tool)return;
            const double dist=hypot(double(t.translation.x)-def.x,double(t.translation.z)-def.z);
            for(uint32_t n=0;n<count;++n)if(dist<distances[n]){
                for(uint32_t j=count-1;j>n;--j){candidate[j]=candidate[j-1];distances[j]=distances[j-1];}
                distances[n]=dist;candidate[n]=e;break;
            }
        });
        double value=0;for(auto dist:distances)value+=dist;
        if(value<best){best=value;deposit=d;memcpy(workers,candidate,sizeof(workers));}
    }
    if(deposit>=c.economy.deposit_count)return false;
    const auto &def=c.economy.deposits[deposit];const auto source=logistics_deposit_entity(c.logistics,deposit);
    LogisticsAccess access{};uint64_t before{},remaining{},previous[count]{};
    if(!logistics_building_access(c.logistics,owner,hq,&access)||
       !inventory_quantity(stock,hq,def.resource,&before)||
       !inventory_deposit_remaining(stock,source,&remaining))return false;
    uint64_t conserved=before+remaining;
    selection_clear(c.selection);
    c.selected_building={};c.inventory_offset=0;
    for(uint32_t n=0;n<count;++n){
        if(!selectable(&c,workers[n])||!selection_add(c.selection,workers[n])||
           !inventory_quantity(stock,workers[n],def.resource,previous+n))return false;
        conserved+=previous[n];
    }
    r3::ScreenPoint3D p{};
    if(!project_deposit(c,deposit,&p)||!view_input(c,p.x,p.y,true))return false;
    for(auto e:workers){LogisticsTask t{};if(!logistics_task(c.logistics,e,&t)||!same(t.deposit,source)||!same(t.storage,hq))return false;}
    bool unloaded[count]{},captured=false;uint32_t count_unloaded=0;
    uint64_t quantity=before;
    const uint64_t limit=240000000000ULL/step_ns;
    for(uint64_t i=0;i<limit;++i){
        if(!smoke_tick(c,step_ns)||!inventory_quantity(stock,hq,def.resource,&quantity)||
           !inventory_deposit_remaining(stock,source,&remaining))return false;
        uint64_t sum=remaining+quantity;
        bool carrying=false;
        for(uint32_t n=0;n<count;++n){
            uint64_t cargo{};LogisticsTask task{};bool shown{};uint32_t resource{};
            if(!inventory_quantity(stock,workers[n],def.resource,&cargo)||
               !logistics_task(c.logistics,workers[n],&task)||
               !actor_visual_cargo_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,workers[n],&shown,&resource)||
               shown!=(cargo!=0)||(shown&&resource!=def.resource))return false;
            if(task.phase==LOGISTICS_PAUSED){
                const auto *t=local(c,workers[n]);fprintf(stderr,"Crowd: worker %u paused (%u) at %.2f %.2f, delivered %u/%u\n",
                  workers[n].index,unsigned(task.status),t?t->translation.x:0,t?t->translation.z:0,count_unloaded,count);return false;
            }
            if(cargo<previous[n]){
                const auto *t=local(c,workers[n]);
                if(!t||hypot(double(t->translation.x)-access.x,double(t->translation.z)-access.z)>access.range+1e-4)return false;
                if(!unloaded[n]){unloaded[n]=true;++count_unloaded;}
            }
            carrying|=cargo!=0;previous[n]=cargo;sum+=cargo;
        }
        if(sum!=conserved){fprintf(stderr,"Crowd inventory invariant: %llu != %llu\n",(unsigned long long)sum,(unsigned long long)conserved);return false;}
        if(cargo_capture&&!captured&&carrying){
            captured=draw(&c,nullptr)&&capture(c,cargo_capture);if(!captured)return false;
        }
        if(count_unloaded==count&&quantity>before){
            printf("Veinbash GPU crowd: %u/%u actual workers unloaded, %llu units delivered in %.2fs; conserved inventory, no manual parking/retries PASS\n",
              count_unloaded,count,(unsigned long long)(quantity-before),double(i+1)*double(step_ns)*1e-9);
            status(c,"Workers delivered together. Inventory conserved.");
            return inventory_integrity(stock)&&(!cargo_capture||captured);
        }
    }
    fprintf(stderr,"Crowd timed out: %u/%u workers unloaded, HQ gained %llu.\n",count_unloaded,count,(unsigned long long)(quantity-before));
    return false;
}
// End-to-end optional real-client production diagnostic. All material is
// extracted through normal logistics, site visuals swap only after the actual
// construction task completes, and the recipe creates counted stock.
bool smoke_production(Client &c,uint64_t step_ns,bool haul_outputs){
    const auto owner=c.players[c.config->local_player].entity,headquarters=c.players[c.config->local_player].headquarters;
    auto *stock=logistics_inventory(c.logistics);
    auto tick=[&](){return smoke_tick(c,step_ns);};
    if(c.selection.count&&
       (logistics_cancel(c.logistics,owner,c.selection.entries[0])!=LOGISTICS_OK||
        (haul_outputs&&!smoke_clear_access(c,owner,c.selection.entries[0],headquarters,step_ns))))return false;
    uint32_t completed_recipes=0;
    for(uint32_t recipe_id=0;recipe_id<c.economy.recipe_count;++recipe_id){
        if(!c.economy.buildings[c.economy.recipes[recipe_id].building].construction_ns)continue;
        const auto &recipe=c.economy.recipes[recipe_id];const auto &definition=c.economy.buildings[recipe.building];
        const auto *hq_transform=local(c,headquarters);if(!hq_transform)return false;
        const auto hq=hq_transform->translation;
        ecs::EcsEntity site{};const float cell=map_cell_size(c.world.map);
        const auto &shape=c.content->buildings[recipe.building];
        const float span=fmaxf(shape.width,shape.depth);
        const unsigned min_ring=unsigned(ceilf(span*.5f/cell)),max_ring=unsigned(ceilf(span*4/cell));
        for(unsigned ring=min_ring;ring<max_ring&&!site.generation;++ring)
            for(int dz=-int(ring);dz<=int(ring)&&!site.generation;++dz)
                for(int dx=-int(ring);dx<=int(ring)&&!site.generation;++dx){
                    if(abs(dx)!=int(ring)&&abs(dz)!=int(ring))continue;
                    uint32_t id{};float x{},z{};
                    if(!map_world_to_cell(c.world.map,hq.x+float(dx)*cell,hq.z+float(dz)*cell,&id)||
                       !map_cell_center(c.world.map,id,&x,&z)||
                       placement_preview(c,recipe.building,x,z,false)!=PLACEMENT_OK)continue;
                    const float aim_x=x+cell*.18f,aim_z=z+cell*.13f;
                    const bool want_grid=completed_recipes==0;
                    if(!want_grid&&placement_preview(c,recipe.building,aim_x,aim_z,false)!=PLACEMENT_OK)continue;
                    const float old_x=c.cx,old_z=c.cz;
                    c.cx=x;c.cz=z;c.view_valid=camera(c);
                    r3::ScreenPoint3D click{};
                    if(!c.view_valid||!project_ground(c,aim_x,aim_z,&click)||
                       !smoke_choose_entry(c,HUD_BUILD,recipe.building))return false;
                    if(c.snap_enabled!=want_grid){SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=c.snap_toggle_key;input_event(c,event);}
                    if(c.snap_enabled!=want_grid)return false;
                    const auto chosen=snap_placement(c,recipe.building,aim_x,aim_z,false);
                    if(chosen.status!=PLACEMENT_OK||!view_input(c,click.x,click.y,false))return false;
                    site=c.selected_building;
                    if(!smoke_facility_commands(c))return false;
                    const auto *actual=local(c,site);
                    if(!actual||hypotf(actual->translation.x-chosen.x,actual->translation.z-chosen.z)>1e-3f)return false;
                    if(!want_grid&&hypotf(actual->translation.x-x,actual->translation.z-z)<cell*.1f)return false;
                    printf("Veinbash placement: %s real menu + offset click %.2f %.2f -> %.2f %.2f PASS\n",want_grid?"grid":"free",aim_x,aim_z,chosen.x,chosen.z);
                    c.cx=old_x;c.cz=old_z;c.view_valid=camera(c);
                    if(c.failed||!c.view_valid)return false;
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
                    uint64_t left{};
                    if(d.resource!=amount.resource||d.required_tool!=totals.equipped||
                       !inventory_deposit_remaining(stock,logistics_deposit_entity(c.logistics,i),&left)||left<amount.quantity-have)continue;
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
        choose_building(c,site);if(!smoke_facility_commands(c))return false;
        c.recipe_choice=recipe_id;c.cx=where.x;c.cz=where.z;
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
    const auto hq=c.players[c.config->local_player].headquarters;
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
    choose_building(c,hq);
    if(!smoke_facility_commands(c)||!smoke_choose_entry(c,HUD_RECIPE,recipe))return false;
    if(c.recipe_choice!=recipe||!inventory_quantity(stock,hq,tool,&tool_before)||!smoke_click_action(c,HUD_START_RECIPE))return false;
    for(uint64_t i=0;i<craft.duration_ns/step_ns+2;++i)if(!tick())return false;
    if(!inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity)return false;
    const uint32_t population=actors_stats(c.actors).actors;
    choose_building(c,hq);
    if(!smoke_choose_entry(c,HUD_TRAIN,choice))return false;
    if(c.recruitment_choice!=choice||!smoke_click_action(c,HUD_START_TRAIN))return false;
    for(uint64_t i=0;i<def.duration_ns/step_ns+2;++i)if(!tick())return false;
    RecruitmentTask task{};
    if(!recruitment_task(c.recruitment,hq,&task)||task.phase!=RECRUITMENT_COMPLETE||
       actors_stats(c.actors).actors!=population+1||!task.spawned.generation){
        fprintf(stderr,"Recruitment smoke failed phase=%u status=%u\n",unsigned(task.phase),unsigned(task.status));return false;
    }
    InventoryTotals totals{};bool shown{};
    if(!inventory_totals(stock,task.spawned,&totals)||totals.units||totals.equipped!=inventory_no_tool||
       !actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||shown)return false;
    // Select the real crafted stock item by clicking its visible slot.
    choose_building(c,hq);uint32_t slot=0;bool picked=false;
    for(uint32_t r=0;r<c.content->resource_count;++r){
        uint64_t qty{};if(!inventory_quantity(stock,hq,r,&qty)||!qty)continue;
        const auto box=stock_slot(hud_layout(float(c.w),float(c.h),*c.config),slot++);
        if(r==tool){picked=view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,false);break;}
    }
    if(!picked||c.tool_choice!=tool)return false;
    select_one(c,task.spawned,false);
    if(bool(command_capabilities(c).mask&hud_action_bit(HUD_GATHER))!=c.gather_no_tool)return false;
    if(!smoke_click_action(c,HUD_EQUIP)||!tick()||
       !actor_visual_equipment_matches(c.world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||!shown||
       !inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity-1)return false;
    const auto equipped_commands=command_capabilities(c);
    if(bool(equipped_commands.mask&hud_action_bit(HUD_GATHER))!=(c.gather_no_tool||c.gather_tools[tool]))return false;
    puts("Veinbash HUD: authored facility recipes/training, unarmed/equipped contextual Gather and Equip PASS");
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
    bool smoke = false, visible_smoke=false, production_smoke=false, recruitment_smoke=false,crowd_smoke=false, profile = false, capture_focus=false;
    const char *motion_prefix=nullptr,*cargo_capture=nullptr,*ui_capture=nullptr;
    float capture_height=0;
    bool combat_smoke=false,capture_hq=false,orders_smoke=false,environment_smoke=false;
    const char *orders_capture=nullptr,*environment_capture=nullptr;
    const char *work_capture_prefix=nullptr,*resource_capture=nullptr,*selection_capture=nullptr,*combat_capture=nullptr;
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
        else if(!strcmp(argv[i],"--crowd-smoke"))crowd_smoke=true;
        else if(!strcmp(argv[i],"--combat-smoke"))combat_smoke=true;
        else if(!strcmp(argv[i],"--orders-smoke"))orders_smoke=true;
        else if(!strcmp(argv[i],"--environment-smoke"))environment_smoke=true;
        else if(!strcmp(argv[i],"--environment-capture-prefix")&&i+1<argc)environment_capture=argv[++i];
        else if(!strcmp(argv[i],"--orders-capture")&&i+1<argc)orders_capture=argv[++i];
        else if(!strcmp(argv[i],"--resource-capture")&&i+1<argc)resource_capture=argv[++i];
        else if(!strcmp(argv[i],"--selection-capture")&&i+1<argc)selection_capture=argv[++i];
        else if(!strcmp(argv[i],"--combat-capture")&&i+1<argc)combat_capture=argv[++i];
        else if (!strcmp(argv[i], "--cargo-capture")&&i+1<argc)
            cargo_capture=argv[++i];
        else if (!strcmp(argv[i], "--work-capture-prefix")&&i+1<argc)
            work_capture_prefix=argv[++i];
        else if (!strcmp(argv[i], "--ui-capture")&&i+1<argc)
            ui_capture=argv[++i];
        else if (!strcmp(argv[i], "--profile"))
            profile = true;
        else if(!strcmp(argv[i],"--capture-height")&&i+1<argc){
            char *end{};capture_height=strtof(argv[++i],&end);
            if(!end||*end||!isfinite(capture_height)||capture_height<=0)return 2;
        }
        else if(!strcmp(argv[i],"--capture-focus"))capture_focus=true;
        else if(!strcmp(argv[i],"--capture-hq"))capture_hq=true;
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
    if((crowd_smoke&&production_smoke)||(combat_smoke&&(crowd_smoke||production_smoke))||
       (orders_smoke&&(combat_smoke||crowd_smoke||production_smoke))||(orders_capture&&!orders_smoke)||
       (environment_smoke&&(orders_smoke||combat_smoke||crowd_smoke||production_smoke))||(environment_capture&&!environment_smoke))return 2;
    if((visible_smoke||production_smoke||crowd_smoke||profile||capture_height>0||capture_focus||capture_hq||motion_prefix||cargo_capture||ui_capture||work_capture_prefix||resource_capture||selection_capture||combat_capture||combat_smoke||orders_smoke||environment_smoke)&&!smoke)return 2;
    char asset_root[1024]{};
    if (!root) {
        const char *base = SDL_GetBasePath();
        if (!base || !file_path(asset_root, sizeof(asset_root), base, "assets"))
            return 1;
        root = asset_root;
    }
    Client c{};
    c.smoke = smoke;c.work_capture_prefix=work_capture_prefix;c.resource_capture=resource_capture;c.selection_capture=selection_capture;c.combat_capture=combat_capture;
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
            if(!c.smoke_commanded&&ui_capture){
                const auto *site=c.players[c.config->local_player].start;r3::ScreenPoint3D point{};
                if(!project_ground(c,site->x,site->z,&point)){ok=false;break;}
                c.mx=point.x;c.my=point.y;
                if(!draw(&c,nullptr)||!capture(c,ui_capture)){ok=false;break;}
            }
            if (!c.smoke_commanded && (!smoke_fog(c)||!smoke_command(c))) {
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
                     c.players[c.config->local_player].headquarters.generation && c.selection.count == 1 &&
                     stats.submitted > 4 && c.smoke_skin_animated && capture(c, nullptr);
                printf("Veinbash GPU: %u visible ECS meshes, %u draw calls; actor moved %.3fm via real "
                       "route; HQ + picking + order %s\n",
                       stats.submitted, stats.draw_calls, moved, ok ? "PASS" : "FAIL");
                if(ok){
                    ok=environment_smoke?smoke_environment(c,fixed_ns,environment_capture):orders_smoke?smoke_order_fifo(c,fixed_ns,orders_capture):combat_smoke?smoke_combat(c,fixed_ns):crowd_smoke?smoke_crowd(c,fixed_ns,cargo_capture):smoke_gather(c,fixed_ns,cargo_capture);
                    if(ok&&!crowd_smoke&&!combat_smoke&&!orders_smoke&&!environment_smoke){
                        auto *stock=logistics_inventory(c.logistics);
                        const auto owner=c.players[c.config->local_player].entity;
                        const auto worker=c.selection.entries[0];InventoryTotals totals{};bool shown{};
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
                    if(capture_hq){const auto *t=local(c,c.players[c.config->local_player].headquarters);if(t){c.cx=t->translation.x;c.cz=t->translation.z;}}
                    else if(capture_focus&&c.selection.count){const auto *t=local(c,c.selection.entries[0]);if(t){c.cx=t->translation.x;c.cz=t->translation.z;}}
                    if(capture_height>0)c.height=capture_height;
                    ok=ok&&draw(&c,nullptr)&&(environment_smoke||smoke_fog(c))&&capture(c,capture_path);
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
        const auto actual_audio=client_audio_stats(c.audio);
        ok=c.smoke_audio_footfalls>0&&((environment_smoke||orders_smoke||combat_smoke)||c.smoke_audio_contacts>0);
        printf("Veinbash audio timing: %llu rig stance contacts, %llu actual transfer poses, %llu path/%llu ground/%llu bridge, %s\n",
            (unsigned long long)c.smoke_audio_footfalls,(unsigned long long)c.smoke_audio_contacts,
            (unsigned long long)actual_audio.path_footsteps,(unsigned long long)actual_audio.ground_footsteps,
            (unsigned long long)actual_audio.bridge_footsteps,ok?"PASS":"FAIL");
        const uint64_t period = (1000000000ULL + c.config->frame_hz - 1) / c.config->frame_hz;
        ok = ok && c.paced_draws > 1 && c.min_draw_interval_ns >= period;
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
