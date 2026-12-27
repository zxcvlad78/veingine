#include "client/diagnostics/smoke.hpp"
#include "client/app/options.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/render/render.hpp"
#include "client/audio/audio.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/world/map.hpp"
#include "veingine/animation/player.hpp"

namespace veingine::examples::veinbash::client {
namespace {
bool smoke_lod_authoring(const ClientAssets &assets){
    const auto *config=client_visuals(assets);
    if(!config||config->binding_count!=assets.binding_count)return false;
    uint32_t resolved=0,enabled=0;
    for(uint32_t i=0;i<config->binding_count;++i){
        const auto &binding=config->bindings[i];if(!binding.lod_count)continue;
        uint32_t set{};
        if(!client_mesh_lod(assets,assets.binding_meshes[i],&set)||set>=assets.lod_count)return false;
        const auto &native=assets.lod_sets[set];
        if(native.count!=binding.lod_count||native.hysteresis!=binding.lod_hysteresis)return false;
        ++resolved;enabled+=native.hysteresis>0;
    }
    if(resolved!=assets.lod_count)return false;
    printf("Veinbash LOD authoring: %u resolved shared sets, %u optional hysteresis policies, native AssetServer PASS\n",resolved,enabled);
    return true;
}
}
bool smoke_frame(Client &c,const RunOptions &o,uint64_t fixed_ns,uint32_t *frame_count,bool *finished){
    if(!frame_count||!finished)return false;
    *finished=false;auto &frames=*frame_count;bool ok=true;
    if(!c.diagnostics.commanded&&o.ui_capture){
        const auto *site=c.match->players[c.local_player].start;r3::ScreenPoint3D point{};
        if(!project_ground(c,site->x,site->z,&point)){return false;}
        c.mx=point.x;c.my=point.y;
        if(!draw(&c,nullptr)||!capture(c,o.ui_capture)){return false;}
    }
    if (!c.diagnostics.commanded && (!smoke_fog(c)||!smoke_command(c))) {
        fprintf(stderr, "Veinbash smoke command failed: %s\n", c.status);
        return false;
    }
    ActorView a_data{};const auto *a=actor(c,c.diagnostics.first_actor,&a_data);
    const auto *ap=static_cast<const veingine::animation::AnimationPlayer *>(veingine::ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,c.diagnostics.first_actor),c.actor_visual_ids.animation));
    const auto *pose=static_cast<const r3::SkinRenderer *>(veingine::ecs::ecs_get_const(c.present.ecs,actor_visual_body(c.present,c.actor_visual_ids,c.diagnostics.first_actor),c.render_ids.skin));
    if(a&&a->definition<c.assets.actor_count&&ap&&pose&&ap->ready&&
       ap->clip==c.assets.skins[a->definition].move_clip&&pose->frame_a!=pose->frame_b)
        c.diagnostics.skin_animated=true;
    if(o.motion_prefix&&frames>0){
        const uint32_t interval=uint32_t(1000000000ULL/c.match_config->step_ns)/4;
        if(interval&&frames<=3*interval&&frames%interval==0){
            const auto *t=local(c,c.diagnostics.first_actor);char path[1024]{};
            const int n=snprintf(path,sizeof(path),"%s-%u.bmp",o.motion_prefix,frames/interval);
            if(!t||n<0||size_t(n)>=sizeof(path)){return false;}
            const float old_x=c.cx,old_z=c.cz,old_h=c.height;
            c.cx=t->translation.x;c.cz=t->translation.z;c.height=c.config->min_height;
            ok=draw(&c,nullptr)&&capture(c,path);
            c.cx=old_x;c.cz=old_z;c.height=old_h;
            if(!ok||!draw(&c,nullptr))return false;
        }
    }
    if (++frames >= uint32_t(1000000000ULL/c.match_config->step_ns) * 2) {
        auto *t = local(c, c.diagnostics.first_actor);
        auto stats = veingine::renderer3d::render_stats(c.render);
        const float moved =
            t ? hypotf(t->translation.x - c.diagnostics.start_x, t->translation.z - c.diagnostics.start_z) : 0;
        ok = moved > map_cell_size(c.match->world.map) &&
             local_headquarters(c).generation && c.selection.count == 1 &&
             stats.submitted > 4 && c.diagnostics.skin_animated && capture(c, nullptr);
        printf("Veinbash GPU: %u visible ECS meshes, %u draw calls; actor moved %.3fm via real "
               "route; HQ + picking + order %s\n",
               stats.submitted, stats.draw_calls, moved, ok ? "PASS" : "FAIL");
        if(ok){
            ok=o.environment_smoke?smoke_environment(c,fixed_ns,o.environment_capture):o.orders_smoke?smoke_order_fifo(c,fixed_ns,o.orders_capture):o.combat_smoke?smoke_combat(c,fixed_ns):o.crowd_smoke?smoke_crowd(c,fixed_ns,o.cargo_capture):smoke_gather(c,fixed_ns,o.cargo_capture);
            if(ok&&!o.crowd_smoke&&!o.combat_smoke&&!o.orders_smoke&&!o.environment_smoke){
                auto *stock=logistics_inventory(c.match->logistics);
                const auto owner=c.match->players[c.local_player].entity;
                const auto worker=c.selection.entries[0];bool shown{};
                const auto *prefab=world_prefab(c.match->world,worker);ActorView actor{};
                uint32_t slot=UINT32_MAX,item=UINT32_MAX;
                if(prefab&&world_actor_view(c.match->world,worker,&actor)&&actor.definition<c.assets.actor_count){
                    const auto &skin=c.assets.skins[actor.definition];
                    for(uint32_t j=0;j<skin.wearable_count;++j){
                        const auto &w=skin.wearables[j];uint32_t held{};
                        if(w.work_clip!=UINT32_MAX&&inventory_slot_resource(stock,worker,w.slot,&held)&&held==w.resource){
                            slot=w.slot;item=w.resource;break;
                        }
                    }
                }
                // Test the same inventory mutation/runtime skin path, then restore
                // the original equipment before capture and cleanup.
                ok=slot!=UINT32_MAX&&item!=UINT32_MAX&&
                   match_issue(c.match,owner,&worker,1,{ORDER_STOP},false).accepted==1&&
                   actor_visual_equipment_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&shown&&
                   match_unequip_slot(c.match,owner,worker,slot)==INVENTORY_OK&&
                   actor_visual_update(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,double(fixed_ns)*1e-9)&&
                   actor_visual_equipment_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&!shown&&
                   match_equip_slot(c.match,owner,worker,{},slot,item)==INVENTORY_OK&&
                   actor_visual_update(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,double(fixed_ns)*1e-9)&&
                   actor_visual_equipment_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown)&&shown;
                if(ok)puts("Veinbash GPU skinning: actual movement frames + equipped tool hide/restore PASS");
            }
            if(ok&&o.production_smoke){
                ok=smoke_production(c,fixed_ns,o.recruitment_smoke);
                if(!ok)fprintf(stderr,"Production smoke failed: %s\n",c.status);
            }
            if(ok&&o.recruitment_smoke){
                ok=smoke_training(c,fixed_ns);
                if(!ok)fprintf(stderr,"Recruitment smoke failed: %s\n",c.status);
            }
            if(o.capture_hq){const auto *t=local(c,local_headquarters(c));if(t){c.cx=t->translation.x;c.cz=t->translation.z;}}
            else if(o.capture_focus&&c.selection.count){const auto *t=local(c,c.selection.entries[0]);if(t){c.cx=t->translation.x;c.cz=t->translation.z;}}
            if(o.capture_height>0)c.height=o.capture_height;
            ok=ok&&draw(&c,nullptr)&&(o.environment_smoke||smoke_fog(c))&&capture(c,o.capture_path);
            if(ok&&c.assets.lod_count){
                printf("Veinbash LOD: %u/%u reduced; %llu -> %llu managed triangles (all LOD entities)\n",
                       c.lod_stats.reduced,c.lod_stats.entities,
                       (unsigned long long)c.lod_stats.base_triangles,(unsigned long long)c.lod_stats.selected_triangles);
                ok=c.lod_stats.entities>0&&c.lod_stats.selected_triangles<=c.lod_stats.base_triangles&&smoke_lod_authoring(c.assets);
            }
            if(ok){
                const auto color=r3::render_stats(c.render),shadow=r3::shadow_stats(c.shadow);
                printf("Veinbash GPU geometry: %llu color, %llu shadow submitted triangles\n",
                       (unsigned long long)color.triangles,(unsigned long long)shadow.triangles);
                printf("Veinbash asset lookups: color mesh=%llu material=%llu resolved=%llu dependencies=%llu palette=%llu; shadow mesh=%llu material=%llu resolved=%llu dependencies=%llu palette=%llu\n",
                    (unsigned long long)color.mesh_lookups,(unsigned long long)color.material_lookups,
                    (unsigned long long)color.material_resolutions,(unsigned long long)color.material_dependency_lookups,
                    (unsigned long long)color.palette_lookups,(unsigned long long)shadow.mesh_lookups,
                    (unsigned long long)shadow.material_lookups,(unsigned long long)shadow.material_resolutions,
                    (unsigned long long)shadow.material_dependency_lookups,(unsigned long long)shadow.palette_lookups);
            }
        }
        *finished=true;return ok;
    }
    return ok;
}
bool smoke_finish(Client &c,const RunOptions &o){
    bool ok=true;
    const auto actual_audio=client_audio_stats(c.audio);
    ok=c.diagnostics.audio_footfalls>0&&((o.environment_smoke||o.orders_smoke||o.combat_smoke)||c.diagnostics.audio_contacts>0);
    printf("Veinbash audio timing: %llu rig stance contacts, %llu actual transfer poses, %llu path/%llu ground/%llu bridge, %s\n",
        (unsigned long long)c.diagnostics.audio_footfalls,(unsigned long long)c.diagnostics.audio_contacts,
        (unsigned long long)actual_audio.path_footsteps,(unsigned long long)actual_audio.ground_footsteps,
        (unsigned long long)actual_audio.bridge_footsteps,ok?"PASS":"FAIL");
    const uint64_t period = (1000000000ULL + c.settings.foreground - 1) / c.settings.foreground;
    ok = ok && c.diagnostics.paced_draws > 1 && c.diagnostics.min_draw_interval_ns >= period;
    printf("Veinbash frame pacing: %u draw starts, minimum %.3f ms (cap %u FPS) %s\n",
           c.diagnostics.paced_draws, double(c.diagnostics.min_draw_interval_ns) * 1e-6,
           c.settings.foreground, ok ? "PASS" : "FAIL");
    return ok;
}
} // namespace veingine::examples::veinbash::client
