#include "client/render/portrait.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
namespace r3=renderer3d;
namespace gfx=graphics;
namespace {
bool fail(gfx::RenderError *e,const char *msg){if(e)snprintf(e->message,sizeof(e->message),"portrait: %s",msg);return false;}
struct RasterState {
    GLint draw{},read{},viewport[4]{},depth_func{},cull_face{},front_face{},program{},vao{},active_texture{};
    GLboolean depth{},cull{},depth_write{},blend{},scissor{},srgb{},color_write[4]{};
    GLfloat clear[4]{}; GLdouble clear_depth{};
};
void capture(RasterState *s){
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&s->draw);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&s->read);
    glGetIntegerv(GL_VIEWPORT,s->viewport);glGetIntegerv(GL_DEPTH_FUNC,&s->depth_func);
    glGetIntegerv(GL_CULL_FACE_MODE,&s->cull_face);glGetIntegerv(GL_FRONT_FACE,&s->front_face);
    glGetIntegerv(GL_CURRENT_PROGRAM,&s->program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&s->vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&s->active_texture);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&s->depth_write);glGetBooleanv(GL_COLOR_WRITEMASK,s->color_write);
    glGetFloatv(GL_COLOR_CLEAR_VALUE,s->clear);glGetDoublev(GL_DEPTH_CLEAR_VALUE,&s->clear_depth);
    s->depth=glIsEnabled(GL_DEPTH_TEST);s->cull=glIsEnabled(GL_CULL_FACE);s->blend=glIsEnabled(GL_BLEND);
    s->scissor=glIsEnabled(GL_SCISSOR_TEST);s->srgb=glIsEnabled(GL_FRAMEBUFFER_SRGB);
}
void enable(GLenum c,GLboolean v){if(v)glEnable(c);else glDisable(c);}
void restore(const RasterState &s){
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(s.draw));glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(s.read));
    glViewport(s.viewport[0],s.viewport[1],s.viewport[2],s.viewport[3]);glDepthFunc(GLenum(s.depth_func));
    glCullFace(GLenum(s.cull_face));glFrontFace(GLenum(s.front_face));glDepthMask(s.depth_write);
    glColorMask(s.color_write[0],s.color_write[1],s.color_write[2],s.color_write[3]);
    glClearColor(s.clear[0],s.clear[1],s.clear[2],s.clear[3]);glClearDepth(s.clear_depth);
    enable(GL_DEPTH_TEST,s.depth);enable(GL_CULL_FACE,s.cull);enable(GL_BLEND,s.blend);
    enable(GL_SCISSOR_TEST,s.scissor);enable(GL_FRAMEBUFFER_SRGB,s.srgb);
    glUseProgram(GLuint(s.program));glBindVertexArray(GLuint(s.vao));glActiveTexture(GLenum(s.active_texture));
}
assets::AssetHandle finest(const ecs::EcsWorld *world,const ClientAssets &a,ecs::EcsComponent lod,ecs::EcsEntity e){
    if(lod==UINT32_MAX)return {};
    const auto *link=static_cast<const r3::MeshLod *>(ecs::ecs_get_const(world,e,lod));
    if(!link||link->set>=a.lod_count)return {};
    const auto &set=a.lod_sets[link->set];return set.count&&set.levels?set.levels[0].mesh:assets::AssetHandle{};
}
bool portrait_view(const PortraitSettings &s,const r3::Bounds3D &bounds,const scene::Matrix4 &mat,
                   bool actor_mode,r3::View3D *out,r3::DirectionalLightParams *light){
    if(!scene::matrix_invertible(mat))return false;
    const float h=bounds.max[1]-bounds.min[1];
    const float w=bounds.max[0]-bounds.min[0],d=bounds.max[2]-bounds.min[2];
    if(!isfinite(h)||!isfinite(w)||!isfinite(d)||h<=0||w<0||d<0)return false;
    const scene::Vec3 pos{(bounds.min[0]+bounds.max[0])*.5f,bounds.min[1]+h*(actor_mode?s.actor_center:.5f),
                          (bounds.min[2]+bounds.max[2])*.5f};
    const auto target=scene::transform_point(mat,pos);
    const auto up=scene::transform_vector(mat,{0,1,0});
    const auto sx=scene::transform_vector(mat,{1,0,0});
    const auto sz=scene::transform_vector(mat,{0,0,1});
    const auto len=[](scene::Vec3 v){return hypotf(hypotf(v.x,v.y),v.z);};
    const float height=h*len(up),width=w*len(sx),depth=d*len(sz);
    if(!isfinite(height)||height<=0||!isfinite(width)||!isfinite(depth))return false;
    // Observe the actual face as the selected entity turns. A fixed local
    // camera azimuth is authored in config, not an independent copied pose.
    const float yaw=s.yaw,pitch=s.pitch;
    const auto direction=scene::transform_vector(mat,{sinf(yaw)*cosf(pitch),sinf(pitch),cosf(yaw)*cosf(pitch)});
    const float unit=len(direction);if(!isfinite(unit)||unit<=0)return false;
    const float extent=actor_mode?height*s.actor_span:
        hypotf(hypotf(width,height),depth)*s.building_margin;
    const float distance=extent*.5f/tanf(s.vertical_fov*.5f);
    const float near=fmaxf(distance*.03f,.001f),far=distance+height+width+depth;
    if(!isfinite(distance)||distance<=near||!isfinite(far)||far<=near)return false;
    const scene::Vec3 eye{target.x+direction.x/unit*distance,target.y+direction.y/unit*distance,target.z+direction.z/unit*distance};
    *out={{eye.x,eye.y,eye.z},{target.x,target.y,target.z},{up.x,up.y,up.z},s.vertical_fov,1,near,far};
    // Directional key follows the camera but remains above and slightly to one
    // side so the selected unit has sculpted facial shadows. Environment/rim
    // colors and intensities are authored (linear values).
    const auto key=scene::transform_vector(mat,{sinf(yaw+s.key_yaw_offset)*cosf(s.key_elevation),sinf(s.key_elevation),cosf(yaw+s.key_yaw_offset)*cosf(s.key_elevation)});
    *light={};light->direction[0]=key.x;light->direction[1]=key.y;light->direction[2]=key.z;
    memcpy(light->color,s.light,sizeof(s.light));memcpy(light->ambient,s.ambient,sizeof(s.ambient));
    light->environment.hemisphere=true;memcpy(light->environment.sky,s.sky,sizeof(s.sky));
    memcpy(light->environment.ground,s.ground,sizeof(s.ground));memcpy(light->environment.rim_color,s.rim,sizeof(s.rim));
    light->environment.rim_strength=s.rim_strength;
    return true;
}
}
bool client_portrait_create(ClientPortrait *out,const ClientAssets &a,const PortraitSettings &settings,gfx::RenderError *error){
    if(!out||out->scratch||!portrait_settings_valid(settings))return fail(error,"invalid initialization");
    ClientPortrait p{};p.settings=settings;
    const uint32_t max_parts=actor_visual_capacity(a);
    if(!max_parts||size_t(max_parts)>SIZE_MAX/sizeof(r3::RenderItem)||size_t(max_parts)>SIZE_MAX/sizeof(ecs::EcsEntity))
        return fail(error,"invalid part capacity");
    p.capacity=max_parts;p.items=static_cast<r3::RenderItem *>(calloc(max_parts,sizeof(r3::RenderItem)));
    p.children=static_cast<ecs::EcsEntity *>(calloc(max_parts,sizeof(ecs::EcsEntity)));
    p.scratch=r3::render_create(max_parts,a.server,a.mesh_type,a.texture_type,a.material_type,max_parts);
    if(!p.items||!p.children||!p.scratch||!gfx::target_create(&p.hdr,int(settings.size),int(settings.size),gfx::TargetColorFormat::rgba16f,true,gfx::TextureFilter::linear,error)||
       !gfx::target_create(&p.display,int(settings.size),int(settings.size),gfx::TargetColorFormat::rgba8,false,gfx::TextureFilter::linear,error)){
        client_portrait_destroy(&p);return false;
    }
    *out=p;return true;
}
void client_portrait_destroy(ClientPortrait *p){if(!p)return;gfx::target_destroy(&p->display);gfx::target_destroy(&p->hdr);r3::render_destroy(p->scratch);free(p->items);free(p->children);*p={};}
uint32_t client_portrait_texture(const ClientPortrait *p,ecs::EcsEntity selected){return p&&p->ready&&(p->entity == selected)?p->display.color:0;}
bool client_portrait_draw_proxy(ClientPortrait *p,ecs::EcsWorld *world,const r3::RenderComponents &ids,
                          const ActorVisualComponents &visual,const ClientAssets &a,ecs::EcsComponent lod,
                          const r3::LitProgram &program,r3::PostPass *post,ecs::EcsEntity selected,ecs::EcsEntity source,bool actor_mode,
                          uint64_t now_ns,double visual_seconds,gfx::RenderError *error){
    if(!p||!p->scratch||!post||!world)return fail(error,"uninitialized renderer");
    if(!selected.generation||!source.generation||!scene::scene_visible(world,source,ids.scene)){p->ready=false;p->entity={};p->source={};return true;}
    const auto body=actor_mode?actor_visual_body_proxy(world,visual,source):source;
    const auto *mesh=static_cast<const r3::MeshRenderer *>(ecs::ecs_get_const(world,body,ids.mesh));
    const auto *global=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(world,body,ids.scene.global));
    if(!mesh||!global){p->ready=false;p->entity={};p->source={};return true;}
    const auto period=(UINT64_C(1000000000)+p->settings.refresh_hz-1)/p->settings.refresh_hz;
    if(p->ready&&(p->entity == selected)&&(p->source==source)&&now_ns>=p->rendered_ns&&now_ns-p->rendered_ns<period)return true;
    p->ready=false;p->entity={};p->source={};
    auto *items=p->items;items[0]={body,finest(world,a,lod,body)};
    const auto selected_mesh=items[0].mesh_override.generation?items[0].mesh_override:mesh->mesh;
    const auto *native=static_cast<const r3::Mesh3D *>(assets::asset_get(a.server,selected_mesh,a.mesh_type));
    if(!native)return true; // resource may be unavailable, no stale display
    const auto *bounds=mesh->has_bounds?&mesh->bounds:native->has_bounds?&native->bounds:nullptr;
    if(!bounds)return true;
    r3::View3D view{};r3::DirectionalLightParams lighting{};
    if(!portrait_view(p->settings,*bounds,global->matrix,actor_mode,&view,&lighting))return true;
    uint32_t count=1;
    if(actor_mode){
        uint32_t n{};if(!actor_visual_parts_proxy(world,visual,source,p->children,p->capacity-1,&n))return fail(error,"invalid actor parts");
        for(uint32_t i=0;i<n;++i)items[count++]={p->children[i],finest(world,a,lod,p->children[i])};
    }
    RasterState old{};capture(&old);
    gfx::target_bind(&p->hdr);glViewport(0,0,p->hdr.width,p->hdr.height);
    glEnable(GL_DEPTH_TEST);glEnable(GL_CULL_FACE);glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);glDisable(GL_FRAMEBUFFER_SRGB);
    glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);glCullFace(GL_BACK);glFrontFace(GL_CCW);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearDepth(1);
    const auto *bg=p->settings.background;glClearColor(bg[0],bg[1],bg[2],1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    bool ok=r3::render_draw_entities(p->scratch,world,ids,items,count,view,lighting,program,error,visual_seconds);
    const auto stats=r3::render_stats(p->scratch);
    // AO is intentionally disabled for the small portrait. PostSettings
    // requires a positive radius even at zero samples; normalized unit radius
    // is never sampled and no post scratch resize/allocation occurs.
    r3::Matrix4 projection{};const r3::PostSettings tone{p->settings.exposure,1,0,0,0,nullptr};
    if(ok&&stats.submitted)ok=r3::projection_perspective(&projection,view.vertical_fov,view.aspect,view.near_plane,view.far_plane)&&
        r3::post_draw(post,p->hdr,&p->display,p->display.width,p->display.height,projection,tone,error);
    restore(old);
    if(!ok)return false;
    if(stats.submitted){p->ready=true;p->entity=selected;p->source=source;p->rendered_ns=now_ns;p->submitted=stats.submitted;++p->refreshed;}
    return true;
}
bool client_portrait_draw(ClientPortrait *p,const PresentationWorld &w,const r3::RenderComponents &ids,
                          const ActorVisualComponents &visual,const ClientAssets &a,ecs::EcsComponent lod,
                          const r3::LitProgram &program,r3::PostPass *post,ecs::EcsEntity selected,bool actor_mode,
                          uint64_t now_ns,double visual_seconds,gfx::RenderError *error){
    return client_portrait_draw_proxy(p,w.ecs,ids,visual,a,lod,program,post,selected,presentation_proxy(w,selected),actor_mode,now_ns,visual_seconds,error);
}
} // namespace veingine::examples::veinbash
