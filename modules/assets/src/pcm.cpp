#include "veingine/assets/pcm.hpp"
#include "veingine/assets/file.hpp"
#include "internal.hpp"
#include "veingine/assets/binary.hpp"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::assets {
size_t pcm_asset_size(uint32_t frames, uint32_t channels) {
    if (!frames || (channels != 1 && channels != 2) ||
        size_t(frames) > (size_t(PTRDIFF_MAX) - 12) / (size_t(channels) * 4))
        return 0;
    return 12 + size_t(frames) * channels * 4;
}
bool pcm_asset_encode(void *output, size_t capacity, const float *samples, uint32_t frames, uint32_t channels,
                      uint32_t rate) {
    size_t bytes = pcm_asset_size(frames, channels);
    if (!bytes || capacity < bytes || !output || !samples || !rate || rate > INT_MAX ||
        detail::ranges_overlap(output, bytes, samples, bytes - 12))
        return false;
    const size_t count = size_t(frames) * channels;
    for (size_t i = 0; i < count; ++i)
        if (!isfinite(samples[i]) || samples[i] < -1 || samples[i] > 1)
            return false;
    auto *p = static_cast<uint8_t *>(output);
    write_u32_le(p, rate);
    write_u32_le(p + 4, channels);
    write_u32_le(p + 8, frames);
    p += 12;
    for (size_t i = 0; i < count; ++i) {
        write_f32_le(p, samples[i]);
        p += 4;
    }
    return true;
}
static PcmData *allocate_pcm(AssetArena *arena, uint32_t frames, uint32_t channels, uint32_t rate) {
    const size_t native_bytes = pcm_asset_size(frames, channels);
    if (!native_bytes || !rate || rate > INT_MAX || native_bytes - 12 > SIZE_MAX - sizeof(PcmData))
        return nullptr;
    auto *data =
        static_cast<PcmData *>(asset_allocate(arena, sizeof(PcmData) + native_bytes - 12, alignof(PcmData)));
    if (data)
        *data = {frames, channels, rate, reinterpret_cast<float *>(data + 1)};
    return data;
}
AssetError pcm_decode_native(const AssetInput &in, AssetArena *arena, PcmData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if (!in.bytes || in.size < 12)
        return {ASSET_DECODE, 0};
    const uint32_t rate = read_u32_le(in.bytes), channels = read_u32_le(in.bytes + 4),
                   frames = read_u32_le(in.bytes + 8);
    if (!rate || rate > INT_MAX || pcm_asset_size(frames, channels) != in.size ||
        in.size - 12 > SIZE_MAX - sizeof(PcmData))
        return {ASSET_DECODE, 0};
    auto *data = allocate_pcm(arena, frames, channels, rate);
    if (!data)
        return {asset_allocation_status(arena), 0};
    auto *samples = const_cast<float *>(data->samples);
    const uint8_t *p = in.bytes + 12;
    for (size_t i = 0; i < size_t(frames) * channels; ++i) {
        const float v = read_f32_le(p);
        p += 4;
        if (!isfinite(v) || v < -1 || v > 1)
            return {ASSET_DECODE, 0};
        samples[i] = v;
    }
    *out = data;
    return {ASSET_OK, 0};
}

namespace {
struct WaveFormat {
    uint16_t encoding, channels, bits, align;
    uint32_t rate;
    uint64_t data_offset;
    uint32_t data_bytes;
};
static uint16_t le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | static_cast<uint16_t>(p[1]) << 8);
}
static bool wave_format(const uint8_t *p, uint32_t length, WaveFormat *w) {
    constexpr uint16_t pcm = 1, ieee_float = 3, extensible = 0xfffe;
    w->encoding = le16(p);
    w->channels = le16(p + 2);
    w->rate = read_u32_le(p + 4);
    const uint32_t byte_rate = read_u32_le(p + 8);
    w->align = le16(p + 12);
    w->bits = le16(p + 14);
    if (w->encoding == extensible) {
        // KSDATAFORMAT_SUBTYPE_PCM / IEEE_FLOAT share GUID suffix.
        constexpr uint8_t guid_suffix[]{0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
        if (length < 40 || le16(p + 16) < 22 || static_cast<uint32_t>(le16(p + 16)) + 18 > length ||
            !le16(p + 18) || le16(p + 18) > w->bits || memcmp(p + 26, guid_suffix, sizeof(guid_suffix)))
            return false;
        // A nonzero WAVE channel mask defines actual speaker placement.
        // This mixer supports only a centered mono signal or FL/FR stereo.
        constexpr uint32_t front_left = 1u << 0, front_right = 1u << 1, front_center = 1u << 2;
        const uint32_t mask = read_u32_le(p + 20);
        if (mask && !((w->channels == 1 && mask == front_center) ||
                      (w->channels == 2 && mask == (front_left | front_right))))
            return false;
        w->encoding = le16(p + 24);
        if (w->encoding == ieee_float && le16(p + 18) != w->bits)
            return false;
    }
    if ((w->channels != 1 && w->channels != 2) || !w->rate || w->rate > INT_MAX)
        return false;
    const bool integer =
        w->encoding == pcm && (w->bits == 8 || w->bits == 16 || w->bits == 24 || w->bits == 32);
    if (!integer && !(w->encoding == ieee_float && w->bits == 32))
        return false;
    return w->align == w->channels * (w->bits / 8) && static_cast<uint64_t>(w->rate) * w->align == byte_rate;
}
// A small read-at source keeps one parser for borrowed memory and streaming
// files. No whole-file allocation is needed in the direct file path.
struct WaveInput {
    const uint8_t *bytes;
    uint64_t size;
    int fd;
};
static bool read_at(const WaveInput &in, uint64_t offset, void *out, size_t bytes) {
    if (offset > in.size || bytes > in.size - offset)
        return false;
    if (in.bytes) {
        memcpy(out, in.bytes + static_cast<size_t>(offset), bytes);
        return true;
    }
    auto *p = static_cast<uint8_t *>(out);
    while (bytes) {
        const off_t position = static_cast<off_t>(offset);
        if (position < 0 || static_cast<uint64_t>(position) != offset)
            return false;
        const ssize_t n = pread(in.fd, p, bytes, position);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        const size_t count = static_cast<size_t>(n);
        p += count;
        offset += count;
        bytes -= count;
    }
    return true;
}
static bool parse_wave(const WaveInput &in, WaveFormat *w) {
    uint8_t header[12];
    if (!read_at(in, 0, header, sizeof(header)) || memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4))
        return false;
    const uint64_t end = uint64_t(read_u32_le(header + 4)) + 8;
    if (end < sizeof(header) || end > in.size)
        return false;
    bool have_fmt = false, have_data = false;
    uint64_t offset = sizeof(header);
    while (offset < end) {
        uint8_t chunk[8];
        if (end - offset < sizeof(chunk) || !read_at(in, offset, chunk, sizeof(chunk)))
            return false;
        const uint32_t length = read_u32_le(chunk + 4);
        const uint64_t payload = offset + sizeof(chunk), next = payload + length + (length & 1u);
        if (next > end)
            return false;
        if (!memcmp(chunk, "fmt ", 4)) {
            uint8_t fmt[40]{};
            const size_t read = length < sizeof(fmt) ? length : sizeof(fmt);
            if (have_fmt || length < 16 || !read_at(in, payload, fmt, read) || !wave_format(fmt, length, w))
                return false;
            have_fmt = true;
        } else if (!memcmp(chunk, "data", 4)) {
            if (have_data)
                return false;
            w->data_offset = payload;
            w->data_bytes = length;
            have_data = true;
        }
        offset = next;
    }
    return have_fmt && have_data && w->data_bytes && w->data_bytes % w->align == 0;
}
static float wave_sample(const uint8_t *p, const WaveFormat &w) {
    if (w.encoding == 3) { // IEEE float32 RIFF
        static_assert(sizeof(float) == sizeof(uint32_t));
        const uint32_t bits = read_u32_le(p);
        float value;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
    switch (w.bits) {
    case 8:
        return (static_cast<int>(p[0]) - 128) / 128.0f;
    case 16:
        return static_cast<int16_t>(le16(p)) / 32768.0f;
    case 24: {
        const uint32_t bits = static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
                              static_cast<uint32_t>(p[2]) << 16;
        return static_cast<int32_t>(bits << 8) / 2147483648.0f;
    }
    case 32:
        return static_cast<int32_t>(read_u32_le(p)) / 2147483648.0f;
    }
    return NAN; // Unreachable after format validation.
}
static bool decode_wave(const WaveInput &in, const WaveFormat &w, float *out) {
    uint8_t buffer[4096];
    const uint32_t sample_bytes = w.bits / 8;
    const size_t capacity = sizeof(buffer) / sample_bytes;
    size_t remaining = w.data_bytes / sample_bytes;
    uint64_t offset = w.data_offset;
    while (remaining) {
        const size_t count = remaining < capacity ? remaining : capacity;
        const uint8_t *source = nullptr;
        if (in.bytes)
            source = in.bytes + static_cast<size_t>(offset);
        else {
            if (!read_at(in, offset, buffer, count * sample_bytes))
                return false;
            source = buffer;
        }
        for (size_t i = 0; i < count; ++i) {
            const float value = wave_sample(source + i * sample_bytes, w);
            if (!isfinite(value) || fabsf(value) > 1)
                return false;
            out[i] = value;
        }
        out += count;
        offset += count * sample_bytes;
        remaining -= count;
    }
    return true;
}
} // namespace
AssetError pcm_decode_wav(const AssetInput &in, AssetArena *arena, PcmData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if (!in.bytes)
        return {ASSET_DECODE, 0};
    const WaveInput input{in.bytes, in.size, -1};
    WaveFormat w{};
    if (!parse_wave(input, &w))
        return {ASSET_DECODE, 0};
    const size_t encoded = pcm_asset_size(w.data_bytes / w.align, w.channels);
    if (!encoded || encoded - 12 > SIZE_MAX - sizeof(PcmData))
        return {ASSET_LIMIT, 0};
    auto *data = allocate_pcm(arena, w.data_bytes / w.align, w.channels, w.rate);
    if (!data)
        return {asset_allocation_status(arena), 0};
    if (!decode_wave(input, w, const_cast<float *>(data->samples)))
        return {ASSET_DECODE, 0};
    *out = data;
    return {ASSET_OK, 0};
}
AssetError pcm_read_wav_file(const char *path, size_t max_pcm_bytes, PcmData *out) {
    if (!path || !*path || !out || out->samples)
        return {ASSET_INVALID, 0};
    const int fd = veingine::assets::open_regular_readonly(path);
    if (fd < 0)
        return {ASSET_IO, errno};
    struct stat status{};
    if (fstat(fd, &status) != 0) {
        const int e = errno;
        close(fd);
        return {ASSET_IO, e};
    }
    if (!S_ISREG(status.st_mode) || status.st_size < 0) {
        close(fd);
        return {ASSET_IO, EINVAL};
    }
    const WaveInput in{nullptr, static_cast<uint64_t>(status.st_size), fd};
    WaveFormat w{};
    if (!parse_wave(in, &w)) {
        close(fd);
        return {ASSET_DECODE, 0};
    }
    const uint32_t frames = w.data_bytes / w.align;
    const size_t encoded = pcm_asset_size(frames, w.channels);
    if (!encoded || encoded - 12 > max_pcm_bytes) {
        close(fd);
        return {ASSET_LIMIT, 0};
    }
    auto *samples = static_cast<float *>(malloc(encoded - 12));
    if (!samples) {
        close(fd);
        return {ASSET_MEMORY, 0};
    }
    const bool decoded = decode_wave(in, w, samples);
    struct stat after{};
    const int restat = fstat(fd, &after);
    const int stat_error = restat ? errno : 0;
    close(fd);
    // Reject detectable concurrent truncation/rewrite; the descriptor keeps
    // path replacement from swapping the source mid-read.
    if (restat || status.st_size != after.st_size || status.st_mtim.tv_sec != after.st_mtim.tv_sec ||
        status.st_mtim.tv_nsec != after.st_mtim.tv_nsec || status.st_ctim.tv_sec != after.st_ctim.tv_sec ||
        status.st_ctim.tv_nsec != after.st_ctim.tv_nsec) {
        free(samples);
        return {ASSET_IO, stat_error ? stat_error : EAGAIN};
    }
    if (!decoded) {
        free(samples);
        return {ASSET_DECODE, 0};
    }
    *out = {frames, w.channels, w.rate, samples};
    return {ASSET_OK, 0};
}
void pcm_free_file(PcmData *data) {
    if (data) {
        free(const_cast<float *>(data->samples));
        *data = {};
    }
}
namespace {
const char pcm_source_tag{};
template<AssetError (*Decode)(const AssetInput &,AssetArena *,PcmData **)>
AssetError decode_pcm_source(const AssetInput &input,AssetArena *arena,void *,void **out){
    if(!out)return {ASSET_INVALID,0};
    PcmData *data{};const auto status=Decode(input,arena,&data);
    if(status.status==ASSET_OK)*out=data;
    return status;
}
}
const void *pcm_source_type_tag(){return &pcm_source_tag;}
AssetLoader pcm_source_loader(PcmEncoding encoding){
    switch(encoding){
    case PcmEncoding::native:return {decode_pcm_source<pcm_decode_native>,nullptr,nullptr,nullptr,pcm_source_type_tag()};
    case PcmEncoding::wav:return {decode_pcm_source<pcm_decode_wav>,nullptr,nullptr,nullptr,pcm_source_type_tag()};
    }
    return {};
}
} // namespace veingine::assets
