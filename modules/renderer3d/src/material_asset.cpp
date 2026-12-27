#include "material_codec.hpp"
#include "veingine/assets/binary.hpp"
#include <string.h>
namespace veingine::renderer3d {
namespace {
constexpr uint32_t material_descriptor_opaque_version = 6;
constexpr uint32_t material_descriptor_blend_version = 7;
constexpr uint32_t material_double_sided_bit = 1u,material_alpha_blend_bit = 2u;
void encode_handle(uint8_t *p, assets::AssetHandle h) {
    if (!h.generation)
        h = {};
    assets::write_u32_le(p, uint32_t(h.owner));
    assets::write_u32_le(p + 4, uint32_t(h.owner >> 32));
    assets::write_u32_le(p + 8, h.slot);
    assets::write_u32_le(p + 12, h.generation);
}
assets::AssetHandle decode_handle(const uint8_t *p) {
    return {uint64_t(assets::read_u32_le(p)) | (uint64_t(assets::read_u32_le(p + 4)) << 32),
            assets::read_u32_le(p + 8), assets::read_u32_le(p + 12)};
}

bool valid_asset(const PbrMaterialAsset &m){
    uint32_t presence=0;
    for(uint32_t i=0;i<pbr_material_map_count;++i){
        const auto h=m.*detail::material_handles[i];
        if(h.generation){
            if(!h.owner)return false;
            presence|=uint32_t(1)<<i;
        }
    }
    return detail::material_parameters_valid(m,presence);
}
assets::AssetError decode_material(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!in.bytes||!out||in.size!=detail::material_runtime_bytes)return {assets::ASSET_DECODE,0};
    PbrMaterialAsset m{};
    if(!detail::material_read_factors(in.bytes,in.bytes+detail::material_prefix_bytes+detail::material_handle_bytes,m))
        return {assets::ASSET_DECODE,0};
    const auto *p=in.bytes+detail::material_prefix_bytes;
    for(auto field:detail::material_handles){
        auto &h=m.*field;
        h=decode_handle(p);p+=16;
        if(!h.generation&&(h.owner||h.slot))return {assets::ASSET_DECODE,0};
    }
    if(!valid_asset(m))return {assets::ASSET_DECODE,0};
    auto *data=static_cast<PbrMaterialAsset *>(assets::asset_allocate(arena,sizeof(m),alignof(PbrMaterialAsset)));
    if(!data){const auto status=assets::asset_allocation_status(arena);return {status==assets::ASSET_OK?assets::ASSET_INVALID:status,0};}
    *data=m;*out=data;return {assets::ASSET_OK,0};
}
}
PbrFactors detail::material_draw_factors(const PbrMaterialAsset &m) {
    PbrFactors p{};
    p.enabled = true;
    p.encode_srgb = m.encode_srgb;
    p.metallic = m.metallic;
    p.roughness = m.roughness;
    p.ao = m.ao;
    p.normal_scale = m.normal_scale;
    p.team_strength = m.team_strength;
    p.alpha_cutoff = m.alpha_cutoff;
    p.double_sided = m.double_sided;
    p.alpha_blend = m.alpha_blend;
    p.environment_specular=m.environment_specular;
    memcpy(p.emissive, m.emissive, sizeof(p.emissive));
    return p;
}
bool detail::material_parameters_valid(const PbrMaterialAsset &m,uint32_t presence){
    const auto has=[&](PbrMaterialMap role){return (presence&map_bit(role))!=0;};
    using Map=PbrMaterialMap;
    if(!pbr_factors_valid(material_draw_factors(m))||!pbr_layer_blend_valid(m.layer_blend)||
       !pbr_normal_motion_valid(m.normal_motion)||!pbr_bend_valid(m.bend)||
       (m.normal_motion.scale_a>0&&(!has(Map::normal)||m.layer_blend.enabled))||
       (m.layer_blend.enabled&&(m.alpha_cutoff>0||m.alpha_blend))||
       (!m.layer_blend.enabled&&m.layer_blend.control_strength>0)||
       (has(Map::layer_control)!=(m.layer_blend.enabled&&m.layer_blend.control_strength>0)))return false;
    const bool arrays=has(Map::layer_albedo)||has(Map::layer_orm)||has(Map::layer_normal);
    return m.layer_blend.enabled?
        has(Map::layer_albedo)&&has(Map::layer_orm)&&has(Map::layer_normal)&&
        !has(Map::albedo)&&!has(Map::orm)&&!has(Map::normal):!arrays;
}
bool detail::material_read_factors(const uint8_t *prefix,const uint8_t *tail,PbrMaterialAsset &m){
    if(assets::read_u32_le(prefix+4)>1)return false;
    const uint32_t version=assets::read_u32_le(prefix),flags=assets::read_u32_le(prefix+8);
    if((version!=material_descriptor_opaque_version&&version!=material_descriptor_blend_version)||
       (flags&~(material_double_sided_bit|material_alpha_blend_bit))||
       (version==material_descriptor_opaque_version&&(flags&material_alpha_blend_bit)))
        return false;
    m.encode_srgb = assets::read_u32_le(prefix + 4) != 0;
    m.double_sided = (flags&material_double_sided_bit)!=0;
    m.alpha_blend = (flags&material_alpha_blend_bit)!=0;
    float *scalars[]{&m.metallic,    &m.roughness,   &m.ao,          &m.normal_scale, &m.team_strength,
                     &m.emissive[0], &m.emissive[1], &m.emissive[2], &m.alpha_cutoff};
    const uint8_t *p = prefix + 12;
    for (auto *value : scalars) {
        *value = assets::read_f32_le(p);
        p += 4;
    }
    p=tail;
    auto &b = m.layer_blend;
    const uint32_t enabled = assets::read_u32_le(p), world_uv = assets::read_u32_le(p + 4);
    if (enabled > 1 || world_uv > 1)
        return false;
    b.enabled = enabled != 0;
    b.world_uv = world_uv != 0;
    b.fallback_layer = assets::read_u32_le(p + 8);
    p += 12;
    float *blend_values[]{&b.relief_width,      &b.relief_strength,   &b.noise_frequency,
                          &b.noise_strength,    &b.macro_frequency,   &b.macro_strength,
                          &b.control_origin[0], &b.control_origin[1], &b.control_extent[0],
                          &b.control_extent[1], &b.control_strength};
    for (auto *value : blend_values) {
        *value = assets::read_f32_le(p);
        p += 4;
    }
    for (auto &layer : b.layers) {
        float *values[]{&layer.height_min, &layer.height_max,  &layer.height_width, &layer.slope_min,
                        &layer.slope_max,  &layer.slope_width, &layer.uv_scale,     &layer.weight};
        for (auto *value : values) {
            *value = assets::read_f32_le(p);
            p += 4;
        }
    }
    float *motion[]{&m.normal_motion.scale_a,&m.normal_motion.scale_b,&m.normal_motion.rate_a[0],&m.normal_motion.rate_a[1],
        &m.normal_motion.rate_b[0],&m.normal_motion.rate_b[1],&m.normal_motion.mix,&m.environment_specular};
    for(auto *v:motion){*v=assets::read_f32_le(p);p+=4;}
    float *bend[]{&m.bend.amplitude,&m.bend.base_height,&m.bend.height,&m.bend.frequency,&m.bend.rate,
                  &m.bend.direction[0],&m.bend.direction[1]};
    for(auto *v:bend){*v=assets::read_f32_le(p);p+=4;}
    b.patch_mask=assets::read_u32_le(p);b.patch_seed=assets::read_u32_le(p+4);
    b.patch_metres=assets::read_f32_le(p+8);b.patch_overlap=assets::read_f32_le(p+12);
    return true;
}
void detail::material_write_factors(uint8_t *prefix,uint8_t *tail,const PbrMaterialAsset &m){
    auto *p=prefix;
    assets::write_u32_le(p,m.alpha_blend?material_descriptor_blend_version:material_descriptor_opaque_version);
    assets::write_u32_le(p + 4, m.encode_srgb ? 1 : 0);
    assets::write_u32_le(p+8,(m.double_sided?material_double_sided_bit:0u)|(m.alpha_blend?material_alpha_blend_bit:0u));
    p += 12;
    const float scalars[]{m.metallic,    m.roughness,   m.ao,          m.normal_scale, m.team_strength,
                          m.emissive[0], m.emissive[1], m.emissive[2], m.alpha_cutoff};
    for (float value : scalars) {
        assets::write_f32_le(p, value);
        p += 4;
    }
    p=tail;
    const auto &b = m.layer_blend;
    assets::write_u32_le(p, b.enabled ? 1 : 0);
    assets::write_u32_le(p + 4, b.world_uv ? 1 : 0);
    assets::write_u32_le(p + 8, b.fallback_layer);
    p += 12;
    const float blend_values[]{b.relief_width,      b.relief_strength,   b.noise_frequency,
                               b.noise_strength,    b.macro_frequency,   b.macro_strength,
                               b.control_origin[0], b.control_origin[1], b.control_extent[0],
                               b.control_extent[1], b.control_strength};
    for (float value : blend_values) {
        assets::write_f32_le(p, value);
        p += 4;
    }
    for (const auto &layer : b.layers) {
        const float values[]{layer.height_min, layer.height_max,  layer.height_width, layer.slope_min,
                             layer.slope_max,  layer.slope_width, layer.uv_scale,     layer.weight};
        for (float value : values) {
            assets::write_f32_le(p, value);
            p += 4;
        }
    }
    const float motion[]{m.normal_motion.scale_a,m.normal_motion.scale_b,m.normal_motion.rate_a[0],m.normal_motion.rate_a[1],
        m.normal_motion.rate_b[0],m.normal_motion.rate_b[1],m.normal_motion.mix,m.environment_specular};
    for(float v:motion){assets::write_f32_le(p,v);p+=4;}
    const float bend[]{m.bend.amplitude,m.bend.base_height,m.bend.height,m.bend.frequency,m.bend.rate,
                       m.bend.direction[0],m.bend.direction[1]};
    for(float v:bend){assets::write_f32_le(p,v);p+=4;}
    assets::write_u32_le(p,b.patch_mask);assets::write_u32_le(p+4,b.patch_seed);
    assets::write_f32_le(p+8,b.patch_metres);assets::write_f32_le(p+12,b.patch_overlap);
}
const void *pbr_material_asset_type_tag(){static uint8_t tag{};return &tag;}
assets::AssetLoader pbr_material_asset_loader(){return {decode_material,nullptr,nullptr,nullptr,pbr_material_asset_type_tag()};}
size_t pbr_material_asset_size(){return detail::material_runtime_bytes;}
bool pbr_material_asset_encode(void *output,size_t capacity,const PbrMaterialAsset &m){
    if(!output||capacity<detail::material_runtime_bytes||!valid_asset(m))return false;
    auto *p=static_cast<uint8_t *>(output);
    detail::material_write_factors(p,p+detail::material_prefix_bytes+detail::material_handle_bytes,m);
    p+=detail::material_prefix_bytes;
    for(auto field:detail::material_handles){encode_handle(p,m.*field);p+=16;}
    return true;
}
}
