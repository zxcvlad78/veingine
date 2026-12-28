#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/read_pass.hpp"
#include <errno.h>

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
// A single owner-GL lifecycle for string, compatibility-file and typed
// asset stages. Stage acquisition is deliberately sequential: a failed
// vertex never reads/compiles the fragment, and no path leaks a shader.
template<class CompileStage>
static bool link_pair(CompileStage stage, uint32_t *out, RenderError *error) {
    if (!gl_begin(error))
        return false;
    const GLuint vs = stage(GL_VERTEX_SHADER);
    if (!vs)
        return false;
    const GLuint fs = stage(GL_FRAGMENT_SHADER);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    return link(vs, fs, out, error);
}
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *out, RenderError *error) {
    if (!vertex || !fragment || !out || *out)
        return render_fail(error, "invalid shader input");
    return link_pair([&](GLenum type) {
        return compile(type, type == GL_VERTEX_SHADER ? vertex : fragment, error);
    }, out, error);
}
namespace {
bool file_error(assets::AssetError status, RenderError *error) {
    switch (status.status) {
    case assets::ASSET_DECODE:
        return render_fail(error, "shader file contains embedded NUL");
    case assets::ASSET_INVALID:
    case assets::ASSET_LIMIT:
        return render_fail(error, "invalid shader file or size");
    case assets::ASSET_MEMORY:
        return render_fail(error, "out of memory");
    case assets::ASSET_IO:
        return render_fail(error, status.detail == EINVAL ? "invalid shader file or size" :
                           "cannot open or read complete shader");
    default:
        return render_fail(error, "cannot read shader");
    }
}
GLuint compile_span(GLenum type, const assets::ShaderSource &source, RenderError *error) {
    // The owning asset loader already checked every source byte. Native
    // custom loaders claiming this type tag must obey the same contract.
    if (!source.bytes || !source.size || source.size > size_t(INT32_MAX)) {
        render_fail(error, "invalid shader source span");
        return 0;
    }
    const GLint length = GLint(source.size);
    return compile(type, source.bytes, error, &length);
}
GLuint compile_file(GLenum type, const char *path, RenderError *error) {
    // Preserve the published direct-path API's historical one-MiB limit.
    // Portable asset requests use their own configured source budget.
    constexpr size_t legacy_file_limit = 1024 * 1024;
    assets::ShaderSourceFile source{};
    const auto status = assets::shader_source_read_file(path, legacy_file_limit, &source);
    if (status.status != assets::ASSET_OK) {
        file_error(status, error);
        return 0;
    }
    const GLuint result = compile_span(type, {source.bytes, source.size}, error);
    assets::shader_source_free_file(&source);
    return result;
}
bool same(assets::AssetHandle a, assets::AssetHandle b) {
    return a.owner == b.owner && a.slot == b.slot && a.generation == b.generation;
}
// Only settled, successful dependency revisions are admitted. A failed
// reload can leave a previously ready AssetServer payload resident; that
// old payload must not silently combine with a newly published other stage.
const assets::ShaderSource *source(const assets::AssetServer *server, assets::AssetHandle handle,
                                   uint64_t *revision) {
    assets::AssetInfo info{};
    if (assets::asset_info(server, handle, &info) != assets::ASSET_OK ||
        info.state != assets::ASSET_READY || info.pending || info.error.status != assets::ASSET_OK)
        return nullptr;
    return static_cast<const assets::ShaderSource *>(
        assets::asset_get_ready(server, handle, info.type, assets::shader_source_type_tag(), revision));
}
} // namespace

bool shader_link_files(const char *v, const char *f, uint32_t *p, RenderError *error) {
    if (!v || !f || !p || *p)
        return render_fail(error, "invalid shader input");
    return link_pair([&](GLenum type) {
        return compile_file(type, type == GL_VERTEX_SHADER ? v : f, error);
    }, p, error);
}
bool shader_asset_program_update(const assets::AssetServer *server, assets::AssetHandle vertex,
                                 assets::AssetHandle fragment, ShaderAssetProgram *out, RenderError *error) {
    if (!server || !out)
        return render_fail(error, "invalid shader asset binding");
    uint64_t vr{}, fr{};
    const auto *v = source(server, vertex, &vr);
    const auto *f = source(server, fragment, &fr);
    if (!v || !f)
        return render_fail(error, "shader asset not ready or last load failed");
    if (out->program && same(out->vertex, vertex) && same(out->fragment, fragment) &&
        out->vertex_revision == vr && out->fragment_revision == fr)
        return true;
    uint32_t program{};
    if (!link_pair([&](GLenum type) {
        return compile_span(type, type == GL_VERTEX_SHADER ? *v : *f, error);
    }, &program, error))
        return false;
    shader_destroy(&out->program);
    *out = {program, vertex, fragment, vr, fr};
    return true;
}
void shader_asset_program_destroy(ShaderAssetProgram *program) {
    if (program) {
        shader_destroy(&program->program);
        *program = {};
    }
}
void shader_destroy(uint32_t *p) {
    if (p && *p) {
        glDeleteProgram(*p);
        *p = 0;
    }
}

} // namespace veingine::graphics
