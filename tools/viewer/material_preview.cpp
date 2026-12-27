#include "material_preview.hpp"
#include "veingine/assets/mesh.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace veingine::tools::viewer {
namespace {
namespace a=assets;namespace r=renderer3d;namespace g=graphics;
using Status=schema::AssetReferenceStatus;
void release(a::AssetServer *server,a::AssetHandle &h){if(h.generation)a::asset_release(server,h);h={};}
void reset(void *context){
    auto &m=*static_cast<MaterialPreview *>(context);
    if(!m.mesh||(!m.binding.catalog&&!m.runtime.generation&&!m.sample.generation))return;
    mesh_preview_reset(*m.mesh);auto *server=m.mesh->server;
    release(server,m.runtime);release(server,m.sample);
    r::pbr_material_binding_release(&m.binding);
}
bool orbit(void *context,float dx,float dy,float wheel){
    auto &m=*static_cast<MaterialPreview *>(context);return mesh_preview_orbit(*m.mesh,dx,dy,wheel);
}
a::AssetStatus request_sample(MaterialPreview &m,bool terrain){
    // Diagnostic tool geometry, not game content. One bounded indexed UV
    // sphere; layered terrain instead uses a horizontal UV reference plane.
    constexpr unsigned segments=24,rings=16;
    constexpr float pi=3.14159265358979323846f;
    a::TexturedMeshVertex vertices[(segments+1)*(rings+1)]{};
    uint32_t indices[segments*(rings-1)*6]{};
    size_t count=0,index_count=0;
    if(terrain){
        const a::TexturedMeshVertex plane[]{
            {{{-1,0,-1},{1,1,1},{0,1,0}},{0,0}},
            {{{-1,0,1},{1,1,1},{0,1,0}},{0,1}},
            {{{1,0,1},{1,1,1},{0,1,0}},{1,1}},
            {{{1,0,-1},{1,1,1},{0,1,0}},{1,0}}};
        for(auto v:plane)vertices[count++]=v;
        const uint32_t faces[]{0,1,2,0,2,3};for(auto i:faces)indices[index_count++]=i;
    }else{
        for(unsigned y=0;y<=rings;++y){
            const float theta=pi*float(y)/rings,cy=cosf(theta),sy=sinf(theta);
            for(unsigned x=0;x<=segments;++x){
                const float phi=2*pi*float(x)/segments,nx=sy*cosf(phi),nz=sy*sinf(phi);
                vertices[count++]={{ {nx,cy,nz},{1,1,1},{nx,cy,nz} },{float(x)/segments,float(y)/rings}};
            }
        }
        for(unsigned y=0;y<rings;++y)for(unsigned x=0;x<segments;++x){
            const uint32_t i=y*(segments+1)+x,j=i+segments+1;
            if(y!=0){indices[index_count++]=i;indices[index_count++]=i+1;indices[index_count++]=j;}
            if(y+1!=rings){indices[index_count++]=i+1;indices[index_count++]=j+1;indices[index_count++]=j;}
        }
    }
    const size_t size=a::mesh_asset_size(count,1,index_count,true);
    auto *bytes=static_cast<uint8_t *>(malloc(size));if(!bytes)return a::ASSET_MEMORY;
    const auto status=a::mesh_asset_encode(bytes,size,vertices,count,1,indices,index_count,true)?
        a::asset_request_memory(m.mesh->server,m.mesh->mesh_type,"viewer/diagnostic-material.mesh",0,bytes,size,&m.sample):a::ASSET_INVALID;
    free(bytes);return status;
}
PreviewResult ref_result(const r::PbrMaterialBindingResult &result,PreviewImage *image,a::AssetError *error){
    if(result.reference.status==Status::waiting)return PreviewResult::waiting;
    *error=result.reference.asset;
    const char *roles[]{"albedo","ORM","normal","emissive","team mask","layer albedo","layer ORM","layer normal","layer control"};
    static_assert(sizeof(roles)/sizeof(*roles)==r::pbr_material_map_count);
    const char *role=result.slot<r::pbr_material_map_count?roles[result.slot]:"definition";
    const char *reason="invalid binding";
    switch(result.reference.status){
    case Status::unknown_kind:reason="unknown kind";break;
    case Status::type_mismatch:reason="wrong texture type";break;
    case Status::invalid_path:reason="invalid path";break;
    case Status::load_failed:reason="load failed";break;
    case Status::request_failed:reason="request failed";break;
    case Status::key_mismatch:reason="wrong variant/key";break;
    case Status::stale:reason="stale reference";break;
    case Status::incompatible_payload:reason="incompatible texture payload";break;
    default:break;
    }
    snprintf(image->detail,sizeof(image->detail),"VMAT %s · %s",role,reason);
    return PreviewResult::failed;
}
PreviewResult ready(a::AssetServer *server,a::AssetHandle h,a::AssetError *error){
    a::AssetInfo info{};const auto status=a::asset_info(server,h,&info);
    if(status!=a::ASSET_OK){*error={status,0};return PreviewResult::failed;}
    if(info.pending)return PreviewResult::waiting;
    if(info.state!=a::ASSET_READY){*error=info.error;return PreviewResult::failed;}
    return PreviewResult::ready;
}
PreviewResult render(void *context,a::AssetHandle handle,const void *payload,PreviewImage *image,a::AssetError *error){
    auto &m=*static_cast<MaterialPreview *>(context);auto *server=m.mesh->server;
    if(!payload)return PreviewResult::failed;
    if(!m.binding.catalog){
        const auto result=r::pbr_material_binding_begin(m.catalog,handle,m.definition_type,&m.binding);
        if(result.reference.status!=Status::ok)return ref_result(result,image,error);
    }
    r::PbrMaterialAsset runtime{};
    const auto result=r::pbr_material_binding_read(m.binding,&runtime);
    if(result.reference.status!=Status::ok)return ref_result(result,image,error);
    if(!m.sample.generation){
        const auto status=request_sample(m,runtime.layer_blend.enabled);
        if(status!=a::ASSET_OK){*error={status,0};return PreviewResult::failed;}
    }
    if(!m.runtime.generation){
        const size_t size=r::pbr_material_asset_size();
        auto *bytes=static_cast<uint8_t *>(malloc(size));if(!bytes){*error={a::ASSET_MEMORY,0};return PreviewResult::failed;}
        const auto status=r::pbr_material_asset_encode(bytes,size,runtime)?
            a::asset_request_memory(server,m.mesh->material_type,"viewer/runtime-material",0,bytes,size,&m.runtime):a::ASSET_INVALID;
        free(bytes);if(status!=a::ASSET_OK){*error={status,0};return PreviewResult::failed;}
    }
    const auto mesh_ready=ready(server,m.sample,error);if(mesh_ready!=PreviewResult::ready)return mesh_ready;
    const auto runtime_ready=ready(server,m.runtime,error);if(runtime_ready!=PreviewResult::ready)return runtime_ready;
    const auto *mesh=static_cast<const r::Mesh3D *>(a::asset_get(server,m.sample,m.mesh->mesh_type));
    const auto drawn=mesh_preview_draw(*m.mesh,m.sample,mesh,m.runtime,image);
    if(drawn==PreviewResult::ready)snprintf(image->detail,sizeof(image->detail),"%s · rough %.2f · metal %.2f · drag / wheel",
        runtime.layer_blend.enabled?"Terrain patch":"PBR sphere",double(runtime.roughness),double(runtime.metallic));
    return drawn;
}
}
bool material_preview_register(MaterialPreview *m,MeshPreview *mesh,g::TextureAssetSettings *linear_settings,
                               a::AssetTypeId linear,const MaterialPreviewKinds &names,size_t path_limit,PreviewType *out){
    if(!m||!mesh||!linear_settings||!out)return false;
    m->mesh=mesh;m->limits={path_limit,path_limit};auto *server=mesh->server;
    a::AssetTypeId srgb{},array_srgb{},array_linear{};
    if(a::asset_register(server,r::pbr_material_definition_loader(&m->limits),&m->definition_type)!=a::ASSET_OK||
       a::asset_register(server,g::texture_asset_loader(&m->srgb),&srgb)!=a::ASSET_OK||
       a::asset_register(server,g::texture_array_asset_loader(&m->srgb),&array_srgb)!=a::ASSET_OK||
       a::asset_register(server,g::texture_array_asset_loader(linear_settings),&array_linear)!=a::ASSET_OK)return false;
    const a::AssetKindBinding bindings[]{
        {names.srgb,srgb,g::texture_asset_type_tag(),&m->srgb},
        {names.linear,linear,g::texture_asset_type_tag(),linear_settings},
        {names.array_srgb,array_srgb,g::texture_array_asset_type_tag(),&m->srgb},
        {names.array_linear,array_linear,g::texture_array_asset_type_tag(),linear_settings}};
    const auto status=a::asset_kind_catalog_create(server,bindings,sizeof(bindings)/sizeof(*bindings),path_limit,&m->catalog);
    if(status!=a::ASSET_OK){fprintf(stderr,"Material preview catalog rejected (status %u). Check explicit kind mappings.\n",unsigned(status));return false;}
    *out={".vmat","Authored PBR material",m->definition_type,render,m,reset,orbit};return true;
}
void material_preview_destroy(MaterialPreview *m){
    if(!m)return;
    reset(m);a::asset_kind_catalog_destroy(m->catalog);*m={};
}
}
