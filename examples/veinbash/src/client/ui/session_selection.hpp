#pragma once
#include "content/session_catalog.hpp"
#include "client/app/options.hpp"

namespace veingine::examples::veinbash::client {
// Menu-owned state. Explicit choices are distinct from resolved dependency
// closure. Catalog lease must remain unchanged while the page is open.
struct SessionSelection {
    const SessionCatalog *catalog{};
    SessionResolved resolved{};
    const char **keys{};
    const SessionMod **ordered{};
    uint32_t *remaining{};
    uint8_t *selected{},*states{};
    uint32_t map_index{};
};
bool session_selection_open(SessionSelection &,const SessionCatalog &);
void session_selection_close(SessionSelection &);
SessionResolveStatus session_selection_map(SessionSelection &,uint32_t index);
SessionResolveStatus session_selection_toggle(SessionSelection &,uint32_t index);
// false/true explicits, plus resolved dependency-only state for labels.
enum class SessionModChoice:uint8_t {disabled,explicit_enabled,dependency};
SessionModChoice session_selection_choice(const SessionSelection &,uint32_t index);
// Owned stack paths: remain valid after menu ECS/AssetServer destruction.
// Required because RunOptions is a borrowed pointer view.
struct SessionLaunchPaths {char map[128];char paths[SESSION_ROLE_COUNT][1024];char *mod_keys{};uint32_t mod_count{};const char **schema_keys{};uint32_t schema_count{};};
void session_launch_close(SessionLaunchPaths &);
bool session_selection_restore(SessionSelection &,const SessionLaunchPaths &,const RunOptions &);
bool session_selection_launch(const SessionSelection &,SessionLaunchPaths &,RunOptions &);
}
