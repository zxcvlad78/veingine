#pragma once
#include "veingine/assets/loader.hpp"
#include "content/map_seed.hpp"

namespace veingine::examples::veinbash {
// Roles describe the existing typed entry points, not content categories.
enum SessionRole : uint8_t { SESSION_SCENARIO,SESSION_MATCH,SESSION_ECONOMY,SESSION_VISUALS,
    SESSION_ENVIRONMENT,SESSION_CLIENT,SESSION_AUDIO,SESSION_IMPACT_FX,SESSION_ROLE_COUNT };
inline constexpr SessionRole session_authority_roles[]{SESSION_SCENARIO,SESSION_MATCH,SESSION_ECONOMY,SESSION_ENVIRONMENT};
inline constexpr uint32_t session_authority_count=sizeof(session_authority_roles)/sizeof(*session_authority_roles);
inline constexpr uint32_t session_authority_mask=[](){uint32_t mask=0;for(auto role:session_authority_roles)mask|=1u<<role;return mask;}();
struct SessionPaths {const char *paths[SESSION_ROLE_COUNT]{};};
// Startup-only resource cap rather than a gameplay/type limit. Each typed
// schema file may declare many components; a bounded selection leaves enough
// AssetServer descriptor slots for both raw staging and immutable leases.
inline constexpr uint32_t session_schema_file_limit=256;
struct SessionSchemaKeys {const char *const *keys{};uint32_t count{};};
enum class SessionInventoryProfile:uint8_t {legacy,physical,grid};
struct ContentLimits;
// These are native inventory formats, never map/mod name dispatch.
bool session_inventory_limits(SessionInventoryProfile,ContentLimits &);
struct SessionVersion {uint32_t major{},minor{},patch{};};
struct SessionMap {const char *key,*name;SessionPaths sources;uint32_t generation_version{},default_seed{};SessionSchemaKeys schemas{};SessionInventoryProfile inventory_profile{};};
struct SessionDependency {const char *key;SessionVersion version;}; // exact pins
struct SessionMod {
    const char *key,*name;SessionVersion version;
    const SessionDependency *dependencies;uint32_t dependency_count;
    const char *const *conflicts;uint32_t conflict_count;
    SessionPaths overrides;
    SessionSchemaKeys schemas{};
    SessionInventoryProfile inventory_profile{};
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
struct SessionResolved {const SessionMap *map;SessionPaths sources;const SessionMod *const *mods;uint32_t mod_count;uint32_t seed{};SessionInventoryProfile inventory_profile{};};
// Scratch arrays each have capacity entries, >= catalog.mod_count. Selected
// dependencies are automatically included. On failure out is unchanged;
// scratch contents are unspecified. On success out borrows catalog + ordered
// until catalog's asset revision or scratch changes. No heap allocation.
SessionResolveStatus session_resolve(const SessionCatalog &,const char *map,const char *const *selected,uint32_t selected_count,
    uint8_t *states,uint32_t *remaining,const SessionMod **ordered,uint32_t capacity,SessionResolved *out);
// Canonical sorted explicit map + dependency-closed mod schema keys.
// Duplicate paths conflict instead of overriding or silently sharing them.
SessionResolveStatus session_schema_keys(const SessionResolved &,const char **out,uint32_t capacity,uint32_t *count);
struct OwnedSessionSchemaKeys {const char **keys{};uint32_t count{};};
// One exact allocation owns pointers and strings across catalog mutation.
bool session_schema_keys_copy(const SessionResolved &,OwnedSessionSchemaKeys *);
void session_schema_keys_destroy(OwnedSessionSchemaKeys *);
// Update only a generated resolved selection; preserves all role/dependency choices.
bool session_set_seed(SessionResolved &,uint32_t seed);
// Reproducible noncryptographic selection fingerprint, not wire/auth identity.
uint64_t session_selection_fingerprint(const SessionResolved &);
// Optional exact root-entrypoint bytes, in SessionRole order; caller obtains
// leases from the same immutable source used by the typed loaders. Does NOT
// establish full transitive dependency closure or multiplayer compatibility.
struct SessionSourceBytes {const char *path;const uint8_t *bytes;size_t size;};
// Subset hash uses the captured selection and exact caller-supplied role bytes.
// Unselected slots must be empty; domain-separated from the full fingerprint.
bool session_role_fingerprint(uint64_t selection,uint32_t role_mask,const SessionSourceBytes (&)[SESSION_ROLE_COUNT],uint64_t *out);
// Legacy role-only helper refuses a selection that declares schema files.
bool session_source_fingerprint(const SessionResolved &,const SessionSourceBytes (&)[SESSION_ROLE_COUNT],uint64_t *out);
// Exact sorted canonical schema file keys and the very bytes decoded by typed
// loaders. Domain separated; zero schemas preserves the prior authority hash.
bool session_schema_fingerprint(uint64_t authority,const SessionSourceBytes *,uint32_t count,uint64_t *out);
// Streaming equivalent: callers must supply the declared count of sorted,
// unique keys. Used for bounded one-file-at-a-time AssetServer staging.
uint64_t session_schema_hash_begin(uint64_t authority,uint32_t count);
uint64_t session_schema_hash_add(uint64_t hash,const SessionSourceBytes &);
}
