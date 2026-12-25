#pragma once
#include "render_validation.hpp"
#include "veingine/renderer3d/system.hpp"

namespace veingine::renderer3d::detail {
// Only within an exclusive render pass. Never borrow across AssetServer pump,
// reload publication or release. A miss (including null) is cached by the
// complete owner/slot/generation tuple, not just the numerical slot.
inline bool same_asset(assets::AssetHandle a,assets::AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
template<typename T> struct LastLookup {
    assets::AssetHandle handle{};
    const T *value{};
    bool occupied{};
};
template<typename T,typename Resolve> const T *pass_lookup(LastLookup<T> &cache,
    assets::AssetHandle handle,uint64_t &lookups,Resolve resolve){
    if(!cache.occupied||!same_asset(cache.handle,handle)){
        cache.handle=handle;cache.value=resolve(handle);cache.occupied=true;++lookups;
    }
    return cache.value;
}
template<typename T> const T *typed_lookup(LastLookup<T> &cache,const assets::AssetServer *server,
    assets::AssetHandle handle,assets::AssetTypeId type,uint64_t &lookups){
    return pass_lookup(cache,handle,lookups,[&](assets::AssetHandle h){
        return static_cast<const T *>(assets::asset_get(server,h,type));
    });
}
struct MaterialSlot {
    assets::AssetHandle handle{};
    const PbrMaterialAsset *asset{};
    Material3D value{};
    bool occupied{},resolved{},valid{},unavailable{},needs_uv{};
};
// Optional explicit distinct-material capacity. A half-full compact index
// maps exact handles to dense entries; excess uses one inline fallback.
// Storage is owned by one renderer/pass and allocated once.
// A zero/one-entry hint uses the stack fallback, not an allocation.
struct MaterialStorage {MaterialSlot *slots{};uint32_t count{};};
bool material_storage_create(MaterialStorage *,uint32_t hint,uint32_t max_visible,size_t *allocated_bytes);
void material_storage_destroy(MaterialStorage *);
struct MaterialCache {
    MaterialSlot fallback{};
    MaterialSlot *slots{},*last{};
    uint32_t *index{};
    uint32_t count{},used{};
};
void material_cache_begin(MaterialCache &,const MaterialStorage &);
MaterialSlot &material_lookup(MaterialCache &,const assets::AssetServer *,assets::AssetHandle,
                              assets::AssetTypeId,RenderStats &);
const MaterialSlot &material_resolve(MaterialSlot &,const assets::AssetServer *,RenderStats &);
struct PassResources {
    LastLookup<Mesh3D> meshes;
    LastLookup<graphics::Texture> albedo;
    LastLookup<SkinPalette> palettes;
    MaterialCache materials;
};
bool resolve_skin(LastLookup<SkinPalette> &,const assets::AssetServer *,const Mesh3D &,
                  const SkinRenderer &,const SkinPalette **,uint32_t *,uint32_t *,bool *,RenderStats &);
} // namespace veingine::renderer3d::detail
