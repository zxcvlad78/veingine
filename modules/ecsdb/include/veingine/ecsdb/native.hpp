#pragma once
#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/native_api.h"

namespace veingine::ecsdb {
struct NativeSession;
// Owner-thread exclusive. Registry, ECS world and callback code/user state
// must outlive session, as must its creating thread. Close the session on
// that thread while it is alive; caller synchronizes lifetime. The table is
// copied; native code is not sandboxed.
// Explicit granted capabilities must cover the module's required capabilities.
// Output unchanged on failure. Error buffer is optional and caller-owned.
vng_status native_session_open(const Database *,const vng_native_module_v1 &,
                               uint32_t granted_capabilities,void *user,NativeSession **out,
                               char *error=nullptr,size_t capacity=0);
// Load a caller-selected trusted shared library by absolute path (UTF-8
// on Windows, native filesystem bytes on POSIX).
// This executes native code, including OS initialization; never use a network
// packet, untrusted mod or auto-discovered path. Configuration is borrowed by
// create only. On success the same NativeSession owns the library and state.
// Close consumes a valid owner-thread idle session even if cleanup reports an
// error. Output unchanged on open failure. See native_plugin.h for the ABI.
vng_status native_session_open_library(const Database *,const char *absolute_path,
                                       uint32_t granted_capabilities,const void *configuration,
                                       size_t configuration_bytes,NativeSession **out,
                                       char *error=nullptr,size_t capacity=0);
vng_status native_session_tick(NativeSession *,uint64_t delta_ns);
vng_status native_session_close(NativeSession *);
// Stamp an existing valid native entity for use by this session's callbacks.
// No API calls or reentry from the host while callbacks are running.
vng_status native_session_entity(NativeSession *,ecs::EcsEntity,vng_entity *out);
const char *native_session_error(const NativeSession *);
} // namespace veingine::ecsdb
