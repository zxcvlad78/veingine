#include "client/app/runtime.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/inventory_popup.hpp"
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
    if(step->step_ns!=c.match->step_ns||!match_tick(c.match)){
        status(c,"Authoritative tick failed.");c.failed=true;return false;
    }
    if(!apply_environment(c)||!refresh_presentation(c)||!refresh_sites(c)||!refresh_recruits(c)){
        status(c,"Match presentation failed.");c.failed=true;return false;
    }
    const auto before=c.smoke?client_audio_stats(c.audio):ClientAudioStats{};
    const auto audible=[](void *ctx,float x,float z){return surveyed(*static_cast<Client *>(ctx),x,z);};
    if(!client_impact_fx_tick(c.impact_fx,step->step_ns,audible,&c,c.match)){
        status(c,"Work particle update failed.");c.failed=true;return false;
    }
    if(!client_audio_tick(c.audio,step->step_ns,audible,&c,false,c.match)){
        status(c,"Audio events update failed.");c.failed=true;return false;
    }
    // Present the committed action before a subsequent queued command can replace its task.
    if(!actor_visual_update(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.match->logistics),double(step->step_ns)*1e-9,c.match->logistics,&c.match->economy,c.match->construction,c.pending_sites,c.pending_count,c.match->combat,c.match)){
        status(c,"Actor animation/equipment update failed.");c.failed=true;return false;
    }
    if(!client_audio_footfalls(c.audio,[](void *ctx,ecs::EcsEntity e,uint32_t *count){
        auto &client=*static_cast<Client *>(ctx);
        return actor_visual_footfalls(client.present,client.actor_visual_ids,e,count);
    },&c,audible,&c)){
        status(c,"Footfall audio update failed.");c.failed=true;return false;
    }
    if(c.smoke&&!smoke_audio_contact_timing(c,before)){status(c,"Audio/rig contact timing mismatch.");c.failed=true;return false;}
    selection_prune(c.selection,selectable,&c);
    c.visual_seconds+=double(step->step_ns)*1e-9;
    if(c.target_valid){c.target_age+=float(double(step->step_ns)*1e-9);if(c.target_age>=c.config->order_marker_seconds)c.target_valid=false;}
    return true;
}
bool client_input_event(Client &c,const SDL_Event &event){
    if(!inventory_popup_event(c,event)&&!console_overlay_event(c,event))input_event(c,event);
    return !c.failed;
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
        if(!client_input_event(c,event))return false;
    }
    if(c.smoke||console_overlay_open(c)||inventory_popup_open(c))return !c.failed;
    const bool *keys=SDL_GetKeyboardState(nullptr);
    const auto flags=SDL_GetWindowFlags(c.window.handle);
    if(flags&SDL_WINDOW_INPUT_FOCUS){
        float x{},y{};
        const auto buttons=SDL_GetMouseState(&x,&y);
        const bool edge=(flags&SDL_WINDOW_MOUSE_FOCUS)&&!c.minimap_drag&&!c.dragging&&!console_overlay_blocks_pointer(c)&&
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
