#pragma once
#include "veingine/schema/schema.hpp"
#include "veingine/assets/loader.hpp"
#include "veingine/schema/registry.hpp"
namespace veingine::assets {struct AssetServer;}
namespace veingine::schema {
// The actual SchemaFile descriptor graph resides in the AssetArena. The same
// parser also serves standalone/editor file/memory decoding. Limits (if not
// null) are immutable and must outlive the registering AssetServer.
assets::AssetLoader schema_file_asset_loader(const SchemaFileLimits *limits=nullptr);
const void *schema_file_asset_tag();
// Owner-thread creation of an immutable set of already loaded typed SchemaFile
// assets. Each file is pinned once; descriptor/default/field pointers borrow
// that graph. Foreign/reentrant calls return ASSET_BUSY before asset reads.
// Does not load by guessing paths. Duplicate keys, zero components, or
// budget/type/pending failures reject the entire candidate and release pins.
// Consumer registries, drafts and worlds must be destroyed before bundle.
struct SchemaBundle;
SchemaBundle *schema_bundle_pin(assets::AssetServer *,const assets::AssetHandle *,uint32_t count,
    uint32_t max_components,size_t max_native_bytes,assets::AssetError *error=nullptr);
// Owner-thread only; ASSET_BUSY leaves the bundle and every pin intact.
// Otherwise consumes the bundle, returning the first unpin failure (if any).
// Null is a no-op. Destroy all reading registries/worlds before releasing.
assets::AssetStatus schema_bundle_destroy(SchemaBundle *);
// Exceptional owner teardown only: server has already been destroyed (workers
// joined, all resident pins invalidated), no other consumers remain. Frees
// bundle metadata without calling the destroyed server or touching descriptors.
void schema_bundle_discard_after_server_destroy(SchemaBundle *);
const Schema *const *schema_bundle_data(const SchemaBundle *,uint32_t *count);
// The shared Registry validates native and data-defined schemas together.
// Requirement names are borrowed during this call; each source/target must be
// in the supplied bundle. Additional native specs could be appended by caller
// to one explicit registry_register call; this convenience is bundle-only.
using BundleRequirement=SchemaRequirement;
Registry *schema_bundle_register(const SchemaBundle *,ecs::EcsWorld *,
    const BundleRequirement *,uint32_t requirement_count,size_t max_native_bytes);
// Combines authored require edges with native trusted schemas in a single
// atomic registry registration. Reads only the pinned immutable descriptor
// graph (no AssetServer accesses); independent caller-owned worlds may be
// registered concurrently if the bundle outlives all readers. Native specs may target custom schemas and
// custom requirements may target native specs only under an explicit trusted
// policy opt-in (default custom-only). Descriptor graph and
// bundle must outlive the resulting registry/world; no runtime behavior added.
Registry *schema_bundle_register_combined(const SchemaBundle *,ecs::EcsWorld *,
    const ComponentSpec *native,uint32_t native_count,const BundleRequirement *,uint32_t requirement_count,size_t max_native_bytes,bool permit_native_targets=false);
// Number of file-authored edges. Consumers using only schema_bundle_data
// must reject a nonzero count until they apply the full require graph.
uint32_t schema_bundle_requirement_count(const SchemaBundle *);

}
