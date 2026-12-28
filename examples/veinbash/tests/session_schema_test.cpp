#include "content/session_schema.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace s=veingine::schema;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
constexpr char first[]="veingine-schema\t1\ncomponent\tmod.skill\tSkill\tsparse\toptional\nfield\tvalue\tValue\tu32\t9\nend\n";
constexpr char second[]="veingine-schema\t2\ncomponent\tmod.marker\tMarker\tarchetype\toptional\nrequire\tmod.skill\nend\n";
constexpr char bad[]="veingine-schema\t1\ncomponent\tbad\tBad\tsparse\toptional\nfield\tvalue\tValue\tf32\tnan\nend\n";
constexpr v::ContentLimits limits{64,1<<20,1<<20,65536,100000};
bool wait(a::AssetServer *server,a::AssetHandle h,void *){
    a::AssetInfo info{};return veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY;
}
a::AssetServer *open(const char *root,a::AssetTypeId *raw){
    auto *server=a::asset_server_create({root,8,3,2,1,128,65536,1<<20,1024});
    if(!server||a::asset_register(server,a::raw_bytes_asset_loader(),raw)!=a::ASSET_OK){a::asset_server_destroy(server);return nullptr;}
    return server;
}
struct ForeignSession {
    a::AssetServer *server;
    a::AssetTypeId raw;
    const char *const *keys;
    v::SessionSchemas *state;
    v::ContentLimits *configured;
    uint64_t *output;
    bool loaded{};
    a::AssetStatus released{};
};
void *foreign_session_load(void *opaque){
    auto &c=*static_cast<ForeignSession *>(opaque);
    c.loaded=v::session_schemas_load(*c.state,c.server,c.raw,c.keys,2,*c.configured,1234,c.output,wait,nullptr);
    return nullptr;
}
void *foreign_session_release(void *opaque){
    auto &c=*static_cast<ForeignSession *>(opaque);
    c.released=v::session_schemas_release(*c.state);
    return nullptr;
}
struct Delayed {const s::SchemaBundle *bundle{};bool started{},destroying{},allow_read{},done{},read{};};
a::AssetError delayed(const a::AssetInput &,a::AssetArena *arena,void *opaque,void **out){
    auto &d=*static_cast<Delayed *>(opaque);__atomic_store_n(&d.started,true,__ATOMIC_RELEASE);
    const timespec poll{0,1000000};while(!__atomic_load_n(&d.allow_read,__ATOMIC_ACQUIRE))nanosleep(&poll,nullptr);
    uint32_t n{};const auto *schemas=s::schema_bundle_data(d.bundle,&n);char value[32]{};
    const bool read=schemas&&n==2&&!strcmp(schemas[1]->key,"mod.skill")&&s::property_format(schemas[1]->properties[0],schemas[1]->initial,value,sizeof(value))&&!strcmp(value,"9");
    __atomic_store_n(&d.read,read,__ATOMIC_RELEASE);__atomic_store_n(&d.done,true,__ATOMIC_RELEASE);
    *out=a::asset_allocate(arena,1,1);return {*out?a::ASSET_OK:a::asset_allocation_status(arena),0};
}
void *permit_after_destroy(void *opaque){
    auto &d=*static_cast<Delayed *>(opaque);const timespec poll{0,1000000};
    while(!__atomic_load_n(&d.destroying,__ATOMIC_ACQUIRE))nanosleep(&poll,nullptr);
    const timespec delay{0,10000000};nanosleep(&delay,nullptr);
    __atomic_store_n(&d.allow_read,true,__ATOMIC_RELEASE);return nullptr;
}
bool file(const char *root,const char *name,const char *data,size_t bytes){
    char path[256];const int n=snprintf(path,sizeof(path),"%s/%s",root,name);if(n<0||size_t(n)>=sizeof(path))return false;
    FILE *f=fopen(path,"wbx");if(!f)return false;const bool ok=fwrite(data,1,bytes,f)==bytes;return fclose(f)==0&&ok;
}
}
int main(){
    char dir[]="/tmp/veinbash-schema-session-XXXXXX";CHECK(mkdtemp(dir)&&
        file(dir,"a.schema",first,sizeof(first)-1)&&file(dir,"b.schema",second,sizeof(second)-1)&&file(dir,"bad.schema",bad,sizeof(bad)-1));
    const char *keys[]{"a.schema","b.schema"};const v::SessionSourceBytes exact[]{{keys[0],reinterpret_cast<const uint8_t *>(first),sizeof(first)-1},
        {keys[1],reinterpret_cast<const uint8_t *>(second),sizeof(second)-1}};
    uint64_t expected{};CHECK(v::session_schema_fingerprint(1234,exact,2,&expected));
    const char *missing[]{"a.schema","missing.schema"},*malformed[]{"a.schema","bad.schema"},*duplicate[]{"a.schema","a.schema"};
    const char *const *invalids[]{missing,malformed,duplicate};
    for(const auto *invalid:invalids){
        a::AssetTypeId raw{};auto *server=open(dir,&raw);CHECK(server);
        v::SessionSchemas state{};auto configured=limits;uint64_t output=777;
        CHECK(!v::session_schemas_load(state,server,raw,invalid,2,configured,1234,&output,wait,nullptr)&&
              !state.bundle&&!configured.schema_bundle&&output==777);
        // All ordinary request refs released; only canceled pending work can remain.
        CHECK(a::asset_stats(server).ready==0);
        CHECK(a::asset_server_destroy(server)==a::ASSET_OK);
    }
    {
        a::AssetTypeId raw{};auto *server=open(dir,&raw);CHECK(server);
        v::SessionSchemas state{};auto configured=limits;uint64_t output=777;
        ForeignSession foreign{server,raw,keys,&state,&configured,&output};pthread_t thread{};
        CHECK(pthread_create(&thread,nullptr,foreign_session_load,&foreign)==0&&pthread_join(thread,nullptr)==0);
        CHECK(!foreign.loaded&&!state.bundle&&!state.type.index&&!configured.schema_bundle&&output==777&&!a::asset_stats(server).entries);
        CHECK(v::session_schemas_load(state,server,raw,keys,2,configured,1234,&output,wait,nullptr)&&output==expected&&configured.schema_bundle==state.bundle);
        CHECK(a::asset_stats(server).ready==2&&a::asset_stats(server).pending==0);
        a::AssetHandle reused{};
        CHECK(a::asset_request_memory(server,state.type,keys[0],0,first,sizeof(first)-1,&reused)==a::ASSET_OK);
        a::AssetInfo info{};CHECK(a::asset_info(server,reused,&info)==a::ASSET_OK&&info.references==2&&a::asset_release(server,reused)==a::ASSET_OK&&
              a::asset_reload_memory(server,reused,first,sizeof(first)-1)==a::ASSET_BUSY);
        auto *bundle=state.bundle;
        CHECK(pthread_create(&thread,nullptr,foreign_session_release,&foreign)==0&&pthread_join(thread,nullptr)==0);
        CHECK(foreign.released==a::ASSET_BUSY&&state.bundle==bundle&&configured.schema_bundle==bundle&&
              a::asset_info(server,reused,&info)==a::ASSET_OK&&info.references==1&&
              a::asset_reload_memory(server,reused,first,sizeof(first)-1)==a::ASSET_BUSY);
        CHECK(v::session_schemas_release(state)==a::ASSET_OK&&!state.bundle&&
              a::asset_info(server,reused,&info)==a::ASSET_STALE&&!a::asset_stats(server).ready);
        a::asset_server_destroy(server);
    }
    {
        a::AssetTypeId raw{};auto *server=open(dir,&raw);CHECK(server);
        v::SessionSchemas state{};auto configured=limits;uint64_t output{};
        CHECK(v::session_schemas_load(state,server,raw,keys,2,configured,1234,&output,wait,nullptr));
        Delayed d{state.bundle};a::AssetTypeId type{};a::AssetHandle loading{};
        CHECK(a::asset_register(server,{delayed,nullptr,nullptr,&d},&type)==a::ASSET_OK&&
              a::asset_request_memory(server,type,"delayed",0,first,sizeof(first)-1,&loading)==a::ASSET_OK);
        const timespec poll{0,1000000};
        for(unsigned i=0;i<2000&&!__atomic_load_n(&d.started,__ATOMIC_ACQUIRE);++i)nanosleep(&poll,nullptr);
        CHECK(__atomic_load_n(&d.started,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&d.done,__ATOMIC_ACQUIRE)&&
              a::asset_stats(server).pending==1&&a::asset_release(server,loading)==a::ASSET_OK);
        // Ordinary destruction cannot invalidate the immutable bundle.
        // Terminal join waits for the canceled decoder before normal release.
        CHECK(a::asset_server_destroy(server)==a::ASSET_BUSY);
        pthread_t permit{};CHECK(pthread_create(&permit,nullptr,permit_after_destroy,&d)==0);
        __atomic_store_n(&d.destroying,true,__ATOMIC_RELEASE);
        CHECK(a::asset_server_quiesce(server)==a::ASSET_OK&&pthread_join(permit,nullptr)==0&&
              !a::asset_stats(server).pending);
        CHECK(a::asset_server_destroy(server)==a::ASSET_BUSY);
        CHECK(v::session_schemas_release(state)==a::ASSET_OK&&!state.bundle);
        CHECK(a::asset_server_destroy(server)==a::ASSET_OK);
        CHECK(__atomic_load_n(&d.done,__ATOMIC_ACQUIRE)&&__atomic_load_n(&d.read,__ATOMIC_ACQUIRE));
    }
    const char *cleanup[]{"a.schema","b.schema","bad.schema"};
    for(const char *key:cleanup){char path[256];snprintf(path,sizeof(path),"%s/%s",dir,key);CHECK(unlink(path)==0);}
    CHECK(rmdir(dir)==0);
    puts("Session schema: exact single-read fingerprint, missing/malformed/duplicate rollback, normal pin release and canceled delayed decoder join PASS");
}
