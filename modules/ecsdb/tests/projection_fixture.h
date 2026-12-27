#ifndef VEINGINE_QUERY_PROJECTION_FIXTURE_H
#define VEINGINE_QUERY_PROJECTION_FIXTURE_H
#include "veingine/ecsdb/native_api.h"
#ifdef __cplusplus
extern "C" {
#endif
enum ProjectionMode {
    PROJECT_SELECTED, PROJECT_FULL, PROJECT_IDENTITIES, PROJECT_BAD,
    PROJECT_STOP, PROJECT_FAIL, PROJECT_COPY_INPUTS, PROJECT_SELECTED_INVALID,
    PROJECT_FULL_INVALID, PROJECT_BENCH_SELECTED, PROJECT_BENCH_FULL, PROJECT_NO_GRANT, PROJECT_PREFIX
};
typedef struct ProjectionExpected {
    uint32_t generation,value,mark,enabled,seen;
} ProjectionExpected;
typedef struct ProjectionProbe {
    uint32_t mode,capacity,entity_limit,expected_count,visited,batches,guards;
    uint32_t attached,detached,created,destroyed,mark,rich,tag,blocked;
    uint32_t exact,value,label,flag,signed64;
    uint64_t sum,session;
    ProjectionExpected *expected;
    const vng_ecsdb_api_v1 *api;
} ProjectionProbe;
vng_native_module_v1 projection_fixture_module(void);
#ifdef __cplusplus
}
#endif
#endif
