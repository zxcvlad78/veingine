#pragma once
#include "veingine/schema/asset.hpp"
#include "veingine/assets/server.hpp"
namespace veingine::examples::veinbash {
struct ClientAssets;
namespace client {struct ConsoleModel;}
struct ConsoleSource {
    assets::AssetHandle arguments; // owns one immutable ready pin, not a regular reference
    char *source;
    size_t size;
};
struct ConsoleAssets {
    schema::SchemaFileLimits limits{};
    assets::AssetTypeId schema_type{};
    ConsoleSource *sources{};
    uint32_t count{};
};
// Preload on owner thread before the read-only match phase; pin ready schema
// handles and bounded transient source bytes (no borrowed pointers).
bool console_assets_preload(ClientAssets &);
// Read-only phase only. Registry borrows frozen config and schema descriptors.
// On success transient source is freed; failure is a fatal startup error.
bool console_assets_register(ClientAssets &,client::ConsoleModel *);
// Called only after console registry and all other consumers are destroyed.
void console_assets_destroy(ConsoleAssets &,assets::AssetServer *);
}
