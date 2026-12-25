#include "render_resources.hpp"
#include <stdlib.h>
#include <math.h>
#include <string.h>

namespace veingine::renderer3d::detail {
bool material_storage_create(MaterialStorage *out,uint32_t hint,uint32_t max_visible,size_t *allocated_bytes){
    if(!out||!allocated_bytes||out->slots||out->count)return false;
    const uint32_t count=hint<max_visible?hint:max_visible;
    if(count<=1)return true;
    // Keep only one resolved material per configured entry. At most half of
    // the compact index is occupied, using two uint32 indices per entry.
    constexpr size_t stride=sizeof(MaterialSlot)+2*sizeof(uint32_t);
    if(count>UINT32_MAX/2||size_t(count)>(SIZE_MAX-*allocated_bytes)/stride)return false;
    auto *slots=static_cast<MaterialSlot *>(calloc(count,stride));
    if(!slots)return false;
    *out={slots,count};*allocated_bytes+=size_t(count)*stride;
    return true;
}
void material_storage_destroy(MaterialStorage *storage){
    if(storage){free(storage->slots);*storage={};}
}
void material_cache_begin(MaterialCache &cache,const MaterialStorage &storage){
    cache.slots=storage.slots;cache.count=storage.count;cache.used=0;cache.last=nullptr;
    cache.index=storage.count?reinterpret_cast<uint32_t *>(storage.slots+storage.count):nullptr;
    cache.fallback.occupied=false;
    if(cache.index)memset(cache.index,0,size_t(storage.count)*2*sizeof(uint32_t));
}
namespace {
void reset_slot(MaterialSlot &slot,assets::AssetHandle handle,const PbrMaterialAsset *asset){
    // The full Material3D is overwritten by the resolver only when needed.
    slot.handle=handle;slot.asset=asset;slot.occupied=true;slot.resolved=false;
    slot.valid=false;slot.unavailable=false;slot.needs_uv=false;
}
}
MaterialSlot &material_lookup(MaterialCache &cache,const assets::AssetServer *server,assets::AssetHandle handle,
                              assets::AssetTypeId type,RenderStats &stats){
    if(cache.last&&same_asset(cache.last->handle,handle))return *cache.last;
    MaterialSlot *slot=&cache.fallback;
    if(cache.count){
        const uint32_t table_count=cache.count*2;
        // Slot IDs are dense in AssetServer. Probe the compact index rather
        // than large material records. The full handle verifies every hit;
        // stale/foreign same-slot handles can coexist without aliasing.
        uint32_t at=handle.slot%table_count;
        while(cache.index[at]){
            auto &candidate=cache.slots[cache.index[at]-1];
            if(same_asset(candidate.handle,handle)){cache.last=&candidate;return candidate;}
            if(++at==table_count)at=0;
        }
        if(cache.used<cache.count){
            slot=&cache.slots[cache.used];cache.index[at]=++cache.used;
            // Old frame contents are inaccessible: a fresh dense entry must
            // perform one actual lookup even if its old tuple was identical.
            slot->occupied=false;
        }
    }
    if(!slot->occupied||!same_asset(slot->handle,handle)){
        const auto *asset=static_cast<const PbrMaterialAsset *>(assets::asset_get(server,handle,type));
        reset_slot(*slot,handle,asset);++stats.material_lookups;
    }
    cache.last=slot;return *slot;
}
const MaterialSlot &material_resolve(MaterialSlot &slot,const assets::AssetServer *server,RenderStats &stats){
    if(!slot.resolved){
        slot.resolved=true;
        if(!slot.asset){slot.unavailable=true;return slot;}
        ++stats.material_resolutions;
        slot.valid=resolve_pbr_material(server,*slot.asset,&slot.value,&slot.unavailable,
                                       &stats.material_dependency_lookups);
        if(slot.valid){
            const auto &m=slot.value;
            slot.needs_uv=m.albedo||m.orm||m.normal||m.emissive_map||m.team_mask||
                (m.layer_blend.enabled&&!m.layer_blend.world_uv);
        }
    }
    return slot;
}
bool resolve_skin(LastLookup<SkinPalette> &cache,const assets::AssetServer *server,const Mesh3D &mesh,
                  const SkinRenderer &skin,const SkinPalette **out,uint32_t *a,uint32_t *b,
                  bool *unavailable,RenderStats &stats){
    if(!out||!a||!b||!unavailable)return false;
    *out=nullptr;*unavailable=false;
    if(!mesh.joint_count||!skin.palette.generation||!isfinite(skin.mix)||skin.mix<0||skin.mix>1)return false;
    const auto *palette=pass_lookup(cache,skin.palette,stats.palette_lookups,
        [&](assets::AssetHandle h){return skin_palette_asset(server,h);});
    if(!palette){*unavailable=true;return false;}
    if(!assets::skeleton_layout_matches(mesh.skeleton,palette->skeleton)||
       !skin_palette_offsets(*palette,mesh.joint_count,skin.frame_a,skin.frame_b,skin.mix,a,b))return false;
    *out=palette;return true;
}
} // namespace veingine::renderer3d::detail
