#include "veingine/renderer3d/skin.hpp"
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
    *p = {0, 0, rig.joint_count, static_cast<uint32_t>(frames), rig.clip_count,clips,rig.layout};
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
    assets::AssetInfo info{};
    if (!handle.generation || assets::asset_info(server, handle, &info) != assets::ASSET_OK ||
        !assets::asset_type_matches(server, info.type, skin_palette_asset_type_tag()))
        return nullptr;
    return static_cast<const SkinPalette *>(assets::asset_get(server, handle, info.type));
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
} // namespace veingine::renderer3d
