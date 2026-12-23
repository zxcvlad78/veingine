#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/texture_array.hpp"
#include "veingine/assets/texture.hpp"
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
namespace veingine::graphics {
using detail::gl_begin;
using detail::gl_ok;
using detail::render_fail;

static GLuint compile(GLenum type, const char *source, RenderError *e, const GLint *length = nullptr) {
    GLuint shader = glCreateShader(type);
    if (!shader) {
        if (gl_ok(e, "shader creation"))
            render_fail(e, "glCreateShader failed");
        return 0;
    }
    glShaderSource(shader, 1, &source, length);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    const bool success = gl_ok(e, "shader compile");
    if (!ok || !success) {
        if (success) {
            char log[512]{};
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            render_fail(e, log);
        }
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}
// Consumes both compiled shaders on every exit.
static bool link(GLuint vs, GLuint fs, uint32_t *out, RenderError *e) {
    GLuint p = glCreateProgram();
    if (!p) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        if (gl_ok(e, "program creation"))
            render_fail(e, "glCreateProgram failed");
        return false;
    }
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    const bool success = gl_ok(e, "shader link");
    if (!ok || !success) {
        if (success) {
            char log[512]{};
            glGetProgramInfoLog(p, sizeof(log), nullptr, log);
            render_fail(e, log);
        }
        glDeleteShader(vs);
        glDeleteShader(fs);
        glDeleteProgram(p);
        return false;
    }
    // Linked executable is retained by the program; attached shader objects
    // otherwise stay alive even after glDeleteShader until program teardown.
    glDetachShader(p,vs);
    glDetachShader(p,fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if(!gl_ok(e,"shader detach")){
        glDeleteProgram(p);
        return false;
    }
    *out = p;
    return true;
}
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *out, RenderError *e) {
    if (!vertex || !fragment || !out || *out)
        return render_fail(e, "invalid shader input");
    if (!gl_begin(e))
        return false;
    GLuint vs = compile(GL_VERTEX_SHADER, vertex, e);
    if (!vs)
        return false;
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, e);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    return link(vs, fs, out, e);
}
static char *read_shader(const char *path, GLint *length, RenderError *e) {
    if (!path) {
        render_fail(e, "missing shader path");
        return nullptr;
    }
    // Open without waiting on a FIFO. This is an explicit caller path, not
    // an AssetServer root: only bounded regular files can supply GLSL bytes.
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        render_fail(e, "cannot open shader");
        return nullptr;
    }
    struct stat status{};
    constexpr off_t max_shader_bytes = 1024 * 1024;
    if (fstat(fd, &status) || !S_ISREG(status.st_mode) || status.st_size <= 0 ||
        status.st_size > max_shader_bytes) {
        close(fd);
        render_fail(e, "invalid shader file or size");
        return nullptr;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        render_fail(e, "cannot read shader");
        return nullptr;
    }
    const size_t bytes = static_cast<size_t>(status.st_size);
    char *data = static_cast<char *>(malloc(bytes));
    if (!data) {
        fclose(f);
        render_fail(e, "out of memory");
        return nullptr;
    }
    const bool read_ok = fread(data, 1, bytes, f) == bytes && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!read_ok) {
        free(data);
        render_fail(e, "cannot read complete shader");
        return nullptr;
    }
    if (memchr(data, 0, bytes)) {
        free(data);
        render_fail(e, "shader file contains embedded NUL");
        return nullptr;
    }
    *length = static_cast<GLint>(bytes);
    return data;
}
static GLuint compile_file(GLenum type, const char *path, RenderError *e) {
    GLint length{};
    char *source = read_shader(path, &length, e);
    if (!source)
        return 0;
    // Exact GL source length, no extra terminator allocation or tainted index.
    GLuint shader = compile(type, source, e, &length);
    free(source);
    return shader;
}
bool shader_link_files(const char *v, const char *f, uint32_t *p, RenderError *e) {
    if (!v || !f || !p || *p)
        return render_fail(e, "invalid shader input");
    if (!gl_begin(e))
        return false;
    GLuint vs = compile_file(GL_VERTEX_SHADER, v, e);
    if (!vs)
        return false;
    GLuint fs = compile_file(GL_FRAGMENT_SHADER, f, e);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    return link(vs, fs, p, e);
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
    return (w > 0 && h > 0 && w <= max_size && h <= max_size) || render_fail(e, "invalid texture size");
}
static void texture_parameters(TextureFilter f, GLint wrap, GLenum target = GL_TEXTURE_2D) {
    const GLint mag = f == TextureFilter::nearest ? GL_NEAREST : GL_LINEAR;
    const GLint min = f == TextureFilter::trilinear ? GL_LINEAR_MIPMAP_LINEAR : mag;
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, min);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, mag);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap);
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
// GL owner, tightly packed or null CPU pixels; caller owns binding restoration.
static GLuint allocate_storage(int w, int h, GLenum internal_format, GLenum colors, GLenum type,
                               TextureFilter filter, GLenum wrap, const void *bytes) {
    GLuint id = 0;
    glGenTextures(1, &id);
    if (!id)
        return 0;
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal_format), w, h, 0, colors, type, bytes);
    texture_parameters(filter, wrap);
    return id;
}

static bool texture_gl_format(TextureFormat format, GLenum &internal_format, GLenum &colors) {
    switch (format) {
    case TextureFormat::mask8: internal_format = GL_R8; colors = GL_RED; return true;
    case TextureFormat::rgba8: internal_format = GL_RGBA8; colors = GL_RGBA; return true;
    case TextureFormat::srgb8_alpha8: internal_format = GL_SRGB8_ALPHA8; colors = GL_RGBA; return true;
    default: return false;
    }
}
static GLuint allocate_texture(int w, int h, TextureFormat format, TextureFilter filter,
                               const void *bytes) {
    GLenum internal_format{}, colors{};
    if (!texture_gl_format(format, internal_format, colors))
        return 0;
    const GLuint id = allocate_storage(w, h, internal_format, colors, GL_UNSIGNED_BYTE,
                                       filter, GL_CLAMP_TO_EDGE, bytes);
    if (id && format == TextureFormat::mask8) {
        // Define mask sampling once in texture state: white RGB, stored coverage
        // in alpha. All sprite/UI shaders use the same path, with no draw branches.
        const GLint swizzle[]{GL_ONE, GL_ONE, GL_ONE, GL_RED};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    }
    if (id && filter == TextureFilter::trilinear)
        glGenerateMipmap(GL_TEXTURE_2D);
    return id;
}

// Keep the GPU-generated, correctly color-space-filtered RGB mip bytes. Only
// alpha is rescaled from the histogram at each level, independently of other
// levels/layers. This avoids accumulating alpha boosts while downsampling.
// Fully transparent/opaque samples remain unchanged.
static bool reweight_coverage(uint8_t *pixels, size_t count, unsigned channels,
                              unsigned cutoff, long double desired) {
    constexpr unsigned max_byte = UINT8_MAX;
    size_t histogram[max_byte + 1]{};
    const unsigned alpha = channels - 1;
    for (size_t i = 0; i < count; ++i)
        ++histogram[pixels[i * channels + alpha]];
    size_t covered = 0;
    unsigned best = cutoff;
    long double best_error = static_cast<long double>(count) + 1;
    for (unsigned threshold = max_byte; threshold > 0; --threshold) {
        covered += histogram[threshold];
        const long double diff = static_cast<long double>(covered) - desired;
        const long double error = diff < 0 ? -diff : diff;
        const unsigned distance = threshold > cutoff ? threshold - cutoff : cutoff - threshold;
        const unsigned previous = best > cutoff ? best - cutoff : cutoff - best;
        if (error < best_error || (error == best_error && distance < previous)) {
            best_error = error;
            best = threshold;
        }
    }
    if (best == cutoff)
        return false;
    // Integer floor, not nearest rounding, so alpha < best never crosses the
    // requested cutoff. Clamping preserves the two endpoints explicitly.
    uint8_t remap[max_byte + 1]{};
    for (unsigned i = 1; i < max_byte; ++i) {
        const unsigned value = i * cutoff / best;
        remap[i] = static_cast<uint8_t>(value < max_byte ? value : max_byte);
    }
    remap[max_byte] = max_byte;
    for (size_t i = 0; i < count; ++i) {
        auto &value = pixels[i * channels + alpha];
        value = remap[value];
    }
    return true;
}
static bool valid_alpha_cutoff(TextureFilter filter, float cutoff) {
    return cutoff >= 0 && cutoff <= 1 && (cutoff == 0 || filter == TextureFilter::trilinear);
}
// The caller has bound its new texture, forced unpack alignment, and generated
// the whole mip chain. Use one scratch buffer no larger than the first lower mip
// (<= half base area), plus one coverage ratio per layer. No runtime allocations.
static bool preserve_mip_coverage(GLenum target, GLenum colors, int w, int h, int layers,
                                  unsigned channels, const void *base, float cutoff,
                                  RenderError *e) {
    if (cutoff == 0 || (w == 1 && h == 1))
        return true;
    const size_t base_bytes = assets::texture_array_pixel_size(uint32_t(w), uint32_t(h),
                                                               uint32_t(layers), channels);
    const int first_w = w > 1 ? w / 2 : 1, first_h = h > 1 ? h / 2 : 1;
    const size_t scratch_bytes = assets::texture_array_pixel_size(uint32_t(first_w), uint32_t(first_h),
                                                                  uint32_t(layers), channels);
    if (!base_bytes || !scratch_bytes || size_t(layers) > SIZE_MAX / sizeof(long double))
        return render_fail(e, "invalid alpha mip storage size");
    auto *pixels = static_cast<uint8_t *>(malloc(scratch_bytes));
    auto *ratios = static_cast<long double *>(malloc(size_t(layers) * sizeof(long double)));
    if (!pixels || !ratios) {
        free(pixels);
        free(ratios);
        return render_fail(e, "alpha mip allocation failed");
    }
    // Match the shader's normalized alpha >= cutoff comparison.
    unsigned cutoff_byte = 1;
    while (float(cutoff_byte) / float(UINT8_MAX) < cutoff)
        ++cutoff_byte;
    const size_t base_count = base_bytes / size_t(layers) / channels;
    const auto *source = static_cast<const uint8_t *>(base);
    for (int layer = 0; layer < layers; ++layer) {
        size_t covered = 0;
        for (size_t i = 0; i < base_count; ++i)
            covered += source[i * channels + channels - 1] >= cutoff_byte;
        ratios[layer] = static_cast<long double>(covered) / base_count;
        source += base_count * channels;
    }
    const auto old_pack = pixel_begin(true);
    GLint image_height = 0, skip_images = 0;
    if (target == GL_TEXTURE_2D_ARRAY) {
        glGetIntegerv(GL_PACK_IMAGE_HEIGHT, &image_height);
        glGetIntegerv(GL_PACK_SKIP_IMAGES, &skip_images);
        glPixelStorei(GL_PACK_IMAGE_HEIGHT, 0);
        glPixelStorei(GL_PACK_SKIP_IMAGES, 0);
    }
    bool ok = true;
    w = first_w;
    h = first_h;
    for (GLint level = 1;; ++level) {
        glGetTexImage(target, level, colors, GL_UNSIGNED_BYTE, pixels);
        if (!gl_ok(e, "read generated alpha mip")) {
            ok = false;
            break;
        }
        const size_t count = size_t(w) * size_t(h);
        bool changed = false;
        for (int layer = 0; layer < layers; ++layer)
            changed |= reweight_coverage(pixels + size_t(layer) * count * channels, count,
                                         channels, cutoff_byte, ratios[layer] * count);
        if (changed) {
            if (target == GL_TEXTURE_2D)
                glTexSubImage2D(target, level, 0, 0, w, h, colors, GL_UNSIGNED_BYTE, pixels);
            else
                glTexSubImage3D(target, level, 0, 0, 0, w, h, layers, colors, GL_UNSIGNED_BYTE, pixels);
            if (!gl_ok(e, "upload rescaled alpha mip")) {
                ok = false;
                break;
            }
        }
        if (w == 1 && h == 1)
            break;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    if (target == GL_TEXTURE_2D_ARRAY) {
        glPixelStorei(GL_PACK_IMAGE_HEIGHT, image_height);
        glPixelStorei(GL_PACK_SKIP_IMAGES, skip_images);
    }
    pixel_end(true, old_pack);
    free(ratios);
    free(pixels);
    return ok;
}

static GLuint allocate_color_target(int w, int h, TargetColorFormat format, TextureFilter filter) {
    switch (format) {
    case TargetColorFormat::rgba8:
        return allocate_storage(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, filter, GL_CLAMP_TO_EDGE, nullptr);
    case TargetColorFormat::rgba16f:
        return allocate_storage(w, h, GL_RGBA16F, GL_RGBA, GL_FLOAT, filter, GL_CLAMP_TO_EDGE, nullptr);
    default:
        return 0;
    }
}

static GLuint allocate_depth_target(int w, int h) {
    const GLuint id = allocate_storage(w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT,
                                       TextureFilter::nearest, GL_CLAMP_TO_BORDER, nullptr);
    if (id) {
        const float border[] = {1, 1, 1, 1};
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    }
    return id;
}
bool texture_create(Texture *t, int w, int h, TextureFormat format, TextureFilter f, const void *bytes,
                    RenderError *e, float alpha_cutoff) {
    if (!t || t->id || !texture_storage_channels(format) ||
        (f != TextureFilter::nearest && f != TextureFilter::linear &&
         f != TextureFilter::trilinear) || (f == TextureFilter::trilinear && !bytes) ||
        !valid_alpha_cutoff(f, alpha_cutoff) || w <= 0 || h <= 0)
        return render_fail(e, "invalid texture handle/size/filter/data");
    if (!gl_begin(e) || !dimensions(w, h, e))
        return false;
    GLint binding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
    const auto old = pixel_begin(false);
    GLuint id = allocate_texture(w, h, format, f, bytes);
    bool coverage_ok = true;
    if (id && alpha_cutoff > 0) {
        coverage_ok = gl_ok(e, "texture mip generation") &&
                      preserve_mip_coverage(GL_TEXTURE_2D, format == TextureFormat::mask8 ? GL_RED : GL_RGBA,
                                            w, h, 1, texture_storage_channels(format), bytes, alpha_cutoff, e);
    }
    pixel_end(false, old);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(binding));
    const bool success = gl_ok(e, "texture upload");
    if (!id || !success || !coverage_ok) {
        if (id)
            glDeleteTextures(1, &id);
        if (success && coverage_ok)
            render_fail(e, "texture generation failed");
        return false;
    }
    *t = {id, w, h, format};
    return true;
}
bool texture_update(const Texture &t,const void *bytes,size_t size,RenderError *e){
    GLenum internal{},format{};
    const unsigned channels=texture_storage_channels(t.format);
    if(!t.id||!bytes||!channels||t.width<=0||t.height<=0||
       size_t(t.width)>SIZE_MAX/channels/size_t(t.height)||
       size!=size_t(t.width)*t.height*channels||!texture_gl_format(t.format,internal,format))
        return render_fail(e,"invalid texture update");
    if(!gl_begin(e))return false;
    GLint binding{},filter{},w{},h{},actual{};
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
    glBindTexture(GL_TEXTURE_2D,t.id);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&filter);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&h);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&actual);
    bool ok=gl_ok(e,"texture update validation");
    if(ok&&(w!=t.width||h!=t.height||GLenum(actual)!=internal||(filter!=GL_NEAREST&&filter!=GL_LINEAR)))
        ok=render_fail(e,"texture update requires matching non-mipmapped storage");
    if(ok){const auto old=pixel_begin(false);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,format,GL_UNSIGNED_BYTE,bytes);
        pixel_end(false,old);ok=gl_ok(e,"texture update pixels");}
    glBindTexture(GL_TEXTURE_2D,GLuint(binding));
    return gl_ok(e,"texture update restore")&&ok;
}
void texture_destroy(Texture *t) {
    if (t) {
        if (t->id)
            glDeleteTextures(1, &t->id);
        *t = {};
    }
}
bool texture_array_create(TextureArray *out, int w, int h, int layers, TextureFormat format,
                          TextureFilter f, const void *bytes, size_t byte_count, RenderError *e, float alpha_cutoff) {
    GLenum internal_format{}, colors{};
    const size_t required = w > 0 && h > 0 && layers > 0
        ? assets::texture_array_pixel_size(static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                                           static_cast<uint32_t>(layers), texture_storage_channels(format))
        : 0;
    if (!out || out->id || !bytes || !required || byte_count != required ||
        !texture_gl_format(format, internal_format, colors) ||
        (f != TextureFilter::nearest && f != TextureFilter::linear && f != TextureFilter::trilinear) ||
        !valid_alpha_cutoff(f, alpha_cutoff))
        return render_fail(e, "invalid texture array handle/size/filter/data");
    if (!gl_begin(e) || !dimensions(w, h, e))
        return false;
    GLint max_layers = 0;
    glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &max_layers);
    if (layers > max_layers)
        return render_fail(e, "invalid texture array layer count");
    GLint binding = 0, image_height = 0, skip_images = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &binding);
    glGetIntegerv(GL_UNPACK_IMAGE_HEIGHT, &image_height);
    glGetIntegerv(GL_UNPACK_SKIP_IMAGES, &skip_images);
    const auto old = pixel_begin(false);
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    glPixelStorei(GL_UNPACK_SKIP_IMAGES, 0);
    GLuint id = 0;
    bool coverage_ok = true;
    glGenTextures(1, &id);
    if (id) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, id);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(internal_format), w, h, layers,
                     0, colors, GL_UNSIGNED_BYTE, bytes);
        texture_parameters(f, GL_REPEAT, GL_TEXTURE_2D_ARRAY);
        if (format == TextureFormat::mask8) {
            const GLint swizzle[]{GL_ONE, GL_ONE, GL_ONE, GL_RED};
            glTexParameteriv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
        }
        if (f == TextureFilter::trilinear)
            glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
        if (alpha_cutoff > 0)
            coverage_ok = gl_ok(e, "texture array mip generation") &&
                          preserve_mip_coverage(GL_TEXTURE_2D_ARRAY, colors, w, h, layers,
                                                texture_storage_channels(format), bytes, alpha_cutoff, e);
    }
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, image_height);
    glPixelStorei(GL_UNPACK_SKIP_IMAGES, skip_images);
    pixel_end(false, old);
    glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(binding));
    const bool success = gl_ok(e, "texture array upload");
    if (!id || !success || !coverage_ok) {
        if (id) glDeleteTextures(1, &id);
        if (success && coverage_ok) render_fail(e, "texture array generation failed");
        return false;
    }
    *out = {id, w, h, layers, format};
    return true;
}
void texture_array_destroy(TextureArray *t) {
    if (t) {
        if (t->id) glDeleteTextures(1, &t->id);
        *t = {};
    }
}
bool target_create(RenderTarget *out, int w, int h, TargetColorFormat format, bool depth,
                   TextureFilter f, RenderError *e) {
    const bool color = format != TargetColorFormat::none;
    if (!out || out->framebuffer || out->color || out->depth || (!color && !depth) ||
        (format != TargetColorFormat::none && format != TargetColorFormat::rgba8 &&
         format != TargetColorFormat::rgba16f) ||
        (f != TextureFilter::nearest && f != TextureFilter::linear) || w <= 0 || h <= 0)
        return render_fail(e, "invalid target");
    if (!gl_begin(e) || !dimensions(w, h, e))
        return false;
    RenderTarget t{};
    t.width = w;
    t.height = h;
    t.color_format = format;
    GLint draw = 0, read = 0, texture = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGenFramebuffers(1, &t.framebuffer);
    GLenum status = GL_FRAMEBUFFER_UNDEFINED;
    if (t.framebuffer) {
        glBindFramebuffer(GL_FRAMEBUFFER, t.framebuffer);
        const auto old = pixel_begin(false);
        if (color) {
            t.color = allocate_color_target(w, h, format, f);
            if (t.color)
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
        } else {
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
        }
        if (depth) {
            t.depth = allocate_depth_target(w, h);
            if (t.depth)
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
        }
        pixel_end(false, old);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read));
    const bool success = gl_ok(e, "target creation");
    if (!success || !t.framebuffer || (color && !t.color) || (depth && !t.depth) ||
        status != GL_FRAMEBUFFER_COMPLETE) {
        target_destroy(&t);
        if (success && e)
            snprintf(e->message, sizeof(e->message), "incomplete render target: 0x%x", status);
        return false;
    }
    *out = t;
    return true;
}
bool target_create(RenderTarget *out, int w, int h, bool color, bool depth, TextureFilter f,
                   RenderError *e) {
    return target_create(out, w, h, color ? TargetColorFormat::rgba8 : TargetColorFormat::none,
                         depth, f, e);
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
    if (v.width <= 0 || v.height <= 0 || !pixels || int64_t(v.x) + v.width > INT32_MAX ||
        int64_t(v.y) + v.height > INT32_MAX ||
        static_cast<size_t>(v.width) > SIZE_MAX / static_cast<size_t>(v.height) / 4 ||
        capacity < static_cast<size_t>(v.width) * v.height * 4)
        return render_fail(e, "invalid readback");
    if (!gl_begin(e))
        return false;
    const auto old = pixel_begin(true);
    glReadPixels(v.x, v.y, v.width, v.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    pixel_end(true, old);
    return gl_ok(e, "readback");
}
const char *render_device_name() { return reinterpret_cast<const char *>(glGetString(GL_RENDERER)); }
void render_finish() { glFinish(); }
} // namespace veingine::graphics
