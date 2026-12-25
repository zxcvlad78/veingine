#include "native_plugin_fixture.h"
#include "veingine/ecsdb/native_plugin.h"
#include <stdlib.h>
#include <string.h>

namespace {
// Foreign-language ABI stress fixture: the exception cleanup code itself
// resides in this DSO. A host must finish catching before unloading it.
struct ExceptionProbe {NativePluginProbe *probe;~ExceptionProbe(){if(probe)++probe->exception_destroyed;}};
struct State {NativePluginProbe *probe;const vng_ecsdb_api_v1 *api;};
vng_status create(const void *config,uint64_t size,void **out){
    if(!config||size!=sizeof(NativePluginProbe *)||!out)return VNG_INVALID;
    NativePluginProbe *probe{};memcpy(&probe,config,sizeof(probe));if(!probe)return VNG_INVALID;
    ++probe->created;if(probe->throw_stage==NATIVE_THROW_CREATE)throw ExceptionProbe{probe};
    auto *state=static_cast<State *>(calloc(1,sizeof(State)));if(!state)return VNG_MEMORY;
    state->probe=probe;*out=state;return VNG_OK;
}
vng_status attach(void *user,const vng_ecsdb_api_v1 *api){
    auto &s=*static_cast<State *>(user);auto &p=*s.probe;s.api=api;++p.state.attached;
    if(p.throw_stage==NATIVE_THROW_ATTACH)throw ExceptionProbe{&p};
    return api->component_find(api->context,"score",&p.state.component,&p.state.wire_size);
}
vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t ns){
    auto &s=*static_cast<State *>(user);auto &p=*s.probe;++p.state.ticks;
    if(p.throw_stage==NATIVE_THROW_TICK)throw ExceptionProbe{&p};
    if(!ns||p.state.wire_size!=4)return VNG_INVALID;
    uint8_t bytes[4]{};const auto status=api->entity_read(api->context,p.state.own,p.state.component,bytes,4);
    if(status!=VNG_OK)return status;
    p.state.observed=uint32_t(bytes[0])|(uint32_t(bytes[1])<<8)|(uint32_t(bytes[2])<<16)|(uint32_t(bytes[3])<<24);
    return api->entity_property(api->context,p.state.own,p.state.component,"value","99")==VNG_DENIED?VNG_OK:VNG_INVALID;
}
void detach(void *user,const vng_ecsdb_api_v1 *){
    auto &p=*static_cast<State *>(user)->probe;++p.state.detached;
    if(p.throw_stage==NATIVE_THROW_DETACH)throw ExceptionProbe{&p};
}
void destroy(void *user){
    auto *s=static_cast<State *>(user);auto &p=*s->probe;++p.destroyed;
    if(s->api){uint32_t component{};uint64_t size{};p.destroy_api_status=s->api->component_find(s->api->context,"score",&component,&size);}
    if(p.close_again&&p.session)p.destroy_reentry_status=p.close_again(p.session);
    const bool fail=p.throw_stage==NATIVE_THROW_DESTROY;free(s);if(fail)throw ExceptionProbe{&p};
}
}
extern "C" VNG_NATIVE_PLUGIN_EXPORT const vng_native_plugin_v1 *veingine_native_plugin_v1(void){
#if defined(VEINGINE_TEST_THROW_QUERY)
    throw ExceptionProbe{nullptr};
#endif
    static const vng_native_plugin_v1 plugin{VNG_NATIVE_PLUGIN_ABI_V1,sizeof(vng_native_plugin_v1),
        {VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),VNG_ECSDB_READ,attach,tick,detach},create,destroy};
    return &plugin;
}
