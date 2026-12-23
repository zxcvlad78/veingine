#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/world/fog.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "simulation/orders.hpp"
#include "simulation/economy/recruitment.hpp"
#include "client/audio/audio.hpp"
#include "presentation/surface/terrain.hpp"
#include "presentation/surface/water.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/scene/visibility.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
bool attach_lod(Client &c,ecs::EcsEntity e,assets::AssetHandle mesh){
    uint32_t set{};
    if(!client_mesh_lod(c.assets,mesh,&set))return true;
    const r3::MeshLod lod{set};
    return ecs::ecs_add(c.world.ecs,e,c.lod_id,&lod)==ecs::ECS_OK;
}
bool attach(Client &c, ecs::EcsEntity entity, assets::AssetHandle mesh, assets::AssetHandle material, uint32_t faction) {
    const scene::Visibility shown{true};
    if(!mesh.generation)return !material.generation&&ecs::ecs_add(c.world.ecs,entity,c.world.scene.visibility,&shown)==ecs::ECS_OK;
    r3::MeshRenderer draw{};
    draw.mesh = mesh;
    draw.material = material;
    if (faction < c.config->player_count)
        memcpy(draw.team_color, c.config->players[faction].tint, 3 * sizeof(float));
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
    if(!initial&&!construction_remaining(c.construction))return PLACEMENT_LIMIT;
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
    BuildingView b_data{};const auto *b=world_building_view(c.world,entity,&b_data);
    if (!b || b->definition >= c.assets.building_count ||
        logistics_register_building(c.logistics,entity)!=INVENTORY_OK ||
        !attach(c, entity, c.assets.buildings[b->definition], c.assets.building_materials[b->definition], side)) {
        c.failed = true;
        return false; // Authoritative placement succeeded: stop rather than lie about visual state.
    }
    if(c.fog&&!fog_update(c.fog,c.world,current_sight(c))){c.failed=true;return false;}
    if (side == c.config->local_player) {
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
    // Each actor owns a body and only the authored visible slots/attachments.
    // Capacity derives from maximum live population and actual authored parts.
    uint32_t other_objects=0;
    for(uint32_t i=0;i<c.content->object_count;++i)if(!c.content->objects[i].resource)++other_objects;
    const uint64_t capacity = uint64_t(actor_visual_capacity(c.assets)) * c.config->actor_limit + 2 * uint64_t(c.config->player_count) +
        c.economy.deposit_count + c.assets.scenery_count + other_objects + c.assets.bridge_count + uint64_t(c.assets.water_mesh.generation!=0) + c.config->construction_limit + 5 + client_audio_entity_capacity(c.audio);
    status(c, "Create authoritative ECS world and terrain overlay");
    if (capacity > UINT32_MAX ||
        !world_create(&c.world, c.content,
                      {{uint32_t(capacity), 64, 96}, size_t(c.config->terrain_budget_mib) * 1024 * 1024}))
        return false;
    if(!environment_create(&c.environment,c.world.ecs,c.environment_config))return false;
    status(c, "Register renderer components and hierarchy");
    c.hierarchy = scene::hierarchy_create(uint32_t(capacity));
    if (!c.hierarchy || r3::render_register(c.world.ecs, c.world.scene, &c.render_ids) != ecs::ECS_OK||
        r3::lod_register(c.world.ecs,c.render_ids,&c.lod_id)!=ecs::ECS_OK || !actor_visual_register(c.world,&c.actor_visual_ids,c.lod_id))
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
    c.construction=construction_create(&c.world,c.actors,c.logistics,&c.economy,c.config->construction_limit);
    c.recruitment=recruitment_create(&c.world,c.actors,c.logistics,&c.economy);
    c.pending_sites=static_cast<ecs::EcsEntity *>(calloc(c.config->construction_limit,sizeof(ecs::EcsEntity)));
    if(!c.construction||!c.recruitment||(c.config->construction_limit&&!c.pending_sites))return false;
    c.orders=orders_create(&c.world,c.actors,c.logistics,c.construction,c.combat,c.config->actor_limit,
                           c.config->order_queue_capacity,size_t(c.config->order_queue_budget_mib)*1024*1024,c.economy.blocked_retry_ns);
    if(!c.orders)return false;
    for(uint32_t i=0;i<c.economy.building_count;++i)
        if(c.economy.buildings[i].construction_ns&&c.assets.buildings[i].generation&&!c.assets.site_meshes[i].generation)return false;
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
        ok=content_find_actor(*c.content,s.definition,&index);
        uint64_t appearance=UINT64_MAX;
        if(ok&&s.appearance_count){
            const auto *visual=client_visuals(c.assets);
            const auto *rig=visual?visual_find_actor_rig(*visual,prefab_mesh(*c.content->actors[index])):nullptr;
            ok=rig&&visual_appearance_code(*rig,s,&appearance);
        }
        if(!ok){fprintf(stderr,"Invalid actor spawn appearance: %s\n",s.definition);break;}
        spawns[i]={c.players[s.owner].entity,index,s.x,s.z,s.body_scale,s.appearance_seed,appearance};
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
        if (faction == c.config->local_player && !c.diagnostics.first_actor.generation)
            c.diagnostics.first_actor = entities[i];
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
bool refresh_recruits(Client &c){
    const uint32_t live=actors_stats(c.actors).actors;
    if(live==c.rendered_actors)return true;
    if(live<c.rendered_actors||live>c.config->actor_limit)return false;
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{&c.world.motion,1},{&c.world.scene.visibility,1},&query)!=ecs::ECS_OK)return false;
    uint32_t count=0;ecs::EcsStatus result{};
    while((result=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        if(batch.count>c.config->actor_limit-count)return false;
        memcpy(c.new_actors+count,batch.entities,size_t(batch.count)*sizeof(ecs::EcsEntity));count+=batch.count;
    }
    if(result!=ecs::ECS_END||count!=live-c.rendered_actors)return false;
    // No ECS structural mutation while a query/batch is borrowed.
    for(uint32_t i=0;i<count;++i){
        const auto e=c.new_actors[i];ActorView a_data{};const auto *a=actor(c,e,&a_data);
        if(!a||a->definition>=c.assets.actor_count||a->owner.index>=c.world.max_entities)return false;
        const uint32_t encoded=c.owner_index[a->owner.index];
        if(!encoded||encoded>c.config->player_count||(a->owner != c.players[encoded-1].entity))return false;
        const uint32_t definition=a->definition;
        if(!attach(c,e,c.assets.actors[definition],c.assets.actor_materials[definition],encoded-1)||
           !actor_visual_attach(c.world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.logistics),e))return false;
    }
    c.rendered_actors=live;
    status(c,"Training completed. New workers need real equipment.");
    return true;
}
bool place_site(Client &c,uint32_t definition,float x,float z){
    if(!construction_remaining(c.construction)||definition>=c.assets.building_count||!surveyed(c,x,z))return false;
    ecs::EcsEntity site{};const uint32_t side=c.config->local_player;
    const auto s=construction_place(c.construction,c.players[side].entity,definition,x,z,&site);
    if(s!=CONSTRUCTION_OK){snprintf(c.status,sizeof(c.status),"Construction placement rejected (%u).",unsigned(s));return false;}
    if(!attach(c,site,c.assets.site_meshes[definition],c.assets.site_materials[definition],side)){
        c.failed=true;return false;
    }
    c.pending_sites[c.pending_count++]=site;c.build_definition=UINT32_MAX;
    choose_building(c,site);status(c,"Site placed. Select workers, right-click deposits to supply it.");return true;
}
bool refresh_sites(Client &c){
    for(uint32_t i=0;i<c.pending_count;){
        const auto e=c.pending_sites[i];BuildingView b_data{};const auto *b=owned_building(c,e,&b_data);
        if(!b)return false;
        if(!b->finished){++i;continue;}
        auto *draw=static_cast<r3::MeshRenderer *>(ecs::ecs_get(c.world.ecs,e,c.render_ids.mesh));
        const auto mesh=c.assets.buildings[b->definition],material=c.assets.building_materials[b->definition];
        if(mesh.generation){if(!draw)return false;draw->mesh=mesh;draw->material=material;}
        else if(draw){
            // A nonvisual final prefab need not keep its temporary scaffold.
            if(ecs::ecs_has(c.world.ecs,e,c.lod_id)&&ecs::ecs_remove(c.world.ecs,e,c.lod_id)!=ecs::ECS_OK)return false;
            if(ecs::ecs_remove(c.world.ecs,e,c.render_ids.mesh)!=ecs::ECS_OK)return false;
        }
        c.pending_sites[i]=c.pending_sites[--c.pending_count];
        status(c,"Construction completed. Select the facility and start a recipe.");
    }
    return true;
}
} // namespace veingine::examples::veinbash::client
