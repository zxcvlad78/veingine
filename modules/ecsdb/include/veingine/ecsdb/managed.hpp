#pragma once
#include "veingine/ecsdb/native.hpp"

namespace veingine::ecsdb {
// Optional framework-dependent .NET host; build with VEINGINE_DOTNET_HOST_INCLUDE.
// All paths explicitly trusted, absolute regular files. On Windows UTF-8;
// POSIX filesystem bytes. Type is the assembly-qualified managed type;
// method is a public static UnmanagedCallersOnly (Cdecl) entry taking
// (vng_native_plugin_v1 *descriptor, uint32_t capacity) and returning vng_status.
// It fills the existing native plugin descriptor, not a second schema/API.
struct ManagedPlugin {
    const char *hostfxr_path;
    const char *runtime_config_path;
    const char *assembly_path;
    const char *type;
    const char *method;
};
// CLR and loaded managed assemblies have process lifetime; closing the session
// destroys its managed state, not the CLR, and does not promise assembly reload.
// No untrusted code, automatic plugin loading, network-provided paths or sandbox.
vng_status native_session_open_managed(const Database *,const ManagedPlugin &,
    uint32_t granted,const void *configuration,size_t bytes,NativeSession **out,
    char *error=nullptr,size_t capacity=0);
}
