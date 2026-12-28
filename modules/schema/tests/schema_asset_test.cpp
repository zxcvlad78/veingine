#include "veingine/schema/asset.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/pack.hpp"
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <unistd.h>
namespace assets = veingine::assets;
using namespace veingine::schema;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
constexpr char source[]=
    "veingine-schema\t1\ncomponent\tconsole.repeat\tRepeat\tsparse\toptional\n"
    "field\tcount\tCount\tu64\t18446744073709551615\n"
    "field\tmessage\tMessage\ttext:32\tExample\nend\n";
bool wait(assets::AssetServer *server,assets::AssetHandle h,assets::AssetInfo *out){
    const timespec delay{0,1000000};
    for(uint32_t i=0;i<2000;++i){
        assets::asset_pump(server,4);
        if(assets::asset_info(server,h,out)!=assets::ASSET_OK)return false;
        if(!out->pending)return true;
        nanosleep(&delay,nullptr);
    }
    return false;
}
// The same authored source can enter through a caller-chosen file, a
// bounded heap decode, the ordinary rooted AssetServer or a mounted pack.
// Compare actual native descriptors and canonical default bytes, not just
// the presence of a successful load or a matching component name.
bool exact_file(const SchemaFile *file,const Schema &reference){
    uint32_t count{},requirements{};
    const auto *s=schema_file_data(file,&count);
    schema_file_requirements(file,&requirements);
    if(!s||count!=1||requirements||!schema_valid(*s)||!schema_default_valid(*s)||
       strcmp(s->key,reference.key)||strcmp(s->label,reference.label)||
       s->storage.size!=reference.storage.size||s->storage.alignment!=reference.storage.alignment||
       s->storage.storage!=reference.storage.storage||
       s->property_count!=reference.property_count||s->version!=reference.version||
       s->required!=reference.required||schema_wire_signature(*s)!=schema_wire_signature(reference))return false;
    for(uint32_t i=0;i<s->property_count;++i){
        const auto &a=s->properties[i],&b=reference.properties[i];
        if(a.offset!=b.offset||a.type!=b.type||a.text_capacity!=b.text_capacity||
           strcmp(a.key,b.key)||strcmp(a.label,b.label)||bool(a.asset_kind)!=bool(b.asset_kind)||
           (a.asset_kind&&strcmp(a.asset_kind,b.asset_kind)))return false;
    }
    uint8_t bytes[40]{},expected[40]{};
    memset(expected,0xff,8);memcpy(expected+8,"Example",7);
    size_t wire{};
    return schema_wire_size(*s,&wire)&&wire==sizeof(bytes)&&
           schema_wire_encode(*s,s->initial,bytes,sizeof(bytes))&&!memcmp(bytes,expected,sizeof(bytes));
}
int file_equivalence(){
    const SchemaFileLimits limits{1024,64,1,2};
    char error[128]{},root[]="/tmp/veingine-schema-parity-XXXXXX";
    CHECK(mkdtemp(root));
    char path[128]{},archive[128]{};
    CHECK(snprintf(path,sizeof(path),"%s/stage.schema",root)>0&&
          snprintf(archive,sizeof(archive),"%s/stages.vngpck",root)>0);
    FILE *f=fopen(path,"wb");
    CHECK(f&&fwrite(source,1,sizeof(source)-1,f)==sizeof(source)-1&&fclose(f)==0);
    const char *keys[]{"stage.schema"};
    const assets::PackLimits pack_limits{4,4096,128,4096,32768};
    CHECK(assets::asset_pack_write(root,archive,keys,1,pack_limits).status==assets::ASSET_OK);
    auto *heap=schema_file_decode(source,sizeof(source)-1,limits,error,sizeof(error));
    auto *direct=schema_file_load(path,error,sizeof(error));
    uint32_t count{};
    const auto *reference=schema_file_data(heap,&count);
    CHECK(reference&&count==1&&exact_file(heap,*reference)&&exact_file(direct,*reference));
    assets::AssetConfig config{root,2,1,2,1,128,4096,65536,1024};
    auto *server=assets::asset_server_create(config);
    assets::AssetTypeId type{};assets::AssetHandle disk{},memory{};assets::AssetInfo info{};
    CHECK(server&&assets::asset_register(server,schema_file_asset_loader(&limits),&type)==assets::ASSET_OK&&
          assets::asset_request(server,type,"stage.schema",0,&disk)==assets::ASSET_OK&&
          assets::asset_request_memory(server,type,"memory.schema",0,source,sizeof(source)-1,&memory)==assets::ASSET_OK);
    CHECK(wait(server,disk,&info)&&info.state==assets::ASSET_READY&&wait(server,memory,&info)&&info.state==assets::ASSET_READY);
    CHECK(exact_file(static_cast<const SchemaFile *>(assets::asset_get(server,disk,type)),*reference)&&
          exact_file(static_cast<const SchemaFile *>(assets::asset_get(server,memory,type)),*reference));
    CHECK(assets::asset_release(server,disk)==assets::ASSET_OK&&assets::asset_release(server,memory)==assets::ASSET_OK&&
          assets::asset_stats(server).payload_bytes==0&&assets::asset_server_destroy(server)==assets::ASSET_OK);
    CHECK(unlink(path)==0); // packaged source must not depend on original file
    config.root=nullptr;
    auto *packed=assets::asset_server_create_packed(config,archive,pack_limits);
    assets::AssetTypeId packed_type{};assets::AssetHandle handle{};
    CHECK(packed&&assets::asset_register(packed,schema_file_asset_loader(&limits),&packed_type)==assets::ASSET_OK&&
          assets::asset_request(packed,packed_type,"stage.schema",0,&handle)==assets::ASSET_OK&&
          wait(packed,handle,&info)&&info.state==assets::ASSET_READY&&
          exact_file(static_cast<const SchemaFile *>(assets::asset_get(packed,handle,packed_type)),*reference));
    CHECK(assets::asset_release(packed,handle)==assets::ASSET_OK&&assets::asset_stats(packed).payload_bytes==0&&
          assets::asset_server_destroy(packed)==assets::ASSET_OK);
    schema_file_destroy(direct);schema_file_destroy(heap);
    CHECK(unlink(archive)==0&&rmdir(root)==0);
    puts("SchemaFile: direct/heap/rooted/memory/packed descriptor and all 40 canonical default bytes exact");
    return 0;
}
struct CrossThread {assets::AssetServer *server;assets::AssetHandle handle;assets::AssetTypeId type;assets::AssetStatus pin,unpin,reload;};
void *cross_thread(void *opaque){
    auto &arg=*static_cast<CrossThread *>(opaque);const void *payload=nullptr;
    arg.pin=assets::asset_pin_ready(arg.server,arg.handle,arg.type,&payload);
    arg.unpin=assets::asset_unpin(arg.server,arg.handle);
    arg.reload=assets::asset_reload_memory(arg.server,arg.handle,source,sizeof(source)-1);
    return nullptr;
}
}
int main(){
    CHECK(file_equivalence()==0);
    const SchemaFileLimits limits{1024,64,1,2};
    CHECK(schema_file_limits_valid(limits));
    char error[128]{},input[sizeof(source)];memcpy(input,source,sizeof(source));
    auto *heap=schema_file_decode(input,sizeof(input)-1,limits,error,sizeof(error));CHECK(heap&&!*error);
    // Source is copied; nested fields/defaults remain stable after caller buffer changes.
    memset(input,0,sizeof(input));
    uint32_t count{};const Schema *s=schema_file_data(heap,&count);
    CHECK(s&&count==1&&s->property_count==2&&schema_valid(*s)&&schema_default_valid(*s));
    char text[64]{};
    CHECK(property_format(s->properties[0],s->initial,text,sizeof(text))&&!strcmp(text,"18446744073709551615"));
    CHECK(property_format(s->properties[1],s->initial,text,sizeof(text))&&!strcmp(text,"Example"));
    const auto signature=schema_wire_signature(*s);CHECK(signature);
    SchemaFileLimits bad=limits;bad.max_fields=1;CHECK(!schema_file_decode(source,sizeof(source)-1,bad,error,sizeof(error))&&*error);
    bad=limits;bad.default_bytes=39;CHECK(!schema_file_decode(source,sizeof(source)-1,bad,error,sizeof(error))&&*error);
    bad=limits;bad.source_bytes=sizeof(source)-2;CHECK(!schema_file_decode(source,sizeof(source)-1,bad,error,sizeof(error))&&*error);
    CHECK(!schema_file_decode(source,sizeof(source),limits,error,sizeof(error))&&*error); // embedded NUL
    auto *server=assets::asset_server_create({nullptr,8,2,4,1,128,4096,65536,1024});
    CHECK(server);
    assets::AssetTypeId type{};CHECK(assets::asset_register(server,schema_file_asset_loader(&limits),&type)==assets::ASSET_OK);
    CHECK(assets::asset_type_matches(server,type,schema_file_asset_tag()));
    assets::AssetHandle h{};CHECK(assets::asset_request_memory(server,type,"console/schema.txt",0,source,sizeof(source)-1,&h)==assets::ASSET_OK);
    const void *pin=nullptr;
    CHECK(assets::asset_pin_ready(server,h,type,&pin)==assets::ASSET_BUSY&&!pin); // owner has not pumped
    assets::AssetInfo info{};CHECK(wait(server,h,&info)&&info.state==assets::ASSET_READY);
    const auto *resident=static_cast<const SchemaFile *>(assets::asset_get(server,h,type));
    const auto *r=schema_file_data(resident,&count);CHECK(r&&count==1&&schema_wire_signature(*r)==signature);
    CHECK(property_format(r->properties[0],r->initial,text,sizeof(text))&&!strcmp(text,"18446744073709551615"));
    CHECK(assets::asset_stats(server).payload_bytes>0);
    // Pinned descriptor graph survives mutations and unrelated publications;
    // a retain alone would not have prevented replacement.
    CHECK(assets::asset_pin_ready(server,h,{type.owner,type.index+1},&pin)==assets::ASSET_INVALID&&!pin);
    CHECK(assets::asset_pin_ready(server,h,type,&pin)==assets::ASSET_OK&&pin==resident);
    const void *second=nullptr;CHECK(assets::asset_pin_ready(server,h,type,&second)==assets::ASSET_OK&&second==pin);
    CHECK(assets::asset_info(server,h,&info)==assets::ASSET_OK&&info.references==3);
    CHECK(assets::asset_reload_memory(server,h,source,sizeof(source)-1)==assets::ASSET_BUSY);
    CrossThread cross{server,h,type,{},{},{}};pthread_t worker{};
    CHECK(pthread_create(&worker,nullptr,cross_thread,&cross)==0&&pthread_join(worker,nullptr)==0);
    CHECK(cross.pin==assets::ASSET_BUSY&&cross.unpin==assets::ASSET_BUSY&&cross.reload==assets::ASSET_BUSY);
    assets::AssetHandle other{};
    CHECK(assets::asset_request_memory(server,type,"console/other.txt",0,source,sizeof(source)-1,&other)==assets::ASSET_OK&&wait(server,other,&info));
    CHECK(assets::asset_release(server,other)==assets::ASSET_OK&&property_format(r->properties[1],r->initial,text,sizeof(text))&&!strcmp(text,"Example"));
    CHECK(assets::asset_release(server,h)==assets::ASSET_OK&&assets::asset_release(server,h)==assets::ASSET_INVALID);
    CHECK(assets::asset_unpin(server,h)==assets::ASSET_OK&&assets::asset_reload_memory(server,h,source,sizeof(source)-1)==assets::ASSET_BUSY);
    CHECK(assets::asset_retain(server,h)==assets::ASSET_OK&&assets::asset_unpin(server,h)==assets::ASSET_OK&&assets::asset_unpin(server,h)==assets::ASSET_INVALID);
    // Failed reload preserves the valid leased descriptor graph.
    constexpr char invalid[]="veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\tx\tX\ttext:999\tx\nend\n";
    CHECK(assets::asset_reload_memory(server,h,invalid,sizeof(invalid)-1)==assets::ASSET_OK);
    CHECK(assets::asset_pin_ready(server,h,type,&pin)==assets::ASSET_BUSY);
    CHECK(wait(server,h,&info)&&info.state==assets::ASSET_READY&&info.error.status==assets::ASSET_DECODE);
    const auto *same=static_cast<const SchemaFile *>(assets::asset_get(server,h,type));
    CHECK(same==resident);
    // Now unpinned, a successful reload really replaces the descriptor.
    constexpr char changed[]="veingine-schema\t1\ncomponent\tmod.new\tNew\tarchetype\toptional\nend\n";
    const auto revision=info.revision;
    CHECK(assets::asset_reload_memory(server,h,changed,sizeof(changed)-1)==assets::ASSET_OK&&wait(server,h,&info)&&info.revision==revision+1);
    CHECK(assets::asset_pin_ready(server,h,type,&pin)==assets::ASSET_OK);
    r=schema_file_data(static_cast<const SchemaFile *>(pin),&count);CHECK(r&&count==1&&!strcmp(r->key,"mod.new"));
    CHECK(assets::asset_release(server,h)==assets::ASSET_OK&&assets::asset_unpin(server,h)==assets::ASSET_OK);
    CHECK(assets::asset_unpin(server,h)==assets::ASSET_STALE&&!assets::asset_get(server,h,type));
    assets::asset_server_destroy(server);schema_file_destroy(heap);return 0;
}
