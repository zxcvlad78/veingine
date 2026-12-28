#include "veingine/renderer3d/material.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"point-light GL: %s (%s)\n",label,error.message);exit(1);}}
static uint64_t hash(const uint8_t *bytes,size_t size){uint64_t h=14695981039346656037ull;for(size_t i=0;i<size;++i){h^=bytes[i];h*=1099511628211ull;}return h;}
int main(){
    constexpr int width=64;
    p::Window window{};p::WindowError we{};check(p::window_open(&window,{"Point light baseline",width,width,3,3,0,true,false},&we),we.message);
    GLint fragment_components{},block_bytes{},bindings{};
    glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS,&fragment_components);
    glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE,&block_bytes);glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS,&bindings);
    check(glGetError()==GL_NO_ERROR&&fragment_components>0&&block_bytes>0&&bindings>0,"actual GL capabilities");
    printf("GL renderer %s; max fragment uniform components %d, block bytes %d, UBO bindings %d\n",
           reinterpret_cast<const char *>(glGetString(GL_RENDERER)),fragment_components,block_bytes,bindings);
    g::RenderTarget target{};check(g::target_create(&target,width,width,true,true,g::TextureFilter::nearest,&error),"target");
    r::LitProgram shader{},point_shader{};r::Mesh3D mesh{};check(r::lit_program_create(&shader,&error)&&r::mesh_create(&mesh,&error),"lit/mesh");
    check(r::lit_program_create(&point_shader,&error,2),"point shader");
    r::LitProgram excessive{};check(!r::lit_program_create(&excessive,&error,UINT32_MAX)&&!excessive.id,"driver cap");
    float invalid_out[r::point_light_floats]{};
    const r::PointLightParams invalid{{0,0,1},1,{1,0,0},0};
    check(!r::point_light_pack(invalid_out,invalid)&&invalid_out[3]==0,"invalid pack preserves output");
    const r::TexturedVertex3D verts[]{
        {{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},{{{.9f,-.9f,0},{1,1,1},{0,0,1}},{1,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,.9f,0},{1,1,1},{0,0,1}},{0,1}}
    };
    check(r::mesh_upload_textured(&mesh,verts,6,1,nullptr,0,g::BufferUsage::immutable,&error),"textured plane");
    r::Material3D m{};for(auto &v:m.tint)v=1;m.pbr.enabled=true;m.pbr.roughness=.45f;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},camera[]{0,0,3};
    r::DirectionalLightParams light{{0,0,1},{0,0,0},{0,0,0}};
    uint8_t pixels[width*width*4]{};
    auto frame=[&](const char *name,const r::LitProgram &program,r::PointLightSpan points={},const r::DirectionalShadow *shadow=nullptr){
        g::target_bind(&target);glViewport(0,0,width,width);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::lit_draw(program,mesh,m,light,shadow,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,points),"direct PBR");
        check(g::read_rgba({0,0,width,width},pixels,sizeof(pixels),&error),"read");
        const auto *c=pixels+4*(width*(width/2)+width/2);
        printf("%s center %u,%u,%u,%u hash %016llx\n",name,c[0],c[1],c[2],c[3],(unsigned long long)hash(pixels,sizeof(pixels)));
        return hash(pixels,sizeof(pixels));
    };
    const auto black=frame("no lights",shader);
    check(black==frame("optional shader/no lights",point_shader),"zero light equality");
    light.color[0]=.7f;light.color[1]=.4f;light.color[2]=.2f;
    const auto directional=frame("directional",shader);
    check(directional==frame("optional shader/directional",point_shader),"directional equality");
    for(auto &value:light.color)value=0;
    float packed[2*r::point_light_floats]{};
    r::PointLightParams red{{0,0,.7f},2,{.8f,0,0},.2f},blue{{0,0,.7f},2,{0,0,.6f},.2f};
    check(r::point_light_pack(packed,red)&&r::point_light_pack(packed+r::point_light_floats,blue),"pack lights");
    const auto red_only=frame("red point",point_shader,{packed,1});
    check(black!=red_only,"red point contribution");
    const auto *center=pixels+4*(width*(width/2)+width/2);
    const auto near_value=center[0];check(near_value>0&&center[1]==0&&center[2]==0,"red only");
    frame("two points",point_shader,{packed,2});
    check(center[0]==near_value&&center[2]>0&&center[1]==0,"two colors independent");
    // A real depth-only GL target occludes directional light throughout the
    // drawn plane. Local light neither inherits nor clears that visibility.
    g::RenderTarget shadow_target{};
    check(g::target_create(&shadow_target,width,width,false,true,g::TextureFilter::nearest,&error),"depth target");
    g::target_bind(&shadow_target);glDepthMask(GL_TRUE);glClearDepth(0);glClear(GL_DEPTH_BUFFER_BIT);glClearDepth(1);
    r::DirectionalShadow shadow{};shadow.target=&shadow_target;memcpy(shadow.view_projection,identity,sizeof(identity));
    light.color[1]=.4f;
    frame("mixed directional and point",point_shader,{packed,1});
    check(center[0]==near_value&&center[1]>0&&center[2]==0,"independent directional green");
    check(red_only==frame("shadowed directional with point",point_shader,{packed,1},&shadow),"directional shadow excludes only sun");
    check(black==frame("shadowed directional without point",point_shader,{},&shadow),"actual shadow blocks directional");
    light.color[1]=0;g::target_destroy(&shadow_target);

    // Transparent PBR reads the same local light; blending/depth state must
    // restore after an actual draw, not just a uniform bind.
    m.pbr.alpha_blend=true;m.tint[3]=.5f;glDisable(GL_BLEND);glDepthMask(GL_TRUE);
    frame("half-alpha point",point_shader,{packed,1});
    GLboolean writes{};glGetBooleanv(GL_DEPTH_WRITEMASK,&writes);
    check(abs(int(center[0])*2-int(near_value))<=2&&center[1]==0&&center[2]==0&&
          writes&&!glIsEnabled(GL_BLEND)&&!glIsEnabled(GL_DEPTH_TEST),"point alpha blend/state");
    m.pbr.alpha_blend=false;m.tint[3]=1;

    // Actual floating HDR target: >1 is legal before postprocessing.
    g::RenderTarget hdr{};
    check(g::target_create(&hdr,width,width,g::TargetColorFormat::rgba16f,false,g::TextureFilter::nearest,&error),"HDR target");
    r::PointLightParams bright=red;bright.intensity[0]*=4;
    float bright_packed[r::point_light_floats]{};check(r::point_light_pack(bright_packed,bright),"bright point pack");
    g::target_bind(&hdr);glViewport(0,0,width,width);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    check(r::lit_draw(point_shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{bright_packed,1}),"HDR point");
    float hdr_pixel[4]{};glReadPixels(width/2,width/2,1,1,GL_RGBA,GL_FLOAT,hdr_pixel);
    check(glGetError()==GL_NO_ERROR&&isfinite(hdr_pixel[0])&&hdr_pixel[0]>1&&hdr_pixel[1]==0&&hdr_pixel[2]==0,"linear HDR point not clamped");
    printf("HDR point center %.6f\n",double(hdr_pixel[0]));g::target_destroy(&hdr);
    red.position[2]=1.3f;check(r::point_light_pack(packed,red),"pack further light");
    frame("far point",point_shader,{packed,1});check(center[0]>0&&center[0]<near_value,"range attenuation");
    red.range=1;check(r::point_light_pack(packed,red),"pack outside light");
    check(black==frame("outside range",point_shader,{packed,1}),"outside range black");
    check(black==frame("state reset",point_shader),"reset after point draw");
    check(!r::lit_draw(shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,1}),"zero capacity rejects points");
    check(!r::lit_draw(point_shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,3}),"capacity overflow");
    glUseProgram(shader.id);
    GLint before_program{};glGetIntegerv(GL_CURRENT_PROGRAM,&before_program);
    auto invalid_material=m;invalid_material.pbr.roughness=-1;
    check(!r::lit_draw(point_shader,mesh,invalid_material,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,1}),"invalid direct material");
    GLint after_program{};glGetIntegerv(GL_CURRENT_PROGRAM,&after_program);
    check(before_program==after_program,"invalid draw leaves bound program unchanged");
    GLint point_count{};glGetUniformiv(point_shader.id,point_shader.point_count,&point_count);
    check(point_count==0,"invalid direct draw leaves point uniforms unchanged");
    // A corrupted caller-owned program descriptor must not make a forged
    // span count overflow the GLsizei conversion or read its backing array.
    auto forged=point_shader;forged.point_capacity=UINT32_MAX;
    check(!r::lit_draw(forged,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,UINT32_MAX}),"oversized forged span rejected before read");
    check(!r::lit_draw(point_shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{nullptr,1}),"null nonempty span");
    packed[7]=0;check(!r::lit_draw(point_shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,1}),"invalid source radius");
    check(black==frame("reset after rejection",point_shader),"rejection/next pass");
    // The actual ECS path uses typed AssetServer resources and hierarchical
    // scene transforms; no duplicate private light positions.
    auto *server=a::asset_server_create({nullptr,8,4,4,1,128,4096,65536,256});
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable};
    g::TextureAssetSettings tex_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    a::AssetTypeId mesh_type{},tex_type{},material_type{},palette_type{};
    check(server&&a::asset_register(server,r::mesh_asset_loader(&mesh_settings),&mesh_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(&tex_settings),&tex_type)==a::ASSET_OK&&
          a::asset_register(server,r::pbr_material_asset_loader(),&material_type)==a::ASSET_OK&&
          a::asset_register(server,r::skin_palette_asset_loader(),&palette_type)==a::ASSET_OK,"ECS typed loaders");
    const auto request=[&](a::AssetTypeId type,const char *name,const void *bytes,size_t size){
        a::AssetHandle handle{};
        check(a::asset_request_memory(server,type,name,0,bytes,size,&handle)==a::ASSET_OK,"typed request");
        const auto start=SDL_GetTicks();
        while(SDL_GetTicks()-start<3000){
            a::asset_pump(server,4);a::AssetInfo info{};
            check(a::asset_info(server,handle,&info)==a::ASSET_OK,"typed info");
            if(!info.pending){check(info.state==a::ASSET_READY,"typed ready");return handle;}
            SDL_Delay(1);
        }
        check(false,"typed timeout");return handle;
    };
    // Actual native palette loaded via AssetServer and a real skinned mesh.
    // Translating joint 1 by the same amount as a rigid instance must affect
    // world-position local lighting in exactly the same way.
    uint8_t rig[skeleton_fixture::two_frame_bytes]{};skeleton_fixture::two_frame_rig(rig,0,.4f);
    const auto palette_handle=request(palette_type,"test/points.rig",rig,sizeof(rig));
    const auto *palette=r::skin_palette_asset(server,palette_handle);
    check(palette&&palette->frame_count==2&&palette->joint_count==2,"native skin palette");
    a::SkinnedMeshVertex skinned[6]{};
    for(unsigned i=0;i<6;++i){
        for(unsigned j=0;j<3;++j){
            skinned[i].vertex.vertex.position[j]=verts[i].vertex.position[j];
            skinned[i].vertex.vertex.color[j]=verts[i].vertex.color[j];
            skinned[i].vertex.vertex.normal[j]=verts[i].vertex.normal[j];
        }
        skinned[i].vertex.uv[0]=verts[i].uv[0];skinned[i].vertex.uv[1]=verts[i].uv[1];
        skinned[i].joints[0]=1;skinned[i].weights[0]=1;
    }
    r::Mesh3D skin_mesh{};check(r::mesh_create(&skin_mesh,&error)&&
        r::mesh_upload_skinned(&skin_mesh,skinned,6,nullptr,0,2,g::BufferUsage::immutable,&error),"skinned plane");
    red.position[2]=.7f;red.range=2;check(r::point_light_pack(packed,red),"restore near point");
    r::SkinInstance3D skinned_instance{};memcpy(skinned_instance.instance.transform,identity,sizeof(identity));
    check(r::skin_palette_offsets(*palette,2,1,1,0,&skinned_instance.frame_a,&skinned_instance.frame_b)&&
        r::mesh_upload_skin_instances(&skin_mesh,&skinned_instance,1,g::BufferUsage::immutable,&error),"deformed skin instance");
    g::target_bind(&target);glViewport(0,0,width,width);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::lit_draw(point_shader,skin_mesh,m,light,nullptr,identity,identity,0,true,&error,camera,palette,0,nullptr,nullptr,false,{packed,1})&&
          g::read_rgba({0,0,width,width},pixels,sizeof(pixels),&error),"skinned point draw");
    const auto skin_hash=hash(pixels,sizeof(pixels));uint8_t skin_pixels[sizeof(pixels)];memcpy(skin_pixels,pixels,sizeof(pixels));
    float shifted[16];memcpy(shifted,identity,sizeof(identity));shifted[12]=.4f;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::lit_draw(point_shader,mesh,m,light,nullptr,identity,shifted,0,false,&error,camera,nullptr,0,nullptr,nullptr,false,{packed,1})&&
          g::read_rgba({0,0,width,width},pixels,sizeof(pixels),&error),"rigid translated reference");
    unsigned differences=0;for(size_t i=0;i<sizeof(pixels);++i)differences+=pixels[i]!=skin_pixels[i];
    check(differences==0,"skinned world-position light identical to transformed rigid reference");
    printf("skinned/rigid point frame identical %016llx, differences %u\n",(unsigned long long)skin_hash,differences);
    r::mesh_destroy(&skin_mesh);
    const size_t mesh_size=a::mesh_asset_size(6,1,0,true),mat_size=r::pbr_material_asset_size();
    auto *mesh_bytes=static_cast<uint8_t *>(malloc(mesh_size));
    auto *mat_bytes=static_cast<uint8_t *>(malloc(mat_size));
    r::PbrMaterialAsset descriptor{};descriptor.roughness=.45f;
    check(mesh_bytes&&mat_bytes&&a::mesh_asset_encode(mesh_bytes,mesh_size,verts,6,1,nullptr,0,true)&&
          r::pbr_material_asset_encode(mat_bytes,mat_size,descriptor),"typed bytes");
    const auto mesh_handle=request(mesh_type,"test/plane",mesh_bytes,mesh_size);
    const auto mat_handle=request(material_type,"test/material",mat_bytes,mat_size);
    free(mesh_bytes);free(mat_bytes);
    auto *world=e::ecs_create({16,s::scene_component_count+r::runtime_component_count,16});
    auto *hierarchy=s::hierarchy_create(16);s::SceneComponents scene{};r::RenderComponents ids{};
    auto *scratch=r::render_create(4,server,mesh_type,tex_type,material_type,0,0,2);
    check(world&&hierarchy&&scratch&&s::scene_register(world,&scene)==e::ECS_OK&&r::render_register(world,scene,&ids)==e::ECS_OK,"ECS registrations");
    const auto spawn=[&](e::EcsComponent component,const void *value,s::Vec3 position){
        e::EcsEntity ent{};s::Transform local{};local.translation=position;
        check(e::ecs_spawn(world,{&component,1},&ent)==e::ECS_OK&&e::ecs_set(world,ent,component,value)==e::ECS_OK&&
              e::ecs_set(world,ent,scene.local,&local)==e::ECS_OK,"spawn with required transform");
        return ent;
    };
    r::MeshRenderer receiver{};receiver.mesh=mesh_handle;receiver.material=mat_handle;
    const auto receiver_ent=spawn(ids.mesh,&receiver,{0,0,0});
    const r::Camera3D cam{1,1,.1f,20,2};
    const auto cam_ent=spawn(ids.camera,&cam,{0,0,3});
    const r::DirectionalLight sun{{0,0,0},{0,0,0}};
    const auto sun_ent=spawn(ids.light,&sun,{0,0,0});
    const r::PointLight red_source{{.8f,0,0},2,.2f},blue_source{{0,0,.6f},2,.2f};
    const auto red_ent=spawn(ids.point_light,&red_source,{0,0,.7f});
    const auto blue_ent=spawn(ids.point_light,&blue_source,{0,0,.7f});
    const auto remote_ent=spawn(ids.point_light,&red_source,{100,0,.7f});
    const auto world_frame=[&](const char *name,const r::LitProgram &program,bool success,uint32_t count,uint32_t culled){
        check(s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"scene hierarchy");
        g::target_bind(&target);glViewport(0,0,width,width);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        check(r::render_draw(scratch,world,ids,cam_ent,sun_ent,program,nullptr,&error)==success,name);
        const auto stats=r::render_stats(scratch);
        check(stats.point_lights==count&&stats.point_lights_culled==culled,"point cull/submission counters");
        if(!success){check(stats.draw_calls==0,"overflow before draws");return;}
        check(stats.draw_calls==1&&g::read_rgba({0,0,width,width},pixels,sizeof(pixels),&error),"ECS point frame");
        printf("%s center %u,%u,%u hash %016llx, visible %u culled %u\n",name,center[0],center[1],center[2],(unsigned long long)hash(pixels,sizeof(pixels)),count,culled);
    };
    world_frame("ECS shader disabled",shader,true,0,0);
    check(!center[0]&&!center[2],"legacy disabled local lights");
    world_frame("ECS 2 lights + culled remote",point_shader,true,2,1);
    check(center[0]>0&&center[2]>0&&!center[1],"ECS independent point colors");
    auto *small_scratch=r::render_create(4,server,mesh_type,tex_type,material_type,0,0,1);
    check(small_scratch&&!r::render_draw(small_scratch,world,ids,cam_ent,sun_ent,point_shader,nullptr,&error)&&
          !r::render_stats(small_scratch).draw_calls,"scratch budget independently enforced");
    r::render_destroy(small_scratch);
    s::Visibility hidden{false};check(e::ecs_add(world,blue_ent,scene.visibility,&hidden)==e::ECS_OK,"hidden light");
    world_frame("ECS hidden blue",point_shader,true,1,2);
    check(center[0]>0&&!center[2],"hidden source suppressed");
    s::Transform moved{};moved.translation={1.5f,0,.7f};
    check(e::ecs_set(world,remote_ent,scene.local,&moved)==e::ECS_OK,"outside-origin light overlaps view");
    world_frame("ECS overlapping radius",point_shader,true,2,1);
    hidden.visible=true;check(e::ecs_set(world,blue_ent,scene.visibility,&hidden)==e::ECS_OK,"reveal blue");
    // Dense order includes three visible lights; capacity rejection occurs on
    // the third, irrespective of how many mesh batches would be submitted.
    world_frame("ECS capacity overflow",point_shader,false,2,0);
    check(e::ecs_despawn(world,remote_ent)==e::ECS_OK,"despawn local light");
    world_frame("ECS after despawn",point_shader,true,2,0);
    // Ancestor visibility and actual composed position (not local position).
    s::Transform ancestor{};ancestor.translation={100,0,0};
    const auto parent=spawn(scene.local,&ancestor,{100,0,0});
    const s::Parent relation{parent};check(e::ecs_set(world,red_ent,scene.parent,&relation)==e::ECS_OK,"parent light");
    world_frame("ECS parent moves light offscreen",point_shader,true,1,1);
    check(!center[0]&&center[2]>0,"composed position used");
    ancestor.translation={0,0,0};check(e::ecs_set(world,parent,scene.local,&ancestor)==e::ECS_OK,"move parent back");
    world_frame("ECS parent moves light back",point_shader,true,2,0);
    hidden.visible=false;check(e::ecs_add(world,parent,scene.visibility,&hidden)==e::ECS_OK,"hidden ancestor");
    world_frame("ECS parent hides light",point_shader,true,1,1);
    check(!center[0]&&center[2]>0,"ancestor visibility");
    r::PointLight invalid_source=red_source;invalid_source.source_radius=0;
    check(e::ecs_set(world,red_ent,ids.point_light,&invalid_source)==e::ECS_OK,"hidden invalid source");
    world_frame("ECS hidden invalid source skipped",point_shader,true,1,1);
    hidden.visible=true;check(e::ecs_set(world,parent,scene.visibility,&hidden)==e::ECS_OK,"reveal invalid source");
    check(e::ecs_set(world,red_ent,ids.point_light,&invalid_source)==e::ECS_OK,"invalid source authored");
    check(!r::render_draw(scratch,world,ids,cam_ent,sun_ent,point_shader,nullptr,&error)&&
          !r::render_stats(scratch).draw_calls,"invalid ECS source rejected before draw");
    check(e::ecs_set(world,red_ent,ids.point_light,&red_source)==e::ECS_OK,"restore source");
    r::View3D view{};r::DirectionalLightParams lighting{};
    check(r::render_camera_resolve(world,ids,cam_ent,&view)&&r::render_light_resolve(world,ids,sun_ent,&lighting),"preview resolve");
    const r::RenderItem item{receiver_ent,{}};
    g::target_bind(&target);glClear(GL_COLOR_BUFFER_BIT);
    check(r::render_draw_entities(scratch,world,ids,&item,1,view,lighting,point_shader,&error)&&
          g::read_rgba({0,0,width,width},pixels,sizeof(pixels),&error)&&!center[0]&&!center[2],"preview resets world points");
    check(e::ecs_despawn(world,red_ent)==e::ECS_OK&&e::ecs_despawn(world,blue_ent)==e::ECS_OK,"remove sources");
    world_frame("ECS zero points",point_shader,true,0,0);
    check(!center[0]&&!center[2],"zero lights frame");
    r::render_destroy(scratch);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);a::asset_server_destroy(server);
    r::lit_program_destroy(&point_shader);
    r::mesh_destroy(&mesh);r::lit_program_destroy(&shader);g::target_destroy(&target);p::window_close(&window);
}
