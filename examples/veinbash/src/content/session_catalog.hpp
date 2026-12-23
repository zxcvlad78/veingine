#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::examples::veinbash {
// Roles describe the existing typed entry points, not content categories.
enum SessionRole : uint8_t { SESSION_SCENARIO,SESSION_MATCH,SESSION_ECONOMY,SESSION_VISUALS,
    SESSION_ENVIRONMENT,SESSION_CLIENT,SESSION_AUDIO,SESSION_IMPACT_FX,SESSION_ROLE_COUNT };
struct SessionPaths {const char *paths[SESSION_ROLE_COUNT]{};};
struct SessionVersion {uint32_t major{},minor{},patch{};};
struct SessionMap {const char *key,*name;SessionPaths sources;};
struct SessionDependency {const char *key;SessionVersion version;}; // exact pins
struct SessionMod {
    const char *key,*name;SessionVersion version;
    const SessionDependency *dependencies;uint32_t dependency_count;
    const char *const *conflicts;uint32_t conflict_count;
    SessionPaths overrides;
};
struct SessionCatalog {
    const SessionMap *maps;uint32_t map_count;
    const SessionMod *mods;uint32_t mod_count;
};
assets::AssetLoader session_catalog_loader();
const SessionMap *session_find_map(const SessionCatalog &,const char *key);
const SessionMod *session_find_mod(const SessionCatalog &,const char *key);
enum SessionResolveStatus : uint8_t { SESSION_RESOLVE_OK,SESSION_RESOLVE_INVALID,SESSION_RESOLVE_MISSING,
    SESSION_RESOLVE_VERSION,SESSION_RESOLVE_CONFLICT,SESSION_RESOLVE_CYCLE,SESSION_RESOLVE_ROLE_CONFLICT,SESSION_RESOLVE_LIMIT };
struct SessionResolved {const SessionMap *map;SessionPaths sources;const SessionMod *const *mods;uint32_t mod_count;};
// Scratch arrays each have capacity entries, >= catalog.mod_count. Selected
// dependencies are automatically included. On failure out is unchanged;
// scratch contents are unspecified. On success out borrows catalog + ordered
// until catalog's asset revision or scratch changes. No heap allocation.
SessionResolveStatus session_resolve(const SessionCatalog &,const char *map,const char *const *selected,uint32_t selected_count,
    uint8_t *states,uint32_t *remaining,const SessionMod **ordered,uint32_t capacity,SessionResolved *out);
// Reproducible noncryptographic selection fingerprint, not wire/auth identity.
uint64_t session_selection_fingerprint(const SessionResolved &);
// Optional exact root-entrypoint bytes, in SessionRole order; caller obtains
// leases from the same immutable source used by the typed loaders. Does NOT
// establish full transitive dependency closure or multiplayer compatibility.
struct SessionSourceBytes {const char *path;const uint8_t *bytes;size_t size;};
bool session_source_fingerprint(const SessionResolved &,const SessionSourceBytes (&)[SESSION_ROLE_COUNT],uint64_t *out);
}
