#include "../src/internal.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/assets/server.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace a = veingine::assets;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "PCM assets: %s\n", label);
        exit(1);
    }
}
#if defined(__linux__)
static bool track_allocations;
static size_t allocation_calls;
extern "C" void *__real_malloc(size_t);
extern "C" void *__wrap_malloc(size_t size) {
    if (track_allocations)
        ++allocation_calls;
    return __real_malloc(size);
}
#endif
static a::AssetError native_loader(const a::AssetInput &in, a::AssetArena *arena, void *, void **out) {
    a::PcmData *data{};
    const auto result = a::pcm_decode_native(in, arena, &data);
    if (result.status == a::ASSET_OK)
        *out = data;
    return result;
}
static a::AssetError wave_loader(const a::AssetInput &in, a::AssetArena *arena, void *, void **out) {
    a::PcmData *data{};
    const auto result = a::pcm_decode_wav(in, arena, &data);
    if (result.status == a::ASSET_OK)
        *out = data;
    return result;
}
static a::AssetInfo await(a::AssetServer *server, a::AssetHandle h) {
    for (unsigned i = 0; i < 2000; ++i) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, h, &info) == a::ASSET_OK, "asset info");
        if (!info.pending)
            return info;
        usleep(1000);
    }
    check(false, "asset wait timeout");
    return {};
}
static constexpr uint8_t wave[]{'R', 'I', 'F', 'F',  40, 0, 0,    0, 'W', 'A', 'V', 'E',  'f',
                                'm', 't', ' ', 16,   0,  0, 0,    1, 0,   1,   0,   0x80, 0xbb,
                                0,   0,   0,   0x77, 1,  0, 2,    0, 16,  0,   'd', 'a',  't',
                                'a', 4,   0,   0,    0,  0, 0x80, 0, 0x40}; // -1, 0.5 at 48 kHz
int main() {
    float samples[]{-1, .5f};
    uint8_t native[20]{};
    check(a::pcm_asset_size(2, 1) == sizeof(native) &&
              a::pcm_asset_encode(native, sizeof(native), samples, 2, 1, 48000),
          "encode PCM");
    float overlap[8]{-1, .5f};
    check(!a::pcm_asset_encode(overlap, sizeof(overlap), overlap, 2, 1, 48000) && overlap[0] == -1 &&
              overlap[1] == .5f,
          "overlapping output/input unchanged");
    a::AssetArena detached{};
    a::PcmData marker{}, *output = &marker;
    check(a::pcm_decode_native({native, sizeof(native), "n", 0}, &detached, &output).status ==
                  a::ASSET_INVALID &&
              output == &marker &&
              a::pcm_decode_wav({wave, sizeof(wave), "w", 0}, &detached, &output).status ==
                  a::ASSET_INVALID &&
              output == &marker,
          "detached arena rejects both formats");
    auto *server = a::asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    a::AssetTypeId nt{}, wt{};
    check(server &&
              a::asset_register(server, {native_loader, nullptr, nullptr, nullptr}, &nt) == a::ASSET_OK &&
              a::asset_register(server, {wave_loader, nullptr, nullptr, nullptr}, &wt) == a::ASSET_OK,
          "registry");
    a::AssetHandle n{}, w{};
    check(a::asset_request_memory(server, nt, "pcm", 0, native, sizeof(native), &n) == a::ASSET_OK &&
              a::asset_request_memory(server, wt, "wav", 0, wave, sizeof(wave), &w) == a::ASSET_OK,
          "request");
    check(await(server, n).state == a::ASSET_READY && await(server, w).state == a::ASSET_READY,
          "both CPU payloads ready");
    const a::AssetHandle handles[]{n, w};
    const a::AssetTypeId types[]{nt, wt};
    for (unsigned i = 0; i < 2; ++i) {
        const auto *pcm = static_cast<const a::PcmData *>(a::asset_get(server, handles[i], types[i]));
        check(pcm && pcm->rate == 48000 && pcm->frames == 2 && pcm->channels == 1 && pcm->samples[0] == -1 &&
                  pcm->samples[1] == .5f,
              "decoded PCM");
    }
    check(a::asset_release(server, n) == a::ASSET_OK && a::asset_release(server, w) == a::ASSET_OK,
          "release");
    uint8_t invalid[sizeof(wave)];
    memcpy(invalid, wave, sizeof(wave));
    a::write_u32_le(invalid + 40, UINT32_MAX);
    check(a::asset_request_memory(server, wt, "bad-wav", 0, invalid, sizeof(invalid), &w) == a::ASSET_OK &&
              await(server, w).error.status == a::ASSET_DECODE && a::asset_release(server, w) == a::ASSET_OK,
          "malformed extent rejected");
    check(a::asset_stats(server).payload_bytes == 0, "CPU payload reclaimed");
    a::asset_server_destroy(server);
    char path[] = "/tmp/veingine-pcm-assets-XXXXXX";
    const int fd = mkstemp(path);
    check(fd >= 0 && write(fd, wave, sizeof(wave)) == sizeof(wave) && close(fd) == 0, "write direct WAV");
    a::PcmData owned{};
#if defined(__linux__)
    allocation_calls = 0;
    track_allocations = true;
#endif
    const auto limited = a::pcm_read_wav_file(path, 4, &owned);
#if defined(__linux__)
    track_allocations = false;
    check(allocation_calls == 0, "decoded budget checked before malloc");
#endif
    check(limited.status == a::ASSET_LIMIT && !owned.samples, "file exceeding budget rejected");
    check(a::pcm_read_wav_file(path, 8, &owned).status == a::ASSET_OK && owned.samples[0] == -1 &&
              owned.samples[1] == .5f,
          "read owned PCM");
    a::pcm_free_file(&owned);
    check(!owned.samples && unlink(path) == 0, "owned PCM release");
    puts("CPU PCM native/WAV decode, owned data and bounded file load passed");
}
