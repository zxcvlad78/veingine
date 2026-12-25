#ifndef VEINGINE_NATIVE_FIXTURE_H
#define VEINGINE_NATIVE_FIXTURE_H
#include "veingine/ecsdb/native_api.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NativeFixture {
    uint32_t attached, ticks, detached, component;
    uint64_t wire_size;
    vng_entity own, foreign;
    uint32_t observed;
    uint32_t fail_attach, fail_tick;
    vng_status outside_status;
    const vng_ecsdb_api_v1 *api;
} NativeFixture;
vng_native_module_v1 native_fixture_module(void);
#ifdef __cplusplus
}
#endif
#endif
