#include "gl_program.hpp"
#include "base.hpp"
namespace rts::client {
static GLuint compile(GLenum type, const char *path) {
    FILE *f = open_file(path, "rb");
    Array<char> source{};
    GLuint shader{};
    try {
        if (fseek(f, 0, SEEK_END))
            fail("cannot seek shader");
        long n = ftell(f);
        if (n < 0 || n > 1024 * 1024 || fseek(f, 0, SEEK_SET))
            fail("invalid shader");
        resize(source, static_cast<size_t>(n) + 1);
        if (fread(source.data, 1, n, f) != static_cast<size_t>(n))
            fail("cannot read shader");
        source.data[n] = 0;
        fclose(f);
        f = nullptr;
        shader = glCreateShader(type);
        const char *text = source.data;
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048]{};
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            fail("%s", log);
        }
    } catch (...) {
        if (f)
            fclose(f);
        release(source);
        if (shader)
            glDeleteShader(shader);
        throw;
    }
    release(source);
    return shader;
}
GLuint link_program(const char *vertex, const char *fragment) {
    GLuint vs{}, fs{}, program{};
    try {
        vs = compile(GL_VERTEX_SHADER, vertex);
        fs = compile(GL_FRAGMENT_SHADER, fragment);
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048]{};
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            fail("%s", log);
        }
    } catch (...) {
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (program)
            glDeleteProgram(program);
        throw;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}
} // namespace rts::client
