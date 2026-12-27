#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/asset_reference.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/schema/asset_reference.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/chain2d.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include "veingine/threading/thread.hpp"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace a=veingine::assets;namespace s=veingine::schema;namespace d=veingine::ecsdb;namespace e=veingine::ecs;
namespace {
using Status=s::AssetReferenceStatus;
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"Typed reference: %s\n",label);exit(1);}}
bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
bool same(a::AssetTypeId x,a::AssetTypeId y){return x.owner==y.owner&&x.index==y.index;}
void write(const char *path,const char *value){
    FILE *f=fopen(path,"wb");const size_t n=strlen(value);
    check(f&&fwrite(value,1,n,f)==n&&!fclose(f),"write fixture file");
}
void pump(a::AssetServer *server){
    for(uint32_t i=0;i<5000&&a::asset_stats(server).pending;++i){a::asset_pump(server,4);usleep(1000);}
    check(!a::asset_stats(server).pending,"asset jobs published");
}
bool raw(a::AssetServer *server,const s::AssetReferenceLease &l,const char *expected){
    const auto *v=static_cast<const a::RawBytes *>(a::asset_get(server,l.handle,l.type));
    return v&&v->size==strlen(expected)&&!memcmp(v->bytes,expected,v->size);
}
struct RefA {char path[128]{};uint64_t variant{};a::AssetHandle native{};};
struct RefB {a::AssetHandle native{};uint64_t variant{};char path[128]{};};
constexpr s::Property fields_a[]{
    {"path","Path",s::PropertyType::text,offsetof(RefA,path),sizeof(RefA::path),"fixture.raw"},
    {"variant","Variant",s::PropertyType::u64,offsetof(RefA,variant),0}};
constexpr s::Property fields_b[]{
    {"path","Path",s::PropertyType::text,offsetof(RefB,path),sizeof(RefB::path),"fixture.raw"},
    {"variant","Variant",s::PropertyType::u64,offsetof(RefB,variant),0}};
constexpr s::Schema schema_a{"resource","Resource",fields_a,nullptr,{sizeof(RefA),alignof(RefA),e::ECS_ARCHETYPE},2,false};
constexpr s::Schema schema_b{"resource","Resource",fields_b,nullptr,{sizeof(RefB),alignof(RefB),e::ECS_SPARSE},2,false};
struct ForeignThread {
    const a::AssetKindCatalog *catalog;
    s::AssetReferenceLease lease;
    s::AssetReferenceLease request{};
    s::AssetReferenceResult requested{},native_requested{},entity_requested{};
    a::AssetStatus released{};
    const d::Database *db;
    e::EcsEntity stale_entity;
};
void *foreign_thread(void *arg){
    auto &data=*static_cast<ForeignThread *>(arg);
    data.requested=s::asset_reference_request(data.catalog,fields_a[0],"source.bin",7,&data.request);
    data.native_requested=s::asset_reference_request(data.catalog,schema_a,0,nullptr,7,&data.request);
    // Stale would win if the world were accessed before mutation admission.
    data.entity_requested=d::entity_asset_reference_request(data.db,data.stale_entity,0,0,data.catalog,7,&data.request);
    data.released=s::asset_reference_release(data.catalog,&data.lease);
    return nullptr;
}
void run(){
    char dir[]="/tmp/vng-typed-XXXXXX";check(mkdtemp(dir),"temp confined root");
    char file[256]{},bad[256]{},pack[256]{};
    snprintf(file,sizeof(file),"%s/source.bin",dir);snprintf(bad,sizeof(bad),"%s/bad.mesh",dir);snprintf(pack,sizeof(pack),"%s/source.vngpck",dir);
    write(file,"alpha");write(bad,"not a mesh");
    const char *keys[]{"source.bin","bad.mesh"};
    const a::PackLimits limits{8,4096,128,4096,65536};
    check(a::asset_pack_write(dir,pack,keys,2,limits).status==a::ASSET_OK,"actual immutable pack from disk");
    auto *disk=a::asset_server_create({dir,16,4,8,1,128,4096,65536,1024});
    auto *packed=a::asset_server_create_packed({nullptr,16,4,8,1,128,4096,65536,1024},pack,limits);
    a::AssetTypeId ar{},am{},ac{},br{},bm{};
    a::ChainImportLimits2D chain_limits{32,1024},wrong_limits{32,1024};
    check(disk&&packed&&a::asset_register(disk,a::raw_bytes_asset_loader(),&ar)==a::ASSET_OK&&
          a::asset_register(disk,a::mesh_source_loader(true),&am)==a::ASSET_OK&&
          a::asset_register(disk,a::chain2d_source_loader(&chain_limits),&ac)==a::ASSET_OK&&
          a::asset_register(packed,a::mesh_source_loader(true),&bm)==a::ASSET_OK&&
          a::asset_register(packed,a::raw_bytes_asset_loader(),&br)==a::ASSET_OK&&ar.owner!=br.owner&&ar.index!=br.index,
          "actual independent native registries, different owner and index");
    char copied_kind[]="fixture.raw";
    const a::AssetKindBinding disk_bindings[]{
        {copied_kind,ar,a::raw_bytes_asset_tag(),nullptr},
        {a::mesh_asset_kind,am,a::mesh_source_type_tag(),nullptr},
        {a::chain2d_asset_kind,ac,a::chain2d_source_tag(),&chain_limits}};
    const a::AssetKindBinding packed_bindings[]{
        {a::mesh_asset_kind,bm,a::mesh_source_type_tag(),nullptr},
        {"fixture.raw",br,a::raw_bytes_asset_tag(),nullptr}};
    a::AssetKindCatalog *ca{},*cb{},*rejected{};
    check(a::asset_kind_catalog_create(disk,disk_bindings,3,128,&ca)==a::ASSET_OK&&
          a::asset_kind_catalog_create(packed,packed_bindings,2,128,&cb)==a::ASSET_OK,"unique native catalog creation");
    copied_kind[0]='X';
    check(same(a::asset_kind_catalog_find(ca,"fixture.raw"),ar)&&same(a::asset_kind_catalog_find(cb,"fixture.raw"),br)&&
          !a::asset_kind_catalog_find(ca,"Fixture.raw").index&&!a::asset_kind_catalog_find(ca,"../x").index,"owned exact kind key");
    auto invalid=disk_bindings[2];invalid.loader_context=&wrong_limits;
    check(a::asset_kind_catalog_create(disk,&invalid,1,128,&rejected)==a::ASSET_INVALID&&!rejected,"wrong exact loader context");
    invalid=disk_bindings[1];invalid.type_tag=a::raw_bytes_asset_tag();
    check(a::asset_kind_catalog_create(disk,&invalid,1,128,&rejected)==a::ASSET_INVALID&&!rejected,"wrong tag");
    invalid=packed_bindings[0];
    check(a::asset_kind_catalog_create(disk,&invalid,1,128,&rejected)==a::ASSET_INVALID&&!rejected,"foreign native type");
    invalid=disk_bindings[1];invalid.kind="bad kind";
    check(a::asset_kind_catalog_create(disk,&invalid,1,128,&rejected)==a::ASSET_INVALID&&!rejected,"invalid key grammar");
    const a::AssetKindBinding duplicates[]{disk_bindings[1],disk_bindings[1]};
    check(a::asset_kind_catalog_create(disk,duplicates,2,128,&rejected)==a::ASSET_INVALID&&!rejected&&
          a::asset_kind_catalog_create(disk,disk_bindings,3,2,&rejected)==a::ASSET_LIMIT&&!rejected,"duplicate and budget atomic");
    // Same portable affinity can be deliberately mapped to another native
    // consumer in a different catalog, without changing either loader.
    const a::AssetKindBinding alternate[]{{"fixture.raw",am,a::mesh_source_type_tag(),nullptr}};
    a::AssetKindCatalog *other{};
    check(a::asset_kind_catalog_create(disk,alternate,1,128,&other)==a::ASSET_OK,"independent consumer catalog");
    s::AssetReferenceLease unused{};
    const auto prior=a::asset_stats(disk);
    check(s::asset_reference_request(other,fields_a[0],"source.bin",7,&unused,ar).status==Status::type_mismatch&&
          s::asset_reference_request(ca,fields_a[0],"source.bin",7,&unused,br).status==Status::type_mismatch,
          "native consumer rejects another mapping or foreign required type");
    auto unknown=fields_a[0];unknown.asset_kind="unknown.kind";
    auto plain=fields_a[0];plain.asset_kind=nullptr;
    auto bad_kind=fields_a[0];bad_kind.asset_kind="bad kind";
    check(s::asset_reference_request(ca,unknown,"source.bin",0,&unused).status==Status::unknown_kind&&
          s::asset_reference_request(ca,unknown,"",0,&unused).status==Status::unassigned&&
          s::asset_reference_request(ca,plain,"source.bin",0,&unused).status==Status::invalid_descriptor&&
          s::asset_reference_request(ca,bad_kind,"source.bin",0,&unused).status==Status::invalid_descriptor,"typed descriptor and optional unset");
    auto malformed_field=fields_a[0];malformed_field.offset=SIZE_MAX;
    auto malformed_schema=schema_a;malformed_schema.properties=&malformed_field;malformed_schema.property_count=1;
    RefA valid_native{};strcpy(valid_native.path,"source.bin");
    check(s::asset_reference_request(ca,malformed_schema,0,&valid_native,7,&unused).status==Status::invalid_descriptor,
          "native offset overflow refused before reading value");
    malformed_field.offset=0;malformed_field.text_capacity=sizeof(RefA)+1;
    check(s::asset_reference_request(ca,malformed_schema,0,&valid_native,7,&unused).status==Status::invalid_descriptor,
          "native capacity larger than storage refused");
    malformed_schema.properties=nullptr;
    check(s::asset_reference_request(ca,malformed_schema,0,&valid_native,7,&unused).status==Status::invalid_descriptor,
          "missing native property array refused");
    const char *invalid_paths[]{"../source.bin","./source.bin","/source.bin","a//source.bin","a/../source.bin","a:source.bin","a\\source.bin","source.bin/","\xC0\xAF"};
    for(auto key:invalid_paths)check(s::asset_reference_request(ca,fields_a[0],key,0,&unused).status==Status::invalid_path,"reject noncanonical path");
    char unterminated[128];memset(unterminated,'x',sizeof(unterminated));
    check(s::asset_reference_request(ca,fields_a[0],unterminated,0,&unused).status==Status::invalid_path&&
          !unused.handle.generation&&a::asset_stats(disk).requests==prior.requests,"all invalid/unassigned no requests");
    a::asset_kind_catalog_destroy(other);

    auto *wa=e::ecs_create({8,8,8}),*wb=e::ecs_create({8,8,8});
    e::EcsComponent ida{},idb{},dummy{};
    check(wa&&wb&&e::ecs_register(wa,schema_a.storage,&ida)==e::ECS_OK&&
          e::ecs_register(wb,{0,1,e::ECS_ARCHETYPE},&dummy)==e::ECS_OK&&
          e::ecs_register(wb,schema_b.storage,&idb)==e::ECS_OK&&ida!=idb,"independent ECS worlds and storage layouts");
    const d::Binding ba{&schema_a,ida},bb{&schema_b,idb};
    auto *da=d::database_create(wa,&ba,1,4096),*db=d::database_create(wb,&bb,1,4096);
    auto *drafta=d::draft_create(da),*draftb=d::draft_create(db);
    auto *lua=luaL_newstate();e::EcsEntity ea{},eb{};
    check(da&&db&&drafta&&draftb&&lua&&d::database_signature(da)==d::database_signature(db),"same portable reflection despite layout");
    check(luaL_dostring(lua,"return {resource={path='source.bin',variant=7}}")==0&&d::draft_read_lua(drafta,lua,-1)&&
          d::draft_spawn(drafta,&ea)==e::ECS_OK,"Lua authoring through actual ECSDB draft");
    auto *ra=static_cast<RefA *>(e::ecs_get(wa,ea,ida));check(ra&&ra->variant==7&&!strcmp(ra->path,"source.bin"),"Lua native component");
    s::AssetReferenceLease la{},lb{};
    check(d::entity_asset_reference_request(da,ea,0,0,ca,ra->variant,&la,ar).status==Status::ok&&
          d::entity_asset_reference_ready(da,ea,0,0,ca,ra->variant,la).status==Status::waiting,
          "actual disk request not published before pump");
    a::AssetInfo old{};old.revision=123;
    check(d::entity_asset_reference_ready(da,ea,0,0,ca,ra->variant,la,&old).status==Status::waiting&&old.revision==123,
          "not-ready result untouched");
    pump(disk);
    check(d::entity_asset_reference_ready(da,ea,0,0,ca,ra->variant,la,&old).status==Status::ok&&raw(disk,la,"alpha"),"actual disk resident");
    ra->native=la.handle; // explicitly native-only, never portable
    uint8_t bytes[512]{};size_t written{};
    check(d::entity_encode(da,ea,bytes,sizeof(bytes),&written)&&d::draft_decode(draftb,bytes,written)&&
          d::draft_spawn(draftb,&eb)==e::ECS_OK,"same ECSDB network/save composition wire");
    auto *rb=static_cast<RefB *>(e::ecs_get(wb,eb,idb));
    check(rb&&rb->variant==7&&!strcmp(rb->path,ra->path)&&!rb->native.owner&&!rb->native.generation,"runtime handle excluded from wire");
    check(d::entity_asset_reference_request(db,eb,0,0,cb,rb->variant,&lb,br).status==Status::ok,
          "resolve independently from actual mounted package");
    pump(packed);
    check(d::entity_asset_reference_ready(db,eb,0,0,cb,rb->variant,lb).status==Status::ok&&raw(packed,lb,"alpha")&&
          la.handle.owner!=lb.handle.owner,"same authored path independent current native resource owner");
    // Actual registry entry and live storage, not a copied path or guessed layout.
    e::EcsEntity absent{};check(e::ecs_spawn(wb,{nullptr,0},&absent)==e::ECS_OK,"empty entity");
    const auto requests_before=a::asset_stats(packed).requests;
    const s::Schema *schemas[]{&schema_b};
    auto *catalog_only=d::database_catalog(schemas,1,4096);
    check(catalog_only&&
          d::entity_asset_reference_request(catalog_only,eb,0,0,cb,7,&unused).status==Status::invalid_descriptor&&
          d::entity_asset_reference_request(db,eb,1,0,cb,7,&unused).status==Status::invalid_descriptor&&
          d::entity_asset_reference_request(db,eb,0,1,cb,7,&unused).status==Status::invalid_descriptor&&
          d::entity_asset_reference_request(db,absent,0,0,cb,7,&unused).status==Status::unassigned&&
          s::asset_reference_request(cb,wb,eb,{&schema_b,dummy},0,7,&unused).status==Status::invalid_descriptor,
          "reject unbound registry/wrong property/layout; optional absent is unassigned");
    check(e::ecs_despawn(wb,absent)==e::ECS_OK&&
          d::entity_asset_reference_request(db,absent,0,0,cb,7,&unused).status==Status::stale&&
          !unused.handle.generation&&a::asset_stats(packed).requests==requests_before,
          "dead entity cannot request; no side effects on invalid inputs");
    d::database_destroy(catalog_only);
    // Reacquire from the entity after structural mutations might relocate a table.
    rb=static_cast<RefB *>(e::ecs_get(wb,eb,idb));check(rb,"reacquire native component");
    strcpy(rb->path,"other.bin");
    check(d::entity_asset_reference_ready(db,eb,0,0,cb,7,lb).status==Status::key_mismatch,
          "current authored path changed; no publication of old candidate");
    strcpy(rb->path,"source.bin");
    check(d::entity_asset_reference_ready(db,eb,0,0,cb,7,lb).status==Status::ok,
          "current portable field restored");
    rb->native=lb.handle;
    uint8_t again[512]{};size_t size{};
    check(d::entity_encode(db,eb,again,sizeof(again),&size)&&size==written&&!memcmp(bytes,again,size),"portable bytes equal with independently resolved native handles");
    check(s::asset_reference_request(ca,fields_a[0],ra->path,7,&la).status==Status::invalid_lease,"nonempty output never overwritten");
    check(s::asset_reference_ready(ca,fields_a[0],"other.bin",7,la).status==Status::key_mismatch&&
          s::asset_reference_ready(ca,fields_a[0],ra->path,8,la).status==Status::key_mismatch,"changed authored key/variant refuses old candidate");
    check(s::asset_reference_ready(ca,fields_a[0],ra->path,7,unused).status==Status::invalid_lease,
          "empty lease for nonempty path rejected");
    auto wrong_type=la;wrong_type.type=am;
    check(s::asset_reference_release(ca,&wrong_type)==a::ASSET_INVALID&&same(wrong_type.handle,la.handle),
          "same owner wrong native type cannot release actual reference");
    ForeignThread attempt{};attempt.catalog=ca;attempt.lease=la;attempt.db=da;
    veingine::threading::Thread thread{};
    check(!veingine::threading::thread_start(&thread, foreign_thread, &attempt)&&!veingine::threading::thread_join(&thread),
          "nonowner mutation thread joined");
    check(attempt.requested.status==Status::request_failed&&attempt.requested.asset.status==a::ASSET_BUSY&&
          attempt.native_requested.status==Status::request_failed&&attempt.native_requested.asset.status==a::ASSET_BUSY&&
          attempt.entity_requested.status==Status::request_failed&&attempt.entity_requested.asset.status==a::ASSET_BUSY&&
          attempt.released==a::ASSET_BUSY&&!attempt.request.handle.generation&&same(attempt.lease.handle,la.handle),
          "nonowner request and release refuse mutation before touching slot");
    auto foreign=la;foreign.type=br;
    check(s::asset_reference_ready(cb,fields_b[0],rb->path,7,foreign).status==Status::stale&&
          s::asset_reference_release(cb,&la)==a::ASSET_STALE&&la.handle.generation,"foreign mapping cannot release source");
    a::AssetHandle memory{};
    check(a::asset_request_memory(disk,ar,ra->path,7,"fake",4,&memory)==a::ASSET_OK,"same path memory identity");
    pump(disk);
    check(!same(memory,la.handle)&&s::asset_reference_ready(ca,fields_a[0],ra->path,7,{memory,ar}).status==Status::key_mismatch,"memory alias cannot masquerade as persisted file");
    check(a::asset_release(disk,memory)==a::ASSET_OK,"memory fixture release");
    // Shared same-key native lease doesn't duplicate actual resident data.
    constexpr uint32_t count=128;s::AssetReferenceLease shared[count]{};
    const auto stable=a::asset_stats(disk);
    for(auto &l:shared)check(d::entity_asset_reference_request(da,ea,0,0,ca,7,&l,ar).status==Status::ok&&same(l.handle,la.handle),"same current immutable asset");
    check(a::asset_stats(disk).payload_bytes==stable.payload_bytes&&a::asset_stats(disk).hits==stable.hits+count&&
          a::asset_info(disk,la.handle,&old)==a::ASSET_OK&&old.references==count+1,"dedup exact strong leases no payload replication");
    for(auto &l:shared)check(s::asset_reference_release(ca,&l)==a::ASSET_OK&&!l.handle.generation,"release only acquired reference");
    const uint64_t revision=old.revision;
    check(unlink(file)==0&&a::asset_reload(disk,la.handle)==a::ASSET_OK&&
          s::asset_reference_ready(ca,fields_a[0],ra->path,7,la).status==Status::ok,"pending reload retains old published data");
    pump(disk);
    check(s::asset_reference_ready(ca,fields_a[0],ra->path,7,la,&old).status==Status::ok&&old.revision==revision&&
          old.error.status==a::ASSET_IO&&raw(disk,la,"alpha"),"failed reload preserves exact old data");
    write(file,"omega");
    check(a::asset_reload(disk,la.handle)==a::ASSET_OK,"reload real file");
    pump(disk);
    check(s::asset_reference_ready(ca,fields_a[0],ra->path,7,la,&old).status==Status::ok&&old.revision>revision&&
          raw(disk,la,"omega")&&raw(packed,lb,"alpha"),"new published disk revision independent of immutable pack");
    auto mesh=fields_a[0];mesh.asset_kind=a::mesh_asset_kind;
    s::AssetReferenceLease failed{};
    check(s::asset_reference_request(ca,mesh,"bad.mesh",0,&failed,am).status==Status::ok,"request malformed typed file");
    pump(disk);
    const auto error=s::asset_reference_ready(ca,mesh,"bad.mesh",0,failed);
    check(error.status==Status::load_failed&&error.asset.status==a::ASSET_DECODE&&s::asset_reference_release(ca,&failed)==a::ASSET_OK,"decoder error propagated and failed lease released");
    const auto stale=la;
    check(s::asset_reference_release(ca,&la)==a::ASSET_OK&&!la.handle.generation&&
          s::asset_reference_ready(ca,fields_a[0],ra->path,7,stale).status==Status::stale&&
          s::asset_reference_release(cb,&lb)==a::ASSET_OK&&!a::asset_stats(disk).payload_bytes&&!a::asset_stats(packed).payload_bytes,"last release invalidates generation and reclaims payload");
    printf("ECSDB typed asset paths: Lua -> %zu portable bytes -> independent disk/pack native owner, 128 shared leases, catalog bytes %zu/%zu; stale/foreign/memory alias/failed reload all checked\n",
           written,a::asset_kind_catalog_allocated_bytes(ca),a::asset_kind_catalog_allocated_bytes(cb));
    lua_close(lua);d::draft_destroy(drafta);d::draft_destroy(draftb);d::database_destroy(da);d::database_destroy(db);
    e::ecs_destroy(wa);e::ecs_destroy(wb);a::asset_kind_catalog_destroy(ca);a::asset_kind_catalog_destroy(cb);
    a::asset_server_destroy(disk);a::asset_server_destroy(packed);
    unlink(file);unlink(bad);unlink(pack);rmdir(dir);
}
}
int main(){run();return 0;}
