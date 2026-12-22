#include "renderer.hpp"
#include <GL/glew.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <math.h>
namespace rts::client {
using glm::mat4;
using glm::vec2;
using glm::vec3;
using glm::vec4;
static constexpr float pi = 3.14159265358979323846f;

struct Vertex {
    vec3 p, c, n;
};
static_assert(sizeof(Vertex) == 9 * sizeof(float));
using Vertices = Array<Vertex>;
static void tri(Vertices &v, vec3 a, vec3 b, vec3 c, vec3 color) {
    auto cross = glm::cross(b - a, c - a);
    auto n = glm::length(cross) > 0 ? glm::normalize(cross) : vec3{0, 1, 0};
    push(v, Vertex{a, color, n});
    push(v, Vertex{b, color, n});
    push(v, Vertex{c, color, n});
}
static void quad(Vertices &v, vec3 a, vec3 b, vec3 c, vec3 d, vec3 color) {
    tri(v, a, b, c, color);
    tri(v, a, c, d, color);
}
static void ring(Vertices &v, const VisualSettings &settings, vec3 pos, const IndicatorSettings &indicator) {
    const int segments = settings.ring_segments;
    const auto tint = indicator.color;
    const float inner = indicator.inner, outer = indicator.outer;
    pos.y += indicator.y;
    for (int i = 0; i < segments; ++i) {
        float a = 2 * pi * static_cast<float>(i) / segments,
              b = 2 * pi * static_cast<float>(i + 1) / segments;
        vec3 u{cosf(a), 0, sinf(a)}, w{cosf(b), 0, sinf(b)};
        vec3 a0 = pos + u * inner, a1 = pos + u * outer, b1 = pos + w * outer, b0 = pos + w * inner;
        float offset = pos.y - terrain_height(settings.terrain, pos.x, pos.z);
        vec3 *points[] = {&a0, &a1, &b1, &b0};
        for (auto *q : points)
            q->y = terrain_height(settings.terrain, q->x, q->z) + offset;
        quad(v, a0, a1, b1, b0, tint);
    }
}
static void path_join(char *out, size_t cap, const char *root, const char *dir, const char *name,
                      const char *suffix) {
    int n = snprintf(out, cap, "%s/%s/%s%s", root, dir, name, suffix);
    if (n < 0 || static_cast<size_t>(n) >= cap)
        fail("asset path too long");
}
static GLuint compile_shader(GLenum type, const char *path) {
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
struct Program {
    GLuint id{};
    GLint projection{}, model{}, mix{}, lit{}, light{}, shadow_pass{}, shadow_map{}, eye{};
};
static Program make_program(const char *root, const VisualSettings &settings) {
    char path[4096];
    GLuint vs = 0, fs = 0;
    Program p{};
    try {
        int n = snprintf(path, sizeof(path), "%s/%s", root, settings.vertex_shader);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(path))
            fail("shader path too long");
        vs = compile_shader(GL_VERTEX_SHADER, path);
        n = snprintf(path, sizeof(path), "%s/%s", root, settings.fragment_shader);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(path))
            fail("shader path too long");
        fs = compile_shader(GL_FRAGMENT_SHADER, path);
        p.id = glCreateProgram();
        glAttachShader(p.id, vs);
        glAttachShader(p.id, fs);
        glLinkProgram(p.id);
        GLint ok = 0;
        glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048]{};
            glGetProgramInfoLog(p.id, sizeof(log), nullptr, log);
            fail("%s", log);
        }
        p.projection = glGetUniformLocation(p.id, "view_projection");
        p.model = glGetUniformLocation(p.id, "model");
        p.mix = glGetUniformLocation(p.id, "frame_mix");
        p.lit = glGetUniformLocation(p.id, "lit");
        p.light = glGetUniformLocation(p.id, "light_view_projection");
        p.shadow_pass = glGetUniformLocation(p.id, "shadow_pass");
        p.shadow_map = glGetUniformLocation(p.id, "shadow_map");
        p.eye = glGetUniformLocation(p.id, "eye");
    } catch (...) {
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (p.id)
            glDeleteProgram(p.id);
        throw;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}
static void object(const Program &p, const mat4 &transform, float blend, int lit) {
    glUniformMatrix4fv(p.model, 1, GL_FALSE, glm::value_ptr(transform));
    glUniform1f(p.mix, blend);
    glUniform1i(p.lit, lit);
}
static void use(const Program &p, const mat4 &m) {
    glUseProgram(p.id);
    glUniformMatrix4fv(p.projection, 1, GL_FALSE, glm::value_ptr(m));
    object(p, mat4(1), 0, 1);
}
static void shadow(const Program &p, const mat4 &matrix, bool depth) {
    glUniformMatrix4fv(p.light, 1, GL_FALSE, glm::value_ptr(matrix));
    glUniform1i(p.shadow_pass, depth);
    glUniform1i(p.shadow_map, 0);
}
static void material_uniforms(const Program &p, const VisualSettings &s) {
    glUseProgram(p.id);
    glUniform3fv(glGetUniformLocation(p.id, "sun_direction"), 1, glm::value_ptr(s.sun));
    glUniform3f(glGetUniformLocation(p.id, "light_parameters"), s.ambient, s.ambient_up, s.diffuse);
    glUniform3fv(glGetUniformLocation(p.id, "warm_color"), 1, glm::value_ptr(s.warm));
    glUniform3fv(glGetUniformLocation(p.id, "cool_color"), 1, glm::value_ptr(s.cool));
    glUniform4f(glGetUniformLocation(p.id, "fog_parameters"), s.fog_start, s.fog_end, s.fog_strength,
                s.saturation);
    glUniform3fv(glGetUniformLocation(p.id, "fog_color"), 1, glm::value_ptr(s.fog_color));
    glUniform2f(glGetUniformLocation(p.id, "shadow_bias"), s.bias_min, s.bias_slope);
    glUniform2fv(glGetUniformLocation(p.id, "texture_frequency"), 1, glm::value_ptr(s.texture_frequency));
    glUniform3fv(glGetUniformLocation(p.id, "grain_weights"), 1, glm::value_ptr(s.grain_weights));
    glUniform3fv(glGetUniformLocation(p.id, "soil_color"), 1, glm::value_ptr(s.soil));
    glUniform3f(glGetUniformLocation(p.id, "soil_parameters"), s.soil_weight, s.soil_start, s.soil_end);
}
struct ShadowMap {
    GLuint fbo{}, texture{};
};
static ShadowMap make_shadows(int shadow_resolution) {
    ShadowMap s{};
    glGenFramebuffers(1, &s.fbo);
    glGenTextures(1, &s.texture);
    glBindTexture(GL_TEXTURE_2D, s.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadow_resolution, shadow_resolution, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glBindFramebuffer(GL_FRAMEBUFFER, s.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s.texture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        glDeleteTextures(1, &s.texture);
        glDeleteFramebuffers(1, &s.fbo);
        fail("shadow map incomplete");
    }
    return s;
}
struct Mesh {
    GLuint vao{}, vbo{};
    GLsizei count{};
    unsigned frames{1}, frame_a{}, frame_b{};
    bool layout_valid{};
    size_t capacity{};
    float duration{1};
};
static void init_mesh(Mesh &m) {
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
}
static void free_mesh(Mesh &m) {
    if (m.vbo)
        glDeleteBuffers(1, &m.vbo);
    if (m.vao)
        glDeleteVertexArrays(1, &m.vao);
    m = {};
}
static void attrib(unsigned loc, size_t offset) {
    glVertexAttribPointer(loc, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void *>(offset));
    glEnableVertexAttribArray(loc);
}
static void layout(Mesh &m, unsigned a, unsigned b) {
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    if (m.layout_valid && a == m.frame_a && b == m.frame_b)
        return;
    m.frame_a = a;
    m.frame_b = b;
    m.layout_valid = true;
    const auto base = static_cast<size_t>(a) * m.count * sizeof(Vertex),
               next = static_cast<size_t>(b) * m.count * sizeof(Vertex);
    attrib(0, base + offsetof(Vertex, p));
    attrib(1, base + offsetof(Vertex, c));
    attrib(2, base + offsetof(Vertex, n));
    attrib(3, next + offsetof(Vertex, p));
    attrib(4, next + offsetof(Vertex, n));
}
static void load_mesh(Mesh &m, const Vertices &v, GLenum mode, unsigned frames = 1) {
    m.frames = frames;
    auto count = static_cast<GLsizei>(v.size / frames);
    if (count != m.count)
        m.layout_valid = false;
    m.count = count;
    size_t size = v.size * sizeof(Vertex);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    if (mode == GL_STATIC_DRAW) {
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(size), v.data, mode);
        m.capacity = size;
    } else {
        if (size > m.capacity) {
            m.capacity = max_value(size, m.capacity * 2);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m.capacity), nullptr, mode);
        }
        if (size)
            glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(size), v.data);
    }
    layout(m, 0, 0);
}
static void mesh_file(Mesh &m, const char *path) {
    FILE *f = open_file(path, "rb");
    Vertices data{};
    try {
        char magic[4]{};
        uint32_t vertices{}, frames{};
        float seconds{};
        if (fread(magic, 1, 4, f) != 4 || fread(&vertices, 4, 1, f) != 1 || fread(&frames, 4, 1, f) != 1 ||
            fread(&seconds, 4, 1, f) != 1 || memcmp(magic, "RTM1", 4) || !vertices || vertices % 3 ||
            vertices > 1000000 || !frames || frames > 120 || !isfinite(seconds) || seconds <= 0)
            fail("invalid mesh %s", path);
        const size_t size = static_cast<size_t>(vertices) * frames;
        if (size > 15000000)
            fail("mesh exceeds vertex limit");
        resize(data, size);
        if (fread(data.data, sizeof(Vertex), size, f) != size || fgetc(f) != EOF)
            fail("invalid mesh size %s", path);
        for (const auto &v : data)
            for (int j = 0; j < 3; ++j)
                if (!isfinite(v.p[j]) || !isfinite(v.c[j]) || !isfinite(v.n[j]))
                    fail("invalid vertex");
        m.duration = seconds;
        load_mesh(m, data, GL_STATIC_DRAW, frames);
    } catch (...) {
        fclose(f);
        release(data);
        throw;
    }
    fclose(f);
    release(data);
}
static void draw_mesh(const Mesh &m) {
    glBindVertexArray(m.vao);
    glDrawArrays(GL_TRIANGLES, 0, m.count);
}
static void animated(Mesh &m, const Program &p, const mat4 &model, float time) {
    float phase = fmodf(max_value(0.0f, time), m.duration) / m.duration * m.frames;
    auto a = static_cast<unsigned>(phase) % m.frames;
    layout(m, a, (a + 1) % m.frames);
    object(p, model, phase - floorf(phase), 1);
    draw_mesh(m);
}
struct Model {
    char name[128];
    Mesh *mesh;
};
struct Prop {
    Mesh *mesh;
    mat4 transform;
};
struct Appearance {
    uint32_t owner;
    Mesh *idle;
    Mesh *walk;
    float heading;
};
struct UnitDraw {
    Mesh *mesh;
    mat4 transform;
    float time;
};
struct Road {
    vec2 a, b;
    float width;
};
struct Renderer {
    VisualSettings visual{};
    Program program;
    Mesh terrain, actors, overlay;
    ShadowMap shadows;
    Array<Model> models;
    Array<Prop> props;
    Array<Appearance> appearances;
    Array<float> heading;
    Array<uint8_t> heading_set;
    Array<UnitDraw> unit_draws;
    Vertices dynamic, edges;
    mat4 light{1};
};
static Mesh *get_model(Renderer &r, const char *root, const char *name) {
    for (auto &m : r.models)
        if (same(m.name, name))
            return m.mesh;
    Model model{};
    copy_string(model.name, sizeof(model.name), name);
    if (strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != strlen(name))
        fail("invalid asset name");
    char path[4096];
    path_join(path, sizeof(path), root, "meshes", name, ".rtm");
    model.mesh = new Mesh{};
    init_mesh(*model.mesh);
    try {
        mesh_file(*model.mesh, path);
        push(r.models, model);
    } catch (...) {
        free_mesh(*model.mesh);
        delete model.mesh;
        throw;
    }
    return model.mesh;
}
static void place(Renderer &r, const char *root, const char *name, float x, float z, float scale,
                  float angle) {
    auto transform =
        glm::scale(glm::rotate(glm::translate(mat4(1), ground(r.visual.terrain, x, z)), angle, vec3{0, 1, 0}),
                   vec3(scale));
    push(r.props, Prop{get_model(r, root, name), transform});
}
static vec3 tint(const TerrainSettings &settings, const Array<Road> &roads, float x, float z) {
    float variation = settings.variation_base +
                      settings.variation_sine * sinf(x * settings.variation_x + z * settings.variation_z) +
                      settings.variation_cos * cosf(z * settings.cos_z - x * settings.cos_x);
    auto color = glm::mix(settings.low, settings.high, variation);
    const vec2 p{x, z};
    float weight = 0;
    for (const auto &r : roads) {
        auto v = r.b - r.a;
        float t = clamp_value(glm::dot(p - r.a, v) / glm::dot(v, v), 0.0f, 1.0f);
        float d = glm::length(p - r.a - t * v);
        weight = max_value(
            weight, 1.0f - glm::smoothstep(r.width * settings.path_inner, r.width * settings.path_outer, d));
    }
    return glm::mix(color, settings.path, weight * settings.path_strength);
}
static void terrain_vertex(Vertices &v, const TerrainSettings &settings, const Array<Road> &roads, vec3 p) {
    auto n = glm::normalize(glm::cross(ground(settings, p.x, p.z + settings.normal_delta) -
                                           ground(settings, p.x, p.z - settings.normal_delta),
                                       ground(settings, p.x + settings.normal_delta, p.z) -
                                           ground(settings, p.x - settings.normal_delta, p.z)));
    push(v, Vertex{p, tint(settings, roads, p.x, p.z), n});
}
void destroy_renderer(Renderer *r) {
    if (!r)
        return;
    for (auto &model : r->models) {
        free_mesh(*model.mesh);
        delete model.mesh;
    }
    release(r->models);
    release(r->props);
    release(r->appearances);
    release(r->heading);
    release(r->heading_set);
    release(r->unit_draws);
    release(r->dynamic);
    release(r->edges);
    free_mesh(r->terrain);
    free_mesh(r->actors);
    free_mesh(r->overlay);
    if (r->shadows.texture)
        glDeleteTextures(1, &r->shadows.texture);
    if (r->shadows.fbo)
        glDeleteFramebuffers(1, &r->shadows.fbo);
    if (r->program.id)
        glDeleteProgram(r->program.id);
    delete r;
}
Renderer *create_renderer(const char *root, const char *map, const Grid &g, const VisualSettings &settings) {
    auto *r = new Renderer{};
    r->visual = settings;
    Vertices tiles{};
    Array<Road> roads{};
    Array<uint8_t> covered{};
    FILE *f = nullptr;
    try {
        r->program = make_program(root, settings);
        material_uniforms(r->program, settings);
        init_mesh(r->terrain);
        init_mesh(r->actors);
        init_mesh(r->overlay);
        r->shadows = make_shadows(settings.shadow_resolution);
        char path[4096];
        path_join(path, sizeof(path), root, "maps", map, ".paths");
        f = open_file(path, "r");
        Road road{};
        while (fscanf(f, "%f%f%f%f%f", &road.a.x, &road.a.y, &road.b.x, &road.b.y, &road.width) == 5) {
            if (road.width <= 0 || glm::length(road.b - road.a) < .001f)
                fail("invalid terrain path");
            push(roads, road);
        }
        if (!feof(f))
            fail("invalid paths");
        fclose(f);
        f = nullptr;
        const float spacing = settings.terrain.spacing;
        for (float z = -settings.terrain.border; z < g.height + settings.terrain.border; z += spacing)
            for (float x = -settings.terrain.border; x < g.width + settings.terrain.border; x += spacing) {
                auto a = ground(settings.terrain, x, z), b = ground(settings.terrain, x, z + spacing),
                     c = ground(settings.terrain, x + spacing, z + spacing),
                     d = ground(settings.terrain, x + spacing, z);
                terrain_vertex(tiles, settings.terrain, roads, a);
                terrain_vertex(tiles, settings.terrain, roads, b);
                terrain_vertex(tiles, settings.terrain, roads, c);
                terrain_vertex(tiles, settings.terrain, roads, a);
                terrain_vertex(tiles, settings.terrain, roads, c);
                terrain_vertex(tiles, settings.terrain, roads, d);
            }
        load_mesh(r->terrain, tiles, GL_STATIC_DRAW);
        release(tiles);
        release(roads);
        resize(covered, g.solid.size);
        path_join(path, sizeof(path), root, "maps", map, ".art");
        f = open_file(path, "r");
        char name[128];
        int x, z, w, h;
        float scale;
        while (fscanf(f, "%127s%d%d%d%d%f", name, &x, &z, &w, &h, &scale) == 6) {
            if (w < 1 || h < 1 || !isfinite(scale) || scale <= 0 || !contains_cell(g, {x, z}) ||
                !contains_cell(g, {x + w - 1, z + h - 1}))
                fail("invalid prop footprint");
            for (int dz = 0; dz < h; ++dz)
                for (int dx = 0; dx < w; ++dx) {
                    Cell c{x + dx, z + dz};
                    if (passable(g, c))
                        fail("prop on traversable cell");
                    covered.data[cell_index(g, c)] = 1;
                }
            place(*r, root, name, x + w * .5f, z + h * .5f, scale, 0);
        }
        if (!feof(f))
            fail("invalid prop file");
        fclose(f);
        f = nullptr;
        for (int z = 0; z < g.height; ++z)
            for (int x = 0; x < g.width; ++x)
                if (!passable(g, {x, z}) && !covered.data[cell_index(g, {x, z})]) {
                    unsigned hash =
                        static_cast<unsigned>(x * 73856093u) ^ static_cast<unsigned>(z * 19349663u);
                    place(*r, root,
                          hash % settings.blocked.variant == 0 ? settings.blocked.a : settings.blocked.b,
                          x + .5f, z + .5f,
                          settings.blocked.scale +
                              float(hash % settings.blocked.steps) * settings.blocked.increment,
                          float(hash % 360) * pi / 180);
                }
        release(covered);
        for (int z = -settings.border.border; z <= g.height + settings.border.border; ++z)
            for (int x = -settings.border.border; x <= g.width + settings.border.border; ++x) {
                if (contains_cell(g, {x, z}) || contains_cell(g, {x + settings.border.clearance, z}) ||
                    contains_cell(g, {x - settings.border.clearance, z}) ||
                    contains_cell(g, {x, z + settings.border.clearance}) ||
                    contains_cell(g, {x, z - settings.border.clearance}))
                    continue;
                unsigned hash = static_cast<unsigned>(x) * 73856093u ^ static_cast<unsigned>(z) * 19349663u;
                if (hash % settings.border.density == 0)
                    place(*r, root,
                          hash % settings.border.variant == 0 ? settings.border.a : settings.border.b,
                          x + .5f, z + .5f,
                          settings.border.scale +
                              float(hash % settings.border.steps) * settings.border.increment,
                          float(hash % 360) * pi / 180);
            }
        path_join(path, sizeof(path), root, "maps", map, ".units");
        f = open_file(path, "r");
        unsigned owner;
        char idle[128], walk[128];
        float degrees;
        while (fscanf(f, "%u%127s%127s%f", &owner, idle, walk, &degrees) == 4) {
            if (!isfinite(degrees))
                fail("invalid unit appearance");
            for (const auto &a : r->appearances)
                if (a.owner == owner)
                    fail("duplicate appearance");
            push(r->appearances, Appearance{owner, get_model(*r, root, idle), get_model(*r, root, walk),
                                            glm::radians(degrees)});
        }
        if (!feof(f) || !r->appearances.size)
            fail("missing unit appearances");
        fclose(f);
        f = nullptr;
        auto center = vec3{g.width * .5f, 0, g.height * .5f};
        auto lv = glm::lookAt(center + glm::normalize(settings.sun) * settings.shadow_distance, center,
                              vec3{0, 1, 0});
        float extent = max_value(g.width, g.height) * settings.shadow_extent;
        r->light =
            glm::ortho(-extent, extent, -extent, extent, settings.shadow_near, settings.shadow_far) * lv;
    } catch (...) {
        if (f)
            fclose(f);
        release(tiles);
        release(roads);
        release(covered);
        destroy_renderer(r);
        throw;
    }
    return r;
}
static void draw_world(Renderer &r) {
    object(r.program, mat4(1), 0, 2);
    draw_mesh(r.terrain);
    for (auto &p : r.props) {
        object(r.program, p.transform, 0, 1);
        draw_mesh(*p.mesh);
    }
    for (auto &item : r.unit_draws)
        animated(*item.mesh, r.program, item.transform, item.time);
}
static void bar(Vertices &v, const VisualSettings &s, vec3 p, float y, float fraction, vec3 tint_color) {
    auto a = p + vec3{-s.bar_halfwidth, y, 0}, b = p + vec3{s.bar_halfwidth, y + s.bar_height, 0};
    quad(v, a, {b.x, a.y, a.z}, b, {a.x, b.y, a.z}, s.bar_back);
    float end = a.x + 2 * s.bar_halfwidth * fraction;
    quad(v, a + vec3{0, 0, s.bar_offset}, {end, a.y, a.z + s.bar_offset}, {end, b.y, a.z + s.bar_offset},
         {a.x, b.y, a.z + s.bar_offset}, tint_color);
}
static vec3 ndc(vec2 p, int w, int h) { return {2 * p.x / w - 1, 1 - 2 * p.y / h, 0}; }
void render(Renderer &r, const Simulation &world, const Camera &camera, Viewport vp,
            const Array<uint32_t> &selection, SelectionBox box, float alpha, float time) {
    const auto [w, h, pw, ph] = vp;
    const auto view = camera_matrix(camera, w, h);
    glEnable(GL_DEPTH_TEST);
    clear(r.unit_draws);
    for (const auto &u : sim_units(world)) {
        if (!sim_alive(world, u))
            continue;
        const Appearance *a = nullptr;
        for (const auto &item : r.appearances)
            if (item.owner == u.owner) {
                a = &item;
                break;
            }
        if (!a)
            fail("missing appearance for owner");
        auto p = position(r.visual.terrain, u, alpha);
        bool moving = u.previous != u.cell;
        if (u.id >= r.heading.size) {
            resize(r.heading, u.id + 1);
            resize(r.heading_set, u.id + 1);
        }
        if (moving) {
            r.heading.data[u.id] = atan2f(float(u.cell.x - u.previous.x), float(u.cell.z - u.previous.z));
            r.heading_set.data[u.id] = 1;
        } else if (!r.heading_set.data[u.id]) {
            r.heading.data[u.id] = a->heading;
            r.heading_set.data[u.id] = 1;
        }
        auto pose = glm::rotate(glm::translate(mat4(1), p), r.heading.data[u.id], vec3{0, 1, 0});
        push(r.unit_draws,
             UnitDraw{moving ? a->walk : a->idle, pose, time + u.id * r.visual.animation_phase});
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, r.shadows.fbo);
    glViewport(0, 0, r.visual.shadow_resolution, r.visual.shadow_resolution);
    glClear(GL_DEPTH_BUFFER_BIT);
    use(r.program, r.light);
    shadow(r.program, r.light, true);
    draw_world(r);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, r.shadows.texture);
    glViewport(0, 0, pw, ph);
    glClearColor(r.visual.fog_color.r, r.visual.fog_color.g, r.visual.fog_color.b, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    use(r.program, view);
    shadow(r.program, r.light, false);
    auto eye = camera_viewpoint(camera);
    glUniform3fv(r.program.eye, 1, glm::value_ptr(eye));
    draw_world(r);
    clear(r.dynamic);
    for (const auto &u : sim_units(world)) {
        if (!sim_alive(world, u))
            continue;
        auto p = position(r.visual.terrain, u, alpha);
        if (contains(selection, u.id))
            ring(r.dynamic, r.visual, p, r.visual.selection);
        bar(r.dynamic, r.visual, p, r.visual.hp_height,
            static_cast<float>(u.combat.health) / max_value(1, sim_rules(world).health), r.visual.hp_color);
        bar(r.dynamic, r.visual, p, r.visual.mana_height,
            static_cast<float>(u.combat.mana) / max_value(1, sim_rules(world).mana), r.visual.mana_color);
        bool beneficial = false, harmful = false;
        for (size_t i = 0; i < sim_rules(world).statuses.size; ++i) {
            const auto &status = sim_rules(world).statuses.data[i];
            if (status.indicator && status_active(u.combat, i, world.tick)) {
                if (status.harmful)
                    harmful = true;
                else
                    beneficial = true;
            }
        }
        if (beneficial)
            ring(r.dynamic, r.visual, p, r.visual.beneficial);
        if (harmful)
            ring(r.dynamic, r.visual, p, r.visual.harmful);
    }
    object(r.program, mat4(1), 0, 0);
    load_mesh(r.actors, r.dynamic, GL_STREAM_DRAW);
    draw_mesh(r.actors);
    if (box.visible) {
        clear(r.edges);
        vec2 tl{min_value(box.start.x, box.end.x), min_value(box.start.y, box.end.y)},
            br{max_value(box.start.x, box.end.x), max_value(box.start.y, box.end.y)};
        vec3 c = r.visual.selection.color;
        quad(r.edges, ndc(tl, w, h), ndc({br.x, tl.y}, w, h), ndc({br.x, tl.y + 1}, w, h),
             ndc({tl.x, tl.y + 1}, w, h), c);
        quad(r.edges, ndc({tl.x, br.y - 1}, w, h), ndc({br.x, br.y - 1}, w, h), ndc(br, w, h),
             ndc({tl.x, br.y}, w, h), c);
        quad(r.edges, ndc(tl, w, h), ndc({tl.x + 1, tl.y}, w, h), ndc({tl.x + 1, br.y}, w, h),
             ndc({tl.x, br.y}, w, h), c);
        quad(r.edges, ndc({br.x - 1, tl.y}, w, h), ndc({br.x, tl.y}, w, h), ndc(br, w, h),
             ndc({br.x - 1, br.y}, w, h), c);
        glDisable(GL_DEPTH_TEST);
        use(r.program, mat4(1));
        object(r.program, mat4(1), 0, 0);
        load_mesh(r.overlay, r.edges, GL_STREAM_DRAW);
        draw_mesh(r.overlay);
    }
}
void sample_pixel(int x, int y, unsigned char out[4]) {
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
    if (glGetError() != GL_NO_ERROR)
        fail("readback failed");
}
Array<unsigned char> capture_frame(int w, int h) {
    Array<unsigned char> pixels{};
    resize(pixels, static_cast<size_t>(w) * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data);
    if (glGetError() != GL_NO_ERROR) {
        release(pixels);
        fail("graphics capture failed");
    }
    size_t row = static_cast<size_t>(w) * 4;
    for (int y = 0; y < h / 2; ++y)
        for (size_t x = 0; x < row; ++x)
            swap_value(pixels.data[y * row + x], pixels.data[(h - 1 - y) * row + x]);
    return pixels;
}
const char *gpu_name() { return reinterpret_cast<const char *>(glGetString(GL_RENDERER)); }
void finish_render() { glFinish(); }
} // namespace rts::client
