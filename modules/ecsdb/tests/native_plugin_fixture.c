#include "native_plugin_fixture.h"
#include "veingine/ecsdb/native_plugin.h"
#include <stdlib.h>
#include <string.h>

/* Reuse the same actual C11 ECSDB fixture logic as the linked-module test;
 * this shared module owns independent per-session state. */
typedef struct PluginState {NativeFixture fixture;NativePluginProbe *probe;} PluginState;
static vng_status create(const void *config,uint64_t size,void **out){
    if(!config||size!=sizeof(NativePluginProbe *)||!out)return VNG_INVALID;
    NativePluginProbe *probe=NULL;memcpy(&probe,config,sizeof(probe));if(!probe)return VNG_INVALID;
    probe->created++;
    if(probe->fail_create)return VNG_BACKEND_ERROR;
    PluginState *state=(PluginState *)calloc(1,sizeof(PluginState));if(!state)return VNG_MEMORY;
    state->probe=probe;*out=state;return VNG_OK;
}
static vng_status attach(void *user,const vng_ecsdb_api_v1 *api){
    PluginState *state=(PluginState *)user;state->fixture.fail_attach=state->probe->fail_attach;
    const vng_status result=native_fixture_module().attach(&state->fixture,api);
    state->probe->state=state->fixture;return result;
}
static vng_status tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t ns){
    PluginState *state=(PluginState *)user;state->fixture.fail_tick=state->probe->fail_tick;
    state->fixture.foreign=state->probe->state.foreign;
    const vng_status result=native_fixture_module().tick(&state->fixture,api,ns);
    state->probe->state=state->fixture;return result;
}
static void detach(void *user,const vng_ecsdb_api_v1 *api){
    PluginState *state=(PluginState *)user;native_fixture_module().detach(&state->fixture,api);
    state->probe->state=state->fixture;
}
static void destroy(void *user){
    PluginState *state=(PluginState *)user;NativePluginProbe *probe=state->probe;
    probe->destroyed++;
    // Deliberately violate the callback-only API rule during destroy, to prove
    // the host keeps the session alive but rejects use before unloading code.
    if(state->fixture.api)probe->destroy_api_status=state->fixture.api->draft_reset(state->fixture.api->context);
    if(probe->close_again&&probe->session)probe->destroy_reentry_status=probe->close_again(probe->session);
    free(state);
}
VNG_NATIVE_PLUGIN_EXPORT const vng_native_plugin_v1 *veingine_native_plugin_v1(void){
    static const vng_native_plugin_v1 plugin={
#if defined(VEINGINE_TEST_BAD_PLUGIN_VERSION)
        VNG_NATIVE_PLUGIN_ABI_V1+1,
#else
        VNG_NATIVE_PLUGIN_ABI_V1,
#endif
#if defined(VEINGINE_TEST_BAD_PLUGIN_SIZE)
        sizeof(vng_native_plugin_v1)-1,
#else
        sizeof(vng_native_plugin_v1),
#endif
        {VNG_ECSDB_ABI_V1,sizeof(vng_native_module_v1),VNG_ECSDB_CAPS_V1,attach,tick,detach},
        create,destroy};
    return &plugin;
}
