#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh_import.hpp"
#include "veingine/assets/server.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace assets = veingine::assets;
using namespace veingine::assets;
namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "OBJ importer: %s\n", label);
        exit(1);
    }
}
struct MeshBytes {
    const uint8_t *bytes;
    size_t size;
    uint64_t variant;
};
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *a, void *, void **out) {
    assets::AssetInput native{};
    assets::AssetInput existing{in.bytes, in.size, "native.mesh", in.variant};
    assets::AssetInput passthrough{};
    check(prepare_mesh_input(existing, a, &passthrough).status == assets::ASSET_OK &&
              passthrough.bytes == existing.bytes && passthrough.size == existing.size &&
              passthrough.path == existing.path && passthrough.variant == existing.variant,
          "native bytes passed through without allocation");
    existing.path = "unsupported.gltf";
    check(prepare_mesh_input(existing, a, &passthrough).status == assets::ASSET_DECODE &&
              passthrough.bytes == in.bytes && !strcmp(passthrough.path, "native.mesh"),
          "unsupported format rejected without changing output");
    auto result = prepare_mesh_input(in, a, &native);
    if (result.status != assets::ASSET_OK)
        return result;
    check(native.path == in.path && native.variant == in.variant, "preserve borrowed path and variant");
    auto *mesh = static_cast<MeshBytes *>(assets::asset_allocate(a, sizeof(MeshBytes), alignof(MeshBytes)));
    if (!mesh)
        return {assets::asset_allocation_status(a), 0};
    *mesh = {native.bytes, native.size, native.variant};
    *out = mesh;
    return result;
}
assets::AssetHandle request(assets::AssetServer *s, assets::AssetTypeId type, const char *data, size_t size) {
    assets::AssetHandle h{};
    check(assets::asset_request_memory(s, type, "mesh.obj", 37, data, size, &h) == assets::ASSET_OK,
          "request OBJ");
    for (unsigned i = 0; i < 5000 && assets::asset_stats(s).pending; ++i) {
        assets::asset_pump(s, 1);
        usleep(1000);
    }
    check(!assets::asset_stats(s).pending, "asset completion");
    return h;
}
void release(assets::AssetServer *s, assets::AssetHandle h) {
    check(assets::asset_release(s, h) == assets::ASSET_OK && !assets::asset_stats(s).payload_bytes,
          "release all arena bytes");
}
void reject(assets::AssetServer *s, assets::AssetTypeId type, const char *data, size_t size,
            assets::AssetStatus expected = assets::ASSET_DECODE) {
    auto h = request(s, type, data, size);
    assets::AssetInfo info{};
    check(!assets::asset_get(s, h, type) && assets::asset_info(s, h, &info) == assets::ASSET_OK &&
              info.state == assets::ASSET_FAILED && info.error.status == expected,
          "invalid OBJ rejected");
    release(s, h);
}
void valid(assets::AssetServer *s, assets::AssetTypeId type, const char *source, bool textured) {
    auto h = request(s, type, source, strlen(source));
    const auto *mesh = static_cast<const MeshBytes *>(assets::asset_get(s, h, type));
    check(mesh && mesh->variant == 37, "native bytes ready");
    const auto *p = mesh->bytes;
    const unsigned stride = textured ? 44 : 36;
    check(mesh->size == 16 + 3 * stride && assets::read_u32_le(p) == 3 && assets::read_u32_le(p + 4) == 1 &&
              assets::read_u32_le(p + 8) == 0 && assets::read_u32_le(p + 12) == unsigned(textured),
          "native unindexed layout");
    const float positions[3][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    for (unsigned i = 0; i < 3; ++i) {
        const auto *v = p + 16 + i * stride;
        for (unsigned j = 0; j < 3; ++j) {
            check(assets::read_f32_le(v + j * 4) == positions[i][j], "position");
            check(assets::read_f32_le(v + (j + 3) * 4) == 1, "neutral white");
            check(assets::read_f32_le(v + (j + 6) * 4) == float(j == 2), "flat/authored normalized normal");
        }
        if (textured) {
            check(assets::read_f32_le(v + 36) == float(i == 1) &&
                      assets::read_f32_le(v + 40) == float(i == 2),
                  "preserve UV");
        }
    }
    release(s, h);
}
} // namespace
int main() {
    auto *server = assets::asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    assets::AssetTypeId type{};
    check(server &&
              assets::asset_register(server, {decode, nullptr, nullptr, nullptr}, &type) == assets::ASSET_OK,
          "asset server");
    constexpr char triangle[] = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    valid(server, type, triangle, false);
    valid(server, type,
          "# mixed whitespace\r\n v 0 0 0\r\nv\t1 0 0\nv 0 1 0\n"
          "vt 0 0\nvt 1 0\nvt 0 1\nvn 0 0 2\nusemtl ignored\nf -3/-3/-1 -2/-2/-1 -1/-1/-1 # comment",
          true);
    valid(server, type, "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 2\nf 1//1 2//1 3//1", false);
    const char *bad[] = {"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3 1", // nontriangular
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 0",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 -4",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9223372036854775808",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2/ 3",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 2", // degenerate
                         "v 0 0 0\nv 1 0 0\nv 2 0 0\nf 1 2 3", // collinear
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nf 1 2/1 3",
                         "v nan 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3",
                         "v 1e99 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3",
                         "v 0 0 0 1\nv 1 0 0\nv 0 1 0\nf 1 2 3", // unsupported homogeneous coordinate
                         "v 0 0 0\nv 1 0 0\nf 1 2 3\nv 0 1 0",   // forward index
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 0\nf 1//1 2//1 3//1",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1//2 2//2 3//2",
                         "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\nl 1 2"};
    for (const char *entry : bad)
        reject(server, type, entry, strlen(entry));
    const char embedded[] = "v 0 0 0\0v 1 0 0\nv 0 1 0\nf 1 2 3";
    reject(server, type, embedded, sizeof(embedded) - 1);
    assets::asset_server_destroy(server);
    server = assets::asset_server_create({nullptr, 2, 1, 1, 1, 128, 4096, 256, 128});
    check(server &&
              assets::asset_register(server, {decode, nullptr, nullptr, nullptr}, &type) == assets::ASSET_OK,
          "bounded server");
    reject(server, type, triangle, sizeof(triangle) - 1, assets::ASSET_LIMIT);
    assets::asset_server_destroy(server);
    puts("OBJ importer: actual async decode, native bytes, relative indices, UV/normals, malformed input and "
         "budget passed");
}
