#pragma once
#include "veingine/graphics.hpp"
#include <GL/glew.h>
#include <stdio.h>
namespace veingine {
inline bool error(RenderError *e, const char *text) {
    if (e)
        snprintf(e->message, sizeof(e->message), "%s", text);
    return false;
}
inline bool gl_ok(RenderError *e, const char *operation) {
    GLenum status = glGetError();
    if (status == GL_NO_ERROR)
        return true;
    if (e)
        snprintf(e->message, sizeof(e->message), "%s: OpenGL error 0x%x", operation, status);
    return false;
}
inline void attribute(unsigned slot, int components, int stride, size_t offset) {
    glVertexAttribPointer(slot, components, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offset));
    glEnableVertexAttribArray(slot);
}
inline void buffer_upload(GLenum target, const void *bytes, size_t size, size_t *capacity,
                          BufferUsage usage) {
    if (usage == BufferUsage::immutable) {
        glBufferData(target, static_cast<GLsizeiptr>(size), bytes, GL_STATIC_DRAW);
        *capacity = size;
        return;
    }
    if (size > *capacity) {
        size_t grown = *capacity <= SIZE_MAX / 2 ? *capacity * 2 : size;
        *capacity = grown > size ? grown : size;
        glBufferData(target, static_cast<GLsizeiptr>(*capacity), nullptr, GL_STREAM_DRAW);
    }
    if (size)
        glBufferSubData(target, 0, static_cast<GLsizeiptr>(size), bytes);
}
} // namespace veingine
