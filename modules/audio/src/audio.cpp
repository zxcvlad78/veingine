#include "veingine/audio/clip.hpp"
#include "veingine/audio/device.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/audio/voice.hpp"

#include <SDL3/SDL.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::audio {

struct AudioClip {
    float *samples;
    uint32_t frames, channels, rate, generation;
};
struct AudioVoice {
    uint32_t clip, generation, bus;
    double position, step;
    float volume, pan, left, right;
    AudioSpatial source;
    bool active, loop, spatial;
};
struct AudioMixer {
    uint64_t id;
    AudioConfig config;
    AudioClip *clips;
    AudioVoice *voices;
    float *scratch;
    float *bus_gains;
    float master_gain;
    AudioListener listener;
    size_t pcm_bytes;
    SDL_AudioStream *stream;
    AudioBackendStats stats;
    bool audio_initialized;
};

static constexpr size_t stereo_frame_bytes = 2 * sizeof(float);

static bool config_valid(const AudioConfig &c) {
    return c.sample_rate > 0 && c.sample_rate <= INT_MAX && c.max_clips > 0 && c.max_voices > 0 &&
           c.scratch_frames > 0 && c.scratch_frames <= INT_MAX / stereo_frame_bytes && c.max_pcm_bytes > 0 &&
           size_t(c.max_clips) <= SIZE_MAX / sizeof(AudioClip) &&
           size_t(c.max_voices) <= SIZE_MAX / sizeof(AudioVoice) && c.max_buses > 0 &&
           size_t(c.max_buses) <= SIZE_MAX / sizeof(float);
}

static bool lock(AudioMixer *m) { return !m->stream || SDL_LockAudioStream(m->stream); }
static void unlock(AudioMixer *m) {
    if (m->stream)
        SDL_UnlockAudioStream(m->stream);
}
static uint32_t next_generation(uint32_t generation) {
    ++generation;
    return generation; // Wrapped slots are permanently retired to prevent ABA.
}

static uint64_t next_mixer_id;
static uint64_t allocate_mixer_id() {
    uint64_t id = __atomic_load_n(&next_mixer_id, __ATOMIC_RELAXED);
    while (id != UINT64_MAX)
        if (__atomic_compare_exchange_n(&next_mixer_id, &id, id + 1, false, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED))
            return id + 1;
    return 0;
}
AudioMixer *audio_create(const AudioConfig &config) {
    if (!config_valid(config))
        return nullptr;
    auto *m = static_cast<AudioMixer *>(calloc(1, sizeof(AudioMixer)));
    if (!m)
        return nullptr;
    m->id = allocate_mixer_id();
    if (!m->id) {
        free(m);
        return nullptr;
    }
    m->config = config;
    m->clips = static_cast<AudioClip *>(calloc(config.max_clips, sizeof(AudioClip)));
    m->voices = static_cast<AudioVoice *>(calloc(config.max_voices, sizeof(AudioVoice)));
    m->scratch = static_cast<float *>(malloc(config.scratch_frames * stereo_frame_bytes));
    m->bus_gains = static_cast<float *>(malloc(config.max_buses * sizeof(float)));
    if (!m->clips || !m->voices || !m->scratch || !m->bus_gains) {
        audio_destroy(m);
        return nullptr;
    }
    m->master_gain = 1.0f;
    m->listener = {{0, 0, 0}, {1, 0, 0}};
    for (uint32_t i = 0; i < config.max_buses; ++i)
        m->bus_gains[i] = 1.0f;
    for (uint32_t i = 0; i < config.max_clips; ++i)
        m->clips[i].generation = 1;
    for (uint32_t i = 0; i < config.max_voices; ++i)
        m->voices[i].generation = 1;
    return m;
}

void audio_destroy(AudioMixer *m) {
    if (!m)
        return;
    audio_close_device(m);
    if (m->audio_initialized)
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (m->clips)
        for (uint32_t i = 0; i < m->config.max_clips; ++i)
            free(m->clips[i].samples);
    free(m->clips);
    free(m->voices);
    free(m->scratch);
    free(m->bus_gains);
    free(m);
}

static AudioClip *find_clip(AudioMixer *m, AudioClipId id) {
    if (id.owner != m->id || !id.generation || id.slot >= m->config.max_clips)
        return nullptr;
    AudioClip *c = m->clips + id.slot;
    return c->samples && c->generation == id.generation ? c : nullptr;
}
static AudioVoice *find_voice(AudioMixer *m, AudioVoiceId id) {
    if (id.owner != m->id || !id.generation || id.slot >= m->config.max_voices)
        return nullptr;
    AudioVoice *v = m->voices + id.slot;
    return v->active && v->generation == id.generation ? v : nullptr;
}
static void finish_voice(AudioVoice *v) {
    v->active = false;
    v->generation = next_generation(v->generation);
}

// Reserve only a slot/accounting budget, not storage or a lock. A single
// control thread owns clip publication; playback cannot change these fields.
static bool clip_capacity(AudioMixer *m, uint32_t frames, uint32_t channels, uint32_t rate, uint32_t *slot,
                          size_t *bytes) {
    if (!m || !frames || (channels != 1 && channels != 2) || !rate || rate > INT_MAX ||
        frames > SIZE_MAX / (channels * sizeof(float)))
        return false;
    *bytes = static_cast<size_t>(frames) * channels * sizeof(float);
    if (*bytes > m->config.max_pcm_bytes - m->pcm_bytes)
        return false;
    *slot = 0;
    while (*slot < m->config.max_clips && (m->clips[*slot].samples || !m->clips[*slot].generation))
        ++*slot;
    return *slot < m->config.max_clips;
}

static AudioClipId publish_clip(AudioMixer *m, uint32_t slot, float *samples, uint32_t frames,
                                uint32_t channels, uint32_t rate, size_t bytes) {
    if (!lock(m)) {
        free(samples);
        return {};
    }
    AudioClip *c = m->clips + slot;
    *c = {samples, frames, channels, rate, c->generation};
    m->pcm_bytes += bytes;
    const AudioClipId id{slot, c->generation, m->id};
    unlock(m);
    return id;
}

AudioClipId audio_load_pcm(AudioMixer *m, const float *samples, uint32_t frames, uint32_t channels,
                           uint32_t rate) {
    uint32_t slot;
    size_t bytes;
    if (!samples || !clip_capacity(m, frames, channels, rate, &slot, &bytes))
        return {};
    const size_t count = bytes / sizeof(float);
    for (size_t i = 0; i < count; ++i) {
        if (!isfinite(samples[i]) || fabsf(samples[i]) > 1.0f)
            return {};
    }
    auto *copy = static_cast<float *>(malloc(bytes));
    if (!copy)
        return {};
    memcpy(copy, samples, bytes);
    return publish_clip(m, slot, copy, frames, channels, rate, bytes);
}

// Read a bounded little-endian RIFF/WAVE PCM or IEEE float stream. Unlike a
// full-file decoder, this validates the decoded PCM size BEFORE allocation.
struct WaveFormat {
    uint16_t encoding, channels, bits, align;
    uint32_t rate;
    uint64_t data_offset;
    uint32_t data_bytes;
};
static uint16_t le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | static_cast<uint16_t>(p[1]) << 8);
}
static uint32_t le32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
static bool wave_format(const uint8_t *p, uint32_t length, WaveFormat *w) {
    constexpr uint16_t pcm = 1, ieee_float = 3, extensible = 0xfffe;
    w->encoding = le16(p);
    w->channels = le16(p + 2);
    w->rate = le32(p + 4);
    const uint32_t byte_rate = le32(p + 8);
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
        const uint32_t mask = le32(p + 20);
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
static bool parse_wave(SDL_IOStream *io, WaveFormat *w) {
    const Sint64 size = SDL_GetIOSize(io);
    uint8_t header[12];
    if (size < static_cast<Sint64>(sizeof(header)) ||
        SDL_ReadIO(io, header, sizeof(header)) != sizeof(header) || memcmp(header, "RIFF", 4) ||
        memcmp(header + 8, "WAVE", 4))
        return false;
    const uint64_t end = static_cast<uint64_t>(le32(header + 4)) + 8;
    if (end < sizeof(header) || end > static_cast<uint64_t>(size))
        return false;
    bool have_fmt = false, have_data = false;
    uint64_t offset = sizeof(header);
    while (offset < end) {
        if (end - offset < 8 ||
            SDL_SeekIO(io, static_cast<Sint64>(offset), SDL_IO_SEEK_SET) != static_cast<Sint64>(offset))
            return false;
        uint8_t chunk[8];
        if (SDL_ReadIO(io, chunk, sizeof(chunk)) != sizeof(chunk))
            return false;
        const uint32_t length = le32(chunk + 4);
        const uint64_t payload = offset + sizeof(chunk);
        const uint64_t next = payload + length + (length & 1u);
        if (next > end)
            return false;
        if (!memcmp(chunk, "fmt ", 4)) {
            uint8_t fmt[40]{};
            const size_t read = length < sizeof(fmt) ? length : sizeof(fmt);
            if (have_fmt || length < 16 || SDL_ReadIO(io, fmt, read) != read || !wave_format(fmt, length, w))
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
        const uint32_t bits = le32(p);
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
        return static_cast<int32_t>(le32(p)) / 2147483648.0f;
    }
    return NAN; // Unreachable after format validation.
}
static bool decode_wave(SDL_IOStream *io, const WaveFormat &w, float *out) {
    if (SDL_SeekIO(io, static_cast<Sint64>(w.data_offset), SDL_IO_SEEK_SET) !=
        static_cast<Sint64>(w.data_offset))
        return false;
    uint8_t buffer[4096]; // bounded scratch, not a decoded-file-sized allocation
    const uint32_t sample_bytes = w.bits / 8;
    const size_t capacity = sizeof(buffer) / sample_bytes;
    size_t remaining = w.data_bytes / sample_bytes;
    while (remaining) {
        const size_t count = remaining < capacity ? remaining : capacity;
        if (SDL_ReadIO(io, buffer, count * sample_bytes) != count * sample_bytes)
            return false;
        for (size_t i = 0; i < count; ++i) {
            const float value = wave_sample(buffer + i * sample_bytes, w);
            if (!isfinite(value) || fabsf(value) > 1.0f)
                return false;
            out[i] = value;
        }
        out += count;
        remaining -= count;
    }
    return true;
}
AudioClipId audio_load_wav(AudioMixer *m, const char *path) {
    if (!m || !path)
        return {};
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io)
        return {};
    WaveFormat w{};
    uint32_t slot;
    size_t bytes;
    if (!parse_wave(io, &w) || !clip_capacity(m, w.data_bytes / w.align, w.channels, w.rate, &slot, &bytes)) {
        SDL_CloseIO(io);
        return {};
    }
    auto *samples = static_cast<float *>(malloc(bytes));
    const bool decoded = samples && decode_wave(io, w, samples);
    SDL_CloseIO(io);
    if (!decoded) {
        free(samples);
        return {};
    }
    return publish_clip(m, slot, samples, w.data_bytes / w.align, w.channels, w.rate, bytes);
}

bool audio_unload(AudioMixer *m, AudioClipId id) {
    if (!m || !lock(m))
        return false;
    AudioClip *c = find_clip(m, id);
    if (!c) {
        unlock(m);
        return false;
    }
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice *v = m->voices + i;
        if (v->active && v->clip == id.slot)
            finish_voice(v);
    }
    float *samples = c->samples;
    m->pcm_bytes -= static_cast<size_t>(c->frames) * c->channels * sizeof(float);
    *c = {nullptr, 0, 0, 0, next_generation(c->generation)};
    unlock(m);
    free(samples);
    return true;
}

static bool valid_level(float gain) { return isfinite(gain) && gain >= 0.0f && gain <= 1.0f; }
static bool valid_gain(float volume, float pan) {
    return valid_level(volume) && isfinite(pan) && fabsf(pan) <= 1.0f;
}
static bool finite_vec(const AudioVec3 &v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
static bool valid_source(const AudioSpatial &s) {
    return finite_vec(s.position) && isfinite(s.reference_distance) && isfinite(s.max_distance) &&
           s.reference_distance > 0.0f && s.max_distance > s.reference_distance;
}
static void update_gain(AudioMixer *m, AudioVoice *v) {
    float volume = v->volume;
    float pan = v->pan;
    if (v->spatial) {
        // Compute in double to cover every finite float coordinate, including
        // differences whose magnitude would overflow float arithmetic.
        const AudioVec3 &p = v->source.position;
        const AudioVec3 &l = m->listener.position;
        const double x = static_cast<double>(p.x) - l.x;
        const double y = static_cast<double>(p.y) - l.y;
        const double z = static_cast<double>(p.z) - l.z;
        const double d = sqrt(x * x + y * y + z * z);
        const double ref = v->source.reference_distance;
        const double max = v->source.max_distance;
        if (d >= max)
            volume = 0;
        else if (d > ref)
            volume *= static_cast<float>((ref / d - ref / max) / (1.0 - ref / max));
        if (d > 0.0) {
            const AudioVec3 &r = m->listener.right;
            const float projection = static_cast<float>((x * r.x + y * r.y + z * r.z) / d);
            pan = fminf(1.0f, fmaxf(-1.0f, pan + projection));
        }
    }
    v->left = volume * (pan > 0.0f ? 1.0f - pan : 1.0f);
    v->right = volume * (pan < 0.0f ? 1.0f + pan : 1.0f);
}
static AudioVoiceId play_voice(AudioMixer *m, AudioClipId id, const AudioPlay &play, uint32_t bus,
                               const AudioSpatial *source) {
    if (!m || bus >= m->config.max_buses || !valid_gain(play.volume, play.pan) ||
        (source && !valid_source(*source)) || !lock(m))
        return {};
    const AudioClip *c = find_clip(m, id);
    if (!c) {
        unlock(m);
        return {};
    }
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice *v = m->voices + i;
        if (v->active || !v->generation)
            continue;
        const uint32_t generation = v->generation;
        *v = {};
        v->clip = id.slot;
        v->generation = generation;
        v->bus = bus;
        v->step = static_cast<double>(c->rate) / m->config.sample_rate;
        v->volume = play.volume;
        v->pan = play.pan;
        v->active = true;
        v->loop = play.loop;
        if (source) {
            v->source = *source;
            v->spatial = true;
        }
        update_gain(m, v);
        AudioVoiceId result{i, v->generation, m->id};
        unlock(m);
        return result;
    }
    unlock(m);
    return {};
}
AudioVoiceId audio_play(AudioMixer *m, AudioClipId id, const AudioPlay &play) {
    return play_voice(m, id, play, 0, nullptr);
}
AudioVoiceId audio_play_on_bus(AudioMixer *m, AudioClipId id, const AudioPlay &play, uint32_t bus) {
    return play_voice(m, id, play, bus, nullptr);
}
AudioVoiceId audio_play_spatial(AudioMixer *m, AudioClipId id, const AudioPlay &play, uint32_t bus,
                                const AudioSpatial &source) {
    return play_voice(m, id, play, bus, &source);
}
bool audio_set_master_gain(AudioMixer *m, float gain) {
    if (!m || !valid_level(gain) || !lock(m))
        return false;
    m->master_gain = gain;
    unlock(m);
    return true;
}
bool audio_set_bus_gain(AudioMixer *m, uint32_t bus, float gain) {
    if (!m || bus >= m->config.max_buses || !valid_level(gain) || !lock(m))
        return false;
    m->bus_gains[bus] = gain;
    unlock(m);
    return true;
}
bool audio_set_voice_bus(AudioMixer *m, AudioVoiceId id, uint32_t bus) {
    if (!m || bus >= m->config.max_buses || !lock(m))
        return false;
    AudioVoice *v = find_voice(m, id);
    if (v)
        v->bus = bus;
    unlock(m);
    return v != nullptr;
}
bool audio_set_listener(AudioMixer *m, const AudioListener &listener) {
    if (!m || !finite_vec(listener.position) || !finite_vec(listener.right))
        return false;
    const AudioVec3 &right = listener.right;
    const double x = right.x, y = right.y, z = right.z;
    const double length = sqrt(x * x + y * y + z * z);
    if (length == 0.0 || !lock(m))
        return false;
    m->listener = {
        listener.position,
        {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)}};
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice *v = m->voices + i;
        if (v->active && v->spatial)
            update_gain(m, v);
    }
    unlock(m);
    return true;
}
bool audio_set_voice_spatial(AudioMixer *m, AudioVoiceId id, const AudioSpatial &source) {
    if (!m || !valid_source(source) || !lock(m))
        return false;
    AudioVoice *v = find_voice(m, id);
    if (v) {
        v->source = source;
        v->spatial = true;
        update_gain(m, v);
    }
    unlock(m);
    return v != nullptr;
}
bool audio_update_voice(AudioMixer *m, AudioVoiceId id, float volume, float pan, uint32_t bus,
                        const AudioSpatial *source) {
    if (!m || !valid_gain(volume, pan) || bus >= m->config.max_buses || (source && !valid_source(*source)) ||
        !lock(m))
        return false;
    auto *v = find_voice(m, id);
    if (v) {
        // Spatial coefficients depend only on listener/source and gain controls,
        // not routing. A stationary source need not redo sqrt/divide per ECS tick.
        const bool changed = v->volume != volume || v->pan != pan || v->spatial != (source != nullptr) ||
                             (source && (v->source.position.x != source->position.x ||
                                         v->source.position.y != source->position.y ||
                                         v->source.position.z != source->position.z ||
                                         v->source.reference_distance != source->reference_distance ||
                                         v->source.max_distance != source->max_distance));
        v->bus = bus;
        if (changed) {
            v->volume = volume;
            v->pan = pan;
            v->spatial = source != nullptr;
            if (source)
                v->source = *source;
            update_gain(m, v);
        }
    }
    unlock(m);
    return v != nullptr;
}
bool audio_clear_voice_spatial(AudioMixer *m, AudioVoiceId id) {
    if (!m || !lock(m))
        return false;
    AudioVoice *v = find_voice(m, id);
    if (v) {
        v->spatial = false;
        update_gain(m, v);
    }
    unlock(m);
    return v != nullptr;
}
bool audio_stop(AudioMixer *m, AudioVoiceId id) {
    if (!m || !lock(m))
        return false;
    AudioVoice *v = find_voice(m, id);
    if (v)
        finish_voice(v);
    unlock(m);
    return v != nullptr;
}
bool audio_set_voice(AudioMixer *m, AudioVoiceId id, float volume, float pan) {
    if (!m || !valid_gain(volume, pan) || !lock(m))
        return false;
    AudioVoice *v = find_voice(m, id);
    if (v) {
        v->volume = volume;
        v->pan = pan;
        update_gain(m, v);
    }
    unlock(m);
    return v != nullptr;
}
bool audio_is_playing(AudioMixer *m, AudioVoiceId id) {
    if (!m || !lock(m))
        return false;
    const bool playing = find_voice(m, id) != nullptr;
    unlock(m);
    return playing;
}

static void mix(AudioMixer *m, float *stereo, size_t frames) {
    memset(stereo, 0, frames * stereo_frame_bytes);
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice *v = m->voices + i;
        if (!v->active)
            continue;
        const AudioClip *c = m->clips + v->clip;
        double position = v->position;
        const float gain = m->bus_gains[v->bus] * m->master_gain;
        const float left_gain = v->left * gain;
        const float right_gain = v->right * gain;
        const uint32_t right_channel = c->channels - 1;
        const bool point_stereo = v->spatial && c->channels == 2;
        for (size_t j = 0; j < frames; ++j) {
            const uint32_t a = static_cast<uint32_t>(position);
            const uint32_t b = a + 1 < c->frames ? a + 1 : (v->loop ? 0 : a);
            const float fraction = static_cast<float>(position - a);
            const float *x = c->samples + static_cast<size_t>(a) * c->channels;
            const float *y = c->samples + static_cast<size_t>(b) * c->channels;
            float left = x[0] + (y[0] - x[0]) * fraction;
            float right = x[right_channel] + (y[right_channel] - x[right_channel]) * fraction;
            if (point_stereo)
                left = right = (left + right) * 0.5f;
            stereo[2 * j] += left * left_gain;
            stereo[2 * j + 1] += right * right_gain;
            position += v->step;
            if (position >= c->frames) {
                if (!v->loop) {
                    finish_voice(v);
                    break;
                }
                position = fmod(position, c->frames);
            }
        }
        v->position = position;
    }
    for (size_t i = 0; i < frames * 2; ++i) {
        stereo[i] = fminf(1.0f, fmaxf(-1.0f, stereo[i]));
    }
}

bool audio_mix(AudioMixer *m, float *stereo, size_t frames) {
    if (!m || m->stream || frames > SIZE_MAX / stereo_frame_bytes || (!stereo && frames))
        return false;
    if (frames)
        mix(m, stereo, frames);
    return true;
}

static void SDLCALL device_callback(void *userdata, SDL_AudioStream *stream, int additional, int) {
    auto *m = static_cast<AudioMixer *>(userdata);
    ++m->stats.callbacks;
    if (additional <= 0)
        return;
    size_t frames = (static_cast<size_t>(additional) + stereo_frame_bytes - 1) / stereo_frame_bytes;
    while (frames) {
        const size_t count = frames < m->config.scratch_frames ? frames : m->config.scratch_frames;
        mix(m, m->scratch, count);
        if (!SDL_PutAudioStreamData(stream, m->scratch, static_cast<int>(count * stereo_frame_bytes))) {
            ++m->stats.submit_failures;
            break;
        }
        m->stats.frames_submitted += count;
        frames -= count;
    }
}

static bool init_audio(AudioMixer *m) {
    if (!m)
        return false;
    if (m->audio_initialized)
        return true;
    m->audio_initialized = SDL_InitSubSystem(SDL_INIT_AUDIO);
    return m->audio_initialized;
}
bool audio_list_devices(AudioMixer *m, uint32_t *ids, size_t capacity, size_t *count) {
    if (!count || (!ids && capacity) || !init_audio(m))
        return false;
    int n = 0;
    SDL_AudioDeviceID *devices = SDL_GetAudioPlaybackDevices(&n);
    if (!devices)
        return false;
    *count = static_cast<size_t>(n);
    const size_t size = capacity < *count ? capacity : *count;
    for (size_t i = 0; i < size; ++i)
        ids[i] = devices[i];
    SDL_free(devices);
    return true;
}
bool audio_device_name(AudioMixer *m, uint32_t id, char *name, size_t capacity, size_t *required) {
    if (!required || (!name && capacity) || !init_audio(m))
        return false;
    if (id && !SDL_IsAudioDevicePlayback(id))
        return false;
    const char *text = SDL_GetAudioDeviceName(id ? id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    if (!text)
        return false;
    *required = strlen(text) + 1;
    if (!name)
        return true;
    if (capacity < *required)
        return false;
    memcpy(name, text, *required);
    return true;
}
bool audio_open_device(AudioMixer *m) { return audio_open_device(m, 0); }
bool audio_open_device(AudioMixer *m, uint32_t id) {
    if (!m || m->stream || !init_audio(m) || (id && !SDL_IsAudioDevicePlayback(id)))
        return false;
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, static_cast<int>(m->config.sample_rate)};
    m->stats = {};
    m->stream =
        SDL_OpenAudioDeviceStream(id ? id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, device_callback, m);
    if (!m->stream)
        return false;
    if (!SDL_ResumeAudioStreamDevice(m->stream)) {
        audio_close_device(m);
        return false;
    }
    return true;
}
void audio_close_device(AudioMixer *m) {
    if (!m || !m->stream)
        return;
    SDL_DestroyAudioStream(m->stream); // joins callback before returning
    m->stream = nullptr;
}
bool audio_backend_stats(AudioMixer *m, AudioBackendStats *stats) {
    if (!m || !stats || !lock(m))
        return false;
    *stats = m->stats;
    unlock(m);
    return true;
}

} // namespace veingine::audio
