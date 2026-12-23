#include "client/app/runtime.hpp"
#include "client/app/world_runtime.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/input/input.hpp"
#include "client/input/camera_scroll.hpp"
#include "client/app/util.hpp"
#include "client/audio/audio.hpp"
#include "client/render/impact_fx.hpp"
#include "client/diagnostics/smoke.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/world/fog.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "simulation/orders.hpp"
#include "simulation/economy/recruitment.hpp"

namespace veingine::examples::veinbash::client {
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
    if(!client_impact_fx_tick(c.impact_fx,step->step_ns,audible,&c)){
        status(c,"Work particle update failed.");c.failed=true;return false;
    }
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
    const bool *keys=SDL_GetKeyboardState(nullptr);
    const auto flags=SDL_GetWindowFlags(c.window.handle);
    if(flags&SDL_WINDOW_INPUT_FOCUS){
        float x{},y{};
        const auto buttons=SDL_GetMouseState(&x,&y);
        const bool edge=(flags&SDL_WINDOW_MOUSE_FOCUS)&&!c.minimap_drag&&!c.dragging&&
                        !(buttons&(SDL_BUTTON_LMASK|SDL_BUTTON_RMASK));
        const auto direction=camera_scroll(keys[c.keys[CAMERA_LEFT]],keys[c.keys[CAMERA_RIGHT]],
            keys[c.keys[CAMERA_UP]],keys[c.keys[CAMERA_DOWN]],edge,x,y,float(c.w),float(c.h),c.config->edge_pan_pixels);
        if(direction.x||direction.z){
            const float distance=float(frame->delta_ns*1e-9)*c.config->camera_speed;
            pan_to(c,c.cx+distance*direction.x,c.cz+distance*direction.z);
        }
    }
    return !c.failed;
}
} // namespace veingine::examples::veinbash::client
