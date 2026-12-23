#include "veingine/net/replication.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/schema/registry.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::net {
struct Binding {
    uint64_t id;
    ecs::EcsEntity entity;
};
struct Patch {
    void *target; // existing authorized component, borrowed until nonstructural publication
    size_t offset,size;
};
struct Replicator {
    ecs::EcsWorld *world;
    ecs::EcsComponent identity;
    ReplicationConfig cfg;
    schema::Registry *registry;
    Binding *bindings;
    Patch *patches;
    uint8_t *packet, *decoded;
    uint32_t fields, bound;
    uint64_t signature;
    ReplicaStats stats;
};
ecs::EcsStatus net_register_identity(ecs::EcsWorld *w, ecs::EcsComponent *id) {
    return ecs::ecs_register(w, {sizeof(NetworkIdentity), alignof(NetworkIdentity), ecs::ECS_ARCHETYPE}, id);
}
static bool account(size_t &n, size_t count, size_t item) {
    if (count > (SIZE_MAX - n) / item)
        return false;
    n += count * item;
    return true;
}
Replicator *replica_create(ecs::EcsWorld *w, ecs::EcsComponent identity, const schema::ComponentBinding *fields, uint32_t count,
                           ReplicationConfig cfg) {
    ecs::EcsComponentDesc identity_desc{};
    if (!w || !fields || !count || !cfg.max_entities || !cfg.max_patches || cfg.max_packet_bytes < 20 ||
        !cfg.max_decoded_bytes || !ecs::ecs_component_desc(w, identity, &identity_desc) ||
        identity_desc.size != sizeof(NetworkIdentity) ||
        identity_desc.alignment != alignof(NetworkIdentity) || identity_desc.storage != ecs::ECS_ARCHETYPE)
        return nullptr;
    auto *registry=schema::registry_bind(w,fields,count,SIZE_MAX);
    if(!registry)return nullptr;
    size_t alignment=sizeof(void *);
    for(uint32_t i=0;i<count;++i){
        const auto &entry=*schema::registry_entry(registry,i);const auto &desc=entry.binding.schema->storage;
        if(entry.binding.component==identity||!desc.size||!entry.wire_size||desc.size>cfg.max_decoded_bytes||entry.wire_size>cfg.max_packet_bytes){schema::registry_destroy(registry);return nullptr;}
        if(desc.alignment>alignment)alignment=desc.alignment;
    }
    size_t bytes=sizeof(Replicator);
    if(!account(bytes,1,schema::registry_allocated_bytes(registry))||!account(bytes,cfg.max_entities,sizeof(Binding))||
       !account(bytes,cfg.max_patches,sizeof(Patch))||!account(bytes,cfg.max_packet_bytes,1)||!account(bytes,cfg.max_decoded_bytes,1)){
        schema::registry_destroy(registry);return nullptr;
    }
    auto *r=static_cast<Replicator *>(calloc(1,sizeof(Replicator)));
    if(!r){schema::registry_destroy(registry);return nullptr;}
    r->world=w;r->identity=identity;r->cfg=cfg;r->fields=count;r->registry=registry;
    r->stats.allocated_bytes=bytes;r->signature=schema::registry_signature(registry);
    r->bindings=static_cast<Binding *>(malloc(size_t(cfg.max_entities)*sizeof(Binding)));
    r->patches=static_cast<Patch *>(malloc(size_t(cfg.max_patches)*sizeof(Patch)));
    r->packet=static_cast<uint8_t *>(malloc(cfg.max_packet_bytes));
    if(!r->bindings||!r->patches||!r->packet){replica_destroy(r);return nullptr;}
    void *p{};
    if (posix_memalign(&p, alignment, cfg.max_decoded_bytes) != 0) {
        replica_destroy(r);
        return nullptr;
    }
    r->decoded = static_cast<uint8_t *>(p);
    return r;
}
void replica_destroy(Replicator *r) {
    if (!r)
        return;
    schema::registry_destroy(r->registry);
    free(r->bindings);
    free(r->patches);
    free(r->packet);
    free(r->decoded);
    free(r);
}
ReplicaStats replica_stats(const Replicator *r) { return r ? r->stats : ReplicaStats{}; }
static void sort(Binding *a, uint32_t n) {
    bool sorted = true;
    for (uint32_t i = 1; i < n; ++i)
        if (a[i].id < a[i - 1].id) {
            sorted = false;
            break;
        }
    if (sorted)
        return;
    auto sift = [&](uint32_t root, uint32_t count) {
        while (root < count / 2) {
            uint32_t child = root * 2 + 1;
            if (child + 1 < count && a[child].id < a[child + 1].id)
                ++child;
            if (a[root].id >= a[child].id)
                break;
            Binding t = a[root];
            a[root] = a[child];
            a[child] = t;
            root = child;
        }
    };
    for (uint32_t i = n / 2; i; --i)
        sift(i - 1, n);
    for (uint32_t i = n; i > 1; --i) {
        Binding t = a[0];
        a[0] = a[i - 1];
        a[i - 1] = t;
        sift(0, i - 1);
    }
}
static ReplicaStatus collect(Replicator *r,ReplicaFilter filter={}) {
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(r->world, {&r->identity, 1}, {}, &q) != ecs::ECS_OK)
        return REPLICA_INVALID;
    uint32_t n = 0;
    ecs::EcsBatch b{};
    ecs::EcsStatus s{};
    while ((s = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride{};
        const auto *ids =
            static_cast<const NetworkIdentity *>(ecs::ecs_batch_column_const(&b, r->identity, &stride));
        if (!ids || stride != sizeof(NetworkIdentity))
            return REPLICA_INVALID;
        if (!filter.visible && b.count > r->cfg.max_entities - n)
            return REPLICA_LIMIT;
        for (uint32_t i = 0; i < b.count; ++i) {
            if (!ids[i].id)
                return REPLICA_INVALID;
            if(filter.visible&&!filter.visible(ids[i].id,b.entities[i],filter.user))continue;
            if(n==r->cfg.max_entities)return REPLICA_LIMIT;
            r->bindings[n++] = {ids[i].id, b.entities[i]};
        }
    }
    if (s != ecs::ECS_END)
        return REPLICA_INVALID;
    sort(r->bindings, n);
    for (uint32_t i = 1; i < n; ++i)
        if (r->bindings[i].id == r->bindings[i - 1].id)
            return REPLICA_INVALID;
    r->bound = n;
    return REPLICA_OK;
}
struct Writer {
    uint8_t *bytes;
    size_t remaining;
};
struct Reader {
    const uint8_t *bytes;
    size_t remaining;
};
static bool write(Writer &w, uint64_t value, unsigned n) {
    if (n > w.remaining)
        return false;
    for (unsigned i = 0; i < n; ++i)
        w.bytes[i] = uint8_t(value >> ((n - 1 - i) * 8));
    w.bytes += n;
    w.remaining -= n;
    return true;
}
static bool read(Reader &r, uint64_t &v, unsigned n) {
    if (n > r.remaining)
        return false;
    v = 0;
    for (unsigned i = 0; i < n; ++i)
        v = (v << 8) | r.bytes[i];
    r.bytes += n;
    r.remaining -= n;
    return true;
}
ReplicaStatus replica_encode(Replicator *r, uint64_t seq, void *packet, size_t capacity, size_t *written,ReplicaFilter filter) {
    if (written)
        *written = 0;
    if (!r || !seq || !packet || !written)
        return REPLICA_INVALID;
    const auto status = collect(r,filter);
    if (status != REPLICA_OK)
        return status;
    const size_t available = capacity < r->cfg.max_packet_bytes ? capacity : r->cfg.max_packet_bytes;
    Writer w{static_cast<uint8_t *>(packet), available};
    if (!write(w, seq, 8) || !write(w,r->signature,8) || !write(w, r->bound, 4))
        return REPLICA_LIMIT;
    uint32_t patches = 0;
    for (uint32_t i = 0; i < r->bound; ++i) {
        const auto b = r->bindings[i];
        if (!write(w, b.id, 8))
            return REPLICA_LIMIT;
        // Reserve the field-count word, then patch it after one pass over the schema.
        // This avoids repeating ECS membership lookups just to count present fields.
        uint8_t *count_word = w.bytes;
        if (!write(w, 0, 4))
            return REPLICA_LIMIT;
        uint32_t fields = 0;
        for (uint32_t k = 0; k < r->fields; ++k) {
            const auto &codec=*schema::registry_entry(r->registry,k);
            const auto &f = codec.binding;
            const auto *value = ecs::ecs_get_const(r->world, b.entity, f.component);
            if (!value)
                continue;
            if (patches == r->cfg.max_patches || !write(w, uint64_t(k)+1, 4) || codec.wire_size > w.remaining)
                return REPLICA_LIMIT;
            if (!schema::registry_wire_encode(codec,value,w.bytes,codec.wire_size))
                return REPLICA_INVALID;
            ++fields;
            ++patches;
            w.bytes += codec.wire_size;
            w.remaining -= codec.wire_size;
        }
        Writer count_writer{count_word, 4};
        if (!write(count_writer, fields, 4))
            return REPLICA_INVALID;

    }
    *written = available - w.remaining;
    r->stats.last_entities = r->bound;
    r->stats.last_patches = patches;
    return REPLICA_OK;
}
ReplicaStatus replica_apply(Replicator *r, const void *packet, size_t size) {
    if (!r || !packet || size > r->cfg.max_packet_bytes)
        return REPLICA_INVALID;
    Reader input{static_cast<const uint8_t *>(packet), size};
    uint64_t seq{}, signature{}, entities{};
    if (!read(input, seq, 8) || !seq || !read(input,signature,8) || signature!=r->signature || !read(input, entities, 4))
        return REPLICA_INVALID;
    if (seq <= r->stats.last_sequence)
        return REPLICA_STALE;
    if (entities > r->cfg.max_entities)
        return REPLICA_LIMIT;
    auto status = collect(r);
    if (status != REPLICA_OK)
        return status;
    uint64_t previous = 0;
    uint32_t lookup = 0, n = 0;
    size_t used = 0;
    for (uint32_t i = 0; i < entities; ++i) {
        uint64_t id{}, fields{};
        if (!read(input, id, 8) || id <= previous || !read(input, fields, 4) || fields > r->fields)
            return REPLICA_INVALID;
        previous = id;
        while (lookup < r->bound && r->bindings[lookup].id < id)
            ++lookup;
        if (lookup == r->bound || r->bindings[lookup].id != id)
            return REPLICA_UNKNOWN;
        const auto entity = r->bindings[lookup].entity;
        if (fields > r->cfg.max_patches - n)
            return REPLICA_LIMIT;
        uint64_t last_wire = 0;

        for (uint32_t j = 0; j < fields; ++j) {
            uint64_t wire{};
            if (!read(input, wire, 4) || wire <= last_wire)
                return REPLICA_INVALID;
            last_wire = wire;
            if(wire>r->fields)return REPLICA_UNKNOWN;
            const auto &c=*schema::registry_entry(r->registry,uint32_t(wire-1));
            const auto &desc=c.binding.schema->storage;
            const auto &f=c.binding;
            if (!ecs::ecs_has(r->world, entity, f.component))
                return REPLICA_UNKNOWN;
            if (c.wire_size > input.remaining)
                return REPLICA_INVALID;
            if (used > SIZE_MAX - (desc.alignment - 1))
                return REPLICA_LIMIT;
            size_t offset = (used + desc.alignment - 1) & ~(desc.alignment - 1);
            if (offset > r->cfg.max_decoded_bytes || desc.size > r->cfg.max_decoded_bytes - offset)
                return REPLICA_LIMIT;
            auto *current=ecs::ecs_get(r->world,entity,f.component);
            if(!current)return REPLICA_INVALID; // write authority must be checked before any publication
            memcpy(r->decoded + offset, current, desc.size);
            if (!schema::registry_wire_decode(c,input.bytes,c.wire_size,r->decoded+offset)||
                !schema::schema_value_valid(*f.schema,r->decoded+offset))
                return REPLICA_INVALID;
            r->patches[n++] = {current,offset,desc.size};
            used = offset + desc.size;
            input.bytes += c.wire_size;
            input.remaining -= c.wire_size;
        }
    }
    if (input.remaining)
        return REPLICA_INVALID;
    // All mutable column targets were resolved (and their checked Write
    // permissions verified) before the first publication. Pure native codecs
    // cannot perform structural changes or invalidate those borrowed targets.
    // No fallible work or second component lookup remains after validation.
    for(uint32_t i=0;i<n;++i){
        const auto &p=r->patches[i];
        memcpy(p.target,r->decoded+p.offset,p.size);
    }
    r->stats.last_sequence = seq;
    r->stats.last_entities = uint32_t(entities);
    r->stats.last_patches = n;
    return REPLICA_OK;
}
ReplicaStatus replica_encode_view(Replicator *r, uint64_t sequence, const void **packet, size_t *written,ReplicaFilter filter) {
    if (packet)
        *packet = nullptr;
    if (written)
        *written = 0;
    if (!r || !packet || !written)
        return REPLICA_INVALID;
    auto status = replica_encode(r, sequence, r->packet, r->cfg.max_packet_bytes, written,filter);
    if (status == REPLICA_OK)
        *packet = r->packet;
    return status;
}
} // namespace veingine::net
