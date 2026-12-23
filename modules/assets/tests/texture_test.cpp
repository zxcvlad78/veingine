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
static a::AssetError decode_array(const a::AssetInput &input, a::AssetArena *arena, void *opaque, void **out) {
    a::TextureArrayData *data{};
    const auto result = a::texture_array_decode_native(input, arena, *static_cast<const uint32_t *>(opaque), &data);
    if (result.status == a::ASSET_OK)
        *out = data;
    return result;
}
static void array_test(a::AssetServer *server, a::AssetTypeId array) {
    uint8_t bytes[]{0, 1, 2, 3, 4, 5, 6, 7};
    a::TextureArrayData source{2, 2, 2, 1, bytes, sizeof(bytes)};
    uint8_t encoded[3 * sizeof(uint32_t) + sizeof(bytes)]{};
    check(a::texture_array_pixel_size(2, 2, 2, 1) == sizeof(bytes) &&
          a::texture_array_native_size(2, 2, 2, 1) == sizeof(encoded), "array size");
    check(!a::texture_array_native_size(UINT32_MAX, UINT32_MAX, UINT32_MAX, 4) &&
          !a::texture_array_native_size(1,1,0,1) && !a::texture_array_native_size(1,1,1,3),
          "array overflow and invalid dimensions/channels");
    check(!a::texture_array_encode_native(source, encoded, sizeof(encoded)-1) &&
          a::texture_array_encode_native(source, encoded, sizeof(encoded)), "array encode capacity");
    // Valid output may overlap either the borrowed pixel storage or the
    // descriptor. A write into the latter must not corrupt the header.
    struct Overlapping { alignas(a::TextureArrayData) uint8_t prefix[16]; a::TextureArrayData descriptor; };
    Overlapping overlap{};
    overlap.descriptor = source;
    check(a::texture_array_encode_native(overlap.descriptor, &overlap, sizeof(overlap)) &&
              !memcmp(&overlap, encoded, sizeof(encoded)), "array overlapping descriptor export");
    uint8_t in_place[sizeof(encoded)]{};
    memcpy(in_place, bytes, sizeof(bytes));
    source.pixels = in_place;
    check(a::texture_array_encode_native(source, in_place, sizeof(in_place)) &&
              !memcmp(in_place, encoded, sizeof(encoded)), "array overlapping pixel export");
    auto h = request(server, array, encoded, sizeof(encoded));
    const auto *d = static_cast<const a::TextureArrayData *>(a::asset_get(server, h, array));
    check(d && d->width == 2 && d->height == 2 && d->layers == 2 && d->channels == 1 &&
          d->byte_count == sizeof(bytes) && !memcmp(d->pixels, bytes, sizeof(bytes)), "array roundtrip");
    encoded[12] = 255;
    check(d->pixels[0] == 0, "array pixels owned independently");
    check(a::asset_release(server, h) == a::ASSET_OK, "release array");
    reject(server, array, encoded, sizeof(encoded)-1);
    a::write_u32_le(encoded + 8, 0);
    reject(server, array, encoded, sizeof(encoded));
    a::write_u32_le(encoded + 8, UINT32_MAX);
    a::write_u32_le(encoded, UINT32_MAX);
    a::write_u32_le(encoded + 4, UINT32_MAX);
    reject(server, array, encoded, sizeof(encoded));
}
int main() {
    auto *server = a::asset_server_create({nullptr, 4, 4, 4, 1, 128, 4096, 4096, 256});
    uint32_t rgba_channels = 4, mask_channels = 1, invalid_channels = 3;
    a::AssetTypeId rgba{}, mask{}, invalid{}, array{};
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
    check(a::asset_register(server, {decode_array, nullptr, nullptr, &mask_channels}, &array) == a::ASSET_OK,
          "register array decoder");
    array_test(server, array);
    check(!a::asset_stats(server).payload_bytes, "all texture payload bytes released");
    a::asset_server_destroy(server);
    puts("CPU native texture: RGBA/mask, exact length, overflow, ownership");
}
