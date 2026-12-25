#include "native_fixture.h"
#include "veingine/ecsdb/native.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/loop/core.hpp"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
struct Score {uint32_t value,unreflected;};
constexpr Score initial{3,42};
constexpr s::Property fields[]{{"value","Value",s::PropertyType::u32,offsetof(Score,value),0}};
bool valid(const void *p){return static_cast<const Score *>(p)->value<=100;}
constexpr s::Schema score{"score","Score",fields,&initial,{sizeof(Score),alignof(Score),e::ECS_ARCHETYPE},1,false,valid};
void check(bool yes,const char *label){if(!yes){fprintf(stderr,"Native ECSDB: %s\n",label);exit(1);}}
constexpr s::Schema tag{"tag","Tag",nullptr,nullptr,{0,1,e::ECS_SPARSE},0,false};
struct Fixture {
    e::EcsWorld *ecs{};
    d::Database *db{};
    e::EcsComponent score{},tag{};
};
Fixture create(){
    Fixture f{};f.ecs=e::ecs_create({4,8,16});
    check(f.ecs&&e::ecs_register(f.ecs,score.storage,&f.score)==e::ECS_OK&&e::ecs_register(f.ecs,tag.storage,&f.tag)==e::ECS_OK&&e::ecs_require(f.ecs,f.score,f.tag)==e::ECS_OK,"register score/tag requirement");
    const d::Binding bindings[]{{&score,f.score},{&tag,f.tag}};f.db=d::database_create(f.ecs,bindings,2,4096);check(f.db,"registry");
    return f;
}
void destroy(Fixture &f){d::database_destroy(f.db);e::ecs_destroy(f.ecs);}
bool fixed(e::EcsWorld *,const sch::SystemFrame &frame,void *user){
    return frame.phase==sch::Phase::Fixed&&frame.tick&&
        d::native_session_tick(static_cast<d::NativeSession *>(user),frame.tick->step_ns)==VNG_OK;
}
const Score *get(const Fixture &f,vng_entity entity){
    return static_cast<const Score *>(e::ecs_get_const(f.ecs,{entity.index,entity.generation},f.score));
}
struct Worker {d::NativeSession *session;vng_status result;};
void *other_thread(void *opaque){
    auto &w=*static_cast<Worker *>(opaque);w.result=d::native_session_tick(w.session,1);return nullptr;
}
struct ReadProbe {
    d::NativeSession *session{};
    vng_entity entity{};
    uint32_t score{},tag{},ticks{},detached{};
    bool stale{};
};
extern "C" vng_status probe_attach(void *opaque,const vng_ecsdb_api_v1 *api){
    auto &p=*static_cast<ReadProbe *>(opaque);uint64_t size{};
    if(api->component_find(api->context,"score",&p.score,&size)!=VNG_OK||size!=4||
       api->component_find(api->context,"tag",&p.tag,&size)!=VNG_OK||size!=0||
       api->draft_reset(api->context)!=VNG_DENIED)return VNG_INVALID;
    return VNG_OK;
}
extern "C" vng_status probe_tick(void *opaque,const vng_ecsdb_api_v1 *api,uint64_t){
    auto &p=*static_cast<ReadProbe *>(opaque);++p.ticks;
    if(d::native_session_tick(p.session,1)!=VNG_BAD_STATE||d::native_session_close(p.session)!=VNG_BAD_STATE)return VNG_INVALID;
    uint8_t bytes[4]{};
    if(p.stale)return api->entity_read(api->context,p.entity,p.score,bytes,sizeof(bytes))==VNG_STALE?VNG_OK:VNG_INVALID;
    if(api->entity_read(api->context,p.entity,p.score,bytes,sizeof(bytes))!=VNG_OK||bytes[0]!=3||
       api->entity_read(api->context,p.entity,p.tag,nullptr,0)!=VNG_OK||
       api->entity_property(api->context,p.entity,p.score,"value","99")!=VNG_DENIED||
       api->entity_despawn(api->context,p.entity)!=VNG_DENIED)return VNG_INVALID;
    return VNG_OK;
}
extern "C" void probe_detach(void *opaque,const vng_ecsdb_api_v1 *){++static_cast<ReadProbe *>(opaque)->detached;}
extern "C" vng_status throw_attach(void *,const vng_ecsdb_api_v1 *){throw 1;}
extern "C" vng_status throw_tick(void *,const vng_ecsdb_api_v1 *,uint64_t){throw 2;}
extern "C" void throw_detach(void *,const vng_ecsdb_api_v1 *){throw 3;}
void exceptions(){
    auto f=create();
    ReadProbe p{};
    vng_native_module_v1 module{VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),VNG_ECSDB_READ,throw_attach,throw_tick,throw_detach};
    char error[128]{};
    check(d::native_session_open(f.db,module,VNG_ECSDB_READ,&p,&p.session,error,sizeof(error))==VNG_BACKEND_ERROR&&
        !p.session&&strstr(error,"attach threw")&&!e::ecs_stats(f.ecs).entities,"throwing C++ attach releases failed session");
    module.attach=probe_attach;
    check(d::native_session_open(f.db,module,VNG_ECSDB_READ,&p,&p.session)==VNG_OK&&
        d::native_session_tick(p.session,1)==VNG_BACKEND_ERROR&&strstr(d::native_session_error(p.session),"tick threw")&&
        d::native_session_tick(p.session,1)==VNG_FAULTED,"throwing C++ tick faults session");
    check(d::native_session_close(p.session)==VNG_BACKEND_ERROR&&!e::ecs_stats(f.ecs).entities,"throwing detach still releases session");
    destroy(f);
}
void read_only(){
    auto f=create();
    const e::EcsComponent ids[]{f.score,f.tag};const void *values[]{&initial,nullptr};
    e::EcsEntity old{};check(e::ecs_spawn_many_values(f.ecs,{ids,2},values,1,&old)==e::ECS_OK,"actual existing entity");
    const vng_native_module_v1 module{VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),VNG_ECSDB_READ,probe_attach,probe_tick,probe_detach};
    ReadProbe p{};
    check(d::native_session_open(f.db,module,VNG_ECSDB_READ,&p,&p.session)==VNG_OK&&
        d::native_session_entity(p.session,old,&p.entity)==VNG_OK,"C++ callback over same C ABI, read-only host stamp");
    check(d::native_session_tick(p.session,1)==VNG_OK&&p.ticks==1&&get(f,p.entity)->value==3,
        "read-only capability, tag encoded, reentry denied, actual existing data unchanged");
    check(e::ecs_despawn(f.ecs,old)==e::ECS_OK,"remove entity");
    e::EcsEntity updated{};check(e::ecs_spawn_many_values(f.ecs,{ids,2},values,1,&updated)==e::ECS_OK&&
        updated.index==old.index&&updated.generation!=old.generation,"actual generation reuse");
    p.stale=true;
    check(d::native_session_tick(p.session,1)==VNG_OK&&p.ticks==2&&e::ecs_alive(f.ecs,updated),"old handle rejected after generation reuse");
    check(d::native_session_close(p.session)==VNG_OK&&p.detached==1,"C++ detach");
    destroy(f);
}
}
int main(){
    read_only();exceptions();
    auto f=create();const auto module=native_fixture_module();
    d::NativeSession *session=nullptr;NativeFixture state{};char error[256]{};
    auto wrong=module;wrong.version++;
    check(d::native_session_open(f.db,wrong,VNG_ECSDB_CAPS_V1,&state,&session,error,sizeof(error))==VNG_INVALID&&!session&&!state.attached,
        "unknown version rejected before C callback");
    wrong=module;wrong.size--;
    check(d::native_session_open(f.db,wrong,VNG_ECSDB_CAPS_V1,&state,&session)==VNG_INVALID&&!session,
        "wrong ABI size");
    check(d::native_session_open(f.db,module,VNG_ECSDB_READ,&state,&session)==VNG_INVALID&&!session,
        "explicit missing capability refused");
    state.fail_attach=1;
    check(d::native_session_open(f.db,module,VNG_ECSDB_CAPS_V1,&state,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&
        !session&&state.attached==1&&!state.detached&&!e::ecs_stats(f.ecs).entities,
        "failed attach leaves world unchanged, no published session");
    state={};
    check(d::native_session_open(f.db,module,VNG_ECSDB_CAPS_V1,&state,&session,error,sizeof(error))==VNG_OK&&session&&
        state.attached==1&&!e::ecs_stats(f.ecs).entities,"actual C attach, no world mutation");
    check(state.api->draft_reset(state.api->context)==VNG_BAD_STATE,"API outside callback forbidden");
    Worker worker{session,VNG_OK};pthread_t thread{};
    check(pthread_create(&thread,nullptr,other_thread,&worker)==0&&pthread_join(thread,nullptr)==0&&worker.result==VNG_BAD_STATE&&!state.ticks,
        "wrong owner thread rejected");
    // Run the real C callback through the engine's fixed scheduler/loop.
    constexpr uint64_t step_ns=16666667;
    auto *schedule=sch::schedule_create(f.ecs,nullptr,{1,1,0});check(schedule,"native schedule");
    const sch::Access access{f.score,sch::AccessMode::Write};
    sch::SystemId id{};
    // Structural operations require exclusive owner outside a parallel access
    // batch. Mark the trusted native callback as non-parallel.
    check(sch::schedule_add(schedule,{sch::Phase::Fixed,fixed,session,&access,1,false,1},&id)==sch::SCHEDULE_OK&&
          sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"schedule real C module");
    loop::LoopState ls{};
    check(loop::loop_init(&ls,{step_ns,step_ns,1,0},0)==loop::LOOP_OK,"fixed loop");
    const auto cb=sch::schedule_callbacks(schedule);
    check(loop::loop_frame(&ls,step_ns,cb)==loop::LOOP_OK&&state.ticks==1&&state.observed==5&&
        get(f,state.own)&&get(f,state.own)->value==7&&get(f,state.own)->unreflected==42&&
        e::ecs_has(f.ecs,{state.own.index,state.own.generation},f.tag),
        "C module spawns and edits actual native value, preserves unreflected field");
    // Another session can stamp the same entity, but its token cannot be used
    // through the first session; each module sees only its local context.
    NativeFixture two{};d::NativeSession *second{};
    check(d::native_session_open(f.db,module,VNG_ECSDB_CAPS_V1,&two,&second)==VNG_OK&&
        d::native_session_entity(second,{state.own.index,state.own.generation},&state.foreign)==VNG_OK&&
        state.foreign.session!=state.own.session,"session-qualified entity");
    check(d::native_session_close(second)==VNG_OK&&two.detached==1,"second detached");
    check(loop::loop_frame(&ls,2*step_ns,cb)==loop::LOOP_OK&&state.ticks==2&&state.observed==7&&
        !e::ecs_stats(f.ecs).entities,"C module rejects foreign/stale entities, despawns actual entity");
    sch::schedule_destroy(schedule);
    vng_entity untouched{44,55,66};
    check(d::native_session_entity(session,{state.own.index,state.own.generation},&untouched)==VNG_STALE&&untouched.session==44,
        "stale entity stamping leaves output unchanged");
    state.fail_tick=1;check(d::native_session_tick(session,step_ns)==VNG_BACKEND_ERROR&&
        strstr(d::native_session_error(session),"callback failed")&&d::native_session_tick(session,step_ns)==VNG_FAULTED,
        "failed tick faults module, no replay");
    check(d::native_session_close(session)==VNG_OK&&state.detached==1&&state.outside_status==VNG_BAD_STATE,
        "detach exactly once and cannot mutate world");
    destroy(f);
    puts("Native C ABI: real C11 attach/tick/detach, ECS draft + property, canonical wire, foreign/stale handles and fault isolation PASS");
}
