#include "counter.h"
#include <stdio.h>
#include <inttypes.h>

static vng_status attach(void *user,const vng_ecsdb_api_v1 *api){
    counter_script *s=(counter_script *)user;
    uint64_t size=0;
    if(api->component_find(api->context,"counter",&s->component,&size)!=VNG_OK||size!=4)return VNG_INVALID;
    return api->draft_add(api->context,"counter");
}
static vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t delta_ns){
    counter_script *s=(counter_script *)user;
    if(!delta_ns)return VNG_INVALID;
    if(!s->entity.generation){
        vng_status status=api->draft_spawn(api->context,&s->entity);
        if(status!=VNG_OK)return status;
    }
    uint8_t bytes[4]={0};
    vng_status status=api->entity_read(api->context,s->entity,s->component,bytes,sizeof(bytes));
    if(status!=VNG_OK)return status;
    /* The shared schema exposes one portable u32, little-endian. */
    uint32_t value=(uint32_t)bytes[0]|((uint32_t)bytes[1]<<8)|((uint32_t)bytes[2]<<16)|((uint32_t)bytes[3]<<24);
    if(value==UINT32_MAX)return VNG_LIMIT;
    char text[16];
    snprintf(text,sizeof(text),"%" PRIu32,value+1);
    return api->entity_property(api->context,s->entity,s->component,"value",text);
}
static void detach(void *user,const vng_ecsdb_api_v1 *api){(void)user;(void)api;}
vng_native_module_v1 counter_module(void){
    const vng_native_module_v1 module={VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),
        VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE,attach,tick,detach};
    return module;
}
