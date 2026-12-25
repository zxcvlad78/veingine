#ifndef VEINGINE_NATIVE_COUNTER_H
#define VEINGINE_NATIVE_COUNTER_H
#include "veingine/ecsdb/native_api.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct counter_script {
    vng_entity entity;
    uint32_t component;
} counter_script;
vng_native_module_v1 counter_module(void);
#ifdef __cplusplus
}
#endif
#endif
