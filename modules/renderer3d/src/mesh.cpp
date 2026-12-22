#include "veingine/graphics/detail/gl.hpp"
#include "veingine/renderer3d/mesh.hpp"
#include <limits.h>
#include <math.h>
namespace veingine::renderer3d {
using graphics::RenderError;
using graphics::BufferUsage;
using graphics::detail::error;
using graphics::detail::gl_ok;
using graphics::detail::attribute;
using graphics::detail::buffer_upload;

bool mesh_create(Mesh3D *m, RenderError *e) {
    if (!m || m->vao)
        return error(e, "mesh already initialized");
    glGenVertexArrays(1, &m->vao);
    glGenBuffers(1, &m->vertices);
    if (!gl_ok(e, "mesh creation")) {
        mesh_destroy(m);
        return false;
    }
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
        if (m->vao)
            glDeleteVertexArrays(1, &m->vao);
        *m = {};
    }
}
bool mesh_select_frames(Mesh3D *m, unsigned a, unsigned b, RenderError *e) {
    if (!m || !m->vao || a >= m->frames || b >= m->frames)
        return error(e, "invalid mesh frame");
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
    if (m->layout_valid && a == m->frame_a && b == m->frame_b)
        return true;
    m->frame_a = a;
    m->frame_b = b;
    const size_t stride = m->textured ? sizeof(TexturedVertex3D) : sizeof(Vertex3D);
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
    m->layout_valid = gl_ok(e, "mesh frame layout");
    return m->layout_valid;
}
static bool mesh_upload_impl(Mesh3D *m, const void *vertices, size_t count, unsigned frames,
                             const uint32_t *indices, size_t index_count, BufferUsage usage, bool textured,
                             RenderError *e) {
    const size_t stride = textured ? sizeof(TexturedVertex3D) : sizeof(Vertex3D);
    if (!m || !m->vao || !frames || count > INT_MAX || index_count > INT_MAX || (count && !vertices) ||
        (index_count && !indices) || count > static_cast<size_t>(PTRDIFF_MAX) / frames / stride ||
        index_count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(uint32_t))
        return error(e, "invalid mesh upload");
    if (index_count)
        for (size_t i = 0; i < index_count; ++i)
            if (indices[i] >= count)
                return error(e, "index outside vertex range");
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
    if (m->vertex_count != static_cast<int>(count) || m->frames != frames || m->textured != textured)
        m->layout_valid = false;
    m->vertex_count = static_cast<int>(count);
    m->frames = frames;
    m->textured = textured;
    m->index_count = static_cast<int>(index_count);
    bool uploaded = buffer_upload(GL_ARRAY_BUFFER, vertices, count * frames * stride, &m->capacity, usage, e);
    if (uploaded && index_count) {
        if (!m->indices)
            glGenBuffers(1, &m->indices);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->indices);
        uploaded = buffer_upload(GL_ELEMENT_ARRAY_BUFFER, indices, index_count * sizeof(uint32_t),
                                 &m->index_capacity, usage, e);
    }
    if (!uploaded) {
        m->vertex_count = m->index_count = 0;
        m->layout_valid = false;
        return false;
    }
    return mesh_select_frames(m, 0, 0, e);
}
bool mesh_upload(Mesh3D *m, const void *vertices, size_t count, unsigned frames, const uint32_t *indices,
                 size_t index_count, BufferUsage usage, RenderError *e) {
    return mesh_upload_impl(m, vertices, count, frames, indices, index_count, usage, false, e);
}
bool mesh_upload_textured(Mesh3D *m, const TexturedVertex3D *vertices, size_t count, unsigned frames,
                          const uint32_t *indices, size_t index_count, BufferUsage usage, RenderError *e) {
    return mesh_upload_impl(m, vertices, count, frames, indices, index_count, usage, true, e);
}
static GLenum primitive_mode(Primitive primitive) {
    return primitive == Primitive::lines    ? GL_LINES
           : primitive == Primitive::points ? GL_POINTS
                                            : GL_TRIANGLES;
}
void mesh_draw(const Mesh3D &m, Primitive primitive) {
    if (!m.vao || !m.vertex_count || !m.layout_valid)
        return;
    GLenum mode = primitive_mode(primitive);
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElements(mode, m.index_count, GL_UNSIGNED_INT, nullptr);
    else
        glDrawArrays(mode, 0, m.vertex_count);
}
bool mesh_upload_instances(Mesh3D *m, const Instance3D *instances, size_t count, BufferUsage usage,
                           RenderError *e) {
    if (!m || !m->vao || count > INT_MAX || count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(Instance3D) ||
        (count && !instances))
        return error(e, "invalid instance buffer");
    for (size_t i = 0; i < count; ++i)
        for (float value : instances[i].transform)
            if (!isfinite(value))
                return error(e, "non-finite instance transform");
    if (!count) {
        m->instance_count = 0;
        return true;
    }
    glBindVertexArray(m->vao);
    if (!m->instances) {
        glGenBuffers(1, &m->instances);
        glBindBuffer(GL_ARRAY_BUFFER, m->instances);
        for (unsigned column = 0; column < 4; ++column) {
            attribute(5 + column, 4, sizeof(Instance3D), column * 4 * sizeof(float));
            glVertexAttribDivisor(5 + column, 1);
        }
    } else {
        glBindBuffer(GL_ARRAY_BUFFER, m->instances);
    }
    if (!buffer_upload(GL_ARRAY_BUFFER, instances, count * sizeof(Instance3D), &m->instance_capacity, usage,
                       e)) {
        m->instance_count = 0;
        return false;
    }
    m->instance_count = static_cast<int>(count);
    return true;
}
void mesh_draw_instances(const Mesh3D &m, Primitive primitive) {
    if (!m.vao || !m.vertex_count || !m.layout_valid || !m.instance_count)
        return;
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElementsInstanced(primitive_mode(primitive), m.index_count, GL_UNSIGNED_INT, nullptr,
                                m.instance_count);
    else
        glDrawArraysInstanced(primitive_mode(primitive), 0, m.vertex_count, m.instance_count);
}
} // namespace veingine::renderer3d
