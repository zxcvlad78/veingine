#pragma once
#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/native_plugin.h"

namespace veingine::ecsdb::detail {
struct QueryResult {vng_status status;const char *message;};
// Synchronous portable projection shared by language adapters. The owner
// supplies registry-sized component workspace and valid caller-owned output.
// Visitor must not let nonlocal exits bypass this function (use protected calls).
extern thread_local bool query_scope_active;
vng_status status_from_ecs(ecs::EcsStatus);
// Optional language-specific bounded row admission before any actual encode.
// The visitor's previously observed chunks are not rolled back.
struct QueryControl {uint32_t max_rows;bool (*prepare_rows)(void *,uint32_t,size_t,uint32_t);void *user;};
// Prepared projection holds borrowed immutable metadata, copied selected
// ordinal arrays, and ephemeral ECS column addresses only for the read phase.
// The query kernel computes/validates offsets, sizes and native strides.
struct QueryProjection {
    const schema::RegistryEntry *entry{};
    const uint32_t *fields{};
    uint32_t field_count{};
    size_t offset{},bytes{},stride{};
    const uint8_t *column{};
};
struct QueryRequest {
    const uint32_t *required;uint32_t required_count;
    const uint32_t *excluded;uint32_t excluded_count;
    uint32_t capacity;vng_entity *entities;void *wire;uint64_t wire_capacity;
};
QueryResult query_execute_projected(const Database *,uint64_t session,ecs::EcsComponent *workspace,
    const QueryRequest &,QueryProjection *,uint32_t projection_count,vng_query_visit_v2,void *,
    const QueryControl *control=nullptr);
QueryResult query_execute(const Database *,uint64_t session,ecs::EcsComponent *workspace,
    const vng_query_v2 &,vng_query_visit_v2,void *,const QueryControl *control=nullptr);
}
