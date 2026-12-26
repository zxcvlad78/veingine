#include "veingine/level/asset_reference.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/pack.hpp"
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace l=veingine::level;
namespace s=veingine::schema;
namespace e=veingine::ecs;
namespace {
using Status=s::AssetReferenceStatus;
void check(bool ok,const char *label){
    if(!ok){fprintf(stderr,"Level assets: %s\n",label);exit(1);}
}
void write_file(const char *path,const char *data) {
    FILE *f=fopen(path,"wb");
    const auto len=strlen(data);
    check(f&&fwrite(data,1,len,f)==len&&!fclose(f),"write authored test fixture");
}
bool same(a::AssetHandle x,a::AssetHandle y){
    return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;
}
void pump(a::AssetServer *server){
    for(unsigned n=0;n<5000&&a::asset_stats(server).pending;++n){a::asset_pump(server,4);usleep(1000);}
    check(!a::asset_stats(server).pending,"asset jobs completed");
}
bool files_equal(const char *a,const char *b){
    FILE *x=fopen(a,"rb"),*y=fopen(b,"rb");
    check(x&&y,"read documents");
    bool same=true;
    for(;;){const int v=fgetc(x),w=fgetc(y);if(v!=w){same=false;break;}if(v==EOF)break;}
    check(!ferror(x)&&!ferror(y)&&!fclose(x)&&!fclose(y),"read and close documents");
    return same;
}
constexpr char raw_kind[]="fixture.level-data";
struct Custom { uint32_t version; char path[48]; };
constexpr s::Property custom_fields[]{
    {"version","Version",s::PropertyType::u32,offsetof(Custom,version),0},
    {"path","Payload",s::PropertyType::text,offsetof(Custom,path),sizeof(Custom::path),raw_kind}};
constexpr s::Schema custom{"payload","Payload",custom_fields,nullptr,
    {sizeof(Custom),alignof(Custom),e::ECS_SPARSE},2,false};

struct ForeignRequest {const l::Document *doc;const a::AssetKindCatalog *catalog;s::AssetReferenceResult result;};
void *foreign_request(void *opaque){
    auto &data=*static_cast<ForeignRequest *>(opaque);
    s::AssetReferenceLease lease{};
    // Even the missing ID must not be looked up before thread admission.
    data.result=l::document_asset_reference_request(data.doc,0,l::document_mesh_asset_field(),data.catalog,0,&lease);
    return nullptr;
}
void run(){
    char root[]="/tmp/vng-level-asset-XXXXXX";
    check(mkdtemp(root),"temporary asset root");
    constexpr const char *names[]{"first.obj","second.obj","bad.obj","data.bin","pack.vngpck","original.vlevel","same.vlevel"};
    char files[7][256]{};
    for(size_t i=0;i<7;++i)snprintf(files[i],sizeof(files[i]),"%s/%s",root,names[i]);
    write_file(files[0],"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    write_file(files[1],"v 0 0 0\nv 3 0 0\nv 0 2 0\nf 1 2 3\n");
    write_file(files[2],"malformed geometry\n");
    write_file(files[3],"payload");
    const a::PackLimits limits{8,4096,192,4096,65536};
    check(a::asset_pack_write(root,files[4],names,4,limits).status==a::ASSET_OK,"real immutable pack");
    auto *disk=a::asset_server_create({root,16,2,8,1,192,4096,65536,1024});
    auto *packed=a::asset_server_create_packed({nullptr,16,2,8,1,192,4096,65536,1024},files[4],limits);
    a::AssetTypeId dm{},dr{},pm{},pr{};
    check(disk&&packed&&a::asset_register(disk,a::mesh_source_loader(true),&dm)==a::ASSET_OK&&
          a::asset_register(disk,a::raw_bytes_asset_loader(),&dr)==a::ASSET_OK&&
          a::asset_register(packed,a::raw_bytes_asset_loader(),&pr)==a::ASSET_OK&&
          a::asset_register(packed,a::mesh_source_loader(true),&pm)==a::ASSET_OK,"independent actual registries");
    const a::AssetKindBinding disk_bindings[]{
        {a::mesh_asset_kind,dm,a::mesh_source_type_tag(),nullptr},{raw_kind,dr,a::raw_bytes_asset_tag(),nullptr}};
    const a::AssetKindBinding pack_bindings[]{
        {a::mesh_asset_kind,pm,a::mesh_source_type_tag(),nullptr},{raw_kind,pr,a::raw_bytes_asset_tag(),nullptr}};
    a::AssetKindCatalog *dc{},*pc{};
    check(a::asset_kind_catalog_create(disk,disk_bindings,2,64,&dc)==a::ASSET_OK&&
          a::asset_kind_catalog_create(packed,pack_bindings,2,64,&pc)==a::ASSET_OK,"exact kind catalog");
    auto *doc=l::document_create(8,16,0,0,0,&custom,1);
    check(doc,"document with custom property");
    const auto mesh=l::document_mesh_asset_field();
    const l::AssetField payload{l::document_schema_count(doc)-1,1};
    check(l::document_schema(doc,payload.schema)==&custom,"actual custom descriptor");
    l::Object object{};strcpy(object.name,"Fixture");strcpy(object.mesh,names[0]);
    l::ObjectId id{},empty{};
    check(l::document_add(doc,object,&id),"authored mesh");
    object.mesh[0]=0;check(l::document_add(doc,object,&empty),"optional mesh absent");
    s::AssetReferenceLease candidate{},active{},raw{},pack_mesh{};
    const auto before_invalid=a::asset_stats(disk).requests;
    ForeignRequest foreign{doc,dc,{}};pthread_t worker{};
    check(!pthread_create(&worker,nullptr,foreign_request,&foreign)&&!pthread_join(worker,nullptr)&&
          foreign.result.status==Status::request_failed&&foreign.result.asset.status==a::ASSET_BUSY,
          "foreign request refused before document lookup");
    check(l::document_asset_reference_request(doc,empty,mesh,dc,0,&candidate).status==Status::unassigned&&
          l::document_asset_reference_request(doc,id,payload,dc,0,&candidate).status==Status::unassigned&&
          l::document_asset_reference_request(doc,id,{payload.schema,0},dc,0,&candidate).status==Status::invalid_descriptor&&
          l::document_asset_reference_request(doc,id,{UINT32_MAX,0},dc,0,&candidate).status==Status::invalid_descriptor&&
          l::document_asset_reference_request(doc,0,mesh,dc,0,&candidate).status==Status::stale&&
          !candidate.handle.generation&&a::asset_stats(disk).requests==before_invalid,
          "absent/missing/non-asset fields reject before IO");
    check(l::document_component_add(doc,id,payload.schema)&&l::document_property_set(doc,id,payload.schema,1,names[3])&&
          l::document_save(doc,files[5]),"author actual custom field and save");
    const auto revision=l::document_revision(doc),content=l::document_content_state(doc);
    check(l::document_asset_reference_request(doc,id,mesh,dc,0,&active,dm).status==Status::ok&&
          l::document_asset_reference_ready(doc,id,mesh,dc,0,active).status==Status::waiting&&
          l::document_asset_reference_request(doc,id,payload,dc,0,&raw,dr).status==Status::ok&&
          l::document_asset_reference_request(doc,id,mesh,pc,0,&pack_mesh,pm).status==Status::ok,
          "level property requests disk and independent pack");
    pump(disk);pump(packed);
    a::AssetInfo info{};
    check(l::document_asset_reference_ready(doc,id,mesh,dc,0,active,&info,dm).status==Status::ok&&
          l::document_asset_reference_ready(doc,id,mesh,pc,0,pack_mesh,nullptr,pm).status==Status::ok&&
          l::document_asset_reference_ready(doc,id,payload,dc,0,raw,nullptr,dr).status==Status::ok,
          "both assets published by the actual registered loaders");
    const auto *g=static_cast<const a::MeshData *>(a::asset_get(disk,active.handle,dm));
    const auto *pg=static_cast<const a::MeshData *>(a::asset_get(packed,pack_mesh.handle,pm));
    const auto *data=static_cast<const a::RawBytes *>(a::asset_get(disk,raw.handle,dr));
    check(g&&pg&&g->bounds_max[0]==1&&pg->bounds_max[0]==1&&data&&data->size==7&&!memcmp(data->bytes,"payload",7),
          "real decoded mesh and opaque data");
    check(l::document_revision(doc)==revision&&l::document_content_state(doc)==content&&
          l::document_save(doc,files[6])&&files_equal(files[5],files[6]),"native lease not authored or serialized");
    const auto old=active.handle;
    check(l::document_property_set(doc,id,mesh.schema,mesh.property,names[2])&&
          l::document_asset_reference_ready(doc,id,mesh,dc,0,active).status==Status::key_mismatch&&
          l::document_asset_reference_request(doc,id,mesh,dc,0,&candidate,dm).status==Status::ok,"new bad candidate");
    pump(disk);
    check(l::document_asset_reference_ready(doc,id,mesh,dc,0,candidate).status==Status::load_failed&&
          same(active.handle,old)&&a::asset_get(disk,old,dm)&&s::asset_reference_release(dc,&candidate)==a::ASSET_OK,
          "decode failure does not consume previous live resource");
    check(l::document_undo(doc)&&l::document_asset_reference_ready(doc,id,mesh,dc,0,active).status==Status::ok,
          "undo restores same authored target");
    check(l::document_property_set(doc,id,mesh.schema,mesh.property,names[1])&&
          l::document_asset_reference_request(doc,id,mesh,dc,0,&candidate,dm).status==Status::ok&&
          l::document_asset_reference_ready(doc,id,mesh,dc,0,candidate).status==Status::waiting,
          "valid second candidate not published during load");
    pump(disk);
    check(l::document_asset_reference_ready(doc,id,mesh,dc,0,candidate).status==Status::ok&&
          a::asset_get(disk,old,dm),"ready replacement and prior lease simultaneously valid");
    const auto *next=static_cast<const a::MeshData *>(a::asset_get(disk,candidate.handle,dm));
    check(next&&next->bounds_max[0]==3&&s::asset_reference_release(dc,&active)==a::ASSET_OK&&
          !a::asset_get(disk,old,dm),"replace and release exactly once");
    const auto generation=l::document_world_generation(doc);
    check(l::document_load(doc,files[5])&&l::document_world_generation(doc)!=generation&&
          l::document_asset_reference_ready(doc,id,mesh,dc,0,candidate).status==Status::key_mismatch&&
          l::document_asset_reference_ready(doc,id,mesh,pc,0,pack_mesh).status==Status::ok,
          "load replaces ECS world and resolves current authored ID again");
    check(l::document_remove(doc,id)&&l::document_asset_reference_ready(doc,id,mesh,dc,0,candidate).status==Status::stale,
          "deleted stable ID rejects pending binding");
    check(s::asset_reference_release(dc,&candidate)==a::ASSET_OK&&s::asset_reference_release(dc,&raw)==a::ASSET_OK&&
          s::asset_reference_release(pc,&pack_mesh)==a::ASSET_OK&&!a::asset_stats(disk).payload_bytes&&!a::asset_stats(packed).payload_bytes,
          "all consumer-owned leases reclaimed");
    printf("Level typed assets: real disk/pack mesh and custom component, save bytes unchanged, edit/undo/load/deletion and failed replacement verified\n");
    l::document_destroy(doc);a::asset_kind_catalog_destroy(dc);a::asset_kind_catalog_destroy(pc);
    a::asset_server_destroy(disk);a::asset_server_destroy(packed);
    for(const auto &file:files)unlink(file);
    check(!rmdir(root),"remove fixture root");
}
}
int main(){run();}
