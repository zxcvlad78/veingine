#include "veingine/renderer3d/material_definition.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/texture.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#if VEINGINE_MATERIAL_GL_TEST
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

namespace {
namespace a=veingine::assets;namespace r=veingine::renderer3d;
namespace g=veingine::graphics;namespace s=veingine::schema;
using Status=s::AssetReferenceStatus;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"portable material:%d %s\n",__LINE__,#x);exit(1);} } while(0)
constexpr unsigned map(r::PbrMaterialMap m){return unsigned(m);}
constexpr r::PbrMaterialDefinitionLimits limits{128,256};
constexpr a::PackLimits pack_limits{16,8192,256,65536,1024*1024};
const char *const keys[]{"color.tex","orm.tex","normal.tex","layer-a.texa","layer-o.texa","layer-n.texa","material.vmat","terrain.vmat"};
struct Fixture {
    char dir[64],pack[128];
    r::PbrMaterialDefinitionSource source,terrain;
    uint8_t *wire,*terrain_wire;
    size_t bytes,terrain_bytes;
};
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
void path(const Fixture &f,const char *name,char *out,size_t cap){
    const int n=snprintf(out,cap,"%s/%s",f.dir,name);CHECK(n>0&&size_t(n)<cap);
}
void write(const Fixture &f,const char *key,const void *bytes,size_t n){
    char name[128];path(f,key,name,sizeof(name));auto *file=fopen(name,"wb");
    CHECK(file&&fwrite(bytes,1,n,file)==n&&!fclose(file));
}
void texture(const Fixture &f,const char *key,const uint8_t *pixels){
    uint8_t data[8+16];a::write_u32_le(data,2);a::write_u32_le(data+4,2);memcpy(data+8,pixels,16);
    write(f,key,data,sizeof(data));
}
void array(const Fixture &f,const char *key,const uint8_t *pixel){
    uint8_t pixels[64]{};
    for(uint32_t i=0;i<16;++i)memcpy(pixels+i*4,pixel,4);
    // Diagnostic authored variation in one layer, not a production texture.
    pixels[0]=uint8_t(pixels[0]/2);
    a::TextureArrayData d{2,2,4,4,pixels,sizeof(pixels)};
    uint8_t encoded[12+sizeof(pixels)]{};
    CHECK(a::texture_array_encode_native(d,encoded,sizeof(encoded)));
    write(f,key,encoded,sizeof(encoded));
}
uint8_t *encode(const r::PbrMaterialDefinitionSource &source,size_t &bytes){
    bytes=r::pbr_material_definition_size(source,limits);CHECK(bytes);
    auto *wire=static_cast<uint8_t *>(malloc(bytes));CHECK(wire&&r::pbr_material_definition_encode(wire,bytes,source,limits));return wire;
}
Fixture create(){
    Fixture f{};strcpy(f.dir,"/tmp/vein-material-XXXXXX");CHECK(mkdtemp(f.dir));path(f,"assets.vngpck",f.pack,sizeof(f.pack));
    const uint8_t color[]{202,64,31,255,90,177,128,255,130,90,212,255,220,180,90,255};
    const uint8_t orm[]{255,120,20,255,255,160,40,255,255,200,60,255,255,230,80,255};
    const uint8_t normal[]{128,128,255,255,140,128,254,255,128,140,254,255,126,126,254,255};
    texture(f,keys[0],color);texture(f,keys[1],orm);texture(f,keys[2],normal);
    array(f,keys[3],color);array(f,keys[4],orm);array(f,keys[5],normal);
    auto &m=f.source.parameters;m.metallic=.23f;m.roughness=.61f;m.ao=.84f;m.normal_scale=.8f;m.team_strength=.2f;
    m.environment_specular=.3f;m.emissive[0]=.08f;
    f.source.references[map(r::PbrMaterialMap::albedo)]={"srgb",keys[0],UINT64_C(0x1234567887654321)};
    f.source.references[map(r::PbrMaterialMap::orm)]={"linear",keys[1],0};
    f.source.references[map(r::PbrMaterialMap::normal)]={"linear",keys[2],0};
    f.source.references[map(r::PbrMaterialMap::team_mask)]={"linear",keys[2],0}; // exact duplicate lease
    f.terrain.parameters.layer_blend.enabled=true;f.terrain.parameters.layer_blend.world_uv=false;
    f.terrain.parameters.roughness=.65f;f.terrain.parameters.layer_blend.relief_strength=0;
    f.terrain.references[map(r::PbrMaterialMap::layer_albedo)]={"array_srgb",keys[3],0};
    f.terrain.references[map(r::PbrMaterialMap::layer_orm)]={"array_linear",keys[4],0};
    f.terrain.references[map(r::PbrMaterialMap::layer_normal)]={"array_linear",keys[5],0};
    f.wire=encode(f.source,f.bytes);f.terrain_wire=encode(f.terrain,f.terrain_bytes);
    write(f,keys[6],f.wire,f.bytes);write(f,keys[7],f.terrain_wire,f.terrain_bytes);
    CHECK(a::asset_pack_write(f.dir,f.pack,keys,sizeof(keys)/sizeof(*keys),pack_limits).status==a::ASSET_OK);
    return f;
}
void destroy(Fixture &f){
    for(auto key:keys){char name[128];path(f,key,name,sizeof(name));CHECK(!unlink(name));}
    CHECK(!unlink(f.pack)&&!rmdir(f.dir));free(f.wire);free(f.terrain_wire);
}
struct Server {
    a::AssetServer *server;
    r::PbrMaterialDefinitionLimits definition_limits;
    g::TextureAssetSettings srgb,linear;
    a::AssetTypeId definition{},runtime{},srgb_type{},linear_type{},array_srgb{},array_linear{},raw{};
    a::AssetKindCatalog *catalog{};
};
void start(Server &v,const Fixture &f,bool packed,uint32_t max_assets=24){
    const a::AssetConfig config{packed?nullptr:f.dir,max_assets,8,max_assets<8?max_assets:8,1,256,65536,1024*1024,256};
    v.definition_limits=limits;v.srgb={g::TextureFormat::srgb8_alpha8,g::TextureFilter::nearest};
    v.linear={g::TextureFormat::rgba8,g::TextureFilter::nearest};
    v.server=packed?a::asset_server_create_packed(config,f.pack,pack_limits):a::asset_server_create(config);CHECK(v.server);
    CHECK(a::asset_register(v.server,r::pbr_material_definition_loader(&v.definition_limits),&v.definition)==a::ASSET_OK&&
          a::asset_register(v.server,r::pbr_material_asset_loader(),&v.runtime)==a::ASSET_OK&&
          a::asset_register(v.server,g::texture_asset_loader(&v.srgb),&v.srgb_type)==a::ASSET_OK&&
          a::asset_register(v.server,g::texture_asset_loader(&v.linear),&v.linear_type)==a::ASSET_OK&&
          a::asset_register(v.server,g::texture_array_asset_loader(&v.srgb),&v.array_srgb)==a::ASSET_OK&&
          a::asset_register(v.server,g::texture_array_asset_loader(&v.linear),&v.array_linear)==a::ASSET_OK&&
          a::asset_register(v.server,a::raw_bytes_asset_loader(),&v.raw)==a::ASSET_OK);
    const a::AssetKindBinding bindings[]{
        {"srgb",v.srgb_type,g::texture_asset_type_tag(),&v.srgb},
        {"linear",v.linear_type,g::texture_asset_type_tag(),&v.linear},
        {"array_srgb",v.array_srgb,g::texture_array_asset_type_tag(),&v.srgb},
        {"array_linear",v.array_linear,g::texture_array_asset_type_tag(),&v.linear}};
    CHECK(a::asset_kind_catalog_create(v.server,bindings,4,128,&v.catalog)==a::ASSET_OK);
}
void stop(Server &v){
    CHECK(!a::asset_stats(v.server).entries&&!a::asset_stats(v.server).payload_bytes);
    a::asset_kind_catalog_destroy(v.catalog);CHECK(a::asset_server_destroy(v.server)==a::ASSET_OK);
}
void drain(Server &v){
    const auto deadline=clock_ns()+UINT64_C(5000000000);
    while(a::asset_stats(v.server).pending&&clock_ns()<deadline)if(!a::asset_pump(v.server,8))usleep(50);
    CHECK(!a::asset_stats(v.server).pending);
}
a::AssetInfo info(Server &v,a::AssetHandle h){a::AssetInfo i{};CHECK(a::asset_info(v.server,h,&i)==a::ASSET_OK);return i;}
a::AssetHandle load(Server &v,a::AssetTypeId type,const char *name,uint64_t variant=0){
    a::AssetHandle h{};CHECK(a::asset_request(v.server,type,name,variant,&h)==a::ASSET_OK);drain(v);
    CHECK(info(v,h).state==a::ASSET_READY);return h;
}
a::AssetHandle memory(Server &v,const char *key,const void *bytes,size_t n){
    a::AssetHandle h{};CHECK(a::asset_request_memory(v.server,v.definition,key,0,bytes,n,&h)==a::ASSET_OK);drain(v);return h;
}
void compare_source(Server &v,a::AssetHandle h,const uint8_t *expected,size_t bytes){
    r::PbrMaterialDefinitionSource view{};
    CHECK(r::pbr_material_definition_view(static_cast<const r::PbrMaterialDefinition *>(a::asset_get(v.server,h,v.definition)),&view));
    CHECK(!view.parameters.albedo.generation&&!view.parameters.normal.owner&&!view.parameters.layer_albedo.generation);
    size_t n{};auto *reencoded=encode(view,n);CHECK(n==bytes&&!memcmp(expected,reencoded,n));free(reencoded);
}
void encoder_contract(const Fixture &f){
    uint8_t sentinel[1024];memset(sentinel,0x6a,sizeof(sentinel));
    auto reject=[&](r::PbrMaterialDefinitionSource source){
        CHECK(!r::pbr_material_definition_size(source,limits)&&!r::pbr_material_definition_encode(sentinel,sizeof(sentinel),source,limits));
        for(auto c:sentinel)CHECK(c==0x6a);
    };
    const char *invalid[]{"../tex","a/../tex","/tex","a//tex","a\\tex","a:tex","bad\xff"};
    for(auto path:invalid){auto source=f.source;source.references[0].path=path;reject(source);}
    auto source=f.source;source.references[0].kind="bad/kind";reject(source);
    source=f.source;source.references[0].kind=nullptr;reject(source);
    source=f.source;source.references[0]={nullptr,nullptr,1};reject(source);
    source=f.source;source.parameters.normal={123,0,1};reject(source);
    source=f.source;source.parameters.roughness=-1;reject(source);
    source=f.terrain;source.references[map(r::PbrMaterialMap::layer_normal)]={};reject(source);
    source=f.terrain;source.references[0]=f.source.references[0];reject(source);
    source=f.source;source.parameters.normal_motion={1,2,{1,0},{.5f,0},.2f};source.references[map(r::PbrMaterialMap::normal)]={};reject(source);
    CHECK(!r::pbr_material_definition_encode(sentinel,f.bytes-1,f.source,limits));
    for(auto c:sentinel)CHECK(c==0x6a);
}
void decode_contract(Fixture &f){
    encoder_contract(f);
    const bool modes[]{false,true};for(bool packed:modes){
        Server v{};start(v,f,packed);
        const auto h=load(v,v.definition,keys[6]),terrain=load(v,v.definition,keys[7]);
        compare_source(v,h,f.wire,f.bytes);compare_source(v,terrain,f.terrain_wire,f.terrain_bytes);
        auto m=memory(v,"memory.vmat",f.wire,f.bytes);CHECK(info(v,m).state==a::ASSET_READY);compare_source(v,m,f.wire,f.bytes);
        r::PbrMaterialBinding b{};
        const a::AssetKindBinding wrong[]{{"srgb",v.raw,a::raw_bytes_asset_tag(),nullptr}};
        a::AssetKindCatalog *catalog=nullptr;CHECK(a::asset_kind_catalog_create(v.server,wrong,1,32,&catalog)==a::ASSET_OK);
        const auto before=a::asset_stats(v.server);
        auto bad=r::pbr_material_binding_begin(catalog,h,v.definition,&b);
        CHECK(bad.reference.status==Status::type_mismatch&&bad.slot==0&&!b.catalog&&info(v,h).references==1&&a::asset_stats(v.server).requests==before.requests);
        a::asset_kind_catalog_destroy(catalog);
        CHECK(a::asset_release(v.server,h)==a::ASSET_OK&&a::asset_release(v.server,terrain)==a::ASSET_OK&&a::asset_release(v.server,m)==a::ASSET_OK);
        // Corrupt every boundary separately (wire format header, factor flags,
        // truncated references, malformed kind, over-limit length, trailing byte).
        auto *bad_wire=static_cast<uint8_t *>(malloc(f.bytes+1));CHECK(bad_wire);
        const size_t first_ref=8+(r::pbr_material_asset_size()-r::pbr_material_map_count*16);
        for(unsigned i=0;i<10;++i){
            memcpy(bad_wire,f.wire,f.bytes);size_t n=f.bytes;
            switch(i){
            case 0:bad_wire[0]^=1;break;
            case 1:a::write_u32_le(bad_wire+4,99);break;
            case 2:a::write_u32_le(bad_wire+8+4,2);break;
            case 3:a::write_u32_le(bad_wire+8,7);break; // noncanonical opaque factor version
            case 4:a::write_u32_le(bad_wire+first_ref,UINT32_MAX);break;
            case 5:bad_wire[first_ref+16]=0;break; // embedded kind NUL
            case 6:bad_wire[first_ref+16+4]=0;break; // embedded path NUL
            case 7:n=f.bytes-1;break;
            case 8:bad_wire[f.bytes]=1;++n;break;
            case 9:a::write_u32_le(bad_wire+first_ref+4,0);break;
            }
            auto bad_handle=memory(v,"bad.vmat",bad_wire,n);
            CHECK(info(v,bad_handle).state==a::ASSET_FAILED&&!a::asset_get(v.server,bad_handle,v.definition));
            CHECK(a::asset_release(v.server,bad_handle)==a::ASSET_OK);
        }
        free(bad_wire);
        // Missing dependency remains a typed load failure, not a silently
        // assigned default or a partially published descriptor.
        r::PbrMaterialDefinitionSource missing{};
        missing.references[0]={"srgb","absent.tex",1};
        size_t missing_size{};auto *missing_wire=encode(missing,missing_size);
        auto missing_handle=memory(v,"missing.vmat",missing_wire,missing_size);free(missing_wire);
        CHECK(r::pbr_material_binding_begin(v.catalog,missing_handle,v.definition,&b).reference.status==Status::ok);
        drain(v);r::PbrMaterialAsset unchanged{};unchanged.roughness=.123f;
        const auto missing_result=r::pbr_material_binding_read(b,&unchanged);
        CHECK(missing_result.reference.status==Status::load_failed&&missing_result.slot==0&&unchanged.roughness==.123f);
        CHECK(r::pbr_material_binding_release(&b)==a::ASSET_OK&&a::asset_release(v.server,missing_handle)==a::ASSET_OK);
        stop(v);
    }
    // Real native texture loaders are registered without a GL context. This
    // partial capacity case cancels the queued dependency before any finalize.
    Server v{};start(v,f,false,2);auto h=load(v,v.definition,keys[6]);r::PbrMaterialBinding b{};
    const auto failed=r::pbr_material_binding_begin(v.catalog,h,v.definition,&b);
    CHECK(failed.reference.status==Status::request_failed&&failed.reference.asset.status==a::ASSET_LIMIT&&!b.catalog);
    drain(v);CHECK(info(v,h).references==1&&a::asset_stats(v.server).entries==1);
    CHECK(a::asset_release(v.server,h)==a::ASSET_OK);stop(v);
    puts("VMAT codec: disk/memory/pack byte equality, canonical references, corrupt input and candidate rollback PASS");
}
#if VEINGINE_MATERIAL_GL_TEST
namespace p=veingine::platform;
constexpr int width=64;
struct Foreign {r::PbrMaterialBinding *binding; a::AssetStatus result;};
void *foreign_release(void *opaque){auto &f=*static_cast<Foreign *>(opaque);f.result=r::pbr_material_binding_release(f.binding);return nullptr;}
struct Draw {
    p::Window window{};g::RenderTarget target{};r::LitProgram shader{};r::Mesh3D mesh{};g::RenderError error{};
};
void open(Draw &d){
    p::WindowError we{};CHECK(p::window_open(&d.window,{"Portable PBR regression",width,width,3,3,0,true,false},&we));
    CHECK(g::target_create(&d.target,width,width,true,false,g::TextureFilter::nearest,&d.error)&&
          r::lit_program_create(&d.shader,&d.error)&&r::mesh_create(&d.mesh,&d.error));
    const r::TexturedVertex3D verts[]{
        {{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},{{{.9f,-.9f,0},{1,1,1},{0,0,1}},{1,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,.9f,0},{1,1,1},{0,0,1}},{0,1}}};
    CHECK(r::mesh_upload_textured(&d.mesh,verts,6,1,nullptr,0,g::BufferUsage::immutable,&d.error));
}
void close(Draw &d){r::mesh_destroy(&d.mesh);r::lit_program_destroy(&d.shader);g::target_destroy(&d.target);p::window_close(&d.window);}
void frame(Draw &d,Server &v,const r::PbrMaterialAsset &material,uint8_t *pixels){
    r::Material3D m{};CHECK(r::render_material_resolve(v.server,material,&m));for(auto &t:m.tint)t=1;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},camera[]{0,0,3};
    r::DirectionalLightParams light{{0,0,1},{1,1,1},{.2f,.2f,.2f}};
    g::target_bind(&d.target);glViewport(0,0,width,width);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    CHECK(r::lit_draw(d.shader,d.mesh,m,light,nullptr,identity,identity,0,false,&d.error,camera));
    CHECK(g::read_rgba({0,0,width,width},pixels,width*width*4,&d.error));
}
void resolved(Draw &d,Server &v,const Fixture &f,bool packed,bool terrain,uint8_t *pixels){
    const auto h=load(v,v.definition,keys[terrain?7:6]);r::PbrMaterialBinding binding{};
    CHECK(r::pbr_material_binding_begin(v.catalog,h,v.definition,&binding).reference.status==Status::ok);
    CHECK(info(v,h).references==2&&a::asset_reload(v.server,h)==a::ASSET_BUSY);
    r::PbrMaterialAsset output{};output.roughness=.123f;
    CHECK(r::pbr_material_binding_read(binding,&output).reference.status==Status::waiting&&output.roughness==.123f);
    Foreign arg{&binding,a::ASSET_OK};pthread_t thread{};
    CHECK(!pthread_create(&thread,nullptr,foreign_release,&arg)&&!pthread_join(thread,nullptr)&&arg.result==a::ASSET_BUSY&&binding.catalog);
    drain(v);CHECK(r::pbr_material_binding_read(binding,&output).reference.status==Status::ok);
    // Independent manual mapping, including duplicate ordinary texture refs.
    r::PbrMaterialAsset manual=terrain?f.terrain.parameters:f.source.parameters;
    a::AssetHandle manual_refs[4]{};
    if(terrain){
        manual.layer_albedo=manual_refs[0]=load(v,v.array_srgb,keys[3]);
        manual.layer_orm=manual_refs[1]=load(v,v.array_linear,keys[4]);
        manual.layer_normal=manual_refs[2]=load(v,v.array_linear,keys[5]);
    }else{
        manual.albedo=manual_refs[0]=load(v,v.srgb_type,keys[0],f.source.references[0].variant);
        manual.orm=manual_refs[1]=load(v,v.linear_type,keys[1]);
        manual.normal=manual_refs[2]=load(v,v.linear_type,keys[2]);
        manual.team_mask=manual_refs[3]=load(v,v.linear_type,keys[2]);
        CHECK(output.normal.owner==output.team_mask.owner&&output.normal.slot==output.team_mask.slot&&output.normal.generation==output.team_mask.generation&&info(v,output.normal).references==4);
    }
    const size_t n=r::pbr_material_asset_size();
    auto *wire=static_cast<uint8_t *>(malloc(n)),*expected=static_cast<uint8_t *>(malloc(n));
    CHECK(wire&&expected&&r::pbr_material_asset_encode(wire,n,output)&&r::pbr_material_asset_encode(expected,n,manual)&&!memcmp(wire,expected,n));
    a::AssetHandle runtime{};CHECK(a::asset_request_memory(v.server,v.runtime,"compiled/material",0,wire,n,&runtime)==a::ASSET_OK);
    drain(v);CHECK(info(v,runtime).state==a::ASSET_READY);
    const auto *resident=static_cast<const r::PbrMaterialAsset *>(a::asset_get(v.server,runtime,v.runtime));CHECK(resident);
    uint8_t reference[width*width*4]{};frame(d,v,*resident,pixels);frame(d,v,manual,reference);
    CHECK(!memcmp(pixels,reference,sizeof(reference)));
    size_t visible=0;for(size_t i=0;i<sizeof(reference);i+=4)if(pixels[i]||pixels[i+1]||pixels[i+2])++visible;
    CHECK(visible>width*width/2);
    if(!terrain&&!packed){
        // A ready old revision during dependency reload remains usable;
        // the binding only owns texture refs, not texture pointers/pins.
        const auto before=info(v,output.albedo).revision;
        CHECK(a::asset_reload(v.server,output.albedo)==a::ASSET_OK&&r::pbr_material_binding_read(binding,&output).reference.status==Status::ok);
        drain(v);CHECK(info(v,output.albedo).revision>before&&r::pbr_material_binding_read(binding,&output).reference.status==Status::ok);
    }
    CHECK(a::asset_release(v.server,runtime)==a::ASSET_OK);
    for(auto ref:manual_refs)if(ref.generation)CHECK(a::asset_release(v.server,ref)==a::ASSET_OK);
    CHECK(r::pbr_material_binding_release(&binding)==a::ASSET_OK&&!binding.catalog&&info(v,h).references==1);
    CHECK(a::asset_release(v.server,h)==a::ASSET_OK);free(wire);free(expected);
}
void incompatible(Server &v,const Fixture &f){
    auto source=f.source;source.references[0].kind="linear";size_t n{};auto *wire=encode(source,n);
    auto h=memory(v,"wrong-format.vmat",wire,n);free(wire);
    r::PbrMaterialBinding b{};CHECK(r::pbr_material_binding_begin(v.catalog,h,v.definition,&b).reference.status==Status::ok);
    drain(v);r::PbrMaterialAsset output{};output.roughness=.123f;
    CHECK(r::pbr_material_binding_read(b,&output).reference.status==Status::incompatible_payload&&output.roughness==.123f);
    CHECK(r::pbr_material_binding_release(&b)==a::ASSET_OK&&a::asset_release(v.server,h)==a::ASSET_OK);
}
void render_contract(const Fixture &f){
    Draw d{};open(d);uint8_t disk[2][width*width*4]{},packed_pixels[2][width*width*4]{};
    for(uint32_t i=0;i<2;++i){
        Server v{};start(v,f,i!=0);
        resolved(d,v,f,i!=0,false,i?packed_pixels[0]:disk[0]);
        resolved(d,v,f,i!=0,true,i?packed_pixels[1]:disk[1]);
        incompatible(v,f);stop(v);
    }
    CHECK(!memcmp(disk,packed_pixels,sizeof(disk))&&memcmp(disk[0],disk[1],sizeof(disk[0])));
    close(d);puts("VMAT actual GL: disk/pack/manual exact RGBA, layered PBR, duplicate refs, reload and wrong format PASS");
}
#endif
}
int main(int argc,char **argv){
    auto f=create();
#if VEINGINE_MATERIAL_GL_TEST
    if(argc==2&&!strcmp(argv[1],"--gl"))render_contract(f);else
#else
    (void)argc;(void)argv;
#endif
    decode_contract(f);
    destroy(f);
}
