#pragma once
#include "veingine/graphics/detail/error.hpp"
#include <GL/glew.h>
#include <stdio.h>
namespace veingine::graphics::detail {
inline bool gl_ok(RenderError *e, const char *operation) {
    GLenum status = glGetError();
    if (status == GL_NO_ERROR)
        return true;
    if (e)
        snprintf(e->message, sizeof(e->message), "%s: OpenGL error 0x%x", operation, status);
    // Drain every flag so a failed batch cannot poison the following operation.
    // A lost context is terminal; do not loop forever on a broken driver.
    while (status != GL_CONTEXT_LOST && (status = glGetError()) != GL_NO_ERROR) {
    }
    return false;
}
// Check the caller's error state before changing GL state; do not attribute
// a pending error to this operation. Caller handles the diagnostic and retries.
inline bool gl_begin(RenderError *e) { return gl_ok(e, "pending OpenGL error before operation"); }
inline void attribute(unsigned slot, int components, int stride, size_t offset) {
    glVertexAttribPointer(slot, components, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offset));
    glEnableVertexAttribArray(slot);
}
// Caller supplies a buffer already bound to target. Commit capacity only after
// the GPU accepts the allocation/upload; reset on failure so a retry reallocates.
inline bool buffer_upload(GLenum target, const void *bytes, size_t size, size_t *capacity, BufferUsage usage,
                          RenderError *e) {
    if (!capacity || size > static_cast<size_t>(PTRDIFF_MAX) || (size && !bytes) ||
        (usage != BufferUsage::immutable && usage != BufferUsage::stream))
        return render_fail(e, "invalid buffer upload");
    size_t next = *capacity;
    if (usage == BufferUsage::immutable) {
        next = size;
        glBufferData(target, static_cast<GLsizeiptr>(size), bytes, GL_STATIC_DRAW);
    } else {
        if (size > *capacity) {
            const size_t grown = *capacity <= static_cast<size_t>(PTRDIFF_MAX) / 2 ? *capacity * 2 : size;
            next = grown > size ? grown : size;
            glBufferData(target, static_cast<GLsizeiptr>(next), nullptr, GL_STREAM_DRAW);
            if (!gl_ok(e, "buffer allocation")) {
                *capacity = 0;
                return false;
            }
        }
        if (size)
            glBufferSubData(target, 0, static_cast<GLsizeiptr>(size), bytes);
    }
    const bool success = gl_ok(e, "buffer upload");
    *capacity = success ? next : 0;
    return success;
}
} // namespace veingine::graphics::detail
