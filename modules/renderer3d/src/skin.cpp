#include "veingine/renderer3d/skin.hpp"
#include "veingine/renderer3d/components.hpp"
#include <float.h>
#include "veingine/animation/asset.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <limits.h>
#include <math.h>

namespace veingine::renderer3d {
namespace {
assets::AssetError decode(const assets::AssetInput &input, assets::AssetArena *arena, void *, void **out) {
    return animation::rig_asset_loader().decode(input, arena, nullptr, out);
}
void destroy(void *asset, void *) {
    auto *palette = static_cast<SkinPalette *>(asset);
    if (palette->texture)
        glDeleteTextures(1, &palette->texture);
    if (palette->buffer)
        glDeleteBuffers(1, &palette->buffer);
    *palette = {};
}
assets::AssetError finalize(const void *decoded, assets::AssetArena *arena, void *, void **out) {
    if (!decoded || !arena || !out)
        return {assets::ASSET_INVALID, 0};
    const auto &rig = *static_cast<const animation::RigData *>(decoded);
    static_assert(sizeof(animation::AffineMatrix) == 12 * sizeof(float));
    uint64_t frames{};
    for (uint32_t i = 0; i < rig.clip_count; ++i)
        frames += rig.clips[i].frame_count;
    if (!rig.joint_count || !rig.clip_count || !frames || frames > UINT32_MAX ||
        uint64_t(rig.joint_count) * 3 > INT_MAX / frames || (rig.clip_count && sizeof(SkinClip) > SIZE_MAX / rig.clip_count))
        return {assets::ASSET_FINALIZE, 0};
    const uint64_t texels = frames * rig.joint_count * 3;
    if (texels > uint64_t(PTRDIFF_MAX) / (4 * sizeof(float)) || !graphics::detail::gl_begin(nullptr))
        return {assets::ASSET_FINALIZE, 0};
    GLint maximum{}, old_buffer{}, old_texture{};
    glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE, &maximum);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_buffer);
    glGetIntegerv(GL_TEXTURE_BINDING_BUFFER, &old_texture);
    if (maximum <= 0 || texels > uint64_t(maximum) ||
        !graphics::detail::gl_ok(nullptr, "skin palette limits"))
        return {assets::ASSET_FINALIZE, 0};
    auto *p =
        static_cast<SkinPalette *>(assets::asset_allocate(arena, sizeof(SkinPalette), alignof(SkinPalette)));
    if (!p)
        return {assets::asset_allocation_status(arena), 0};
    auto *clips = static_cast<SkinClip *>(
        assets::asset_allocate(arena, size_t(rig.clip_count) * sizeof(SkinClip), alignof(SkinClip)));
    if (!clips)
        return {assets::asset_allocation_status(arena), 0};
    *p = {0, 0, rig.joint_count, static_cast<uint32_t>(frames), rig.clip_count,clips,rig.layout,rig.source_size,rig.source_crc32c};
    *out = p;
    glGenBuffers(1, &p->buffer);
    glGenTextures(1, &p->texture);
    glBindBuffer(GL_ARRAY_BUFFER, p->buffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(texels * 4 * sizeof(float)), nullptr,
                 GL_STATIC_DRAW);
    bool ok = p->buffer && p->texture && graphics::detail::gl_ok(nullptr, "skin palette allocation");
    uint32_t frame{};
    for (uint32_t i = 0; ok && i < rig.clip_count; ++i) {
        const auto &clip = rig.clips[i];
        clips[i] = {frame, clip.frame_count,clip.sample_rate};
        const size_t stride = size_t(rig.joint_count) * sizeof(animation::AffineMatrix);
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(size_t(frame) * stride),
                        static_cast<GLsizeiptr>(size_t(clip.frame_count) * stride), clip.frames);
        frame += clip.frame_count;
    }
    if (ok) {
        glBindTexture(GL_TEXTURE_BUFFER, p->texture);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, p->buffer);
    }
    glBindTexture(GL_TEXTURE_BUFFER, static_cast<GLuint>(old_texture));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(old_buffer));
    ok = graphics::detail::gl_ok(nullptr, "skin palette upload") && ok;
    return {ok ? assets::ASSET_OK : assets::ASSET_FINALIZE, 0};
}
} // namespace
const void *skin_palette_asset_type_tag() {
    static uint8_t tag{};
    return &tag;
}
assets::AssetLoader skin_palette_asset_loader() {
    return {decode, finalize, destroy, nullptr, skin_palette_asset_type_tag()};
}
const SkinPalette *skin_palette_asset(const assets::AssetServer *server, assets::AssetHandle handle) {
    return static_cast<const SkinPalette *>(assets::asset_get_ready(server,handle,{},skin_palette_asset_type_tag()));
}
bool skin_palette_matches_rig(const SkinPalette &p,const animation::RigData &rig){
    return p.source_size&&p.source_size==rig.source_size&&p.source_crc32c==rig.source_crc32c&&
           p.joint_count==rig.joint_count&&p.clip_count==rig.clip_count&&
           assets::skeleton_layout_matches(p.skeleton,rig.layout);
}
bool skin_read_begin(SkinReadPass *pass,const assets::AssetServer *server,assets::AssetTypeId rig_type,
    assets::AssetTypeId palette_type){
    if(!pass)return false;
    *pass={};
    if(!animation::animation_read_begin(&pass->rig,server,rig_type)||
       !assets::asset_read_begin(&pass->palette,server,palette_type,skin_palette_asset_type_tag())){
        *pass={};return false;
    }
    return true;
}
namespace {
bool sample_input(const animation::AnimationPlayer &player,SkinRenderer *out){
    return out&&isfinite(player.sample.fraction)&&player.sample.fraction>=0&&player.sample.fraction<=1;
}
bool rig_compatible(const animation::RigData *rig,const animation::AnimationPlayer &player,assets::SkeletonLayoutId expected){
    return rig&&rig->clips&&player.clip<rig->clip_count&&assets::skeleton_layout_matches(expected,rig->layout);
}
bool project_ready(const animation::RigData &rig,const SkinPalette *palette,const animation::AnimationPlayer &player,
    assets::AssetHandle handle,SkinRenderer *out){
    if(!palette||!palette->clips||!skin_palette_matches_rig(*palette,rig))return false;
    const auto &cpu=rig.clips[player.clip];const auto &gpu=palette->clips[player.clip];
    SkinRenderer next{handle,0,0,player.sample.fraction};
    if(cpu.frame_count!=gpu.frame_count||cpu.sample_rate!=gpu.sample_rate||
       !skin_palette_frame(*palette,player.clip,player.sample.frame0,&next.frame_a)||
       !skin_palette_frame(*palette,player.clip,player.sample.frame1,&next.frame_b))return false;
    *out=next;return true;
}
}
bool skin_read_sample(SkinReadPass *pass,const animation::AnimationPlayer &player,
    assets::AssetHandle handle,assets::SkeletonLayoutId expected,SkinRenderer *out){
    if(!pass||pass->rig.server!=pass->palette.server||!sample_input(player,out))return false;
    const auto *rig=animation::animation_read_rig(&pass->rig,player);
    if(!rig_compatible(rig,player,expected))return false;
    return project_ready(*rig,assets::asset_read_ready(pass->palette,handle),player,handle,out);
}
bool skin_renderer_sample(const assets::AssetServer *server,assets::AssetTypeId type,
    const animation::AnimationPlayer &player,assets::AssetHandle handle,assets::SkeletonLayoutId expected,SkinRenderer *out){
    if(!sample_input(player,out))return false;
    const auto *rig=animation::animation_player_rig(player,server,type);
    if(!rig_compatible(rig,player,expected))return false;
    return project_ready(*rig,skin_palette_asset(server,handle),player,handle,out);
}
bool skin_palette_frame(const SkinPalette &p, uint32_t clip, uint32_t local, uint32_t *absolute) {
    if (!absolute || !p.clips || clip >= p.clip_count)
        return false;
    const auto &c = p.clips[clip];
    if (local >= c.frame_count || c.first_frame >= p.frame_count || local >= p.frame_count - c.first_frame)
        return false;
    *absolute = c.first_frame + local;
    return true;
}
bool skin_palette_offsets(const SkinPalette &p, uint32_t joints, uint32_t first, uint32_t second,
                          float fraction, uint32_t *a, uint32_t *b) {
    if (!a || !b || !p.texture || !p.buffer || !joints || joints != p.joint_count || first >= p.frame_count ||
        second >= p.frame_count || !isfinite(fraction) || fraction < 0 || fraction > 1 ||
        uint64_t(joints) * 3 > INT_MAX / uint64_t(p.frame_count))
        return false;
    *a = first * joints * 3;
    *b = second * joints * 3;
    return true;
}
bool skin_influence_bounds(const assets::SkinnedMeshVertex *vertices,size_t count,uint32_t joints,
                           SkinInfluenceBounds *out,float *weight_min,float *weight_max){
    if(!out||!weight_min||!weight_max||!count||!assets::skinned_mesh_vertices_valid(vertices,count,joints))return false;
    for(uint32_t i=0;i<joints;++i)out[i]={};
    double lo=INFINITY,hi=0;
    for(size_t i=0;i<count;++i){
        const auto &v=vertices[i];double sum=0;
        for(unsigned j=0;j<4;++j){
            const auto weight=v.weights[j];sum+=weight;if(weight<=0)continue;
            auto &joint=out[v.joints[j]];
            for(unsigned k=0;k<3;++k){
                const float position=v.vertex.vertex.position[k];
                joint.bounds.min[k]=joint.used?fminf(joint.bounds.min[k],position):position;
                joint.bounds.max[k]=joint.used?fmaxf(joint.bounds.max[k],position):position;
            }
            joint.used=true;
        }
        lo=fmin(lo,sum);hi=fmax(hi,sum);
    }
    *weight_min=nextafterf(float(lo),0);*weight_max=nextafterf(float(hi),INFINITY);return true;
}
bool skin_pose_bounds(const Mesh3D &mesh,const animation::PaletteView &pose,Bounds3D *out){
    if(!out||!mesh.influence_bounds||!mesh.joint_count||mesh.joint_count!=pose.joint_count||!pose.first||!pose.second||
       !isfinite(pose.fraction)||pose.fraction<0||pose.fraction>1||!isfinite(mesh.skin_weight_min)||
       !isfinite(mesh.skin_weight_max)||mesh.skin_weight_min<=0||mesh.skin_weight_max<mesh.skin_weight_min)return false;
    double lo[3]{INFINITY,INFINITY,INFINITY},hi[3]{-INFINITY,-INFINITY,-INFINITY},magnitude[3]{};
    bool any=false;
    for(uint32_t j=0;j<mesh.joint_count;++j){
        const auto &b=mesh.influence_bounds[j];if(!b.used)continue;
        any=true;
        for(unsigned k=0;k<3;++k)if(!isfinite(b.bounds.min[k])||!isfinite(b.bounds.max[k])||b.bounds.min[k]>b.bounds.max[k])return false;
        for(unsigned row=0;row<3;++row){
            double coeff[4]{},endpoint[4]{};for(unsigned i=0;i<4;++i){
                const auto a=pose.first[j].values[row*4+i],z=pose.second[j].values[row*4+i];
                if(!isfinite(a)||!isfinite(z))return false;
                coeff[i]=double(a)+(double(z)-a)*pose.fraction;
                endpoint[i]=fmax(fabs(double(a)),fabs(double(z)));
            }
            double min=coeff[3],max=coeff[3],size=endpoint[3];
            for(unsigned k=0;k<3;++k){
                const auto a=coeff[k]*b.bounds.min[k],z=coeff[k]*b.bounds.max[k];
                min+=fmin(a,z);max+=fmax(a,z);size+=endpoint[k]*fmax(fabs(double(b.bounds.min[k])),fabs(double(b.bounds.max[k])));
            }
            lo[row]=fmin(lo[row],min);hi[row]=fmax(hi[row],max);magnitude[row]=fmax(magnitude[row],size);
        }
    }
    if(!any)return false;
    Bounds3D bound{};
    // Each positive normalized weight is a convex combination of joint
    // positions. Native weights are allowed a tiny sum tolerance; apply the
    // actual extreme total weights. Guard GPU float interpolation/dot rounding
    // with an outward FP epsilon bound on the magnitude of the operations.
    for(unsigned k=0;k<3;++k){
        const double min=fmin(lo[k]*mesh.skin_weight_min,lo[k]*mesh.skin_weight_max);
        const double max=fmax(hi[k]*mesh.skin_weight_min,hi[k]*mesh.skin_weight_max);
        const double pad=64.0*FLT_EPSILON*fmax(1.0,magnitude[k]*mesh.skin_weight_max);
        if(!isfinite(min)||!isfinite(max)||min-pad< -FLT_MAX||max+pad>FLT_MAX)return false;
        bound.min[k]=nextafterf(float(min-pad),-INFINITY);bound.max[k]=nextafterf(float(max+pad),INFINITY);
        if(!isfinite(bound.min[k])||!isfinite(bound.max[k]))return false;
    }
    *out=bound;return true;
}
} // namespace veingine::renderer3d
