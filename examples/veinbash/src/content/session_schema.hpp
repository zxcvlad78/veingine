#pragma once
#include "content/content.hpp"
#include "content/session_catalog.hpp"
#include "veingine/schema/asset.hpp"
#include "veingine/assets/server.hpp"
namespace veingine::examples::veinbash {
// One stable owner for schema loader settings and pinned descriptors. Never
// mutate limits while its AssetServer may still execute a registered decoder.
struct SessionSchemas {
    schema::SchemaFileLimits file_limits{};
    schema::SchemaBundle *bundle{};
    assets::AssetTypeId type{};
};
using SessionAssetWait=bool (*)(assets::AssetServer *,assets::AssetHandle,void *context);
// Owner lane startup only. The caller provides canonical sorted keys and a
// bounded wait appropriate to its platform. Exact raw bytes are fingerprinted
// and copied to the typed loader; no second disk/package read. On failure
// the old ContentLimits/fingerprint remain unchanged; this startup state must
// be torn down with its server before another attempt.
bool session_schemas_load(SessionSchemas &,assets::AssetServer *,assets::AssetTypeId raw_type,
    const char *const *keys,uint32_t count,ContentLimits &,uint64_t authority,uint64_t *fingerprint,
    SessionAssetWait,void *context);
assets::AssetStatus session_schemas_release(SessionSchemas &); // owner after Content and World; BUSY keeps bundle
void session_schemas_discard_after_server_destroy(SessionSchemas &); // timeout/cancel teardown after actual worker join
}
