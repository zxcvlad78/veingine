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
static bool encode(const void *p, uint8_t *wire, size_t n) {
    if (n != 4)
        return false;
    const uint32_t v = htonl(*static_cast<const uint32_t *>(p));
    memcpy(wire, &v, 4);
    return true;
}
static bool decode(const uint8_t *wire, size_t n, void *p) {
    if (n != 4)
        return false;
    uint32_t v{};
    memcpy(&v, wire, 4);
    v = ntohl(v);
    if (v > 1000)
        return false;
    *static_cast<uint32_t *>(p) = v;
    return true;
}
static EcsEntity spawn(EcsWorld *w, EcsComponent id, EcsComponent value, uint64_t network, uint32_t v) {
    EcsEntity e{};
    NetworkIdentity identity{network};
    check(ecs_spawn(w, {&id, 1}, &e) == ECS_OK && ecs_set(w, e, id, &identity) == ECS_OK &&
              ecs_add(w, e, value, &v) == ECS_OK,
          "spawn");
    return e;
}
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
    const Field fields[]{{7, a, 4, encode, decode}, {9, b, 4, encode, decode}};
    auto *r = replica_create(w, id, fields, 2, {8, 3, 256, 256});
    auto *limited = replica_create(w, id, fields, 2, {8, 2, 256, 256});
    check(r && limited, "mixed replicators");
    uint8_t bytes[256]{};
    size_t written{};
    check(replica_encode(r, 1, bytes, sizeof(bytes), &written) == REPLICA_OK &&
          written == 60 && replica_stats(r).last_patches == 3, "one-pass mixed field counts");
    // Sequence/count header 12, entity ID/count 12, then two 8-byte fields.
    check(bytes[23] == 2 && bytes[51] == 1, "wire count words");
    uint32_t zero = 0;
    check(ecs_set(w, first, a, &zero) == ECS_OK && ecs_set(w, first, b, &zero) == ECS_OK &&
          replica_apply(r, bytes, written) == REPLICA_OK &&
          *static_cast<uint32_t *>(ecs_get(w, first, a)) == 1 &&
          *static_cast<uint32_t *>(ecs_get(w, first, b)) == 3, "mixed field decode");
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

int main() {
    mixed_fields_test();
    auto *server_world = ecs_create({8, 8, 8}), *client_world = ecs_create({8, 8, 8});
    EcsComponent si{}, ci{}, sv{}, cv{}, dummy{};
    check(server_world && client_world && net_register_identity(server_world, &si) == ECS_OK &&
              ecs_register(client_world, {0, 1, ECS_ARCHETYPE}, &dummy) == ECS_OK &&
              net_register_identity(client_world, &ci) == ECS_OK &&
              ecs_register(server_world, {4, 4, ECS_SPARSE}, &sv) == ECS_OK &&
              ecs_register(client_world, {4, 4, ECS_ARCHETYPE}, &cv) == ECS_OK,
          "schema");
    auto se = spawn(server_world, si, sv, 100, 42);
    spawn(server_world, si, sv, 200, 99);
    auto ce2 = spawn(client_world, ci, cv, 200, 0);
    auto ce = spawn(client_world, ci, cv, 100, 0);
    check(se.index != ce.index && sv != cv, "different local entity/component IDs");
    const Field sf{7, sv, 4, encode, decode}, cf{7, cv, 4, encode, decode};
    auto *s = replica_create(server_world, si, &sf, 1, {8, 8, 256, 256});
    auto *c = replica_create(client_world, ci, &cf, 1, {8, 8, 256, 256});
    check(s && c, "replicators");
    uint8_t packet[256]{};
    size_t written{};
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK && written > 0, "encode");
    packet[written - 1] = 255; // still-valid different value; force malformed/truncation instead
    check(replica_apply(c, packet, written - 1) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "truncation atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK, "regenerate");
    packet[written - 4] = 255; // decoder rejects out-of-range final value after first patch staged
    check(replica_apply(c, packet, written) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "decoder error atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_OK &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 42 &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce2, cv)) == 99 &&
              replica_apply(c, packet, written) == REPLICA_STALE,
          "snapshot plus stale replay");
    check(ecs_despawn(client_world, ce2) == ECS_OK &&
              replica_encode(s, 2, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_UNKNOWN && replica_stats(c).last_sequence == 1,
          "unknown entity");
    replica_destroy(s);
    replica_destroy(c);
    ecs_destroy(server_world);
    ecs_destroy(client_world);
    puts("ECS snapshot codecs and atomic validation passed");
}
