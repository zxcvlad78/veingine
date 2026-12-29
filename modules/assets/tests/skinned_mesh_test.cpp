#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace a = veingine::assets;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "skinned mesh: %s\n", label);
        exit(1);
    }
}
static const a::SkinnedMeshVertex vertices[]{
    {{{{-1, 0, 0}, {1, 1, 1}, {0, 0, 1}}, {0, 0}}, {0, 1, 0, 0}, {.75f, .25f, 0, 0}},
    {{{{2, 0, 0}, {1, 1, 1}, {0, 0, 1}}, {1, 0}}, {1, 0, 0, 0}, {1, 0, 0, 0}},
    {{{{0, 3, -4}, {1, 1, 1}, {0, 0, 1}}, {0, 1}}, {0, 1, 0, 0}, {.5f, .5f, 0, 0}}};
static a::AssetHandle request(a::AssetServer *server, a::AssetTypeId type, const void *bytes, size_t size) {
    a::AssetHandle h{};
    check(a::asset_request_memory(server, type, "skinned-test", 0, bytes, size, &h) == a::ASSET_OK,
          "request");
    for (unsigned i = 0; i < 5000 && a::asset_stats(server).pending; ++i) {
        a::asset_pump(server, 4);
        usleep(1000);
    }
    check(!a::asset_stats(server).pending, "completion");
    return h;
}
static void reject(a::AssetServer *server, a::AssetTypeId type, const void *bytes, size_t size) {
    const auto h = request(server, type, bytes, size);
    a::AssetInfo info{};
    check(!a::asset_get(server, h, type) && a::asset_info(server, h, &info) == a::ASSET_OK &&
              info.state == a::ASSET_FAILED && info.error.status == a::ASSET_DECODE,
          "reject malformed wire data");
    check(a::asset_release(server, h) == a::ASSET_OK && !a::asset_stats(server).payload_bytes,
          "release malformed arena");
}
int main() {
    constexpr uint32_t indices[]{0, 1, 2};
    uint8_t bytes[20 + sizeof(vertices) + sizeof(indices)]{}, original[sizeof(bytes)]{};
    check(a::skinned_mesh_asset_size(3, 3, 2) == sizeof(bytes) &&
              a::skinned_mesh_asset_encode(bytes, sizeof(bytes), vertices, 3, indices, 3, 2),
          "canonical VSKM encoding");
    check(!memcmp(bytes, "VSKM", 4) && a::read_u32_le(bytes + 4) == 1 && a::read_u32_le(bytes + 8) == 3 &&
              a::read_u32_le(bytes + 16) == 2 && a::read_u32_le(bytes + 20 + 44 + 4) == 1,
          "wire fields");
    memcpy(original, bytes, sizeof(bytes));
    auto *server = a::asset_server_create({nullptr, 8, 1, 4, 1, 128, 4096, 65536, 256});
    a::AssetTypeId type{};
    check(server && a::asset_register(server, a::skinned_mesh_source_loader(), &type) == a::ASSET_OK &&
              a::asset_type_matches(server, type, a::skinned_mesh_source_type_tag()),
          "tagged source loader");
    const auto h = request(server, type, bytes, sizeof(bytes));
    const auto *mesh = static_cast<const a::SkinnedMeshData *>(a::asset_get(server, h, type));
    check(mesh && mesh->count == 3 && mesh->index_count == 3 && mesh->joint_count == 2 && !a::skeleton_layout_known(mesh->layout) &&
              !memcmp(mesh->vertices, vertices, sizeof(vertices)) &&
              !memcmp(mesh->indices, indices, sizeof(indices)) && mesh->bounds_min[0] == -1 &&
              mesh->bounds_min[2] == -4 && mesh->bounds_max[0] == 2 && mesh->bounds_max[1] == 3,
          "exact roundtrip and bind bounds");
    check(a::asset_release(server, h) == a::ASSET_OK && !a::asset_stats(server).payload_bytes,
          "release resident");
    a::SkinnedMeshVertex invalid[3];
    memcpy(invalid, vertices, sizeof(vertices));
    invalid[0].weights[0] = .5f;
    check(!a::skinned_mesh_asset_encode(bytes, sizeof(bytes), invalid, 3, indices, 3, 2) &&
              !memcmp(bytes, original, sizeof(bytes)),
          "sum validation transactional");
    memcpy(invalid, vertices, sizeof(vertices));
    invalid[0].joints[3] = 2;
    check(!a::skinned_mesh_asset_encode(bytes, sizeof(bytes), invalid, 3, indices, 3, 2) &&
              !memcmp(bytes, original, sizeof(bytes)),
          "zero-weight index still bounded");
    check(!a::skinned_mesh_asset_encode(bytes, sizeof(bytes),
                                        reinterpret_cast<const a::SkinnedMeshVertex *>(bytes + 20), 3,
                                        indices, 3, 2) &&
              !memcmp(bytes, original, sizeof(bytes)),
          "overlapping payload rejected before read");
    check(!a::skinned_mesh_asset_size(SIZE_MAX, 3, 2) && !a::skinned_mesh_asset_size(3, SIZE_MAX, 2) &&
              !a::skinned_mesh_asset_size(3, 3, 0),
          "size overflow");
    reject(server, type, bytes, sizeof(bytes) - 1);
    struct Mutation {
        size_t offset;
        uint32_t value;
    };
    const Mutation mutations[]{{0, 0},
                               {4, 2},
                               {8, UINT32_MAX},
                               {16, 0},
                               {20 + 44, 2},
                               {20 + 60, 0x7f800000},
                               {20 + 60, 0xbf800000},
                               {20 + 60, 0},
                               {20, 0x7fc00000},
                               {sizeof(bytes) - 4, 3}};
    for (const auto &m : mutations) {
        memcpy(bytes, original, sizeof(bytes));
        a::write_u32_le(bytes + m.offset, m.value);
        reject(server, type, bytes, sizeof(bytes));
    }
    uint8_t bind[2*skeleton_fixture::record]{};
    skeleton_fixture::layout(bind);
    a::SkeletonLayoutId id{},other{};
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&id),"ordered layout");
    a::write_f32_le(bind+8,-0.f);
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&a::skeleton_layout_matches(id,other),
          "signed zero canonicalization");
    bind[56]='b';bind[sizeof(bind)-1]='a';
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&!a::skeleton_layout_matches(id,other),
          "same parent and rest but swapped keys incompatible");
    skeleton_fixture::layout(bind);
    a::write_u32_le(bind+skeleton_fixture::record,UINT32_MAX);
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&!a::skeleton_layout_matches(id,other),
          "same keys and count but different parent incompatible");
    skeleton_fixture::layout(bind);
    a::write_f32_le(bind+skeleton_fixture::record+16,.25f);
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&!a::skeleton_layout_matches(id,other),
          "same keys and count but different bind incompatible");
    uint8_t bound[24+sizeof(bind)+sizeof(vertices)+sizeof(indices)]{};
    check(a::skinned_mesh_asset_encode(bound,sizeof(bound),vertices,3,indices,3,2,{bind,sizeof(bind)}),"V2 encode");
    const auto ready=request(server,type,bound,sizeof(bound));
    mesh=static_cast<const a::SkinnedMeshData *>(a::asset_get(server,ready,type));
    check(mesh&&a::skeleton_layout_matches(mesh->layout,other),"V2 exact identity through AssetServer");
    check(a::asset_release(server,ready)==a::ASSET_OK,"release V2");
    bound[24+sizeof(bind)-1]=bound[24+56];
    reject(server,type,bound,sizeof(bound)); // duplicate key
    skeleton_fixture::layout(bind);
    a::write_f32_le(bind+4,0);
    check(!a::skeleton_layout_decode({bind,sizeof(bind)},2,&other),"singular bind rejected");
    // Exact determinant agreement for actual V2 layout, writer and reader.
    skeleton_fixture::layout(bind);
    const auto unchanged=other;
    skeleton_fixture::cancellation_bind(bind+4,false);
    check(!a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&
          other.low==unchanged.low&&other.high==unchanged.high,"dependent inverse bind rejects without identity publication");
    uint8_t preserved[sizeof(bound)];memcpy(preserved,bound,sizeof(bound));
    check(!a::skinned_mesh_asset_encode(bound,sizeof(bound),vertices,3,indices,3,2,{bind,sizeof(bind)})&&
          !memcmp(bound,preserved,sizeof(bound)),"dependent V2 writer rejects before writing");
    skeleton_fixture::cancellation_bind(bind+4,true);
    check(a::skeleton_layout_decode({bind,sizeof(bind)},2,&other)&&
          a::skinned_mesh_asset_encode(bound,sizeof(bound),vertices,3,indices,3,2,{bind,sizeof(bind)}),
          "exact determinant one binds accepted");
    const auto narrow=request(server,type,bound,sizeof(bound));
    mesh=static_cast<const a::SkinnedMeshData *>(a::asset_get(server,narrow,type));
    check(mesh&&a::skeleton_layout_matches(mesh->layout,other),"near-cancellation V2 identity roundtrip");
    check(a::asset_release(server,narrow)==a::ASSET_OK,"release exact V2");
    skeleton_fixture::cancellation_bind(bound+24+4,false);
    reject(server,type,bound,sizeof(bound));
    a::asset_server_destroy(server);
    puts("VSKM codec: exact weights/joints/vertices, bounds, overflow and malformed wire rejected");
}
