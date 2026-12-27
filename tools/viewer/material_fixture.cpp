#include "veingine/renderer3d/material_definition.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/texture.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace {
namespace a=veingine::assets;namespace r=veingine::renderer3d;
bool write(const char *root,const char *name,const void *bytes,size_t size){
    char path[4096]{};const int n=snprintf(path,sizeof(path),"%s/%s",root,name);
    if(n<0||size_t(n)>=sizeof(path))return false;
    auto *f=fopen(path,"wbx");if(!f)return false;
    const bool ok=fwrite(bytes,1,size,f)==size;return !fclose(f)&&ok;
}
bool material(const char *root,const char *key,const r::PbrMaterialDefinitionSource &source){
    const r::PbrMaterialDefinitionLimits limits{128,256};
    const size_t n=r::pbr_material_definition_size(source,limits);
    auto *data=static_cast<uint8_t *>(malloc(n));
    const bool ok=data&&r::pbr_material_definition_encode(data,n,source,limits)&&write(root,key,data,n);
    free(data);return ok;
}
}
int main(int argc,char **argv){
    if(argc!=2)return 2;
    constexpr uint32_t side=16;
    uint8_t rgba[8+side*side*4]{};a::write_u32_le(rgba,side);a::write_u32_le(rgba+4,side);
    uint8_t orm[sizeof(rgba)]{},normal[sizeof(rgba)]{};memcpy(orm,rgba,8);memcpy(normal,rgba,8);
    for(uint32_t y=0;y<side;++y)for(uint32_t x=0;x<side;++x){
        const auto i=8+(y*side+x)*4;
        // Diagnostic material pattern, not a production art asset.
        rgba[i]=uint8_t(60+x*11);rgba[i+1]=uint8_t(45+y*9);rgba[i+2]=uint8_t(120+(x+y)*3);rgba[i+3]=255;
        orm[i]=255;orm[i+1]=uint8_t(80+x*7);orm[i+2]=uint8_t(20+y*8);orm[i+3]=255;
        normal[i]=uint8_t(112+x*2);normal[i+1]=uint8_t(112+y*2);normal[i+2]=253;normal[i+3]=255;
    }
    const auto *root=argv[1];
    if(!write(root,"color.tex",rgba,sizeof(rgba))||!write(root,"plain.tex",rgba,sizeof(rgba))||!write(root,"surface.tex",orm,sizeof(orm))||!write(root,"normal.tex",normal,sizeof(normal)))return 1;
    r::PbrMaterialDefinitionSource source{};source.parameters.roughness=.69f;source.parameters.metallic=.35f;
    source.references[0]={"project_color","color.tex",UINT64_C(0x1234567887654321)};
    source.references[1]={"linear","surface.tex",0};source.references[2]={"linear","normal.tex",0};
    if(!material(root,"sample.vmat",source))return 1;
    auto unknown=source;unknown.references[0].kind="unknown_kind";
    auto absent=source;absent.references[0].path="missing.tex";
    if(!material(root,"unknown.vmat",unknown)||!material(root,"missing.vmat",absent))return 1;
    const char *names[]{"color.texa","surface.texa","normal.texa"};
    const uint8_t *inputs[]{rgba,orm,normal};
    for(unsigned i=0;i<3;++i){
        uint8_t layers[side*side*4*4]{};
        for(unsigned j=0;j<4;++j)memcpy(layers+j*side*side*4,inputs[i]+8,side*side*4);
        const a::TextureArrayData texture{side,side,4,4,layers,sizeof(layers)};
        uint8_t encoded[12+sizeof(layers)]{};
        if(!a::texture_array_encode_native(texture,encoded,sizeof(encoded))||!write(root,names[i],encoded,sizeof(encoded)))return 1;
    }
    r::PbrMaterialDefinitionSource terrain{};terrain.parameters.layer_blend.enabled=true;
    terrain.parameters.layer_blend.world_uv=false;terrain.parameters.layer_blend.relief_strength=0;
    terrain.references[5]={"array_srgb",names[0],0};terrain.references[6]={"array_linear",names[1],0};terrain.references[7]={"array_linear",names[2],0};
    return material(root,"terrain.vmat",terrain)?0:1;
}
