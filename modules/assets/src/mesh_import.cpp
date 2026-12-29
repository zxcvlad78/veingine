#include "veingine/assets/mesh_import.hpp"
#include "internal.hpp"
#include "veingine/assets/mesh.hpp"
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::assets {
namespace {
struct Slice {
    const char *begin, *end;
};
struct Lines {
    const char *next, *end;
    int number;
};
struct Vec2 {
    float x, y;
};
struct Vec3 {
    float x, y, z;
};
struct Index {
    int64_t position, uv, normal;
};
struct Counts {
    size_t positions, uvs, normals, faces;
    bool textured, untextured;
};
bool whitespace(char c) { return c == ' ' || c == '\t' || c == '\r'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool same(Slice s, const char *literal) {
    return size_t(s.end - s.begin) == strlen(literal) && !memcmp(s.begin, literal, size_t(s.end - s.begin));
}
bool next_line(Lines *lines, Slice *line) {
    if (lines->next == lines->end)
        return false;
    const auto *p = static_cast<const char *>(memchr(lines->next, '\n', size_t(lines->end - lines->next)));
    if (!p)
        p = lines->end;
    *line = {lines->next, p};
    lines->next = p + (p != lines->end);
    ++lines->number;
    return true;
}
bool token(Slice *line, Slice *out) {
    while (line->begin != line->end && whitespace(*line->begin))
        ++line->begin;
    if (line->begin == line->end || *line->begin == '#')
        return false;
    out->begin = line->begin;
    while (line->begin != line->end && !whitespace(*line->begin) && *line->begin != '#')
        ++line->begin;
    out->end = line->begin;
    return true;
}
bool metadata(Slice s) {
    return same(s, "o") || same(s, "g") || same(s, "s") || same(s, "mtllib") || same(s, "usemtl");
}
bool integer(Slice s, int64_t *out) {
    if (s.begin == s.end)
        return false;
    bool neg = *s.begin == '-';
    if (neg || *s.begin == '+')
        ++s.begin;
    if (s.begin == s.end)
        return false;
    uint64_t value = 0;
    for (; s.begin != s.end; ++s.begin) {
        if (!digit(*s.begin))
            return false;
        const unsigned d = unsigned(*s.begin - '0');
        if (value > (uint64_t(INT64_MAX) - d) / 10)
            return false;
        value = value * 10 + d;
    }
    if (!value)
        return false;
    *out = neg ? -int64_t(value) : int64_t(value);
    return true;
}
bool index(Slice s, Index *out) {
    *out = {};
    const auto *first = static_cast<const char *>(memchr(s.begin, '/', size_t(s.end - s.begin)));
    if (!first)
        return integer(s, &out->position);
    if (!integer({s.begin, first}, &out->position))
        return false;
    const auto *second = static_cast<const char *>(memchr(first + 1, '/', size_t(s.end - first - 1)));
    if (!second)
        return integer({first + 1, s.end}, &out->uv);
    if (first + 1 != second && !integer({first + 1, second}, &out->uv))
        return false;
    return integer({second + 1, s.end}, &out->normal);
}
bool real(Slice s, locale_t locale, float *out) {
    const size_t n = size_t(s.end - s.begin);
    // Larger tokens cannot add meaningful precision to binary32; cap scratch.
    char text[128];
    if (!n || n >= sizeof(text))
        return false;
    const char *p = s.begin;
    if (*p == '+' || *p == '-')
        ++p;
    bool any = false, nonzero = false;
    while (p != s.end && digit(*p)) {
        any = true;
        nonzero |= *p++ != '0';
    }
    if (p != s.end && *p == '.') {
        ++p;
        while (p != s.end && digit(*p)) {
            any = true;
            nonzero |= *p++ != '0';
        }
    }
    if (!any)
        return false;
    if (p != s.end && (*p == 'e' || *p == 'E')) {
        ++p;
        if (p != s.end && (*p == '+' || *p == '-'))
            ++p;
        if (p == s.end || !digit(*p))
            return false;
        while (p != s.end && digit(*p))
            ++p;
    }
    if (p != s.end)
        return false;
    memcpy(text, s.begin, n);
    text[n] = 0;
    errno = 0;
    float value = strtof_l(text, nullptr, locale);
    if (!isfinite(value) || (value == 0 && nonzero))
        return false;
    *out = value;
    return true;
}
bool coordinates(Slice line, locale_t locale, float *values, unsigned n) {
    Slice t{};
    for (unsigned i = 0; i < n; ++i)
        if (!token(&line, &t) || !real(t, locale, &values[i]))
            return false;
    return !token(&line, &t);
}
AssetError error(int line) { return {ASSET_DECODE, line}; }
AssetError limit(int line = 0) { return {ASSET_LIMIT, line}; }
AssetError memory(AssetArena *a) { return {asset_allocation_status(a), 0}; }
bool face(Slice line, Index (&corners)[3]) {
    Slice t{};
    for (auto &corner : corners)
        if (!token(&line, &t) || !index(t, &corner))
            return false;
    return !token(&line, &t);
}
AssetError measure(Lines lines, Counts *counts) {
    Slice line{}, kind{};
    while (next_line(&lines, &line)) {
        if (!token(&line, &kind))
            continue;
        if (same(kind, "v"))
            ++counts->positions;
        else if (same(kind, "vt"))
            ++counts->uvs;
        else if (same(kind, "vn"))
            ++counts->normals;
        else if (same(kind, "f")) {
            Index corners[3]{};
            if (!face(line, corners))
                return error(lines.number);
            for (auto c : corners) {
                counts->textured |= c.uv != 0;
                counts->untextured |= c.uv == 0;
            }
            if (counts->textured && counts->untextured)
                return error(lines.number);
            if (++counts->faces > size_t(INT_MAX) / 3)
                return limit(lines.number);
        } else if (!metadata(kind))
            return error(lines.number);
    }
    if (!counts->positions || !counts->faces)
        return error(lines.number);
    return {ASSET_OK, 0};
}
template <typename T> T *allocate(AssetArena *a, size_t count) {
    if (!count || count > SIZE_MAX / sizeof(T)) {
        a->status = count ? ASSET_LIMIT : ASSET_INVALID;
        return nullptr;
    }
    return static_cast<T *>(asset_allocate(a, count * sizeof(T), alignof(T)));
}
bool normalize(double x, double y, double z, Vec3 *out) {
    const double length = sqrt(x * x + y * y + z * z);
    if (!(length > 0) || !isfinite(length))
        return false;
    *out = {float(x / length), float(y / length), float(z / length)};
    return true;
}
bool geometric(Vec3 a, Vec3 b, Vec3 c, Vec3 *normal) {
    const double bx = double(b.x) - a.x, by = double(b.y) - a.y, bz = double(b.z) - a.z;
    const double cx = double(c.x) - a.x, cy = double(c.y) - a.y, cz = double(c.z) - a.z;
    return normalize(by * cz - bz * cy, bz * cx - bx * cz, bx * cy - by * cx, normal);
}
bool resolve(int64_t id, size_t count, size_t *out) {
    if (!id)
        return false;
    uint64_t absolute = id < 0 ? uint64_t(-id) : uint64_t(id);
    if (absolute > count)
        return false;
    *out = id < 0 ? count - size_t(absolute) : size_t(absolute) - 1;
    return true;
}
AssetError convert(Lines lines, const Counts &max, locale_t locale, AssetArena *arena, AssetArena *scratch,
                   MeshData **out) {
    const size_t vertex_count = max.faces * 3;
    const size_t bytes = mesh_asset_size(vertex_count, 1, 0, max.textured);
    if (!bytes || max.positions > SIZE_MAX / sizeof(Vec3) || max.normals > SIZE_MAX / sizeof(Vec3) ||
        max.uvs > SIZE_MAX / sizeof(Vec2))
        return limit();
    auto *positions = allocate<Vec3>(scratch, max.positions);
    if (!positions)
        return memory(scratch);
    auto *uvs = allocate<Vec2>(scratch, max.uvs);
    if (max.uvs && !uvs)
        return memory(scratch);
    auto *normals = allocate<Vec3>(scratch, max.normals);
    if (max.normals && !normals)
        return memory(scratch);
    auto *mesh = allocate<MeshData>(arena, 1);
    if (!mesh)
        return memory(arena);
    *mesh = {uint32_t(vertex_count),        1, 0, max.textured, nullptr, nullptr, {FLT_MAX, FLT_MAX, FLT_MAX},
             {-FLT_MAX, -FLT_MAX, -FLT_MAX}};
    // Expanded triangle topology is intentional: absent normals need distinct
    // per-face corners, and an unindexed mesh needs no redundant identity indices.
    auto *vertices = max.textured ? nullptr : allocate<MeshVertex>(arena, vertex_count);
    auto *textured = max.textured ? allocate<TexturedMeshVertex>(arena, vertex_count) : nullptr;
    if (!vertices && !textured)
        return memory(arena);
    Counts used{};
    size_t emitted = 0;
    Slice line{}, kind{};
    while (next_line(&lines, &line)) {
        if (!token(&line, &kind))
            continue;
        if (same(kind, "v")) {
            float p[3];
            if (!coordinates(line, locale, p, 3))
                return error(lines.number);
            positions[used.positions++] = {p[0], p[1], p[2]};
        } else if (same(kind, "vt")) {
            float t[2];
            if (!coordinates(line, locale, t, 2))
                return error(lines.number);
            uvs[used.uvs++] = {t[0], t[1]};
        } else if (same(kind, "vn")) {
            float n[3];
            if (!coordinates(line, locale, n, 3) || !normalize(n[0], n[1], n[2], &normals[used.normals]))
                return error(lines.number);
            ++used.normals;
        } else if (same(kind, "f")) {
            Index corners[3]{};
            if (!face(line, corners))
                return error(lines.number);
            size_t p[3], n[3]{}, t[3]{};
            for (unsigned i = 0; i < 3; ++i) {
                if (!resolve(corners[i].position, used.positions, &p[i]) ||
                    (corners[i].normal && !resolve(corners[i].normal, used.normals, &n[i])) ||
                    (corners[i].uv && !resolve(corners[i].uv, used.uvs, &t[i])))
                    return error(lines.number);
            }
            Vec3 flat{};
            if (!geometric(positions[p[0]], positions[p[1]], positions[p[2]], &flat))
                return error(lines.number);
            for (unsigned i = 0; i < 3; ++i) {
                const auto point = positions[p[i]];
                const auto normal = corners[i].normal ? normals[n[i]] : flat;
                MeshVertex vertex{{point.x, point.y, point.z}, {1, 1, 1}, {normal.x, normal.y, normal.z}};
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const float value = vertex.position[axis];
                    if (value < mesh->bounds_min[axis])
                        mesh->bounds_min[axis] = value;
                    if (value > mesh->bounds_max[axis])
                        mesh->bounds_max[axis] = value;
                }
                if (max.textured)
                    textured[emitted] = {vertex, {uvs[t[i]].x, uvs[t[i]].y}};
                else
                    vertices[emitted] = vertex;
                ++emitted;
            }
        }
    }
    if (emitted != vertex_count)
        return error(lines.number);
    mesh->vertices = max.textured ? static_cast<void *>(textured) : static_cast<void *>(vertices);
    *out = mesh;
    return {ASSET_OK, 0};
}
} // namespace
AssetError decode_obj_mesh(const AssetInput &in, AssetArena *arena, MeshData **out) {
    if (!arena || !arena->server || !out || !in.bytes || !in.size)
        return {ASSET_INVALID, 0};
    // Diagnostic line count and pointer arithmetic remain representable.
    if (in.size > size_t(INT_MAX))
        return limit();
    if (memchr(in.bytes, 0, in.size))
        return error(0);
    const auto *begin = reinterpret_cast<const char *>(in.bytes);
    const Lines lines{begin, begin + in.size, 0};
    Counts counts{};
    auto result = measure(lines, &counts);
    if (result.status != ASSET_OK)
        return result;
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    if (!locale)
        return {ASSET_MEMORY, 0};
    AssetArena scratch{arena->server, nullptr, ASSET_OK};
    result = convert(lines, counts, locale, arena, &scratch, out);
    detail::arena_clear(&scratch);
    freelocale(locale);
    return result;
}
AssetError import_obj_mesh(const AssetInput &in, AssetArena *arena, AssetInput *native) {
    if (!arena || !arena->server || !native)
        return {ASSET_INVALID, 0};
    AssetArena staging{arena->server, nullptr, ASSET_OK};
    MeshData *mesh{};
    auto result = decode_obj_mesh(in, &staging, &mesh);
    if (result.status == ASSET_OK && !mesh)
        result = error(0);
    if (result.status == ASSET_OK && mesh) {
        const size_t bytes = mesh_asset_size(mesh->count, mesh->frames, mesh->index_count, mesh->textured);
        auto *encoded = allocate<uint8_t>(arena, bytes);
        if (!encoded)
            result = memory(arena);
        else if (!mesh_asset_encode(encoded, bytes, mesh->vertices, mesh->count, mesh->frames, mesh->indices,
                                    mesh->index_count, mesh->textured))
            result = error(0);
        else
            *native = {encoded, bytes, in.path, in.variant};
    }
    detail::arena_clear(&staging);
    return result;
}
detail::MeshInputFormat detail::mesh_input_format(const char *path) {
    const char *suffix = path ? strrchr(path, '.') : nullptr;
    if (suffix && !strcmp(suffix, ".mesh"))
        return MeshInputFormat::native;
    if (suffix && !strcmp(suffix, ".obj"))
        return MeshInputFormat::obj;
    return MeshInputFormat::unknown;
}
AssetError prepare_mesh_input(const AssetInput &in, AssetArena *arena, AssetInput *native) {
    if (!arena || !native || !in.bytes || !in.size)
        return {ASSET_INVALID, 0};
    switch (detail::mesh_input_format(in.path)) {
    case detail::MeshInputFormat::native:
        *native = in;
        return {ASSET_OK, 0};
    case detail::MeshInputFormat::obj:
        return import_obj_mesh(in, arena, native);
    case detail::MeshInputFormat::unknown:
        return error(0);
    }
    return error(0);
}
} // namespace veingine::assets
