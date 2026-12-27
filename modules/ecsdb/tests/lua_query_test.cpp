#include "veingine/ecsdb/lua_query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/script/native.hpp"
#include "veingine/script/asset.hpp"
#include "veingine/script/system.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/loop/core.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace l=veingine::script;
namespace a=veingine::assets;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
char error[512]{};
void check(bool yes,const char *label){if(!yes){fprintf(stderr,"Lua ECSDB: %s (%s)\n",label,error);exit(1);}}
struct Score {uint32_t value;int32_t signed32;int64_t signed64;uint64_t unsigned64;float f;double g;bool flag;char name[16];uint32_t hidden;};
constexpr Score initial{0,-123,INT64_MIN,UINT64_MAX,1.25f,2.5,true,"forge",777};
constexpr s::Property fields[]{
    {"value","Value",s::PropertyType::u32,offsetof(Score,value),0},
    {"signed32","Signed32",s::PropertyType::i32,offsetof(Score,signed32),0},
    {"signed64","Signed64",s::PropertyType::i64,offsetof(Score,signed64),0},
    {"unsigned64","Unsigned64",s::PropertyType::u64,offsetof(Score,unsigned64),0},
    {"f","F",s::PropertyType::f32,offsetof(Score,f),0},
    {"g","G",s::PropertyType::f64,offsetof(Score,g),0},
    {"flag","Flag",s::PropertyType::boolean,offsetof(Score,flag),0},
    {"name","Name",s::PropertyType::text,offsetof(Score,name),sizeof(initial.name)}
};
constexpr s::Schema score{"score","Score",fields,&initial,{sizeof(Score),alignof(Score),e::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(fields[0])),false};
constexpr uint32_t zero=0;
constexpr s::Property sparse_fields[]{{"value","Value",s::PropertyType::u32,0,0}};
constexpr s::Schema mark{"mark","Mark",sparse_fields,&zero,{4,4,e::ECS_SPARSE},1,false};
constexpr s::Schema tag{"tag","Tag",nullptr,nullptr,{0,1,e::ECS_SPARSE},0,false};
constexpr s::Schema excluded{"excluded","Excluded",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
struct Fixture{e::EcsWorld *world{};d::Database *db{};e::EcsComponent score{},mark{},tag{},excluded{},instance{};e::EcsEntity first{};};
Fixture create(uint32_t capacity){
    Fixture f{};f.world=e::ecs_create({capacity,16,16});
    check(f.world&&e::ecs_register(f.world,score.storage,&f.score)==e::ECS_OK&&
          e::ecs_register(f.world,mark.storage,&f.mark)==e::ECS_OK&&
          e::ecs_register(f.world,tag.storage,&f.tag)==e::ECS_OK&&
          e::ecs_register(f.world,excluded.storage,&f.excluded)==e::ECS_OK&&
          l::script_register_component(f.world,&f.instance)==e::ECS_OK&&
          e::ecs_require(f.world,f.score,f.tag)==e::ECS_OK,"create registry");
    const d::Binding binding[]{{&score,f.score},{&mark,f.mark},{&tag,f.tag},{&excluded,f.excluded}};
    f.db=d::database_create(f.world,binding,4,4096);check(f.db,"database");return f;
}
void destroy(Fixture &f){d::database_destroy(f.db);e::ecs_destroy(f.world);}
e::EcsEntity spawn(Fixture &f,uint32_t value,bool dense=true,bool sparse=false,bool blocked=false){
    e::EcsComponent ids[3]{};uint32_t n=0;if(dense)ids[n++]=f.score;if(sparse)ids[n++]=f.mark;if(blocked)ids[n++]=f.excluded;
    e::EcsEntity entity{};check(e::ecs_spawn(f.world,{ids,n},&entity)==e::ECS_OK,"spawn");
    Score v=initial;v.value=value;
    if(dense)check(e::ecs_set(f.world,entity,f.score,&v)==e::ECS_OK,"score");
    if(sparse)check(e::ecs_set(f.world,entity,f.mark,&value)==e::ECS_OK,"mark");
    return entity;
}
l::ScriptVm *create_vm(size_t memory=1u<<20,uint64_t native=1000000000,int instructions=100000000,uint32_t refs=8){
    auto *vm=l::script_create({memory,16384,instructions,refs,l::SCRIPT_RESTRICTED,native},error,sizeof(error));check(vm,"VM");return vm;
}
void load(l::ScriptVm *vm,const char *src){check(l::script_load(vm,"query_fixture",src,strlen(src),error,sizeof(error))==l::SCRIPT_OK,"load Lua");}
void call(l::ScriptVm *vm,const char *name,l::ScriptStatus expected=l::SCRIPT_OK){
    const auto status=l::script_call(vm,name,nullptr,0,nullptr,nullptr,error,sizeof(error));
    if(status!=expected)fprintf(stderr,"call %s: %d != %d\n",name,int(status),int(expected));
    check(status==expected,name);
}
void free_read(Fixture &f){check(e::ecs_lock_read(f.world),"read lock released");e::ecs_unlock_read(f.world);check(e::ecs_get(f.world,f.first,f.score),"mutable getter recovered");}
int guard(lua_State *st){
    auto &f=*static_cast<Fixture *>(l::script_native_context(st));
    Score v=initial;e::EcsEntity ent{};
    if(e::ecs_get(f.world,f.first,f.score)||e::ecs_set(f.world,f.first,f.score,&v)==e::ECS_OK||
       e::ecs_spawn(f.world,{},&ent)==e::ECS_OK||e::ecs_despawn(f.world,f.first)==e::ECS_OK)
        return luaL_error(st,"read barrier violated");
    return 0;
}
int observe(lua_State *st){auto *visits=static_cast<uint32_t *>(l::script_native_context(st));++*visits;return 0;}
void script_system(Fixture &f,l::ScriptVm *vm,const char *callback=nullptr){
    uint32_t visits=0;check(l::script_register(vm,nullptr,"observed",observe,&visits,error,sizeof(error))==l::SCRIPT_OK,"observe");
    auto *server=a::asset_server_create({nullptr,8,2,4,1,128,4096,65536,256});
    a::AssetTypeId type{};a::AssetHandle ref{};
    const char *code=callback?callback:"return function(i,g,dt) local sum=0; local n,stopped=query({'score'},{'excluded'},'score',function(n,e,p) for j=1,n do sum=sum+p(j,'value') end end); assert(n==3 and sum==26 and not stopped and dt==1); observed() end";
    check(server&&a::asset_register(server,l::callback_asset_loader(vm),&type)==a::ASSET_OK&&
         a::asset_request_memory(server,type,"test/query.lua",0,code,strlen(code),&ref)==a::ASSET_OK,"asset request");
    for(unsigned i=0;i<2000&&!a::asset_get(server,ref,type);++i){a::asset_pump(server,4);usleep(1000);}
    check(a::asset_get(server,ref,type),"actual callback asset");
    e::EcsEntity en{};check(e::ecs_spawn(f.world,{&f.instance,1},&en)==e::ECS_OK,"script instance");
    const l::ScriptInstance inst{ref,sch::Phase::Fixed,0,true};
    check(e::ecs_set(f.world,en,f.instance,&inst)==e::ECS_OK,"script instance data");
    auto *system=l::script_system_create(f.world,f.instance,vm,8,server,type);
    auto *schedule=sch::schedule_create(f.world,nullptr,{1,0,0});sch::SystemId id{};
    check(system&&schedule&&sch::schedule_add(schedule,{sch::Phase::Fixed,l::script_system_callback,system,nullptr,0,false,0},&id)==sch::SCHEDULE_OK&&
          sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"exclusive script schedule");
    loop::LoopState ls{};
    check(loop::loop_init(&ls,{1000000000,2000000000,2,0},0)==loop::LOOP_OK&&
          loop::loop_frame(&ls,1000000000,sch::schedule_callbacks(schedule))==loop::LOOP_OK&&visits==1,"actual fixed ScriptSystem query");
    sch::schedule_destroy(schedule);l::script_system_destroy(system);a::asset_server_destroy(server);
}
void correctness(){
    auto f=create(32);f.first=spawn(f,5);spawn(f,8,true,true);spawn(f,13);spawn(f,90,true,true,true);spawn(f,3,false,true);spawn(f,1,false);
    auto *vm=create_vm();d::LuaQueryBinding binding{},other{},bad{};
    const d::LuaQueryLimits lim{2,32,8192};
    check(d::lua_query_bind(vm,"query",f.db,lim,&binding,error,sizeof(error))==l::SCRIPT_OK&&binding.allocated_bytes<=lim.max_scratch_bytes,"bind");
    check(d::lua_query_bind(vm,"query2",f.db,lim,&other,error,sizeof(error))==l::SCRIPT_OK,"second binding");
    check(d::lua_query_bind(vm,"duplicate",f.db,lim,&binding,error,sizeof(error))==l::SCRIPT_INVALID,"cannot overwrite active revoker");
    check(d::lua_query_bind(vm,"query",f.db,lim,&bad,error,sizeof(error))==l::SCRIPT_RUNTIME&&!bad.revoke.vm_id,"duplicate name");
    check(d::lua_query_bind(vm,"small",f.db,{2,32,1},&bad,error,sizeof(error))==l::SCRIPT_INVALID&&!bad.revoke.vm_id,"scratch cap");
    check(l::script_register(vm,nullptr,"guard",guard,&f,error,sizeof(error))==l::SCRIPT_OK,"host guard");
    load(vm,R"LUA(
function scan()
 local sum=0; local batches=0
 local n,stopped=query({'score','tag'},{'excluded'},'score',function(n,e,p)
  batches=batches+1; guard()
  for i=1,n do local idx,gen=e(i); assert(type(idx)=='number' and gen>0)
   assert(p(i,'signed32')==-123 and p(i,'signed64')=='-9223372036854775808'
    and p(i,'unsigned64')=='18446744073709551615' and p(i,'f')==1.25
    and p(i,'g')==2.5 and p(i,'flag')==true and p(i,'name')=='forge')
   sum=sum+p(i,'value')
  end
 end)
 assert(n==3 and not stopped and sum==26 and batches==2)
 local sum=0; local n,stopped=query({'mark'},{'excluded'},'mark',function(n,e,p) for i=1,n do sum=sum+p(i,'value') end end)
 assert(n==2 and sum==11 and not stopped)
 local n,stopped=query({'tag'},nil,'tag',function(n,e,p) return false end)
 assert(n==2 and stopped)
 local n,stopped=query(nil,nil,nil,function(n,e,p) end)
 assert(n==6 and not stopped)
end
function stale()
 local old
 query({'score'},nil,'score',function(n,e,p) if old then old(1) end; old=e end)
end
function escaped()
 query({'score'},nil,'score',function(n,e,p) escaped_field=p end)
 escaped_field(1,'value')
end
function nested() query({'score'},nil,nil,function() query2(nil,nil,nil,function() end) end) end
function hidden() query({'score'},nil,'score',function(n,e,p) p(1,'hidden') end) end
function hole() query({[1]='score',[3]='tag'},nil,nil,function() end) end
function extra() query({'score',extra='tag'},nil,nil,function() end) end
function bad_row() query({'score'},nil,'score',function(n,e,p) p(0.5,'value') end) end
function nul_key() query({'score'},nil,'score',function(n,e,p) p(1,'value\0') end) end
function duplicate() query({'score','score'},nil,nil,function() end) end
function missing() query({'not_registered'},nil,nil,function() end) end
function projection() query({'tag'},nil,'score',function() end) end
function visitor() query({'score'},nil,nil,function() return 'bad' end) end
function throw() query({'score'},nil,nil,function() error('visitor failed') end) end
old_query=query
function revoked() old_query(nil,nil,nil,function() end) end
)LUA");
    call(vm,"scan");free_read(f);
    const char *const invalid[]{"stale","escaped","nested","hidden","hole","extra","bad_row","nul_key","duplicate","missing","projection","visitor","throw"};
    for(const char *name:invalid){
        call(vm,name,l::SCRIPT_RUNTIME);free_read(f);call(vm,"scan");
    }
    const auto old=f.first;
    check(e::ecs_despawn(f.world,old)==e::ECS_OK,"retire native identity");
    f.first=spawn(f,5);check(f.first.index==old.index&&f.first.generation!=old.generation,"reused generation");
    char ids[512]{};
    snprintf(ids,sizeof(ids),"function identity() local found=false; query({'score'},nil,'score',function(n,e,p) for j=1,n do if p(j,'value')==5 then local i,g=e(j); assert(i==%u and g==%u); found=true end end end); assert(found) end",f.first.index,f.first.generation);
    load(vm,ids);call(vm,"identity");
    script_system(f,vm);
    auto *foreign=create_vm();
    check(d::lua_query_revoke(foreign,&binding,error,sizeof(error))==l::SCRIPT_INVALID&&binding.revoke.vm_id,"foreign revocation refused");
    l::script_destroy(foreign);
    check(d::lua_query_revoke(vm,&other,error,sizeof(error))==l::SCRIPT_OK&&
          d::lua_query_revoke(vm,&binding,error,sizeof(error))==l::SCRIPT_OK&&!binding.revoke.vm_id,"revoke both");
    load(vm,"function unnamed() assert(query==nil and query2==nil) end");call(vm,"unnamed");
    check(d::lua_query_bind(vm,"query",f.db,lim,&binding,error,sizeof(error))==l::SCRIPT_OK,"rebind same global");
    call(vm,"identity");call(vm,"revoked",l::SCRIPT_RUNTIME);
    load(vm,"query='new script value'; function replacement() assert(query=='new script value') end");
    check(d::lua_query_revoke(vm,&binding,error,sizeof(error))==l::SCRIPT_OK,"revoke does not erase script replacement");
    destroy(f);call(vm,"replacement");call(vm,"revoked",l::SCRIPT_RUNTIME);l::script_destroy(vm);
}
void collect(lua_State *st,void *){lua_gc(st,LUA_GCCOLLECT,0);}
void binding_lifetime(Fixture &f){
    auto *vm=create_vm();d::LuaQueryBinding b{};
    size_t warm{};
    for(uint32_t i=0;i<101;++i){
        check(d::lua_query_bind(vm,"query",f.db,{2,64,8192},&b,error,sizeof(error))==l::SCRIPT_OK&&
              l::script_references_used(vm)==1,"repeat bind owns exactly one ref");
        check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK&&
              !l::script_references_used(vm),"repeat revoke frees ref");
        check(l::script_protect(vm,collect,nullptr,error,sizeof(error))==l::SCRIPT_OK,"collect revoked closures");
        if(!i)warm=l::script_memory_used(vm);
    }
    const size_t after=l::script_memory_used(vm);
    check(after<=warm+1024,"bounded repeated binding memory after collection");
    printf("rebind GC allocator warm=%zu after=%zu (100 cycles)\n",warm,after);
    l::script_destroy(vm);
}
void limits(){
    auto f=create(64);f.first=spawn(f,1);for(uint32_t i=2;i<=16;++i)spawn(f,i);
    auto *vm=create_vm();d::LuaQueryBinding b{};
    check(d::lua_query_bind(vm,"query",f.db,{2,3,8192},&b,error,sizeof(error))==l::SCRIPT_OK,"row bound bind");
    load(vm,"visits=0; function over() query({'score'},nil,'score',function(n) visits=visits+n end) end; function after() assert(visits==2); local n,s=query({'score'},nil,nil,function() return false end); assert(n==2 and s) end");
    call(vm,"over",l::SCRIPT_RUNTIME);free_read(f);call(vm,"after");
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"row limit revoke");l::script_destroy(vm);
    // Empty result still visits candidate metadata; no native budget is
    // sufficient when no callbacks or projected bytes would be charged.
    vm=create_vm(1u<<20,0);
    check(d::lua_query_bind(vm,"query",f.db,{2,64,8192},&b,error,sizeof(error))==l::SCRIPT_OK,"zero work bind");
    load(vm,"function empty() query({'mark'},nil,nil,function() error('must not run') end) end");
    call(vm,"empty",l::SCRIPT_BUDGET);free_read(f);check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"budget revoke");l::script_destroy(vm);
    vm=create_vm(1u<<20,500000,100000000);
    check(d::lua_query_bind(vm,"query",f.db,{2,64,8192},&b,error,sizeof(error))==l::SCRIPT_OK,"metered callback bind");
    load(vm,R"LUA(
function charge_access() query({'score'},nil,'score',function(n,e,p) for i=1,100000 do p(1,'value') end end) end
function good() local n,s=query({'score'},nil,nil,function() return false end); assert(n==2 and s) end
function sparse_table() local t={}; for i=1,65536 do t[i]='score' end; for i=1,65536 do t[i]=nil end; query(t,nil,nil,function() error('must not run') end) end
)LUA");
    call(vm,"charge_access",l::SCRIPT_BUDGET);free_read(f);call(vm,"good");
    // Previously large table has no live entries, but lua_next may still
    // scan the allocated array. The budget limits this before native work.
    call(vm,"sparse_table",l::SCRIPT_BUDGET);free_read(f);
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"metered revoke");l::script_destroy(vm);
    vm=create_vm(128u<<10,1000000,20000);
    check(d::lua_query_bind(vm,"query",f.db,{2,64,8192},&b,error,sizeof(error))==l::SCRIPT_OK,"bounded VM");
    load(vm,R"LUA(
function oom() query({'score'},nil,nil,function() local t={}; for i=1,1000 do t[i]=string.rep('x',1000)..i end end) end
function spin() query({'score'},nil,nil,function() while true do end end) end
function good() local n,s=query({'score'},nil,'score',function(n,e,p) assert(p(1,'value')>0); return false end); assert(n==2 and s) end
)LUA");
    call(vm,"oom",l::SCRIPT_MEMORY);free_read(f);call(vm,"good");
    call(vm,"spin",l::SCRIPT_BUDGET);free_read(f);call(vm,"good");
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"OOM/budget revoke");l::script_destroy(vm);
    vm=create_vm(1u<<20,1u<<20,100000000,1);
    check(d::lua_query_bind(vm,"query",f.db,{2,64,8192},&b,error,sizeof(error))==l::SCRIPT_OK,"one ref");
    d::LuaQueryBinding absent{};
    check(d::lua_query_bind(vm,"not_published",f.db,{2,64,8192},&absent,error,sizeof(error))==l::SCRIPT_REFERENCE_LIMIT&&!absent.revoke.vm_id,"ref limit");
    load(vm,"function verify() assert(not_published==nil) end");call(vm,"verify");
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"release sole ref");l::script_destroy(vm);
    binding_lifetime(f);destroy(f);
    auto wide=create(100001);wide.first=spawn(wide,1);for(uint32_t i=2;i<=100000;++i)spawn(wide,i);
    vm=create_vm(1u<<20,200000,100000000);
    check(d::lua_query_bind(vm,"query",wide.db,{64,100000,65536},&b,error,sizeof(error))==l::SCRIPT_OK,"empty scanned-world bind");
    load(vm,"function no_match() query(nil,{'score'},nil,function() error('must not run') end) end");
    call(vm,"no_match",l::SCRIPT_BUDGET);free_read(wide);
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"empty scan revoke");l::script_destroy(vm);
    auto *trusted=l::script_create({1u<<20,16384,0,8,l::SCRIPT_TRUSTED,1000000},error,sizeof(error));
    check(trusted&&d::lua_query_bind(trusted,"query",wide.db,{2,100000,8192},&b,error,sizeof(error))==l::SCRIPT_INVALID,"trusted VM denied");
    l::script_destroy(trusted);destroy(wide);
}
void scoped(){
    auto f=create(32);f.first=spawn(f,1,true,true);
    for(uint32_t i=2;i<=12;++i)spawn(f,i,true,true);
    spawn(f,999,false,true);spawn(f,1,false);
    auto *vm=create_vm();d::LuaQueryBinding binding{},bad{};
    const char *selected[]{"value","name","signed64","flag","unsigned64"};
    d::LuaQueryGrant grants[]{{"score",selected,5,false},{"tag",nullptr,0,false},{"mark",nullptr,0,true}};
    d::LuaQueryScope scope{grants,3,"tag",2,6};
    const d::LuaQueryLimits generous{8,32,8192};
    check(d::lua_query_bind_scoped(vm,"sizing",f.db,generous,scope,&binding,error,sizeof(error))==l::SCRIPT_OK,"scoped sizing");
    const auto base=binding.allocated_bytes;check(d::lua_query_revoke(vm,&binding,error,sizeof(error))==l::SCRIPT_OK,"release sizing");
    // Score five selected fields 37 bytes, mark 4 bytes; exact adaptive
    // budget fits two actual rows despite configured batch capacity eight.
    const d::LuaQueryLimits limits{8,32,base+2*41+5};
    check(d::lua_query_bind_scoped(vm,"query",f.db,limits,scope,&binding,error,sizeof(error))==l::SCRIPT_OK&&binding.allocated_bytes==base,
        "scoped adaptive alloc");
    auto invalid=scope;invalid.required_scope="excluded";
    check(d::lua_query_bind_scoped(vm,"bad_scope",f.db,generous,invalid,&bad,error,sizeof(error))==l::SCRIPT_RUNTIME&&!bad.revoke.vm_id,
        "required scope not granted");
    const char *dups[]{"value","value"};d::LuaQueryGrant bad_grants[]{{"score",dups,2,false},{"tag",nullptr,0,false}};
    invalid={bad_grants,2,"tag",1,2};
    check(d::lua_query_bind_scoped(vm,"bad_grant",f.db,generous,invalid,&bad,error,sizeof(error))==l::SCRIPT_RUNTIME&&!bad.revoke.vm_id,
        "duplicate host fields rejected");
    check(d::lua_query_bind_scoped(vm,"too_small",f.db,{8,32,1},scope,&bad,error,sizeof(error))==l::SCRIPT_INVALID&&!bad.revoke.vm_id,
        "scoped metadata cap");
    // Grant copy must be independent of host caller arrays after bind.
    selected[0]="hidden";grants[0].component="excluded";
    check(l::script_register(vm,nullptr,"guard",guard,&f,error,sizeof(error))==l::SCRIPT_OK,"host scope guard");
    load(vm,R"LUA(
function scan()
 local sum=0; local batches=0
 local n,stopped=query({'mark','tag','score'},nil,{score={'name','flag','unsigned64','value','signed64'},mark=true},function(n,e,p)
  assert(n==2); batches=batches+1; guard()
  for i=1,n do
   local idx,gen=e(i); assert(gen>0 and type(idx)=='number')
   assert(p(i,'score','name')=='forge' and p(i,'score','flag')==true
    and p(i,'score','unsigned64')=='18446744073709551615' and p(i,'score','signed64')=='-9223372036854775808')
   sum=sum+p(i,'score','value')+p(i,'mark','value')
  end
 end)
 assert(n==12 and not stopped and sum==156 and batches==6)
 local n,s=query({'tag'},nil,nil,function() end); assert(n==12 and not s)
 local n,s=query({'tag','score'},nil,{score={'value'}},function(n,e,p) assert(n==8); return false end)
 assert(n==8 and s)
 assert(bad_scope==nil and bad_grant==nil and too_small==nil)
end
function missing_scope() query({'score','mark'},nil,nil,function() error('must not run') end) end
function denied_filter() query({'tag'},{'excluded'},nil,function() error('must not run') end) end
function denied_full() query({'tag','score'},nil,{score=true},function() error('must not run') end) end
function denied_field() query({'tag','score'},nil,{score={'g'}},function() error('must not run') end) end
function projected_not_required() query({'tag'},nil,{score={'value'}},function() error('must not run') end) end
function denied_lookup() query({'tag','score'},nil,{score={'value'}},function(n,e,p) p(1,'score','name') end) end
function denied_column() query({'tag','score'},nil,{score={'value'}},function(n,e,p) p(1,'mark','value') end) end
function bad_projection() query({'tag','score'},nil,{score={'value','value'}},function() end) end
function hole() query({'tag','score'},nil,{score={ [1]='value',[3]='name'}},function() end) end
function stale()
 local old
 query({'tag','score'},nil,{score={'value'}},function(n,e,p) if old then old(1,'score','value') end; old=p end)
end
function nested() query({'tag'},nil,nil,function() query({'tag'},nil,nil,function() end) end) end
function boom() query({'tag','score'},nil,{score={'value'}},function() error('projected error') end) end
old_query=query
function revoked() old_query({'tag'},nil,nil,function() end) end
)LUA");
    call(vm,"scan");free_read(f);
    const char *const invalid_cases[]{"missing_scope","denied_filter","denied_full","denied_field","projected_not_required",
        "denied_lookup","denied_column","bad_projection","hole","stale","nested","boom"};
    for(const char *name:invalid_cases){call(vm,name,l::SCRIPT_RUNTIME);free_read(f);call(vm,"scan");}
    script_system(f,vm,"return function(i,g,dt) local sum=0; local n,s=query({'tag','mark','score'},nil,{mark=true,score={'value'}},function(n,e,p) for j=1,n do sum=sum+p(j,'score','value')+p(j,'mark','value') end end); assert(n==12 and sum==156 and not s and dt==1); observed() end");
    check(d::lua_query_revoke(vm,&binding,error,sizeof(error))==l::SCRIPT_OK&&!binding.revoke.vm_id,"scoped revoke");
    destroy(f);call(vm,"revoked",l::SCRIPT_RUNTIME);l::script_destroy(vm);
    printf("scoped metadata=%zu cap=%zu, adapted 8 -> 2 rows, grants and actual fixed ScriptSystem PASS\n",base,limits.max_scratch_bytes);
}
void scoped_limits(){
    auto f=create(32);f.first=spawn(f,1,true,true);for(uint32_t i=2;i<=16;++i)spawn(f,i,true,true);
    const d::LuaQueryGrant grants[]{{"tag",nullptr,0,false},{"score",nullptr,0,true}};
    const d::LuaQueryScope scope{grants,2,"tag",1,8};d::LuaQueryBinding b{};
    auto *vm=create_vm(128u<<10,1000000,20000);
    check(d::lua_query_bind_scoped(vm,"query",f.db,{2,32,8192},scope,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped bounded VM");
    load(vm,R"LUA(
function oom() query({'tag','score'},nil,{score={'value'}},function() local t={}; for i=1,1000 do t[i]=string.rep('x',1000)..i end end) end
function spin() query({'tag','score'},nil,{score={'value'}},function() while true do end end) end
function good() local n,s=query({'tag','score'},nil,{score={'value'}},function(n,e,p) assert(p(1,'score','value')>0); return false end); assert(n==2 and s) end
function full() local n,s=query({'tag','score'},nil,{score=true},function(n,e,p)
 assert(p(1,'score','signed32')==-123 and p(1,'score','f')==1.25 and p(1,'score','g')==2.5
  and p(1,'score','name')=='forge' and p(1,'score','flag') and p(1,'score','unsigned64')=='18446744073709551615'
  and p(1,'score','signed64')=='-9223372036854775808'); return false
 end); assert(n==2 and s) end
)LUA");
    call(vm,"oom",l::SCRIPT_MEMORY);free_read(f);
    check(l::script_protect(vm,collect,nullptr,error,sizeof(error))==l::SCRIPT_OK,"collect after scoped OOM");
    call(vm,"good");
    call(vm,"spin",l::SCRIPT_BUDGET);free_read(f);call(vm,"good");call(vm,"full");call(vm,"good");
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped OOM revoke");l::script_destroy(vm);
    vm=create_vm(1u<<20,500000,100000000);
    check(d::lua_query_bind_scoped(vm,"query",f.db,{2,32,8192},scope,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped work budget");
    load(vm,"function spam() query({'tag','score'},nil,{score={'value'}},function(n,e,p) for i=1,100000 do p(1,'score','value') end end) end; function good() local n,s=query({'tag'},nil,nil,function() return false end); assert(n==2 and s) end");
    call(vm,"spam",l::SCRIPT_BUDGET);free_read(f);call(vm,"good");
    const auto base=b.allocated_bytes;check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped work revoke");
    check(d::lua_query_bind_scoped(vm,"query",f.db,{2,32,base+3},scope,&b,error,sizeof(error))==l::SCRIPT_OK,"identity-only capacity");
    load(vm,"function too_wide() query({'tag','score'},nil,{score={'value'}},function() error('must not run') end) end");
    call(vm,"too_wide",l::SCRIPT_RUNTIME);free_read(f);call(vm,"good");
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped narrow revoke");l::script_destroy(vm);
    destroy(f);
    // Wide ungranted component must not dictate scoped row storage.
    constexpr s::Property huge_field{"text","Text",s::PropertyType::text,0,32768};
    const s::Schema huge{"huge","Huge",&huge_field,nullptr,{32768,1,e::ECS_ARCHETYPE},1,false};
    auto *world=e::ecs_create({8,8,8});e::EcsComponent h{},m{},t{};
    check(world&&e::ecs_register(world,huge.storage,&h)==e::ECS_OK&&
        e::ecs_register(world,mark.storage,&m)==e::ECS_OK&&e::ecs_register(world,tag.storage,&t)==e::ECS_OK,"wide registry");
    const d::Binding bindings[]{{&huge,h},{&mark,m},{&tag,t}};
    auto *db=d::database_create(world,bindings,3,65536);check(db,"wide schema database");
    const e::EcsComponent types[]{m,t};e::EcsEntity ent{};
    check(e::ecs_spawn(world,{types,2},&ent)==e::ECS_OK,"wide scoped entity");
    const uint32_t v=42;check(e::ecs_set(world,ent,m,&v)==e::ECS_OK,"wide scoped value");
    vm=create_vm();const d::LuaQueryGrant only[]{{"tag",nullptr,0,false},{"mark",nullptr,0,true}};
    const d::LuaQueryScope narrow{only,2,"tag",1,1};
    check(d::lua_query_bind(vm,"legacy",db,{8,16,1024},&b,error,sizeof(error))==l::SCRIPT_INVALID,"legacy largest-row scratch too large");
    check(d::lua_query_bind_scoped(vm,"query",db,{8,16,1024},narrow,&b,error,sizeof(error))==l::SCRIPT_OK,"wide registry adaptive scope");
    load(vm,"function scan() local n=query({'tag','mark'},nil,{mark=true},function(n,e,p) assert(p(1,'mark','value')==42) end); assert(n==1); assert(legacy==nil) end");
    call(vm,"scan");check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"wide scope revoke");
    l::script_destroy(vm);d::database_destroy(db);e::ecs_destroy(world);
}
struct Result{double count,sum;};
void read_result(lua_State *st,int n,void *opaque){check(n==2,"result count");auto &r=*static_cast<Result *>(opaque);r={lua_tonumber(st,1),lua_tonumber(st,2)};}
uint64_t now(){timespec ts{};clock_gettime(CLOCK_MONOTONIC,&ts);return uint64_t(ts.tv_sec)*1000000000+uint64_t(ts.tv_nsec);}
int compare(const void *a,const void *b){const auto x=*static_cast<const uint64_t *>(a),y=*static_cast<const uint64_t *>(b);return x<y?-1:x>y?1:0;}
void bench(uint32_t count,uint32_t batch){
    auto f=create(count+1);for(uint32_t i=1;i<=count;++i)spawn(f,i);
    auto *vm=create_vm(4u<<20);d::LuaQueryBinding b{};
    check(d::lua_query_bind(vm,"query",f.db,{batch,count,1u<<20},&b,error,sizeof(error))==l::SCRIPT_OK,"benchmark bind");
    load(vm,"function scan() local sum=0; local n=query({'score'},nil,'score',function(n,e,p) for i=1,n do sum=sum+p(i,'value') end end); return n,sum end");
    uint64_t durations[20]{};
    for(uint32_t i=0;i<23;++i){Result r{};const auto start=now();const auto status=l::script_call(vm,"scan",nullptr,2,read_result,&r,error,sizeof(error));const auto elapsed=now()-start;
        check(status==l::SCRIPT_OK&&r.count==count&&r.sum==double(count)*(count+1)/2,"actual benchmark values");if(i>=3)durations[i-3]=elapsed;}
    qsort(durations,20,sizeof(uint64_t),compare);
    printf("rows=%u batch=%u p50_ms=%.3f p95_ms=%.3f scratch=%zu vm_used=%zu vm_peak=%zu validated_rows=%u\n",count,batch,
        (double(durations[9])+double(durations[10]))/2e6,durations[18]/1e6,b.allocated_bytes,l::script_memory_used(vm),l::script_memory_peak(vm),count*23);
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"bench revoke");l::script_destroy(vm);destroy(f);
}
void scoped_bench(uint32_t count){
    auto f=create(count+1);for(uint32_t i=1;i<=count;++i)spawn(f,i,true,true);
    auto *vm=create_vm(4u<<20);d::LuaQueryBinding b{};
    const d::LuaQueryGrant grants[]{{"tag",nullptr,0,false},{"score",nullptr,0,true},{"mark",nullptr,0,true}};
    const d::LuaQueryScope scope{grants,3,"tag",2,9};
    check(d::lua_query_bind_scoped(vm,"query",f.db,{256,count,1u<<20},scope,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped benchmark bind");
    load(vm,R"LUA(
function full() local sum=0; local n=query({'tag','score','mark'},nil,{score=true,mark=true},function(n,e,p) for i=1,n do sum=sum+p(i,'score','value')+p(i,'mark','value') end end); return n,sum end
function selected() local sum=0; local n=query({'tag','score','mark'},nil,{score={'value'},mark={'value'}},function(n,e,p) for i=1,n do sum=sum+p(i,'score','value')+p(i,'mark','value') end end); return n,sum end
)LUA");
    const char *const modes[]{"full","selected","selected","full"};
    for(const auto *mode:modes){
        uint64_t durations[12]{};
        for(uint32_t i=0;i<15;++i){Result r{};const auto start=now();
            const auto status=l::script_call(vm,mode,nullptr,2,read_result,&r,error,sizeof(error));const auto elapsed=now()-start;
            check(status==l::SCRIPT_OK&&r.count==count&&r.sum==double(count)*(count+1),"scoped actual benchmark");
            if(i>=3)durations[i-3]=elapsed;}
        qsort(durations,12,sizeof(uint64_t),compare);
        printf("scoped rows=%u mode=%s p50_ms=%.3f p95_ms=%.3f base=%zu vm_peak=%zu validated_rows=%u\n",
            count,mode,(double(durations[5])+double(durations[6]))/2e6,durations[11]/1e6,
            b.allocated_bytes,l::script_memory_peak(vm),count*15);
    }
    check(d::lua_query_revoke(vm,&b,error,sizeof(error))==l::SCRIPT_OK,"scoped benchmark revoke");l::script_destroy(vm);destroy(f);
}

}
int main(int argc,char **argv){
    if(argc==3){if(!strcmp(argv[1],"--scoped"))scoped_bench(uint32_t(strtoul(argv[2],nullptr,10)));else bench(uint32_t(strtoul(argv[1],nullptr,10)),uint32_t(strtoul(argv[2],nullptr,10)));return 0;}
    correctness();limits();scoped();scoped_limits();puts("Lua ECSDB query: typed batches, real fixed ScriptSystem, read-barrier, revoked/stale closures, limits PASS");
}
