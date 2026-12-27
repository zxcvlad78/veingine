#include "veingine/renderer3d/material.hpp"
#include "bend_shader.hpp"
#include "lit_pass.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/scene/transform.hpp"
#include <float.h>
#include <math.h>
#include <string.h>
namespace veingine::renderer3d {
using graphics::RenderError;
using graphics::shader_destroy;
using graphics::shader_link_source;

using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

namespace detail {
namespace {
AlphaBlendApi alpha_blend_api(){
    // GLEW's experimental loader exposes resolvable symbols even when the
    // current context does not advertise their version or extension.
    GLint major{};glGetIntegerv(GL_MAJOR_VERSION,&major);
    if(major>=4&&glBlendEquationSeparatei&&glBlendFuncSeparatei)return AlphaBlendApi::core;
    if(glBlendEquationSeparateiARB&&glBlendFuncSeparateiARB&&glewGetExtension("GL_ARB_draw_buffers_blend"))
        return AlphaBlendApi::arb;
    return AlphaBlendApi::shared;
}
void alpha_equation(AlphaBlendApi api,GLenum rgb,GLenum a){
    if(api==AlphaBlendApi::core)glBlendEquationSeparatei(0,rgb,a);
    else if(api==AlphaBlendApi::arb)glBlendEquationSeparateiARB(0,rgb,a);
    else glBlendEquationSeparate(rgb,a);
}
void alpha_factors(AlphaBlendApi api,GLenum sr,GLenum dr,GLenum sa,GLenum da){
    if(api==AlphaBlendApi::core)glBlendFuncSeparatei(0,sr,dr,sa,da);
    else if(api==AlphaBlendApi::arb)glBlendFuncSeparateiARB(0,sr,dr,sa,da);
    else glBlendFuncSeparate(sr,dr,sa,da);
}
} // namespace
static void alpha_blend_begin(AlphaBlendState &s){
    if(s.active)return;
    s.active=true;s.api=alpha_blend_api();
    s.blend=glIsEnabledi(GL_BLEND,0);s.depth=glIsEnabled(GL_DEPTH_TEST);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&s.write);
    // glGetIntegerv returns buffer-zero factors for both shared and indexed state.
    glGetIntegerv(GL_BLEND_SRC_RGB,&s.src_rgb);glGetIntegerv(GL_BLEND_DST_RGB,&s.dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&s.src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&s.dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&s.eq_rgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&s.eq_a);
    glEnablei(GL_BLEND,0);glEnable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
    alpha_equation(s.api,GL_FUNC_ADD,GL_FUNC_ADD);
    alpha_factors(s.api,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
}
bool alpha_blend_end(AlphaBlendState &s,RenderError *error){
    if(!s.active)return true;
    alpha_factors(s.api,GLenum(s.src_rgb),GLenum(s.dst_rgb),GLenum(s.src_a),GLenum(s.dst_a));
    alpha_equation(s.api,GLenum(s.eq_rgb),GLenum(s.eq_a));glDepthMask(s.write);
    if(!s.blend)glDisablei(GL_BLEND,0);
    if(!s.depth)glDisable(GL_DEPTH_TEST);
    s.active=false;
    return gl_ok(error,"alpha blend state restore");
}
} // namespace detail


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
layout(location=10) in uvec4 joints;
layout(location=11) in vec4 weights;
layout(location=12) in uvec2 skin_offsets;
layout(location=13) in float skin_mix;
layout(location=14) in vec4 instance_tint;
layout(location=15) in vec3 instance_team;
uniform samplerBuffer skin_palette;
uniform bool skin_enabled;
uniform mat4 view_projection,model,light_matrix;
uniform float frame_mix;
uniform bool instanced;
out vec3 n,tint_vertex,world_position;
out vec2 uv;
out vec4 light_clip;
flat out vec4 appearance_tint;
flat out vec3 appearance_team;
)" VEIN_BEND_GLSL R"(
void main(){
    mat4 transform=instanced?instance_transform:model;
    vec3 local_position=mix(position,next_position,frame_mix);
    vec3 local_normal=mix(normal,next_normal,frame_mix);
    if(skin_enabled){
        vec4 rows[3]=vec4[3](vec4(0),vec4(0),vec4(0));
        for(int j=0;j<4;++j){
            if(weights[j]==0.0) continue;
            uint first=skin_offsets.x+joints[j]*3u;
            uint second=skin_offsets.y+joints[j]*3u;
            for(uint r=0u;r<3u;++r)
                rows[r]+=weights[j]*mix(texelFetch(skin_palette,int(first+r)),
                                       texelFetch(skin_palette,int(second+r)),skin_mix);
        }
        local_position=vec3(dot(rows[0],vec4(position,1)),dot(rows[1],vec4(position,1)),
                            dot(rows[2],vec4(position,1)));
        local_normal=transpose(mat3(rows[0].xyz,rows[1].xyz,rows[2].xyz))*normal;
    }
    vec2 bend_gradient;
    local_position+=bend_offset(transform,local_position.y,bend_gradient);
    local_normal.y-=dot(local_normal.xz,bend_gradient);
    vec4 world=transform*vec4(local_position,1.0);
    gl_Position=view_projection*world;
    n=transpose(inverse(mat3(transform)))*local_normal;
    tint_vertex=color; uv=uv_in; world_position=world.xyz; light_clip=light_matrix*world;
    appearance_tint=instance_tint;appearance_team=instance_team;
})";
    const char *fs = R"(#version 330 core
in vec3 n,tint_vertex,world_position;
in vec2 uv;
in vec4 light_clip;
flat in vec4 appearance_tint;
flat in vec3 appearance_team;
uniform bool instance_appearance;
uniform sampler2D albedo,shadow_map,orm_map,normal_map,emissive_map,team_mask;
uniform bool textured,has_shadow,pbr_enabled,pbr_encode,pbr_double_sided;
uniform float pbr_alpha_cutoff;
uniform uint pbr_maps;
uniform vec3 eye,pbr_emissive,pbr_team,ortho_to_eye; // zero = perspective
uniform vec4 pbr_scalar; // metallic, perceptual roughness, AO, normal scale
uniform float team_strength;
uniform vec4 normal_motion; // two repeat scales, layer mix, environment specular
uniform vec4 normal_phase; // wrapped UV phases for each layer
uniform vec4 tint;
uniform vec3 light_direction,light_color,ambient;
uniform float shadow_bias;
uniform bool shadow_receiver_plane;
uniform vec2 shadow_receiver_params[4]; // normalized world bias, bounded correction
uniform int shadow_pcf_radius,cascade_count;
uniform mat4 cascade_matrices[4],light_matrix;
uniform float cascade_far[4],cascade_near;
uniform vec2 cascade_blend[4];
uniform vec3 cascade_eye,cascade_forward;
uniform bool hemisphere_enabled;
uniform vec3 environment_up,sky_irradiance,ground_irradiance,rim_color,fog_color;
uniform vec2 rim_settings;
uniform vec3 fog_settings; // density, height falloff, base height
uniform bool layer_enabled;
uniform ivec2 layer_mode; // world_uv, fallback index
uniform vec4 layer_height[4]; // min,max,width,weight
uniform vec4 layer_slope[4]; // min,max,width,uv_scale
uniform vec4 layer_settings; // relief_width,strength,noise_frequency,strength
uniform vec2 layer_macro; // frequency,strength
uniform vec2 layer_patch; // inverse patch size, one-sided normalized overlap
uniform uint layer_patch_mask,layer_patch_seed;
uniform sampler2DArray layer_albedo,layer_orm,layer_normal;
uniform sampler2D layer_control;
uniform vec4 control_bounds; // world XZ origin, extent
uniform float control_strength;
out vec4 fragment;
// Exact local receiver triangle plane in projected coordinates. Derivatives
// are taken before any nonuniform control flow/discard, then transformed using
// this tile's actual affine projection. Independent rescaling avoids overflow.
vec3 plane_scaled(vec3 v){
    if(any(isnan(v))||any(isinf(v)))return vec3(0);
    float m=max(max(abs(v.x),abs(v.y)),abs(v.z));
    if(!(m>0.0))return vec3(0);
    return v/m;
}
vec2 receiver_gradient(mat4 projection,vec3 world_dx,vec3 world_dy,vec2 size){
    vec3 a=plane_scaled(mat3(projection)*world_dx);
    vec3 b=plane_scaled(mat3(projection)*world_dy);
    vec3 plane=cross(a,b);
    // A grazing/degenerate projected triangle has no reliable Z(X,Y)
    // solution. Keep world bias, with no plane extrapolation in this case.
    if(!(abs(plane.z)>1e-7))return vec2(0);
    return -plane.xy/plane.z/size;
}
float tile_visibility(int tile,vec4 clip,vec3 world_dx,vec3 world_dy){
    if(clip.w<=0.0) return 1.0;
    vec3 p=clip.xyz/clip.w*0.5+0.5;
    if(any(lessThan(p,vec3(0.0)))||any(greaterThan(p,vec3(1.0)))) return 1.0;
    if(!shadow_receiver_plane && cascade_count==0 && shadow_pcf_radius==0)
        return p.z-shadow_bias<=texture(shadow_map,p.xy).r?1.0:0.0;
    ivec2 size=textureSize(shadow_map,0);
    if(cascade_count>0) size.x=size.y;
    ivec2 center=ivec2(floor(p.xy*vec2(size)));
    ivec2 atlas_offset=ivec2(tile*size.x,0);
    float visible=0.0;
    float bias=shadow_bias,limit=0.0;
    vec2 gradient=vec2(0),fraction=vec2(0);
    if(shadow_receiver_plane){
        vec2 params=shadow_receiver_params[tile];
        bias=params.x;limit=params.y;
        if(limit>0.0){
            mat4 projection=cascade_count>0?cascade_matrices[tile]:light_matrix;
            gradient=receiver_gradient(projection,world_dx,world_dy,vec2(size));
            fraction=vec2(center)+vec2(.5)-p.xy*vec2(size);
        }
    }
    // Percentage-closer filtering averages *comparisons*, never depths.
    // Outside the shadow map is unshadowed, matching border behavior.
    for(int y=-shadow_pcf_radius;y<=shadow_pcf_radius;++y)
        for(int x=-shadow_pcf_radius;x<=shadow_pcf_radius;++x){
            ivec2 q=center+ivec2(x,y);
            if(any(lessThan(q,ivec2(0)))||any(greaterThanEqual(q,size))) visible+=1.0;
            else{
                // Compare at the actual texel-center receiver depth rather
                // than comparing neighboring sloped surfaces to one Z.
                float receiver_depth=p.z;
                if(shadow_receiver_plane&&limit>0.0){
                    receiver_depth+=clamp(dot(gradient,vec2(x,y)+fraction),-limit,limit);
                    // Neighboring plane points outside the fitted depth
                    // volume have no valid shadow sample, like XY borders.
                    if(receiver_depth<0.0||receiver_depth>1.0){visible+=1.0;continue;}
                }
                visible+=receiver_depth-bias<=texelFetch(shadow_map,q+atlas_offset,0).r?1.0:0.0;
            }
        }
    float side=float(2*shadow_pcf_radius+1);
    return visible/(side*side);
}
float cascade_visibility(int tile,vec3 world_dx,vec3 world_dy){
    return tile_visibility(tile,cascade_matrices[tile]*vec4(world_position,1.0),world_dx,world_dy);
}
float visibility(vec3 world_dx,vec3 world_dy){
    if(!has_shadow)return 1.0;
    if(cascade_count==0)return tile_visibility(0,light_clip,world_dx,world_dy);
    float depth=dot(world_position-cascade_eye,cascade_forward);
    if(depth<cascade_near)return 1.0;
    int tile=0;
    while(tile<cascade_count&&depth>cascade_far[tile])++tile;
    if(tile==cascade_count)return 1.0;
    // Only the overlap samples both genuinely fitted tiles. Blend comparison
    // results, never depth values or texel coordinates from different tiles.
    int boundary=tile;
    if(tile>0&&depth<cascade_blend[tile-1].y)boundary=tile-1;
    vec2 blend=cascade_blend[boundary];
    if(blend.y>blend.x&&depth>blend.x&&depth<blend.y){
        float weight=smoothstep(blend.x,blend.y,depth);
        return mix(cascade_visibility(boundary,world_dx,world_dy),
                   cascade_visibility(boundary+1,world_dx,world_dy),weight);
    }
    return cascade_visibility(tile,world_dx,world_dy);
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
vec3 map_normal(vec3 N,vec2 coord,vec3 nm){
    // Derivative tangent frame avoids requiring a second tangent vertex layout.
    vec3 dp1=dFdx(world_position),dp2=dFdy(world_position);
    vec2 duv1=dFdx(coord),duv2=dFdy(coord);
    float det=duv1.x*duv2.y-duv1.y*duv2.x;
    if(abs(det)<1e-12) return N; // Degenerate UVs have no tangent basis.
    vec3 T=safe_normal((dp1*duv2.y-dp2*duv1.y)*sign(det));
    T=safe_normal(T-N*dot(N,T));
    if(dot(T,T)==0.0) return N;
    vec3 tangent_b=(dp2*duv1.x-dp1*duv2.x)*sign(det);
    vec3 B=cross(N,T)*(dot(cross(N,T),tangent_b)<0.0?-1.0:1.0);
    nm.xy*=pbr_scalar.w;
    vec3 mapped=safe_normal(mat3(T,B,N)*safe_normal(nm));
    return dot(mapped,mapped)>0.0?mapped:N;
}
vec3 surface_normal(vec3 N){
    if((pbr_maps&2u)==0u) return N;
    if(normal_motion.x>0.){
        vec2 a=uv*normal_motion.x,b=uv*normal_motion.y;
        vec3 n0=textureGrad(normal_map,fract(a+normal_phase.xy),dFdx(a),dFdy(a)).xyz*2.-1.;
        vec3 n1=textureGrad(normal_map,fract(b+normal_phase.zw),dFdx(b),dFdy(b)).xyz*2.-1.;
        return map_normal(N,uv,mix(n0,n1,normal_motion.z));
    }
    return map_normal(N,uv,texture(normal_map,uv).xyz*2.0-1.0);
}
float hash_lattice(vec2 p){
    // Deterministic lattice hash, no gameplay-specific seed or texture.
    vec3 q=fract(vec3(p.xyx)*0.1031);
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float coherent_noise(vec2 p){
    vec2 i=floor(p),f=fract(p); f=f*f*(3.0-2.0*f);
    return mix(mix(hash_lattice(i),hash_lattice(i+vec2(1,0)),f.x),
               mix(hash_lattice(i+vec2(0,1)),hash_lattice(i+vec2(1)),f.x),f.y);
}
float range_weight(float value,float lo,float hi,float width){
    if(width<=0.0)return value>=lo&&value<=hi?1.0:0.0;
    float left=lo-width,right=hi+width;
    float a=left<lo?smoothstep(left,lo,value):step(lo,value);
    float b=right>hi?1.0-smoothstep(hi,right,value):step(value,hi);
    return a*b;
}
// Shared seeded patch transform. Integer hash is stable in world coordinates
// and independent of time, camera, entity ID or draw order. Only neighboring
// cells in the overlap are sampled, using one exact Hermite transition on
// either side of each boundary. No duplicate CPU tiles or texture arrays.
struct TerrainPatches {vec4 values[4];int count;};
uint patch_hash(uint x){
    x^=x>>16u;x*=0x7feb352du;x^=x>>15u;x*=0x846ca68bu;return x^(x>>16u);
}
vec4 patch_value(ivec2 cell,float weight){
    uint h=patch_hash(uint(cell.x)*0x9e3779b9u^uint(cell.y)*0x85ebca6bu^layer_patch_seed);
    uint rotation=patch_hash(h^0xc2b2ae35u)&3u;
    vec2 offset=vec2(float(h&65535u),float(h>>16u))/65536.0;
    return vec4(offset,float(rotation),weight);
}
TerrainPatches terrain_patches(vec2 world_xz){
    TerrainPatches result;result.count=0;
    if(layer_patch_mask==0u)return result;
    vec2 grid=world_xz*layer_patch.x;
    // Leave extreme coordinates on the original sampler rather than invoke
    // undefined float-to-signed-int conversion.
    if(any(greaterThan(abs(grid),vec2(1073741824.0))))return result;
    ivec2 cell=ivec2(floor(grid)),neighbor=ivec2(0);
    vec2 f=fract(grid),w=vec2(0);
    for(int axis=0;axis<2;++axis){
        if(f[axis]<layer_patch.y){
            neighbor[axis]=-1;
            w[axis]=.5*(1.0-smoothstep(0.0,layer_patch.y,f[axis]));
        }else if(f[axis]>1.0-layer_patch.y){
            neighbor[axis]=1;
            w[axis]=.5*smoothstep(1.0-layer_patch.y,1.0,f[axis]);
        }
    }
    // Sharpen the overlap weights without discontinuity, reducing the
    // contrast loss of a broad linear crossfade (not histogram preservation).
    vec2 dominant=vec2(1)-w;w=w*w/(w*w+dominant*dominant);
    result.values[result.count++]=patch_value(cell,(1.0-w.x)*(1.0-w.y));
    if(w.x>0.0)result.values[result.count++]=patch_value(cell+ivec2(neighbor.x,0),w.x*(1.0-w.y));
    if(w.y>0.0)result.values[result.count++]=patch_value(cell+ivec2(0,neighbor.y),(1.0-w.x)*w.y);
    if(w.x>0.0&&w.y>0.0)result.values[result.count++]=patch_value(cell+neighbor,w.x*w.y);
    return result;
}
vec2 rotate_quarter(vec2 v,int r){
    if(r==1)return vec2(-v.y,v.x);
    if(r==2)return -v;
    if(r==3)return vec2(v.y,-v.x);
    return v;
}
vec4 terrain_sample(sampler2DArray maps,int layer,vec2 coord,vec2 dx,vec2 dy,
                    TerrainPatches patches,bool normal_map_sample){
    if((layer_patch_mask&(1u<<uint(layer)))==0u||patches.count==0){
        vec4 v=textureGrad(maps,vec3(coord,float(layer)),dx,dy);
        if(normal_map_sample)v.rgb=v.rgb*2.0-1.0;
        return v;
    }
    vec4 result=vec4(0);
    for(int j=0;j<patches.count;++j){
        vec4 p=patches.values[j];int rotation=int(p.z);
        vec2 tc=rotate_quarter(coord,rotation)+p.xy;
        // Correctly rotate explicit UV gradients for anisotropic/mip filtering.
        vec4 v=textureGrad(maps,vec3(tc,float(layer)),rotate_quarter(dx,rotation),rotate_quarter(dy,rotation));
        if(normal_map_sample){
            v.rgb=v.rgb*2.0-1.0;
            // Undo the spatial quarter-turn in the normal map tangent frame.
            v.xy=rotate_quarter(v.xy,(4-rotation)&3);
        }
        result+=v*p.w;
    }
    return result;
}
void layered_surface(vec3 geometric_N,out vec3 albedo_value,out vec3 orm_value,out vec3 normal_value){
    vec2 coord=layer_mode.x!=0?world_position.xz:uv;
    vec2 dx=dFdx(coord),dy=dFdy(coord);
    // Geometry slope is independent of normal-map detail. Derivative cross
    // uses the actual rendered triangle and orients to its authored normal.
    vec3 face=safe_normal(cross(dFdx(world_position),dFdy(world_position)));
    if(dot(face,face)==0.0)face=geometric_N;
    if(dot(face,geometric_N)<0.0)face=-face;
    float height=dot(world_position,environment_up);
    float slope=1.0-clamp(abs(dot(face,environment_up)),0.0,1.0);
    vec4 weights=vec4(0),scores=vec4(-1.0);
    for(int i=0;i<4;++i){
        weights[i]=layer_height[i].w*range_weight(height,layer_height[i].x,layer_height[i].y,layer_height[i].z)
                  *range_weight(slope,layer_slope[i].x,layer_slope[i].y,layer_slope[i].z);
        if(layer_settings.w>0.0&&layer_settings.z>0.0)
            weights[i]*=mix(1.0,coherent_noise(world_position.xz*layer_settings.z+vec2(float(i)*13.17)),layer_settings.w);
    }
    float total=dot(weights,vec4(1));
    if(!(total>0.0)){weights[layer_mode.y]=1.0;total=1.0;}
    weights/=total;
    if(control_strength>0.0){
        vec2 control_uv=(world_position.xz-control_bounds.xy)/control_bounds.zw;
        vec2 control_dx=dFdx(control_uv),control_dy=dFdy(control_uv);
        if(all(greaterThanEqual(control_uv,vec2(0)))&&all(lessThanEqual(control_uv,vec2(1)))){
            vec4 mask=textureGrad(layer_control,control_uv,control_dx,control_dy);
            float mask_total=dot(mask,vec4(1));
            if(mask_total>0.0)weights=mix(weights,mask/mask_total,control_strength*clamp(mask_total,0.0,1.0));
        }
    }
    TerrainPatches patches=terrain_patches(world_position.xz);
    vec4 orm_samples[4];
    // Height scores and ORM require only active layers. Explicit UV gradients
    // are evaluated before divergent selection, preserving mip correctness.
    for(int i=0;i<4;++i){
        if(weights[i]<=0.0)continue;
        float scale=layer_slope[i].w;
        orm_samples[i]=terrain_sample(layer_orm,i,coord*scale,dx*scale,dy*scale,patches,false);
        scores[i]=weights[i]+orm_samples[i].a*layer_settings.y;
    }
    if(layer_settings.x>0.0&&layer_settings.y>0.0){
        float peak=max(max(scores.x,scores.y),max(scores.z,scores.w));
        vec4 adjusted=weights*max(vec4(0),scores-vec4(peak)+layer_settings.x);
        float sum=dot(adjusted,vec4(1));
        if(sum>0.0)weights=adjusted/sum;
    }
    albedo_value=vec3(0);orm_value=vec3(0);vec3 tangent_normal=vec3(0);
    for(int i=0;i<4;++i){
        if(weights[i]<=0.0)continue;
        float scale=layer_slope[i].w;
        albedo_value+=terrain_sample(layer_albedo,i,coord*scale,dx*scale,dy*scale,patches,false).rgb*weights[i];
        orm_value+=orm_samples[i].rgb*weights[i];
        tangent_normal+=terrain_sample(layer_normal,i,coord*scale,dx*scale,dy*scale,patches,true).rgb*weights[i];
    }
    if(layer_macro.y>0.0&&layer_macro.x>0.0)
        albedo_value*=mix(1.0-layer_macro.y,1.0+layer_macro.y,
                          coherent_noise(world_position.xz*layer_macro.x));
    normal_value=map_normal(geometric_N,coord,safe_normal(tangent_normal));
}
vec3 pbr_light(vec3 base,vec3 N,vec3 orm,vec3 world_dx,vec3 world_dy){
    vec3 v=dot(ortho_to_eye,ortho_to_eye)>0.0?ortho_to_eye:safe_normal(eye-world_position),l=light_direction;
    float NoL=max(dot(N,l),0.0),NoV=max(dot(N,v),0.0);
    float metallic=pbr_scalar.x*orm.b;
    float rough=max(pbr_scalar.y*orm.g,0.045);
    float ao=pbr_scalar.z*orm.r;
    vec3 emissive=pbr_emissive;
    if((pbr_maps&4u)!=0u) emissive*=texture(emissive_map,uv).rgb;
    if((pbr_maps&8u)!=0u) base*=mix(vec3(1),instance_appearance?appearance_team:pbr_team,texture(team_mask,uv).a*team_strength);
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
        direct=(diffuse+D*Vis*F)*light_color*NoL*visibility(world_dx,world_dy);
    }
    // Ambient is a caller-provided approximation of indirect diffuse light;
    // AO affects only this contribution, not direct light or emission.
    vec3 indirect=ambient;
    if(hemisphere_enabled)
        indirect+=mix(ground_irradiance,sky_irradiance,clamp(dot(N,environment_up)*0.5+0.5,0.0,1.0));
    // Rim is authored stylization, not a second physically based light.
    float rim=rim_settings.x>0.0?rim_settings.x*pow(1.0-clamp(dot(N,v),0.0,1.0),rim_settings.y):0.0;
    vec3 diffuse_indirect=indirect*base*(1.0-metallic)*ao;
    vec3 specular_indirect=vec3(0);
    if(hemisphere_enabled&&normal_motion.w>0.&&NoV>0.){
        // Analytic hemisphere reflection approximation for smooth materials,
        // not a screen-space mirror or measured environment map.
        vec3 reflected=reflect(-v,N);
        vec3 sky=mix(ground_irradiance,sky_irradiance,clamp(dot(reflected,environment_up)*.5+.5,0.,1.));
        sky=mix(sky,(sky_irradiance+ground_irradiance)*.5,rough*rough);
        vec3 F0=mix(vec3(.04),base,metallic);
        vec3 F=F0+(1.-F0)*pow(1.-NoV,5.);
        diffuse_indirect*=1.-F*normal_motion.w;
        specular_indirect=sky*F*normal_motion.w*ao;
    }
    return direct+diffuse_indirect+specular_indirect+emissive+rim_color*rim;
}
vec3 apply_fog(vec3 color){
    if(fog_settings.x<=0.0) return color;
    bool ortho=dot(ortho_to_eye,ortho_to_eye)>0.0;
    float dist=ortho?dot(eye-world_position,ortho_to_eye):length(world_position-eye);
    if(!(dist>0.0)) return color;
    vec3 ray_origin=ortho?world_position+dist*ortho_to_eye:eye;
    // Analytic optical depth for rho(h)=density*exp(-falloff*(h-base)).
    // Integrate along the entire straight eye-to-fragment ray, including rays
    // traveling upward/downward. The small-x series is the horizontal limit.
    float h0=dot(ray_origin,environment_up)-fog_settings.z;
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
    // Uniform gate, before alpha discard, lighting, or tile-selection branch.
    vec3 world_dx=vec3(0),world_dy=vec3(0);
    if(shadow_receiver_plane){
        world_dx=dFdx(world_position);
        world_dy=dFdy(world_position);
    }
    vec4 effective_tint=instance_appearance?appearance_tint:tint;
    vec4 sample_color=textured?texture(albedo,uv):vec4(1.0);
    if(!pbr_enabled){
        vec4 base=effective_tint*vec4(tint_vertex,1.0)*sample_color;
        float nn=length(n);
        float ndl=nn>0.0?max(0.0,dot(n/nn,light_direction)):0.0;
        fragment=vec4(base.rgb*(ambient+light_color*ndl*visibility(world_dx,world_dy)),base.a);
        return;
    }
    if(pbr_alpha_cutoff>0.0 && effective_tint.a*sample_color.a<pbr_alpha_cutoff) discard;
    vec3 geom=safe_normal(n);
    if(pbr_double_sided&&!gl_FrontFacing)geom=-geom;
    vec3 N=geom,orm=vec3(1),albedo_value=sample_color.rgb;
    if(layer_enabled){
        layered_surface(geom,albedo_value,orm,N);
        sample_color=vec4(albedo_value,1.0);
    }else{
        N=surface_normal(geom);
        if((pbr_maps&1u)!=0u)orm=texture(orm_map,uv).rgb;
    }
    vec4 base=effective_tint*vec4(tint_vertex,1.0)*sample_color;
    vec3 color=apply_fog(pbr_light(clamp(base.rgb,vec3(0),vec3(1)),N,orm,world_dx,world_dy));
    fragment=vec4(pbr_encode?encode_srgb(color):color,pbr_alpha_cutoff>0.0?1.0:base.a);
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
    p.instance_appearance=glGetUniformLocation(p.id,"instance_appearance");
    p.light_direction = glGetUniformLocation(p.id, "light_direction");
    p.light_color = glGetUniformLocation(p.id, "light_color");
    p.ambient = glGetUniformLocation(p.id, "ambient");
    p.shadow_map = glGetUniformLocation(p.id, "shadow_map");
    p.has_shadow = glGetUniformLocation(p.id, "has_shadow");
    p.light_matrix = glGetUniformLocation(p.id, "light_matrix");
    p.shadow_bias = glGetUniformLocation(p.id, "shadow_bias");
    p.shadow_receiver_plane=glGetUniformLocation(p.id,"shadow_receiver_plane");
    p.shadow_receiver_params=glGetUniformLocation(p.id,"shadow_receiver_params[0]");
    static_assert(max_shadow_cascades==4);
    p.cascade_count=glGetUniformLocation(p.id,"cascade_count");
    p.cascade_matrices=glGetUniformLocation(p.id,"cascade_matrices[0]");
    p.cascade_far=glGetUniformLocation(p.id,"cascade_far[0]");
    p.cascade_eye=glGetUniformLocation(p.id,"cascade_eye");
    p.cascade_forward=glGetUniformLocation(p.id,"cascade_forward");
    p.cascade_near=glGetUniformLocation(p.id,"cascade_near");
    p.cascade_blend=glGetUniformLocation(p.id,"cascade_blend[0]");
    p.pbr_enabled = glGetUniformLocation(p.id, "pbr_enabled");
    p.pbr_encode = glGetUniformLocation(p.id, "pbr_encode");
    p.eye = glGetUniformLocation(p.id, "eye");
    p.ortho_to_eye=glGetUniformLocation(p.id,"ortho_to_eye");
    p.pbr_scalar = glGetUniformLocation(p.id, "pbr_scalar");
    p.pbr_emissive = glGetUniformLocation(p.id, "pbr_emissive");
    p.pbr_team = glGetUniformLocation(p.id, "pbr_team");
    p.team_strength = glGetUniformLocation(p.id, "team_strength");
    p.normal_motion=glGetUniformLocation(p.id,"normal_motion");
    p.normal_phase=glGetUniformLocation(p.id,"normal_phase");
    p.bend_params=glGetUniformLocation(p.id,"bend_params");
    p.bend_wave=glGetUniformLocation(p.id,"bend_wave");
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
    p.layer_enabled = glGetUniformLocation(p.id, "layer_enabled");
    p.layer_mode = glGetUniformLocation(p.id, "layer_mode");
    p.layer_height = glGetUniformLocation(p.id, "layer_height[0]");
    p.layer_slope = glGetUniformLocation(p.id, "layer_slope[0]");
    p.layer_settings = glGetUniformLocation(p.id, "layer_settings");
    p.layer_macro = glGetUniformLocation(p.id, "layer_macro");
    p.layer_patch=glGetUniformLocation(p.id,"layer_patch");
    p.layer_patch_mask=glGetUniformLocation(p.id,"layer_patch_mask");
    p.layer_patch_seed=glGetUniformLocation(p.id,"layer_patch_seed");
    p.layer_albedo = glGetUniformLocation(p.id, "layer_albedo");
    p.layer_orm = glGetUniformLocation(p.id, "layer_orm");
    p.layer_normal = glGetUniformLocation(p.id, "layer_normal");
    p.alpha_cutoff = glGetUniformLocation(p.id, "pbr_alpha_cutoff");
    p.double_sided = glGetUniformLocation(p.id, "pbr_double_sided");
    p.layer_control = glGetUniformLocation(p.id, "layer_control");
    p.control_bounds = glGetUniformLocation(p.id, "control_bounds");
    p.control_strength = glGetUniformLocation(p.id, "control_strength");
    p.skin_enabled = glGetUniformLocation(p.id, "skin_enabled");
    p.skin_palette = glGetUniformLocation(p.id, "skin_palette");
    const bool uniforms_ok = gl_ok(error, "lit program uniforms");
    if (!uniforms_ok || p.view < 0 || p.model < 0 || p.frame_mix < 0 || p.instanced < 0 || p.texture < 0 ||
        p.textured < 0 || p.tint < 0 || p.instance_appearance < 0 || p.light_direction < 0 || p.light_color < 0 || p.ambient < 0 ||
        p.shadow_map < 0 || p.has_shadow < 0 || p.light_matrix < 0 || p.shadow_bias < 0 || p.shadow_receiver_plane<0 || p.shadow_receiver_params<0 ||
        p.pbr_enabled < 0 || p.pbr_encode < 0 || p.eye < 0 || p.ortho_to_eye < 0 || p.pbr_scalar < 0 || p.pbr_emissive < 0 ||
        p.pbr_team < 0 || p.team_strength < 0 || p.pbr_maps < 0 || p.orm < 0 || p.normal_map < 0 ||
        p.emissive_map < 0 || p.team_mask < 0 || p.hemisphere < 0 || p.environment_up < 0 || p.sky < 0 ||
        p.ground < 0 || p.rim_color < 0 || p.rim_settings < 0 || p.fog_color < 0 || p.fog_settings < 0 ||
        p.shadow_pcf_radius < 0 || p.cascade_count<0 || p.cascade_matrices<0 || p.cascade_far<0 ||
        p.cascade_eye<0 || p.cascade_forward<0 || p.cascade_near<0 || p.cascade_blend<0 || p.layer_enabled < 0 || p.layer_mode < 0 || p.layer_height < 0 ||
        p.layer_slope < 0 || p.layer_settings < 0 || p.layer_macro < 0 || p.layer_albedo < 0 ||
        p.layer_patch<0 || p.layer_patch_mask<0 || p.layer_patch_seed<0 ||
        p.layer_orm < 0 || p.layer_normal < 0 || p.alpha_cutoff < 0 || p.double_sided < 0 ||
        p.layer_control < 0 || p.control_bounds < 0 || p.control_strength < 0 || p.skin_enabled < 0 ||
        p.skin_palette < 0 || p.normal_motion<0 || p.normal_phase<0 || p.bend_params<0 || p.bend_wave<0) {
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
bool pbr_layer_blend_valid(const PbrLayerBlend &b) {
    if (b.fallback_layer >= 4 || !unit_interval(b.relief_width) || !unit_interval(b.relief_strength) ||
        !unit_interval(b.noise_strength) || !unit_interval(b.macro_strength) ||
        !isfinite(b.noise_frequency) || b.noise_frequency < 0 || !isfinite(b.macro_frequency) ||
        b.macro_frequency < 0)
        return false;
    if(!b.patch_mask){
        if(b.patch_metres!=0||b.patch_overlap!=0||b.patch_seed!=0)return false;
    }else if(!b.enabled||!b.world_uv||b.patch_mask>15||!isfinite(b.patch_metres)||
             !isfinite(b.patch_overlap)||b.patch_metres<=0||b.patch_overlap<=0||
             !isfinite(1.f/b.patch_metres)||b.patch_overlap/b.patch_metres>=.5f||
             b.patch_overlap/b.patch_metres<=0)return false;
    for (unsigned i = 0; i < 2; ++i)
        if (!isfinite(b.control_origin[i]) || !isfinite(b.control_extent[i]) || b.control_extent[i] <= 0 ||
            double(b.control_origin[i]) + b.control_extent[i] > FLT_MAX)
            return false;
    for (const auto &l : b.layers) {
        if (!isfinite(l.height_min) || !isfinite(l.height_max) || l.height_min > l.height_max ||
            !isfinite(l.height_width) || l.height_width < 0 ||
            double(l.height_min) - l.height_width < -FLT_MAX ||
            double(l.height_max) + l.height_width > FLT_MAX || !unit_interval(l.slope_min) ||
            !unit_interval(l.slope_max) || l.slope_min > l.slope_max || !unit_interval(l.slope_width) ||
            !isfinite(l.uv_scale) || l.uv_scale <= 0 || !unit_interval(l.weight))
            return false;
    }
    return true;
}
bool pbr_factors_valid(const PbrFactors &p) {
    if (!unit_interval(p.metallic) || !unit_interval(p.roughness) || !unit_interval(p.ao) ||
        !unit_interval(p.team_strength) || !unit_interval(p.environment_specular) || !unit_interval(p.alpha_cutoff) || !isfinite(p.normal_scale) ||
        p.normal_scale < 0 || (p.alpha_blend && (p.alpha_cutoff>0 || p.encode_srgb)))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!unit_interval(p.team_color[i]) || !isfinite(p.emissive[i]) || p.emissive[i] < 0)
            return false;
    return true;
}
bool pbr_normal_motion_valid(const PbrNormalMotion &m){
    if(!isfinite(m.scale_a)||!isfinite(m.scale_b)||!unit_interval(m.mix)||
       !finite_array(m.rate_a,2)||!finite_array(m.rate_b,2))return false;
    if(m.scale_a==0)return m.scale_b==0&&m.mix==0&&m.rate_a[0]==0&&m.rate_a[1]==0&&m.rate_b[0]==0&&m.rate_b[1]==0;
    return m.scale_a>0&&m.scale_b>0;
}
bool pbr_bend_valid(const PbrBend &b){
    if(!isfinite(b.amplitude)||b.amplitude<0||!isfinite(b.base_height)||!isfinite(b.height)||
       !isfinite(b.frequency)||!isfinite(b.rate)||!finite_array(b.direction,2))return false;
    if(b.amplitude==0)return b.base_height==0&&b.height==0&&b.frequency==0&&b.rate==0&&
        b.direction[0]==0&&b.direction[1]==0;
    return b.height>0&&isfinite(1.f/b.height)&&b.frequency>=0&&
        isfinite(1.5f*b.amplitude/b.height)&&hypot(double(b.direction[0]),double(b.direction[1]))>0;
}
bool pbr_wind_valid(const PbrWind &w){return unit_interval(w.strength)&&finite_array(w.direction,2);}
bool pbr_bend_bounds(Bounds3D *out,const Bounds3D &bounds,const PbrBend &b){
    if(!out||!pbr_bend_valid(b))return false;
    Bounds3D expanded=bounds;
    for(unsigned i=0;i<3;++i){
        if(!isfinite(bounds.min[i])||!isfinite(bounds.max[i])||bounds.min[i]>bounds.max[i])return false;
        if(i==1||b.amplitude==0)continue;
        const double lo=double(bounds.min[i])-b.amplitude,hi=double(bounds.max[i])+b.amplitude;
        if(lo < -FLT_MAX||hi > FLT_MAX)return false;
        expanded.min[i]=nextafterf(float(lo),-FLT_MAX);expanded.max[i]=nextafterf(float(hi),FLT_MAX);
    }
    *out=expanded;return true;
}
namespace {
constexpr uint32_t material_descriptor_opaque_version = 6;
constexpr uint32_t material_descriptor_blend_version = 7;
constexpr uint32_t material_double_sided_bit = 1u,material_alpha_blend_bit = 2u;
constexpr size_t material_descriptor_size = (3 + 9 + 9 * 4 + 3 + 11 + 4 * 8 + 8 + 7 + 4) * sizeof(uint32_t);
PbrFactors asset_factors(const PbrMaterialAsset &m) {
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
bool valid_asset(const PbrMaterialAsset &m) {
    if (!pbr_factors_valid(asset_factors(m)) || !pbr_layer_blend_valid(m.layer_blend) ||
        !pbr_normal_motion_valid(m.normal_motion)||!pbr_bend_valid(m.bend)||
        (m.normal_motion.scale_a>0&&(!m.normal.generation||m.layer_blend.enabled))||
        (m.layer_blend.enabled && (m.alpha_cutoff > 0 || m.alpha_blend)) ||
        (!m.layer_blend.enabled && m.layer_blend.control_strength > 0) ||
        (bool(m.layer_control.generation) != (m.layer_blend.enabled && m.layer_blend.control_strength > 0)))
        return false;
    const bool arrays = m.layer_albedo.generation || m.layer_orm.generation || m.layer_normal.generation;
    if (m.layer_blend.enabled
            ? (!m.layer_albedo.generation || !m.layer_orm.generation || !m.layer_normal.generation ||
               m.albedo.generation || m.orm.generation || m.normal.generation)
            : arrays)
        return false;
    const assets::AssetHandle handles[]{m.albedo,       m.orm,          m.normal,
                                        m.emissive_map, m.team_mask,    m.layer_albedo,
                                        m.layer_orm,    m.layer_normal, m.layer_control};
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
    if (!in.bytes || !out || in.size != material_descriptor_size || assets::read_u32_le(in.bytes + 4) > 1)
        return {assets::ASSET_DECODE, 0};
    const uint32_t version=assets::read_u32_le(in.bytes),flags=assets::read_u32_le(in.bytes+8);
    if((version!=material_descriptor_opaque_version&&version!=material_descriptor_blend_version)||
       (flags&~(material_double_sided_bit|material_alpha_blend_bit))||
       (version==material_descriptor_opaque_version&&(flags&material_alpha_blend_bit)))
        return {assets::ASSET_DECODE,0};
    PbrMaterialAsset m{};
    m.encode_srgb = assets::read_u32_le(in.bytes + 4) != 0;
    m.double_sided = (flags&material_double_sided_bit)!=0;
    m.alpha_blend = (flags&material_alpha_blend_bit)!=0;
    float *scalars[]{&m.metallic,    &m.roughness,   &m.ao,          &m.normal_scale, &m.team_strength,
                     &m.emissive[0], &m.emissive[1], &m.emissive[2], &m.alpha_cutoff};
    const uint8_t *p = in.bytes + 12;
    for (auto *value : scalars) {
        *value = assets::read_f32_le(p);
        p += 4;
    }
    assets::AssetHandle *handles[]{&m.albedo,       &m.orm,          &m.normal,
                                   &m.emissive_map, &m.team_mask,    &m.layer_albedo,
                                   &m.layer_orm,    &m.layer_normal, &m.layer_control};
    for (auto *handle : handles) {
        *handle = decode_handle(p);
        p += 16;
        if (!handle->generation && (handle->owner || handle->slot))
            return {assets::ASSET_DECODE, 0};
    }
    auto &b = m.layer_blend;
    const uint32_t enabled = assets::read_u32_le(p), world_uv = assets::read_u32_le(p + 4);
    if (enabled > 1 || world_uv > 1)
        return {assets::ASSET_DECODE, 0};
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
    const assets::AssetHandle handles[]{m.albedo,       m.orm,          m.normal,
                                        m.emissive_map, m.team_mask,    m.layer_albedo,
                                        m.layer_orm,    m.layer_normal, m.layer_control};
    for (const auto &handle : handles) {
        encode_handle(p, handle);
        p += 16;
    }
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
    return true;
}
bool pbr_layer_textures_valid(const Material3D &m) {
    using graphics::TextureFormat;
    const auto *a = m.layer_albedo, *o = m.layer_orm, *n = m.layer_normal;
    if (!m.layer_blend.enabled)
        return !a && !o && !n && !m.layer_control && m.layer_blend.control_strength == 0 &&
            !m.layer_blend.patch_mask&&!m.layer_blend.patch_seed&&m.layer_blend.patch_metres==0&&m.layer_blend.patch_overlap==0;
    const auto *c = m.layer_control;
    if (bool(c) != (m.layer_blend.control_strength > 0) ||
        (c && (!c->id || c->format != TextureFormat::rgba8 || c->width <= 0 || c->height <= 0)))
        return false;
    return m.pbr.enabled && m.pbr.alpha_cutoff == 0 && !m.pbr.alpha_blend && !m.albedo && !m.orm && !m.normal &&
           pbr_layer_blend_valid(m.layer_blend) && a && o && n && a->id && o->id && n->id && a->layers == 4 &&
           o->layers == 4 && n->layers == 4 && a->width > 0 && a->height > 0 && a->width == o->width &&
           a->height == o->height && a->width == n->width && a->height == n->height &&
           a->format == TextureFormat::srgb8_alpha8 && o->format == TextureFormat::rgba8 &&
           n->format == TextureFormat::rgba8;
}
bool detail::lit_draw_scoped(AlphaBlendState *alpha_pass,const LitProgram &p, const Mesh3D &mesh, const Material3D &material,
              const DirectionalLightParams &light, const DirectionalShadow *shadow, const float view[16],
              const float model[16], float frame_mix, bool instanced, RenderError *e,
              const float camera_position[3], const SkinPalette *palette,double visual_seconds,const PbrWind *wind,const LitDrawRange *range,bool orthographic) {
    if (!p.id || !mesh.vao || !mesh.layout_valid ||
        (material.albedo && (!material.albedo->id || !mesh.textured)) || !finite_array(view, 16) ||
        !finite_array(model, 16) || !finite_array(material.tint, 4) || !finite_array(light.direction, 3) ||
        !finite_array(light.color, 3) || !finite_array(light.ambient, 3) || !isfinite(frame_mix) ||
        frame_mix < 0 || frame_mix > 1)
        return render_fail(e, "invalid lit draw");
    if(range&&(instanced||mesh.joint_count||mesh.vertex_count<=0||mesh.index_count||!range->count||range->first%3||range->count%3||
       range->first>uint32_t(mesh.vertex_count)||range->count>uint32_t(mesh.vertex_count)-range->first))return render_fail(e,"invalid lit draw range");
    if (bool(mesh.joint_count) != bool(palette) ||
        (palette && (!instanced || !mesh.instance_skin_layout || !mesh.instance_layout_valid ||
                     mesh.instance_count <= 0 || !palette->texture || !palette->buffer ||
                     palette->joint_count != mesh.joint_count)))
        return render_fail(e, "invalid skin palette or instance layout");
    if((wind&&!pbr_wind_valid(*wind))||!pbr_bend_valid(material.bend)||(material.bend.amplitude>0&&(!material.pbr.enabled||palette)))
        return render_fail(e,"invalid rigid material bend");
    if (!pbr_layer_textures_valid(material) || !pbr_normal_motion_valid(material.normal_motion)||
        !isfinite(visual_seconds)||visual_seconds<0||
        (material.normal_motion.scale_a>0&&(!material.normal||!material.pbr.enabled||material.layer_blend.enabled))||
        (material.layer_blend.enabled && !material.layer_blend.world_uv && !mesh.textured))
        return render_fail(e, "invalid layered PBR textures");
    const auto &pbr = material.pbr;
    if(pbr.alpha_blend&&!alpha_pass)return render_fail(e,"missing alpha pass state");
    if (!pbr.enabled && (pbr.alpha_cutoff != 0 || pbr.double_sided || pbr.alpha_blend || pbr.environment_specular!=0))
        return render_fail(e, "masked, blended or double-sided material requires PBR");
    const graphics::Texture *maps[]{material.orm, material.normal, material.emissive_map, material.team_mask};
    for (const auto *map : maps)
        if (map && (!pbr.enabled || !map->id || !mesh.textured))
            return render_fail(e, "invalid PBR texture");
    float ortho_to_eye[3]{};
    if (orthographic) {
        const double length=hypot(hypot(double(view[2]),view[6]),view[10]);
        if(view[3]||view[7]||view[11]||!(view[15]>0)||!(length>0)||!isfinite(length))
            return render_fail(e,"invalid orthographic lit projection");
        for(unsigned i=0;i<3;++i)ortho_to_eye[i]=float(-double(view[4*i+2])/length);
    }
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
        if(instanced&&mesh.instance_appearance&&!mesh.appearance_normalized)
            return render_fail(e,"invalid PBR instance color factor");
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
    const auto *cascades=shadow?shadow->cascades:nullptr;
    if(cascades){
        const auto &c=*cascades;
        const double norm=hypot(hypot(double(c.forward.x),c.forward.y),c.forward.z);
        if(c.count<2||c.count>max_shadow_cascades||shadow->target->height<=0||
            int64_t(shadow->target->height)*c.count!=shadow->target->width||
            !isfinite(c.eye.x)||!isfinite(c.eye.y)||!isfinite(c.eye.z)||
            !isfinite(norm)||fabs(norm-1)>1.e-5||!isfinite(c.near_depth)||c.near_depth<=0)
            return render_fail(e,"invalid shadow atlas metadata");
        float near=c.near_depth,previous_end=near;
        for(uint32_t i=0;i<c.count;++i){
            scene::Matrix4 projection{};
            memcpy(projection.values,c.matrices[i].values,sizeof(projection.values));
            if(!isfinite(c.far_depth[i])||c.far_depth[i]<=near||!scene::matrix_invertible(projection))
                return render_fail(e,"invalid shadow cascade");
            const float start=c.blend_depths[i][0],end=c.blend_depths[i][1];
            if(start!=0||end!=0){
                if(i+1==c.count||!isfinite(start)||!isfinite(end)||
                   !(start>previous_end&&start>near&&start<c.far_depth[i]&&
                     end>c.far_depth[i]&&end<c.far_depth[i+1]))
                    return render_fail(e,"invalid shadow cascade overlap");
                previous_end=end;
            }else{
                if(previous_end>=c.far_depth[i])return render_fail(e,"invalid shadow cascade overlap");
                previous_end=c.far_depth[i];
            }
            near=c.far_depth[i];
        }
    }
    // Per orthographic tile, convert physical distances along the light
    // depth axis to [0,1] clip depth using the actual projection row.
    const bool receiver_plane=shadow&&shadow->receiver_plane.enabled;
    float receiver_params[max_shadow_cascades*2]{};
    if(receiver_plane){
        const auto &receiver=shadow->receiver_plane;
        if(!isfinite(receiver.world_bias)||receiver.world_bias<0||
           !isfinite(receiver.max_correction)||receiver.max_correction<0||
           shadow->target->width<=0||shadow->target->height<=0)
            return render_fail(e,"invalid shadow receiver plane settings");
        const uint32_t count=cascades?cascades->count:1;
        for(uint32_t i=0;i<count;++i){
            const auto *matrix=cascades?cascades->matrices[i].values:shadow->view_projection;
            scene::Matrix4 affine{};
            memcpy(affine.values,matrix,sizeof(affine.values));
            const double scale=hypot(hypot(double(matrix[2]),matrix[6]),matrix[10])*.5;
            const double bias=scale*receiver.world_bias,cap=scale*receiver.max_correction;
            if(!scene::matrix_affine(affine)||(!cascades&&!scene::matrix_invertible(affine))||
               !(scale>0)||!isfinite(bias)||!isfinite(cap)||bias>1||cap>1)
                return render_fail(e,"invalid shadow receiver plane projection or distance");
            receiver_params[2*i]=float(bias);receiver_params[2*i+1]=float(cap);
        }
    }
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
    glUniform1i(p.instance_appearance,instanced&&mesh.instance_appearance);
    glUniform1i(p.skin_enabled, palette != nullptr);
    detail::bend_uniforms(p.bend_params,p.bend_wave,&material.bend,visual_seconds,wind);
    glUniform1i(p.skin_palette, 10);
    if (palette) {
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_BUFFER, palette->texture);
    }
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
    glUniform1i(p.cascade_count,cascades?int(cascades->count):0);
    glUniform1i(p.shadow_receiver_plane,receiver_plane);
    if(receiver_plane)glUniform2fv(p.shadow_receiver_params,cascades?int(cascades->count):1,receiver_params);
    if(cascades){
        float matrices[max_shadow_cascades*16];
        memcpy(matrices,cascades->matrices,cascades->count*sizeof(Matrix4));
        glUniformMatrix4fv(p.cascade_matrices,int(cascades->count),GL_FALSE,matrices);
        glUniform1fv(p.cascade_far,int(cascades->count),cascades->far_depth);
        glUniform2fv(p.cascade_blend,int(cascades->count),&cascades->blend_depths[0][0]);
        glUniform3f(p.cascade_eye,cascades->eye.x,cascades->eye.y,cascades->eye.z);
        glUniform3f(p.cascade_forward,cascades->forward.x,cascades->forward.y,cascades->forward.z);
        glUniform1f(p.cascade_near,cascades->near_depth);
    }
    if (shadow) {
        glUniformMatrix4fv(p.light_matrix, 1, GL_FALSE, shadow->view_projection);
        glUniform1f(p.shadow_bias, shadow->bias);
        glUniform1i(p.shadow_pcf_radius, static_cast<int>(shadow->pcf_radius));
    }
    // Distinct sampler types must never share a texture unit, even if a
    // uniform branch skips those samplers in this draw.
    glUniform1i(p.layer_albedo, 6);
    glUniform1i(p.layer_orm, 7);
    glUniform1i(p.layer_normal, 8);
    glUniform1i(p.layer_control, 9);
    glUniform1i(p.layer_enabled, material.layer_blend.enabled);
    if (material.layer_blend.enabled) {
        const auto &b = material.layer_blend;
        float heights[16]{}, slopes[16]{};
        for (unsigned i = 0; i < 4; ++i) {
            const auto &l = b.layers[i];
            heights[i * 4] = l.height_min;
            heights[i * 4 + 1] = l.height_max;
            heights[i * 4 + 2] = l.height_width;
            heights[i * 4 + 3] = l.weight;
            slopes[i * 4] = l.slope_min;
            slopes[i * 4 + 1] = l.slope_max;
            slopes[i * 4 + 2] = l.slope_width;
            slopes[i * 4 + 3] = l.uv_scale;
        }
        glUniform2i(p.layer_mode, b.world_uv, static_cast<int>(b.fallback_layer));
        glUniform4fv(p.layer_height, 4, heights);
        glUniform4fv(p.layer_slope, 4, slopes);
        glUniform4f(p.layer_settings, b.relief_width, b.relief_strength, b.noise_frequency, b.noise_strength);
        glUniform2f(p.layer_macro, b.macro_frequency, b.macro_strength);
        glUniform2f(p.layer_patch,b.patch_mask?1.f/b.patch_metres:0.f,
                    b.patch_mask?b.patch_overlap/b.patch_metres:0.f);
        glUniform1ui(p.layer_patch_mask,b.patch_mask);glUniform1ui(p.layer_patch_seed,b.patch_seed);
        glUniform4f(p.control_bounds, b.control_origin[0], b.control_origin[1], b.control_extent[0],
                    b.control_extent[1]);
        glUniform1f(p.control_strength, b.control_strength);
        if (material.layer_control) {
            glActiveTexture(GL_TEXTURE9);
            glBindTexture(GL_TEXTURE_2D, material.layer_control->id);
        }
        const graphics::TextureArray *arrays[]{material.layer_albedo, material.layer_orm,
                                               material.layer_normal};
        for (unsigned i = 0; i < 3; ++i) {
            glActiveTexture(GL_TEXTURE6 + i);
            glBindTexture(GL_TEXTURE_2D_ARRAY, arrays[i]->id);
        }
    }
    glUniform1i(p.pbr_enabled, pbr.enabled);
    if (pbr.enabled) {
        glUniform1i(p.pbr_encode, pbr.encode_srgb);
        glUniform1f(p.alpha_cutoff, pbr.alpha_cutoff);
        glUniform1i(p.double_sided, pbr.double_sided);
        glUniform3fv(p.eye, 1, camera_position);
        glUniform3fv(p.ortho_to_eye,1,ortho_to_eye);
        glUniform4f(p.pbr_scalar, pbr.metallic, pbr.roughness, pbr.ao, pbr.normal_scale);
        glUniform3fv(p.pbr_emissive, 1, pbr.emissive);
        glUniform3fv(p.pbr_team, 1, pbr.team_color);
        glUniform1f(p.team_strength, pbr.team_strength);
        const auto &motion=material.normal_motion;
        auto phase=[&](float rate){ // reduce in seconds before multiply; bounded even for long simulations
            return rate!=0?float(fmod(visual_seconds,1./fabs(double(rate)))*rate):0.f;
        };
        glUniform4f(p.normal_motion,motion.scale_a,motion.scale_b,motion.mix,pbr.environment_specular);
        glUniform4f(p.normal_phase,phase(motion.rate_a[0]),phase(motion.rate_a[1]),phase(motion.rate_b[0]),phase(motion.rate_b[1]));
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
    const bool restore_cull = pbr.enabled && pbr.double_sided && glIsEnabled(GL_CULL_FACE);
    if (restore_cull)
        glDisable(GL_CULL_FACE);
    if(pbr.alpha_blend)alpha_blend_begin(*alpha_pass);
    if(range)mesh_draw_range(mesh,range->first,range->count);
    else if (instanced)
        mesh_draw_instances(mesh, Primitive::triangles);
    else
        mesh_draw(mesh, Primitive::triangles);
    if (restore_cull)
        glEnable(GL_CULL_FACE);
    return gl_ok(e, "lit draw");
}
bool lit_draw(const LitProgram &p,const Mesh3D &mesh,const Material3D &material,
              const DirectionalLightParams &light,const DirectionalShadow *shadow,const float view[16],
              const float model[16],float frame_mix,bool instanced,RenderError *e,const float camera_position[3],
              const SkinPalette *palette,double visual_seconds,const PbrWind *wind,const LitDrawRange *range,bool orthographic){
    detail::AlphaBlendState alpha{};
    const bool success=detail::lit_draw_scoped(&alpha,p,mesh,material,light,shadow,view,model,frame_mix,instanced,e,
                                             camera_position,palette,visual_seconds,wind,range,orthographic);
    const bool restored=detail::alpha_blend_end(alpha,success?e:nullptr);
    return success&&restored;
}
} // namespace veingine::renderer3d
