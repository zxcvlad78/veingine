#ifndef VEINGINE_NATIVE_PLUGIN_FIXTURE_H
#define VEINGINE_NATIVE_PLUGIN_FIXTURE_H
#include "native_fixture.h"

/* Test-only caller telemetry. The config buffer contains a pointer to this
 * object, whose lifetime is explicitly longer than the plugin session. */
typedef struct NativePluginProbe {
    NativeFixture state;
    uint32_t created,destroyed,fail_create,fail_attach,fail_tick,throw_stage,exception_destroyed;
    vng_status destroy_api_status,destroy_reentry_status;
    void *session;
    vng_status (*close_again)(void *);
} NativePluginProbe;
enum {NATIVE_THROW_CREATE=1,NATIVE_THROW_ATTACH=2,NATIVE_THROW_TICK=3,
      NATIVE_THROW_DETACH=4,NATIVE_THROW_DESTROY=5};
#endif
