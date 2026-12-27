#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/net/replication.hpp"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
using namespace veingine::ecs;
using namespace veingine::net;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Net ECS: %s\n", label);
        exit(1);
    }
}
namespace sc=veingine::schema;
static bool valid_counter(const void *p){return *static_cast<const uint32_t *>(p)<=1000;}
constexpr sc::Property counter_fields[]{{"value","Value",sc::PropertyType::u32,0,0}};
constexpr sc::Schema counter_sparse{"counter","Counter",counter_fields,nullptr,{4,4,ECS_SPARSE},1,false,valid_counter};
constexpr sc::Schema counter_table{"counter","Counter",counter_fields,nullptr,{4,4,ECS_ARCHETYPE},1,false,valid_counter};
static EcsEntity spawn(EcsWorld *w, EcsComponent id, EcsComponent value, uint64_t network, uint32_t v) {
    EcsEntity e{};
    NetworkIdentity identity{network};
    check(ecs_spawn(w, {&id, 1}, &e) == ECS_OK && ecs_set(w, e, id, &identity) == ECS_OK &&
              ecs_add(w, e, value, &v) == ECS_OK,
          "spawn");
    return e;
}
struct alignas(128) AlignedCounter {uint32_t value,local;};
static bool valid_aligned_counter(const void *p){
    return p&&uintptr_t(p)%alignof(AlignedCounter)==0&&static_cast<const AlignedCounter *>(p)->value<=1000;
}
static void aligned_fields_test(){
    static constexpr sc::Property fields[]{{"value","Value",sc::PropertyType::u32,offsetof(AlignedCounter,value),0}};
    constexpr sc::Schema sparse{"aligned.counter","Aligned counter",fields,nullptr,
        {sizeof(AlignedCounter),alignof(AlignedCounter),ECS_SPARSE},1,false,valid_aligned_counter};
    auto dense=sparse;dense.storage.storage=ECS_ARCHETYPE;
    auto *w=ecs_create({4,4,4}),*other=ecs_create({4,4,4});
    EcsComponent id{},other_id{},value{},other_value{};
    check(w&&other&&net_register_identity(w,&id)==ECS_OK&&net_register_identity(other,&other_id)==ECS_OK&&
          ecs_register(w,sparse.storage,&value)==ECS_OK&&ecs_register(other,dense.storage,&other_value)==ECS_OK,
          "over-aligned sparse/dense schemas");
    EcsEntity a[2]{},b[2]{};
    for(uint32_t i=0;i<2;++i){
        const NetworkIdentity identity{1u+i};
        const AlignedCounter from{21u+i,77},to{0,99u+i};
        check(ecs_spawn(w,{&id,1},&a[i])==ECS_OK&&ecs_set(w,a[i],id,&identity)==ECS_OK&&
              ecs_add(w,a[i],value,&from)==ECS_OK&&ecs_spawn(other,{&other_id,1},&b[i])==ECS_OK&&
              ecs_set(other,b[i],other_id,&identity)==ECS_OK&&ecs_add(other,b[i],other_value,&to)==ECS_OK,
              "actual over-aligned records");
    }
    const sc::ComponentBinding src{&sparse,value},dst{&dense,other_value};
    auto *sender=replica_create(w,id,&src,1,{4,4,256,256});
    auto *receiver=replica_create(other,other_id,&dst,1,{4,4,256,256});
    uint8_t bytes[256]{};size_t written{};
    check(sender&&receiver&&replica_encode(sender,1,bytes,sizeof(bytes),&written)==REPLICA_OK&&
          replica_apply(receiver,bytes,written)==REPLICA_OK,"two decoded over-aligned patches");
    for(uint32_t i=0;i<2;++i){
        const auto *actual=static_cast<const AlignedCounter *>(ecs_get_const(other,b[i],other_value));
        check(actual&&uintptr_t(actual)%alignof(AlignedCounter)==0&&actual->value==21u+i&&actual->local==99u+i,
              "aligned patch and preserved unreflected native data");
    }
    replica_destroy(receiver);replica_destroy(sender);ecs_destroy(other);ecs_destroy(w);
}
static bool only_identity(uint64_t id,EcsEntity,void *user){return id==*static_cast<const uint64_t *>(user);}
static void mixed_fields_test() {
    auto *w = ecs_create({8, 8, 8});
    EcsComponent id{}, a{}, b{};
    check(w && net_register_identity(w, &id) == ECS_OK &&
          ecs_register(w, {4, 4, ECS_SPARSE}, &a) == ECS_OK &&
          ecs_register(w, {4, 4, ECS_ARCHETYPE}, &b) == ECS_OK, "mixed schema");
    auto first = spawn(w, id, a, 10, 1);
    spawn(w, id, a, 20, 2);
    uint32_t extra = 3;
    check(ecs_add(w, first, b, &extra) == ECS_OK, "optional second field");
    constexpr sc::Schema auxiliary{"counter_aux","Counter auxiliary",counter_fields,nullptr,{4,4,ECS_ARCHETYPE},1,false,valid_counter};
    const sc::ComponentBinding fields[]{{&auxiliary,b},{&counter_sparse,a}};
    auto *r = replica_create(w, id, fields, 2, {8, 3, 256, 256});
    auto *limited = replica_create(w, id, fields, 2, {8, 2, 256, 256});
    check(r && limited, "mixed replicators");
    uint8_t bytes[256]{};
    size_t written{};
    check(replica_encode(r, 1, bytes, sizeof(bytes), &written) == REPLICA_OK &&
          written == 68 && replica_stats(r).last_patches == 3, "one-pass mixed field counts");
    // Sequence/count header 20, entity ID/count 12, then two 8-byte fields.
    check(bytes[31] == 2 && bytes[59] == 1, "wire count words");
    uint32_t zero = 0;
    check(ecs_set(w, first, a, &zero) == ECS_OK && ecs_set(w, first, b, &zero) == ECS_OK &&
          replica_apply(r, bytes, written) == REPLICA_OK &&
          *static_cast<uint32_t *>(ecs_get(w, first, a)) == 1 &&
          *static_cast<uint32_t *>(ecs_get(w, first, b)) == 3, "mixed field decode");
#ifdef VEINGINE_ECS_CHECK_ACCESS
    // Valid packet, but the second component is declared Read-only. This
    // previously published the first decoded field before the second write
    // was denied, despite returning failure and preserving last_sequence.
    check(replica_encode(r,2,bytes,sizeof(bytes),&written)==REPLICA_OK&&
          ecs_set(w,first,a,&zero)==ECS_OK&&ecs_set(w,first,b,&zero)==ECS_OK,"checked atomic preflight fixture");
    const EcsAccess read_only_second[]{{id,EcsAccessMode::Read},{a,EcsAccessMode::Write},{b,EcsAccessMode::Read}};
    EcsAccessScope scope{};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,read_only_second,3),"checked replica scope");
    check(replica_apply(r,bytes,written)==REPLICA_INVALID&&!ecs_access_end(&scope),"denied second write rejects entire packet");
    ecs_unlock_structure(w);
    check(*static_cast<const uint32_t *>(ecs_get_const(w,first,a))==0&&
          *static_cast<const uint32_t *>(ecs_get_const(w,first,b))==0&&replica_stats(r).last_sequence==1,
          "failed write preflight changes neither first nor second field nor sequence");
    const EcsAccess write_both[]{{id,EcsAccessMode::Read},{a,EcsAccessMode::Write},{b,EcsAccessMode::Write}};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,write_both,3),"fully authorized replica scope");
    check(replica_apply(r,bytes,written)==REPLICA_OK&&ecs_access_end(&scope),"same packet succeeds with complete write access");
    ecs_unlock_structure(w);
    check(*static_cast<const uint32_t *>(ecs_get_const(w,first,a))==1&&
          *static_cast<const uint32_t *>(ecs_get_const(w,first,b))==3&&replica_stats(r).last_sequence==2,
          "retry commits all fields and sequence");
#endif
    check(replica_encode(limited, 2, bytes, sizeof(bytes), &written) == REPLICA_LIMIT && written == 0,
          "patch limit still enforced");
    const void *view = bytes;
    written = sizeof(bytes);
    check(replica_encode_view(nullptr, 1, &view, &written) == REPLICA_INVALID && !view && !written,
          "invalid replica clears borrowed outputs");
    view = bytes;
    written = sizeof(bytes);
    check(replica_encode_view(r, 0, &view, &written) == REPLICA_INVALID && !view && !written,
          "invalid sequence clears borrowed outputs");
    replica_destroy(limited);
    replica_destroy(r);
    ecs_destroy(w);
}

static double bench_ms(){timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return double(t.tv_sec)*1e3+double(t.tv_nsec)*1e-6;}
static int number_compare(const void *a,const void *b){const double x=*static_cast<const double *>(a),y=*static_cast<const double *>(b);return x<y?-1:x>y;}
static void snapshot_benchmark(){
    constexpr uint32_t n=100000,iterations=9;
    auto *w=ecs_create({n,4,4}),*remote=ecs_create({n,4,4});EcsComponent identity{},value{},ri{},rv{};
    check(w&&remote&&net_register_identity(w,&identity)==ECS_OK&&net_register_identity(remote,&ri)==ECS_OK&&
          ecs_register(w,counter_table.storage,&value)==ECS_OK&&ecs_register(remote,counter_table.storage,&rv)==ECS_OK,"benchmark registry");
    auto *entities=static_cast<EcsEntity *>(malloc(size_t(n)*sizeof(EcsEntity)));auto *others=static_cast<EcsEntity *>(malloc(size_t(n)*sizeof(EcsEntity)));
    check(entities&&others,"benchmark rows");const EcsComponent local_types[]{identity,value},remote_types[]{ri,rv};
    uint32_t counter=42;const void *initial[]{nullptr,&counter};
    check(ecs_spawn_many_values(w,{local_types,2},initial,n,entities)==ECS_OK&&ecs_spawn_many_values(remote,{remote_types,2},initial,n,others)==ECS_OK,"benchmark actual ECS rows");
    for(uint32_t i=0;i<n;++i){NetworkIdentity id{uint64_t(i)+1};check(ecs_set(w,entities[i],identity,&id)==ECS_OK&&ecs_set(remote,others[i],ri,&id)==ECS_OK,"benchmark stable identity");}
    const sc::ComponentBinding local{&counter_table,value},peer{&counter_table,rv};
    const ReplicationConfig config{n,n,size_t(n)*24+64,size_t(n)*sizeof(uint32_t)};
    auto *send=replica_create(w,identity,&local,1,config),*receive=replica_create(remote,ri,&peer,1,config);check(send&&receive,"benchmark replicators");
    double encode_times[iterations]{},decode_times[iterations]{};size_t written{};
    for(uint32_t i=0;i<iterations;++i){const void *wire{};double started=bench_ms();check(replica_encode_view(send,uint64_t(i)+1,&wire,&written)==REPLICA_OK,"benchmark encode");encode_times[i]=bench_ms()-started;started=bench_ms();check(replica_apply(receive,wire,written)==REPLICA_OK,"benchmark apply");decode_times[i]=bench_ms()-started;}
    qsort(encode_times,iterations,sizeof(double),number_compare);qsort(decode_times,iterations,sizeof(double),number_compare);
    check(*static_cast<const uint32_t *>(ecs_get_const(remote,others[n-1],rv))==42&&replica_stats(receive).last_patches==n,"benchmark actual data");
    printf("100k ECS snapshot %zuB: encode p50 %.3f/p95 %.3f ms, apply p50 %.3f/p95 %.3f ms; two replicas %zu bytes\n",written,encode_times[iterations/2],encode_times[iterations-1],decode_times[iterations/2],decode_times[iterations-1],replica_stats(send).allocated_bytes+replica_stats(receive).allocated_bytes);
    replica_destroy(send);replica_destroy(receive);ecs_destroy(w);ecs_destroy(remote);free(entities);free(others);
}
int main(int argc,char **argv) {
    if(argc==2&&!strcmp(argv[1],"--bench")){snapshot_benchmark();return 0;}
    mixed_fields_test();aligned_fields_test();
    auto *server_world = ecs_create({8, 8, 8}), *client_world = ecs_create({8, 8, 8});
    EcsComponent si{}, ci{}, sv{}, cv{}, dummy{};
    check(server_world && client_world && net_register_identity(server_world, &si) == ECS_OK &&
              ecs_register(client_world, {0, 1, ECS_ARCHETYPE}, &dummy) == ECS_OK &&
              net_register_identity(client_world, &ci) == ECS_OK &&
              ecs_register(server_world, {4, 4, ECS_SPARSE}, &sv) == ECS_OK &&
              ecs_register(client_world, {4, 4, ECS_ARCHETYPE}, &cv) == ECS_OK,
          "schema");
    auto se = spawn(server_world, si, sv, 100, 42);
    const auto se2=spawn(server_world,si,sv,200,99);
    auto ce2 = spawn(client_world, ci, cv, 200, 0);
    auto ce = spawn(client_world, ci, cv, 100, 0);
    check(se.index != ce.index && sv != cv, "different local entity/component IDs");
    const sc::ComponentBinding sf{&counter_sparse,sv}, cf{&counter_table,cv};
    auto *s = replica_create(server_world, si, &sf, 1, {8, 8, 256, 256});
    auto *c = replica_create(client_world, ci, &cf, 1, {8, 8, 256, 256});
    check(s && c, "replicators");
    uint8_t packet[256]{};
    size_t written{};
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK && written > 0, "encode");
    packet[8]^=1;
    check(replica_apply(c,packet,written)==REPLICA_INVALID&&replica_stats(c).last_sequence==0,"incompatible schema rejected atomically");
    packet[8]^=1;
    packet[written - 1] = 255; // corrupt and truncate
    check(replica_apply(c, packet, written - 1) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "truncation atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK, "regenerate");
    packet[written - 1] = 255; // decoder rejects out-of-range final value after first patch staged
    check(replica_apply(c, packet, written) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "decoder error atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_OK &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 42 &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce2, cv)) == 99 &&
              replica_apply(c, packet, written) == REPLICA_STALE,
          "snapshot plus stale replay");
    uint32_t changed=321,hidden=777;check(ecs_set(server_world,se,sv,&changed)==ECS_OK&&ecs_set(server_world,se2,sv,&hidden)==ECS_OK,"new visible and hidden states");
    uint64_t visible=100;
    auto *small=replica_create(server_world,si,&sf,1,{1,1,256,256});
    check(small&&replica_encode(small,2,packet,sizeof(packet),&written,{only_identity,&visible})==REPLICA_OK&&
          replica_stats(small).last_entities==1&&replica_apply(c,packet,written)==REPLICA_OK&&
          *static_cast<const uint32_t *>(ecs_get_const(client_world,ce,cv))==321&&
          *static_cast<const uint32_t *>(ecs_get_const(client_world,ce2,cv))==99,"filtered snapshot fits per-peer bound and doesn't disclose or alter hidden record");
    replica_destroy(small);
    check(ecs_despawn(client_world, ce2) == ECS_OK &&
              replica_encode(s, 3, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_UNKNOWN && replica_stats(c).last_sequence == 2,
          "unknown entity");
    replica_destroy(s);
    replica_destroy(c);
    ecs_destroy(server_world);
    ecs_destroy(client_world);
    puts("ECS snapshot codecs and atomic validation passed");
}
