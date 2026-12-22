#include "../src/internal.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/texture.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a = veingine::assets;
static void check(bool valid, const char *why) {
    if (!valid) {
        fprintf(stderr, "CPU texture: %s\n", why);
        exit(1);
    }
}
static a::AssetError decode(const a::AssetInput &input, a::AssetArena *arena, void *opaque, void **out) {
    a::TextureData *data{};
    const auto result = a::texture_decode_native(input, arena, *static_cast<const uint32_t *>(opaque), &data);
    if (result.status == a::ASSET_OK)
        *out = data;
    return result;
}
static a::AssetHandle request(a::AssetServer *server, a::AssetTypeId type, const void *bytes, size_t size) {
    a::AssetHandle handle{};
    check(a::asset_request_memory(server, type, "texture", 0, bytes, size, &handle) == a::ASSET_OK,
          "request");
    for (unsigned i = 0; i < 5000 && a::asset_stats(server).pending; ++i) {
        a::asset_pump(server, 4);
        usleep(1000);
    }
    check(!a::asset_stats(server).pending, "decode completed");
    return handle;
}
static void reject(a::AssetServer *s, a::AssetTypeId type, const void *bytes, size_t size) {
    const auto h = request(s, type, bytes, size);
    a::AssetInfo info{};
    check(!a::asset_get(s, h, type) && a::asset_info(s, h, &info) == a::ASSET_OK &&
              info.state == a::ASSET_FAILED && info.error.status == a::ASSET_DECODE,
          "malformed native image rejected");
    check(a::asset_release(s, h) == a::ASSET_OK, "release failure");
}
int main() {
    auto *server = a::asset_server_create({nullptr, 4, 3, 4, 1, 128, 4096, 4096, 256});
    uint32_t rgba_channels = 4, mask_channels = 1, invalid_channels = 3;
    a::AssetTypeId rgba{}, mask{}, invalid{};
    check(server &&
              a::asset_register(server, {decode, nullptr, nullptr, &rgba_channels}, &rgba) == a::ASSET_OK &&
              a::asset_register(server, {decode, nullptr, nullptr, &mask_channels}, &mask) == a::ASSET_OK &&
              a::asset_register(server, {decode, nullptr, nullptr, &invalid_channels}, &invalid) ==
                  a::ASSET_OK,
          "register test decoders");
    uint8_t image[]{2, 0, 0, 0, 1, 0, 0, 0, 10, 20, 30, 40, 50, 60, 70, 80};
    a::AssetArena detached{};
    a::TextureData sentinel{}, *output = &sentinel;
    const a::AssetInput input{image, sizeof(image), "texture", 0};
    check(a::texture_decode_native(input, &detached, 4, &output).status == a::ASSET_INVALID &&
              output == &sentinel &&
              a::texture_decode_native(input, nullptr, 4, &output).status == a::ASSET_INVALID &&
              output == &sentinel,
          "invalid arena cannot report success or change output");
    auto h = request(server, rgba, image, sizeof(image));
    const auto *decoded = static_cast<const a::TextureData *>(a::asset_get(server, h, rgba));
    check(decoded && decoded->width == 2 && decoded->height == 1 && decoded->channels == 4 &&
              !memcmp(decoded->pixels, image + 8, 8),
          "RGBA exact pixels");
    image[8] = 90;
    check(decoded->pixels[0] == 10, "decoded pixels independently owned");
    check(a::asset_release(server, h) == a::ASSET_OK, "release RGBA");
    h = request(server, mask, image, 10);
    decoded = static_cast<const a::TextureData *>(a::asset_get(server, h, mask));
    check(decoded && decoded->channels == 1 && decoded->pixels[0] == 90 && decoded->pixels[1] == 20,
          "mask exact pixels");
    check(a::asset_release(server, h) == a::ASSET_OK, "release mask");
    reject(server, rgba, image, sizeof(image) - 1);
    reject(server, mask, image, sizeof(image));
    reject(server, invalid, image, sizeof(image));
    a::write_u32_le(image, UINT32_MAX);
    a::write_u32_le(image + 4, UINT32_MAX);
    reject(server, rgba, image, sizeof(image));
    a::write_u32_le(image, 0);
    a::write_u32_le(image + 4, 1);
    reject(server, rgba, image, sizeof(image));
    check(!a::asset_stats(server).payload_bytes, "all texture payload bytes released");
    a::asset_server_destroy(server);
    puts("CPU native texture: RGBA/mask, exact length, overflow, ownership");
}
