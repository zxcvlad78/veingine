#include "veingine/renderer3d/material.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/scene/transform.hpp"
#include <math.h>
#include <string.h>
namespace veingine::renderer3d {
using graphics::RenderError;
using graphics::shader_destroy;
using graphics::shader_link_source;

using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

bool lit_program_create(LitProgram *out, RenderError *error) {
    if (!out || out->id)
        return render_fail(error, "invalid lit program");
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
layout(location=2) in vec3 normal;
layout(location=3) in vec3 next_position;
layout(location=4) in vec3 next_normal;
layout(location=5) in mat4 instance_transform;
layout(location=9) in vec2 uv_in;
uniform mat4 view_projection,model,light_matrix;
uniform float frame_mix;
uniform bool instanced;
out vec3 n,tint_vertex,world_position;
out vec2 uv;
out vec4 light_clip;
void main(){
    mat4 transform=instanced?instance_transform:model;
    vec4 world=transform*vec4(mix(position,next_position,frame_mix),1.0);
    gl_Position=view_projection*world;
    n=transpose(inverse(mat3(transform)))*mix(normal,next_normal,frame_mix);
    tint_vertex=color; uv=uv_in; world_position=world.xyz; light_clip=light_matrix*world;
})";
    const char *fs = R"(#version 330 core
in vec3 n,tint_vertex,world_position;
in vec2 uv;
in vec4 light_clip;
uniform sampler2D albedo,shadow_map,orm_map,normal_map,emissive_map,team_mask;
uniform bool textured,has_shadow,pbr_enabled,pbr_encode;
uniform uint pbr_maps;
uniform vec3 eye,pbr_emissive,pbr_team;
uniform vec4 pbr_scalar; // metallic, perceptual roughness, AO, normal scale
uniform float team_strength;
uniform vec4 tint;
uniform vec3 light_direction,light_color,ambient;
uniform float shadow_bias;
uniform int shadow_pcf_radius;
uniform bool hemisphere_enabled;
uniform vec3 environment_up,sky_irradiance,ground_irradiance,rim_color,fog_color;
uniform vec2 rim_settings;
uniform vec3 fog_settings; // density, height falloff, base height
out vec4 fragment;
float visibility(){
    if(!has_shadow || light_clip.w<=0.0) return 1.0;
    vec3 p=light_clip.xyz/light_clip.w*0.5+0.5;
    if(any(lessThan(p,vec3(0.0)))||any(greaterThan(p,vec3(1.0)))) return 1.0;
    if(shadow_pcf_radius==0)
        return p.z-shadow_bias<=texture(shadow_map,p.xy).r?1.0:0.0;
    ivec2 size=textureSize(shadow_map,0), center=ivec2(floor(p.xy*vec2(size)));
    float visible=0.0;
    // Percentage-closer filtering averages *comparisons*, never depths.
    // Outside the shadow map is unshadowed, matching border behavior.
    for(int y=-shadow_pcf_radius;y<=shadow_pcf_radius;++y)
        for(int x=-shadow_pcf_radius;x<=shadow_pcf_radius;++x){
            ivec2 q=center+ivec2(x,y);
            if(any(lessThan(q,ivec2(0)))||any(greaterThanEqual(q,size))) visible+=1.0;
            else visible+=p.z-shadow_bias<=texelFetch(shadow_map,q,0).r?1.0:0.0;
        }
    float side=float(2*shadow_pcf_radius+1);
    return visible/(side*side);
}
// Direct-light metallic-roughness model: GGX NDF, height-correlated
// Smith visibility and Schlick Fresnel, following glTF Appendix B.
const float PI=3.14159265358979323846;
vec3 encode_srgb(vec3 c){
    c=max(c,vec3(0));
    return mix(12.92*c,1.055*pow(c,vec3(1.0/2.4))-0.055,greaterThan(c,vec3(0.0031308)));
}
vec3 safe_normal(vec3 v){
    float m=max(max(abs(v.x),abs(v.y)),abs(v.z));
    if(!(m>0.0)) return vec3(0);
    return normalize(v/m);
}
vec3 surface_normal(vec3 N){
    if((pbr_maps&2u)==0u) return N;
    // Derivative tangent frame avoids requiring a second tangent vertex layout.
    vec3 dp1=dFdx(world_position),dp2=dFdy(world_position);
    vec2 duv1=dFdx(uv),duv2=dFdy(uv);
    float det=duv1.x*duv2.y-duv1.y*duv2.x;
    if(abs(det)<1e-12) return N; // Degenerate UVs have no tangent basis.
    vec3 T=safe_normal((dp1*duv2.y-dp2*duv1.y)*sign(det));
    T=safe_normal(T-N*dot(N,T));
    if(dot(T,T)==0.0) return N;
    vec3 tangent_b=(dp2*duv1.x-dp1*duv2.x)*sign(det);
    vec3 B=cross(N,T)*(dot(cross(N,T),tangent_b)<0.0?-1.0:1.0);
    vec3 nm=texture(normal_map,uv).xyz*2.0-1.0;
    nm.xy*=pbr_scalar.w;
    vec3 mapped=safe_normal(mat3(T,B,N)*safe_normal(nm));
    return dot(mapped,mapped)>0.0?mapped:N;
}
vec3 pbr_light(vec3 base,vec3 N){
    vec3 v=safe_normal(eye-world_position),l=light_direction;
    float NoL=max(dot(N,l),0.0),NoV=max(dot(N,v),0.0);
    vec3 orm=(pbr_maps&1u)!=0u?texture(orm_map,uv).rgb:vec3(1);
    float metallic=pbr_scalar.x*orm.b;
    float rough=max(pbr_scalar.y*orm.g,0.045);
    float ao=pbr_scalar.z*orm.r;
    vec3 emissive=pbr_emissive;
    if((pbr_maps&4u)!=0u) emissive*=texture(emissive_map,uv).rgb;
    if((pbr_maps&8u)!=0u) base*=mix(vec3(1),pbr_team,texture(team_mask,uv).a*team_strength);
    vec3 direct=vec3(0);
    if(NoL>0.0&&NoV>0.0){
        vec3 h=safe_normal(v+l);
        float NoH=max(dot(N,h),0.0),VoH=clamp(dot(v,h),0.0,1.0);
        float a=rough*rough,a2=a*a;
        float denom=NoH*NoH*(a2-1.0)+1.0;
        float D=a2/(PI*denom*denom);
        float ggxV=NoL*sqrt(NoV*NoV*(1.0-a2)+a2);
        float ggxL=NoV*sqrt(NoL*NoL*(1.0-a2)+a2);
        float Vis=0.5/max(ggxV+ggxL,1e-7);
        vec3 F0=mix(vec3(0.04),base,metallic);
        float f=1.0-VoH,f2=f*f;
        vec3 F=F0+(1.0-F0)*f2*f2*f;
        vec3 diffuse=(1.0-F)*(1.0-metallic)*base/PI;
        direct=(diffuse+D*Vis*F)*light_color*NoL*visibility();
    }
    // Ambient is a caller-provided approximation of indirect diffuse light;
    // AO affects only this contribution, not direct light or emission.
    vec3 indirect=ambient;
    if(hemisphere_enabled)
        indirect+=mix(ground_irradiance,sky_irradiance,clamp(dot(N,environment_up)*0.5+0.5,0.0,1.0));
    // Rim is authored stylization, not a second physically based light.
    float rim=rim_settings.x>0.0?rim_settings.x*pow(1.0-clamp(dot(N,v),0.0,1.0),rim_settings.y):0.0;
    return direct+indirect*base*(1.0-metallic)*ao+emissive+rim_color*rim;
}
vec3 apply_fog(vec3 color){
    if(fog_settings.x<=0.0) return color;
    float dist=length(world_position-eye);
    if(!(dist>0.0)) return color;
    // Analytic optical depth for rho(h)=density*exp(-falloff*(h-base)).
    // Integrate along the entire straight eye-to-fragment ray, including rays
    // traveling upward/downward. The small-x series is the horizontal limit.
    float h0=dot(eye,environment_up)-fog_settings.z;
    float h1=dot(world_position,environment_up)-fog_settings.z;
    float x=fog_settings.y*abs(h1-h0);
    float ratio=x<0.001?1.0-x*0.5+x*x/6.0:(1.0-exp(-x))/x;
    float log_tau=log(fog_settings.x)+log(dist)-fog_settings.y*min(h0,h1)+log(ratio);
    // exp(-80) is effectively opaque for float output. Log space avoids
    // overflow for dense low-altitude fog without discontinuous distance clamps.
    float tau=exp(clamp(log_tau,-80.0,log(80.0)));
    return mix(fog_color,color,exp(-tau));
}
void main(){
    vec4 sample_color=textured?texture(albedo,uv):vec4(1.0);
    if(!pbr_enabled){
        vec4 base=tint*vec4(tint_vertex,1.0)*sample_color;
        float nn=length(n);
        float ndl=nn>0.0?max(0.0,dot(n/nn,light_direction)):0.0;
        fragment=vec4(base.rgb*(ambient+light_color*ndl*visibility()),base.a);
        return;
    }
    vec4 base=tint*vec4(tint_vertex,1.0)*sample_color;
    vec3 color=apply_fog(pbr_light(clamp(base.rgb,vec3(0),vec3(1)),surface_normal(safe_normal(n))));
    fragment=vec4(pbr_encode?encode_srgb(color):color,base.a);
})";
    LitProgram p{};
    if (!shader_link_source(vs, fs, &p.id, error))
        return false;
    p.view = glGetUniformLocation(p.id, "view_projection");
    p.model = glGetUniformLocation(p.id, "model");
    p.frame_mix = glGetUniformLocation(p.id, "frame_mix");
    p.instanced = glGetUniformLocation(p.id, "instanced");
    p.texture = glGetUniformLocation(p.id, "albedo");
    p.textured = glGetUniformLocation(p.id, "textured");
    p.tint = glGetUniformLocation(p.id, "tint");
    p.light_direction = glGetUniformLocation(p.id, "light_direction");
    p.light_color = glGetUniformLocation(p.id, "light_color");
    p.ambient = glGetUniformLocation(p.id, "ambient");
    p.shadow_map = glGetUniformLocation(p.id, "shadow_map");
    p.has_shadow = glGetUniformLocation(p.id, "has_shadow");
    p.light_matrix = glGetUniformLocation(p.id, "light_matrix");
    p.shadow_bias = glGetUniformLocation(p.id, "shadow_bias");
    p.pbr_enabled = glGetUniformLocation(p.id, "pbr_enabled");
    p.pbr_encode = glGetUniformLocation(p.id, "pbr_encode");
    p.eye = glGetUniformLocation(p.id, "eye");
    p.pbr_scalar = glGetUniformLocation(p.id, "pbr_scalar");
    p.pbr_emissive = glGetUniformLocation(p.id, "pbr_emissive");
    p.pbr_team = glGetUniformLocation(p.id, "pbr_team");
    p.team_strength = glGetUniformLocation(p.id, "team_strength");
    p.pbr_maps = glGetUniformLocation(p.id, "pbr_maps");
    p.orm = glGetUniformLocation(p.id, "orm_map");
    p.normal_map = glGetUniformLocation(p.id, "normal_map");
    p.emissive_map = glGetUniformLocation(p.id, "emissive_map");
    p.team_mask = glGetUniformLocation(p.id, "team_mask");
    p.hemisphere = glGetUniformLocation(p.id, "hemisphere_enabled");
    p.environment_up = glGetUniformLocation(p.id, "environment_up");
    p.sky = glGetUniformLocation(p.id, "sky_irradiance");
    p.ground = glGetUniformLocation(p.id, "ground_irradiance");
    p.rim_color = glGetUniformLocation(p.id, "rim_color");
    p.rim_settings = glGetUniformLocation(p.id, "rim_settings");
    p.fog_color = glGetUniformLocation(p.id, "fog_color");
    p.fog_settings = glGetUniformLocation(p.id, "fog_settings");
    p.shadow_pcf_radius = glGetUniformLocation(p.id, "shadow_pcf_radius");
    const bool uniforms_ok = gl_ok(error, "lit program uniforms");
    if (!uniforms_ok || p.view < 0 || p.model < 0 || p.frame_mix < 0 || p.instanced < 0 || p.texture < 0 ||
        p.textured < 0 || p.tint < 0 || p.light_direction < 0 || p.light_color < 0 || p.ambient < 0 ||
        p.shadow_map < 0 || p.has_shadow < 0 || p.light_matrix < 0 || p.shadow_bias < 0 ||
        p.pbr_enabled < 0 || p.pbr_encode < 0 || p.eye < 0 || p.pbr_scalar < 0 || p.pbr_emissive < 0 ||
        p.pbr_team < 0 || p.team_strength < 0 || p.pbr_maps < 0 || p.orm < 0 || p.normal_map < 0 ||
        p.emissive_map < 0 || p.team_mask < 0 || p.hemisphere < 0 || p.environment_up < 0 || p.sky < 0 ||
        p.ground < 0 || p.rim_color < 0 || p.rim_settings < 0 || p.fog_color < 0 || p.fog_settings < 0 ||
        p.shadow_pcf_radius < 0) {
        if (uniforms_ok)
            render_fail(error, "lit shader missing uniforms");
        lit_program_destroy(&p);
        return false;
    }
    *out = p;
    return true;
}
void lit_program_destroy(LitProgram *p) {
    if (p) {
        shader_destroy(&p->id);
        *p = {};
    }
}
static bool finite_array(const float *p, size_t count) {
    if (!p)
        return false;
    for (size_t i = 0; i < count; ++i)
        if (!isfinite(p[i]))
            return false;
    return true;
}
static bool unit_interval(float x) { return isfinite(x) && x >= 0 && x <= 1; }
bool environment_light_valid(const EnvironmentLight &e) {
    if (!finite_array(e.up, 3) || (e.up[0] == 0 && e.up[1] == 0 && e.up[2] == 0) ||
        !isfinite(e.rim_strength) || e.rim_strength < 0 || !isfinite(e.rim_power) || e.rim_power <= 0 ||
        !isfinite(e.fog_density) || e.fog_density < 0 || !isfinite(e.fog_height_falloff) ||
        e.fog_height_falloff < 0 || !isfinite(e.fog_base_height))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(e.sky[i]) || e.sky[i] < 0 || !isfinite(e.ground[i]) || e.ground[i] < 0 ||
            !isfinite(e.rim_color[i]) || e.rim_color[i] < 0 || !isfinite(e.fog_color[i]) ||
            e.fog_color[i] < 0)
            return false;
    return true;
}
bool pbr_factors_valid(const PbrFactors &p) {
    if (!unit_interval(p.metallic) || !unit_interval(p.roughness) || !unit_interval(p.ao) ||
        !unit_interval(p.team_strength) || !isfinite(p.normal_scale) || p.normal_scale < 0)
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!unit_interval(p.team_color[i]) || !isfinite(p.emissive[i]) || p.emissive[i] < 0)
            return false;
    return true;
}
namespace {
constexpr uint32_t material_descriptor_version = 1;
constexpr size_t material_descriptor_size = (2 + 8 + 5 * 4) * sizeof(uint32_t);
PbrFactors asset_factors(const PbrMaterialAsset &m) {
    PbrFactors p{};
    p.enabled = true;
    p.encode_srgb = m.encode_srgb;
    p.metallic = m.metallic;
    p.roughness = m.roughness;
    p.ao = m.ao;
    p.normal_scale = m.normal_scale;
    p.team_strength = m.team_strength;
    memcpy(p.emissive, m.emissive, sizeof(p.emissive));
    return p;
}
bool valid_asset(const PbrMaterialAsset &m) {
    if (!pbr_factors_valid(asset_factors(m)))
        return false;
    const assets::AssetHandle handles[]{m.albedo, m.orm, m.normal, m.emissive_map, m.team_mask};
    for (const auto &h : handles)
        if (h.generation && !h.owner)
            return false;
    return true;
}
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
assets::AssetError decode_material(const assets::AssetInput &in, assets::AssetArena *arena, void *,
                                   void **out) {
    if (!in.bytes || !out || in.size != material_descriptor_size ||
        assets::read_u32_le(in.bytes) != material_descriptor_version || assets::read_u32_le(in.bytes + 4) > 1)
        return {assets::ASSET_DECODE, 0};
    PbrMaterialAsset m{};
    m.encode_srgb = assets::read_u32_le(in.bytes + 4) != 0;
    float *scalars[]{&m.metallic,      &m.roughness,   &m.ao,          &m.normal_scale,
                     &m.team_strength, &m.emissive[0], &m.emissive[1], &m.emissive[2]};
    const uint8_t *p = in.bytes + 8;
    for (auto *value : scalars) {
        *value = assets::read_f32_le(p);
        p += 4;
    }
    assets::AssetHandle *handles[]{&m.albedo, &m.orm, &m.normal, &m.emissive_map, &m.team_mask};
    for (auto *handle : handles) {
        *handle = decode_handle(p);
        p += 16;
        if (!handle->generation && (handle->owner || handle->slot))
            return {assets::ASSET_DECODE, 0};
    }
    if (!valid_asset(m))
        return {assets::ASSET_DECODE, 0};
    auto *data =
        static_cast<PbrMaterialAsset *>(assets::asset_allocate(arena, sizeof(m), alignof(PbrMaterialAsset)));
    if (!data) {
        const auto status = assets::asset_allocation_status(arena);
        return {status == assets::ASSET_OK ? assets::ASSET_INVALID : status, 0};
    }
    *data = m;
    *out = data;
    return {assets::ASSET_OK, 0};
}
} // namespace
const void *pbr_material_asset_type_tag() {
    static uint8_t tag{};
    return &tag;
}
assets::AssetLoader pbr_material_asset_loader() {
    return {decode_material, nullptr, nullptr, nullptr, pbr_material_asset_type_tag()};
}
size_t pbr_material_asset_size() { return material_descriptor_size; }
bool pbr_material_asset_encode(void *output, size_t capacity, const PbrMaterialAsset &m) {
    if (!output || capacity < material_descriptor_size || !valid_asset(m))
        return false;
    auto *p = static_cast<uint8_t *>(output);
    assets::write_u32_le(p, material_descriptor_version);
    assets::write_u32_le(p + 4, m.encode_srgb ? 1 : 0);
    p += 8;
    const float scalars[]{m.metallic,      m.roughness,   m.ao,          m.normal_scale,
                          m.team_strength, m.emissive[0], m.emissive[1], m.emissive[2]};
    for (float value : scalars) {
        assets::write_f32_le(p, value);
        p += 4;
    }
    const assets::AssetHandle handles[]{m.albedo, m.orm, m.normal, m.emissive_map, m.team_mask};
    for (const auto &handle : handles) {
        encode_handle(p, handle);
        p += 16;
    }
    return true;
}
bool lit_draw(const LitProgram &p, const Mesh3D &mesh, const Material3D &material,
              const DirectionalLightParams &light, const DirectionalShadow *shadow, const float view[16],
              const float model[16], float frame_mix, bool instanced, RenderError *e,
              const float camera_position[3]) {
    if (!p.id || !mesh.vao || !mesh.layout_valid ||
        (material.albedo && (!material.albedo->id || !mesh.textured)) || !finite_array(view, 16) ||
        !finite_array(model, 16) || !finite_array(material.tint, 4) || !finite_array(light.direction, 3) ||
        !finite_array(light.color, 3) || !finite_array(light.ambient, 3) || !isfinite(frame_mix) ||
        frame_mix < 0 || frame_mix > 1)
        return render_fail(e, "invalid lit draw");
    const auto &pbr = material.pbr;
    const graphics::Texture *maps[]{material.orm, material.normal, material.emissive_map, material.team_mask};
    for (const auto *map : maps)
        if (map && (!pbr.enabled || !map->id || !mesh.textured))
            return render_fail(e, "invalid PBR texture");
    if (pbr.enabled) {
        using graphics::TextureFormat;
        if ((material.albedo && material.albedo->format != TextureFormat::srgb8_alpha8) ||
            (material.emissive_map && material.emissive_map->format != TextureFormat::srgb8_alpha8) ||
            (material.orm && material.orm->format != TextureFormat::rgba8) ||
            (material.normal && material.normal->format != TextureFormat::rgba8) ||
            (material.team_mask && material.team_mask->format != TextureFormat::mask8 &&
             material.team_mask->format != TextureFormat::rgba8))
            return render_fail(e, "incorrect PBR texture color space");
        if (!pbr_factors_valid(pbr) || !finite_array(camera_position, 3) ||
            !environment_light_valid(light.environment))
            return render_fail(e, "invalid PBR factors or camera");
        for (float channel : material.tint)
            if (!unit_interval(channel))
                return render_fail(e, "invalid PBR base color factor");
        for (unsigned i = 0; i < 3; ++i)
            if (light.color[i] < 0 || light.ambient[i] < 0)
                return render_fail(e, "negative PBR light radiance");
    }
    if (!instanced) {
        scene::Matrix4 transform{};
        memcpy(transform.values, model, sizeof(transform.values));
        if (!scene::matrix_invertible(transform))
            return render_fail(e, "lit draw model must be nonsingular affine");
    }
    if (shadow && (!shadow->target || !shadow->target->depth || !finite_array(shadow->view_projection, 16) ||
                   !isfinite(shadow->bias) || shadow->bias < 0 || shadow->pcf_radius > 4))
        return render_fail(e, "invalid shadow");
    const float length = hypotf(hypotf(light.direction[0], light.direction[1]), light.direction[2]);
    if (length <= 0 || !isfinite(length))
        return render_fail(e, "invalid direction");
    if (!gl_begin(e))
        return false;
    glUseProgram(p.id);
    glUniformMatrix4fv(p.view, 1, GL_FALSE, view);
    glUniformMatrix4fv(p.model, 1, GL_FALSE, model);
    glUniform1f(p.frame_mix, frame_mix);
    glUniform1i(p.instanced, instanced);
    glUniform4fv(p.tint, 1, material.tint);
    glUniform3f(p.light_direction, light.direction[0] / length, light.direction[1] / length,
                light.direction[2] / length);
    glUniform3fv(p.light_color, 1, light.color);
    glUniform3fv(p.ambient, 1, light.ambient);
    glUniform1i(p.textured, material.albedo != nullptr);
    glUniform1i(p.texture, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, material.albedo ? material.albedo->id : 0);
    glUniform1i(p.has_shadow, shadow != nullptr);
    glUniform1i(p.shadow_map, 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, shadow ? shadow->target->depth : 0);
    if (shadow) {
        glUniformMatrix4fv(p.light_matrix, 1, GL_FALSE, shadow->view_projection);
        glUniform1f(p.shadow_bias, shadow->bias);
        glUniform1i(p.shadow_pcf_radius, static_cast<int>(shadow->pcf_radius));
    }
    glUniform1i(p.pbr_enabled, pbr.enabled);
    if (pbr.enabled) {
        glUniform1i(p.pbr_encode, pbr.encode_srgb);
        glUniform3fv(p.eye, 1, camera_position);
        glUniform4f(p.pbr_scalar, pbr.metallic, pbr.roughness, pbr.ao, pbr.normal_scale);
        glUniform3fv(p.pbr_emissive, 1, pbr.emissive);
        glUniform3fv(p.pbr_team, 1, pbr.team_color);
        glUniform1f(p.team_strength, pbr.team_strength);
        const auto &environment = light.environment;
        const double up_length =
            hypot(hypot(double(environment.up[0]), double(environment.up[1])), double(environment.up[2]));
        glUniform1i(p.hemisphere, environment.hemisphere);
        glUniform3f(p.environment_up, float(environment.up[0] / up_length),
                    float(environment.up[1] / up_length), float(environment.up[2] / up_length));
        glUniform3fv(p.sky, 1, environment.sky);
        glUniform3fv(p.ground, 1, environment.ground);
        glUniform3fv(p.rim_color, 1, environment.rim_color);
        glUniform2f(p.rim_settings, environment.rim_strength, environment.rim_power);
        glUniform3fv(p.fog_color, 1, environment.fog_color);
        glUniform3f(p.fog_settings, environment.fog_density, environment.fog_height_falloff,
                    environment.fog_base_height);
        const int uniforms[]{p.orm, p.normal_map, p.emissive_map, p.team_mask};
        uint32_t flags = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const unsigned unit = i + 2;
            if (maps[i])
                flags |= 1u << i;
            glUniform1i(uniforms[i], unit);
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, maps[i] ? maps[i]->id : 0);
        }
        glUniform1ui(p.pbr_maps, flags);
    } else {
        // Sampler uniforms must not alias different sampler types; all maps are
        // sampler2D and unused when legacy is selected.
        glUniform1ui(p.pbr_maps, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    if (instanced)
        mesh_draw_instances(mesh, Primitive::triangles);
    else
        mesh_draw(mesh, Primitive::triangles);
    return gl_ok(e, "lit draw");
}
} // namespace veingine::renderer3d
