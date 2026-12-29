#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
using namespace veingine::assets;

namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "CPU mesh: %s\n", label);
        exit(1);
    }
}
AssetHandle request(AssetServer *server, AssetTypeId type, const char *key, const void *data, size_t size) {
    AssetHandle h{};
    check(asset_request_memory(server, type, key, 0, data, size, &h) == ASSET_OK, "request");
    for (unsigned i = 0; i < 5000 && asset_stats(server).pending; ++i) {
        asset_pump(server, 4);
        usleep(1000);
    }
    check(!asset_stats(server).pending, "completion");
    return h;
}
void release(AssetServer *s, AssetHandle h) {
    check(asset_release(s, h) == ASSET_OK && !asset_stats(s).payload_bytes, "release all mesh bytes");
}
void reject(AssetServer *s, AssetTypeId type, const char *key, const void *data, size_t size) {
    auto h = request(s, type, key, data, size);
    AssetInfo info{};
    check(!asset_get(s, h, type) && asset_info(s, h, &info) == ASSET_OK && info.state == ASSET_FAILED &&
              info.error.status == ASSET_DECODE,
          "invalid mesh rejected");
    release(s, h);
}
} // namespace
int main() {
    auto *s = asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    AssetTypeId raw{}, file{};
    check(s && asset_register(s, mesh_source_loader(false), &raw) == ASSET_OK &&
              asset_register(s, mesh_source_loader(true), &file) == ASSET_OK &&
              asset_type_matches(s, raw, mesh_source_type_tag()) &&
              asset_type_matches(s, file, mesh_source_type_tag()),
          "CPU mesh loaders share native type schema");
    const MeshVertex verts[] = {{{0, 0, 0}, {1, 1, 1}, {0, 0, 1}}, {{1, 0, 0}, {1, 1, 1}, {0, 0, 1}},
                                {{0, 1, 0}, {1, 1, 1}, {0, 0, 1}}, {{-2, -3, -4}, {1, 1, 1}, {0, 0, 1}},
                                {{5, 6, 7}, {1, 1, 1}, {0, 0, 1}}, {{0, 1, 0}, {1, 1, 1}, {0, 0, 1}}};
    const uint32_t indices[]{0, 1, 2};
    uint8_t bytes[16 + sizeof(verts) + sizeof(indices)];
    check(mesh_asset_size(3, 2, 3, false) == sizeof(bytes) &&
              mesh_asset_encode(bytes, sizeof(bytes), verts, 3, 2, indices, 3, false),
          "portable indexed encoding");
    uint8_t unchanged[sizeof(bytes)];
    memcpy(unchanged, bytes, sizeof(bytes));
    const uint32_t invalid_indices[]{0, 1, 3};
    check(!mesh_asset_encode(bytes, sizeof(bytes), verts, 3, 2, invalid_indices, 3, false) &&
              !memcmp(bytes, unchanged, sizeof(bytes)),
          "encoder invalid index rollback");
    MeshVertex invalid_vertices[6];
    memcpy(invalid_vertices, verts, sizeof(verts));
    invalid_vertices[5].normal[2] = INFINITY;
    check(!mesh_asset_encode(bytes, sizeof(bytes), invalid_vertices, 3, 2, indices, 3, false) &&
              !memcmp(bytes, unchanged, sizeof(bytes)),
          "encoder nonfinite rollback");
    check(!mesh_asset_encode(bytes, sizeof(bytes), bytes + 16, 3, 2, indices, 3, false) &&
              !memcmp(bytes, unchanged, sizeof(bytes)),
          "encoder overlapping buffers rejected");
    auto h = request(s, raw, "binary/no_suffix", bytes, sizeof(bytes));
    const auto *mesh = asset_get(s, TypedAssetHandle<MeshData>{h, raw});
    check(asset_matches_key(s,h,raw,"binary/no_suffix",sizeof("binary/no_suffix")-1,0)&&
          !asset_matches_key(s,h,file,"binary/no_suffix",sizeof("binary/no_suffix")-1,0)&&
          !asset_matches_key(s,h,raw,"binary/no_suffix",sizeof("binary/no_suffix")-1,1)&&
          !asset_matches_key(s,h,raw,"binary/./no_suffix",sizeof("binary/./no_suffix")-1,0),
          "exact canonical key, type and variant without alias normalization");
    check(mesh && mesh->count == 3 && mesh->frames == 2 && mesh->index_count == 3 && !mesh->textured &&
              mesh->bounds_min[0] == -2 && mesh->bounds_min[1] == -3 && mesh->bounds_min[2] == -4 &&
              mesh->bounds_max[0] == 5 && mesh->bounds_max[1] == 6 && mesh->bounds_max[2] == 7 &&
              !memcmp(mesh->vertices, verts, sizeof(verts)) &&
              !memcmp(mesh->indices, indices, sizeof(indices)),
          "multi-frame CPU vertices, indices and conservative bounds");
    release(s, h);
    check(!asset_matches_key(s,h,raw,"binary/no_suffix",sizeof("binary/no_suffix")-1,0),"released handle no longer matches key");
    h = request(s, file, "asset.mesh", bytes, sizeof(bytes));
    mesh = asset_get(s, TypedAssetHandle<MeshData>{h, file});
    check(mesh && mesh->frames == 2 && mesh->bounds_max[2] == 7, "file-aware native bytes");
    release(s, h);
    bytes[12] = 2;
    reject(s, raw, "binary", bytes, sizeof(bytes));
    bytes[12] = 0;
    write_u32_le(bytes + sizeof(bytes) - 4, 3);
    reject(s, raw, "outside-index", bytes, sizeof(bytes));
    write_u32_le(bytes + sizeof(bytes) - 4, 2);
    write_f32_le(bytes + 16, INFINITY);
    reject(s, raw, "infinity", bytes, sizeof(bytes));
    write_f32_le(bytes + 16, 0);
    reject(s, file, "unknown.gltf", bytes, sizeof(bytes));
    reject(s, raw, "short", bytes, sizeof(bytes) - 1);
    // Compare persistent bytes for equivalent native and OBJ geometry.
    // Key lengths match, and all OBJ converter scratch must be released.
    uint8_t simple[16 + 3 * sizeof(MeshVertex)];
    check(mesh_asset_encode(simple, sizeof(simple), verts, 3, 1, nullptr, 0, false),
          "native equivalent triangle");
    h = request(s, file, "x.mesh", simple, sizeof(simple));
    mesh = asset_get(s, TypedAssetHandle<MeshData>{h, file});
    check(mesh && mesh->count == 3, "native triangle loaded");
    const size_t resident = asset_stats(s).payload_bytes;
    release(s, h);
    const char obj[] = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    h = request(s, file, "xy.obj", obj, sizeof(obj) - 1);
    mesh = asset_get(s, TypedAssetHandle<MeshData>{h, file});
    check(mesh && mesh->count == 3 && mesh->frames == 1 && !mesh->index_count && !mesh->textured &&
              mesh->bounds_min[0] == 0 && mesh->bounds_max[0] == 1 && mesh->bounds_max[1] == 1 &&
              !memcmp(mesh->vertices, verts, 3 * sizeof(MeshVertex)) &&
              asset_stats(s).payload_bytes == resident,
          "OBJ publishes equivalent CPU resource without retained conversion scratch");
    release(s, h);
    const char invalid[] = "v 0 0 0\nv 1 0 0\nf 1 2 3\n";
    reject(s, file, "bad.obj", invalid, sizeof(invalid) - 1);
    const TexturedMeshVertex textured[] = {{{{-1, 0, 0}, {1, 1, 1}, {0, 0, 1}}, {0, 1}},
                                           {{{1, 2, 0}, {1, 1, 1}, {0, 0, 1}}, {1, 0}}};
    uint8_t wire[16 + sizeof(textured)];
    check(mesh_asset_encode(wire, sizeof(wire), textured, 2, 1, nullptr, 0, true), "textured encoding");
    h = request(s, raw, "textured", wire, sizeof(wire));
    mesh = asset_get(s, TypedAssetHandle<MeshData>{h, raw});
    check(mesh && mesh->textured && !memcmp(mesh->vertices, textured, sizeof(textured)) &&
              mesh->bounds_min[0] == -1 && mesh->bounds_max[1] == 2,
          "typed textured decode");
    release(s, h);
    asset_server_destroy(s);
    puts("CPU mesh: typed native and OBJ assets, all-frame bounds, failure and staging cleanup passed");
}
