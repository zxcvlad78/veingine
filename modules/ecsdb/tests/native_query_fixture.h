#ifndef VEINGINE_NATIVE_QUERY_FIXTURE_H
#define VEINGINE_NATIVE_QUERY_FIXTURE_H
#include "veingine/ecsdb/native_api.h"
#ifdef __cplusplus
extern "C" {
#endif
enum QueryMode { QUERY_PROJECT=0, QUERY_UNBATCHED=1, QUERY_TAG=2, QUERY_ALL=3, QUERY_SPARSE=4,
    QUERY_BAD_ARGUMENTS=5, QUERY_VISITOR_STOP=6, QUERY_VISITOR_FAIL=7, QUERY_ENCODE_FAIL=8, QUERY_MIXED_SPARSE=9 };
typedef struct QueryExpected {
    uint32_t generation,value,selected,seen;
} QueryExpected;
typedef struct QueryProbe {
    uint32_t mode,expected_count,visited,batches,capacity,entity_limit;
    uint32_t attached,ticks,detached,created,destroyed,guard_checks;
    uint64_t sum,session;
    QueryExpected *expected;
    vng_entity saved,foreign;
    const vng_ecsdb_api_v1 *api;
    uint32_t score,tag,mark,blocked,hidden;
    uint32_t profile;
} QueryProbe;
vng_native_module_v1 query_fixture_module(void);
#ifdef __cplusplus
}
#endif
#endif
