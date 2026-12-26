#include "veingine/renderer2d/asset_sources.hpp"
#include "veingine/assets/texture.hpp"
#include "veingine/graphics/asset.hpp"
#include "validation.hpp"

namespace veingine::renderer2d {
namespace {
using namespace schema;
using Status=AssetReferenceStatus;
constexpr uint32_t path_field=0;
constexpr SpriteTextureSource empty_source{};
constexpr Sprite2D default_sprite{};
constexpr Property source_fields[]{
    {"path","Sprite texture",PropertyType::text,offsetof(SpriteTextureSource,path),sizeof(SpriteTextureSource::path),assets::texture_asset_kind},
    {"variant","Asset variant",PropertyType::u64,offsetof(SpriteTextureSource,variant),0}};
#define POINT(key,label,field,axis) {key,label,PropertyType::f32,offsetof(Sprite2D,field)+offsetof(Point2,axis),0}
#define TINT(key,label,index) {key,label,PropertyType::f32,offsetof(Sprite2D,tint)+sizeof(float)*index,0}
static_assert(sizeof(BlendMode)==sizeof(int32_t));
constexpr Property sprite_fields[]{
    POINT("size.x","Width",size,x),POINT("size.y","Height",size,y),
    POINT("anchor.x","Anchor X",anchor,x),POINT("anchor.y","Anchor Y",anchor,y),
    POINT("uv_min.x","Min U",uv_min,x),POINT("uv_min.y","Min V",uv_min,y),
    POINT("uv_max.x","Max U",uv_max,x),POINT("uv_max.y","Max V",uv_max,y),
    TINT("tint.r","Red",0),TINT("tint.g","Green",1),TINT("tint.b","Blue",2),TINT("tint.a","Opacity",3),
    {"order","Painter order",PropertyType::i32,offsetof(Sprite2D,order),0},
    {"blend","Blend mode",PropertyType::i32,offsetof(Sprite2D,blend),0}};
#undef TINT
#undef POINT
bool valid_sprite(const void *value){return value&&detail::sprite_state_valid(*static_cast<const Sprite2D *>(value));}
constexpr Schema source_desc{"sprite_texture","Sprite texture",source_fields,&empty_source,
    {sizeof(SpriteTextureSource),alignof(SpriteTextureSource),ecs::ECS_SPARSE},uint32_t(sizeof(source_fields)/sizeof(*source_fields)),false};
constexpr Schema sprite_desc{"sprite2d","Sprite 2D",sprite_fields,&default_sprite,
    sprite2d_storage,uint32_t(sizeof(sprite_fields)/sizeof(*sprite_fields)),false,valid_sprite};
AssetReferenceResult admit(const assets::AssetKindCatalog *catalog,assets::AssetTypeId expected){
    const auto *server=assets::asset_kind_catalog_server(catalog);
    if(server&&!assets::asset_server_can_mutate(server))return {Status::request_failed,{assets::ASSET_BUSY,0}};
    if(!assets::asset_type_matches(server,expected,graphics::texture_asset_type_tag()))
        return {Status::type_mismatch,{assets::ASSET_INVALID,0}};
    return {};
}
AssetReferenceResult bind_texture(const assets::AssetKindCatalog *catalog,const SpriteTextureSource &source,
    assets::AssetTypeId expected,const AssetReferenceLease &lease,Sprite2D *sprite){
    if(!sprite)return {Status::invalid_descriptor,{assets::ASSET_INVALID,0}};
    const auto result=asset_reference_ready(catalog,source_desc,path_field,&source,source.variant,lease,nullptr,expected);
    if(result.status!=Status::ok)return result;
    if(!detail::sprite_state_valid(*sprite))return {Status::incompatible_payload,{assets::ASSET_INVALID,0}};
    sprite->texture=lease.handle;
    return {};
}
}
const schema::Schema &sprite_texture_source_schema(){return source_desc;}
const schema::Schema &sprite2d_schema(){return sprite_desc;}
schema::AssetReferenceResult sprite_texture_request(const assets::AssetKindCatalog *catalog,
    const SpriteTextureSource &source,assets::AssetTypeId expected,schema::AssetReferenceLease *out){
    const auto result=admit(catalog,expected);
    if(result.status!=Status::ok)return result;
    return schema::asset_reference_request(catalog,source_desc,path_field,&source,source.variant,out,expected);
}
schema::AssetReferenceResult sprite_texture_bind(const assets::AssetKindCatalog *catalog,
    const SpriteTextureSource &source,assets::AssetTypeId expected,const schema::AssetReferenceLease &lease,
    Sprite2D *sprite){
    const auto admission=admit(catalog,expected);
    if(admission.status!=Status::ok)return admission;
    return bind_texture(catalog,source,expected,lease,sprite);
}
schema::AssetReferenceResult sprite_atlas_bind(const assets::AssetKindCatalog *catalog,
    const SpriteTextureSource &source,assets::AssetTypeId texture_type,const schema::AssetReferenceLease &texture,
    const animation::AtlasSource &clip_source,assets::AssetTypeId atlas_type,const schema::AssetReferenceLease &atlas,
    Sprite2D *sprite,animation::AtlasPlayer *player){
    const auto admission=admit(catalog,texture_type);
    if(admission.status!=Status::ok)return admission;
    if(!sprite||!player)return {Status::invalid_descriptor,{assets::ASSET_INVALID,0}};
    Sprite2D next_sprite=*sprite;
    animation::AtlasPlayer next_player=*player;
    const auto texture_result=bind_texture(catalog,source,texture_type,texture,&next_sprite);
    if(texture_result.status!=Status::ok)return texture_result;
    const auto atlas_result=animation::atlas_source_bind(catalog,clip_source,atlas_type,atlas,&next_player);
    if(atlas_result.status!=Status::ok)return atlas_result;
    *sprite=next_sprite;*player=next_player;
    return {};
}
} // namespace veingine::renderer2d
