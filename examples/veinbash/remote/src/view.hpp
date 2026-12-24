#pragma once
#include "remote_assets.hpp"
#include "remote_service.hpp"
#include "motion_track.hpp"
#include "action_track.hpp"
#include "hud.hpp"
#include "client/render/actor_visuals.hpp"
#include "client/render/portrait.hpp"
#include "client/render/environment_view.hpp"
#include "client/render/weather_fx.hpp"
#include "client/render/selection_rings.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/renderer3d/post.hpp"
#include "veingine/scene/hierarchy.hpp"
namespace veingine::examples::veinbash::remote {
namespace r3=renderer3d;
struct Proxy {uint64_t id;ecs::EcsEntity entity;uint32_t definition;bool building,finished,rigged;uint64_t appearance_code;MotionTrack motion;ActionTrack action;};
struct DepositProxy {uint64_t id;ecs::EcsEntity entity;uint32_t ordinal;};
struct View {
    Assets *assets;
    HudState hud;
    ecs::EcsWorld *ecs;
    scene::Hierarchy *hierarchy;
    r3::RenderComponents ids;
    ActorVisualComponents visual;
    ClientPortrait portrait;
    r3::RenderScratch *render;
    r3::ShadowPass *shadow;
    r3::PostPass *post;
    r3::LitProgram lit;
    const EnvironmentConfig *environment;EnvironmentDrawSettings draw_weather;ClientWeatherFx rain_fx;SelectionRings rings;
    graphics::RenderTarget hdr;
    graphics::Texture fog_texture;uint8_t *fog_pixels,*deposit_seen;size_t fog_cell_count;uint64_t fog_revision;
    graphics::RenderError error;
    ecs::EcsEntity camera,light;
    Proxy proxies[server::projection_limit];
    DepositProxy deposits[server::projection_deposit_limit];
    uint32_t count,deposit_count;
    uint64_t ordinal,last_visual_ms;
    float x,z,height;
    r3::View3D view;
    r3::Matrix4 vp;
    int w,h,pw,ph;
};
bool view_open(View *,Assets *);
void view_close(View *);
bool view_sync(View &,const server::Projection &);
bool view_draw(View &,const server::RemoteService *,uint64_t now_ms,double seconds,uint64_t selection,uint64_t deposit,bool probe);
bool view_capture(View &,const char *);
bool view_portrait(View &,const server::Projection &,uint64_t selection,uint64_t now_ns,double visual_seconds);
uint32_t view_portrait_texture(const View &,const server::Projection &,uint64_t selection);
bool view_portrait_readback(View &,void *pixels,size_t capacity);
bool view_visual_stats(View &,const server::Projection &,uint64_t actor,ActorVisualStats *);
const scene::Transform *view_presented_pose(const View &,const server::Projection &,uint32_t row);
uint64_t view_pick(const View &,const server::Projection &,float x,float y,bool hostile=false);
uint64_t view_pick_deposit(const View &,const server::Projection &,float x,float y);
bool view_ground(const View &,float x,float y,float *gx,float *gz);
}
