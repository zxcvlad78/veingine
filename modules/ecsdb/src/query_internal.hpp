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
QueryResult query_execute(const Database *,uint64_t session,ecs::EcsComponent *workspace,
    const vng_query_v2 &,vng_query_visit_v2,void *,const QueryControl *control=nullptr);
}
