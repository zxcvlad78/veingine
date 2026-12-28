#include "mesh_preview.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
namespace r=renderer3d;namespace g=graphics;namespace e=ecs;
constexpr int target_extent=640; // bounded inspection framebuffer, independent of source dimensions
constexpr float pi=3.14159265358979323846f;
void reset(void *context){
    auto &m=*static_cast<MeshPreview *>(context);
    m.yaw=pi/4;m.pitch=pi/8;m.zoom=1;
    const r::MeshRenderer empty{};
    if(m.subject.generation){
        if(e::ecs_has(m.world,m.subject,m.ids.skin))e::ecs_remove(m.world,m.subject,m.ids.skin);
        e::ecs_set(m.world,m.subject,m.ids.mesh,&empty);
    }
    if(m.palette.generation)assets::asset_release(m.server,m.palette);
    if(m.pending_palette.generation)assets::asset_release(m.server,m.pending_palette);
    m.current_mesh={};m.palette={};m.pending_palette={};m.active_rig_key=m.pending_rig_key=nullptr;m.clip=0;m.time=0;m.sample={};m.playing=false;
    snprintf(m.rig_message,sizeof(m.rig_message),"Enter an exact compatible VRIG v2 package key.");
}
bool orbit(void *context,float dx,float dy,float wheel){
    if(!isfinite(dx)||!isfinite(dy)||!isfinite(wheel)||(!dx&&!dy&&!wheel))return false;
    auto &m=*static_cast<MeshPreview *>(context);
    // One turn per 600 logical pixels; clamp pitch away from look-at singularity.
    m.yaw=remainderf(m.yaw+dx*(2*pi/600),2*pi);
    m.pitch=fmaxf(-pi*.47f,fminf(pi*.47f,m.pitch+dy*(2*pi/600)));
    m.zoom=fmaxf(.6f,fminf(4.f,m.zoom*expf(fmaxf(-10.f,fminf(10.f,-wheel))*.12f)));
    return true;
}
PreviewResult draw_mesh(MeshPreview &m,assets::AssetHandle handle,const r::Mesh3D *mesh,
                        assets::AssetHandle material,PreviewImage *result){
    if(!mesh||mesh->vertex_count<=0||(!mesh->joint_count&&!mesh->has_bounds)||(mesh->joint_count&&!mesh->has_bind_bounds))return PreviewResult::failed;
    m.current_mesh=handle;
    const auto *palette=mesh_preview_palette(m);
    if(mesh->joint_count&&!palette){
        *result={};snprintf(result->detail,sizeof(result->detail),"%d vertices / %d triangles · %u joints",mesh->vertex_count,
            (mesh->index_count?mesh->index_count:mesh->vertex_count)/3,mesh->joint_count);
        return PreviewResult::ready; // actual typed geometry metadata; no fabricated bind-pose preview
    }
    const auto &b=mesh->bounds;
    double center[3]{},span[3]{};
    for(int i=0;i<3;++i){center[i]=(double(b.min[i])+b.max[i])*.5;span[i]=double(b.max[i])-b.min[i];if(!isfinite(center[i])||!isfinite(span[i])||span[i]<0)return PreviewResult::failed;}
    const double radius=.5*hypot(hypot(span[0],span[1]),span[2]);
    if(!isfinite(radius)||radius<=0)return PreviewResult::failed;
    const float fov=pi*.25f;
    // Normalize around native bounds instead of moving a camera into huge coordinates.
    const float scale=float(1/radius);
    const scene::Transform local{{float(-center[0]/radius),float(-center[1]/radius),float(-center[2]/radius)}, {0,0,0,1}, {scale,scale,scale}};
    scene::Matrix4 checked{};
    if(!scene::transform_matrix(local,&checked)||!scene::matrix_invertible(checked)||
       e::ecs_set(m.world,m.subject,m.ids.scene.local,&local)!=e::ECS_OK)return PreviewResult::failed;
    r::MeshRenderer draw{};draw.mesh=handle;draw.material=material;
    // Neutral geometry inspection, not a reconstruction of the absent authored material.
    if(!material.generation){draw.tint[0]=.52f;draw.tint[1]=.55f;draw.tint[2]=.60f;}
    if(mesh->joint_count){
        r::SkinRenderer skin{};skin.palette=m.palette;skin.mix=m.sample.fraction;
        if(!assets::skeleton_layout_matches(mesh->skeleton,palette->skeleton)||
           !r::skin_palette_frame(*palette,m.clip,m.sample.frame0,&skin.frame_a)||!r::skin_palette_frame(*palette,m.clip,m.sample.frame1,&skin.frame_b))return PreviewResult::failed;
        const auto status=e::ecs_has(m.world,m.subject,m.ids.skin)?e::ecs_set(m.world,m.subject,m.ids.skin,&skin):e::ecs_add(m.world,m.subject,m.ids.skin,&skin);
        if(status!=e::ECS_OK)return PreviewResult::failed;
    }else if(e::ecs_has(m.world,m.subject,m.ids.skin)&&e::ecs_remove(m.world,m.subject,m.ids.skin)!=e::ECS_OK)return PreviewResult::failed;
    if(e::ecs_set(m.world,m.subject,m.ids.mesh,&draw)!=e::ECS_OK||scene::hierarchy_update(m.hierarchy,m.world,m.ids.scene)!=scene::HIERARCHY_OK)return PreviewResult::failed;
    const float distance=m.zoom*1.12f/sinf(fov*.5f);
    const r::View3D view{{distance*sinf(m.yaw)*cosf(m.pitch),distance*sinf(m.pitch),distance*cosf(m.yaw)*cosf(m.pitch)},
        {0,0,0},{0,1,0},fov,1,fmaxf(.01f,distance-1.1f),distance+1.1f};
    r::DirectionalLightParams light{{sinf(m.yaw+.55f)*.7f,.7f,cosf(m.yaw+.55f)*.7f},{.72f,.66f,.58f},{.16f,.19f,.23f}};
    light.environment.hemisphere=true;light.environment.sky[0]=.32f;light.environment.sky[1]=.39f;light.environment.sky[2]=.50f;
    light.environment.ground[0]=.14f;light.environment.ground[1]=.13f;light.environment.ground[2]=.12f;
    g::RenderError error{};
    if(!m.hdr.framebuffer&&(!g::target_create(&m.hdr,target_extent,target_extent,g::TargetColorFormat::rgba16f,true,g::TextureFilter::linear,&error)||
       !g::target_create(&m.display,target_extent,target_extent,g::TargetColorFormat::rgba8,false,g::TextureFilter::linear,&error))){
        g::target_destroy(&m.display);g::target_destroy(&m.hdr);return PreviewResult::failed;
    }
    // This tool is the outer GL pass owner. The next pass explicitly binds the default framebuffer.
    g::target_bind(&m.hdr);glViewport(0,0,target_extent,target_extent);glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);glDisable(GL_CULL_FACE);glDisable(GL_FRAMEBUFFER_SRGB);
    glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glClearColor(.024f,.033f,.045f,1);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    const r::RenderItem item{m.subject,{}};r::Matrix4 projection{};
    const r::PostSettings tone{1,1,0,0,0,nullptr};
    const bool ok=r::render_draw_entities(m.scratch,m.world,m.ids,&item,1,view,light,m.program,&error)&&
        r::render_stats(m.scratch).submitted==1&&r::projection_perspective(&projection,fov,1,view.near_plane,view.far_plane)&&
        r::post_draw(m.post,m.hdr,&m.display,target_extent,target_extent,projection,tone,&error);
    g::target_bind(nullptr);
    if(!ok){fprintf(stderr,"Mesh preview: %s\n",error.message);return PreviewResult::failed;}
    *result={m.display.color,target_extent,target_extent,true};
    if(mesh->has_bind_bounds)snprintf(result->detail,sizeof(result->detail),"%d vertices / %d triangles · %u joints · drag / wheel",mesh->vertex_count,(mesh->index_count?mesh->index_count:mesh->vertex_count)/3,mesh->joint_count);
    else snprintf(result->detail,sizeof(result->detail),"%d vertices / %d triangles · drag / wheel",mesh->vertex_count,(mesh->index_count?mesh->index_count:mesh->vertex_count)/3);
    return PreviewResult::ready;
}
PreviewResult render(void *context,assets::AssetHandle handle,const void *payload,PreviewImage *result,assets::AssetError *){
    return draw_mesh(*static_cast<MeshPreview *>(context),handle,static_cast<const r::Mesh3D *>(payload),{},result);
}
}
void mesh_preview_reset(MeshPreview &m){reset(&m);}
bool mesh_preview_orbit(MeshPreview &m,float dx,float dy,float wheel){return orbit(&m,dx,dy,wheel);}
PreviewResult mesh_preview_draw(MeshPreview &m,assets::AssetHandle mesh,const r::Mesh3D *payload,
                                assets::AssetHandle material,PreviewImage *out){return draw_mesh(m,mesh,payload,material,out);}
bool mesh_preview_create(MeshPreview *m,assets::AssetServer *server,assets::AssetTypeId texture_type,PreviewType *rigid,PreviewType *skinned,g::RenderError *error){
    if(!m||!server||!rigid||!skinned)return false;
    m->server=server;
    if(assets::asset_register(server,r::mesh_file_asset_loader(&m->settings),&m->mesh_type)!=assets::ASSET_OK||
       assets::asset_register(server,r::skin_palette_asset_loader(),&m->palette_type)!=assets::ASSET_OK||
       assets::asset_register(server,r::pbr_material_asset_loader(),&m->material_type)!=assets::ASSET_OK)return false;
    m->world=e::ecs_create({1,scene::scene_component_count+r::runtime_component_count,8});m->hierarchy=scene::hierarchy_create(1);
    scene::SceneComponents scene_ids{};
    if(!m->world||!m->hierarchy||scene::scene_register(m->world,&scene_ids)!=e::ECS_OK||r::render_register(m->world,scene_ids,&m->ids)!=e::ECS_OK||
       e::ecs_spawn(m->world,{&m->ids.mesh,1},&m->subject)!=e::ECS_OK)return false;
    m->scratch=r::render_create(1,server,m->mesh_type,texture_type,m->material_type,1);m->post=r::post_create(error);
    if(!m->scratch||!m->post||!r::lit_program_create(&m->program,error))return false;
    *rigid={".mesh","Geometry only",m->mesh_type,render,m,reset,orbit};
    *skinned={".skmesh","Skinned geometry only",m->mesh_type,render,m,reset,orbit,true};reset(m);return true;
}
void mesh_preview_destroy(MeshPreview *m){
    if(!m)return;
    reset(m);
    g::target_destroy(&m->display);g::target_destroy(&m->hdr);r::post_destroy(m->post);r::lit_program_destroy(&m->program);
    r::render_destroy(m->scratch);scene::hierarchy_destroy(m->hierarchy);e::ecs_destroy(m->world);*m={};
}
const r::SkinPalette *mesh_preview_palette(const MeshPreview &m){return m.palette.generation?r::skin_palette_asset(m.server,m.palette):nullptr;}
namespace {
const r::Mesh3D *selected_mesh(const MeshPreview &m){return m.current_mesh.generation?static_cast<const r::Mesh3D *>(assets::asset_get(m.server,m.current_mesh,m.mesh_type)):nullptr;}
void rig_message(MeshPreview &m,const char *text){snprintf(m.rig_message,sizeof(m.rig_message),"%s",text);}
bool clip_sample_at(MeshPreview &m,const r::SkinPalette &p,double delta){
    if(m.clip>=p.clip_count||!p.clips)return false;
    const auto &c=p.clips[m.clip];const animation::Clip descriptor{c.frame_count,c.sample_rate,nullptr};
    return animation::clip_advance(descriptor,m.time,delta,true,&m.time,&m.sample);
}
}
void mesh_preview_attach(MeshPreview &m,const char *key){
    const auto *mesh=selected_mesh(m);
    if(!mesh||!mesh->joint_count){rig_message(m,"Select a ready skinned mesh first.");return;}
    if(!assets::skeleton_layout_known(mesh->skeleton)){rig_message(m,"Legacy skin layout unknown; cannot validate bind identity.");return;}
    if(m.pending_palette.generation){assets::asset_release(m.server,m.pending_palette);m.pending_palette={};m.pending_rig_key=nullptr;}
    const auto *entry=assets::asset_pack_find(assets::asset_server_pack(m.server),key);
    const char *suffix=entry?strrchr(entry->key,'.'):nullptr;
    if(!entry||!suffix||strcmp(suffix,".rig")){rig_message(m,"Rig refused: enter an existing exact .rig package key.");return;}
    const auto error=assets::asset_request(m.server,m.palette_type,entry->key,0,&m.pending_palette);
    if(error!=assets::ASSET_OK){snprintf(m.rig_message,sizeof(m.rig_message),"Rig request failed (status %u).",unsigned(error));return;}
    m.pending_rig_key=entry->key;rig_message(m,"Loading explicit rig…");
}
void mesh_preview_step_clip(MeshPreview &m,Preview &p,int direction){
    const auto *palette=mesh_preview_palette(m);if(!palette||!palette->clip_count)return;
    if(direction<0)m.clip=m.clip?m.clip-1:palette->clip_count-1;
    else m.clip=m.clip+1<palette->clip_count?m.clip+1:0;
    m.time=0;m.sample={};
    if(palette->clips[m.clip].frame_count<=1)m.playing=false;
    p.redraw=true;
}
void mesh_preview_toggle(MeshPreview &m){
    const auto *p=mesh_preview_palette(m);
    if(p&&m.clip<p->clip_count&&p->clips[m.clip].frame_count>1)m.playing=!m.playing;
}
void mesh_preview_tick(MeshPreview &m,Preview &preview,double delta,bool visible){
    if(m.pending_palette.generation){
        assets::AssetInfo info{};const auto status=assets::asset_info(m.server,m.pending_palette,&info);
        if(status!=assets::ASSET_OK||!info.pending){
            const auto candidate=m.pending_palette;const char *candidate_key=m.pending_rig_key;m.pending_palette={};m.pending_rig_key=nullptr;
            const auto *mesh=selected_mesh(m);const auto *palette=status==assets::ASSET_OK&&info.state==assets::ASSET_READY?r::skin_palette_asset(m.server,candidate):nullptr;
            if(!mesh||!palette){assets::asset_release(m.server,candidate);rig_message(m,"Rig decode/upload failed; current rig unchanged.");}
            else if(mesh->joint_count!=palette->joint_count||!assets::skeleton_layout_matches(mesh->skeleton,palette->skeleton)){
                assets::asset_release(m.server,candidate);rig_message(m,"Rig refused: canonical bind-layout identity mismatch.");
            }else{
                if(e::ecs_has(m.world,m.subject,m.ids.skin))e::ecs_remove(m.world,m.subject,m.ids.skin);
                if(m.palette.generation)assets::asset_release(m.server,m.palette);
                m.palette=candidate;m.active_rig_key=candidate_key;m.clip=0;m.time=0;m.sample={};m.playing=false;preview.redraw=true;
                rig_message(m,"Rig accepted: canonical v2 bind layout matches.");
            }
        }
    }
    if(!visible||!m.playing)return;
    const auto *palette=mesh_preview_palette(m);const auto prev=m.sample;
    if(!palette||!clip_sample_at(m,*palette,delta)){m.playing=false;rig_message(m,"Animation sample failed.");return;}
    if(prev.frame0!=m.sample.frame0||prev.frame1!=m.sample.frame1||prev.fraction!=m.sample.fraction)preview.redraw=true;
}

}
