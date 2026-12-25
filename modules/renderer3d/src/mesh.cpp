#include "veingine/renderer3d/mesh.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <limits.h>
#include <math.h>
namespace veingine::renderer3d {
using graphics::BufferUsage;
using graphics::RenderError;
using graphics::detail::attribute;
using graphics::detail::buffer_upload;
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

bool mesh_create(Mesh3D *m, RenderError *e) {
    if (!m || m->vao || m->vertices || m->indices || m->instances || m->appearance_buffer)
        return render_fail(e, "mesh already initialized");
    if (!gl_begin(e))
        return false;
    Mesh3D next{};
    glGenVertexArrays(1, &next.vao);
    glGenBuffers(1, &next.vertices);
    const bool success = gl_ok(e, "mesh creation");
    if (!success || !next.vao || !next.vertices) {
        if (success)
            render_fail(e, "mesh buffer generation failed");
        mesh_destroy(&next);
        return false;
    }
    *m = next;
    return true;
}
void mesh_destroy(Mesh3D *m) {
    if (m) {
        if (m->vertices)
            glDeleteBuffers(1, &m->vertices);
        if (m->indices)
            glDeleteBuffers(1, &m->indices);
        if (m->instances)
            glDeleteBuffers(1, &m->instances);
        if (m->appearance_buffer)
            glDeleteBuffers(1,&m->appearance_buffer);
        if (m->vao)
            glDeleteVertexArrays(1, &m->vao);
        *m = {};
    }
}
static bool select_frames(Mesh3D *m, unsigned a, unsigned b, RenderError *e) {
    if (m->layout_valid && a == m->frame_a && b == m->frame_b)
        return true;
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
    const size_t stride = m->joint_count ? sizeof(assets::SkinnedMeshVertex)
                          : m->textured  ? sizeof(TexturedVertex3D)
                                         : sizeof(Vertex3D);
    const size_t base = static_cast<size_t>(a) * m->vertex_count * stride,
                 next = static_cast<size_t>(b) * m->vertex_count * stride;
    attribute(0, 3, static_cast<int>(stride), base + offsetof(Vertex3D, position));
    attribute(1, 3, static_cast<int>(stride), base + offsetof(Vertex3D, color));
    attribute(2, 3, static_cast<int>(stride), base + offsetof(Vertex3D, normal));
    attribute(3, 3, static_cast<int>(stride), next + offsetof(Vertex3D, position));
    attribute(4, 3, static_cast<int>(stride), next + offsetof(Vertex3D, normal));
    if (m->textured)
        attribute(9, 2, static_cast<int>(stride), base + offsetof(TexturedVertex3D, uv));
    else
        glDisableVertexAttribArray(9);
    if (m->joint_count) {
        glVertexAttribIPointer(10, 4, GL_UNSIGNED_INT, static_cast<int>(stride),
                               reinterpret_cast<void *>(base + offsetof(assets::SkinnedMeshVertex, joints)));
        glEnableVertexAttribArray(10);
        attribute(11, 4, static_cast<int>(stride), base + offsetof(assets::SkinnedMeshVertex, weights));
    } else {
        glDisableVertexAttribArray(10);
        glDisableVertexAttribArray(11);
        glDisableVertexAttribArray(12);
        glDisableVertexAttribArray(13);
    }
    m->layout_valid = gl_ok(e, "mesh frame layout");
    if (m->layout_valid) {
        m->frame_a = a;
        m->frame_b = b;
    }
    return m->layout_valid;
}
bool mesh_select_frames(Mesh3D *m, unsigned a, unsigned b, RenderError *e) {
    if (!m || !m->vao || !m->vertices || a >= m->frames || b >= m->frames)
        return render_fail(e, "invalid mesh frame");
    return gl_begin(e) && select_frames(m, a, b, e);
}
static bool valid_usage(BufferUsage usage) {
    return usage == BufferUsage::immutable || usage == BufferUsage::stream;
}
static bool mesh_upload_impl(Mesh3D *m, const void *vertices, size_t count, unsigned frames,
                             const uint32_t *indices, size_t index_count, BufferUsage usage, bool textured,
                             uint32_t joint_count, RenderError *e) {
    const size_t stride = joint_count ? sizeof(assets::SkinnedMeshVertex)
                          : textured  ? sizeof(TexturedVertex3D)
                                      : sizeof(Vertex3D);
    if (!m || !m->vao || !m->vertices || !frames || count > INT_MAX || index_count > INT_MAX ||
        (count && !vertices) || (index_count && !indices) ||
        count > static_cast<size_t>(PTRDIFF_MAX) / frames / stride ||
        index_count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(uint32_t) || !valid_usage(usage))
        return render_fail(e, "invalid mesh upload");
    if (index_count)
        for (size_t i = 0; i < index_count; ++i)
            if (indices[i] >= count)
                return render_fail(e, "index outside vertex range");
    if (!gl_begin(e))
        return false;
    // Once upload starts previous geometry may change even if GL reports an
    // error. Old native bounds must not survive direct buffer mutation.
    m->has_bounds = m->has_bind_bounds = false;
    m->bounds = {};m->influence_bounds=nullptr;m->skin_weight_min=m->skin_weight_max=0;
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
    bool uploaded = buffer_upload(GL_ARRAY_BUFFER, vertices, count * frames * stride, &m->capacity, usage, e);
    if (uploaded && index_count) {
        if (!m->indices)
            glGenBuffers(1, &m->indices);
        if (m->indices) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->indices);
            uploaded = buffer_upload(GL_ELEMENT_ARRAY_BUFFER, indices, index_count * sizeof(uint32_t),
                                     &m->index_capacity, usage, e);
        } else {
            uploaded = false;
            if (gl_ok(e, "mesh index buffer generation"))
                render_fail(e, "mesh index buffer generation failed");
        }
    }
    if (!uploaded) {
        m->vertex_count = m->index_count = 0;
        m->layout_valid = false;
        return false;
    }
    if (m->vertex_count != static_cast<int>(count) || m->frames != frames || m->textured != textured ||
        m->joint_count != joint_count)
        m->layout_valid = false;
    m->vertex_count = static_cast<int>(count);
    m->frames = frames;
    m->textured = textured;
    if (m->joint_count != joint_count) {
        m->instance_count = 0;
        m->instance_layout_valid = false;
    }
    m->joint_count = joint_count;
    m->skeleton={}; // direct upload carries no verified bind layout
    m->index_count = static_cast<int>(index_count);
    return select_frames(m, 0, 0, e);
}
bool mesh_upload(Mesh3D *m, const void *vertices, size_t count, unsigned frames, const uint32_t *indices,
                 size_t index_count, BufferUsage usage, RenderError *e) {
    return mesh_upload_impl(m, vertices, count, frames, indices, index_count, usage, false, 0, e);
}
bool mesh_upload_textured(Mesh3D *m, const TexturedVertex3D *vertices, size_t count, unsigned frames,
                          const uint32_t *indices, size_t index_count, BufferUsage usage, RenderError *e) {
    return mesh_upload_impl(m, vertices, count, frames, indices, index_count, usage, true, 0, e);
}
bool mesh_upload_skinned(Mesh3D *m, const assets::SkinnedMeshVertex *vertices, size_t count,
                         const uint32_t *indices, size_t index_count, uint32_t joint_count, BufferUsage usage,
                         RenderError *e) {
    if (!assets::skinned_mesh_asset_size(count, index_count, joint_count) ||
        !assets::skinned_mesh_vertices_valid(vertices, count, joint_count))
        return render_fail(e, "invalid skinned mesh vertices or joints");
    return mesh_upload_impl(m, vertices, count, 1, indices, index_count, usage, true, joint_count, e);
}
static bool primitive_mode(Primitive primitive, GLenum &mode) {
    switch (primitive) {
    case Primitive::triangles:
        mode = GL_TRIANGLES;
        return true;
    case Primitive::lines:
        mode = GL_LINES;
        return true;
    case Primitive::points:
        mode = GL_POINTS;
        return true;
    }
    return false;
}
void mesh_draw(const Mesh3D &m, Primitive primitive) {
    GLenum mode{};
    if (!m.vao || !m.vertex_count || !m.layout_valid || !primitive_mode(primitive, mode))
        return;
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElements(mode, m.index_count, GL_UNSIGNED_INT, nullptr);
    else
        glDrawArrays(mode, 0, m.vertex_count);
}
bool mesh_draw_range(const Mesh3D &m,uint32_t first,uint32_t count){
    if(!m.vao||!m.layout_valid||m.vertex_count<=0||m.index_count||!count||first%3||count%3||first>uint32_t(m.vertex_count)||count>uint32_t(m.vertex_count)-first)return false;
    glBindVertexArray(m.vao);glDrawArrays(GL_TRIANGLES,int(first),int(count));return true;
}
namespace {
// VAO already bound. Ordinary transform uploads must never leave an older
// appearance stream enabled when its size no longer matches the new batch.
void disable_appearance(Mesh3D &m){
    if(m.appearance_buffer){
        glDisableVertexAttribArray(14);glVertexAttribDivisor(14,0);
        glDisableVertexAttribArray(15);glVertexAttribDivisor(15,0);
    }
    m.instance_appearance=false;m.appearance_normalized=false;
}
bool instance_transform_valid(const Instance3D &instance) {
    const auto &transform = instance.transform;
    for (float value : transform)
        if (!isfinite(value))
            return false;
    return transform[3] == 0 && transform[7] == 0 && transform[11] == 0 && transform[15] == 1;
}
bool upload_instances(Mesh3D *m, const void *instances, size_t count, size_t stride, bool skin,
                      BufferUsage usage, RenderError *e) {
    if (!count) {
        m->instance_count = 0;
        return true;
    }
    if (!gl_begin(e))
        return false;
    glBindVertexArray(m->vao);
    if(m->appearance_buffer){
        disable_appearance(*m);
        if(!gl_ok(e,"disable previous instance appearance")){
            m->instance_count=0;return false;
        }
    }
    const bool created = !m->instances;
    if (created)
        glGenBuffers(1, &m->instances);
    if (!m->instances) {
        m->instance_count = 0;
        m->instance_capacity = 0;
        m->instance_layout_valid = false;
        if (gl_ok(e, "instance buffer generation"))
            render_fail(e, "instance buffer generation failed");
        return false;
    }
    glBindBuffer(GL_ARRAY_BUFFER, m->instances);
    if (created || !m->instance_layout_valid || m->instance_skin_layout != skin) {
        for (unsigned column = 0; column < 4; ++column) {
            attribute(5 + column, 4, int(stride), column * 4 * sizeof(float));
            glVertexAttribDivisor(5 + column, 1);
        }
        if (skin) {
            glVertexAttribIPointer(12, 2, GL_UNSIGNED_INT, int(stride),
                                   reinterpret_cast<void *>(offsetof(SkinInstance3D, frame_a)));
            glEnableVertexAttribArray(12);
            glVertexAttribDivisor(12, 1);
            attribute(13, 1, int(stride), offsetof(SkinInstance3D, mix));
            glVertexAttribDivisor(13, 1);
        } else {
            glDisableVertexAttribArray(12);
            glVertexAttribDivisor(12, 0);
            glDisableVertexAttribArray(13);
            glVertexAttribDivisor(13, 0);
        }
        if (!gl_ok(e, "instance attribute layout")) {
            m->instance_count = 0;
            m->instance_layout_valid = false;
            return false;
        }
        m->instance_skin_layout = skin;
        m->instance_layout_valid = true;
    }
    if (!buffer_upload(GL_ARRAY_BUFFER, instances, count * stride, &m->instance_capacity, usage, e)) {
        m->instance_count = 0;
        return false;
    }
    m->instance_count = int(count);
    return true;
}
} // namespace
bool mesh_upload_instances(Mesh3D *m, const Instance3D *instances, size_t count, BufferUsage usage,
                           RenderError *e) {
    if (!m || !m->vao || m->joint_count || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(Instance3D) || (count && !instances) ||
        !valid_usage(usage))
        return render_fail(e, "invalid rigid instance buffer");
    for (size_t i = 0; i < count; ++i)
        if (!instance_transform_valid(instances[i]))
            return render_fail(e, "invalid instance affine transform");
    return upload_instances(m, instances, count, sizeof(Instance3D), false, usage, e);
}
bool mesh_upload_skin_instances(Mesh3D *m, const SkinInstance3D *instances, size_t count, BufferUsage usage,
                                RenderError *e) {
    static_assert(offsetof(SkinInstance3D, instance) == 0 &&
                  offsetof(SkinInstance3D, frame_b) == offsetof(SkinInstance3D, frame_a) + sizeof(uint32_t));
    if (!m || !m->vao || !m->joint_count || count > INT_MAX ||
        count > size_t(PTRDIFF_MAX) / sizeof(SkinInstance3D) || (count && !instances) || !valid_usage(usage))
        return render_fail(e, "invalid skin instance buffer");
    const uint64_t frame_texels = uint64_t(m->joint_count) * 3;
    for (size_t i = 0; i < count; ++i) {
        const auto &s = instances[i];
        if (!instance_transform_valid(s.instance) || !isfinite(s.mix) || s.mix < 0 || s.mix > 1 ||
            s.frame_a % frame_texels || s.frame_b % frame_texels ||
            uint64_t(s.frame_a) + frame_texels - 1 > INT_MAX ||
            uint64_t(s.frame_b) + frame_texels - 1 > INT_MAX)
            return render_fail(e, "invalid skin instance pose or affine transform");
    }
    return upload_instances(m, instances, count, sizeof(SkinInstance3D), true, usage, e);
}
bool mesh_upload_instance_appearance(Mesh3D *m,const InstanceAppearance3D *values,size_t count,
                                     BufferUsage usage,RenderError *e){
    if(!m||!m->vao||!m->instance_layout_valid||m->instance_count<=0||
       count!=size_t(m->instance_count)||!values||count>size_t(PTRDIFF_MAX)/sizeof(InstanceAppearance3D)||
       !valid_usage(usage))
        return render_fail(e,"invalid instance appearance buffer");
    bool normalized=true;
    for(size_t i=0;i<count;++i){
        for(float c:values[i].tint){
            if(!isfinite(c))return render_fail(e,"invalid instance tint");
            normalized=normalized&&c>=0&&c<=1;
        }
        for(float c:values[i].team_color)
            if(!isfinite(c)||c<0||c>1)return render_fail(e,"invalid instance team color");
    }
    if(!gl_begin(e))return false;
    glBindVertexArray(m->vao);
    if(!m->appearance_buffer)glGenBuffers(1,&m->appearance_buffer);
    if(!m->appearance_buffer){
        disable_appearance(*m);
        return render_fail(e,"instance appearance buffer generation failed");
    }
    glBindBuffer(GL_ARRAY_BUFFER,m->appearance_buffer);
    if(!buffer_upload(GL_ARRAY_BUFFER,values,count*sizeof(InstanceAppearance3D),&m->appearance_capacity,usage,e)){
        disable_appearance(*m);return false;
    }
    attribute(14,4,sizeof(InstanceAppearance3D),offsetof(InstanceAppearance3D,tint));
    glVertexAttribDivisor(14,1);
    attribute(15,3,sizeof(InstanceAppearance3D),offsetof(InstanceAppearance3D,team_color));
    glVertexAttribDivisor(15,1);
    if(!gl_ok(e,"instance appearance layout")){disable_appearance(*m);return false;}
    m->appearance_normalized=normalized;m->instance_appearance=true;
    return true;
}
void mesh_draw_instances(const Mesh3D &m, Primitive primitive) {
    GLenum mode{};
    if (!m.vao || !m.vertex_count || !m.layout_valid || !m.instance_count || !m.instance_layout_valid ||
        m.instance_skin_layout != bool(m.joint_count) || !primitive_mode(primitive, mode))
        return;
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElementsInstanced(mode, m.index_count, GL_UNSIGNED_INT, nullptr, m.instance_count);
    else
        glDrawArraysInstanced(mode, 0, m.vertex_count, m.instance_count);
}
} // namespace veingine::renderer3d
