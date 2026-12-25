#include "native_fixture.h"
#include <string.h>

/* This file is compiled as real C11, not C++. The component's authoritative
 * definition lives in the C++ schema; the test knows its one u32 wire field. */
static vng_status attached(void *user,const vng_ecsdb_api_v1 *api){
    NativeFixture *f=(NativeFixture *)user;
    if(api->version!=VNG_ECSDB_ABI_V1||api->size!=sizeof(*api))return VNG_INVALID;
    f->attached++;f->api=api;
    if(api->component_find(api->context,"score",&f->component,&f->wire_size)!=VNG_OK||f->wire_size!=4)return VNG_INVALID;
    if(api->draft_reset(api->context)!=VNG_OK||api->draft_add(api->context,"score")!=VNG_OK||
       api->draft_property(api->context,"score","value","5")!=VNG_OK)return VNG_INVALID;
    /* Attach may prepare a draft but never publish a world mutation. */
    vng_entity untouched={123,456,789};
    if(api->draft_spawn(api->context,&untouched)!=VNG_BAD_STATE||untouched.session!=123)return VNG_INVALID;
    return f->fail_attach?VNG_BACKEND_ERROR:VNG_OK;
}
static vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t delta_ns){
    NativeFixture *f=(NativeFixture *)user;
    if(delta_ns==0)return VNG_INVALID;
    f->ticks++;
    if(f->fail_tick)return VNG_BACKEND_ERROR;
    if(f->ticks==1){
        if(api->draft_spawn(api->context,&f->own)!=VNG_OK)return VNG_INVALID;
    }
    if(f->foreign.session){
        uint8_t bytes[4]={9,9,9,9};
        if(api->entity_read(api->context,f->foreign,f->component,bytes,sizeof(bytes))!=VNG_STALE||bytes[0]!=9)return VNG_INVALID;
    }
    if(api->entity_property(api->context,f->own,f->component,"value","999")!=VNG_INVALID)return VNG_INVALID;
    char tiny[2]={0};
    if(api->last_error(api->context,tiny,sizeof(tiny))!=VNG_LIMIT||tiny[1]!=0)return VNG_INVALID;
    char diagnostic[128]={0};
    if(api->last_error(api->context,diagnostic,sizeof(diagnostic))!=VNG_OK||
       !strstr(diagnostic,"component invariant failed")||!strstr(diagnostic,"score"))return VNG_INVALID;
    uint8_t bytes[4]={0};
    if(api->entity_read(api->context,f->own,f->component,bytes,3)!=VNG_INVALID)return VNG_INVALID;
    if(api->entity_read(api->context,f->own,f->component,bytes,sizeof(bytes))!=VNG_OK)return VNG_INVALID;
    f->observed=(uint32_t)bytes[0]|((uint32_t)bytes[1]<<8)|((uint32_t)bytes[2]<<16)|((uint32_t)bytes[3]<<24);
    if(f->observed!=(f->ticks==1?5u:7u))return VNG_INVALID;
    if(api->entity_property(api->context,f->own,f->component,"value","7")!=VNG_OK)return VNG_INVALID;
    if(f->ticks==2){
        if(api->entity_despawn(api->context,f->own)!=VNG_OK||
           api->entity_read(api->context,f->own,f->component,bytes,sizeof(bytes))!=VNG_STALE)return VNG_INVALID;
    }
    return VNG_OK;
}
static void detached(void *user,const vng_ecsdb_api_v1 *api){
    NativeFixture *f=(NativeFixture *)user;f->detached++;
    f->outside_status=api->entity_despawn(api->context,f->own);
}
vng_native_module_v1 native_fixture_module(void){
    const vng_native_module_v1 m={VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),
        VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE|VNG_ECSDB_DESPAWN,attached,tick,detached};
    return m;
}
