#include "veingine/schema/asset.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
namespace a=veingine::assets;namespace e=veingine::ecs;namespace s=veingine::schema;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
constexpr char skill[]="veingine-schema\t1\ncomponent\tmod.skill\tSkill\tsparse\toptional\nfield\trank\tRank\tu32\t7\nfield\tname\tName\ttext:32\tNovice\nend\n";
constexpr char marker[]="veingine-schema\t1\ncomponent\tmod.marker\tMarker\tarchetype\toptional\nend\n";
constexpr char marker2[]="veingine-schema\t2\ncomponent\tmod.marker\tMarker\tarchetype\toptional\nrequire\tnative.stats\nrequire\tmod.skill\nend\n";
constexpr char duplicate_edges[]="veingine-schema\t2\ncomponent\tmod.marker\tMarker\tarchetype\toptional\nrequire\tmod.skill\nrequire\tmod.skill\nend\n";
constexpr char self_edge[]="veingine-schema\t2\ncomponent\tmod.marker\tMarker\tarchetype\toptional\nrequire\tmod.marker\nend\n";
constexpr uint32_t native_default=11;
constexpr s::Property native_field{"value","Value",s::PropertyType::u32,0,0};
constexpr s::Schema native_schema{"native.stats","Native stats",&native_field,&native_default,{sizeof(uint32_t),alignof(uint32_t),e::ECS_ARCHETYPE},1,false};
constexpr char malformed[]="veingine-schema\t1\ncomponent\tx\tX\tsparse\toptional\nfield\tx\tX\tf32\tnan\nend\n";
bool wait(a::AssetServer *server,a::AssetHandle h,a::AssetState expected){
    const timespec delay{0,1000000};
    for(unsigned i=0;i<5000;++i){
        a::asset_pump(server,4);a::AssetInfo info{};if(a::asset_info(server,h,&info)!=a::ASSET_OK)return false;
        if(!info.pending)return info.state==expected;
        nanosleep(&delay,nullptr);
    }
    return false;
}
struct Foreign {
    a::AssetServer *server;
    a::AssetHandle handle;
    s::SchemaBundle *bundle;
    bool refused{};
    a::AssetStatus released{};
};
void *foreign_mutation(void *opaque){
    auto &c=*static_cast<Foreign *>(opaque);a::AssetError error{};
    c.refused=!s::schema_bundle_pin(c.server,&c.handle,1,8,1024,&error)&&error.status==a::ASSET_BUSY;
    c.released=s::schema_bundle_destroy(c.bundle);
    return nullptr;
}
a::AssetError scratch_decode(const a::AssetInput &,a::AssetArena *arena,void *,void **out){
    auto *v=static_cast<uint8_t *>(a::asset_allocate(arena,1,1));
    if(!v)return {a::asset_allocation_status(arena),0};
    *v=1;*out=v;return {a::ASSET_OK,0};
}
a::AssetError reentrant_finalize(const void *,a::AssetArena *arena,void *opaque,void **out){
    auto &c=*static_cast<Foreign *>(opaque);foreign_mutation(&c);
    return scratch_decode({},arena,nullptr,out);
}
struct ParallelRead {
    const s::SchemaBundle *bundle;
    bool started{},stop{},ok{};
    uint32_t reads{};
};
bool register_independent_world(const s::SchemaBundle *bundle){
    auto *w=e::ecs_create({8,8,8});if(!w)return false;
    const s::ComponentSpec native{&native_schema,nullptr,0};
    auto *db=s::schema_bundle_register_combined(bundle,w,&native,1,nullptr,0,1024,true);
    bool ok=false;
    if(db){
        const auto *tag=s::registry_find(db,"mod.marker"),*skill=s::registry_find(db,"mod.skill"),*stats=s::registry_find(db,"native.stats");
        e::EcsEntity subject{};
        if(tag&&skill&&stats&&e::ecs_spawn(w,{&tag->binding.component,1},&subject)==e::ECS_OK){
            const auto *x=static_cast<const uint32_t *>(e::ecs_get_const(w,subject,stats->binding.component));
            const auto *y=e::ecs_get_const(w,subject,skill->binding.component);char label[32]{};
            ok=x&&*x==native_default&&y&&s::property_format(skill->binding.schema->properties[0],y,label,sizeof(label))&&!strcmp(label,"7");
        }
        s::registry_destroy(db);
    }
    e::ecs_destroy(w);return ok;
}
void *parallel_read(void *opaque){
    auto &c=*static_cast<ParallelRead *>(opaque);
    __atomic_store_n(&c.started,true,__ATOMIC_RELEASE);
    c.ok=true;
    do{
        if(!register_independent_world(c.bundle)){c.ok=false;break;}
        ++c.reads;
    }while((c.reads<32||!__atomic_load_n(&c.stop,__ATOMIC_ACQUIRE))&&c.reads<100000);
    return nullptr;
}

}
int main(){
    auto *server=a::asset_server_create({nullptr,8,3,4,1,128,4096,1<<20,1024});
    a::AssetTypeId schema_type{},raw_type{};s::SchemaFileLimits file_limits{};file_limits.max_requirements=8;
    char diagnostic[128]{};auto one=file_limits;one.max_requirements=1;
    CHECK(!s::schema_file_decode(marker2,sizeof(marker2)-1,{},diagnostic,sizeof(diagnostic))); // legacy consumer rejects graph
    CHECK(!s::schema_file_decode(marker2,sizeof(marker2)-1,one,diagnostic,sizeof(diagnostic)));
    CHECK(!s::schema_file_decode(duplicate_edges,sizeof(duplicate_edges)-1,file_limits,diagnostic,sizeof(diagnostic)));
    CHECK(!s::schema_file_decode(self_edge,sizeof(self_edge)-1,file_limits,diagnostic,sizeof(diagnostic)));
    CHECK(server&&a::asset_register(server,s::schema_file_asset_loader(&file_limits),&schema_type)==a::ASSET_OK&&a::asset_register(server,a::raw_bytes_asset_loader(),&raw_type)==a::ASSET_OK);
    a::AssetHandle h[4]{};
    CHECK(a::asset_request_memory(server,schema_type,"mod/skill.schema",0,skill,sizeof(skill)-1,h)==a::ASSET_OK);
    CHECK(a::asset_request_memory(server,schema_type,"mod/marker.schema",0,marker,sizeof(marker)-1,h+1)==a::ASSET_OK);
    CHECK(a::asset_request_memory(server,raw_type,"mod/raw",0,skill,sizeof(skill)-1,h+2)==a::ASSET_OK);
    CHECK(a::asset_request_memory(server,schema_type,"mod/bad.schema",0,malformed,sizeof(malformed)-1,h+3)==a::ASSET_OK);
    a::AssetError error{};
    CHECK(!s::schema_bundle_pin(server,h,2,8,1024,&error)&&error.status==a::ASSET_BUSY);
    CHECK(wait(server,h[0],a::ASSET_READY)&&wait(server,h[1],a::ASSET_READY)&&wait(server,h[2],a::ASSET_READY)&&wait(server,h[3],a::ASSET_FAILED));
    CHECK(!s::schema_bundle_pin(server,h,3,8,1024,&error)&&error.status==a::ASSET_INVALID);
    CHECK(!s::schema_bundle_pin(server,h+3,1,8,1024,&error));
    const a::AssetHandle duplicated[]{h[0],h[0]};
    CHECK(!s::schema_bundle_pin(server,duplicated,2,8,1024,&error)&&error.status==a::ASSET_DECODE);
    CHECK(!s::schema_bundle_pin(server,h,2,8,1,&error));
    a::AssetInfo info{};CHECK(a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.references==1);
    CHECK(a::asset_info(server,h[1],&info)==a::ASSET_OK&&info.references==1);
    auto *bundle=s::schema_bundle_pin(server,h,2,8,1024,&error);CHECK(bundle&&error.status==a::ASSET_OK);
    uint32_t n{};const auto *schemas=s::schema_bundle_data(bundle,&n);
    CHECK(n==2&&!strcmp(schemas[0]->key,"mod.marker")&&!strcmp(schemas[1]->key,"mod.skill"));
    const auto *resident=static_cast<const s::SchemaFile *>(a::asset_get(server,h[0],schema_type));uint32_t count{};
    CHECK(s::schema_file_data(resident,&count)==schemas[1]&&count==1); // no duplicate graph
    Foreign foreign{server,h[0],bundle};pthread_t thread{};
    CHECK(pthread_create(&thread,nullptr,foreign_mutation,&foreign)==0&&pthread_join(thread,nullptr)==0);
    CHECK(foreign.refused&&foreign.released==a::ASSET_BUSY&&a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.references==2&&
          a::asset_info(server,h[1],&info)==a::ASSET_OK&&info.references==2);
    // Also refuse pin/destroy while a native owner finalizer is executing.
    foreign.refused=false;foreign.released=a::ASSET_OK;
    a::AssetTypeId callback_type{};a::AssetHandle probe{};
    CHECK(a::asset_register(server,{scratch_decode,reentrant_finalize,nullptr,&foreign},&callback_type)==a::ASSET_OK&&
          a::asset_request_memory(server,callback_type,"mod/reentrant",0,nullptr,0,&probe)==a::ASSET_OK&&wait(server,probe,a::ASSET_READY));
    CHECK(foreign.refused&&foreign.released==a::ASSET_BUSY&&a::asset_release(server,probe)==a::ASSET_OK&&
          a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.references==2&&
          a::asset_info(server,h[1],&info)==a::ASSET_OK&&info.references==2);
    // Retain one ordinary reference to prove reload can resume after the
    // owner finally destroys the exact bundle; the other is pin-only.
    CHECK(a::asset_release(server,h[1])==a::ASSET_OK);
    CHECK(a::asset_reload_memory(server,h[0],skill,sizeof(skill)-1)==a::ASSET_BUSY);
    auto *w=e::ecs_create({8,8,8});CHECK(w);
    const s::BundleRequirement cycle[]{{"mod.marker","mod.skill"},{"mod.skill","mod.marker"}},duplicate[]{{"mod.marker","mod.skill"},{"mod.marker","mod.skill"}},
        missing[]{{"mod.marker","missing"}},unknown_source[]{{"missing","mod.skill"}};
    CHECK(!s::schema_bundle_register(bundle,w,cycle,2,1024)&&e::ecs_stats(w).components==0);
    CHECK(!s::schema_bundle_register(bundle,w,duplicate,2,1024)&&e::ecs_stats(w).components==0);
    CHECK(!s::schema_bundle_register(bundle,w,missing,1,1024)&&e::ecs_stats(w).components==0);
    CHECK(!s::schema_bundle_register(bundle,w,unknown_source,1,1024)&&e::ecs_stats(w).components==0);
    auto *db=s::schema_bundle_register(bundle,w,cycle,1,1024);CHECK(db&&e::ecs_stats(w).components==2);
    const auto *tag=s::registry_find(db,"mod.marker"),*skill_entry=s::registry_find(db,"mod.skill");
    CHECK(tag&&skill_entry);e::EcsEntity subject{};
    CHECK(e::ecs_spawn(w,{&tag->binding.component,1},&subject)==e::ECS_OK&&e::ecs_has(w,subject,skill_entry->binding.component));
    const auto *value=e::ecs_get_const(w,subject,skill_entry->binding.component);char label[64]{};
    CHECK(value&&s::property_format(schemas[1]->properties[0],value,label,sizeof(label))&&!strcmp(label,"7"));
    CHECK(s::property_format(schemas[1]->properties[1],value,label,sizeof(label))&&!strcmp(label,"Novice"));
    s::registry_destroy(db);e::ecs_destroy(w);CHECK(s::schema_bundle_destroy(bundle)==a::ASSET_OK);
    CHECK(a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.references==1&&info.revision==1&&
          a::asset_info(server,h[1],&info)==a::ASSET_STALE);
    CHECK(a::asset_reload_memory(server,h[0],skill,sizeof(skill)-1)==a::ASSET_OK&&wait(server,h[0],a::ASSET_READY)&&
          a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.revision==2&&a::asset_release(server,h[0])==a::ASSET_OK);
    CHECK(a::asset_info(server,h[0],&info)==a::ASSET_STALE);
    // Genuine file-authored v2 requirement edges, including custom-to-native.
    CHECK(a::asset_request_memory(server,schema_type,"mod/skill.schema",0,skill,sizeof(skill)-1,h)==a::ASSET_OK);
    CHECK(a::asset_request_memory(server,schema_type,"mod/marker2.schema",0,marker2,sizeof(marker2)-1,h+1)==a::ASSET_OK);
    CHECK(wait(server,h[0],a::ASSET_READY)&&wait(server,h[1],a::ASSET_READY));
    bundle=s::schema_bundle_pin(server,h,2,8,1024,&error);CHECK(bundle&&s::schema_bundle_requirement_count(bundle)==2);
    const auto *file=static_cast<const s::SchemaFile *>(a::asset_get(server,h[1],schema_type));
    const auto *edges=s::schema_file_requirements(file,&count);CHECK(edges&&count==2&&!strcmp(edges[0].required,"mod.skill")&&!strcmp(edges[1].required,"native.stats"));
    CHECK(a::asset_release(server,h[0])==a::ASSET_OK&&a::asset_release(server,h[1])==a::ASSET_OK);
    w=e::ecs_create({8,8,8});CHECK(w);
    CHECK(!s::schema_bundle_register(bundle,w,nullptr,0,1024)&&e::ecs_stats(w).components==0);
    const char *back[]{"mod.marker"};const s::ComponentSpec native_cycle{&native_schema,back,1};
    CHECK(!s::schema_bundle_register_combined(bundle,w,&native_cycle,1,nullptr,0,1024,true)&&e::ecs_stats(w).components==0);
    const s::ComponentSpec native{&native_schema,nullptr,0};
    CHECK(!s::schema_bundle_register_combined(bundle,w,&native,1,nullptr,0,1024)&&e::ecs_stats(w).components==0);
    db=s::schema_bundle_register_combined(bundle,w,&native,1,nullptr,0,1024,true);CHECK(db&&e::ecs_stats(w).components==3);
    tag=s::registry_find(db,"mod.marker");skill_entry=s::registry_find(db,"mod.skill");const auto *native_entry=s::registry_find(db,"native.stats");
    CHECK(tag&&skill_entry&&native_entry&&e::ecs_spawn(w,{&tag->binding.component,1},&subject)==e::ECS_OK&&
          e::ecs_has(w,subject,skill_entry->binding.component)&&e::ecs_has(w,subject,native_entry->binding.component));
    const auto *stats=static_cast<const uint32_t *>(e::ecs_get_const(w,subject,native_entry->binding.component));
    CHECK(stats&&*stats==native_default);
    s::registry_destroy(db);e::ecs_destroy(w);
    // A pinned file graph can supply immutable data to another thread's own
    // ECS world without reading mutable AssetServer slots/metadata. The owner
    // churns unrelated assets while the reader repeatedly registers worlds.
    ParallelRead parallel{bundle};CHECK(pthread_create(&thread,nullptr,parallel_read,&parallel)==0);
    for(uint32_t i=0;i<50000&&!__atomic_load_n(&parallel.started,__ATOMIC_ACQUIRE);++i)usleep(100);
    CHECK(__atomic_load_n(&parallel.started,__ATOMIC_ACQUIRE));
    bool ok=true;
    for(uint32_t i=0;i<64&&ok;++i){
        a::AssetHandle churn{};
        ok=a::asset_request_memory(server,raw_type,"mod/churn",i,skill,sizeof(skill)-1,&churn)==a::ASSET_OK&&
           wait(server,churn,a::ASSET_READY)&&a::asset_release(server,churn)==a::ASSET_OK;
    }
    __atomic_store_n(&parallel.stop,true,__ATOMIC_RELEASE);
    CHECK(pthread_join(thread,nullptr)==0&&ok&&parallel.ok&&parallel.reads>=32);
    CHECK(s::schema_bundle_destroy(bundle)==a::ASSET_OK&&a::asset_info(server,h[0],&info)==a::ASSET_STALE&&
          a::asset_info(server,h[1],&info)==a::ASSET_STALE);
    // Deliberate native caller contract violation: consuming someone else's
    // pin is not supported. The owner teardown diagnoses the invalid unpin
    // but still cleans every independent remaining pin and bundle metadata.
    CHECK(a::asset_request_memory(server,schema_type,"mod/skill.schema",0,skill,sizeof(skill)-1,h)==a::ASSET_OK);
    CHECK(a::asset_request_memory(server,schema_type,"mod/marker.schema",0,marker,sizeof(marker)-1,h+1)==a::ASSET_OK);
    CHECK(wait(server,h[0],a::ASSET_READY)&&wait(server,h[1],a::ASSET_READY));
    bundle=s::schema_bundle_pin(server,h,2,8,1024,&error);CHECK(bundle);
    CHECK(a::asset_unpin(server,h[1])==a::ASSET_OK&&s::schema_bundle_destroy(bundle)==a::ASSET_INVALID);
    CHECK(a::asset_info(server,h[0],&info)==a::ASSET_OK&&info.references==1&&
          a::asset_info(server,h[1],&info)==a::ASSET_OK&&info.references==1&&
          a::asset_release(server,h[0])==a::ASSET_OK&&a::asset_release(server,h[1])==a::ASSET_OK);
    CHECK(s::schema_bundle_destroy(nullptr)==a::ASSET_OK&&a::asset_server_destroy(server)==a::ASSET_OK);
    printf("Bundle owner admission and immutable parallel registration: %u genuine independent worlds PASS\n",parallel.reads);
    puts("SchemaFile v2: explicit require edges, legacy opt-in rejection, native/custom atomic registration and cycle rollback");
    puts("Schema bundle: typed assets, exact pinned graph, atomic require/default closure, invalid candidate rollback");
    return 0;
}
