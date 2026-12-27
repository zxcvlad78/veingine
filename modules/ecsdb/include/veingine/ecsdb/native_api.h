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
#define VNG_ECSDB_ABI_V2 2u
#define VNG_ECSDB_ABI_V3 3u
typedef uint32_t vng_status;
enum {
    VNG_OK=0, VNG_INVALID=1, VNG_LIMIT=2, VNG_MEMORY=3,
    VNG_NOT_FOUND=4, VNG_STALE=5, VNG_DENIED=6,
    VNG_BAD_STATE=7, VNG_BACKEND_ERROR=8, VNG_FAULTED=9, VNG_QUERY_STOP=10
};
enum {
    VNG_ECSDB_READ=1u, VNG_ECSDB_COMPOSE=2u,
    VNG_ECSDB_WRITE=4u, VNG_ECSDB_DESPAWN=8u,
    VNG_ECSDB_CAPS_V1=VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE|VNG_ECSDB_DESPAWN,
    VNG_ECSDB_QUERY=16u, VNG_ECSDB_CAPS_V2=VNG_ECSDB_CAPS_V1|VNG_ECSDB_QUERY,
    VNG_ECSDB_PROJECT=32u, VNG_ECSDB_CAPS_V3=VNG_ECSDB_CAPS_V2|VNG_ECSDB_PROJECT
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

/* V2 is an explicit opt-in via module.version. The module descriptor and
 * callback signatures are unchanged; V1 receives exactly the old V1 table.
 * V2 receives the base subobject of the extended table, with version=2 and
 * size=sizeof(vng_ecsdb_api_v2). Check both before using the extension. */
#define VNG_ECSDB_NO_PROJECTION UINT32_MAX

/* Registry indices, not raw ECS type IDs. Unsorted filters are accepted;
 * duplicates, required/excluded overlap and unknown indices are rejected.
 * Projection, if requested, must belong to required. Tags produce zero bytes.
 * Caller owns valid, aligned, non-overlapping exclusive buffers, capacity in
 * rows and wire_capacity in bytes. Inputs and buffers must remain live until
 * query returns; callbacks must not change the supplied scratch lifetime.
 * NULL/0 wire storage for no projection or a zero-byte projection.
 * A batch has at most capacity rows; full chunks may span native ECS
 * storage batches and the final remainder may be smaller.
 * No arbitrary native layout, field padding or world pointer escapes. */
typedef struct vng_query_v2 {
    const uint32_t *required;
    uint32_t required_count;
    const uint32_t *excluded;
    uint32_t excluded_count;
    uint32_t projection, capacity;
    vng_entity *entities;
    void *wire;
    uint64_t wire_capacity;
} vng_query_v2;

/* Called synchronously in an exclusive read phase. Buffers are overwritten
 * by subsequent batches. Copy session-qualified handles to use later; normal
 * stale checks still apply. Read/metadata/error are permitted; draft/world
 * changes, nested queries and host session reentry on this thread are denied
 * until return. The underlying world must remain exclusive to its owner;
 * arbitrary trusted native code is not sandboxed. The structure barrier
 * additionally rejects direct structural ECS changes while traversing.
 * VNG_OK continues, VNG_QUERY_STOP ends successfully early (returned to
 * caller). Any other status aborts with VNG_BACKEND_ERROR. A failed encode
 * never delivers that batch; prior observed batches are not rolled back.
 * No callback retention, exceptions across FFI, host reentry or parallel use. */
typedef vng_status (*vng_query_visit_v2)(void *user,const vng_entity *entities,
    const void *wire,uint32_t count,uint64_t row_bytes);
typedef struct vng_ecsdb_api_v2 {
    vng_ecsdb_api_v1 base;
    /* Requires READ and QUERY. Filters are copied into session scratch. */
    vng_status (*query)(void *,const vng_query_v2 *,vng_query_visit_v2,void *user);
} vng_ecsdb_api_v2;
static inline const vng_ecsdb_api_v2 *vng_ecsdb_api_as_v2(const vng_ecsdb_api_v1 *api){
    return api&&api->version==VNG_ECSDB_ABI_V2&&api->size==sizeof(vng_ecsdb_api_v2)?
        (const vng_ecsdb_api_v2 *)(const void *)api:0;
}


/* V3 preserves the complete V2 prefix and descriptor ABI, with version/size
 * identifying the actual table. The V2 entry remains callable on that prefix.
 * Projections must be in strictly increasing registry component order and
 * each component must be required. Fields are strictly increasing reflected
 * property ordinals, discovered by field_find. NULL/0 means the entire
 * component (including a zero-byte tag); nonzero means selected fields only.
 * A row concatenates the canonical bytes of each projection, without padding.
 * NULL/0 projections means identities only. Same callback/borrow/output
 * semantics as V2, no extra native pointers or retained input arrays.
 * Filters and selected field ordinals are copied into host-owned scratch.
 * No per-row allocation. New projection access requires READ|QUERY|PROJECT.
 * This is a trusted host capability grant, not component-level ACLs. */
typedef struct vng_query_projection_v3 {
    uint32_t component;
    const uint32_t *fields;
    uint32_t field_count;
} vng_query_projection_v3;
typedef struct vng_query_v3 {
    const uint32_t *required;
    uint32_t required_count;
    const uint32_t *excluded;
    uint32_t excluded_count;
    const vng_query_projection_v3 *projections;
    uint32_t projection_count,capacity;
    vng_entity *entities;
    void *wire;
    uint64_t wire_capacity;
} vng_query_v3;
typedef struct vng_ecsdb_api_v3 {
    vng_ecsdb_api_v2 base;
    /* READ; stable field ordinal and canonical field size, not native offset. */
    vng_status (*field_find)(void *,uint32_t component,const char *key,uint32_t *field,uint64_t *wire_bytes);
    vng_status (*query_projected)(void *,const vng_query_v3 *,vng_query_visit_v2,void *user);
} vng_ecsdb_api_v3;
static inline const vng_ecsdb_api_v3 *vng_ecsdb_api_as_v3(const vng_ecsdb_api_v1 *api){
    return api&&api->version==VNG_ECSDB_ABI_V3&&api->size==sizeof(vng_ecsdb_api_v3)?
        (const vng_ecsdb_api_v3 *)(const void *)api:0;
}

/* Host copies this descriptor; choose ABI_V1, ABI_V2 or ABI_V3 in version,
 * size is always sizeof(vng_native_module_v1). User state and code are caller-owned.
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
