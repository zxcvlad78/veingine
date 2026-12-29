#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/read_pass.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {
using namespace veingine::assets;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "shader source:%d: %s\n", __LINE__, #x); exit(1); } } while (0)
constexpr char source[] = "#version 330 core\nvoid main(){}\n";
constexpr char replacement[] = "#version 330 core\nvoid main(){float v=1.;}\n";

void write_file(const char *path, const void *bytes, size_t size) {
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(bytes, 1, size, f) == size && fclose(f) == 0);
}
AssetInfo ready(AssetServer *server, AssetHandle handle) {
    AssetInfo info{};
    for (unsigned i = 0; i < 3000; ++i) {
        asset_pump(server, 8);
        CHECK(asset_info(server, handle, &info) == ASSET_OK);
        if (!info.pending) return info;
        usleep(1000);
    }
    CHECK(false);
    return {};
}
void exact(AssetServer *server, AssetHandle handle, AssetTypeId type, const char *bytes, size_t size,
           uint64_t revision) {
    uint64_t actual{};
    const auto *v = static_cast<const ShaderSource *>(
        asset_get_ready(server, handle, type, shader_source_type_tag(), &actual));
    CHECK(v && v->size == size && !memcmp(v->bytes, bytes, size) && actual == revision);
}
void bounded_source() {
    AssetConfig config{nullptr, 2, 1, 1, 1, 128, sizeof(source) - 1, 4096, 256};
    auto *server = asset_server_create(config);
    AssetTypeId type{};
    AssetHandle handle{};
    CHECK(server && asset_register(server, shader_source_loader(), &type) == ASSET_OK);
    CHECK(asset_request_memory(server, type, "too-long", 0, replacement, sizeof(replacement) - 1, &handle) == ASSET_LIMIT &&
          !handle.owner && !asset_stats(server).entries);
    CHECK(asset_request_memory(server, type, "exact", 0, source, sizeof(source) - 1, &handle) == ASSET_OK &&
          ready(server, handle).state == ASSET_READY);
    const auto cost = asset_stats(server).payload_peak;
    CHECK(cost > sizeof(source) - 1 && asset_release(server, handle) == ASSET_OK &&
          asset_server_destroy(server) == ASSET_OK);
    // One byte less than measured peak still admits the source, but cannot
    // retain the immutable decoded payload. No failed publication or leak.
    config.max_payload_bytes = cost - 1;
    server = asset_server_create(config);
    CHECK(server && asset_register(server, shader_source_loader(), &type) == ASSET_OK);
    CHECK(asset_request_memory(server, type, "exact", 0, source, sizeof(source) - 1, &handle) == ASSET_OK);
    const auto failed = ready(server, handle);
    CHECK(failed.state == ASSET_FAILED && failed.error.status == ASSET_LIMIT && !failed.revision);
    CHECK(asset_release(server, handle) == ASSET_OK && asset_stats(server).payload_bytes == 0 &&
          asset_server_destroy(server) == ASSET_OK);
}
void packed(const char *path, const PackLimits &limits) {
    const AssetConfig config{nullptr, 2, 1, 2, 1, 128, 4096, 32768, 512};
    auto *server = asset_server_create_packed(config, path, limits);
    AssetTypeId type{};
    AssetHandle handle{};
    CHECK(server && asset_register(server, shader_source_loader(), &type) == ASSET_OK);
    CHECK(asset_request(server, type, "stage.glsl", 0, &handle) == ASSET_OK);
    CHECK(ready(server, handle).state == ASSET_READY);
    exact(server, handle, type, source, sizeof(source) - 1, 1);
    CHECK(asset_release(server, handle) == ASSET_OK && asset_server_destroy(server) == ASSET_OK);
}
}
int main() {
    bounded_source();
    CHECK(shader_source_valid({source, sizeof(source) - 1}));
    CHECK(!shader_source_valid({source, sizeof(source)}) && !shader_source_valid({source, 0}) &&
          !shader_source_valid({nullptr, 10}));
    char dir[] = "/tmp/veingine-shader-source-XXXXXX";
    CHECK(mkdtemp(dir));
    char path[128], archive[128], link[128], empty[128];
    CHECK(snprintf(path, sizeof(path), "%s/stage.glsl", dir) > 0 &&
          snprintf(archive, sizeof(archive), "%s/assets.vngpck", dir) > 0 &&
          snprintf(link, sizeof(link), "%s/linked.glsl", dir) > 0 &&
          snprintf(empty, sizeof(empty), "%s/empty.glsl", dir) > 0);
    write_file(path, source, sizeof(source) - 1);
    write_file(empty, "", 0);
    CHECK(symlink(path, link) == 0);
    ShaderSourceFile direct{};
    CHECK(shader_source_read_file(link, sizeof(source) - 1, &direct).status == ASSET_OK &&
          direct.size == sizeof(source) - 1 && !memcmp(direct.bytes, source, direct.size));
    const auto *previous_bytes = direct.bytes;
    const auto previous_size = direct.size;
    CHECK(shader_source_read_file(path, 4096, &direct).status == ASSET_INVALID &&
          direct.bytes == previous_bytes && direct.size == previous_size);
    shader_source_free_file(&direct);
    CHECK(!direct.bytes && !direct.size);
    CHECK(shader_source_read_file(path, sizeof(source) - 2, &direct).status == ASSET_LIMIT &&
          shader_source_read_file(empty, 4096, &direct).status == ASSET_INVALID &&
          shader_source_read_file(dir, 4096, &direct).status == ASSET_IO &&
          !direct.bytes && !direct.size);
    const PackLimits limits{8, 4096, 128, 4096, 32768};
    const char *keys[]{"stage.glsl"};
    CHECK(asset_pack_write(dir, archive, keys, 1, limits).status == ASSET_OK);

    AssetConfig config{dir, 8, 2, 4, 1, 128, 4096, 65536, 512};
    auto *server = asset_server_create(config);
    AssetTypeId type{}, raw{};
    AssetHandle disk{}, memory{}, duplicate{}, malformed{}, zero{}, wrong{};
    CHECK(server && asset_register(server, shader_source_loader(), &type) == ASSET_OK &&
          asset_register(server, raw_bytes_asset_loader(), &raw) == ASSET_OK &&
          asset_type_matches(server, type, shader_source_type_tag()) &&
          !asset_type_matches(server, raw, shader_source_type_tag()));
    CHECK(asset_request(server, type, "stage.glsl", 0, &disk) == ASSET_OK);
    CHECK(asset_request_memory(server, type, "memory", 0, source, sizeof(source) - 1, &memory) == ASSET_OK);
    CHECK(asset_request_memory(server, type, "memory", 0, source, sizeof(source) - 1, &duplicate) == ASSET_OK &&
          duplicate.slot == memory.slot && duplicate.generation == memory.generation && duplicate.owner == memory.owner);
    CHECK(asset_request_memory(server, type, "nul", 0, source, sizeof(source), &malformed) == ASSET_OK);
    CHECK(asset_request_memory(server, type, "empty", 0, nullptr, 0, &zero) == ASSET_OK);
    CHECK(ready(server, disk).state == ASSET_READY && ready(server, memory).references == 2 &&
          ready(server, malformed).error.status == ASSET_DECODE && ready(server, zero).state == ASSET_FAILED);
    exact(server, disk, type, source, sizeof(source) - 1, 1);
    exact(server, memory, type, source, sizeof(source) - 1, 1);
    CHECK(asset_request_memory(server, raw, "wrong", 0, source, sizeof(source) - 1, &wrong) == ASSET_OK &&
          ready(server, wrong).state == ASSET_READY);
    uint64_t unchanged = 91;
    CHECK(!asset_get_ready(server, wrong, raw, shader_source_type_tag(), &unchanged) && unchanged == 91);
    CHECK(asset_release(server, malformed) == ASSET_OK && asset_release(server, zero) == ASSET_OK &&
          asset_release(server, wrong) == ASSET_OK && asset_release(server, duplicate) == ASSET_OK);
    const auto before = asset_stats(server);
    write_file(path, source, sizeof(source)); // includes NUL
    CHECK(shader_source_read_file(path, 4096, &direct).status == ASSET_DECODE && !direct.bytes);
    CHECK(asset_reload(server, disk) == ASSET_OK);
    const auto failed = ready(server, disk);
    CHECK(failed.state == ASSET_READY && failed.error.status == ASSET_DECODE &&
          failed.revision == 1 && asset_stats(server).payload_bytes == before.payload_bytes);
    exact(server, disk, type, source, sizeof(source) - 1, 1);
    write_file(path, replacement, sizeof(replacement) - 1);
    CHECK(asset_reload(server, disk) == ASSET_OK && ready(server, disk).revision == 2);
    exact(server, disk, type, replacement, sizeof(replacement) - 1, 2);
    exact(server, memory, type, source, sizeof(source) - 1, 1);
    CHECK(asset_release(server, memory) == ASSET_OK && asset_release(server, disk) == ASSET_OK &&
          asset_stats(server).payload_bytes == 0 && asset_server_destroy(server) == ASSET_OK);
    // Packed bytes are independent of later disk content.
    CHECK(unlink(path) == 0 && unlink(link) == 0 && unlink(empty) == 0);
    packed(archive, limits);
    CHECK(unlink(archive) == 0 && rmdir(dir) == 0);
    puts("Typed shader source: file/memory/package bytes, bounds, resident reload and ownership verified");
}
