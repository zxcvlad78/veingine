#include "client/render/render.hpp"
#include "client/app/world_runtime.hpp"
#include "client/ui/hud.hpp"
#include "client/ui/inventory_popup.hpp"
#include "simulation/economy/logistics.hpp"
#include "client/render/environment_view.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/ui/ui_draw.hpp"
#include "client/audio/audio.hpp"
#include "client/render/impact_fx.hpp"
#include "client/render/stain_overlay.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <GL/glew.h>
#include <limits.h>
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
namespace {
// The listener keeps its last valid camera pose when no drawable surface is
// available, but simulation sources, climate and playback still advance.
// This path submits no graphics work while minimized.
bool draw_selection_rings(Client &c){
    selection_rings_begin(&c.rings);
    const auto &cfg=*c.config;
    for(uint32_t i=0;i<c.selection.count&&c.rings.budget;++i){
        const auto e=c.selection.entries[i];ActorView a{};const auto *t=local(c,e);
        if(!t||!actor(c,e,&a))continue;
        r3::ScreenPoint3D center{};
        if(!project(c,actor_center(c,a,*t),&center)||
           !hud_world_marker_visible(center.x,center.y,float(c.w),float(c.h),cfg.header_height,cfg.hud_height,48.f))continue;
        const float radius=actor_collision_radius(c.match->world,e)+cfg.selection_ring_padding;
        if(!isfinite(radius))continue;
        if(!selection_rings_add(&c.rings,c.content->terrain,c.vp,float(c.w),float(c.h),t->translation.x,t->translation.z,radius,cfg.selection_ring_width,cfg.colors.ui_valid))return false;
    }
    if(c.selected_deposit<c.match->economy.deposit_count&&c.rings.budget&&deposit_available(c,c.selected_deposit)){
        LogisticsAccess d{};const auto e=logistics_deposit_entity(c.match->logistics,c.selected_deposit);
        float radius=cfg.selection_ring_padding;
        if(const auto *o=static_cast<const Footprint *>(ecs::ecs_get_const(c.match->world.ecs,e,c.match->world.footprint)))radius+=fmaxf(o->width,o->depth)*.5f;
        if(radius<=cfg.selection_ring_padding&&c.deposit_bounds_valid[c.selected_deposit]){
            const auto &b=c.deposit_bounds[c.selected_deposit];radius=fmaxf(b.max[0]-b.min[0],b.max[2]-b.min[2])*.5f+cfg.selection_ring_padding;
        }
        if(logistics_deposit_access(c.match->logistics,c.selected_deposit,&d)&&
           !selection_rings_add(&c.rings,c.content->terrain,c.vp,float(c.w),float(c.h),d.x,d.z,radius,cfg.selection_ring_width,cfg.colors.ui_accent))return false;
    }
    return selection_rings_draw(&c.rings,c.lit,c.vp,&c.error,c.smoke);
}
bool advance_audio(Client &c,double seconds,bool drawable){
    const auto *weather=environment_sample(c.match->environment);
    if(!weather||!client_audio_environment(c.audio,weather->night,weather->rain,weather->wind,seconds)){
        status(c,"Audio environment update failed.");c.failed=true;return false;
    }
    if(!(drawable?camera_hierarchy(c):scene::hierarchy_update(c.present.hierarchy,c.present.ecs,c.present.scene)==scene::HIERARCHY_OK)){
        status(c,"Hierarchy update failed.");c.failed=true;return false;
    }
    if(!client_audio_frame(c.audio,seconds)){
        status(c,"Audio mixer update failed.");c.failed=true;return false;
    }
    return true;
}
}
uint64_t pace_frame(Client &c,SDL_WindowFlags flags,uint32_t *out_hz){
    // Every render entry, including diagnostic captures, obeys the configured cap.
    // Inactive windows need fewer GPU submissions; minimized windows need none.
    const uint32_t hz = !c.smoke && !(flags & SDL_WINDOW_INPUT_FOCUS)
                            ? c.settings.background : c.settings.foreground;
    if(out_hz)*out_hz=hz;
    constexpr uint64_t ns_per_second = 1000000000ULL;
    const uint64_t period = (ns_per_second + hz - 1) / hz;
    uint64_t started = SDL_GetTicksNS();
    if (c.last_draw_ns) {
        while (started - c.last_draw_ns < period) {
            SDL_DelayNS(period - (started - c.last_draw_ns));
            started = SDL_GetTicksNS();
        }
        if (c.smoke && started - c.last_draw_ns < c.diagnostics.min_draw_interval_ns)
            c.diagnostics.min_draw_interval_ns = started - c.last_draw_ns;
    }
    c.last_draw_ns = started;
    if (c.smoke) ++c.diagnostics.paced_draws;
    return started;
}
bool draw(void *opaque, const loop::LoopFrame *frame) {
    auto &c = *static_cast<Client *>(opaque);
    const auto flags=SDL_GetWindowFlags(c.window.handle);
    uint32_t hz{};
    const uint64_t previous_draw=c.last_draw_ns;
    const uint64_t started=pace_frame(c,flags,&hz);
    const double audio_seconds=frame?double(frame->delta_ns)*1e-9:
        previous_draw?double(started-previous_draw)*1e-9:1./hz;
    if ((!c.smoke || c.visible_smoke) && (flags & SDL_WINDOW_MINIMIZED)) {
        c.view_valid = false;
        if(c.visible_smoke){c.running=false;return false;}
        return advance_audio(c,audio_seconds,false);
    }
    if (!pl::window_sizes(c.window, &c.w, &c.h, &c.pw, &c.ph) || c.w <= 0 || c.h <= 0 || c.pw <= 0 ||
        c.ph <= 0) {
        c.view_valid = false;
        return advance_audio(c,audio_seconds,false);
    }
    if(!refresh_ground(c)||!fog_present(c)){status(c,"Fog presentation failed.");c.failed=true;return false;}
    if(!camera_pose(c)){status(c,"Camera update failed.");c.failed=true;return false;}
    const auto *weather=environment_sample(c.match->environment);EnvironmentDrawSettings environment{};
    if(!weather||!c.environment_config||!environment_draw_settings(*c.config,*c.environment_config,*weather,&environment)){c.failed=true;return false;}
    // Set listener and source poses before the single shared ECS hierarchy pass.
    if(!advance_audio(c,audio_seconds,true))return false;
    c.view_valid=true;
    if(!client_prepare_lods(c.assets)||
       !r3::lod_update_prepared(c.present.ecs,c.render_ids,c.lod_id,c.assets.prepared_lods,c.assets.server,
                               c.camera,float(c.ph),c.smoke?&c.lod_stats:nullptr)){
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
    glClearColor(environment.clear[0],environment.clear[1],environment.clear[2],1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_FRAMEBUFFER_SRGB); // scene radiance remains linear until post
    const r3::Vec3 shadow_center{c.cx,c.view.target.y,c.cz};
    float shadow_extent=c.config->shadow_extent;
    r3::shadow_ground_extent(&shadow_extent,c.view,float(c.w),float(c.h),float(c.config->header_height),
        float(c.h-c.config->hud_height),c.view.target.y,shadow_center,c.config->shadow_caster_margin,c.config->shadow_extent);
    const r3::ShadowView sv{shadow_center,shadow_extent,shadow_extent,c.config->shadow_depth,c.config->shadow_bias,true};
    profile_mark(c.profile,ProfileBoundary::start);
    const auto &wind=environment.wind;
    bool ok=r3::shadow_draw(c.shadow,c.present.ecs,c.render_ids,c.light,sv,&c.error,c.visual_seconds,&wind);
    profile_mark(c.profile,ProfileBoundary::shadow_end);
    if(ok){
        const auto *result=r3::shadow_result(c.shadow);
        if(!result)ok=false;
        else {auto shadow=*result;shadow.pcf_radius=c.config->shadow_pcf;
            ok=r3::render_draw(c.render,c.present.ecs,c.render_ids,c.camera,c.light,c.lit,&shadow,&c.error,c.visual_seconds,&wind)&&
                client_stain_overlay_draw(c.stain_overlay,c.render_ids,c.light,c.lit,&shadow,c.vp,c.view,&c.error);}
    }
    if(ok)ok=draw_selection_rings(c);
    if(ok)ok=client_impact_fx_draw(c.impact_fx,c.vp,c.view,weather->tone.direct,&c.error,
        [](void *ctx,float x,float z){return surveyed(*static_cast<Client *>(ctx),x,z);},&c);
    if(ok){
        ok=client_weather_fx_draw(&c.weather_fx,environment.rain,c.vp,c.view,weather->rain,weather->wind,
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
    ok=ok&&client_portrait_draw(&c.portrait,c.present,c.render_ids,c.actor_visual_ids,c.assets,c.lod_id,c.lit,c.post,
        selected,c.selection.count!=0,started,c.visual_seconds,&c.error);
    uint64_t inspection_revision{};
    const auto inspection=inventory_popup_inspection(c,&inspection_revision);
    ok=ok&&client_inspection_draw(&c.portrait,c.present,c.render_ids,c.actor_visual_ids,c.assets,c.lod_id,c.lit,c.post,
        c.config->inventory_popup.physical.inspect,inspection,inspection_revision,started,c.visual_seconds,&c.error);
    ok=ok&&hud(c);profile_mark(c.profile,ProfileBoundary::ui_end);
    ok=ok&&profile_collect(&c.profile);
    if(ok)console_overlay_frame_record(c,started,SDL_GetTicksNS());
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
} // namespace veingine::examples::veinbash::client
