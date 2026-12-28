#include "veingine/ecs/component.hpp"
#include "veingine/ecs/sparse_view.hpp"
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

using namespace veingine::ecs;

// The small independent model uses a bitset; production API uses lists.
using EcsMask = uint64_t;
static EcsMask ecs_bit(EcsComponent id) { return id < 64 ? EcsMask{1} << id : 0; }
static EcsTypes to_types(EcsMask mask, EcsComponent *ids) {
    uint32_t n = 0;
    for (; mask; mask &= mask - 1)
        ids[n++] = static_cast<uint32_t>(__builtin_ctzll(mask));
    return {ids, n};
}
struct ModelQuery {
    EcsQuery cursor;
    EcsComponent req[64], exc[64];
};
static EcsStatus ecs_query_begin(EcsWorld *w, EcsMask req, EcsMask exc, ModelQuery *q) {
    return ecs_query_begin(w, to_types(req, q->req), to_types(exc, q->exc), &q->cursor);
}
static EcsStatus ecs_query_next(ModelQuery *q, EcsBatch *out) { return ecs_query_next(&q->cursor, out); }
static EcsStatus ecs_spawn_many(EcsWorld *w, EcsMask mask, uint32_t n, EcsEntity *out) {
    EcsComponent ids[64];
    return ecs_spawn_many(w, to_types(mask, ids), n, out);
}
static EcsStatus ecs_spawn(EcsWorld *w, EcsMask mask, EcsEntity *out) {
    return ecs_spawn_many(w, mask, 1, out);
}
static EcsStatus ecs_reserve(EcsWorld *w, EcsMask mask, uint32_t n) {
    EcsComponent ids[64];
    return ecs_reserve(w, to_types(mask, ids), n);
}
static void check(bool valid, const char *description) {
    if (!valid) {
        fprintf(stderr, "ECS: %s\n", description);
        exit(1);
    }
}
static EcsComponent component(EcsWorld *w, size_t size, size_t alignment, EcsStorage storage) {
    EcsComponent id{};
    check(ecs_register(w, {size, alignment, storage}, &id) == ECS_OK, "register component");
    return id;
}
static bool same(EcsEntity a, EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
static bool same_stats(EcsStats a, EcsStats b) {
    return a.entities == b.entities && a.components == b.components && a.archetypes == b.archetypes &&
           a.allocated_bytes == b.allocated_bytes;
}
struct alignas(32) Position {
    int xyz[8];
};
struct Value {
    int n;
};

static void alternating_exclusion(){
    auto *w=ecs_create({12,4,4});check(w,"alternating world");
    const auto value=component(w,sizeof(int),alignof(int),ECS_ARCHETYPE);
    const auto hidden=component(w,0,1,ECS_SPARSE);
    EcsEntity rows[10]{};
    check(ecs_spawn_many(w,{&value,1},10,rows)==ECS_OK,"alternating rows");
    for(unsigned i=0;i<10;i+=2)
        check(ecs_add(w,rows[i],hidden,nullptr)==ECS_OK,"alternating hidden mark");
    EcsQuery q{};EcsBatch b{};
    check(ecs_query_begin(w,{&value,1},{&hidden,1},&q)==ECS_OK,"filtered query");
    for(unsigned i=1;i<10;i+=2)
        check(ecs_query_next(&q,&b)==ECS_OK&&b.count==1&&same(b.entities[0],rows[i]),"singleton accepted run");
    check(ecs_query_next(&q,&b)==ECS_END,"alternating tail consumed");
    check(ecs_remove(w,rows[2],hidden)==ECS_OK&&
          ecs_query_begin(w,{&value,1},{&hidden,1},&q)==ECS_OK&&
          ecs_query_next(&q,&b)==ECS_OK&&b.count==3&&same(b.entities[0],rows[1])&&same(b.entities[2],rows[3]),
          "contiguous accepted run before excluded boundary");
    ecs_destroy(w);
}
static void interleaved_sparse_tables(){
    // More table IDs than a uint32_t mask, alternating accepted/rejected
    // table predicates and varying sparse membership within every table.
    constexpr uint32_t bits=6,table_count=1u<<bits,count=table_count*4;
    auto *w=ecs_create({count,16,table_count+2});check(w,"mixed table world");
    const auto value=component(w,sizeof(uint32_t),alignof(uint32_t),ECS_ARCHETYPE);
    EcsComponent tags[bits]{};
    for(auto &id:tags)id=component(w,0,1,ECS_ARCHETYPE);
    const auto driver=component(w,sizeof(uint32_t),alignof(uint32_t),ECS_SPARSE);
    const auto other=component(w,0,1,ECS_SPARSE);
    const auto hidden=component(w,0,1,ECS_SPARSE);
    EcsEntity rows[count]{};
    for(uint32_t i=0;i<count;++i){
        EcsComponent types[bits+1]{value};uint32_t n=1;
        for(uint32_t j=0;j<bits;++j)if(i&(1u<<j))types[n++]=tags[j];
        check(ecs_spawn(w,{types,n},rows+i)==ECS_OK&&
              ecs_set(w,rows[i],value,&i)==ECS_OK&&ecs_add(w,rows[i],driver,&i)==ECS_OK,
              "mixed table payloads");
        if(i%3u!=0)check(ecs_add(w,rows[i],other,nullptr)==ECS_OK,"mixed required sparse");
        if(i%5u==0)check(ecs_add(w,rows[i],hidden,nullptr)==ECS_OK,"mixed excluded sparse");
    }
    const EcsComponent required[]{value,driver,other},excluded[]{tags[0],hidden};
    const EcsComponent alternate[]{tags[1],hidden};
    const auto before=ecs_stats(w);
    EcsQuery first{},second{};
    check(ecs_query_begin(w,{required,3},{excluded,2},&first)==ECS_OK&&
          ecs_query_begin(w,{required,3},{alternate,2},&second)==ECS_OK,
          "independent mixed table caches");
    for(uint32_t i=0;i<count;++i){
        if(i%3u==0||i%5u==0)continue;
        EcsBatch batch{};
        if(!(i&1u)){
            check(ecs_query_next(&first,&batch)==ECS_OK&&batch.count==1&&same(batch.entities[0],rows[i]),
                  "first exact mixed order");
            const auto *v=static_cast<const uint32_t *>(ecs_batch_column_const(&batch,value,nullptr));
            const auto *d=static_cast<const uint32_t *>(ecs_batch_column_const(&batch,driver,nullptr));
            check(v&&d&&*v==i&&*d==i,"both mixed columns");
        }
        if(!(i&2u))
            check(ecs_query_next(&second,&batch)==ECS_OK&&batch.count==1&&same(batch.entities[0],rows[i]),
                  "second independent predicate");
    }
    EcsBatch b{};
    check(ecs_query_next(&first,&b)==ECS_END&&ecs_query_next(&second,&b)==ECS_END&&
          same_stats(before,ecs_stats(w)),"no query allocation and exact end");
    check(ecs_query_begin(w,{required,3},{excluded,2},&first)==ECS_OK&&ecs_query_next(&first,&b)==ECS_OK,
          "reuse mixed cursor");
    check(ecs_remove(w,rows[2],other)==ECS_OK&&ecs_query_next(&first,&b)==ECS_STALE,
          "structural change invalidates cached table matches");
    check(ecs_query_begin(w,{required,3},{excluded,2},&first)==ECS_OK&&
          ecs_query_next(&first,&b)==ECS_OK&&!same(b.entities[0],rows[2]),"fresh mixed query after mutation");
    ecs_destroy(w);
}
static void initialized_padding() {
    auto *w = ecs_create({8, 8, 8});
    check(w, "padding world");
    const auto a = component(w, 3, 8, ECS_ARCHETYPE);
    const auto b = component(w, 3, 8, ECS_SPARSE);
    const auto root = component(w, 0, 1, ECS_ARCHETYPE);
    const unsigned char value[]{0x12, 0x34, 0x56};
    const unsigned char expected[]{0x12, 0x34, 0x56, 0, 0, 0, 0, 0};
    check(ecs_require(w, root, a, value) == ECS_OK && ecs_require(w, root, b, value) == ECS_OK,
          "padded required defaults");
    EcsEntity e{};
    check(ecs_spawn(w, {}, &e) == ECS_OK && ecs_add(w, e, a, value) == ECS_OK &&
              ecs_add(w, e, b, value) == ECS_OK && !memcmp(ecs_get(w, e, a), expected, sizeof(expected)) &&
              !memcmp(ecs_get(w, e, b), expected, sizeof(expected)),
          "direct initialized payload and deterministic alignment padding");
    check(ecs_despawn(w, e) == ECS_OK && ecs_spawn(w, {&root, 1}, &e) == ECS_OK &&
              !memcmp(ecs_get(w, e, a), expected, sizeof(expected)) &&
              !memcmp(ecs_get(w, e, b), expected, sizeof(expected)),
          "required insertion preserves payload and padding");
    check(ecs_remove(w, e, root) == ECS_OK && ecs_remove(w, e, b) == ECS_OK &&
              ecs_add(w, e, b, nullptr) == ECS_OK && !memcmp(ecs_get(w, e, a), expected, sizeof(expected)),
          "migration preserves initialized row");
    const unsigned char zeros[8]{};
    check(!memcmp(ecs_get(w, e, b), zeros, sizeof(zeros)), "null initial value still zeros full row");
    ecs_destroy(w);
}

static void lifecycle() {
    check(!ecs_create({0, 1, 1}) && !ecs_create({1, 0, 1}) && !ecs_create({1, 1, 0}), "invalid world caps");
    auto *w = ecs_create({128, 16, 32});
    check(w, "create world");
    EcsComponent pos = component(w, sizeof(Position), alignof(Position), ECS_ARCHETYPE);
    EcsComponent val = component(w, sizeof(Value), alignof(Value), ECS_ARCHETYPE);
    EcsComponent tag = component(w, 0, 1, ECS_ARCHETYPE);
    EcsComponent sparse = component(w, sizeof(Position), alignof(Position), ECS_SPARSE);
    EcsComponent marker = component(w, 0, 1, ECS_SPARSE);
    EcsMask p = ecs_bit(pos), v = ecs_bit(val), s = ecs_bit(sparse), m = ecs_bit(marker);
    EcsStats before = ecs_stats(w);
    check(ecs_reserve(w, p, 16) == ECS_OK && ecs_reserve_sparse(w, sparse, 16) == ECS_OK, "reserve");
    check(ecs_stats(w).allocated_bytes > before.allocated_bytes, "reserved memory tracked");
    EcsEntity entities[8]{};
    check(ecs_spawn_many(w, p, 8, entities) == ECS_OK, "bulk spawn");
    for (int i = 0; i < 8; ++i) {
        auto *value = static_cast<Position *>(ecs_get(w, entities[i], pos));
        check(value && reinterpret_cast<uintptr_t>(value) % alignof(Position) == 0 && value->xyz[0] == 0,
              "aligned zero spawn");
        Position data{};
        data.xyz[0] = i + 10;
        check(ecs_set(w, entities[i], pos, &data) == ECS_OK, "set position");
    }
    const EcsEntity a = entities[2], b = entities[7];
    Position initial{};
    initial.xyz[0] = 77;
    auto *unchanged = ecs_get(w, a, pos);
    uint32_t count = ecs_stats(w).archetypes;
    check(ecs_add(w, a, sparse, &initial) == ECS_OK && ecs_add(w, a, marker, nullptr) == ECS_OK,
          "add sparse rows and tag");
    check(ecs_get(w, a, pos) == unchanged && ecs_stats(w).archetypes == count, "sparse add does not migrate");
    check(ecs_has(w, a, marker) && !ecs_get(w, a, marker), "sparse tag");
    check(reinterpret_cast<uintptr_t>(ecs_get(w, a, sparse)) % alignof(Position) == 0, "aligned sparse");
    Value input{99};
    check(ecs_add(w, a, val, &input) == ECS_OK && ecs_add(w, a, tag, nullptr) == ECS_OK, "migrate add");
    check(static_cast<Position *>(ecs_get(w, a, pos))->xyz[0] == 12 &&
              static_cast<Value *>(ecs_get(w, a, val))->n == 99 &&
              static_cast<Position *>(ecs_get(w, a, sparse))->xyz[0] == 77 && ecs_has(w, a, tag),
          "migration preserves shared table and sparse values");
    check(static_cast<Position *>(ecs_get(w, b, pos))->xyz[0] == 17, "swap-popped location updated");
    check(ecs_add(w, a, val, &input) == ECS_EXISTS, "duplicate add");
    check(ecs_remove(w, a, tag) == ECS_OK && ecs_remove(w, a, val) == ECS_OK, "migrate remove");
    check(static_cast<Position *>(ecs_get(w, a, pos))->xyz[0] == 12 && !ecs_has(w, a, val),
          "remove preserves common column");
    check(ecs_add(w, b, sparse, &initial) == ECS_OK, "second sparse row");
    check(ecs_remove(w, a, sparse) == ECS_OK && ecs_has(w, b, sparse) &&
              static_cast<Position *>(ecs_get(w, b, sparse))->xyz[0] == 77,
          "sparse swap-pop repaired");
    check(ecs_add(w, a, sparse, &initial) == ECS_OK, "sparse row reuse");

    ModelQuery q{};
    EcsBatch batch{};
    check(ecs_query_begin(w, p, 0, &q) == ECS_OK, "table query");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 8, "contiguous archetype batch");
    size_t stride{};
    auto *column = static_cast<Position *>(ecs_batch_column(&batch, pos, &stride));
    check(column && stride == sizeof(Position), "column contiguous stride");
    for (uint32_t i = 0; i < batch.count; ++i)
        check(&column[i] == ecs_get(w, batch.entities[i], pos), "batch pointer matches entity location");
    check(!ecs_batch_column(&batch, sparse, &stride), "sparse cannot expose noncontiguous column");
    check(ecs_set(w, a, pos, &initial) == ECS_OK && ecs_batch_column(&batch, pos, nullptr) == column,
          "non-structural set leaves batch valid");
    check(ecs_query_next(&q, &batch) == ECS_END, "table query end");
    check(ecs_query_begin(w, s, 0, &q) == ECS_OK && ecs_query_next(&q, &batch) == ECS_OK &&
              batch.count == 2 && batch.sparse_driver == sparse,
          "pure sparse contiguous batch");
    auto *sparse_column = static_cast<Position *>(ecs_batch_column(&batch, sparse, &stride));
    check(sparse_column && stride == sizeof(Position) && !ecs_batch_column(&batch, pos, nullptr),
          "pure sparse column and unrelated noncontiguous rejection");
    for (uint32_t i = 0; i < batch.count; ++i)
        check(&sparse_column[i] == ecs_get(w, batch.entities[i], sparse) && sparse_column[i].xyz[0] == 77,
              "pure sparse dense pointer");
    EcsBatch forged = batch;
    forged.count++;
    check(!ecs_batch_column(&forged, sparse, nullptr), "forged sparse span rejected");
    EcsBatch sparse_old = batch;
    check(ecs_query_next(&q, &batch) == ECS_END, "pure sparse end");
    check(ecs_query_begin(w, p | s | m, v, &q) == ECS_OK && q.cursor.sparse_driver == marker,
          "smallest required sparse pool");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 1 && same(batch.entities[0], a) &&
              static_cast<Position *>(ecs_batch_column(&batch, sparse, &stride))->xyz[0] == 77 &&
              stride == sizeof(Position),
          "sparse singleton batch");
    check(ecs_query_next(&q, &batch) == ECS_END, "sparse query complete");
    check(ecs_query_begin(w, p, s, &q) == ECS_OK, "sparse-excluded query");
    uint32_t accepted = 0;
    while (ecs_query_next(&q, &batch) == ECS_OK) {
        accepted += batch.count;
        for (uint32_t i = 0; i < batch.count; ++i)
            check(!ecs_has(w, batch.entities[i], sparse), "excluded filtered");
    }
    check(accepted == 6, "excluded sparse matches");
    check(ecs_query_begin(w, 0, 0, &q) == ECS_OK && ecs_query_next(&q, &batch) == ECS_OK, "unfiltered query");
    check(ecs_remove(w, a, marker) == ECS_OK && !ecs_batch_column(&batch, pos, nullptr) &&
              ecs_query_next(&q, &batch) == ECS_STALE && !ecs_batch_column(&sparse_old, sparse, nullptr),
          "structural query invalidation");
    check(ecs_query_begin(w, p, p, &q) == ECS_INVALID, "contradictory query");
    check(ecs_query_begin(w, ecs_bit(63), 0, &q) == ECS_INVALID, "unregistered mask");
    check(ecs_despawn(w, a) == ECS_OK && !ecs_alive(w, a) && !ecs_has(w, a, sparse) &&
              ecs_despawn(w, a) == ECS_INVALID,
          "despawn stale handle");
    EcsEntity reused{};
    check(ecs_spawn(w, 0, &reused) == ECS_OK && reused.index == a.index &&
              reused.generation != a.generation && !ecs_has(w, reused, sparse) && !ecs_has(w, reused, pos),
          "reuse clears all components");
    check(ecs_add(w, a, val, &input) == ECS_INVALID, "stale handle cannot mutate reused entity");
    ecs_destroy(w);
}

static void limits() {
    auto *w = ecs_create({2, 64, 2});
    check(w, "limit world");
    EcsStats original = ecs_stats(w);
    EcsComponent rejected = UINT32_MAX; // Rejected registrations leave the caller output unchanged.
    check(ecs_register(w, {0, 8, ECS_ARCHETYPE}, &rejected) == ECS_INVALID &&
              ecs_register(w, {4, 3, ECS_ARCHETYPE}, &rejected) == ECS_INVALID &&
              ecs_register(w, {SIZE_MAX, 2, ECS_SPARSE}, &rejected) == ECS_INVALID &&
              same_stats(original, ecs_stats(w)) && rejected == UINT32_MAX,
          "descriptor errors atomic");
    EcsComponent ids[64]{};
    for (uint32_t i = 0; i < 64; ++i)
        ids[i] = component(w, 0, 1, ECS_ARCHETYPE);
    EcsStats full = ecs_stats(w);
    check(ids[63] == 63 && ecs_bit(63) == (UINT64_C(1) << 63) && !ecs_bit(64),
          "independent reference bitset capacity");
    check(ecs_register(w, {0, 1, ECS_ARCHETYPE}, &rejected) == ECS_LIMIT && same_stats(full, ecs_stats(w)),
          "component cap rollback");
    EcsEntity entities[2]{};
    EcsMask mask = ecs_bit(ids[63]);
    check(ecs_reserve(w, mask, 2) == ECS_OK && ecs_spawn_many(w, mask, 2, entities) == ECS_OK,
          "max entity and archetype fill");
    EcsStats cap = ecs_stats(w);
    ModelQuery q{};
    EcsBatch batch{};
    check(ecs_query_begin(w, mask, 0, &q) == ECS_OK, "query before failed mutations");
    EcsEntity extra{99, 99};
    check(ecs_spawn(w, mask, &extra) == ECS_LIMIT && extra.index == 99 &&
              ecs_reserve(w, mask, 3) == ECS_LIMIT && ecs_reserve(w, ecs_bit(ids[0]), 1) == ECS_LIMIT &&
              ecs_add(w, entities[0], ids[0], nullptr) == ECS_LIMIT && same_stats(cap, ecs_stats(w)) &&
              ecs_has(w, entities[0], ids[63]) && !ecs_has(w, entities[0], ids[0]),
          "entity/archetype limit rollback");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 2, "failed mutations preserve query");
    ecs_destroy(w);

    w = ecs_create({2, 2, 2});
    check(w, "overflow world");
    EcsComponent large = component(w, SIZE_MAX / 2 + 1, 1, ECS_ARCHETYPE);
    check(ecs_component_matches(w, large, {SIZE_MAX / 2 + 1, 1, ECS_ARCHETYPE}) &&
              !ecs_component_matches(w, large, {SIZE_MAX / 2, 1, ECS_ARCHETYPE}) &&
              !ecs_component_matches(w, large, {SIZE_MAX / 2 + 1, 2, ECS_ARCHETYPE}) &&
              !ecs_component_matches(w, large, {SIZE_MAX / 2 + 1, 1, ECS_SPARSE}) &&
              !ecs_component_matches(w, UINT32_MAX, {}) && !ecs_component_matches(nullptr, large, {}),
          "exact component descriptor validation");
    cap = ecs_stats(w);
    check(ecs_reserve(w, ecs_bit(large), 2) == ECS_MEMORY && same_stats(cap, ecs_stats(w)),
          "column size overflow rolled back");
    ecs_destroy(w);
}

static void wide_types() {
    constexpr uint32_t type_count = 4096, population = 8193, width = 129;
    auto *w = ecs_create({population, type_count, 12});
    auto *small = ecs_create({population, 1, 12});
    check(w && small && ecs_stats(w).allocated_bytes == ecs_stats(small).allocated_bytes,
          "registry memory depends on registered types, not configured capacity");
    ecs_destroy(small);
    EcsComponent id{};
    EcsComponent ids[width]{};
    for (uint32_t i = 0, j = 0; i < type_count; ++i) {
        const bool in_signature = i % 31 == 0 && j < width;
        const bool sparse = i >= 4000;
        check(ecs_register(w, {sizeof(uint32_t), alignof(uint32_t), sparse ? ECS_SPARSE : ECS_ARCHETYPE},
                           &id) == ECS_OK &&
                  id == i,
              "register wide IDs");
        if (in_signature)
            ids[j++] = id;
    }
    check(ids[width - 1] == (width - 1) * 31, "signature spans many machine words");
    const EcsTypes wide{ids, width};
    EcsEntity e[3]{};
    check(ecs_reserve(w, wide, 3) == ECS_OK && ecs_spawn_many(w, wide, 3, e) == ECS_OK, "spawn 129 columns");
    for (uint32_t i = 0; i < width; ++i) {
        uint32_t value = i + 1;
        check(ecs_has(w, e[0], ids[i]) && ecs_set(w, e[0], ids[i], &value) == ECS_OK, "wide column lookup");
    }
    EcsQuery q{};
    EcsBatch b{};
    check(ecs_query_begin(w, wide, {}, &q) == ECS_OK && ecs_query_next(&q, &b) == ECS_OK && b.count == 3,
          "wide query contiguous");
    for (uint32_t i = 0; i < width; ++i) {
        auto *v = static_cast<uint32_t *>(ecs_batch_column(&b, ids[i], nullptr));
        check(v && v[0] == i + 1 && !v[1] && !v[2], "wide column zero and value");
    }
    const uint32_t edits[]{0, width / 2, width - 1};
    for (auto i : edits) {
        uint32_t value = i + 1;
        check(ecs_remove(w, e[0], ids[i]) == ECS_OK && !ecs_has(w, e[0], ids[i]) &&
                  ecs_add(w, e[0], ids[i], &value) == ECS_OK,
              "wide migration first/middle/last");
    }
    for (uint32_t i = 0; i < width; ++i) {
        auto *v = static_cast<const uint32_t *>(ecs_get_const(w, e[0], ids[i]));
        check(v && *v == i + 1, "wide migration contents");
    }
    const EcsComponent duplicate[]{31, 31}, descending[]{62, 31}, unknown[]{type_count};
    auto before = ecs_stats(w);
    check(ecs_spawn(w, {duplicate, 2}, &e[1]) == ECS_INVALID &&
              ecs_reserve(w, {descending, 2}, 1) == ECS_INVALID &&
              ecs_query_begin(w, {unknown, 1}, {}, &q) == ECS_INVALID &&
              ecs_query_begin(w, wide, {ids + 64, 1}, &q) == ECS_INVALID && same_stats(before, ecs_stats(w)),
          "invalid signatures atomic");
    auto *rest = static_cast<EcsEntity *>(malloc(size_t(population - 3) * sizeof(EcsEntity)));
    check(rest && ecs_spawn_many(w, {}, population - 3, rest) == ECS_OK, "populate sparse page boundary");
    const EcsComponent sparse_a = 4095, sparse_b = 4094;
    const EcsEntity boundary[]{e[0], rest[1023 - 3], rest[1024 - 3], rest[population - 4]};
    check(ecs_reserve_sparse(w, sparse_a, 4) == ECS_OK &&
              ecs_reserve_sparse_range(w, sparse_a, 0, population) == ECS_OK,
          "reserve all index pages when requested");
    before = ecs_stats(w);
    for (uint32_t i = 0; i < 4; ++i)
        check(ecs_add(w, boundary[i], sparse_a, &i) == ECS_OK, "sparse page insertion");
    check(ecs_stats(w).allocated_bytes == before.allocated_bytes, "reserved sparse insert no growth");
    uint32_t value = 99;
    before = ecs_stats(w);
    check(ecs_add(w, boundary[3], sparse_b, &value) == ECS_OK &&
              ecs_stats(w).allocated_bytes - before.allocated_bytes < 1024,
          "rare sparse storage avoids full pages");
    before=ecs_stats(w);
    check(ecs_reserve_sparse_range(w,sparse_b,boundary[3].index,1)==ECS_OK&&
          ecs_stats(w).allocated_bytes>before.allocated_bytes&&
          ecs_stats(w).allocated_bytes-before.allocated_bytes<1024&&
          *static_cast<const uint32_t *>(ecs_get_const(w,boundary[3],sparse_b))==value,
          "explicit promotion allocates only final partial page and preserves value");
    check(ecs_remove(w, boundary[1], sparse_a) == ECS_OK &&
              *static_cast<uint32_t *>(ecs_get(w, boundary[3], sparse_a)) == 3 &&
              !ecs_has(w, boundary[1], sparse_a),
          "cross-page sparse swap pop");
    // Broad archetype requirements must stay correct across sparse filtering,
    // both when the table and when a sparse pool drives iteration.
    check(ecs_query_begin(w, wide, {&sparse_a, 1}, &q) == ECS_OK, "wide excluded sparse");
    uint32_t seen = 0;
    while (ecs_query_next(&q, &b) == ECS_OK)
        for (uint32_t i = 0; i < b.count; ++i) {
            check(same(b.entities[i], e[1]) || same(b.entities[i], e[2]), "wide sparse exclusion row");
            ++seen;
        }
    check(seen == 2, "wide sparse exclusion population");
    EcsComponent mixed[width + 2]{};
    memcpy(mixed, ids, sizeof(ids));
    mixed[width] = sparse_a;
    const EcsComponent absent = 1;
    check(ecs_query_begin(w, {mixed, width + 1}, {&absent, 1}, &q) == ECS_OK &&
              ecs_query_next(&q, &b) == ECS_OK && b.count == 1 && same(b.entities[0], e[0]) &&
              ecs_query_next(&q, &b) == ECS_END,
          "wide required sparse, archetype exclusion");
    mixed[width] = sparse_b;
    mixed[width + 1] = sparse_a;
    check(ecs_add(w, e[0], sparse_b, &value) == ECS_OK &&
              ecs_query_begin(w, {mixed, width + 2}, {&absent, 1}, &q) == ECS_OK &&
              ecs_query_next(&q, &b) == ECS_OK && b.count == 1 && same(b.entities[0], e[0]) &&
              ecs_query_next(&q, &b) == ECS_END && ecs_remove(w, e[0], sparse_b) == ECS_OK,
          "wide multiple required sparse, archetype exclusion");
    const EcsComponent req[]{ids[width - 1], sparse_a};
    check(ecs_query_begin(w, {req, 2}, {&sparse_b, 1}, &q) == ECS_OK && ecs_query_next(&q, &b) == ECS_OK &&
              b.count == 1 && same(b.entities[0], e[0]) && ecs_query_next(&q, &b) == ECS_END,
          "high mixed query/exclusion");
    check(ecs_despawn(w, boundary[3]) == ECS_OK && !ecs_alive(w, boundary[3]),
          "despawn across active sparse pools");
    EcsEntity reused{};
    check(ecs_spawn(w, {}, &reused) == ECS_OK && reused.index == boundary[3].index &&
              !ecs_has(w, reused, sparse_a) && !ecs_has(w, reused, sparse_b),
          "high sparse membership cleared on reuse");
    check(ecs_add(w, reused, sparse_b, &value) == ECS_OK && ecs_despawn(w, reused) == ECS_OK,
          "reactivate empty sparse pool");
    check(ecs_reserve_sparse_range(w, sparse_a, population - 1, 2) == ECS_LIMIT,
          "out of bounds range rejected");
    free(rest);
    ecs_destroy(w);

    w = ecs_create({1000000, 2048, 1024});
    check(w, "rare sparse memory world");
    for (uint32_t i = 0; i < 2048; ++i)
        component(w, sizeof(uint32_t), alignof(uint32_t), ECS_SPARSE);
    before = ecs_stats(w);
    check(ecs_spawn(w, {}, &reused) == ECS_OK, "rare sparse entity");
    for (uint32_t i = 0; i < 256; ++i)
        check(ecs_add(w, reused, 2047 - i, &i) == ECS_OK, "rare sparse types");
    size_t added = ecs_stats(w).allocated_bytes - before.allocated_bytes;
    check(added < 4 * 1024 * 1024 && ecs_despawn(w, reused) == ECS_OK,
          "rare sparse memory bound and active pools despawn");
    check(ecs_spawn(w, {}, &reused) == ECS_OK, "rare sparse recycled entity");
    for (uint32_t i = 0; i < 2048; ++i)
        check(!ecs_has(w, reused, i), "all rare sparse membership cleared");
    printf("Wide ECS: %u registered sparse types, 256 populated pools, additional %zu tracked bytes\n", 2048u,
           added);
    ecs_destroy(w);
}

static void registry_growth() {
    auto *w = ecs_create({4, 1024, 4});
    check(w, "registry growth world");
    auto p = component(w, sizeof(int), alignof(int), ECS_ARCHETYPE);
    auto s = component(w, sizeof(int), alignof(int), ECS_SPARSE);
    EcsEntity e{};
    int value = 42;
    check(ecs_spawn(w, {&p, 1}, &e) == ECS_OK && ecs_set(w, e, p, &value) == ECS_OK &&
              ecs_add(w, e, s, &value) == ECS_OK,
          "registry growth existing rows");
    EcsQuery q{};
    EcsBatch b{};
    check(ecs_query_begin(w, {&p, 1}, {}, &q) == ECS_OK && ecs_query_next(&q, &b) == ECS_OK,
          "query before registry reallocation");
    for (uint32_t i = 2; i < 1023; ++i)
        component(w, 0, 1, ECS_ARCHETYPE);
    auto huge = component(w, SIZE_MAX / 2 + 1, 1, ECS_SPARSE);
    check(ecs_query_next(&q, &b) == ECS_STALE && *static_cast<int *>(ecs_get(w, e, p)) == value &&
              *static_cast<int *>(ecs_get(w, e, s)) == value,
          "growth preserves existing data and invalidates query");
    auto before = ecs_stats(w);
    check(ecs_reserve_sparse(w, huge, 2) == ECS_MEMORY && same_stats(before, ecs_stats(w)),
          "overflow sparse dense atomic");
    check(ecs_despawn(w, e) == ECS_OK, "growth preserves active sparse directory");
    ecs_destroy(w);
}

static uint32_t random_state = 0x12345678;
static uint32_t random_u32() {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}
struct Model {
    bool alive;
    EcsEntity entity;
    EcsMask mask;
    int values[6];
};
static void stress(bool wide) {
    constexpr uint32_t cap = 128, components = 6, rounds = 20000;
    const EcsComponent high[]{63, 64, 127, 1023, 2047, 4095};
    EcsComponent types[components]{};
    for (uint32_t i = 0; i < components; ++i)
        types[i] = wide ? high[i] : i;
    auto *w = ecs_create({cap, types[components - 1] + 1, 16});
    check(w, "stress world");
    for (uint32_t i = 0, j = 0; i <= types[components - 1]; ++i) {
        if (j < components && i == types[j]) {
            check(component(w, sizeof(int), alignof(int), j < 4 ? ECS_ARCHETYPE : ECS_SPARSE) == i,
                  "component order");
            ++j;
        } else
            component(w, 0, 1, ECS_ARCHETYPE);
    }
    Model model[cap]{};
    uint32_t alive = 0;
    for (uint32_t round = 0; round < rounds; ++round) {
        uint32_t id = random_u32() % cap, op = random_u32() % 5, c = random_u32() % components;
        auto &m = model[id];
        if (op == 0 && alive < cap) {
            EcsEntity e{};
            EcsMask mask = random_u32() & 15;
            EcsComponent ids[components];
            uint32_t n = 0;
            for (uint32_t k = 0; k < components; ++k)
                if (mask & ecs_bit(k))
                    ids[n++] = types[k];
            check(ecs_spawn(w, {ids, n}, &e) == ECS_OK && !model[e.index].alive, "random spawn");
            model[e.index] = {true, e, mask, {}};
            ++alive;
        } else if (m.alive) {
            int value = static_cast<int>(random_u32() & 65535);
            EcsMask bit = ecs_bit(c);
            if (op == 1) {
                EcsStatus status = ecs_add(w, m.entity, types[c], &value);
                check(status == ((m.mask & bit) ? ECS_EXISTS : ECS_OK), "random add");
                if (!(m.mask & bit)) {
                    m.mask |= bit;
                    m.values[c] = value;
                }
            } else if (op == 2) {
                EcsStatus status = ecs_remove(w, m.entity, types[c]);
                check(status == ((m.mask & bit) ? ECS_OK : ECS_NOT_FOUND), "random remove");
                m.mask &= ~bit;
            } else if (op == 3) {
                EcsStatus status = ecs_set(w, m.entity, types[c], &value);
                check(status == ((m.mask & bit) ? ECS_OK : ECS_NOT_FOUND), "random set");
                if (m.mask & bit)
                    m.values[c] = value;
            } else if (op == 4) {
                check(ecs_despawn(w, m.entity) == ECS_OK && !ecs_alive(w, m.entity), "random despawn");
                m.alive = false;
                --alive;
            }
        }
        check(ecs_stats(w).entities == alive, "random population");
        if (round % 13 == 0) {
            EcsMask required = random_u32() & 63, excluded = (random_u32() & 63) & ~required;
            EcsQuery q{};
            EcsComponent req[components], exc[components];
            uint32_t rn = 0, en = 0;
            for (uint32_t k = 0; k < components; ++k) {
                if (required & ecs_bit(k))
                    req[rn++] = types[k];
                if (excluded & ecs_bit(k))
                    exc[en++] = types[k];
            }
            EcsBatch b{};
            bool seen[cap]{};
            check(ecs_query_begin(w, {req, rn}, {exc, en}, &q) == ECS_OK, "random begin");
            EcsStatus status{};
            while ((status = ecs_query_next(&q, &b)) == ECS_OK) {
                for (uint32_t i = 0; i < b.count; ++i) {
                    const auto e = b.entities[i];
                    const auto &r = model[e.index];
                    check(!seen[e.index] && r.alive && same(r.entity, e) && (r.mask & required) == required &&
                              !(r.mask & excluded),
                          "random query correct and unique");
                    seen[e.index] = true;
                }
            }
            check(status == ECS_END, "random query end");
            for (uint32_t i = 0; i < cap; ++i) {
                const auto &r = model[i];
                check(seen[i] == (r.alive && (r.mask & required) == required && !(r.mask & excluded)),
                      "random query complete");
                if (!r.alive)
                    continue;
                check(ecs_alive(w, r.entity), "random alive");
                for (uint32_t j = 0; j < components; ++j) {
                    bool present = r.mask & ecs_bit(j);
                    const auto *v = static_cast<const int *>(ecs_get_const(w, r.entity, types[j]));
                    check(ecs_has(w, r.entity, types[j]) == present && (!!v) == present &&
                              (!v || *v == r.values[j]),
                          "random entity value");
                }
            }
        }
    }
    ecs_destroy(w);
}

struct Vec3 {
    float x, y, z;
};
static uint64_t now_ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return static_cast<uint64_t>(t.tv_sec) * 1000000000 + t.tv_nsec;
}
static uint64_t percentile(uint64_t *samples, uint32_t count, uint32_t percentile_value) {
    for (uint32_t i = 1; i < count; ++i) {
        uint64_t value = samples[i];
        uint32_t j = i;
        while (j && samples[j - 1] > value) {
            samples[j] = samples[j - 1];
            --j;
        }
        samples[j] = value;
    }
    return samples[(count * percentile_value + 99) / 100 - 1];
}
static void benchmark() {
    constexpr uint32_t count = 50000, sparse_count = count / 10, rounds = 31, warmup = 5;
    auto *w = ecs_create({count, 3, 3});
    check(w, "benchmark world");
    auto p = component(w, sizeof(Vec3), alignof(Vec3), ECS_ARCHETYPE);
    auto v = component(w, sizeof(Vec3), alignof(Vec3), ECS_ARCHETYPE);
    auto s = component(w, sizeof(Vec3), alignof(Vec3), ECS_SPARSE);
    EcsMask mask = ecs_bit(p) | ecs_bit(v);
    auto *entities = static_cast<EcsEntity *>(malloc(sizeof(EcsEntity) * count));
    check(entities && ecs_reserve(w, mask, count) == ECS_OK &&
              ecs_reserve_sparse(w, s, sparse_count) == ECS_OK,
          "benchmark reserve");
    check(ecs_spawn_many(w, mask, count, entities) == ECS_OK, "benchmark bulk spawn");
    Vec3 velocity{1, 2, 3};
    for (uint32_t i = 0; i < count; ++i) {
        check(ecs_set(w, entities[i], v, &velocity) == ECS_OK, "benchmark velocity");
        if (i % 10 == 0)
            check(ecs_add(w, entities[i], s, &velocity) == ECS_OK, "benchmark sparse marker");
    }
    uint64_t table_ns[rounds]{}, sparse_ns[rounds]{}, pool_ns[rounds]{};
    size_t allocated = ecs_stats(w).allocated_bytes;
    for (uint32_t round = 0; round < rounds + warmup; ++round) {
        ModelQuery q{};
        EcsBatch b{};
        uint32_t visited = 0;
        uint64_t start = now_ns();
        check(ecs_query_begin(w, mask, 0, &q) == ECS_OK, "benchmark table query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *positions = static_cast<Vec3 *>(ecs_batch_column(&b, p, nullptr));
            auto *velocities = static_cast<Vec3 *>(ecs_batch_column(&b, v, nullptr));
            for (uint32_t i = 0; i < b.count; ++i) {
                positions[i].x += velocities[i].x;
                positions[i].y += velocities[i].y;
                positions[i].z += velocities[i].z;
            }
            visited += b.count;
        }
        if (round >= warmup)
            table_ns[round - warmup] = now_ns() - start;
        check(visited == count, "benchmark table population");
        visited = 0;
        start = now_ns();
        check(ecs_query_begin(w, mask | ecs_bit(s), 0, &q) == ECS_OK, "benchmark sparse query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *position = static_cast<Vec3 *>(ecs_batch_column(&b, p, nullptr));
            position->x += 1;
            visited += b.count;
        }
        if (round >= warmup)
            sparse_ns[round - warmup] = now_ns() - start;
        check(visited == sparse_count, "benchmark sparse population");
        visited = 0;
        start = now_ns();
        check(ecs_query_begin(w, ecs_bit(s), 0, &q) == ECS_OK, "benchmark dense sparse query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *values = static_cast<Vec3 *>(ecs_batch_column(&b, s, nullptr));
            for (uint32_t i = 0; i < b.count; ++i)
                values[i].x += 1;
            visited += b.count;
        }
        if (round >= warmup)
            pool_ns[round - warmup] = now_ns() - start;
        check(visited == sparse_count, "benchmark dense sparse population");
    }
    check(ecs_stats(w).allocated_bytes == allocated, "query memory unchanged");
    check(static_cast<Vec3 *>(ecs_get(w, entities[0], p))->x == 2 * (rounds + warmup) &&
              static_cast<Vec3 *>(ecs_get(w, entities[1], p))->x == rounds + warmup &&
              static_cast<Vec3 *>(ecs_get(w, entities[0], s))->x == rounds + warmup + 1,
          "benchmark checksum");
    rusage usage{};
    check(getrusage(RUSAGE_SELF, &usage) == 0, "benchmark RSS");
    printf("ECS %u table rows: p50 %.3f ms, p95 %.3f ms; %u mixed sparse rows: p50 %.3f ms, p95 %.3f ms; "
           "%u contiguous sparse rows: p50 %.3f ms, p95 %.3f ms; allocated %zu bytes, peak RSS %ld KiB\n",
           count, percentile(table_ns, rounds, 50) / 1e6, percentile(table_ns, rounds, 95) / 1e6,
           sparse_count, percentile(sparse_ns, rounds, 50) / 1e6, percentile(sparse_ns, rounds, 95) / 1e6,
           sparse_count, percentile(pool_ns, rounds, 50) / 1e6, percentile(pool_ns, rounds, 95) / 1e6,
           allocated, usage.ru_maxrss);
    free(entities);
    ecs_destroy(w);
}

static void read_phase(){
    auto *w=ecs_create({8,4,8});
    EcsComponent dense{},sparse{};
    check(w&&ecs_register(w,{sizeof(uint32_t),alignof(uint32_t),ECS_ARCHETYPE},&dense)==ECS_OK&&
          ecs_register(w,{sizeof(uint32_t),alignof(uint32_t),ECS_SPARSE},&sparse)==ECS_OK,"read phase registry");
    const EcsComponent types[]{dense,sparse};
    EcsEntity ent{};
    const uint32_t first=42,second=73;
    check(ecs_spawn(w,{types,2},&ent)==ECS_OK&&ecs_set(w,ent,dense,&first)==ECS_OK&&
          ecs_set(w,ent,sparse,&first)==ECS_OK,"read phase entity");
    const auto before=ecs_stats(w).allocated_bytes;
    check(ecs_lock_structure(w)&&!ecs_lock_read(w),"ordinary barrier cannot be stolen");
    ecs_unlock_read(w);
    check(!ecs_lock_structure(w)&&ecs_set(w,ent,dense,&first)==ECS_OK,"ordinary barrier still supports existing writes");
    ecs_unlock_structure(w);
    check(ecs_lock_read(w)&&!ecs_lock_read(w)&&!ecs_lock_structure(w),"exclusive read lock");
    ecs_unlock_structure(w);
#ifdef VEINGINE_ECS_CHECK_ACCESS
    EcsAccessScope scope{};
    const EcsAccess declared{dense,EcsAccessMode::Write};
    check(!ecs_access_begin(&scope,w,&declared,1),"scheduler access scope cannot enter read phase");
#endif
    for(auto type:types){
        EcsQuery query{};EcsBatch batch{};size_t stride=0;
        check(!ecs_get(w,ent,type)&&ecs_set(w,ent,type,&second)!=ECS_OK&&
              ecs_query_begin(w,{&type,1},{},&query)==ECS_OK&&ecs_query_next(&query,&batch)==ECS_OK&&
              !ecs_batch_column(&batch,type,&stride)&&stride==0,"read phase rejects write acquisitions");
        auto *value=static_cast<const uint32_t *>(ecs_batch_column_const(&batch,type,&stride));
        check(value&&*value==first&&stride==sizeof(first)&&
              *static_cast<const uint32_t *>(ecs_get_const(w,ent,type))==first,"read phase preserves native data");
    }
    EcsEntity unexpected{};
    check(ecs_spawn(w,{types,2},&unexpected)!=ECS_OK&&ecs_despawn(w,ent)!=ECS_OK&&
          ecs_alive(w,ent)&&!ecs_lock_structure(w)&&ecs_stats(w).allocated_bytes==before,"read phase structural invariants");
    ecs_unlock_read(w);
    check(ecs_get(w,ent,dense)&&ecs_get(w,ent,sparse)&&ecs_set(w,ent,sparse,&second)==ECS_OK&&
          ecs_despawn(w,ent)==ECS_OK,"read phase releases normally");
    ecs_destroy(w);
}

static void sparse_read_view(){
    constexpr uint32_t count=2050;
    auto *w=ecs_create({count,8,8});check(w,"sparse view world");
    const auto dense=component(w,sizeof(uint32_t),alignof(uint32_t),ECS_ARCHETYPE);
    const auto sparse=component(w,sizeof(uint32_t),alignof(uint32_t),ECS_SPARSE);
    const auto tag=component(w,0,1,ECS_SPARSE);
    auto *entities=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));
    check(entities&&ecs_spawn_many(w,{},count,entities)==ECS_OK,"sparse view rows across pages");
    EcsSparseReadView view{};
    check(ecs_sparse_read_begin(w,sparse,&view)&&!view.count&&!ecs_sparse_read_at(view,entities[0]),"empty sparse borrow");
    const uint32_t value=41,changed=87;
    const uint32_t indices[]{0,1024,2049};
    for(auto i:indices)check(ecs_add(w,entities[i],sparse,&value)==ECS_OK,"real sparse members");
    const auto bytes=ecs_stats(w).allocated_bytes;
    check(ecs_sparse_read_begin(w,sparse,&view)&&view.count==3&&view.stride==sizeof(uint32_t)&&
          ecs_stats(w).allocated_bytes==bytes,"borrow index/payload without allocation");
    for(uint32_t i=0;i<count;++i){
        const auto *borrowed=ecs_sparse_read_at(view,entities[i]);
        check(borrowed==ecs_get_const(w,entities[i],sparse),"view parity with three widely spaced members");
    }
    check(!ecs_sparse_read_at(view,{UINT32_MAX,1})&&!ecs_sparse_read_at(view,{entities[0].index,0}),"invalid handles");
    check(ecs_set(w,entities[1024],sparse,&changed)==ECS_OK&&
          *static_cast<const uint32_t *>(ecs_sparse_read_at(view,entities[1024]))==changed,"same view observes live value");
    check(!ecs_sparse_read_begin(w,dense,&view)&&!view.count&&!ecs_sparse_read_at(view,entities[0]),"wrong storage clears view");
    check(!ecs_sparse_read_begin(w,UINT32_MAX,&view)&&!ecs_sparse_read_begin(w,sparse,nullptr),"invalid view input");
#ifdef VEINGINE_ECS_CHECK_ACCESS
    const EcsAccess missing[]{{dense,EcsAccessMode::Read}};
    EcsAccessScope scope{};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,missing,1),"checked sparse view scope");
    check(!ecs_sparse_read_begin(w,sparse,&view)&&!ecs_access_end(&scope),"undeclared sparse view read rejected");
    ecs_unlock_structure(w);
    const EcsAccess declared[]{{sparse,EcsAccessMode::Read}};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,declared,1),"declared sparse view read");
    check(ecs_sparse_read_begin(w,sparse,&view)&&ecs_sparse_read_at(view,entities[0])&&ecs_access_end(&scope),"declared read access");
    ecs_unlock_structure(w);
#endif
    const auto stale=entities[1024];EcsEntity reused{};
    check(ecs_despawn(w,stale)==ECS_OK&&ecs_spawn(w,{},&reused)==ECS_OK&&
          reused.index==stale.index&&reused.generation!=stale.generation&&
          ecs_add(w,reused,sparse,&changed)==ECS_OK&&ecs_sparse_read_begin(w,sparse,&view)&&
          !ecs_sparse_read_at(view,stale)&&*static_cast<const uint32_t *>(ecs_sparse_read_at(view,reused))==changed,
          "refreshed sparse view rejects recycled generation");
    check(ecs_add(w,entities[0],tag,nullptr)==ECS_OK&&ecs_sparse_read_begin(w,tag,&view)&&view.count==1&&
          !ecs_sparse_read_at(view,entities[0]),"zero-sized sparse tag has no payload");
    check(ecs_remove(w,entities[0],sparse)==ECS_OK&&ecs_remove(w,reused,sparse)==ECS_OK&&
          ecs_remove(w,entities[2049],sparse)==ECS_OK&&ecs_sparse_read_begin(w,sparse,&view)&&!view.count&&
          !ecs_sparse_read_at(view,entities[0]),"refreshed emptied sparse pool");
    free(entities);ecs_destroy(w);
}
int main(int argc, char **argv) {
    sparse_read_view();
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        benchmark();
        return 0;
    }
    check(argc == 1, "unexpected argument");
    read_phase();
    lifecycle();
    alternating_exclusion();
    interleaved_sparse_tables();
    initialized_padding();
    limits();
    wide_types();
    registry_growth();
    stress(false);
    stress(true);
    puts("Veingine ECS tests passed");
}
