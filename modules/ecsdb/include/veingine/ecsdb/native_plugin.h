#ifndef VEINGINE_ECSDB_NATIVE_PLUGIN_H
#define VEINGINE_ECSDB_NATIVE_PLUGIN_H
#include "veingine/ecsdb/native_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Explicitly trusted, same-process shared library ABI. Loading may execute
 * OS library initialization before its entry can be validated. No sandbox. */
#define VNG_NATIVE_PLUGIN_ABI_V1 1u
#define VNG_NATIVE_PLUGIN_ENTRY_V1 "veingine_native_plugin_v1"
#if defined(_WIN32)
#define VNG_NATIVE_PLUGIN_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define VNG_NATIVE_PLUGIN_EXPORT __attribute__((visibility("default")))
#else
#define VNG_NATIVE_PLUGIN_EXPORT
#endif

/* The entry returns a borrowed immutable descriptor. The host checks both
 * versions, sizes, capabilities and callbacks before calling create.
 * Configuration is caller-owned for the duration of create only. On success
 * create transfers one plugin state to the host (NULL is allowed). On failure
 * create cleans up its own partial state and does not transfer ownership.
 * Destroy runs exactly once after successful create, after detach if attach
 * succeeded. No ECSDB API use during create/destroy, no asynchronous calls,
 * no exceptions across the ABI; all plugin threads must stop before destroy.
 * The library remains loaded throughout these operations. */
typedef struct vng_native_plugin_v1 {
    uint32_t version, size;
    vng_native_module_v1 module;
    vng_status (*create)(const void *configuration,uint64_t size,void **state);
    void (*destroy)(void *state);
} vng_native_plugin_v1;

typedef const vng_native_plugin_v1 *(*vng_native_plugin_query_v1)(void);
/* Export exactly this C-linkage function with VNG_NATIVE_PLUGIN_EXPORT in
 * the shared library implementation. Query must have no side effects. */

#ifdef __cplusplus
}
#endif
#endif
