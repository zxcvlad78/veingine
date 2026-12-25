#include "veingine/ecsdb/native_plugin.h"
#include <stdlib.h>
#include <stdio.h>
#include <inttypes.h>

typedef struct counter_script {
    vng_entity entity;
    uint32_t component;
} counter_script;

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
static vng_status create(const void *configuration,uint64_t size,void **state){
    if(configuration||size||!state)return VNG_INVALID;
    counter_script *script=(counter_script *)calloc(1,sizeof(counter_script));
    if(!script)return VNG_MEMORY;
    *state=script;return VNG_OK;
}
static void destroy(void *state){free(state);}
VNG_NATIVE_PLUGIN_EXPORT const vng_native_plugin_v1 *veingine_native_plugin_v1(void){
    static const vng_native_plugin_v1 plugin={VNG_NATIVE_PLUGIN_ABI_V1,sizeof(vng_native_plugin_v1),
        {VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE,attach,tick,detach},
        create,destroy};
    return &plugin;
}
