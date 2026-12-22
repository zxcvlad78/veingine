#include "veingine/render.hpp"
#include <GL/glew.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine {
static bool error(RenderError *e, const char *text) {
    if (e)
        snprintf(e->message, sizeof(e->message), "%s", text);
    return false;
}
static bool gl_ok(RenderError *e, const char *operation) {
    GLenum status = glGetError();
    if (status == GL_NO_ERROR)
        return true;
    if (e)
        snprintf(e->message, sizeof(e->message), "%s: OpenGL error 0x%x", operation, status);
    return false;
}
static GLuint compile(GLenum type, const char *source, RenderError *e) {
    GLuint shader = glCreateShader(type);
    if (!shader) {
        error(e, "glCreateShader failed");
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        error(e, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *out, RenderError *e) {
    if (!vertex || !fragment || !out || *out)
        return error(e, "invalid shader input");
    GLuint vs = compile(GL_VERTEX_SHADER, vertex, e);
    if (!vs)
        return false;
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, e);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        error(e, log);
        glDeleteProgram(p);
        return false;
    }
    *out = p;
    return true;
}
static char *read_shader(const char *path, RenderError *e) {
    if (!path) {
        error(e, "missing shader path");
        return nullptr;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        error(e, "cannot open shader");
        return nullptr;
    }
    if (fseek(f, 0, SEEK_END)) {
        fclose(f);
        error(e, "cannot seek shader");
        return nullptr;
    }
    long n = ftell(f);
    if (n < 0 || n > 1024 * 1024 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        error(e, "invalid shader size");
        return nullptr;
    }
    char *data = static_cast<char *>(malloc(static_cast<size_t>(n) + 1));
    if (!data) {
        fclose(f);
        error(e, "out of memory");
        return nullptr;
    }
    if (fread(data, 1, n, f) != static_cast<size_t>(n)) {
        fclose(f);
        free(data);
        error(e, "cannot read shader");
        return nullptr;
    }
    fclose(f);
    data[n] = 0;
    return data;
}
bool shader_link_files(const char *v, const char *f, uint32_t *p, RenderError *e) {
    char *a = read_shader(v, e);
    if (!a)
        return false;
    char *b = read_shader(f, e);
    if (!b) {
        free(a);
        return false;
    }
    bool ok = shader_link_source(a, b, p, e);
    free(a);
    free(b);
    return ok;
}
void shader_destroy(uint32_t *p) {
    if (p && *p) {
        glDeleteProgram(*p);
        *p = 0;
    }
}
static bool dimensions(int w, int h, RenderError *e) {
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    return (w > 0 && h > 0 && w <= max_size && h <= max_size) || error(e, "invalid texture size");
}
static GLint filter(TextureFilter f) { return f == TextureFilter::linear ? GL_LINEAR : GL_NEAREST; }
static void texture_parameters(TextureFilter f, GLint wrap) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter(f));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter(f));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
}
bool texture_create(Texture *t, int w, int h, TextureFormat format, TextureFilter f, const void *bytes,
                    RenderError *e) {
    if (!t || t->id || !dimensions(w, h, e))
        return error(e, "invalid texture handle/size");
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    GLint old = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &old);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const GLenum colors = format == TextureFormat::mask8 ? GL_RED : GL_RGBA;
    glTexImage2D(GL_TEXTURE_2D, 0, format == TextureFormat::mask8 ? GL_R8 : GL_RGBA8, w, h, 0, colors,
                 GL_UNSIGNED_BYTE, bytes);
    glPixelStorei(GL_UNPACK_ALIGNMENT, old);
    texture_parameters(f, GL_CLAMP_TO_EDGE);
    if (!gl_ok(e, "texture upload")) {
        glDeleteTextures(1, &id);
        return false;
    }
    *t = {id, w, h};
    return true;
}
void texture_destroy(Texture *t) {
    if (t) {
        if (t->id)
            glDeleteTextures(1, &t->id);
        *t = {};
    }
}
bool target_create(RenderTarget *out, int w, int h, bool color, bool depth, TextureFilter f, RenderError *e) {
    if (!out || out->framebuffer || (!color && !depth) || !dimensions(w, h, e))
        return error(e, "invalid target");
    RenderTarget t{};
    t.width = w;
    t.height = h;
    glGenFramebuffers(1, &t.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
    if (color) {
        Texture tex{};
        if (!texture_create(&tex, w, h, TextureFormat::rgba8, f, nullptr, e)) {
            target_destroy(&t);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        t.color = tex.id;
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
    } else {
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }
    if (depth) {
        glGenTextures(1, &t.depth);
        glBindTexture(GL_TEXTURE_2D, t.depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        texture_parameters(TextureFilter::nearest, GL_CLAMP_TO_BORDER);
        const float border[] = {1, 1, 1, 1};
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
    }
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete || !gl_ok(e, "target creation")) {
        target_destroy(&t);
        return error(e, "incomplete render target");
    }
    *out = t;
    return true;
}
void target_destroy(RenderTarget *t) {
    if (t) {
        if (t->color)
            glDeleteTextures(1, &t->color);
        if (t->depth)
            glDeleteTextures(1, &t->depth);
        if (t->framebuffer)
            glDeleteFramebuffers(1, &t->framebuffer);
        *t = {};
    }
}
void target_bind(const RenderTarget *t) {
    glBindFramebuffer(GL_FRAMEBUFFER, t ? t->framebuffer : 0);
    if (t)
        glViewport(0, 0, t->width, t->height);
}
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
static void attribute(unsigned slot, int components, int stride, size_t offset) {
    glVertexAttribPointer(slot, components, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offset));
    glEnableVertexAttribArray(slot);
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
    const size_t base = static_cast<size_t>(a) * m->vertex_count * sizeof(Vertex3D),
                 next = static_cast<size_t>(b) * m->vertex_count * sizeof(Vertex3D);
    attribute(0, 3, sizeof(Vertex3D), base + offsetof(Vertex3D, position));
    attribute(1, 3, sizeof(Vertex3D), base + offsetof(Vertex3D, color));
    attribute(2, 3, sizeof(Vertex3D), base + offsetof(Vertex3D, normal));
    attribute(3, 3, sizeof(Vertex3D), next + offsetof(Vertex3D, position));
    attribute(4, 3, sizeof(Vertex3D), next + offsetof(Vertex3D, normal));
    m->layout_valid = gl_ok(e, "mesh frame layout");
    return m->layout_valid;
}
static void buffer_upload(GLenum target, const void *bytes, size_t size, size_t *capacity, MeshUsage usage) {
    if (usage == MeshUsage::immutable) {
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
bool mesh_upload(Mesh3D *m, const void *vertices, size_t count, unsigned frames, const uint32_t *indices,
                 size_t index_count, MeshUsage usage, RenderError *e) {
    if (!m || !m->vao || !frames || count > INT_MAX || index_count > INT_MAX || (count && !vertices) ||
        (index_count && !indices) || count > static_cast<size_t>(PTRDIFF_MAX) / frames / sizeof(Vertex3D) ||
        index_count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(uint32_t))
        return error(e, "invalid mesh upload");
    if (index_count)
        for (size_t i = 0; i < index_count; ++i)
            if (indices[i] >= count)
                return error(e, "index outside vertex range");
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
    if (m->vertex_count != static_cast<int>(count) || m->frames != frames)
        m->layout_valid = false;
    m->vertex_count = static_cast<int>(count);
    m->frames = frames;
    m->index_count = static_cast<int>(index_count);
    buffer_upload(GL_ARRAY_BUFFER, vertices, count * frames * sizeof(Vertex3D), &m->capacity, usage);
    if (index_count) {
        if (!m->indices)
            glGenBuffers(1, &m->indices);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->indices);
        buffer_upload(GL_ELEMENT_ARRAY_BUFFER, indices, index_count * sizeof(uint32_t), &m->index_capacity,
                      usage);
    }
    if (!gl_ok(e, "mesh upload"))
        return false;
    return mesh_select_frames(m, 0, 0, e);
}
static GLenum primitive_mode(Primitive primitive) {
    return primitive == Primitive::lines    ? GL_LINES
           : primitive == Primitive::points ? GL_POINTS
                                            : GL_TRIANGLES;
}
void mesh_draw(const Mesh3D &m, Primitive primitive) {
    GLenum mode = primitive_mode(primitive);
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElements(mode, m.index_count, GL_UNSIGNED_INT, nullptr);
    else
        glDrawArrays(mode, 0, m.vertex_count);
}
bool mesh_upload_instances(Mesh3D *m, const Instance3D *instances, size_t count, MeshUsage usage,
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
    buffer_upload(GL_ARRAY_BUFFER, instances, count * sizeof(Instance3D), &m->instance_capacity, usage);
    if (!gl_ok(e, "instance upload")) {
        m->instance_count = 0;
        return false;
    }
    m->instance_count = static_cast<int>(count);
    return true;
}
void mesh_draw_instances(const Mesh3D &m, Primitive primitive) {
    if (!m.instance_count)
        return;
    glBindVertexArray(m.vao);
    if (m.index_count)
        glDrawElementsInstanced(primitive_mode(primitive), m.index_count, GL_UNSIGNED_INT, nullptr,
                                m.instance_count);
    else
        glDrawArraysInstanced(primitive_mode(primitive), 0, m.vertex_count, m.instance_count);
}
bool batch2d_create(Batch2D *b, uint32_t program, RenderError *e) {
    if (!b || b->vao || !program)
        return error(e, "invalid batch");
    b->program = program;
    b->viewport_uniform = glGetUniformLocation(program, "viewport");
    b->texture_uniform = glGetUniformLocation(program, "atlas");
    if (b->viewport_uniform < 0 || b->texture_uniform < 0)
        return error(e, "batch shader missing uniforms");
    glGenVertexArrays(1, &b->vao);
    glGenBuffers(1, &b->vbo);
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
    attribute(0, 2, sizeof(Vertex2D), offsetof(Vertex2D, position));
    attribute(1, 2, sizeof(Vertex2D), offsetof(Vertex2D, uv));
    attribute(2, 4, sizeof(Vertex2D), offsetof(Vertex2D, color));
    if (!gl_ok(e, "batch creation")) {
        batch2d_destroy(b);
        return false;
    }
    return true;
}
void batch2d_destroy(Batch2D *b) {
    if (b) {
        if (b->vbo)
            glDeleteBuffers(1, &b->vbo);
        if (b->vao)
            glDeleteVertexArrays(1, &b->vao);
        *b = {};
    }
}
bool batch2d_draw(Batch2D *b, uint32_t tex, const void *vertices, size_t count, int w, int h, Viewport v,
                  RenderError *e, BlendMode blend, const Viewport *clip) {
    if (!b || !b->vao || !tex || w <= 0 || h <= 0 || v.width <= 0 || v.height <= 0 || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(Vertex2D) || (count && !vertices))
        return error(e, "invalid 2D batch");
    if (blend != BlendMode::alpha && blend != BlendMode::opaque && blend != BlendMode::additive)
        return error(e, "invalid blend mode");
    if (clip && (clip->width < 0 || clip->height < 0))
        return error(e, "invalid clip rectangle");
    glViewport(v.x, v.y, v.width, v.height);
    glDisable(GL_DEPTH_TEST);
    if (clip) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(clip->x, clip->y, clip->width, clip->height);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    if (blend == BlendMode::opaque)
        glDisable(GL_BLEND);
    else {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
    }
    glUseProgram(b->program);
    glUniform2f(b->viewport_uniform, static_cast<float>(w), static_cast<float>(h));
    glUniform1i(b->texture_uniform, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
    buffer_upload(GL_ARRAY_BUFFER, vertices, count * sizeof(Vertex2D), &b->capacity, MeshUsage::stream);
    if (count)
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    return gl_ok(e, "2D batch");
}
bool read_rgba(Viewport v, void *pixels, size_t capacity, RenderError *e) {
    if (v.width <= 0 || v.height <= 0 || !pixels ||
        static_cast<size_t>(v.width) > SIZE_MAX / static_cast<size_t>(v.height) / 4 ||
        capacity < static_cast<size_t>(v.width) * v.height * 4)
        return error(e, "invalid readback");
    glReadPixels(v.x, v.y, v.width, v.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return gl_ok(e, "readback");
}
const char *render_device_name() { return reinterpret_cast<const char *>(glGetString(GL_RENDERER)); }
void render_finish() { glFinish(); }
} // namespace veingine
