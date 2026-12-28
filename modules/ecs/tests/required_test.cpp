#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/sparse_view.hpp"
#include "veingine/ecs/world.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

using namespace veingine::ecs;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Required ECS: %s\n", label);
        exit(1);
    }
}
#if defined(VEINGINE_TEST_WRAP_ECS_ALLOC)
static unsigned fail_alloc_countdown;
static bool fail_allocation() { return fail_alloc_countdown && --fail_alloc_countdown == 0; }
extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t, size_t);
extern "C" int __real_posix_memalign(void **, size_t, size_t);
extern "C" void *__wrap_malloc(size_t bytes) { return fail_allocation() ? nullptr : __real_malloc(bytes); }
extern "C" void *__wrap_calloc(size_t count, size_t bytes) {
    return fail_allocation() ? nullptr : __real_calloc(count, bytes);
}
extern "C" int __wrap_posix_memalign(void **out, size_t alignment, size_t bytes) {
    return fail_allocation() ? ENOMEM : __real_posix_memalign(out, alignment, bytes);
}
#endif
static EcsComponent reg(EcsWorld *w, EcsStorage storage, bool tag = false) {
    EcsComponent id{};
    check(ecs_register(w, {tag ? 0u : sizeof(int), tag ? 1u : alignof(int), storage}, &id) == ECS_OK,
          "register");
    return id;
}
static int read(EcsWorld *w, EcsEntity e, EcsComponent c) {
    auto *v = static_cast<const int *>(ecs_get_const(w, e, c));
    check(v, "missing value");
    return *v;
}
static void graph() {
    auto *w = ecs_create({32, 4096, 8});
    check(w, "world");
    auto a = reg(w, ECS_ARCHETYPE), b = reg(w, ECS_SPARSE), c = reg(w, ECS_ARCHETYPE), d = reg(w, ECS_SPARSE),
         tag = reg(w, ECS_ARCHETYPE, true), extra = reg(w, ECS_SPARSE);
    int ten = 10, twenty = 20, thirty = 30;
    check(ecs_require(w, a, b, &ten) == ECS_OK && ecs_require(w, b, c, &twenty) == ECS_OK &&
              ecs_require(w, a, c, &thirty) == ECS_OK && ecs_require(w, c, d, &ten) == ECS_OK &&
              ecs_require(w, d, tag) == ECS_OK,
          "transitive graph");
    check(ecs_require(w, a, b) == ECS_EXISTS && ecs_require(w, tag, a) == ECS_INVALID &&
              ecs_require(w, d, d) == ECS_INVALID,
          "duplicate and cycles");
    thirty = -1; // copied registration bytes, not borrowed
    EcsEntity existing{};
    check(ecs_spawn(w, {}, &existing) == ECS_OK && ecs_add(w, existing, c, &twenty) == ECS_OK,
          "prepare existing dependencies");
    const auto tables = ecs_stats(w).archetypes;
    EcsQuery q{};
    check(ecs_query_begin(w, {}, {}, &q) == ECS_OK && ecs_add(w, existing, a, &ten) == ECS_OK,
          "add entire closure");
    EcsBatch batch{};
    check(ecs_query_next(&q, &batch) == ECS_STALE, "query invalidated");
    check(ecs_stats(w).archetypes == tables + 1, "single final archetype migration");
    check(read(w, existing, a) == 10 && read(w, existing, b) == 10 && read(w, existing, c) == 20 &&
              read(w, existing, d) == 10 && ecs_has(w, existing, tag),
          "existing data wins");
    check(ecs_require(w, a, extra) == ECS_LIMIT && ecs_require(w, c, extra) == ECS_LIMIT,
          "late registration rejected for explicit and required types");
    // Reserve all sparse data and pages; then populate a mixed bundle without growing.
    const EcsComponent roots[]{a, extra};
    check(ecs_reserve(w, {roots, 2}, 12) == ECS_OK && ecs_reserve_sparse_range(w, b, 0, 32) == ECS_OK &&
              ecs_reserve_sparse_range(w, d, 0, 32) == ECS_OK &&
              ecs_reserve_sparse_range(w, extra, 0, 32) == ECS_OK,
          "reserve closure");
    auto bytes = ecs_stats(w).allocated_bytes;
    EcsEntity entities[8]{};
    check(ecs_spawn_many(w, {roots, 2}, 8, entities) == ECS_OK, "mixed bulk spawn");
    check(ecs_stats(w).allocated_bytes == bytes, "reserved closure allocation-free");
    for (auto e : entities)
        check(read(w, e, a) == 0 && read(w, e, b) == 10 && read(w, e, c) == 30 && read(w, e, d) == 10 &&
                  read(w, e, extra) == 0 && ecs_has(w, e, tag),
              "direct default wins, transitive sparse/tag and explicit zero");
    int authored_a=71,authored_extra=23;
    const void *initials[]{&authored_a,&authored_extra};
    EcsEntity initialized[3]{};
    check(ecs_spawn_many_values(w,{roots,2},initials,3,initialized)==ECS_OK,"direct bulk initialization");
    for(auto entity:initialized)check(read(w,entity,a)==71&&read(w,entity,extra)==23&&read(w,entity,b)==10&&read(w,entity,c)==30&&ecs_has(w,entity,tag),"actual initialized archetype/sparse and implicit defaults");
    EcsComponent explicit_roots[]{a, c};
    EcsEntity e{};
    const void *explicit_values[]{&authored_a,&twenty};
    check(ecs_spawn_many_values(w,{explicit_roots,2},explicit_values,1,&e)==ECS_OK&&read(w,e,a)==71&&read(w,e,c)==20,
          "explicit initialized root wins over dependency default");
    check(ecs_despawn(w,e)==ECS_OK&&ecs_spawn(w, {explicit_roots, 2}, &e) == ECS_OK && read(w, e, c) == 0,
          "explicit root wins over defaults");
    check(ecs_remove(w, e, a) == ECS_OK && ecs_has(w, e, c) && ecs_has(w, e, b),
          "removing requester does not remove existing dependencies");
    check(ecs_despawn(w, e) == ECS_OK && !ecs_has(w, e, b), "despawn sparse dependencies");
    ecs_destroy(w);
}
static bool stats_equal(EcsStats a,EcsStats b){
    return a.entities==b.entities&&a.components==b.components&&a.archetypes==b.archetypes&&
        a.allocated_bytes==b.allocated_bytes;
}
static void reserve_exchange_contract(){
    auto *w=ecs_create({8,8,3});check(w,"reserve exchange world");
    const auto base=reg(w,ECS_ARCHETYPE),ground=reg(w,ECS_ARCHETYPE,true),payload=reg(w,ECS_SPARSE),other=reg(w,ECS_ARCHETYPE,true);
    int value=9,default_payload=17;
    check(ecs_require(w,ground,payload,&default_payload)==ECS_OK,"ground closure");
    EcsEntity item{};check(ecs_spawn(w,{&base,1},&item)==ECS_OK&&ecs_set(w,item,base,&value)==ECS_OK,"existing exact entity");
    const auto available=ecs_available_entities(w);
    check(ecs_reserve_exchange(w,item,{},ground)==ECS_OK&&ecs_stats(w).archetypes==3&&
          ecs_available_entities(w)==available&&!ecs_has(w,item,ground)&&!ecs_has(w,item,payload)&&read(w,item,base)==value,
          "prospective exact closure reserves native storage without membership or entity mutation");
    const auto reserved=ecs_stats(w);
    check(ecs_reserve_exchange(w,item,{},other)==ECS_LIMIT&&!ecs_has(w,item,other)&&read(w,item,base)==value&&
          ecs_add(w,item,ground,nullptr)==ECS_OK&&ecs_stats(w).archetypes==reserved.archetypes&&
          ecs_stats(w).allocated_bytes==reserved.allocated_bytes&&read(w,item,payload)==17,
          "full archetype budget still admits exact reserved closure without allocation");
    ecs_destroy(w);
}
static void registration_bundle(){
    auto *w=ecs_create({8,3,8});
    check(w,"registration bundle world");const auto existing=reg(w,ECS_ARCHETYPE);
    const auto before=ecs_stats(w);
    const EcsComponentDesc descs[]{{0,1,ECS_ARCHETYPE},{sizeof(int),alignof(int),ECS_SPARSE},
        {0,1,ECS_ARCHETYPE}};
    EcsComponent out[]{91,92,93};
    const EcsBundleRequirement cycle[]{{0,1,true,nullptr},{1,0,true,nullptr}};
    const EcsBundleRequirement duplicate[]{{0,1,true,nullptr},{0,1,true,nullptr}};
    const EcsBundleRequirement invalid[]{{0,9,false,nullptr}};
    check(ecs_register_bundle(w,descs,3,nullptr,0,out)==ECS_LIMIT&&
          ecs_register_bundle(w,descs,2,cycle,2,out)==ECS_INVALID&&
          ecs_register_bundle(w,descs,2,duplicate,2,out)==ECS_EXISTS&&
          ecs_register_bundle(w,descs,2,invalid,1,out)==ECS_INVALID&&
          out[0]==91&&out[1]==92&&out[2]==93&&stats_equal(before,ecs_stats(w)),
          "bundle failures preserve registry, memory, output");
    int sparse_default=41,indirect=31,direct=77;
    const EcsBundleRequirement reqs[]{{0,1,true,&sparse_default},{1,existing,false,&indirect},
                                      {0,existing,false,&direct}};
    EcsQuery q{};EcsBatch batch{};
    check(ecs_query_begin(w,{}, {},&q)==ECS_OK&&
          ecs_register_bundle(w,descs,2,reqs,3,out)==ECS_OK&&out[0]==1&&out[1]==2&&
          ecs_query_next(&q,&batch)==ECS_STALE,"publish complete forward bundle with stable IDs");
    sparse_default=indirect=direct=0;
    EcsEntity e{};
    check(ecs_spawn(w,{out,1},&e)==ECS_OK&&ecs_has(w,e,out[0])&&
          read(w,e,out[1])==41&&read(w,e,existing)==77,"copied defaults and direct precedence");
    ecs_destroy(w);
}
struct alignas(256) WideDefault { uint64_t value; };
struct CheckDefaults {EcsComponent first,second;uint64_t first_value,second_value;bool first_seen,second_seen;};
static bool check_default_alignment(EcsComponent id,const void *value,void *opaque){
    auto &c=*static_cast<CheckDefaults *>(opaque);
    if(id!=c.first&&id!=c.second)return true;
    if(!value||uintptr_t(value)%alignof(WideDefault))return false;
    const auto &typed=*static_cast<const WideDefault *>(value);
    if(id==c.first){c.first_seen=true;return typed.value==c.first_value;}
    c.second_seen=true;return typed.value==c.second_value;
}
static void aligned_requirement_defaults(){
    auto *w=ecs_create({8,8,8});check(w,"overaligned world");
    EcsComponent existing{},direct{};
    const EcsComponentDesc wide{sizeof(WideDefault),alignof(WideDefault),ECS_ARCHETYPE};
    WideDefault initial{17},other{33};
    check(ecs_register(w,wide,&existing)==ECS_OK&&ecs_register(w,{0,1,ECS_ARCHETYPE},&direct)==ECS_OK&&
          ecs_require(w,direct,existing,&initial)==ECS_OK,"direct overaligned default");
    const EcsComponentDesc descs[]{{0,1,ECS_ARCHETYPE},{sizeof(WideDefault),alignof(WideDefault),ECS_SPARSE}};
    const EcsBundleRequirement requirements[]{{0,existing,false,&other},{0,1,true,&initial}};
    EcsComponent ids[2]{};
    check(ecs_register_bundle(w,descs,2,requirements,2,ids)==ECS_OK,"bundle local and existing overaligned defaults");
    initial.value=other.value=0; // copied ownership, not borrowing authored memory
    CheckDefaults direct_check{existing,UINT32_MAX,17,0,false,false};
    EcsEntity one{},two{};
    check(ecs_spawn_many_values(w,{&direct,1},nullptr,1,&one,check_default_alignment,&direct_check)==ECS_OK&&
          direct_check.first_seen&&static_cast<const WideDefault *>(ecs_get_const(w,one,existing))->value==17,
          "typed validator receives aligned direct requirement storage");
    CheckDefaults bundle_check{existing,ids[1],33,17,false,false};
    check(ecs_spawn_many_values(w,{ids,1},nullptr,1,&two,check_default_alignment,&bundle_check)==ECS_OK&&
          bundle_check.first_seen&&bundle_check.second_seen&&
          static_cast<const WideDefault *>(ecs_get_const(w,two,existing))->value==33&&
          static_cast<const WideDefault *>(ecs_get_const(w,two,ids[1]))->value==17,
          "typed validator receives aligned bundle defaults in archetype and sparse storage");
    ecs_destroy(w);
}
struct PreflightFailure {EcsComponent denied;bool throws;unsigned calls;};
static bool initial_failure(EcsComponent id,const void *,void *opaque){
    auto &f=*static_cast<PreflightFailure *>(opaque);
    ++f.calls;
    if(id!=f.denied)return true;
    if(f.throws)throw 3;
    return false;
}
static void initial_callback_failures(){
    auto *w=ecs_create({8,8,8});check(w,"native preflight world");
    const auto a=reg(w,ECS_ARCHETYPE),b=reg(w,ECS_ARCHETYPE),root=reg(w,ECS_ARCHETYPE,true),sparse=reg(w,ECS_SPARSE);
    const int value=29,sparse_default=41;
    check(ecs_require(w,root,a,&value)==ECS_OK&&ecs_require(w,root,b,&value)==ECS_OK&&
          ecs_require(w,root,sparse,&sparse_default)==ECS_OK,"required preflight closure");
    const EcsComponent plain[]{a,b};
    // Exercise both direct dense-only and required/sparse closure paths.
    const EcsTypes cases[]{{plain,2},{&root,1}};
    const void *values[]{&value,&value};
    const bool throws[]{false,true};
    for(unsigned path=0;path<2;++path){
        const auto before=ecs_stats(w);
        const auto available=ecs_available_entities(w);
        for(bool exception:throws){
            PreflightFailure state{path? sparse:b,exception,0};
            EcsEntity output[2]{{0x1234,0x5678},{0x4321,0x8765}};
            const auto *initial=path?nullptr:values;
            check(ecs_reserve_values(w,cases[path],initial,4,initial_failure,&state)==ECS_INVALID&&
                  state.calls>0&&stats_equal(before,ecs_stats(w))&&ecs_available_entities(w)==available,
                  "reserve rejects false or exception before table/sparse reservation");
            state.calls=0;
            check(ecs_spawn_many_values(w,cases[path],initial,2,output,initial_failure,&state)==ECS_INVALID&&
                  state.calls>0&&output[0].index==0x1234&&output[0].generation==0x5678&&
                  output[1].index==0x4321&&output[1].generation==0x8765&&
                  stats_equal(before,ecs_stats(w))&&ecs_available_entities(w)==available,
                  "spawn rejection preserves output, ECS stats and free handles");
        }
        PreflightFailure allow{UINT32_MAX,false,0};EcsEntity output[2]{};
        const auto *initial=path?nullptr:values;
        check(ecs_reserve_values(w,cases[path],initial,2,initial_failure,&allow)==ECS_OK&&
              ecs_spawn_many_values(w,cases[path],initial,2,output,initial_failure,&allow)==ECS_OK,
              "successful retry of both reserve and spawn");
        for(const auto entity:output){
            check(read(w,entity,a)==value&&read(w,entity,b)==value&&(!path||read(w,entity,sparse)==sparse_default),
                  "committed explicit/required values after retry");
            check(ecs_despawn(w,entity)==ECS_OK,"remove retry fixture");
        }
    }
    ecs_destroy(w);
}
static void failures() {
    auto *w = ecs_create({4, 8, 1}); // empty archetype only
    auto a = reg(w, ECS_SPARSE), b = reg(w, ECS_ARCHETYPE);
    check(ecs_require(w, a, b) == ECS_OK, "failure graph");
    EcsEntity e{};
    check(ecs_spawn(w, {}, &e) == ECS_OK, "empty spawn");
    EcsQuery q{};
    check(ecs_query_begin(w, {}, {}, &q) == ECS_OK && ecs_add(w, e, a, nullptr) == ECS_LIMIT &&
              !ecs_has(w, e, a) && !ecs_has(w, e, b),
          "failed add publishes no dependency");
    EcsBatch batch{};
    check(ecs_query_next(&q, &batch) == ECS_STALE, "failed preflight invalidates changed capacity");
    EcsEntity out[2]{{77, 88}, {99, 100}};
    check(ecs_spawn_many(w, {&a, 1}, 2, out) == ECS_LIMIT && ecs_stats(w).entities == 1 &&
              out[0].index == 77 && out[1].generation == 100,
          "failed bulk publishes no handles");
    ecs_destroy(w);

    w = ecs_create({8, 8, 8});
    a = reg(w, ECS_ARCHETYPE);
    b = reg(w, ECS_SPARSE);
    EcsComponent huge{};
    check(ecs_register(w, {SIZE_MAX / 2 + 1, 1, ECS_SPARSE}, &huge) == ECS_OK &&
              ecs_require(w, a, b) == ECS_OK && ecs_require(w, a, huge) == ECS_OK,
          "overflow graph");
    check(ecs_spawn_many(w, {&a, 1}, 2, out) == ECS_MEMORY && ecs_stats(w).entities == 0,
          "overflow sparse reserve no partial entities");
    ecs_destroy(w);
}
// A small index has no page storage even after an explicit dense reserve.
// Keep nonadjacent live rows to verify exact promotion across index pages.
static void sparse_small_storage(){
    constexpr uint32_t count=8193;
    auto *w=ecs_create({count,8,4});check(w,"small sparse world");
    const auto value=reg(w,ECS_SPARSE),tag=reg(w,ECS_SPARSE,true),root=reg(w,ECS_ARCHETYPE,true);
    const int authored=63;
    check(ecs_require(w,root,value,&authored)==ECS_OK&&ecs_require(w,root,tag)==ECS_OK,"small sparse requirements");
    auto *rows=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));
    check(rows&&ecs_spawn_many(w,{},count,rows)==ECS_OK&&
          ecs_reserve_sparse(w,value,16)==ECS_OK&&ecs_reserve_sparse(w,tag,16)==ECS_OK,"reserve dense only");
    const auto bytes=ecs_stats(w).allocated_bytes;
    const uint32_t ids[]{0,2048,8192,4096,6144};
    EcsSparseReadView v{};
    for(uint32_t i=0;i<4;++i){
        const int payload=int(i+1);
        check(ecs_add(w,rows[ids[i]],value,&payload)==ECS_OK&&
              ecs_add(w,rows[ids[i]],tag,nullptr)==ECS_OK,"rare value and tag");
    }
    check(ecs_stats(w).allocated_bytes==bytes&&ecs_sparse_read_begin(w,value,&v)&&
          !v.pages&&v.count==4,"four widely spaced rows have no index page overhead");
    for(uint32_t i=0;i<4;++i)
        check(v.entities[i].index==ids[i]&&read(w,rows[ids[i]],value)==int(i+1)&&
              ecs_sparse_read_at(v,rows[ids[i]])==ecs_get_const(w,rows[ids[i]],value),"small dense order and values");
    const auto old=rows[2048];
    check(ecs_despawn(w,old)==ECS_OK&&ecs_spawn(w,{},&rows[2048])==ECS_OK&&rows[2048].index==old.index&&
          rows[2048].generation!=old.generation&&ecs_add(w,rows[2048],value,&authored)==ECS_OK&&
          ecs_add(w,rows[2048],tag,nullptr)==ECS_OK,"small swap removal and reuse");
    check(ecs_sparse_read_begin(w,value,&v)&&v.count==4&&!v.pages&&v.entities[1].index==4096&&
          !ecs_has(w,old,value)&&!ecs_has(w,old,tag)&&!ecs_sparse_read_at(v,old)&&
          read(w,rows[4096],value)==4&&read(w,rows[2048],value)==authored,"exact generations and swap order");
    EcsQuery q{};EcsBatch batch{};
    check(ecs_query_begin(w,{&value,1},{},&q)==ECS_OK&&
          ecs_add(w,rows[ids[4]],root,nullptr)==ECS_OK&&ecs_query_next(&q,&batch)==ECS_STALE,
          "required insertion promotes and invalidates query");
    check(ecs_sparse_read_begin(w,value,&v)&&v.pages&&v.count==5&&
          ecs_has(w,rows[ids[4]],tag)&&read(w,rows[ids[4]],value)==authored,"promoted value and tag");
    for(uint32_t i=0;i<5;++i){
        const auto e=rows[ids[i]];
        check(ecs_sparse_read_at(v,e)==ecs_get_const(w,e,value)&&ecs_has(w,e,tag),"promoted exact membership");
    }
    check(!ecs_sparse_read_at(v,old)&&!ecs_sparse_read_at(v,rows[1]),"promoted stale and missing");
    for(uint32_t i=0;i<5;++i){
        const auto e=rows[ids[i]];
        check(ecs_despawn(w,e)==ECS_OK&&!ecs_has(w,e,value)&&!ecs_has(w,e,tag),"promoted despawn");
    }
    check(ecs_sparse_read_begin(w,value,&v)&&v.pages&&!v.count,"paged storage never demotes");
    free(rows);ecs_destroy(w);

    // Bulk spawn via required components, then explicit range on an existing
    // small pool must retain old membership outside the requested range.
    w=ecs_create({count,8,4});check(w,"bulk sparse world");
    const auto sparse=reg(w,ECS_SPARSE),owner=reg(w,ECS_ARCHETYPE,true);
    check(ecs_require(w,owner,sparse,&authored)==ECS_OK,"bulk required sparse");
    EcsEntity first[3]{},second[3]{};
    check(ecs_spawn_many(w,{&owner,1},3,first)==ECS_OK&&ecs_sparse_read_begin(w,sparse,&v)&&!v.pages&&v.count==3,
          "bulk small mode");
    check(ecs_spawn_many(w,{&owner,1},3,second)==ECS_OK&&ecs_sparse_read_begin(w,sparse,&v)&&v.pages&&v.count==6,
          "bulk crosses threshold");
    for(auto e:first)check(read(w,e,sparse)==authored,"bulk original membership");
    for(auto e:second)check(read(w,e,sparse)==authored,"bulk new membership");
    ecs_destroy(w);
}

#if defined(VEINGINE_TEST_WRAP_ECS_ALLOC)
// Fail each allocation in a real mixed-storage insertion, including failures
// after sparse capacity has moved. Membership and existing component data
// must remain intact; a retry must be able to reuse retained capacity.
static void bundle_allocation_failures(){
    bool success=false;unsigned failures=0;
    for(unsigned fail_at=1;fail_at<32;++fail_at){
        auto *w=ecs_create({8,8,8});check(w,"bundle fault world");
        const auto existing=reg(w,ECS_ARCHETYPE);
        EcsEntity old{};int value=19;
        check(ecs_spawn(w,{&existing,1},&old)==ECS_OK&&ecs_set(w,old,existing,&value)==ECS_OK,
              "preexisting ECS state");
        const auto before=ecs_stats(w);
        const EcsComponentDesc defs[]{{0,1,ECS_ARCHETYPE},{sizeof(int),alignof(int),ECS_SPARSE}};
        const EcsBundleRequirement reqs[]{{0,1,true,&value},{1,existing,false,&value},
                                           {0,existing,false,&value}};
        EcsComponent out[]{91,92};EcsQuery q{};EcsBatch b{};
        check(ecs_query_begin(w,{&existing,1},{},&q)==ECS_OK,"query before fault");
        fail_alloc_countdown=fail_at;
        const auto status=ecs_register_bundle(w,defs,2,reqs,3,out);
        fail_alloc_countdown=0;
        if(status==ECS_OK){success=true;check(out[0]==1&&out[1]==2,"bundle fault success IDs");}
        else {
            ++failures;
            check(status==ECS_MEMORY&&stats_equal(before,ecs_stats(w))&&out[0]==91&&out[1]==92&&
                  ecs_query_next(&q,&b)==ECS_OK&&read(w,old,existing)==19,
                  "allocation failure atomic including query version");
            check(ecs_register_bundle(w,defs,2,reqs,3,out)==ECS_OK&&out[0]==1&&out[1]==2,"same IDs on retry");
        }
        EcsEntity e{};
        check(ecs_spawn(w,{out,1},&e)==ECS_OK&&read(w,e,out[1])==19&&read(w,e,existing)==19,
              "bundle publishes dependencies after retry");
        ecs_destroy(w);if(success)break;
    }
    check(success&&failures>=8,"all bundle allocation sites fault injected");
}
static void sparse_promotion_failures(){
    // For ordinary add, a successful preflight may retain a fully indexed
    // directory if the prospective page fails. For explicit range reserve,
    // every failed allocation must preserve the old bytes and query version.
    constexpr uint32_t count=8193;
    for(unsigned mode=0;mode<3;++mode){
        unsigned failures=0;bool success=false;
        for(unsigned fail_at=1;fail_at<16;++fail_at){
            auto *w=ecs_create({count,4,2});check(w,"sparse fault world");
            const auto c=reg(w,ECS_SPARSE);
            auto *rows=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));
            check(rows&&ecs_spawn_many(w,{},count,rows)==ECS_OK&&ecs_reserve_sparse(w,c,8)==ECS_OK,"fault dense reserve");
            const uint32_t ids[]{0,2048,4096,8192};
            for(uint32_t i=0;i<4;++i){const int v=int(i+1);check(ecs_add(w,rows[ids[i]],c,&v)==ECS_OK,"fault old rows");}
            if(mode==2)check(ecs_reserve_sparse_range(w,c,0,1)==ECS_OK,"fault already paged");
            EcsSparseReadView before{},after{};
            check(ecs_sparse_read_begin(w,c,&before)&&(bool(before.pages)==(mode==2)),"fault original index");
            const auto stats=ecs_stats(w);const int fresh=99;
            fail_alloc_countdown=fail_at;
            const auto rc=mode?ecs_reserve_sparse_range(w,c,6144,1025):ecs_add(w,rows[6144],c,&fresh);
            fail_alloc_countdown=0;
            check(ecs_sparse_read_begin(w,c,&after),"fault refresh");
            if(rc==ECS_OK)success=true;
            else{
                ++failures;
                check(rc==ECS_MEMORY&&after.count==4&&!ecs_has(w,rows[6144],c),"failed promotion publishes no row");
                if(mode)check(stats_equal(stats,ecs_stats(w))&&before.version==after.version&&before.pages==after.pages,
                              "range failure atomic index, bytes and version");
                else if(!after.pages)check(stats_equal(stats,ecs_stats(w))&&before.version==after.version,"new directory creation rollback");
                else check(after.version!=before.version,"retained complete index invalidates old borrow");
            }
            for(uint32_t i=0;i<4;++i)
                check(read(w,rows[ids[i]],c)==int(i+1)&&after.entities[i].index==ids[i]&&
                      ecs_sparse_read_at(after,rows[ids[i]])==ecs_get_const(w,rows[ids[i]],c),"fault preserves all rows");
            if(!success){
                check((mode?ecs_reserve_sparse_range(w,c,6144,1025):ecs_add(w,rows[6144],c,&fresh))==ECS_OK,"fault promotion retry");
            }
            if(mode){
                const auto reserved=ecs_stats(w);
                fail_alloc_countdown=1;
                const auto add1=ecs_add(w,rows[6144],c,&fresh);
                const auto add2=ecs_add(w,rows[7168],c,&fresh);
                fail_alloc_countdown=0;
                check(add1==ECS_OK&&add2==ECS_OK&&stats_equal(reserved,ecs_stats(w)),"exact reserved page insert without allocation");
            }
            check(ecs_sparse_read_begin(w,c,&after)&&after.pages&&read(w,rows[6144],c)==fresh,"fault final index");
            free(rows);ecs_destroy(w);
            if(success)break;
        }
        check(success&&failures>=(mode==0?6u:mode==1?7u:3u),"all promotion and range allocation positions exercised");
        printf("Sparse index mode %u: %u induced allocation failures, retry exact\n",mode,failures);
    }
}
static void injected_allocation_failures() {
    bool reached_success = false;
    unsigned failures = 0;
    for (unsigned fail_at = 1; fail_at < 32; ++fail_at) {
        auto *w = ecs_create({8, 8, 8});
        check(w, "fault world");
        const auto old = reg(w, ECS_ARCHETYPE), root = reg(w, ECS_ARCHETYPE), sparse = reg(w, ECS_SPARSE),
                   required = reg(w, ECS_ARCHETYPE);
        const int authored = 19, default_value = 41;
        check(ecs_require(w, root, sparse, &default_value) == ECS_OK &&
                  ecs_require(w, root, required, &default_value) == ECS_OK,
              "fault graph");
        EcsEntity e{};
        check(ecs_spawn(w, {&old, 1}, &e) == ECS_OK && ecs_set(w, e, old, &authored) == ECS_OK,
              "fault existing row");
        fail_alloc_countdown = fail_at;
        const auto status = ecs_add(w, e, root, &authored);
        fail_alloc_countdown = 0;
        if (status == ECS_OK) {
            reached_success = true;
        } else {
            ++failures;
            check(status == ECS_MEMORY && ecs_alive(w, e) && ecs_stats(w).entities == 1 &&
                      read(w, e, old) == authored && !ecs_has(w, e, root) && !ecs_has(w, e, sparse) &&
                      !ecs_has(w, e, required),
                  "allocation failure publishes no membership");
            check(ecs_add(w, e, root, &authored) == ECS_OK, "retry succeeds after allocation failure");
        }
        check(read(w, e, old) == authored && read(w, e, root) == authored &&
                  read(w, e, sparse) == default_value && read(w, e, required) == default_value,
              "mixed migration preserved all bytes");
        ecs_destroy(w);
        if (reached_success)
            break;
    }
    check(reached_success && failures >= 5, "all allocation positions exercised");
}
#endif
static void wide() {
    constexpr uint32_t n = 4096;
    auto *w = ecs_create({2, n, 4});
    check(w, "wide world");
    EcsComponent last{};
    for (uint32_t i = 0; i < n; ++i)
        last = reg(w, ECS_ARCHETYPE, true);
    for (uint32_t i = 0; i + 1 < n; ++i)
        check(ecs_require(w, i, i + 1) == ECS_OK, "deep chain");
    check(ecs_require(w, last, 0) == ECS_INVALID, "deep cycle");
    EcsComponent root = 0;
    EcsEntity e{};
    check(ecs_spawn(w, {&root, 1}, &e) == ECS_OK && ecs_stats(w).archetypes == 2, "deep one table");
    for (uint32_t i = 0; i < n; ++i)
        check(ecs_has(w, e, i), "deep membership");
    ecs_destroy(w);
}
static void atomic_remove_many(){
    auto *w=ecs_create({8,8,8});check(w,"remove-many world");
    const auto keep=reg(w,ECS_ARCHETYPE),root=reg(w,ECS_ARCHETYPE),dense=reg(w,ECS_ARCHETYPE),sparse=reg(w,ECS_SPARSE);
    const int value=27;check(ecs_require(w,root,dense,&value)==ECS_OK&&ecs_require(w,root,sparse,&value)==ECS_OK,"remove requirements");
    const EcsComponent initial[]{keep,root};EcsEntity e{},other{};
    check(ecs_spawn(w,{initial,2},&e)==ECS_OK&&ecs_spawn(w,{initial,2},&other)==ECS_OK&&ecs_set(w,e,keep,&value)==ECS_OK,"remove source");
    const EcsComponent dependencies[]{dense,sparse},reverse[]{sparse,dense},duplicate[]{root,root};
    check(ecs_remove_many(w,e,{dependencies,2})==ECS_INVALID&&ecs_remove_many(w,e,{reverse,2})==ECS_INVALID&&
          ecs_remove_many(w,e,{duplicate,2})==ECS_INVALID&&read(w,e,dense)==value&&read(w,e,sparse)==value,
          "requirement, ordering and duplicates reject without partial removal");
    const EcsComponent all[]{root,dense,sparse};
    check(ecs_remove_many(w,e,{all,3})==ECS_OK&&ecs_alive(w,e)&&read(w,e,keep)==value&&
          !ecs_has(w,e,root)&&!ecs_has(w,e,dense)&&!ecs_has(w,e,sparse)&&read(w,other,dense)==value&&read(w,other,sparse)==value,
          "single dense migration plus sparse removal preserves handle, values and unrelated rows");
    check(ecs_remove_many(w,e,{all,3})==ECS_NOT_FOUND&&read(w,e,keep)==value,"missing membership rejects atomically");
    ecs_destroy(w);
}
static void atomic_exchange(){
    auto *w=ecs_create({8,9,8});check(w,"exchange world");
    const auto keep=reg(w,ECS_ARCHETYPE),old=reg(w,ECS_SPARSE),added=reg(w,ECS_SPARSE),dense=reg(w,ECS_ARCHETYPE),
        required=reg(w,ECS_SPARSE),retained=reg(w,ECS_SPARSE),conflict=reg(w,ECS_ARCHETYPE);
    const int value=27,other_value=52;
    check(ecs_require(w,added,dense,&value)==ECS_OK&&ecs_require(w,dense,required,&value)==ECS_OK&&
          ecs_require(w,retained,keep)==ECS_OK&&ecs_require(w,conflict,old)==ECS_OK,"exchange dependencies");
    const EcsComponent initial[]{keep,old,retained};EcsEntity e{},other{};
    check(ecs_spawn(w,{initial,3},&e)==ECS_OK&&ecs_spawn(w,{initial,3},&other)==ECS_OK&&
          ecs_set(w,e,keep,&other_value)==ECS_OK&&ecs_set(w,e,old,&value)==ECS_OK,"exchange source");
    check(ecs_exchange(w,e,{&old,1},conflict,&value)==ECS_INVALID&&
          ecs_exchange(w,e,{&keep,1},added,&value)==ECS_INVALID&&
          ecs_exchange(w,e,{&old,1},retained,&value)==ECS_EXISTS&&
          ecs_lock_structure(w)&&ecs_exchange(w,e,{&old,1},added,&value)==ECS_LIMIT,"exchange rejects conflict, existing and lock");
    ecs_unlock_structure(w);
    check(read(w,e,old)==value&&!ecs_has(w,e,added)&&!ecs_has(w,e,dense)&&read(w,e,keep)==other_value,"rejected exchange unchanged");
    const auto before=ecs_stats(w).archetypes;EcsQuery q{};EcsBatch batch{};
    check(ecs_query_begin(w,{}, {},&q)==ECS_OK&&ecs_exchange(w,e,{&old,1},added,&other_value)==ECS_OK&&
          ecs_query_next(&q,&batch)==ECS_STALE&&ecs_stats(w).archetypes==before+1&&
          !ecs_has(w,e,old)&&read(w,e,added)==other_value&&read(w,e,dense)==value&&read(w,e,required)==value&&
          read(w,e,keep)==other_value&&ecs_has(w,e,retained)&&ecs_has(w,other,old),"one final exchange preserves unrelated values and identity");
    const EcsComponent remove[]{added,dense,required};
    check(ecs_exchange(w,e,{remove,3},old,&value)==ECS_OK&&read(w,e,old)==value&&
          !ecs_has(w,e,added)&&!ecs_has(w,e,dense)&&!ecs_has(w,e,required)&&read(w,e,keep)==other_value,
          "reverse mixed dense/sparse exchange");
    ecs_destroy(w);
    w=ecs_create({8,4,2});check(w,"bounded exchange world");
    const auto a=reg(w,ECS_ARCHETYPE),b=reg(w,ECS_ARCHETYPE),c=reg(w,ECS_SPARSE);
    const EcsComponent source[]{a,c};
    check(ecs_spawn(w,{source,2},&e)==ECS_OK&&ecs_set(w,e,c,&value)==ECS_OK&&
          ecs_exchange(w,e,{source,2},b,&value)==ECS_LIMIT&&ecs_has(w,e,a)&&read(w,e,c)==value&&!ecs_has(w,e,b),
          "archetype capacity refusal preserves old membership");
    ecs_destroy(w);
}
static void retained_dependency_membership(){
    constexpr uint32_t types=1024;
    auto *w=ecs_create({8,types,16});check(w,"wide retained dependency world");
    const auto value=reg(w,ECS_ARCHETYPE),old=reg(w,ECS_SPARSE),next=reg(w,ECS_ARCHETYPE);
    const auto dense_root=reg(w,ECS_ARCHETYPE,true),sparse_root=reg(w,ECS_SPARSE,true),foreign_root=reg(w,ECS_SPARSE,true);
    const int initial=23,replacement=57,payload=89;
    const EcsComponent roots[]{dense_root,sparse_root,foreign_root};
    for(auto root:roots)
        check(ecs_require(w,root,old,&initial)==ECS_OK,"guard requires old");
    for(uint32_t i=6;i<types;++i){
        const auto unused=reg(w,i%2?ECS_ARCHETYPE:ECS_SPARSE,true);
        check(ecs_require(w,unused,old,&initial)==ECS_OK,"unused authored guard");
    }
    EcsEntity plain{},dense{},sparse{},both{},foreign{};
    const EcsComponent plain_types[]{value,old},dense_types[]{value,dense_root},sparse_types[]{value,sparse_root};
    const EcsComponent both_types[]{value,dense_root,sparse_root},foreign_types[]{value,foreign_root};
    check(ecs_spawn(w,{plain_types,2},&plain)==ECS_OK&&ecs_set(w,plain,value,&payload)==ECS_OK&&ecs_set(w,plain,old,&initial)==ECS_OK&&
          ecs_spawn(w,{dense_types,2},&dense)==ECS_OK&&ecs_spawn(w,{sparse_types,2},&sparse)==ECS_OK&&
          ecs_spawn(w,{both_types,3},&both)==ECS_OK&&ecs_spawn(w,{foreign_types,2},&foreign)==ECS_OK,"exact active guards");
    const EcsEntity guarded[]{dense,sparse,both,foreign};
    for(auto e:guarded){
        check(ecs_exchange(w,e,{&old,1},next,&replacement)==ECS_INVALID&&
              ecs_reserve_exchange(w,e,{&old,1},next)==ECS_INVALID&&
              ecs_remove_many(w,e,{&old,1})==ECS_INVALID&&read(w,e,old)==initial&&!ecs_has(w,e,next),
              "retained dense or sparse guard rejects without publication");
    }
    // A sparse pool is active on another entity sharing the same archetype,
    // but that membership and unused schemas must not block a plain row.
    check(ecs_reserve_exchange(w,plain,{&old,1},next)==ECS_OK&&
          read(w,plain,old)==initial&&!ecs_has(w,plain,next)&&
          ecs_exchange(w,plain,{&old,1},next,&replacement)==ECS_OK&&
          !ecs_has(w,plain,old)&&read(w,plain,next)==replacement&&read(w,plain,value)==payload,
          "absent guards do not constrain actual entity");
    const EcsComponent remove_both[]{old,dense_root,sparse_root};
    check(ecs_exchange(w,both,{remove_both,3},next,&replacement)==ECS_OK&&
          !ecs_has(w,both,old)&&!ecs_has(w,both,dense_root)&&!ecs_has(w,both,sparse_root)&&
          read(w,both,next)==replacement,"remove all retained guards in one transaction");
    const EcsComponent remove_sparse[]{old,sparse_root};
    check(ecs_remove_many(w,sparse,{remove_sparse,2})==ECS_OK&&!ecs_has(w,sparse,old)&&!ecs_has(w,sparse,sparse_root)&&
          ecs_has(w,sparse,value)&&ecs_has(w,foreign,foreign_root)&&read(w,foreign,old)==initial&&
          ecs_has(w,dense,dense_root)&&read(w,dense,old)==initial,"sparse activation removal and unrelated membership");
    check(ecs_exchange(w,plain,{&next,1},old,&initial)==ECS_OK&&read(w,plain,old)==initial&&
          !ecs_has(w,plain,next)&&read(w,plain,value)==payload&&ecs_entity_count(w)==5,"reverse preserves handle and payload");
    ecs_destroy(w);
}
#if defined(VEINGINE_TEST_WRAP_ECS_ALLOC)
static void injected_remove_many(){
    bool success=false;unsigned failures=0;
    for(unsigned n=1;n<32;++n){
        auto *w=ecs_create({8,8,8});check(w,"remove OOM world");
        const auto keep=reg(w,ECS_ARCHETYPE),dense=reg(w,ECS_ARCHETYPE),sparse=reg(w,ECS_SPARSE);
        const EcsComponent initial[]{keep,dense,sparse},remove[]{dense,sparse};EcsEntity e{};
        const int value=57;check(ecs_spawn(w,{initial,3},&e)==ECS_OK&&ecs_set(w,e,keep,&value)==ECS_OK&&
              ecs_set(w,e,dense,&value)==ECS_OK&&ecs_set(w,e,sparse,&value)==ECS_OK,"remove OOM source");
        fail_alloc_countdown=n;const auto rc=ecs_remove_many(w,e,{remove,2});fail_alloc_countdown=0;
        if(rc!=ECS_OK){
            ++failures;check(rc==ECS_MEMORY&&ecs_alive(w,e)&&read(w,e,keep)==value&&
                read(w,e,dense)==value&&read(w,e,sparse)==value,"remove OOM preserves exact composition and payload");
            check(ecs_remove_many(w,e,{remove,2})==ECS_OK,"remove retry after OOM");
        }else success=true;
        check(ecs_alive(w,e)&&read(w,e,keep)==value&&!ecs_has(w,e,dense)&&!ecs_has(w,e,sparse),"remove OOM postcondition");
        ecs_destroy(w);if(success)break;
    }
    check(success&&failures>0,"remove allocation fault exercised");
}
static void injected_exchange(){
    bool success=false;unsigned failures=0;
    for(unsigned n=1;n<40;++n){
        auto *w=ecs_create({8,8,8});check(w,"exchange OOM world");
        const auto keep=reg(w,ECS_ARCHETYPE),old=reg(w,ECS_SPARSE),added=reg(w,ECS_SPARSE),dense=reg(w,ECS_ARCHETYPE);
        const int value=57;check(ecs_require(w,added,dense,&value)==ECS_OK,"exchange OOM requirement");
        const EcsComponent initial[]{keep,old};EcsEntity e{};
        check(ecs_spawn(w,{initial,2},&e)==ECS_OK&&ecs_set(w,e,keep,&value)==ECS_OK&&ecs_set(w,e,old,&value)==ECS_OK,"exchange OOM source");
        fail_alloc_countdown=n;const auto rc=ecs_exchange(w,e,{&old,1},added,&value);fail_alloc_countdown=0;
        if(rc!=ECS_OK){
            ++failures;check(rc==ECS_MEMORY&&ecs_alive(w,e)&&read(w,e,keep)==value&&read(w,e,old)==value&&
               !ecs_has(w,e,added)&&!ecs_has(w,e,dense),"exchange OOM exact unchanged membership and payload");
            check(ecs_exchange(w,e,{&old,1},added,&value)==ECS_OK,"exchange retry after OOM");
        }else success=true;
        check(ecs_alive(w,e)&&read(w,e,keep)==value&&!ecs_has(w,e,old)&&read(w,e,added)==value&&read(w,e,dense)==value,"exchange OOM postcondition");
        ecs_destroy(w);if(success)break;
    }
    check(success&&failures>0,"exchange allocation fault exercised");
}
#endif
int main() {
    sparse_small_storage();
    graph();
    atomic_remove_many();
    atomic_exchange();retained_dependency_membership();
    registration_bundle();reserve_exchange_contract();
    aligned_requirement_defaults();
    initial_callback_failures();
    failures();
#if defined(VEINGINE_TEST_WRAP_ECS_ALLOC)
    sparse_promotion_failures();
    bundle_allocation_failures();
    injected_allocation_failures();
    injected_remove_many();
    injected_exchange();
#endif
    wide();
    puts("Required components: mixed storage, precedence, cycles, deep dependency graph and atomic failures "
         "passed");
}
