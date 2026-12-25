#include "view.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/animation/rig.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "simulation/actors/actors.hpp"
#include "presentation/surface/terrain.hpp"
#include "presentation/surface/water.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace {
bool spawn(View &v,assets::AssetHandle mesh,assets::AssetHandle material,const scene::Transform &pose,ecs::EcsEntity *out){
    if(!mesh.generation||ecs::ecs_spawn(v.ecs,{&v.ids.mesh,1},out)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw{};draw.mesh=mesh;draw.material=material;
    return ecs::ecs_set(v.ecs,*out,v.ids.mesh,&draw)==ecs::ECS_OK&&ecs::ecs_set(v.ecs,*out,v.ids.scene.local,&pose)==ecs::ECS_OK;
}
struct ProjectedVisualRead {const server::Projection *projection;const server::ProjectedEntity *actor;};
bool projected_slot(void *context,uint32_t slot,uint32_t *resource){
    const auto &read=*static_cast<const ProjectedVisualRead *>(context);
    return server::projection_equipped_resource(*read.projection,*read.actor,slot,resource);
}
bool attach(View &v,const server::Projection &p,const server::ProjectedEntity &a,uint32_t definition,ecs::EcsEntity *e){
    auto &assets=v.assets->client;const auto *cfg=client_config(assets);
    const auto mesh=a.building?(a.finished?assets.buildings[definition]:assets.site_meshes[definition]):assets.actors[definition];
    const auto material=a.building?(a.finished?assets.building_materials[definition]:assets.site_materials[definition]):assets.actor_materials[definition];
    r3::MeshRenderer draw{};draw.mesh=mesh;draw.material=material;
    if(!mesh.generation||a.render.player>=cfg->color_count)return false;
    memcpy(draw.team_color,cfg->player_colors[a.render.player].tint,sizeof(draw.team_color));
    if(a.building||!assets.skins[definition].rig.generation)
        return spawn(v,mesh,material,a.transform,e)&&ecs::ecs_set(v.ecs,*e,v.ids.mesh,&draw)==ecs::ECS_OK;
    if(ecs::ecs_spawn(v.ecs,{&v.ids.scene.local,1},e)!=ecs::ECS_OK)return false;
    ProjectedVisualRead source{&p,&a};
    if(ecs::ecs_set(v.ecs,*e,v.ids.scene.local,&a.transform)==ecs::ECS_OK&&
       actor_visual_attach_proxy(v.ecs,v.ids,v.visual,assets,*e,definition,a.appearance_code,a.transform,draw,{&source,projected_slot,actor_visual_cargo_asset(assets.skins[definition],a.action.cargo)},true))return true;
    ecs::ecs_despawn(v.ecs,*e);return false;
}
bool destroy_proxy(View &v,const Proxy &p){
    return (!p.rigged||actor_visual_detach_proxy(v.ecs,v.visual,p.entity))&&ecs::ecs_despawn(v.ecs,p.entity)==ecs::ECS_OK;
}
bool pose_camera(View &v){
    const auto *cfg=client_config(v.assets->client);const auto *c=client_content(v.assets->client);
    float h{};if(!terrain_sample(c->terrain,v.x,v.z,&h))return false;
    v.view={{v.x,h+v.height,v.z+v.height/tanf(cfg->camera_pitch)},{v.x,h,v.z},{0,1,0},cfg->camera_fov,float(v.pw)/v.ph,.15f,4*fmaxf(c->map_width,c->map_depth)+cfg->max_height*3};
    if(!r3::camera3d_matrix(&v.vp,v.view))return false;
    scene::Transform pose{};pose.translation={v.view.eye.x,v.view.eye.y,v.view.eye.z};
    pose.rotation={-sinf(cfg->camera_pitch*.5f),0,0,cosf(cfg->camera_pitch*.5f)};
    const r3::Camera3D camera{v.view.vertical_fov,v.view.aspect,v.view.near_plane,v.view.far_plane};
    return ecs::ecs_set(v.ecs,v.camera,v.ids.scene.local,&pose)==ecs::ECS_OK&&ecs::ecs_set(v.ecs,v.camera,v.ids.camera,&camera)==ecs::ECS_OK;
}
}
bool view_open(View *v,Assets *a){
    if(!v||!a)return false;
    v->assets=a;
    const auto *cfg=client_config(a->client);const auto *c=client_content(a->client);
    uint32_t ignored{};const auto *match=client_match_config(a->client);
    v->environment=static_cast<const EnvironmentConfig *>(assets::asset_get(a->client.server,a->client.environment,a->client.environment_type));
    if(!cfg||!c||!match||!v->environment||!client_view_bind(*cfg,*match,&ignored))return false;
    // Every projected root costs one entity; only the authored live actor
    // budget can add rig children. No remote corpse bodies are projected.
    const uint32_t parts=actor_visual_world_capacity(a->client);
    const uint32_t actors=match->actors.max_actors<server::projection_limit?match->actors.max_actors:server::projection_limit;
    const uint32_t deposits=a->client.deposit_count<server::projection_deposit_limit?a->client.deposit_count:server::projection_deposit_limit;
    constexpr uint32_t terrain_entities=1,camera_entities=1,light_entities=1;
    const uint64_t skins64=parts?uint64_t(actors)*(parts-1):0;
    const uint64_t required=terrain_entities+camera_entities+light_entities+uint64_t(a->client.water_mesh.generation!=0)+
        server::projection_limit+skins64+deposits;
    const auto limits=cfg->presentation_limits;
    if(!parts||!actors||required>limits.max_entities||skins64>UINT32_MAX)return false;
    const uint32_t limit=uint32_t(required),skins=uint32_t(skins64);
    size_t unused{};
    if(!server::fog_projection_size(c->terrain.columns,c->terrain.rows,&v->fog_cell_count,&unused))return false;
    v->fog_pixels=static_cast<uint8_t *>(malloc(v->fog_cell_count));
    v->deposit_seen=static_cast<uint8_t *>(calloc(a->client.deposit_count,1));
    if(!v->fog_pixels||(a->client.deposit_count&&!v->deposit_seen))return false;
    memset(v->fog_pixels,UINT8_MAX,v->fog_cell_count);
    if(!graphics::texture_create(&v->fog_texture,int(c->terrain.columns),int(c->terrain.rows),graphics::TextureFormat::mask8,graphics::TextureFilter::linear,v->fog_pixels,&v->error))return false;
    v->ecs=ecs::ecs_create({limit,limits.max_components,limits.max_archetypes});
    scene::SceneComponents scene{};
    if(!v->ecs||scene::scene_register(v->ecs,&scene)!=ecs::ECS_OK||r3::render_register(v->ecs,scene,&v->ids)!=ecs::ECS_OK||!actor_visual_register_proxy(v->ecs,&v->visual))return false;
    v->hierarchy=scene::hierarchy_create(limit);
    v->render=r3::render_create(limit,a->client.server,a->client.mesh_type,a->client.texture_type,a->client.material_type,skins);
    v->shadow=r3::shadow_create(limit,int(cfg->shadow_resolution),a->client.server,a->client.mesh_type,a->client.texture_type,&v->error,a->client.material_type,skins);
    v->post=r3::post_create(&v->error);
    if(!v->hierarchy||!v->render||!v->shadow||!v->post||!r3::lit_program_create(&v->lit,&v->error))return false;
    ecs::EcsEntity terrain{};
    if(!spawn(*v,a->client.terrain,a->client.terrain_material,{},&terrain))return false;
    if(a->client.water_mesh.generation&&!spawn(*v,a->client.water_mesh,a->client.water_material,{},&terrain))return false;
    if(ecs::ecs_spawn(v->ecs,{&v->ids.camera,1},&v->camera)!=ecs::ECS_OK||
       ecs::ecs_spawn(v->ecs,{&v->ids.light,1},&v->light)!=ecs::ECS_OK)return false;
    v->height=cfg->camera_height;
    SDL_SetWindowMinimumSize(a->window.handle,client_min_window_width,client_min_window_height);
    // No synthetic initial weather: the first actual authority snapshot
    // provides the only light, wind, fog and rain sample.
    return client_portrait_create(&v->portrait,a->client,cfg->portrait,&v->error)&&client_weather_fx_create(&v->rain_fx,&v->error)&&selection_rings_create(&v->rings,&v->error)&&hud_open(&v->hud,a->client,&v->error);
}
void view_close(View *v){
    if(!v)return;
    hud_close(&v->hud);client_portrait_destroy(&v->portrait);client_weather_fx_destroy(&v->rain_fx);selection_rings_destroy(&v->rings);graphics::texture_destroy(&v->fog_texture);free(v->fog_pixels);free(v->deposit_seen);
    graphics::target_destroy(&v->hdr);r3::lit_program_destroy(&v->lit);r3::post_destroy(v->post);
    r3::shadow_destroy(v->shadow);r3::render_destroy(v->render);scene::hierarchy_destroy(v->hierarchy);ecs::ecs_destroy(v->ecs);*v={};
}
bool view_sync(View &v,const server::Projection &p){
    if(p.ordinal==v.ordinal)return true;
    const auto *c=client_content(v.assets->client);const auto *cfg=client_match_config(v.assets->client);
    if(!c||!cfg||!v.environment||!environment_sample_valid(p.environment)||p.fog.columns!=c->terrain.columns||p.fog.rows!=c->terrain.rows||!p.fog.revision)return false;
    const auto &assets=v.assets->client;const auto *style=client_config(assets);
    r3::DirectionalLight light{};scene::Transform sun{};EnvironmentDrawSettings draw{};
    if(!style||!environment_light_view(*style,p.environment,&light,&sun)||!environment_draw_settings(*style,*v.environment,p.environment,&draw))return false;
    if(assets.deposit_count)memset(v.deposit_seen,0,assets.deposit_count);
    for(uint32_t i=0;i<p.deposit_count;++i){
        const auto &d=p.deposits[i].render;
        if(d.deposit>=assets.deposit_count||d.resource>=c->resource_count||v.deposit_seen[d.deposit]||
           (!assets.deposit_meshes[d.deposit].generation&&assets.deposit_materials[d.deposit].generation))return false;
        v.deposit_seen[d.deposit]=1;
    }
    uint32_t definition[server::projection_limit]{};
    // Validate every incoming authored key and owner ordinal before presentation mutation.
    for(uint32_t i=0;i<p.count;++i){
        const auto &row=p.current[i];
        if(row.render.player>=cfg->player_count||row.building==row.movable||
           !(row.building?content_find_building(*c,row.render.prefab,definition+i):content_find_actor(*c,row.render.prefab,definition+i)))return false;
    }
    const auto *economy=client_economy(assets);
    if(!economy)return false;
    for(uint32_t i=0;i<p.count;++i){
        const auto &row=p.current[i];if(row.building)continue;
        const auto &skin=assets.skins[definition[i]];
        if(skin.rig.generation&&(skin.cosmetic_count?row.appearance_code>=skin.cosmetic_combinations:row.appearance_code!=0))return false;
        if(!actor_action_sample_valid(row.action)||
           (row.action.tool!=inventory_no_item&&row.action.tool>=c->resource_count)||
           (row.action.cargo!=inventory_no_item&&(row.action.cargo>=c->resource_count||!prefab_cargo_visible(*c->resources[row.action.cargo]))))return false;
        uint32_t n{};const auto *equipment=server::projection_equipment_rows(p,row,&n);
        if(n!=row.equipment_count||(n&&!equipment))return false;
        const auto *layout=economy_inventory_layout(*economy,row.render.prefab);
        for(uint32_t j=0;j<n;++j){
            const auto &item=equipment[j];
            if(!layout||item.slot>=layout->slot_count||item.resource>=c->resource_count)return false;
            const auto &slot=layout->slots[item.slot];bool found=false;
            for(uint32_t k=0;k<slot.item_count;++k){uint32_t resource{};
                if(content_find_resource(*c,slot.items[k],&resource)&&resource==item.resource){found=true;break;}
            }
            if(!found)return false;
        }
    }
    uint32_t kept=0,next=0;
    for(uint32_t i=0;i<v.count;++i){
        while(next<p.count&&p.current[next].id<v.proxies[i].id)++next;
        if(next==p.count||p.current[next].id!=v.proxies[i].id){
            if(!destroy_proxy(v,v.proxies[i]))return false;
        }else v.proxies[kept++]=v.proxies[i];
    }
    Proxy updated[server::projection_limit]{};uint32_t existing=0;
    for(uint32_t i=0;i<p.count;++i){
        const auto &row=p.current[i];ecs::EcsEntity e{};MotionTrack motion{};ActionTrack action{};
        if(existing<kept&&v.proxies[existing].id==row.id){
            const auto &proxy=v.proxies[existing++];
            if(proxy.definition!=definition[i]||proxy.building!=row.building)return false; // stable identity must retain prefab/capability
            e=proxy.entity;motion=proxy.motion;action=proxy.action;
            if(proxy.rigged&&proxy.appearance_code!=row.appearance_code){
                if(!destroy_proxy(v,proxy)||!attach(v,p,row,definition[i],&e))return false;
            }
            if(row.building&&proxy.finished!=row.finished){
                auto *draw=static_cast<r3::MeshRenderer *>(ecs::ecs_get(v.ecs,e,v.ids.mesh));
                const auto &assets=v.assets->client;const auto index=definition[i];
                if(!draw)return false;
                draw->mesh=row.finished?assets.buildings[index]:assets.site_meshes[index];
                draw->material=row.finished?assets.building_materials[index]:assets.site_materials[index];
                if(!draw->mesh.generation)return false;
            }
        }else if(!attach(v,p,row,definition[i],&e))return false;
        updated[i]={row.id,e,definition[i],row.building,row.finished,!row.building&&assets.skins[definition[i]].rig.generation!=0,row.appearance_code,motion,action};
    }
    memcpy(v.proxies,updated,p.count*sizeof(Proxy));v.count=p.count;
    if(!v.ordinal)for(uint32_t i=0;i<p.count;++i)if(p.current[i].owned&&p.current[i].movable){v.x=p.current[i].transform.translation.x;v.z=p.current[i].transform.translation.z;break;}
    // Only current, non-depleted, actually projected resources have meshes.
    // Unknown/explored cells never retain current resource quantity or display
    // an inferred static deposit from the authored map.
    auto active=[&](const server::ProjectedDeposit &d){return d.render.remaining&&assets.deposit_meshes[d.render.deposit].generation;};
    kept=0;next=0;
    for(uint32_t i=0;i<v.deposit_count;++i){
        while(next<p.deposit_count&&p.deposits[next].id<v.deposits[i].id)++next;
        if(next==p.deposit_count||p.deposits[next].id!=v.deposits[i].id||!active(p.deposits[next])){
            if(ecs::ecs_despawn(v.ecs,v.deposits[i].entity)!=ecs::ECS_OK)return false;
        }else v.deposits[kept++]=v.deposits[i];
    }
    DepositProxy updated_deposits[server::projection_deposit_limit]{};uint32_t used=0;existing=0;
    for(uint32_t i=0;i<p.deposit_count;++i){
        const auto &row=p.deposits[i];if(!active(row))continue;
        ecs::EcsEntity e{};
        if(existing<kept&&v.deposits[existing].id==row.id){
            const auto &old=v.deposits[existing++];
            if(old.ordinal!=row.render.deposit)return false;
            e=old.entity;
            if(ecs::ecs_set(v.ecs,e,v.ids.scene.local,&row.transform)!=ecs::ECS_OK)return false;
        }else if(!spawn(v,assets.deposit_meshes[row.render.deposit],assets.deposit_materials[row.render.deposit],row.transform,&e))return false;
        updated_deposits[used++]={row.id,e,row.render.deposit};
    }
    memcpy(v.deposits,updated_deposits,used*sizeof(DepositProxy));v.deposit_count=used;
    if(p.fog.revision!=v.fog_revision){
        const uint8_t memory=uint8_t(lroundf(style->fog_memory_darkness*UINT8_MAX));
        for(size_t i=0;i<v.fog_cell_count;++i){const auto cell=server::projection_fog_at(p,uint32_t(i));v.fog_pixels[i]=cell==FOG_UNKNOWN?UINT8_MAX:cell==FOG_EXPLORED?memory:0;}
        if(!graphics::texture_update(v.fog_texture,v.fog_pixels,v.fog_cell_count,&v.error))return false;
        v.fog_revision=p.fog.revision;
    }
    if(ecs::ecs_set(v.ecs,v.light,v.ids.light,&light)!=ecs::ECS_OK||
       ecs::ecs_set(v.ecs,v.light,v.ids.scene.local,&sun)!=ecs::ECS_OK)return false;
    v.draw_weather=draw;v.ordinal=p.ordinal;return true;
}
bool view_draw(View &v,const server::RemoteService *remote,uint64_t now,double seconds,uint64_t selection,uint64_t deposit,bool probe){
    auto &assets=v.assets->client;const auto *cfg=client_config(assets);
    const auto *snapshot=server::remote_projection(remote);const auto *content=client_content(assets);
    if(!snapshot||snapshot->count!=v.count||snapshot->ordinal!=v.ordinal||snapshot->fog.revision!=v.fog_revision)return false;
    const double dt=v.last_visual_ms&&now>v.last_visual_ms?double(now-v.last_visual_ms)/1000:0;
    for(uint32_t i=0;i<v.count;++i){
        auto &proxy=v.proxies[i];scene::Transform pose{};
        if(!motion_present(proxy.motion,remote,proxy.id,now,&pose)||
           ecs::ecs_set(v.ecs,proxy.entity,v.ids.scene.local,&pose)!=ecs::ECS_OK)return false;
        const auto &row=snapshot->current[i];ProjectedVisualRead read{snapshot,&row};
        if(proxy.rigged&&dt>0){
            ActorActionSample action{};
            if(!action_present(proxy.action,row.action,snapshot->ordinal,now,server::remote_interpolation_ms(remote),&action))return false;
            const bool stationary=action.kind!=ACTOR_ACTION_IDLE&&!proxy.motion.sequence;
            if(!actor_visual_update_proxy(v.ecs,v.ids,v.visual,assets,proxy.entity,pose,dt,
                   {&read,projected_slot,actor_visual_cargo_asset(assets.skins[proxy.definition],row.action.cargo)},action,stationary))return false;
        }
    }
    if(!platform::window_sizes(v.assets->window,&v.w,&v.h,&v.pw,&v.ph)||v.pw<=0||v.ph<=0||
       !pose_camera(v)||scene::hierarchy_update(v.hierarchy,v.ecs,v.ids.scene)!=scene::HIERARCHY_OK)return false;
    v.last_visual_ms=now;
    // Shared authored motion/work clips and carried props reflect the visible
    // authoritative sample; phase interpolation never extrapolates.
    if(v.hdr.width!=v.pw||v.hdr.height!=v.ph){
        graphics::RenderTarget target{};
        if(!graphics::target_create(&target,v.pw,v.ph,graphics::TargetColorFormat::rgba16f,true,graphics::TextureFilter::nearest,&v.error))return false;
        graphics::target_destroy(&v.hdr);v.hdr=target;
    }
    graphics::target_bind(&v.hdr);glViewport(0,0,v.pw,v.ph);glEnable(GL_DEPTH_TEST);glEnable(GL_CULL_FACE);glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);glDisable(GL_FRAMEBUFFER_SRGB);glDepthMask(GL_TRUE);
    glClearColor(v.draw_weather.clear[0],v.draw_weather.clear[1],v.draw_weather.clear[2],1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    const r3::ShadowView sv{{v.x,v.view.target.y,v.z},cfg->shadow_extent,cfg->shadow_extent,cfg->shadow_depth,cfg->shadow_bias,true};
    if(!r3::shadow_draw(v.shadow,v.ecs,v.ids,v.light,sv,&v.error,seconds,&v.draw_weather.wind))return false;
    auto shadow=*r3::shadow_result(v.shadow);shadow.pcf_radius=cfg->shadow_pcf;
    if(!r3::render_draw(v.render,v.ecs,v.ids,v.camera,v.light,v.lit,&shadow,&v.error,seconds,&v.draw_weather.wind))return false;
    selection_rings_begin(&v.rings);
    if(const auto *row=server::projection_find(*snapshot,selection);row&&row->owned&&row->movable){
        const uint32_t i=uint32_t(row-snapshot->current);const auto *pose=view_presented_pose(v,*snapshot,i);
        if(pose){
            const auto &def=*content->actors[v.proxies[i].definition];
            const float radius=actor_collision_radius(def,fmaxf(pose->scale.x,pose->scale.z))+cfg->selection_ring_padding;
            if(isfinite(radius)&&!selection_rings_add(&v.rings,content->terrain,v.vp,float(v.w),float(v.h),pose->translation.x,pose->translation.z,radius,cfg->selection_ring_width,cfg->colors.ui_valid))return false;
        }
    }
    if(const auto *row=server::projection_find_deposit(*snapshot,deposit);row&&row->render.remaining){
        float radius=cfg->selection_ring_padding;
        const auto *mesh=static_cast<const r3::Mesh3D *>(assets::asset_get(assets.server,assets.deposit_meshes[row->render.deposit],assets.mesh_type));
        r3::Bounds3D bounds{};scene::Matrix4 matrix{};
        if(mesh&&mesh->has_bounds&&scene::transform_matrix(row->transform,&matrix)&&r3::bounds_transform(&bounds,mesh->bounds,matrix.values))
            radius+=fmaxf(bounds.max[0]-bounds.min[0],bounds.max[2]-bounds.min[2])*.5f;
        const auto &t=row->transform.translation;
        if(!selection_rings_add(&v.rings,content->terrain,v.vp,float(v.w),float(v.h),t.x,t.z,radius,cfg->selection_ring_width,cfg->colors.ui_accent))return false;
    }
    if(!selection_rings_draw(&v.rings,v.lit,v.vp,&v.error,probe))return false;
    const auto &weather=snapshot->environment;
    if(!client_weather_fx_draw(&v.rain_fx,v.draw_weather.rain,v.vp,v.view,weather.rain,weather.wind,weather.wind_direction,seconds,&v.error))return false;
    r3::Matrix4 projection{};
    r3::GroundMask fog{v.fog_texture,{},-content->map_width*.5f,-content->map_depth*.5f,content->map_width,content->map_depth};
    if(!r3::view_look_at(&fog.view,v.view.eye,v.view.target,v.view.up))return false;
    const r3::PostSettings post{cfg->exposure,cfg->ao_radius,cfg->ao_strength,cfg->ao_bias,cfg->ao_samples,&fog};
    graphics::target_bind(nullptr);
    return r3::projection_perspective(&projection,v.view.vertical_fov,v.view.aspect,v.view.near_plane,v.view.far_plane)&&
        r3::post_draw(v.post,v.hdr,nullptr,v.pw,v.ph,projection,post,&v.error);
}
static const Proxy *portrait_subject(const View &v,const server::Projection &p,uint64_t selection){
    if(!selection||v.ordinal!=p.ordinal)return nullptr;
    const auto *row=server::projection_find(p,selection);
    if(!row||!row->owned)return nullptr;
    const auto i=uint32_t(row-p.current);
    return i<v.count&&v.proxies[i].id==selection?&v.proxies[i]:nullptr;
}
bool view_portrait(View &v,const server::Projection &p,uint64_t selection,uint64_t now_ns,double visual_seconds){
    const auto *subject=portrait_subject(v,p,selection);
    const auto source=subject?subject->entity:ecs::EcsEntity{};
    return client_portrait_draw_proxy(&v.portrait,v.ecs,v.ids,v.visual,v.assets->client,v.visual.lod,v.lit,v.post,
        source,source,subject&&!subject->building,now_ns,visual_seconds,&v.error);
}
uint32_t view_portrait_texture(const View &v,const server::Projection &p,uint64_t selection){
    const auto *subject=portrait_subject(v,p,selection);
    return subject?client_portrait_texture(&v.portrait,subject->entity):0;
}
bool view_portrait_readback(View &v,void *pixels,size_t capacity){
    if(!v.portrait.head.ready)return false;
    GLint read{};glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,v.portrait.head.display.framebuffer);
    const bool ok=graphics::read_rgba({0,0,v.portrait.head.display.width,v.portrait.head.display.height},pixels,capacity,&v.error);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read));return ok;
}
bool view_visual_stats(View &v,const server::Projection &p,uint64_t actor,ActorVisualStats *out){
    const auto *row=server::projection_find(p,actor);if(!row||!out||p.ordinal!=v.ordinal)return false;
    const auto index=uint32_t(row-p.current);if(index>=v.count||v.proxies[index].id!=actor)return false;
    const auto &proxy=v.proxies[index];if(!proxy.rigged){*out={};return true;}
    ProjectedVisualRead source{&p,row};
    return actor_visual_proxy_stats(v.ecs,v.ids,v.visual,v.assets->client,proxy.entity,{&source,projected_slot,actor_visual_cargo_asset(v.assets->client.skins[proxy.definition],row->action.cargo)},out);
}
const scene::Transform *view_presented_pose(const View &v,const server::Projection &p,uint32_t i){
    if(v.ordinal!=p.ordinal||i>=p.count||i>=v.count||v.proxies[i].id!=p.current[i].id)return nullptr;
    return static_cast<const scene::Transform *>(ecs::ecs_get_const(v.ecs,v.proxies[i].entity,v.ids.scene.local));
}
uint64_t view_pick(const View &v,const server::Projection &p,float x,float y,bool hostile){
    const auto *cfg=client_config(v.assets->client);float best=cfg->pick_radius*cfg->pick_radius;uint64_t id{};
    for(uint32_t i=0;i<p.count;++i){
        const auto &a=p.current[i];if(a.owned==hostile||(hostile&&!a.movable))continue;
        const auto *pose=view_presented_pose(v,p,i);
        if(!pose)continue;
        const auto &t=pose->translation;
        r3::ScreenPoint3D s{};if(!r3::project3d(&s,v.vp,{t.x,t.y,t.z},float(v.w),float(v.h))||s.depth< -1||s.depth>1)continue;
        const float dx=s.x-x,dy=s.y-y,d=dx*dx+dy*dy;if(d<best){best=d;id=a.id;}
    }
    return id;
}
uint64_t view_pick_deposit(const View &v,const server::Projection &p,float x,float y){
    const auto *cfg=client_config(v.assets->client);float best=cfg->pick_radius*cfg->pick_radius;uint64_t id{};
    for(uint32_t i=0;i<p.deposit_count;++i){
        const auto &a=p.deposits[i];if(!a.render.remaining)continue;const auto &t=a.transform.translation;
        r3::ScreenPoint3D s{};if(!r3::project3d(&s,v.vp,{t.x,t.y,t.z},float(v.w),float(v.h))||s.depth< -1||s.depth>1)continue;
        const float dx=s.x-x,dy=s.y-y,d=dx*dx+dy*dy;if(d<best){best=d;id=a.id;}
    }
    return id;
}
bool view_ground(const View &v,float x,float y,float *gx,float *gz){
    r3::Ray3D ray{};if(!r3::camera3d_ray(&ray,v.view,x,y,float(v.w),float(v.h)))return false;
    const float o[]{ray.origin.x,ray.origin.y,ray.origin.z},d[]{ray.direction.x,ray.direction.y,ray.direction.z};double t{};
    if(!world_surface_raycast(client_content(v.assets->client)->terrain,o,d,&t))return false;
    *gx=float(o[0]+d[0]*t);*gz=float(o[2]+d[2]*t);return true;
}
bool view_capture(View &v,const char *path){
    if(!path||v.pw<=0||v.ph<=0||v.pw>INT32_MAX/4||size_t(v.pw)>SIZE_MAX/4/size_t(v.ph))return false;
    const size_t size=size_t(v.pw)*v.ph*4;
    auto *pixels=static_cast<uint8_t *>(malloc(size));bool ok=pixels&&graphics::read_rgba({0,0,v.pw,v.ph},pixels,size,&v.error);
    if(ok){
        size_t distinct=0;for(size_t i=4;i<size;i+=4)if(memcmp(pixels,pixels+i,3))++distinct;
        auto *surface=SDL_CreateSurfaceFrom(v.pw,v.ph,SDL_PIXELFORMAT_RGBA32,pixels,v.pw*4);
        ok=distinct>1000&&surface&&SDL_FlipSurface(surface,SDL_FLIP_VERTICAL)&&SDL_SaveBMP(surface,path);
        if(surface)SDL_DestroySurface(surface);
    }
    free(pixels);return ok;
}
}
