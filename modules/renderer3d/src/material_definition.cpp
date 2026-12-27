#include "material_codec.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include <string.h>

namespace veingine::renderer3d {
struct PbrMaterialDefinition {
    uint8_t factors[detail::material_factor_bytes];
    PbrMaterialReference references[pbr_material_map_count];
};
namespace {
using namespace assets;
using Status=schema::AssetReferenceStatus;
using ReferenceResult=schema::AssetReferenceResult;
constexpr uint32_t magic=0x54414d56u; // VMAT, little endian
constexpr uint32_t version=1;
constexpr size_t header_bytes=2*sizeof(uint32_t);
constexpr size_t reference_bytes=4*sizeof(uint32_t);
constexpr size_t fixed_bytes=header_bytes+detail::material_factor_bytes+pbr_material_map_count*reference_bytes;

bool limits_valid(const PbrMaterialDefinitionLimits &l){
    return l.max_kind_bytes&&l.max_path_bytes&&l.max_kind_bytes<=UINT32_MAX&&l.max_path_bytes<=UINT32_MAX;
}
bool empty_handle(AssetHandle h){return !h.owner&&!h.slot&&!h.generation;}
bool empty_type(AssetTypeId t){return !t.owner&&!t.index;}
bool same_type(AssetTypeId a,AssetTypeId b){return a.owner==b.owner&&a.index==b.index;}
struct ReferenceLengths {uint32_t kind,path;};
schema::Property reference_property(const PbrMaterialReference &r,size_t path_bytes){
    return {nullptr,nullptr,schema::PropertyType::text,0,path_bytes,r.kind};
}
schema::Property reference_property(const PbrMaterialReference &r){
    return reference_property(r,strlen(r.path)+1);
}
bool reference_valid(const PbrMaterialReference &r,const ReferenceLengths &n){
    return asset_kind_key_valid(r.kind,n.kind)&&schema::property_asset_path_valid(reference_property(r,size_t(n.path)+1),r.path);
}
size_t encode_layout(const PbrMaterialDefinitionSource &source,const PbrMaterialDefinitionLimits &limits,
                    ReferenceLengths (&lengths)[pbr_material_map_count]){
    if(!limits_valid(limits))return 0;
    uint32_t presence=0;size_t bytes=fixed_bytes;
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        if(!empty_handle(source.parameters.*detail::material_handles[i]))return 0;
        const auto &r=source.references[i];
        const size_t kind=r.kind?strnlen(r.kind,limits.max_kind_bytes):0;
        const size_t path=r.path?strnlen(r.path,limits.max_path_bytes):0;
        if(kind==limits.max_kind_bytes||path==limits.max_path_bytes)return 0;
        if(!kind&&!path){if(r.variant)return 0;lengths[i]={};continue;}
        if(!kind||!path||kind>SIZE_MAX-bytes||path>SIZE_MAX-bytes-kind)return 0;
        lengths[i]={uint32_t(kind),uint32_t(path)};
        if(!reference_valid(r,lengths[i]))return 0;
        bytes+=kind+path;presence|=uint32_t(1)<<i;
    }
    return detail::material_parameters_valid(source.parameters,presence)?bytes:0;
}
uint64_t read64(const uint8_t *p){return uint64_t(read_u32_le(p))|(uint64_t(read_u32_le(p+4))<<32);}
void write64(uint8_t *p,uint64_t value){write_u32_le(p,uint32_t(value));write_u32_le(p+4,uint32_t(value>>32));}
AssetError decode_definition(const AssetInput &in,AssetArena *arena,void *opaque,void **out){
    const auto *limits=static_cast<const PbrMaterialDefinitionLimits *>(opaque);
    if(!limits||!limits_valid(*limits)||!out||!in.bytes||in.size<fixed_bytes||
       read_u32_le(in.bytes)!=magic||read_u32_le(in.bytes+4)!=version)return {ASSET_DECODE,0};
    const uint8_t *factors=in.bytes+header_bytes;
    PbrMaterialAsset parameters{};
    if(!detail::material_read_factors(factors,factors+detail::material_prefix_bytes,parameters))return {ASSET_DECODE,0};
    uint8_t canonical[detail::material_factor_bytes];
    detail::material_write_factors(canonical,canonical+detail::material_prefix_bytes,parameters);
    if(memcmp(canonical,factors,sizeof(canonical)))return {ASSET_DECODE,0};
    ReferenceLengths lengths[pbr_material_map_count]{};
    PbrMaterialReference raw[pbr_material_map_count]{};
    uint32_t presence=0;size_t strings=0;
    const auto *p=factors+detail::material_factor_bytes;
    size_t remaining=in.size-header_bytes-detail::material_factor_bytes;
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        if(remaining<reference_bytes)return {ASSET_DECODE,0};
        const uint32_t kind=read_u32_le(p),path=read_u32_le(p+4);
        const uint64_t variant=read64(p+8);
        p+=reference_bytes;remaining-=reference_bytes;
        if(!kind&&!path){if(variant)return {ASSET_DECODE,0};continue;}
        if(!kind||!path||kind>remaining||path>remaining-kind)return {ASSET_DECODE,0};
        if(kind>=limits->max_kind_bytes||path>=limits->max_path_bytes)return {ASSET_LIMIT,0};
        const auto *kind_text=reinterpret_cast<const char *>(p);
        const auto *path_text=kind_text+kind;
        if(!asset_kind_key_valid(kind_text,kind)||memchr(path_text,0,path))return {ASSET_DECODE,0};
        if(size_t(kind)>=SIZE_MAX-strings||size_t(path)>=SIZE_MAX-strings-kind-1)return {ASSET_LIMIT,0};
        strings+=size_t(kind)+size_t(path)+2;
        lengths[i]={kind,path};raw[i]={kind_text,path_text,variant};presence|=uint32_t(1)<<i;
        p+=size_t(kind)+path;remaining-=size_t(kind)+path;
    }
    if(remaining||!detail::material_parameters_valid(parameters,presence))return {ASSET_DECODE,0};
    if(strings>SIZE_MAX-sizeof(PbrMaterialDefinition))return {ASSET_LIMIT,0};
    auto *definition=static_cast<PbrMaterialDefinition *>(asset_allocate(arena,sizeof(PbrMaterialDefinition)+strings,alignof(PbrMaterialDefinition)));
    if(!definition){const auto status=asset_allocation_status(arena);return {status==ASSET_OK?ASSET_MEMORY:status,0};}
    *definition={};memcpy(definition->factors,factors,detail::material_factor_bytes);
    auto *dest=reinterpret_cast<char *>(definition+1);
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto n=lengths[i];if(!n.kind)continue;
        auto &r=definition->references[i];
        r.kind=dest;memcpy(dest,raw[i].kind,n.kind);dest[n.kind]=0;dest+=size_t(n.kind)+1;
        r.path=dest;memcpy(dest,raw[i].path,n.path);dest[n.path]=0;dest+=size_t(n.path)+1;
        r.variant=raw[i].variant;
        if(!reference_valid(r,n))return {ASSET_DECODE,0};
    }
    *out=definition;return {ASSET_OK,0};
}
PbrMaterialBindingResult failure(Status s,AssetStatus a=ASSET_INVALID,uint32_t i=pbr_material_map_count){
    return {{s,{a,0}},i};
}
bool empty_binding(const PbrMaterialBinding &b){
    if(b.catalog||!empty_handle(b.source)||!empty_type(b.source_type)||b.definition||b.revision)return false;
    for(const auto &lease:b.leases)if(!empty_handle(lease.handle)||!empty_type(lease.type))return false;
    return true;
}
const void *expected_tag(uint32_t i){
    return i>=uint32_t(PbrMaterialMap::layer_albedo)&&i<=uint32_t(PbrMaterialMap::layer_normal)?
        graphics::texture_array_asset_type_tag():graphics::texture_asset_type_tag();
}
}
const void *pbr_material_definition_type_tag(){static uint8_t tag{};return &tag;}
AssetLoader pbr_material_definition_loader(PbrMaterialDefinitionLimits *limits){
    return {decode_definition,nullptr,nullptr,limits,pbr_material_definition_type_tag()};
}
size_t pbr_material_definition_size(const PbrMaterialDefinitionSource &source,const PbrMaterialDefinitionLimits &limits){
    ReferenceLengths n[pbr_material_map_count]{};
    return encode_layout(source,limits,n);
}
bool pbr_material_definition_encode(void *output,size_t capacity,const PbrMaterialDefinitionSource &source,const PbrMaterialDefinitionLimits &limits){
    ReferenceLengths lengths[pbr_material_map_count]{};
    const size_t bytes=encode_layout(source,limits,lengths);
    if(!output||!bytes||capacity<bytes)return false;
    auto *p=static_cast<uint8_t *>(output);
    write_u32_le(p,magic);write_u32_le(p+4,version);p+=header_bytes;
    detail::material_write_factors(p,p+detail::material_prefix_bytes,source.parameters);p+=detail::material_factor_bytes;
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto n=lengths[i];const auto &r=source.references[i];
        write_u32_le(p,n.kind);write_u32_le(p+4,n.path);write64(p+8,r.variant);p+=reference_bytes;
        if(n.kind){
            memcpy(p,r.kind,n.kind);p+=n.kind;
            memcpy(p,r.path,n.path);p+=n.path;
        }
    }
    return true;
}
bool pbr_material_definition_view(const PbrMaterialDefinition *d,PbrMaterialDefinitionSource *out){
    if(!d||!out)return false;
    PbrMaterialDefinitionSource value{};
    if(!detail::material_read_factors(d->factors,d->factors+detail::material_prefix_bytes,value.parameters))return false;
    for(uint32_t i=0;i<pbr_material_map_count;++i)value.references[i]=d->references[i];
    *out=value;return true;
}
PbrMaterialBindingResult pbr_material_binding_begin(const AssetKindCatalog *catalog,AssetHandle source,AssetTypeId type,PbrMaterialBinding *out){
    if(!out||!empty_binding(*out))return failure(Status::invalid_lease);
    const auto admitted=schema::asset_reference_native_admit(catalog,type,pbr_material_definition_type_tag());
    if(admitted.status!=Status::ok)return {admitted,pbr_material_map_count};
    auto *server=asset_kind_catalog_server(catalog);
    AssetInfo info{};
    const auto status=asset_info(server,source,&info);
    if(status!=ASSET_OK)return failure(Status::stale,status);
    if(!same_type(info.type,type))return failure(Status::type_mismatch);
    if(info.pending)return failure(Status::waiting,ASSET_BUSY);
    if(info.state==ASSET_FAILED)return {{Status::load_failed,info.error},pbr_material_map_count};
    const void *payload=nullptr;
    const auto pin=asset_pin_ready(server,source,type,&payload);
    if(pin!=ASSET_OK)return failure(Status::request_failed,pin);
    PbrMaterialBinding candidate{};
    candidate.catalog=catalog;candidate.source=source;candidate.source_type=type;
    candidate.definition=static_cast<const PbrMaterialDefinition *>(payload);candidate.revision=info.revision;
    auto fail=[&](PbrMaterialBindingResult result){pbr_material_binding_release(&candidate);return result;};
    PbrMaterialDefinitionSource authored{};
    if(!pbr_material_definition_view(candidate.definition,&authored))return fail(failure(Status::invalid_descriptor));
    AssetTypeId expected[pbr_material_map_count]{};
    // Validate every assigned semantic slot before submitting even the first request.
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto &r=authored.references[i];if(!r.path)continue;
        expected[i]=asset_kind_catalog_find(catalog,r.kind);
        if(!expected[i].index)return fail(failure(Status::unknown_kind,ASSET_INVALID,i));
        if(!asset_type_matches(server,expected[i],expected_tag(i)))return fail(failure(Status::type_mismatch,ASSET_INVALID,i));
    }
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto &r=authored.references[i];if(!r.path)continue;
        const auto requested=schema::asset_reference_request(catalog,reference_property(r),r.path,r.variant,&candidate.leases[i],expected[i]);
        if(requested.status!=Status::ok)return fail({requested,i});
    }
    *out=candidate;return {};
}
PbrMaterialBindingResult pbr_material_binding_read(const PbrMaterialBinding &b,PbrMaterialAsset *out){
    if(!out||!b.catalog||!b.definition)return failure(Status::invalid_lease);
    auto *server=asset_kind_catalog_server(b.catalog);
    AssetInfo info{};
    if(asset_info(server,b.source,&info)!=ASSET_OK||info.pending||info.revision!=b.revision||
       !same_type(info.type,b.source_type)||asset_get(server,b.source,b.source_type)!=b.definition)
        return failure(Status::stale,ASSET_STALE);
    PbrMaterialDefinitionSource authored{};
    if(!pbr_material_definition_view(b.definition,&authored))return failure(Status::invalid_descriptor);
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto &r=authored.references[i];if(!r.path)continue;
        const auto &lease=b.leases[i];
        const auto ready=schema::asset_reference_ready(b.catalog,reference_property(r),r.path,r.variant,lease,nullptr,lease.type);
        if(ready.status!=Status::ok)return {ready,i};
        authored.parameters.*detail::material_handles[i]=lease.handle;
    }
    Material3D verified{};
    if(!render_material_resolve(server,authored.parameters,&verified))return failure(Status::incompatible_payload);
    *out=authored.parameters;return {};
}
AssetStatus pbr_material_binding_release(PbrMaterialBinding *b){
    if(!b)return ASSET_INVALID;
    if(empty_binding(*b))return ASSET_OK;
    auto *server=asset_kind_catalog_server(b->catalog);
    if(!server)return ASSET_INVALID;
    if(!asset_server_can_mutate(server))return ASSET_BUSY;
    AssetStatus result=ASSET_OK;
    for(uint32_t i=pbr_material_map_count;i;--i){
        const auto status=schema::asset_reference_release(b->catalog,&b->leases[i-1]);
        if(result==ASSET_OK&&status!=ASSET_OK)result=status;
    }
    if(b->source.generation){
        const auto status=asset_unpin(server,b->source);
        if(result==ASSET_OK&&status!=ASSET_OK)result=status;
    }
    *b={};return result;
}
}
