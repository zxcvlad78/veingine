#ifndef VEINGINE_ECSDB_NATIVE_API_H
#define VEINGINE_ECSDB_NATIVE_API_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Same-process trusted native code, not a sandbox or wire protocol.
 * All strings and output buffers are caller-owned, valid for that call.
 * Fixed-width ABI values; pointer layout follows the host architecture. */
#define VNG_ECSDB_ABI_V1 1u
typedef uint32_t vng_status;
enum {
    VNG_OK=0, VNG_INVALID=1, VNG_LIMIT=2, VNG_MEMORY=3,
    VNG_NOT_FOUND=4, VNG_STALE=5, VNG_DENIED=6,
    VNG_BAD_STATE=7, VNG_BACKEND_ERROR=8, VNG_FAULTED=9
};
enum {
    VNG_ECSDB_READ=1u, VNG_ECSDB_COMPOSE=2u,
    VNG_ECSDB_WRITE=4u, VNG_ECSDB_DESPAWN=8u,
    VNG_ECSDB_CAPS_V1=VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE|VNG_ECSDB_DESPAWN
};
typedef struct vng_entity {
    uint64_t session;
    uint32_t index, generation;
} vng_entity;

typedef struct vng_ecsdb_api_v1 {
    uint32_t version, size, capabilities;
    void *context;
    /* Stable registry index and portable schema wire size, not ECS ID. */
    vng_status (*component_find)(void *,const char *key,uint32_t *index,uint64_t *wire_bytes);
    vng_status (*draft_reset)(void *);
    vng_status (*draft_add)(void *,const char *component);
    vng_status (*draft_property)(void *,const char *component,const char *field,const char *value);
    /* World mutations are admitted only during tick, never attach/detach. */
    vng_status (*draft_spawn)(void *,vng_entity *out);
    vng_status (*entity_read)(void *,vng_entity,uint32_t component,void *wire,uint64_t size);
    vng_status (*entity_property)(void *,vng_entity,uint32_t component,const char *field,const char *value);
    vng_status (*entity_despawn)(void *,vng_entity);
    /* Bounded NUL-terminated last error; does not consume/change it. */
    vng_status (*last_error)(void *,char *out,uint64_t capacity);
} vng_ecsdb_api_v1;

/* Host copies this table; user state and the code itself remain caller-owned.
 * No exceptions, asynchronous callback retention or API use outside callbacks.
 * Attach and detach may inspect or author drafts, but cannot mutate the world.
 * Failed tick faults the module; individual successful operations already
 * committed in that tick remain committed, no hidden global rollback.
 * Failed attach must clean up caller-owned partial resources itself. */
typedef struct vng_native_module_v1 {
    uint32_t version, size, required_capabilities;
    vng_status (*attach)(void *user,const vng_ecsdb_api_v1 *);
    vng_status (*tick)(void *user,const vng_ecsdb_api_v1 *,uint64_t delta_ns);
    void (*detach)(void *user,const vng_ecsdb_api_v1 *);
} vng_native_module_v1;

#ifdef __cplusplus
}
#endif
#endif
