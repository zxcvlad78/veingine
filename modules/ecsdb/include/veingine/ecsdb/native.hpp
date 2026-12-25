#pragma once
#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/native_api.h"

namespace veingine::ecsdb {
struct NativeSession;
// Owner-thread exclusive. Registry, ECS world and callback code/user state
// must outlive session. The table is copied; no dynamic loader or sandbox.
// Explicit granted capabilities must cover the module's required capabilities.
// Output unchanged on failure. Error buffer is optional and caller-owned.
vng_status native_session_open(const Database *,const vng_native_module_v1 &,
                               uint32_t granted_capabilities,void *user,NativeSession **out,
                               char *error=nullptr,size_t capacity=0);
vng_status native_session_tick(NativeSession *,uint64_t delta_ns);
vng_status native_session_close(NativeSession *);
// Stamp an existing valid native entity for use by this session's callbacks.
// No API calls or reentry from the host while callbacks are running.
vng_status native_session_entity(NativeSession *,ecs::EcsEntity,vng_entity *out);
const char *native_session_error(const NativeSession *);
} // namespace veingine::ecsdb
