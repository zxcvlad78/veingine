#include "client/app/world_runtime.hpp"
#include "client/render/environment_view.hpp"
#include "client/app/util.hpp"
#include "client/assets/lod.hpp"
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
    return ecs::ecs_add(c.present.ecs,e,c.lod_id,&lod)==ecs::ECS_OK;
}
static r3::MeshRenderer draw_for_faction(const Client &c,assets::AssetHandle mesh,assets::AssetHandle material,uint32_t faction){
    r3::MeshRenderer draw{};
    draw.mesh=mesh;draw.material=material;
    if(faction<c.match_config->player_count)memcpy(draw.team_color,c.config->player_colors[faction].tint,3*sizeof(float));
    return draw;
}
bool attach(Client &c,ecs::EcsEntity authority,assets::AssetHandle mesh,assets::AssetHandle material,uint32_t faction) {
    if(!mesh.generation&&material.generation)return false;
    ecs::EcsEntity proxy{};
    if(presentation_bind(c.present,authority,&proxy)!=ecs::ECS_OK)return false;
    if(!mesh.generation)return true;
    const auto draw=draw_for_faction(c,mesh,material,faction);
    if(ecs::ecs_add(c.present.ecs,proxy,c.render_ids.mesh,&draw)==ecs::ECS_OK&&attach_lod(c,proxy,mesh))return true;
    presentation_unbind(c.present,authority);return false;
}
static bool attach_actor(Client &c,ecs::EcsEntity entity,uint32_t definition,uint32_t faction){
    if(definition>=c.assets.actor_count)return false;
    const auto mesh=c.assets.actors[definition],material=c.assets.actor_materials[definition];
    if(!c.assets.skins[definition].rig.generation){
        if(!attach(c,entity,mesh,material,faction))return false;
        const auto proxy=presentation_proxy(c.present,entity);
        if(ecs::ecs_add(c.present.ecs,proxy,c.actor_visual_ids.actor,nullptr)==ecs::ECS_OK)return true;
        presentation_unbind(c.present,entity);return false;
    }
    ecs::EcsEntity proxy{};
    if(!mesh.generation||presentation_bind(c.present,entity,&proxy)!=ecs::ECS_OK)return false;
    if(ecs::ecs_add(c.present.ecs,proxy,c.actor_visual_ids.actor,nullptr)!=ecs::ECS_OK){
        presentation_unbind(c.present,entity);return false;
    }
    const auto draw=draw_for_faction(c,mesh,material,faction);
    if(actor_visual_attach(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,
                          logistics_inventory(c.match->logistics),entity,draw))return true;
    presentation_unbind(c.present,entity);return false;
}
bool renderable_transform(Client &c,assets::AssetHandle mesh,assets::AssetHandle material,const scene::Transform &t){
    ecs::EcsEntity e{};
    if(ecs::ecs_spawn(c.present.ecs,{&c.render_ids.mesh,1},&e)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw{};draw.mesh=mesh;draw.material=material;
    return ecs::ecs_set(c.present.ecs,e,c.render_ids.mesh,&draw)==ecs::ECS_OK &&
           ecs::ecs_set(c.present.ecs,e,c.present.scene.local,&t)==ecs::ECS_OK && attach_lod(c,e,mesh);
}
bool renderable(Client &c,assets::AssetHandle mesh,assets::AssetHandle material,float x,float z,float scale,bool ground_anchor=true,float yaw=0){
    scene::Transform t{};float elevation{};
    if(ground_anchor&&!map_sample(c.match->world.map,x,z,&elevation))return false;
    t.translation={x,elevation,z};t.scale={scale,scale,scale};
    t.rotation={0,sinf(yaw*.5f),0,cosf(yaw*.5f)};
    return renderable_transform(c,mesh,material,t);
}
PlacementStatus placement_preview(Client &c,uint32_t definition,float x,float z,bool initial){
    return match_check_placement(*c.match,c.match->players[c.local_player].entity,definition,x,z,initial);
}
PlacementChoice snap_placement(Client &c,uint32_t definition,float x,float z,bool initial){
    if(!c.snap_enabled)return {x,z,placement_preview(c,definition,x,z,initial)};
    return match_snap_placement(*c.match,c.match->players[c.local_player].entity,definition,x,z,initial,c.config->placement_snap_radius);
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
    ecs::EcsEntity entity{};
    const auto result=match_place_headquarters(c.match,c.match->players[side].entity,x,z,&entity);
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
    BuildingView b_data{};const auto *b=world_building_view(c.match->world,entity,&b_data);
    if (!b || b->definition >= c.assets.building_count ||
        !attach(c, entity, c.assets.buildings[b->definition], c.assets.building_materials[b->definition], side)) {
        c.failed = true;
        return false; // Authoritative placement succeeded: stop rather than lie about visual state.
    }
    if (side == c.local_player) {
        status(c, "Settlement founded. Select your people and issue movement orders.");
    }
    return true;
}
bool apply_environment(Client &c){
    const auto *sample=environment_sample(c.match->environment);
    if(!sample||!c.config||!c.light.generation)return false;
    r3::DirectionalLight light{};auto *transform=view_local(c,c.light);
    if(!environment_light_view(*c.config,*sample,&light,transform))return false;
    return ecs::ecs_set(c.present.ecs,c.light,c.render_ids.light,&light)==ecs::ECS_OK;
}
bool create_world(Client &c) {
    status(c, "Resolve resident content");
    c.content = client_content(c.assets);
    c.config = client_config(c.assets);
    c.environment_config=static_cast<const EnvironmentConfig *>(assets::asset_get(c.assets.server,c.assets.environment,c.assets.environment_type));
    const auto *raw=client_economy(c.assets);
    char error[512]{};
    c.match_config=client_match_config(c.assets);
    if(!c.content||!c.config||!c.match_config||!c.environment_config||!raw||
       !client_view_bind(*c.config,*c.match_config,&c.local_player))return false;
    const auto &cfg=*c.match_config;
    if(!settings_valid(c.settings,c.config->max_catchup,cfg.step_ns)){fprintf(stderr,"Client frame pacing exceeds match fixed-tick catch-up budget\n");return false;}
    const auto actor_capacity=actor_visual_world_capacity(c.assets);
    if(!actor_capacity)return false;
    const auto capacity=cfg.world.ecs.max_entities;
    ecs::EcsConfig presentation_config{};
    const PresentationAssetCounts counts{actor_capacity,c.assets.deposit_count,c.assets.scenery_count,
        c.assets.bridge_count,client_audio_entity_capacity(c.audio),c.assets.water_mesh.generation!=0};
    if(!client_presentation_config(*c.config,cfg,*c.content,counts,&presentation_config)){
        fprintf(stderr,"Client presentation entity ceiling is insufficient for the loaded map and actor/building limits\n");
        return false;
    }
    fprintf(stdout,"Presentation ECS budget: %u/%u entities (derived/ceiling), %u component types, %u archetypes\n",
        presentation_config.max_entities,c.config->presentation_limits.max_entities,
        presentation_config.max_components,presentation_config.max_archetypes);
    const uint64_t observation_bytes=uint64_t(cfg.actors.max_actors)*sizeof(MatchActorFrame)+uint64_t(capacity)*sizeof(uint32_t);
    status(c,"Create authoritative match");
    if(!c.match)c.match=match_create(c.content,raw,c.environment_config,cfg,{observation_bytes<=SIZE_MAX?size_t(observation_bytes):0},error,sizeof(error));
    if(!c.match){fprintf(stderr,"Match configuration: %s\n",error);return false;}
    if(c.assets.deposit_count!=c.match->economy.deposit_count||!client_bind_regions(c.assets,c.match->world))return false;
    status(c,"Register presentation components and hierarchy");
    // Component and signature budgets are presentation-only. Registration
    // detects insufficient configured capacity independently of the match.
    if(!presentation_create(&c.present,c.match->world.ecs,c.match->world.scene,presentation_config)||
       r3::render_register(c.present.ecs,c.present.scene,&c.render_ids)!=ecs::ECS_OK||
       r3::lod_register(c.present.ecs,c.render_ids,&c.lod_id)!=ecs::ECS_OK||
       !actor_visual_register(c.present,&c.actor_visual_ids,c.lod_id)||
       !ground_view_create(c.ground_view,c.present,client_ground_capacity(cfg,*c.content)))return false;
    fprintf(stdout,"Presentation ECS allocated bytes after registration: %zu\n",ecs::ecs_stats(c.present.ecs).allocated_bytes);
    c.deposit_bounds=static_cast<r3::Bounds3D *>(calloc(c.match->economy.deposit_count,sizeof(r3::Bounds3D)));
    c.deposit_bounds_valid=static_cast<uint8_t *>(calloc(c.match->economy.deposit_count,1));
    c.deposit_seen=static_cast<uint8_t *>(calloc(c.match->economy.deposit_count,1));
    if(c.match->economy.deposit_count&&(!c.deposit_bounds||!c.deposit_bounds_valid||!c.deposit_seen))return false;
    c.pending_sites=static_cast<ecs::EcsEntity *>(calloc(c.match_config->construction_limit,sizeof(ecs::EcsEntity)));
    if(c.match_config->construction_limit&&!c.pending_sites)return false;
    for(uint32_t i=0;i<c.match->economy.building_count;++i)
        if(c.match->economy.buildings[i]->construction_ns&&c.assets.buildings[i].generation&&!c.assets.site_meshes[i].generation)return false;
    for(uint32_t i=0;i<c.match->economy.deposit_count;++i)
        if(!attach(c,logistics_deposit_entity(c.match->logistics,i),c.assets.deposit_meshes[i],c.assets.deposit_materials[i],UINT32_MAX))return false;
    // Actual building entities, not initial HQ or spawn lists. This is the
    // same publication path for new and restored matches.
    auto &world=c.match->world;ecs::EcsQuery buildings{};ecs::EcsBatch batch{};ecs::EcsStatus query_status{};
    if(ecs::ecs_query_begin(world.ecs,{&world.construction_state,1},{},&buildings)!=ecs::ECS_OK)return false;
    while((query_status=ecs::ecs_query_next(&buildings,&batch))==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        const auto entity=batch.entities[i];BuildingView b{};
        if(!world_building_view(world,entity,&b)||b.definition>=c.assets.building_count)return false;
        uint32_t side{};if(!match_player_index(*c.match,b.owner,&side))return false;
        if(!attach(c,entity,b.finished?c.assets.buildings[b.definition]:c.assets.site_meshes[b.definition],
                   b.finished?c.assets.building_materials[b.definition]:c.assets.site_materials[b.definition],side))return false;
        if(!b.finished){if(c.pending_count>=cfg.construction_limit)return false;c.pending_sites[c.pending_count++]=entity;}
    }
    if(query_status!=ecs::ECS_END)return false;
    if(!selection_create(&c.selection,c.match_config->actors.max_actors,c.match->world.max_entities,c.config->group_count))return false;
    c.new_actors=static_cast<ecs::EcsEntity *>(calloc(actor_body_limit(c.match_config->actors),sizeof(ecs::EcsEntity)));
    c.command_members=static_cast<ecs::EcsEntity *>(calloc(c.match_config->actors.max_actors,sizeof(ecs::EcsEntity)));
    c.gather_tools=static_cast<uint8_t *>(calloc(c.content->resource_count,1));
    if(!c.new_actors||!c.command_members||(c.content->resource_count&&!c.gather_tools))return false;
    c.actor_visual_ids.region_dirty=c.new_actors;
    c.actor_visual_ids.region_dirty_capacity=actor_body_limit(c.match_config->actors);
    for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
        const auto tool=c.match->economy.deposits[i].required_tool;
        if(tool==inventory_no_tool)c.gather_no_tool=true;
        else if(tool<c.content->resource_count)c.gather_tools[tool]=1;
    }
    if(!refresh_recruits(c)||!refresh_ground(c))return false;
    for(uint32_t i=0;i<c.rendered_actors;++i)if(world_owner(c.match->world,c.new_actors[i])==c.match->players[c.local_player].entity&&world_motion(c.match->world,c.new_actors[i])){
        c.diagnostics.first_actor=c.new_actors[i];break;
    }
    status(c, "Attach generated terrain mesh");
    if (!renderable(c, c.assets.terrain, c.assets.terrain_material, 0, 0, 1,false))
        return false;
    status(c,"Attach actual water surface and bridge decks");
    if(c.assets.water_mesh.generation&&!renderable(c,c.assets.water_mesh,c.assets.water_material,0,0,1,false))return false;
    const auto *bridges=client_visuals(c.assets);
    if(!bridges||(c.content->terrain.bridge_count&&bridges->bridge_count!=c.content->terrain.bridge_count))return false;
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
        const auto entity=world_map_object(c.match->world,i);
        const char *key=map_object_mesh(*c.content,object);
        if(!entity.generation||(key&&!client_bound_mesh(c.assets,key,&mesh,&material))||
           !attach(c,entity,mesh,material,UINT32_MAX))return false;
    }
    const auto *visual=client_visuals(c.assets);
    if(!visual||visual->scenery_count!=c.assets.scenery_count)return false;
    for(uint32_t i=0;i<visual->scenery_count;++i){
        const auto &s=visual->scenery[i];uint32_t cell{};
        if(!map_world_to_cell(c.match->world.map,s.x,s.z,&cell)||
           !renderable(c,c.assets.scenery_meshes[i],c.assets.scenery_materials[i],s.x,s.z,s.scale,true,s.yaw))return false;
    }
    status(c, "Create camera and directional light");
    if (ecs::ecs_spawn(c.present.ecs, {&c.render_ids.camera, 1}, &c.camera) != ecs::ECS_OK ||
        ecs::ecs_spawn(c.present.ecs, {&c.render_ids.light, 1}, &c.light) != ecs::ECS_OK)
        return false;
    if(!apply_environment(c))return false;
    c.cx = c.match->players[c.local_player].start->x;
    c.cz = c.match->players[c.local_player].start->z;
    c.height = c.config->camera_height;
    return true;
}
bool refresh_ground(Client &c){
    return ground_view_update(c.ground_view,c.present,c.match->world,c.render_ids,c.lod_id,c.assets,
        logistics_inventory(c.match->logistics),[](void *ctx,float x,float z){return surveyed(*static_cast<Client *>(ctx),x,z);},&c);
}
bool refresh_presentation(Client &c){
    // Ground unique item can remain alive after pickup, but loses scene root.
    // Unbind ground proxies before ordinary presentation sync.
    if(!refresh_ground(c)||!presentation_sync(c.present))return false;
    for(uint32_t i=0;i<c.present.retired_count;++i){
        const auto retired=c.present.retired[i];
        const bool actor=ecs::ecs_has(c.present.ecs,retired.proxy,c.actor_visual_ids.actor);
        if((actor&&!c.rendered_actors)||
           !actor_visual_detach(c.present,c.actor_visual_ids,retired.proxy)||
           presentation_unbind(c.present,retired.authority)!=ecs::ECS_OK)return false;
        if(actor)--c.rendered_actors;
    }
    return true;
}
bool refresh_recruits(Client &c){
    const auto stats=actors_stats(c.match->actors);
    const uint32_t bodies=stats.bodies,limit=actor_body_limit(c.match_config->actors);
    if(bodies==c.rendered_actors)return true;
    if(bodies<c.rendered_actors||bodies>limit)return false;
    auto &w=c.match->world;uint32_t count=0;
    auto collect=[&](ecs::EcsComponent component,ecs::EcsTypes excluded){
        ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus result{};
        if(ecs::ecs_query_begin(w.ecs,{&component,1},excluded,&query)!=ecs::ECS_OK)return false;
        while((result=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
            for(uint32_t i=0;i<batch.count;++i){
                if(presentation_proxy(c.present,batch.entities[i]).generation)continue;
                if(count>=limit)return false;
                c.new_actors[count++]=batch.entities[i];
            }
        }
        return result==ecs::ECS_END;
    };
    if(!collect(w.motion,{&w.corpse,1})||!collect(w.corpse,{})||count!=bodies-c.rendered_actors)return false;
    // No ECS structural mutation while a query/batch is borrowed.
    for(uint32_t i=0;i<count;++i){
        const auto e=c.new_actors[i];ActorView a_data{};const auto *a=world_body_view(c.match->world,e,&a_data);
        if(!a||a->definition>=c.assets.actor_count||a->owner.index>=c.match->world.max_entities)return false;
        const uint32_t encoded=c.match->owner_index[a->owner.index];
        if(!encoded||encoded>c.match_config->player_count||(a->owner != c.match->players[encoded-1].entity))return false;
        const uint32_t definition=a->definition;
        if(!attach_actor(c,e,definition,encoded-1))return false;
    }
    c.rendered_actors=bodies;
    status(c,"Training completed. New workers need real equipment.");
    return true;
}
bool place_site(Client &c,uint32_t definition,float x,float z){
    if(!construction_remaining(c.match->construction)||definition>=c.assets.building_count||!surveyed(c,x,z))return false;
    ecs::EcsEntity site{};const uint32_t side=c.local_player;
    const auto s=match_place_site(c.match,c.match->players[side].entity,definition,x,z,&site);
    if(s!=CONSTRUCTION_OK){snprintf(c.status,sizeof(c.status),"Construction placement rejected (%u).",unsigned(s));return false;}
    if(!attach(c,site,c.assets.site_meshes[definition],c.assets.site_materials[definition],side)){
        c.failed=true;return false;
    }
    c.pending_sites[c.pending_count++]=site;c.build_definition=UINT32_MAX;
    choose_building(c,site);status(c,"Site placed. Select workers, right-click deposits to supply it.");return true;
}
bool refresh_sites(Client &c){
    for(uint32_t i=0;i<c.pending_count;){
        const auto e=c.pending_sites[i];
        if(!ecs::ecs_alive(c.match->world.ecs,e)){
            c.pending_sites[i]=c.pending_sites[--c.pending_count];continue;
        }
        BuildingView b_data{};const auto *b=world_building_view(c.match->world,e,&b_data);
        if(!b)return false;
        if(!b->finished){++i;continue;}
        const auto mesh=c.assets.buildings[b->definition],material=c.assets.building_materials[b->definition];
        if(!client_replace_lod_mesh(c.assets,c.present.ecs,presentation_proxy(c.present,e),c.render_ids.mesh,c.lod_id,mesh,material))return false;
        c.pending_sites[i]=c.pending_sites[--c.pending_count];
        status(c,"Construction completed. Select the facility and start a recipe.");
    }
    return true;
}
} // namespace veingine::examples::veinbash::client
