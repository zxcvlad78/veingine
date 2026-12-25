#include "veingine/ecsdb/native_plugin.h"
/* A real loadable file that intentionally does not export the required entry. */
VNG_NATIVE_PLUGIN_EXPORT int veingine_unrelated_fixture(void){return 1;}
