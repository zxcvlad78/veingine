#include "hud.hpp"
#include "gl_program.hpp"
#include <math.h>
namespace rts::client {
using glm::vec2;
using glm::vec3;
using glm::vec4;
struct Glyph {
    unsigned code;
    Rect rect;
    float bx, by, advance;
};
struct Icon {
    char name[128];
    Rect rect;
};
struct SkillArt {
    char id[81], label[128], icon[128];
    vec3 tint;
};
struct HudVertex {
    vec2 p, uv;
    vec4 color;
};
struct HudStyle {
    char atlas[256], meta[256], skill_art[256], fallback[128], vertex_shader[256], fragment_shader[256];
    char labels[18][64];
    float marker, camera_marker, disabled_tint;
    vec3 fallback_tint;
    float reference_w, reference_h, height, padding, map, stats, gap, header, icon;
    int columns, rows;
    float heading, body, small;
    vec4 background, panel, border, text, muted, accent, hp, mana, bar, slot, learn, locked, active,
        map_floor, map_wall, friendly, enemy;
};
struct Hud {
    HudStyle style;
    Array<Glyph> glyphs;
    Array<Icon> icons;
    Array<SkillArt> art;
    Array<HudVertex> vertices;
    GLuint program{}, vao{}, vbo{}, atlas{};
    GLint viewport{}, sampler{};
    size_t capacity{};
    unsigned atlas_width{}, atlas_height{};
    float font_size{}, ascent{};
};
static void path(char *out, size_t cap, const char *root, const char *relative) {
    int n = snprintf(out, cap, "%s/%s", root, relative);
    if (n < 0 || static_cast<size_t>(n) >= cap)
        fail("HUD asset path too long");
}
static void key(FILE *f, const char *expected) {
    char word[256];
    required_token(f, word);
    if (!same(word, expected))
        fail("expected HUD key %s", expected);
}
static float real(FILE *f, float lo = 0, float hi = 10000) {
    char word[256];
    required_token(f, word);
    char *end = nullptr;
    float value = strtof(word, &end);
    if (end == word || *end || !isfinite(value) || value < lo || value > hi)
        fail("invalid HUD parameter");
    return value;
}
static vec4 color(FILE *f) {
    float r = real(f, 0, 1), g = real(f, 0, 1), b = real(f, 0, 1), a = real(f, 0, 1);
    return {r, g, b, a};
}
static void string_field(FILE *f, char *out, size_t n) {
    char word[256];
    required_token(f, word);
    copy_string(out, n, word);
}
static HudStyle read_style(FILE *f) {
    HudStyle s{};
    key(f, "atlas");
    string_field(f, s.atlas, sizeof(s.atlas));
    string_field(f, s.meta, sizeof(s.meta));
    string_field(f, s.skill_art, sizeof(s.skill_art));
    key(f, "layout");
    s.reference_w = real(f, 100, 10000);
    s.reference_h = real(f, 100, 10000);
    s.height = real(f, 40, s.reference_h * .7f);
    s.padding = real(f, 0, s.height * .3f);
    s.map = real(f, 10, s.height);
    s.stats = real(f, 40, s.reference_w * .6f);
    s.columns = integer(f, 1, 16);
    s.rows = integer(f, 1, 8);
    s.gap = real(f, 0, 50);
    s.header = real(f, 10, 100);
    s.icon = real(f, 8, 100);
    key(f, "fonts");
    s.heading = real(f, 8, 70);
    s.body = real(f, 8, 60);
    s.small = real(f, 6, 40);
    key(f, "colors_panel");
    s.background = color(f);
    s.panel = color(f);
    s.border = color(f);
    key(f, "colors_text");
    s.text = color(f);
    s.muted = color(f);
    s.accent = color(f);
    key(f, "colors_stats");
    s.hp = color(f);
    s.mana = color(f);
    s.bar = color(f);
    key(f, "colors_slots");
    s.slot = color(f);
    s.learn = color(f);
    s.locked = color(f);
    s.active = color(f);
    key(f, "colors_map");
    s.map_floor = color(f);
    s.map_wall = color(f);
    s.friendly = color(f);
    s.enemy = color(f);
    key(f, "fallback");
    string_field(f, s.fallback, sizeof(s.fallback));
    key(f, "shaders");
    string_field(f, s.vertex_shader, sizeof(s.vertex_shader));
    string_field(f, s.fragment_shader, sizeof(s.fragment_shader));
    key(f, "markers");
    s.marker = real(f, 1, 100);
    s.camera_marker = real(f, 1, 100);
    s.disabled_tint = real(f, 0, 1);
    s.fallback_tint = {real(f, 0, 1), real(f, 0, 1), real(f, 0, 1)};
    key(f, "labels");
    for (auto &label : s.labels) {
        string_field(f, label, sizeof(label));
        for (char *c = label; *c; ++c)
            if (*c == '_')
                *c = ' ';
    }
    char t[256];
    if (token(f, t))
        fail("unexpected HUD entry");
    return s;
}
static const Icon *find_icon(const Hud &hud, const char *name) {
    for (const auto &icon : hud.icons)
        if (same(icon.name, name))
            return &icon;
    return nullptr;
}
static const SkillArt *find_art(const Hud &hud, const char *id) {
    for (const auto &art : hud.art)
        if (same(art.id, id))
            return &art;
    return nullptr;
}
static const Glyph *find_glyph(const Hud &hud, unsigned code) {
    for (const auto &g : hud.glyphs)
        if (g.code == code)
            return &g;
    for (const auto &g : hud.glyphs)
        if (g.code == '?')
            return &g;
    return nullptr;
}
void destroy_hud(Hud *h) {
    if (!h)
        return;
    if (h->atlas)
        glDeleteTextures(1, &h->atlas);
    if (h->vbo)
        glDeleteBuffers(1, &h->vbo);
    if (h->vao)
        glDeleteVertexArrays(1, &h->vao);
    if (h->program)
        glDeleteProgram(h->program);
    release(h->glyphs);
    release(h->icons);
    release(h->art);
    release(h->vertices);
    delete h;
}
Hud *create_hud(const char *root) {
    auto *h = new Hud{};
    FILE *f = nullptr;
    Array<unsigned char> data{};
    try {
        char file[4096], vert[4096], frag[4096];
        path(file, sizeof(file), root, "ui/hud.cfg");
        f = open_file(file, "r");
        h->style = read_style(f);
        fclose(f);
        f = nullptr;
        path(file, sizeof(file), root, h->style.atlas);
        f = open_file(file, "rb");
        char magic[4];
        if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "RTA1", 4) || fread(&h->atlas_width, 4, 1, f) != 1 ||
            fread(&h->atlas_height, 4, 1, f) != 1 || !h->atlas_width || !h->atlas_height ||
            h->atlas_width > 4096 || h->atlas_height > 4096)
            fail("invalid HUD atlas");
        resize(data, static_cast<size_t>(h->atlas_width) * h->atlas_height);
        if (fread(data.data, 1, data.size, f) != data.size || fgetc(f) != EOF)
            fail("invalid atlas size");
        fclose(f);
        f = nullptr;
        glGenTextures(1, &h->atlas);
        glBindTexture(GL_TEXTURE_2D, h->atlas);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, h->atlas_width, h->atlas_height, 0, GL_RED, GL_UNSIGNED_BYTE,
                     data.data);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        release(data);
        path(file, sizeof(file), root, h->style.meta);
        f = open_file(file, "r");
        h->font_size = real(f, 1, 200);
        h->ascent = real(f, 1, 200);
        char type[256];
        while (token(f, type)) {
            if (same(type, "glyph")) {
                Glyph g{};
                g.code = integer(f, 0, 0x10ffff);
                g.rect = {real(f, 0, h->atlas_width), real(f, 0, h->atlas_height), real(f, 1, h->atlas_width),
                          real(f, 1, h->atlas_height)};
                g.bx = real(f, -200, 200);
                g.by = real(f, -200, 200);
                g.advance = real(f, 0, 200);
                push(h->glyphs, g);
            } else if (same(type, "icon")) {
                Icon i{};
                string_field(f, i.name, sizeof(i.name));
                i.rect = {real(f, 0, h->atlas_width), real(f, 0, h->atlas_height), real(f, 1, h->atlas_width),
                          real(f, 1, h->atlas_height)};
                push(h->icons, i);
            } else
                fail("unknown atlas entry");
        }
        fclose(f);
        f = nullptr;
        if (!h->glyphs.size || !find_icon(*h, h->style.fallback))
            fail("missing HUD glyphs or fallback icon");
        path(file, sizeof(file), root, h->style.skill_art);
        f = open_file(file, "r");
        char id[256];
        while (token(f, id)) {
            SkillArt art{};
            copy_string(art.id, sizeof(art.id), id);
            string_field(f, art.label, sizeof(art.label));
            string_field(f, art.icon, sizeof(art.icon));
            for (char *c = art.label; *c; ++c)
                if (*c == '_')
                    *c = ' ';
            art.tint = {real(f, 0, 1), real(f, 0, 1), real(f, 0, 1)};
            if (!find_icon(*h, art.icon) || find_art(*h, art.id))
                fail("invalid skill artwork");
            push(h->art, art);
        }
        fclose(f);
        f = nullptr;
        path(vert, sizeof(vert), root, h->style.vertex_shader);
        path(frag, sizeof(frag), root, h->style.fragment_shader);
        h->program = link_program(vert, frag);
        h->viewport = glGetUniformLocation(h->program, "viewport");
        h->sampler = glGetUniformLocation(h->program, "atlas");
        glGenVertexArrays(1, &h->vao);
        glGenBuffers(1, &h->vbo);
        glBindVertexArray(h->vao);
        glBindBuffer(GL_ARRAY_BUFFER, h->vbo);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(HudVertex),
                              reinterpret_cast<void *>(offsetof(HudVertex, p)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(HudVertex),
                              reinterpret_cast<void *>(offsetof(HudVertex, uv)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(HudVertex),
                              reinterpret_cast<void *>(offsetof(HudVertex, color)));
        glEnableVertexAttribArray(2);
    } catch (...) {
        if (f)
            fclose(f);
        release(data);
        destroy_hud(h);
        throw;
    }
    return h;
}
HudLayout hud_layout(const Hud &h, int w, int height) {
    const auto &s = h.style;
    HudLayout l{};
    l.scale = min_value(w / s.reference_w, height / s.reference_h);
    const float scale = l.scale, p = s.padding * scale;
    const int panel_height = static_cast<int>(s.height * scale);
    l.world_height = max_value(1, height - panel_height);
    l.panel = {0, static_cast<float>(l.world_height), static_cast<float>(w),
               static_cast<float>(height - l.world_height)};
    l.header = s.header * scale;
    l.gap = s.gap * scale;
    l.columns = s.columns;
    l.rows = s.rows;
    const float map_size = min_value(s.map * scale, l.panel.h - l.header - p * 2);
    l.map = {p, l.panel.y + l.header + p, map_size, map_size};
    l.stats = {l.map.x + l.map.w + p, l.panel.y + p, s.stats * scale, l.panel.h - 2 * p};
    l.skills = {l.stats.x + l.stats.w + p, l.panel.y + l.header + p, w - (l.stats.x + l.stats.w + 2 * p),
                l.panel.h - l.header - 2 * p};
    const float button = l.header * .8f;
    l.next = {w - p - button, l.panel.y + p * .5f, button, button};
    l.prev = {l.next.x - button - l.gap, l.next.y, button, button};
    return l;
}
static bool hit(Rect r, vec2 p) { return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h; }
static size_t per_page(const HudLayout &l) { return static_cast<size_t>(l.columns * l.rows); }
static Rect card(const HudLayout &l, size_t index) {
    float w = (l.skills.w - (l.columns - 1) * l.gap) / l.columns,
          h = (l.skills.h - (l.rows - 1) * l.gap) / l.rows;
    return {l.skills.x + static_cast<float>(index % l.columns) * (w + l.gap),
            l.skills.y + static_cast<float>(index / l.columns) * (h + l.gap), w, h};
}
glm::vec2 hud_skill_center(const HudLayout &l, size_t skill, size_t page) {
    auto r = card(l, skill - page * per_page(l));
    return {r.x + r.w * .5f, r.y + r.h * .5f};
}
HudHit hud_hit(const Hud &, const HudLayout &l, const HudState &state, size_t count, vec2 point) {
    if (!hit(l.panel, point))
        return {HudHitKind::outside};
    if (hit(l.map, point))
        return {HudHitKind::map, 0, {(point.x - l.map.x) / l.map.w, (point.y - l.map.y) / l.map.h}};
    if (hit(l.prev, point))
        return {HudHitKind::previous};
    if (hit(l.next, point))
        return {HudHitKind::next};
    size_t base = state.page * per_page(l);
    for (size_t i = 0; i < per_page(l) && base + i < count; ++i)
        if (hit(card(l, i), point))
            return {HudHitKind::skill, base + i};
    return {HudHitKind::blocked};
}
void hud_page(HudState &s, const HudLayout &l, size_t count, int direction) {
    size_t last = count ? (count - 1) / per_page(l) : 0;
    if (direction > 0 && s.page < last)
        ++s.page;
    else if (direction < 0 && s.page > 0)
        --s.page;
    if (s.page > last)
        s.page = last;
}
static void quad(Hud &h, Rect r, Rect uv, vec4 color) {
    if (r.w <= 0 || r.h <= 0)
        return;
    const float x = r.x, y = r.y, X = x + r.w, Y = y + r.h, u = uv.x / h.atlas_width,
                v = uv.y / h.atlas_height, U = (uv.x + uv.w) / h.atlas_width,
                V = (uv.y + uv.h) / h.atlas_height;
    const HudVertex vertices[] = {{{x, y}, {u, v}, color}, {{X, y}, {U, v}, color}, {{X, Y}, {U, V}, color},
                                  {{x, y}, {u, v}, color}, {{X, Y}, {U, V}, color}, {{x, Y}, {u, V}, color}};
    for (const auto &vertex : vertices)
        push(h.vertices, vertex);
}
static void rectangle(Hud &h, Rect r, vec4 tint) { quad(h, r, {.5f, .5f, 0, 0}, tint); }
static void panel(Hud &h, Rect r, vec4 outer, vec4 inner, float edge) {
    rectangle(h, r, outer);
    rectangle(h, {r.x + edge, r.y + edge, r.w - 2 * edge, r.h - 2 * edge}, inner);
}
static unsigned next_code(const char *&p) {
    unsigned c = static_cast<unsigned char>(*p++);
    if (c < 128)
        return c;
    if ((c & 0xe0) == 0xc0 && *p) {
        unsigned b = static_cast<unsigned char>(*p++);
        return ((c & 31) << 6) | (b & 63);
    }
    if ((c & 0xf0) == 0xe0 && p[0] && p[1]) {
        unsigned b = static_cast<unsigned char>(*p++), d = static_cast<unsigned char>(*p++);
        return ((c & 15) << 12) | ((b & 63) << 6) | (d & 63);
    }
    return '?';
}
static float text_width(const Hud &h, const char *txt, float size) {
    float result = 0, scale = size / h.font_size;
    while (*txt) {
        auto *g = find_glyph(h, next_code(txt));
        if (g)
            result += g->advance * scale;
    }
    return result;
}
static void text(Hud &h, float x, float y, float size, const char *txt, vec4 tint, float max_width = 100000) {
    const float start = x, s = size / h.font_size, baseline = y + h.ascent * s;
    while (*txt) {
        auto *g = find_glyph(h, next_code(txt));
        if (!g)
            continue;
        if (x + g->advance * s > start + max_width)
            return;
        quad(h, {x + g->bx * s, baseline + g->by * s, g->rect.w * s, g->rect.h * s}, g->rect, tint);
        x += g->advance * s;
    }
}
static void centered(Hud &h, Rect r, float size, const char *txt, vec4 tint) {
    const float width = min_value(text_width(h, txt, size), r.w);
    text(h, r.x + (r.w - width) * .5f, r.y, size, txt, tint, r.w);
}
static const Unit *selected_unit(const Simulation &w, const Array<uint32_t> &selection, uint32_t player) {
    if (!selection.size)
        return nullptr;
    for (const auto &u : sim_units(w))
        if (u.id == selection.data[0] && u.owner == player && sim_alive(w, u))
            return &u;
    return nullptr;
}
void render_hud(Hud &h, const HudLayout &l, const HudState &state, const Simulation &world,
                const Camera &camera, const Array<uint32_t> &selection, uint32_t player, vec2 mouse, int w,
                int height, int pw, int ph) {
    const auto &s = h.style;
    const auto &rules = sim_rules(world);
    const auto &grid = sim_grid(world);
    const float scale = l.scale, p = s.padding * scale, edge = max_value(1.0f, scale),
                heading = s.heading * scale, body = s.body * scale, small = s.small * scale;
    clear(h.vertices);
    panel(h, l.panel, s.border, s.background, edge);
    panel(h, l.stats, s.border, s.panel, edge);
    text(h, l.map.x, l.panel.y + p * .45f, heading, s.labels[0], s.accent);
    rectangle(h, l.map, s.map_floor);
    for (int z = 0; z < grid.height; ++z)
        for (int x = 0; x < grid.width; ++x)
            if (!passable(grid, {x, z})) {
                rectangle(h,
                          {l.map.x + x * l.map.w / grid.width, l.map.y + z * l.map.h / grid.height,
                           l.map.w / grid.width, l.map.h / grid.height},
                          s.map_wall);
            }
    const float marker = max_value(2.0f, scale * s.marker);
    for (const auto &u : sim_units(world))
        if (sim_alive(world, u)) {
            rectangle(h,
                      {l.map.x + (u.cell.x + .5f) * l.map.w / grid.width - marker * .5f,
                       l.map.y + (u.cell.z + .5f) * l.map.h / grid.height - marker * .5f, marker, marker},
                      u.owner == player ? s.friendly : s.enemy);
        }
    const float camx = l.map.x + camera.center.x * l.map.w / grid.width,
                camy = l.map.y + camera.center.z * l.map.h / grid.height;
    const float camera_mark = s.camera_marker * scale;
    rectangle(h, {camx - camera_mark, camy - edge, camera_mark * 2, edge * 2}, s.accent);
    rectangle(h, {camx - edge, camy - camera_mark, edge * 2, camera_mark * 2}, s.accent);
    const Unit *unit = selected_unit(world, selection, player);
    const auto hover = hud_hit(h, l, state, rules.skills.size, mouse);
    if (unit) {
        char txt[192];
        snprintf(txt, sizeof(txt), "%s %u   |   %zu %s", s.labels[1], unit->id, selection.size, s.labels[2]);
        text(h, l.stats.x + p, l.stats.y + p, heading, txt, s.accent, l.stats.w - p * 2);
        const auto bar = [&](float y, const char *label, int value, int maximum, vec4 tint) {
            char label_text[80];
            snprintf(label_text, sizeof(label_text), "%s  %d / %d", label, value, maximum);
            text(h, l.stats.x + p, y, body, label_text, s.text);
            Rect r{l.stats.x + p, y + body + scale * 4, l.stats.w - p * 2, body * .65f};
            rectangle(h, r, s.bar);
            r.w *= clamp_value(static_cast<float>(value) / max_value(1, maximum), 0.0f, 1.0f);
            rectangle(h, r, tint);
        };
        float y = l.stats.y + p + heading + scale * 8;
        bar(y, s.labels[3], unit->combat.health, rules.health, s.hp);
        bar(y + body * 2.15f + scale * 8, s.labels[4], unit->combat.mana, rules.mana, s.mana);
        snprintf(txt, sizeof(txt), "%s  %d", s.labels[5], unit->combat.points);
        text(h, l.stats.x + p, l.stats.y + l.stats.h - body - p, body, txt, s.accent);
    } else {
        text(h, l.stats.x + p, l.stats.y + p, heading, s.labels[6], s.accent, l.stats.w - 2 * p);
        text(h, l.stats.x + p, l.stats.y + p + heading * 2, body, s.labels[7], s.muted);
    }
    char info[512];
    copy_string(info, sizeof(info), s.labels[8]);
    if (unit && hover.kind == HudHitKind::skill) {
        const auto &sk = rules.skills.data[hover.skill];
        const auto *art = find_art(h, sk.id);
        snprintf(info, sizeof(info), "%s  |  %s %d  |  %s %d  |  %s %d  |  %s %d", art ? art->label : sk.id,
                 s.labels[9], sk.mana, s.labels[10], sk.cooldown, s.labels[11], sk.range, s.labels[12],
                 sk.points);
    } else if (state.armed < rules.skills.size) {
        const auto &sk = rules.skills.data[state.armed];
        const auto *art = find_art(h, sk.id);
        snprintf(info, sizeof(info), "%s: %s", art ? art->label : sk.id, s.labels[13]);
    }
    text(h, l.skills.x, l.panel.y + p * .5f, body, info, s.accent, l.prev.x - l.skills.x - scale * 8);
    const size_t last_page = rules.skills.size ? (rules.skills.size - 1) / per_page(l) : 0;
    panel(h, l.prev, s.border, state.page ? s.slot : s.locked, edge);
    panel(h, l.next, s.border, state.page < last_page ? s.slot : s.locked, edge);
    centered(h, l.prev, heading, "<", s.text);
    centered(h, l.next, heading, ">", s.text);
    size_t base = state.page * per_page(l);
    for (size_t i = 0; i < per_page(l); ++i) {
        Rect r = card(l, i);
        size_t index = base + i;
        bool present = index < rules.skills.size,
             learned = present && unit && unit->combat.skills.data[index].learned;
        bool available = present && unit && can_learn_skill(unit->combat, rules, index);
        panel(h, r, state.armed == index ? s.active : s.border,
              learned     ? s.slot
              : available ? s.learn
                          : s.locked,
              edge);
        if (!present)
            continue;
        const auto &skill = rules.skills.data[index];
        const SkillArt *art = find_art(h, skill.id);
        const Icon *icon = find_icon(h, art ? art->icon : s.fallback);
        if (!icon)
            icon = find_icon(h, s.fallback);
        const float size = min_value(s.icon * scale, r.h - small * 2 - scale * 8);
        vec3 tint = art ? art->tint : s.fallback_tint;
        if (!learned && !available)
            tint *= s.disabled_tint;
        quad(h, {r.x + (r.w - size) * .5f, r.y + scale * 3, size, size}, icon->rect, vec4(tint, 1));
        centered(h, {r.x, r.y + size + scale * 3, r.w, small}, small, art ? art->label : skill.id,
                 learned || available ? s.text : s.muted);
        char status[128];
        if (learned) {
            const auto ready = unit->combat.skills.data[index].ready_at;
            if (ready > world.tick)
                snprintf(status, sizeof(status), "%s %.1fs", s.labels[14],
                         double(ready - world.tick) * world.scenario.tick_ms / 1000.0);
            else
                snprintf(status, sizeof(status), "%d %s", skill.mana, s.labels[15]);
        } else if (available)
            snprintf(status, sizeof(status), "%s (%d)", s.labels[16], skill.points);
        else
            copy_string(status, sizeof(status), s.labels[17]);
        centered(h, {r.x, r.y + r.h - small - scale * 3, r.w, small}, small, status,
                 available ? s.accent : s.muted);
    }
    glViewport(0, 0, pw, ph);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(h.program);
    glUniform2f(h.viewport, w, height);
    glUniform1i(h.sampler, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, h.atlas);
    glBindVertexArray(h.vao);
    glBindBuffer(GL_ARRAY_BUFFER, h.vbo);
    const size_t size = h.vertices.size * sizeof(HudVertex);
    if (size > h.capacity) {
        h.capacity = max_value(size, h.capacity * 2);
        glBufferData(GL_ARRAY_BUFFER, h.capacity, nullptr, GL_STREAM_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, size, h.vertices.data);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(h.vertices.size));
    glDisable(GL_BLEND);
}
} // namespace rts::client
