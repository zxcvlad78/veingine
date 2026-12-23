#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include "client/audio/audio.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/world/map.hpp"
#include "veingine/animation/player.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
bool smoke_audio_contact_timing(Client &c,const ClientAudioStats &before){
    const auto now=client_audio_stats(c.audio);
    uint64_t extracts{},pickups{},drops{},steps{},contacts{};
    bool valid=true;const auto tick=logistics_tick_id(c.match->logistics);
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &actor,const scene::Transform &pos){
        if(!valid||world_health(c.match->world,e)<=0||!surveyed(c,pos.translation.x,pos.translation.z))return;
        uint32_t feet{};if(actor_visual_footfalls(c.present,c.actor_visual_ids,e,&feet))steps+=feet;
        LogisticsTask task{};
        if(!logistics_task(c.match->logistics,e,&task)||task.commit.tick!=tick||!task.commit.amount)return;
        if(actor.definition>=c.assets.actor_count){valid=false;return;}
        const auto &skin=c.assets.skins[actor.definition];
        uint32_t clip=skin.handle_clip;double contact=skin.pickup_contact*skin.handle_clip_seconds;
        if(task.commit.kind==LOGISTICS_COMMIT_EXTRACT){
            ++extracts;
            if(task.deposit_index>=c.match->economy.deposit_count){valid=false;return;}
            const auto tool=c.match->economy.deposits[task.deposit_index].required_tool;
            if(tool!=inventory_no_tool){
                const auto *eq=actor_equipped_work_visual(skin,logistics_inventory(c.match->logistics),e,tool);
                if(!eq){valid=false;return;}
                clip=eq->work_clip;contact=eq->work_contact*eq->work_clip_seconds;
            }
        }else if(task.commit.kind==LOGISTICS_COMMIT_PICKUP)++pickups;
        else if(task.commit.kind==LOGISTICS_COMMIT_DROP){++drops;contact=skin.drop_contact*skin.handle_clip_seconds;}
        else{valid=false;return;}
        const auto *player=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,e),c.actor_visual_ids.animation));
        if(!player||!player->ready||player->clip!=clip||fabs(player->time-contact)>1e-5){
            fprintf(stderr,"Contact timing: clip %u expected %u, time %.6f expected %.6f\n",player?player->clip:UINT32_MAX,clip,player?player->time:-1.,contact);
            valid=false;return;
        }
        ++contacts;
    });
    if(!valid||now.extractions-before.extractions!=extracts||now.pickups-before.pickups!=pickups||
       now.drops-before.drops!=drops||now.footsteps-before.footsteps!=steps)return false;
    c.diagnostics.audio_contacts+=contacts;c.diagnostics.audio_footfalls+=steps;return true;
}
bool smoke_tick(Client &c,uint64_t step_ns){
    if(c.visible_smoke){
        SDL_Event event{};
        while(SDL_PollEvent(&event))if(event.type==SDL_EVENT_QUIT||event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED||
                                       event.type==SDL_EVENT_WINDOW_MINIMIZED){c.running=false;return false;}
    }
    loop::LoopTick tick{};tick.step_ns=step_ns;
    if(!fixed(&c,&tick))return false;
    if(c.diagnostics.work_capture_prefix){
        ecs::EcsEntity subject{};uint32_t clip{};
        visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){
            if(subject.generation||a.definition>=c.assets.actor_count)return;
            const auto &skin=c.assets.skins[a.definition];
            const auto *player=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,e),c.actor_visual_ids.animation));
            const auto *pose=static_cast<const r3::SkinRenderer *>(ecs::ecs_get_const(c.present.ecs,actor_visual_body(c.present,c.actor_visual_ids,e),c.render_ids.skin));
            if(!player||!pose||!player->ready||player->clip>=64||player->clip==skin.idle_clip||player->clip==skin.move_clip||
               player->time<.3||pose->frame_a==pose->frame_b||(c.diagnostics.captured_work_clips&(1ULL<<player->clip)))return;
            subject=e;clip=player->clip;
        });
        if(subject.generation){
            const auto *at=local(c,subject);char path[1024]{};
            const int n=snprintf(path,sizeof(path),"%s-%u.bmp",c.diagnostics.work_capture_prefix,clip+1);
            if(!at||n<0||size_t(n)>=sizeof(path))return false;
            const float ox=c.cx,oz=c.cz,oh=c.height;
            c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
            const bool ok=draw(&c,nullptr)&&capture(c,path);
            c.cx=ox;c.cz=oz;c.height=oh;c.view_valid=camera(c);
            if(!ok||!c.view_valid)return false;
            c.diagnostics.captured_work_clips|=1ULL<<clip;
            printf("Veinbash work animation: actual ECS clip %u, real OpenGL frame PASS\n",clip+1);
        }
    }
    return true;
}
// Use only genuine SDL input and current authored map geometry. This smoke
// runs separately from economy/combat scenes because it changes unit location.
// Diagnostic player orders, not a second movement implementation. Prefer
// reachable non-road ground and keep every actual storage access clear.
bool smoke_park(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,float avoid_x,float avoid_z,float clearance,uint64_t step_ns){
    ActorView a_data{};const auto *a=actor(c,worker,&a_data);const auto *position=local(c,worker);
    if(!a||!position)return false;
    const auto original=position->translation;
    const float radius=actor_collision_radius(c.match->world,worker),cell=map_cell_size(c.match->world.map);
    constexpr int ring=5;struct Candidate{float x,z,distance;uint16_t cost;uint32_t key;};
    Candidate options[(ring*2+1)*(ring*2+1)]{};uint32_t count=0;
    for(int dz=-ring;dz<=ring;++dz)for(int dx=-ring;dx<=ring;++dx){
        uint32_t key{};float x{},z{};uint16_t cost{};
        if(!map_world_to_cell(c.match->world.map,avoid_x+dx*cell,avoid_z+dz*cell,&key)||
           !map_cell_center(c.match->world.map,key,&x,&z)||!map_cell_cost(c.match->world.map,key,&cost)||!cost||
           hypotf(x-avoid_x,z-avoid_z)<clearance+radius||
           !map_footprint_clear(c.match->world.map,x,z,2*radius,2*radius))continue;
        bool occupied=false;
        visit_actors(c,[&](ecs::EcsEntity e,const ActorView &,const scene::Transform &t){
            if((e != worker)&&hypotf(x-t.translation.x,z-t.translation.z)<radius+actor_collision_radius(c.match->world,e)+cell*.5f)occupied=true;
        });
        visit_buildings(c,[&](ecs::EcsEntity e,const BuildingView &other,const scene::Transform &){
            LogisticsAccess p{};
            if((other.owner == owner)&&logistics_building_access(c.match->logistics,owner,e,&p)&&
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
        if(actors_move(c.match->actors,owner,&worker,1,options[i].x,options[i].z)!=ACTORS_OK)continue;
        for(uint64_t j=0;j<20000000000ULL/step_ns;++j){
            if(!smoke_tick(c,step_ns))return false;
            const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,worker,c.match->world.movement));
            if(m&&m->state==MOVE_ARRIVED)return actors_stop(c.match->actors,owner,&worker,1)==ACTORS_OK;
            if(!m||m->state==MOVE_BLOCKED||m->state==MOVE_NO_PATH)break;
        }
    }
    actors_stop(c.match->actors,owner,&worker,1);
    return false;
}
bool smoke_clear_access(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity storage,uint64_t step_ns){
    if(!worker.generation)return true;
    LogisticsAccess p{};
    if(!logistics_building_access(c.match->logistics,owner,storage,&p))return false;
    if(smoke_park(c,owner,worker,p.x,p.z,p.range+map_cell_size(c.match->world.map),step_ns))return true;
    fprintf(stderr,"Unable to park previous worker off storage access %.2f %.2f\n",p.x,p.z);
    return false;
}
// Permanent stationary congestion is not magically solved. The scripted RTS
// player may select an idle friendly actor, order it off the blocked corridor,
// and use exactly the same retry API available in the normal UI (L).
bool smoke_clear_traffic(Client &c,ecs::EcsEntity owner,ecs::EcsEntity worker,uint64_t step_ns){
    const auto *p=local(c,worker);if(!p)return false;
    const auto at=p->translation;const float cell=map_cell_size(c.match->world.map);
    ecs::EcsEntity blocker{};float nearest=3*cell;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
        if((e == worker)||(a.owner != owner)||world_health(c.match->world,e)<=0)return;
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,e,c.match->world.movement));
        LogisticsTask task{};
        if(!m||m->route.generation||(logistics_task(c.match->logistics,e,&task)&&task.phase!=LOGISTICS_COMPLETE))return;
        const float distance=hypotf(t.translation.x-at.x,t.translation.z-at.z);
        if(distance<nearest){nearest=distance;blocker=e;}
    });
    if(!blocker.generation)return false;
    if(!smoke_park(c,owner,blocker,at.x,at.z,3*cell,step_ns))return false;
    const auto result=logistics_retry(c.match->logistics,owner,worker);
    printf("Veinbash smoke traffic: moved stationary friendly %u off blocked corridor at %.2f,%.2f; retry status %u\n",
           blocker.index,at.x,at.z,unsigned(result));
    return result==LOGISTICS_OK;
}
bool project_deposit(Client &c,uint32_t i,r3::ScreenPoint3D *point){
    if(!deposit_available(c,i))return false;
    const auto e=logistics_deposit_entity(c.match->logistics,i);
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
} // namespace veingine::examples::veinbash::client
