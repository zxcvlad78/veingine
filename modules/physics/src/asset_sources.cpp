#include "veingine/physics/asset_sources.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/chain2d.hpp"

namespace veingine::physics {
namespace {
using namespace schema;
using Status=AssetReferenceStatus;
template<typename Source> uint32_t source_field(const Schema &s,const Source &source){
    if(!schema_value_valid(s,&source))return UINT32_MAX;
    for(uint32_t i=0;i<s.property_count;++i){
        const auto &p=s.properties[i];
        if(p.offset==offsetof(Source,path)&&p.type==PropertyType::text&&p.text_capacity==sizeof(source.path)&&p.asset_kind)return i;
    }
    return UINT32_MAX;
}
template<typename Source> AssetReferenceResult request(const assets::AssetKindCatalog *catalog,const Source &source,
    const Schema &s,assets::AssetTypeId expected,const void *tag,AssetReferenceLease *out){
    if(!assets::asset_type_matches(assets::asset_kind_catalog_server(catalog),expected,tag))
        return {Status::type_mismatch,{assets::ASSET_INVALID,0}};
    const auto p=source_field(s,source);
    if(p==UINT32_MAX)return {Status::invalid_path,{assets::ASSET_INVALID,0}};
    return asset_reference_request(catalog,s,p,&source,source.variant,out,expected);
}
template<typename Source> AssetReferenceResult bind(const assets::AssetKindCatalog *catalog,Source *source,
    const Schema &s,assets::AssetTypeId expected,const void *tag,const AssetReferenceLease &lease){
    if(!assets::asset_type_matches(assets::asset_kind_catalog_server(catalog),expected,tag))
        return {Status::type_mismatch,{assets::ASSET_INVALID,0}};
    const auto p=source?source_field(s,*source):UINT32_MAX;
    if(p==UINT32_MAX)return {Status::invalid_path,{assets::ASSET_INVALID,0}};
    const auto result=asset_reference_ready(catalog,s,p,source,source->variant,lease,nullptr,expected);
    if(result.status==Status::ok)source->handle=lease.handle;
    return result;
}
}
schema::AssetReferenceResult collider_source_request(const assets::AssetKindCatalog *c,const MeshColliderSource3D &s,
    assets::AssetTypeId t,schema::AssetReferenceLease *o){return request(c,s,mesh_collider_source_schema(),t,assets::mesh_source_type_tag(),o);}
schema::AssetReferenceResult collider_source_request(const assets::AssetKindCatalog *c,const ChainColliderSource2D &s,
    assets::AssetTypeId t,schema::AssetReferenceLease *o){return request(c,s,chain_collider_source2d_schema(),t,assets::chain2d_source_tag(),o);}
schema::AssetReferenceResult collider_source_bind(const assets::AssetKindCatalog *c,MeshColliderSource3D *s,
    assets::AssetTypeId t,const schema::AssetReferenceLease &l){return bind(c,s,mesh_collider_source_schema(),t,assets::mesh_source_type_tag(),l);}
schema::AssetReferenceResult collider_source_bind(const assets::AssetKindCatalog *c,ChainColliderSource2D *s,
    assets::AssetTypeId t,const schema::AssetReferenceLease &l){return bind(c,s,chain_collider_source2d_schema(),t,assets::chain2d_source_tag(),l);}
} // namespace veingine::physics
