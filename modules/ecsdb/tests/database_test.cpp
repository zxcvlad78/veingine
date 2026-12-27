#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"ECSDB: %s\n",label);exit(1);}}
struct MotionA { float speed; bool active; uint64_t serial; char label[15]; };
struct MotionB { char label[15]; uint64_t serial; bool active; float speed; };
constexpr s::Property fields_a[]{
    {"speed","Speed",s::PropertyType::f32,offsetof(MotionA,speed),0},
    {"active","Active",s::PropertyType::boolean,offsetof(MotionA,active),0},
    {"serial","Serial",s::PropertyType::u64,offsetof(MotionA,serial),0},
    {"label","Label",s::PropertyType::text,offsetof(MotionA,label),sizeof(MotionA::label)}};
constexpr s::Property fields_b[]{
    {"speed","Speed",s::PropertyType::f32,offsetof(MotionB,speed),0},
    {"active","Active",s::PropertyType::boolean,offsetof(MotionB,active),0},
    {"serial","Serial",s::PropertyType::u64,offsetof(MotionB,serial),0},
    {"label","Label",s::PropertyType::text,offsetof(MotionB,label),sizeof(MotionB::label)}};
bool validate_a(const void *p){const auto &v=*static_cast<const MotionA *>(p);return v.speed>=0;}
bool validate_b(const void *p){const auto &v=*static_cast<const MotionB *>(p);return v.speed>=0;}
constexpr MotionA defaults_a{1.5f,true,17,"base"};
constexpr MotionB defaults_b{"base",17,true,1.5f};
constexpr s::Schema motion_a{"motion","Motion",fields_a,&defaults_a,{sizeof(MotionA),alignof(MotionA),e::ECS_ARCHETYPE},4,false,validate_a};
constexpr s::Schema motion_b{"motion","Motion",fields_b,&defaults_b,{sizeof(MotionB),alignof(MotionB),e::ECS_SPARSE},4,false,validate_b};
constexpr s::Schema tag{"swimmer","Swimmer",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
constexpr s::Schema marker{"marker","Marker",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
static double now_ms(){timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return double(t.tv_sec)*1e3+double(t.tv_nsec)*1e-6;}
static bool positive_speed(const void *p){return static_cast<const MotionA *>(p)->speed>0;}
static void dependency_validation(){
    auto *w=e::ecs_create({8,8,8});e::EcsComponent motion{},swimmer{};
    auto strict=motion_a;strict.validate=positive_speed;
    check(w&&e::ecs_register(w,strict.storage,&motion)==e::ECS_OK&&e::ecs_register(w,tag.storage,&swimmer)==e::ECS_OK&&
          e::ecs_require(w,swimmer,motion,nullptr)==e::ECS_OK,"invalid external require fixture");
    const d::Binding bindings[]{{&strict,motion},{&tag,swimmer}};
    auto *db=d::database_create(w,bindings,2,4096);auto *draft=d::draft_create(db);e::EcsEntity output{};
    d::DraftDiagnostic diagnostic{};
    using Error=d::DraftError;
    check(db&&draft&&d::draft_add(draft,"swimmer")&&d::draft_reserve_with(draft,{},1,&diagnostic)==e::ECS_INVALID&&
          diagnostic.code==Error::invalid_required_default&&!strcmp(diagnostic.component,"motion")&&
          d::draft_spawn(draft,&output,&diagnostic)==e::ECS_INVALID&&diagnostic.code==Error::invalid_required_default&&
          !strcmp(diagnostic.component,"motion")&&e::ecs_stats(w).entities==0,
          "implicit invalid zero default diagnosed before reserve or entity publication");
    d::draft_reset(draft);
    check(d::draft_spawn_many_with(draft,{&motion,1},1,&output)==e::ECS_INVALID&&e::ecs_stats(w).entities==0,"extra native IDs cannot bypass reflected schema validation");
    check(d::draft_add(draft,"swimmer")&&d::draft_add(draft,"motion")&&
          d::draft_reserve_with(draft,{},1)==e::ECS_OK&&!e::ecs_stats(w).entities,
          "actual valid composition reserves without consuming entities");
    const auto reserved=e::ecs_stats(w);
    check(d::draft_spawn(draft,&output)==e::ECS_OK&&e::ecs_stats(w).archetypes==reserved.archetypes&&
          e::ecs_stats(w).allocated_bytes==reserved.allocated_bytes,"explicit valid root overrides bad implicit default; exact dense reservation");
    d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}
static void register_bundle(){
    auto *w=e::ecs_create({8,8,8});check(w,"registration world");
    const char *need_motion[]{"motion"};const char *need_swimmer[]{"swimmer"};
    const d::ComponentSpec cycle[]{{&tag,need_motion,1},{&motion_a,need_swimmer,1}};
    check(!d::database_register(w,cycle,2,4096)&&e::ecs_stats(w).components==0,"registration cycle atomic");
    const d::ComponentSpec specs[]{{&tag,need_motion,1},{&motion_a,nullptr,0}};
    auto *db=d::database_register(w,specs,2,4096);check(db&&e::ecs_stats(w).components==2,"atomic named registration");
    auto *draft=d::draft_create(db);e::EcsEntity entity{};
    check(draft&&d::draft_add(draft,"swimmer")&&d::draft_spawn(draft,&entity)==e::ECS_OK,"real requirement composition");
    const auto *binding=d::database_find(db,"motion");
    const auto *motion=static_cast<const MotionA *>(e::ecs_get_const(w,entity,binding->component));
    check(motion&&motion->speed==defaults_a.speed&&!strcmp(motion->label,defaults_a.label),"schema default used by ECS requirement without duplicate value declaration");
    d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}
struct alignas(256) AlignedRecord {uint64_t amount;};
constexpr AlignedRecord aligned_default{42};
constexpr s::Property aligned_fields[]{{"amount","Amount",s::PropertyType::u64,offsetof(AlignedRecord,amount),0}};
static bool validate_aligned(const void *p){
    // Avoid UB on broken implementations, but require that the actual
    // implicit ECS default is suitable for the native typed validator.
    return p&&uintptr_t(p)%alignof(AlignedRecord)==0&&static_cast<const AlignedRecord *>(p)->amount==42;
}
constexpr s::Schema aligned_schema{"aligned","Aligned",aligned_fields,&aligned_default,
    {sizeof(AlignedRecord),alignof(AlignedRecord),e::ECS_SPARSE},1,false,validate_aligned};
static void aligned_dependency_validation(){
    const bool paths[]{false,true};
    for(bool bundle:paths){
        auto *w=e::ecs_create({8,8,8});check(w,"aligned registry world");
        d::Database *db=nullptr;
        if(bundle){
            const char *need[]{"aligned"};
            const d::ComponentSpec specs[]{{&tag,need,1},{&aligned_schema,nullptr,0}};
            db=d::database_register(w,specs,2,4096);
        }else{
            e::EcsComponent root{},record{};
            check(e::ecs_register(w,tag.storage,&root)==e::ECS_OK&&
                  e::ecs_register(w,aligned_schema.storage,&record)==e::ECS_OK&&
                  e::ecs_require(w,root,record,&aligned_default)==e::ECS_OK,"aligned direct registration");
            const d::Binding bindings[]{{&tag,root},{&aligned_schema,record}};
            db=d::database_create(w,bindings,2,4096);
        }
        auto *draft=d::draft_create(db);e::EcsEntity entity{};
        check(db&&draft&&d::draft_add(draft,"swimmer")&&d::draft_spawn(draft,&entity)==e::ECS_OK,
              "ECSDB validates real overaligned implicit value before publication");
        const auto *binding=d::database_find(db,"aligned");
        const auto *record=binding?static_cast<const AlignedRecord *>(e::ecs_get_const(w,entity,binding->component)):nullptr;
        check(record&&validate_aligned(record),"published native record retains alignment and value");
        d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    }
}
static void bulk_bench(){
    constexpr uint32_t count=100000;
    auto *w=e::ecs_create({count,8,8});e::EcsComponent motion{},swimmer{};
    check(w&&e::ecs_register(w,motion_a.storage,&motion)==e::ECS_OK&&e::ecs_register(w,tag.storage,&swimmer)==e::ECS_OK,"bench registry");
    const d::Binding bindings[]{{&motion_a,motion},{&tag,swimmer}};
    auto *db=d::database_create(w,bindings,2,4096);auto *draft=d::draft_create(db);
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    check(db&&draft&&entities&&d::draft_add(draft,"motion")&&d::draft_add(draft,"swimmer"),"bench draft");
    const e::EcsComponent types[]{motion,swimmer};
    check(e::ecs_reserve(w,{types,2},count)==e::ECS_OK,"bench reserve");
    const auto before=e::ecs_stats(w).allocated_bytes;
    const double t=now_ms();check(d::draft_spawn_many(draft,count,entities)==e::ECS_OK,"bench spawn");
    const double elapsed=now_ms()-t;
    for(uint32_t i=0;i<count;++i){const auto *v=static_cast<const MotionA *>(e::ecs_get_const(w,entities[i],motion));check(v&&v->speed==defaults_a.speed&&e::ecs_has(w,entities[i],swimmer),"bench actual rows");}
    check(e::ecs_stats(w).allocated_bytes==before,"reserved ECS memory unchanged");
    printf("ECSDB synthetic 100k actual bulk ECS entities: %.3f ms, %zu ECS allocated bytes, no increase after reserve\n",elapsed,before);
    free(entities);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}
static bool throwing_motion(const void *p){
    const auto &v=*static_cast<const MotionA *>(p);
    if(v.speed==99.f)throw 9;
    return v.speed>=0.f;
}
static void native_validator_retry(){
    auto *w=e::ecs_create({8,8,8});
    auto authored=motion_a;authored.validate=throwing_motion;
    const d::ComponentSpec spec{&authored,nullptr,0};
    auto *db=d::database_register(w,&spec,1,4096);
    auto *draft=d::draft_create(db);
    check(w&&db&&draft,"native validator retry fixture");
    MotionA chosen{5.5f,true,44,"prior"};
    check(d::draft_set_native(draft,0,&chosen),"initial authored native value");
    auto rejected=chosen;rejected.speed=99.f;
    check(!d::draft_set_native(draft,0,&rejected),"throwing native authored value rejected");
    const auto *prior=static_cast<const MotionA *>(d::draft_value(draft,uint32_t(0)));
    check(prior&&prior->speed==5.5f&&prior->serial==44&&!strcmp(prior->label,"prior"),"draft value unchanged");
    check(d::draft_property(draft,"motion","speed","99"),"scalar authoring stages value before full validation");
    e::EcsEntity out{91,92};
    const auto before=e::ecs_stats(w);
    check(d::draft_spawn(draft,&out)==e::ECS_INVALID&&out.index==91&&out.generation==92&&
          e::ecs_stats(w).entities==before.entities,"throwing validator cannot publish staged composition");
    check(d::draft_set_native(draft,0,&chosen)&&d::draft_spawn(draft,&out)==e::ECS_OK,"repaired draft spawns");
    const auto *live=static_cast<const MotionA *>(e::ecs_get_const(w,out,d::database_binding(db,0)->component));
    check(live&&live->speed==chosen.speed&&live->serial==chosen.serial,"actual ECS value after retry");
    d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--bench")){bulk_bench();return 0;}
    register_bundle();
    dependency_validation();
    aligned_dependency_validation();
    native_validator_retry();
    auto *a=e::ecs_create({20,20,20}),*b=e::ecs_create({20,20,20});
    e::EcsComponent ma{},mb{},ta{},tb{},dummy{},dependency{},native_only{};
    check(a&&b&&e::ecs_register(a,motion_a.storage,&ma)==e::ECS_OK&&e::ecs_register(a,tag.storage,&ta)==e::ECS_OK&&
          e::ecs_register(a,marker.storage,&dependency)==e::ECS_OK&&e::ecs_require(a,ta,dependency)==e::ECS_OK&&e::ecs_register(a,{sizeof(uint32_t),alignof(uint32_t),e::ECS_ARCHETYPE},&native_only)==e::ECS_OK&&
          e::ecs_register(b,tag.storage,&tb)==e::ECS_OK&&e::ecs_register(b,marker.storage,&dummy)==e::ECS_OK&&e::ecs_register(b,motion_b.storage,&mb)==e::ECS_OK&&
          e::ecs_require(b,tb,dummy)==e::ECS_OK,"entities and different component IDs/storage");
    const d::Binding aa[]{{&tag,ta},{&motion_a,ma},{&marker,dependency}},bb[]{{&motion_b,mb},{&marker,dummy},{&tag,tb}};
    auto *da=d::database_create(a,aa,3,4096),*db=d::database_create(b,bb,3,4096);
    check(da&&db&&ma!=mb&&d::database_signature(da)==d::database_signature(db)&&d::database_find(da,"motion")->component==ma,"layout independent schema signature and sorted lookup");
    check(!d::database_create(a,aa,3,1),"scratch budget");
    const d::Binding repeated[]{{&tag,ta},{&tag,ta}};check(!d::database_create(a,repeated,2,4096),"duplicate registration");
    auto *x=d::draft_create(da),*y=d::draft_create(db);check(x&&y,"reusable drafts");
    lua_State *l=luaL_newstate();check(l,"Lua state");
    check(luaL_dostring(l,"return {motion={speed=2.25,serial='18446744073709551615',label='wolf'},swimmer={}}") == 0&&d::draft_read_lua(x,l,-1),"data-driven arbitrary component composition from Lua");
    e::EcsEntity first{};check(d::draft_value(x,"motion")&&d::draft_value(x,"swimmer")&&d::draft_spawn(x,&first)==e::ECS_OK&&e::ecs_has(a,first,ta)&&e::ecs_has(a,first,dependency),"actual ECS spawn incl requirement");
    const auto *v=static_cast<const MotionA *>(e::ecs_get_const(a,first,ma));check(v&&v->speed==2.25f&&v->active&&v->serial==UINT64_MAX&&!strcmp(v->label,"wolf"),"defaults and explicit fields");
    const s::Schema *unbound_schemas[]{&motion_a,&marker,&tag};
    auto *catalog=d::database_catalog(unbound_schemas,3,4096);auto *authored=d::draft_create(catalog);
    uint8_t authored_wire[128]{};size_t authored_bytes{};
    check(catalog&&authored&&d::database_signature(catalog)==d::database_signature(da)&&!veingine::schema::registry_world(catalog)&&
          d::draft_read_lua(authored,l,-1)&&d::draft_encode(authored,authored_wire,sizeof(authored_wire),&authored_bytes)&&authored_bytes>16,"unbound catalog Lua and portable encode without ECS world");
    e::EcsEntity cannot_spawn{};check(d::draft_spawn(authored,&cannot_spawn)==e::ECS_INVALID&&d::draft_decode(y,authored_wire,authored_bytes),"bound draft decodes authored composition; unbound cannot spawn");
    d::draft_destroy(authored);d::database_destroy(catalog);
    uint8_t bytes[128]{};size_t written{};check(d::entity_encode(da,first,bytes,sizeof(bytes),&written)&&written>16,"schema wire");
    check(d::draft_decode(y,bytes,written),"cross layout decode");e::EcsEntity second{};check(d::draft_spawn(y,&second)==e::ECS_OK&&e::ecs_has(b,second,tb)&&e::ecs_has(b,second,dummy),"restore actual membership");
    const auto *q=static_cast<const MotionB *>(e::ecs_get_const(b,second,mb));check(q&&q->serial==UINT64_MAX&&q->active&&q->speed==2.25f&&!strcmp(q->label,"wolf"),"one schema works across different layouts");
    uint8_t again[128]{};size_t n{};check(d::entity_encode(db,second,again,sizeof(again),&n)&&n==written&&!memcmp(bytes,again,n),"canonical byte comparison");
    for(size_t i=0;i<written;++i)check(!d::draft_decode(y,bytes,i),"reject every truncated length");
    bytes[4]^=1;check(!d::draft_decode(y,bytes,written),"reject different schema signature");bytes[4]^=1;
    // marker tag entry precedes motion; locate bool after four-byte float.
    bytes[28]=2;check(!d::draft_decode(y,bytes,written),"reject invalid bool payload");bytes[28]=1;
    lua_settop(l,0);
    using Error=d::DraftError;
    struct Invalid {const char *code;Error error;const char *component,*field;};
    const Invalid invalid[]{
        {"return {motion={unknown=1}}",Error::unknown_field,"motion","unknown"},
        {"return {unknown={}}",Error::unknown_component,"unknown",""},
        {"return {motion={active=1}}",Error::wrong_value_type,"motion","active"},
        {"return {motion={label='a\\0b'}}",Error::invalid_value,"motion","label"},
        {"return {motion={serial=2^64}}",Error::invalid_value,"motion","serial"},
        {"return {motion={speed=0/0}}",Error::invalid_value,"motion","speed"},
        {"return {motion={speed=1e-300}}",Error::invalid_value,"motion","speed"},
        {"return {motion={serial=1.5}}",Error::invalid_value,"motion","serial"},
        {"return {motion={serial=-1}}",Error::invalid_value,"motion","serial"},
        {"return {motion={speed=-1}}",Error::invalid_component_value,"motion",""},
        {"return {motion=2}",Error::expected_table,"motion",""},
        {"return {[3]={}}",Error::invalid_component_key,"",""},
        {"return {motion={[2]=true}}",Error::invalid_field_key,"motion",""},
        {"return {motion={speed='3'}}",Error::wrong_value_type,"motion","speed"},
        {"return 5",Error::expected_table,"",""}
    };
    d::DraftDiagnostic diagnostic{};
    d::draft_reset(x);
    for(const auto &item:invalid){
        check(d::draft_add(x,"swimmer"),"prior valid draft before rejection");
        lua_pushinteger(l,19);
        check(luaL_dostring(l,item.code)==0,"diagnostic fixture");
        const int top=lua_gettop(l);
        check(!d::draft_read_lua(x,l,-1,&diagnostic)&&diagnostic.code==item.error&&
              !strcmp(diagnostic.component,item.component)&&!strcmp(diagnostic.field,item.field)&&
              lua_gettop(l)==top&&lua_tointeger(l,1)==19&&!d::draft_value(x,"swimmer")&&!d::draft_value(x,"motion"),
              "strict Lua rejection reports location, preserves stack and resets draft");
        lua_settop(l,0);
    }
    char long_key[256];memset(long_key,'x',sizeof(long_key)-1);long_key[0]='\n';long_key[sizeof(long_key)-1]=0;
    lua_newtable(l);lua_pushstring(l,long_key);lua_newtable(l);lua_rawset(l,-3);
    check(!d::draft_read_lua(x,l,-1,&diagnostic)&&diagnostic.code==Error::unknown_component&&diagnostic.truncated&&
        diagnostic.component[0]=='?'&&strlen(diagnostic.component)==d::draft_diagnostic_key_capacity-1,"bounded sanitized key excerpt");
    lua_settop(l,0);
    char tiny[5]{};
    check(!d::draft_diagnostic_format(diagnostic,tiny,sizeof(tiny))&&tiny[4]==0,"tiny message storage remains terminated");
    char formatted[256]{};
    check(d::draft_diagnostic_format(diagnostic,formatted,sizeof(formatted))&&strstr(formatted,"key truncated")&&
        !strchr(formatted,'\n'),"formatted diagnostic safe to log");
    check(luaL_dostring(l,"return {motion={speed=2}}")==0&&d::draft_read_lua(x,l,-1,&diagnostic)&&
        diagnostic.code==Error::none&&!*diagnostic.component&&!*diagnostic.field&&!diagnostic.truncated,
        "success clears prior diagnostic");
    lua_settop(l,0);d::draft_reset(x);
    check(!d::draft_add(x,"missing",&diagnostic)&&diagnostic.code==Error::unknown_component&&
        !d::draft_property(x,"motion","speed","1",&diagnostic)&&diagnostic.code==Error::component_not_present,
        "native lookup diagnostics");
    check(d::draft_add(x,"motion",&diagnostic)&&!d::draft_add(x,"motion",&diagnostic)&&diagnostic.code==Error::duplicate_component&&
        !d::draft_property(x,"motion","missing","1",&diagnostic)&&diagnostic.code==Error::unknown_field&&
        !d::draft_property(x,"motion","speed","inf",&diagnostic)&&diagnostic.code==Error::invalid_value&&
        static_cast<const MotionA *>(d::draft_value(x,"motion"))->speed==defaults_a.speed,
        "native failures preserve existing component value");
    const auto previous=first;
    check(d::draft_property(x,"motion","speed","-1",&diagnostic)&&diagnostic.code==Error::none&&
        !d::draft_value(x,"motion")&&d::draft_spawn(x,&first,&diagnostic)==e::ECS_INVALID&&
        diagnostic.code==Error::invalid_component_value&&!strcmp(diagnostic.component,"motion")&&first==previous,
        "domain invariant diagnostics checked before spawn and output unchanged");
    d::draft_reset(x);
    check(d::draft_add(x,"swimmer")&&d::draft_spawn(x,&first)==e::ECS_OK&&!e::ecs_has(a,first,ma)&&e::ecs_has(a,first,ta),"no forced actor/resource fields");
    d::draft_reset(x);MotionA native{3,true,42,"custom"};
    uint32_t motion_index=0;
    while(d::database_binding(da,motion_index)&&d::database_binding(da,motion_index)->component!=ma)++motion_index;
    check(d::draft_set_native(x,motion_index,&native),"validated native component copy");
    e::EcsEntity group[4]{};check(d::draft_spawn_many_with(x,{&native_only,1},4,group)==e::ECS_OK,"bulk entity composition with runtime-only type");
    check(d::draft_spawn_many_with(x,{&ma,1},1,&first)==e::ECS_INVALID,"duplicate reflected and native ID rejected");
    for(auto entity:group){const auto *motion=static_cast<const MotionA *>(e::ecs_get_const(a,entity,ma));check(motion&&motion->speed==3&&motion->serial==42&&!e::ecs_has(a,entity,ta)&&e::ecs_has(a,entity,native_only),"bulk correct actual data without implicit other type");}
    const auto live=e::ecs_stats(a).entities; e::EcsEntity overflow[20]{};
    check(d::draft_spawn_many(x,20,overflow,&diagnostic)==e::ECS_LIMIT&&diagnostic.code==Error::ecs_failure&&diagnostic.ecs_status==e::ECS_LIMIT&&e::ecs_stats(a).entities==live,"bulk capacity failure atomic");
    lua_close(l);d::draft_destroy(x);d::draft_destroy(y);d::database_destroy(da);d::database_destroy(db);e::ecs_destroy(a);e::ecs_destroy(b);
    puts("ECSDB composition, reflection, Lua, canonical wire, and strict rollback passed");
}
