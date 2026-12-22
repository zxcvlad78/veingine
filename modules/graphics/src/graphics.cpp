#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::graphics {
using detail::error;
using detail::gl_ok;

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
    if (!p) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return error(e, "glCreateProgram failed");
    }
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
// The public API takes CPU memory, not a PBO offset. Force tightly packed rows
// even when a client has customized GL pixel-store state, then restore it.
struct PixelTransfer {
    GLint alignment{}, row_length{}, skip_rows{}, skip_pixels{}, buffer{};
};
static PixelTransfer pixel_begin(bool pack) {
    const GLenum alignment = pack ? GL_PACK_ALIGNMENT : GL_UNPACK_ALIGNMENT,
                 row = pack ? GL_PACK_ROW_LENGTH : GL_UNPACK_ROW_LENGTH,
                 skip_rows = pack ? GL_PACK_SKIP_ROWS : GL_UNPACK_SKIP_ROWS,
                 skip_pixels = pack ? GL_PACK_SKIP_PIXELS : GL_UNPACK_SKIP_PIXELS,
                 binding = pack ? GL_PIXEL_PACK_BUFFER_BINDING : GL_PIXEL_UNPACK_BUFFER_BINDING,
                 target = pack ? GL_PIXEL_PACK_BUFFER : GL_PIXEL_UNPACK_BUFFER;
    PixelTransfer old{};
    glGetIntegerv(alignment, &old.alignment);
    glGetIntegerv(row, &old.row_length);
    glGetIntegerv(skip_rows, &old.skip_rows);
    glGetIntegerv(skip_pixels, &old.skip_pixels);
    glGetIntegerv(binding, &old.buffer);
    glBindBuffer(target, 0);
    glPixelStorei(alignment, 1);
    glPixelStorei(row, 0);
    glPixelStorei(skip_rows, 0);
    glPixelStorei(skip_pixels, 0);
    return old;
}
static void pixel_end(bool pack, const PixelTransfer &old) {
    glPixelStorei(pack ? GL_PACK_ALIGNMENT : GL_UNPACK_ALIGNMENT, old.alignment);
    glPixelStorei(pack ? GL_PACK_ROW_LENGTH : GL_UNPACK_ROW_LENGTH, old.row_length);
    glPixelStorei(pack ? GL_PACK_SKIP_ROWS : GL_UNPACK_SKIP_ROWS, old.skip_rows);
    glPixelStorei(pack ? GL_PACK_SKIP_PIXELS : GL_UNPACK_SKIP_PIXELS, old.skip_pixels);
    glBindBuffer(pack ? GL_PIXEL_PACK_BUFFER : GL_PIXEL_UNPACK_BUFFER, old.buffer);
}
bool texture_create(Texture *t, int w, int h, TextureFormat format, TextureFilter f, const void *bytes,
                    RenderError *e) {
    if (!t || t->id || (format != TextureFormat::mask8 && format != TextureFormat::rgba8) ||
        (f != TextureFilter::nearest && f != TextureFilter::linear) || !dimensions(w, h, e))
        return error(e, "invalid texture handle/size");
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    const auto old = pixel_begin(false);
    const GLenum colors = format == TextureFormat::mask8 ? GL_RED : GL_RGBA;
    glTexImage2D(GL_TEXTURE_2D, 0, format == TextureFormat::mask8 ? GL_R8 : GL_RGBA8, w, h, 0, colors,
                 GL_UNSIGNED_BYTE, bytes);
    pixel_end(false, old);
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
    if (!out || out->framebuffer || (!color && !depth) ||
        (f != TextureFilter::nearest && f != TextureFilter::linear) || !dimensions(w, h, e))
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
        const auto old = pixel_begin(false);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        pixel_end(false, old);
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
bool read_rgba(Viewport v, void *pixels, size_t capacity, RenderError *e) {
    if (v.width <= 0 || v.height <= 0 || !pixels ||
        static_cast<size_t>(v.width) > SIZE_MAX / static_cast<size_t>(v.height) / 4 ||
        capacity < static_cast<size_t>(v.width) * v.height * 4)
        return error(e, "invalid readback");
    const auto old = pixel_begin(true);
    glReadPixels(v.x, v.y, v.width, v.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    pixel_end(true, old);
    return gl_ok(e, "readback");
}
const char *render_device_name() { return reinterpret_cast<const char *>(glGetString(GL_RENDERER)); }
void render_finish() { glFinish(); }
} // namespace veingine::graphics
