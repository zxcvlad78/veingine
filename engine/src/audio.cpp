#include "veingine/audio.hpp"

#include <SDL3/SDL.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine {

struct AudioClip {
    float* samples;
    uint32_t frames, channels, rate, generation;
};
struct AudioVoice {
    uint32_t clip, generation;
    double position, step;
    float left, right;
    bool active, loop;
};
struct AudioMixer {
    AudioConfig config;
    AudioClip* clips;
    AudioVoice* voices;
    float* scratch;
    size_t pcm_bytes;
    SDL_AudioStream* stream;
    AudioBackendStats stats;
};

static constexpr size_t stereo_frame_bytes = 2 * sizeof(float);

static bool config_valid(const AudioConfig& c) {
    return c.sample_rate > 0 && c.sample_rate <= INT_MAX &&
           c.max_clips > 0 && c.max_voices > 0 && c.scratch_frames > 0 &&
           c.scratch_frames <= INT_MAX / stereo_frame_bytes && c.max_pcm_bytes > 0 &&
           c.max_clips <= SIZE_MAX / sizeof(AudioClip) &&
           c.max_voices <= SIZE_MAX / sizeof(AudioVoice);
}

static bool lock(AudioMixer* m) {
    return !m->stream || SDL_LockAudioStream(m->stream);
}
static void unlock(AudioMixer* m) {
    if (m->stream) SDL_UnlockAudioStream(m->stream);
}
static uint32_t next_generation(uint32_t generation) {
    ++generation;
    return generation; // Wrapped slots are permanently retired to prevent ABA.
}

AudioMixer* audio_create(const AudioConfig& config) {
    if (!config_valid(config)) return nullptr;
    auto* m = static_cast<AudioMixer*>(calloc(1, sizeof(AudioMixer)));
    if (!m) return nullptr;
    m->config = config;
    m->clips = static_cast<AudioClip*>(calloc(config.max_clips, sizeof(AudioClip)));
    m->voices = static_cast<AudioVoice*>(calloc(config.max_voices, sizeof(AudioVoice)));
    m->scratch = static_cast<float*>(malloc(config.scratch_frames * stereo_frame_bytes));
    if (!m->clips || !m->voices || !m->scratch) {
        audio_destroy(m);
        return nullptr;
    }
    for (uint32_t i = 0; i < config.max_clips; ++i) m->clips[i].generation = 1;
    for (uint32_t i = 0; i < config.max_voices; ++i) m->voices[i].generation = 1;
    return m;
}

void audio_destroy(AudioMixer* m) {
    if (!m) return;
    audio_close_device(m);
    if (m->clips) for (uint32_t i = 0; i < m->config.max_clips; ++i) free(m->clips[i].samples);
    free(m->clips);
    free(m->voices);
    free(m->scratch);
    free(m);
}

static AudioClip* find_clip(AudioMixer* m, AudioClipId id) {
    if (!id.generation || id.slot >= m->config.max_clips) return nullptr;
    AudioClip* c = m->clips + id.slot;
    return c->samples && c->generation == id.generation ? c : nullptr;
}
static AudioVoice* find_voice(AudioMixer* m, AudioVoiceId id) {
    if (!id.generation || id.slot >= m->config.max_voices) return nullptr;
    AudioVoice* v = m->voices + id.slot;
    return v->active && v->generation == id.generation ? v : nullptr;
}
static void finish_voice(AudioVoice* v) {
    v->active = false;
    v->generation = next_generation(v->generation);
}

AudioClipId audio_load_pcm(AudioMixer* m, const float* samples,
                           uint32_t frames, uint32_t channels, uint32_t rate) {
    if (!m || !samples || !frames || (channels != 1 && channels != 2) || !rate ||
        rate > INT_MAX || frames > SIZE_MAX / (channels * sizeof(float))) return {};
    const size_t count = static_cast<size_t>(frames) * channels;
    const size_t bytes = count * sizeof(float);
    // Only the owning control thread changes clip storage and accounting.
    if (bytes > m->config.max_pcm_bytes - m->pcm_bytes) return {};
    uint32_t slot = 0;
    while (slot < m->config.max_clips && (m->clips[slot].samples || !m->clips[slot].generation)) ++slot;
    if (slot == m->config.max_clips) return {};
    for (size_t i = 0; i < count; ++i) {
        if (!isfinite(samples[i]) || fabsf(samples[i]) > 1.0f) return {};
    }
    auto* copy = static_cast<float*>(malloc(bytes));
    if (!copy) return {};
    memcpy(copy, samples, bytes);
    if (!lock(m)) { free(copy); return {}; }
    AudioClip* c = m->clips + slot;
    *c = {copy, frames, channels, rate, c->generation};
    m->pcm_bytes += bytes;
    AudioClipId id{slot, c->generation};
    unlock(m);
    return id;
}

AudioClipId audio_load_wav(AudioMixer* m, const char* path) {
    if (!m || !path) return {};
    SDL_AudioSpec src{};
    Uint8* input = nullptr;
    Uint32 length = 0;
    if (!SDL_LoadWAV(path, &src, &input, &length)) return {};
    AudioClipId id{};
    // Keep source rate; the mixer performs the same resampling for PCM and WAV.
    if (length <= INT_MAX && src.freq > 0 && (src.channels == 1 || src.channels == 2)) {
        SDL_AudioSpec dst{SDL_AUDIO_F32, src.channels, src.freq};
        Uint8* output = nullptr;
        int bytes = 0;
        const int frame_bytes = src.channels * static_cast<int>(sizeof(float));
        if (SDL_ConvertAudioSamples(&src, input, static_cast<int>(length), &dst, &output, &bytes)) {
            if (bytes > 0 && bytes % frame_bytes == 0) {
                id = audio_load_pcm(m, reinterpret_cast<const float*>(output),
                                    static_cast<uint32_t>(bytes / frame_bytes), src.channels, src.freq);
            }
            SDL_free(output);
        }
    }
    SDL_free(input);
    return id;
}

bool audio_unload(AudioMixer* m, AudioClipId id) {
    if (!m || !lock(m)) return false;
    AudioClip* c = find_clip(m, id);
    if (!c) { unlock(m); return false; }
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice* v = m->voices + i;
        if (v->active && v->clip == id.slot) finish_voice(v);
    }
    float* samples = c->samples;
    m->pcm_bytes -= static_cast<size_t>(c->frames) * c->channels * sizeof(float);
    *c = {nullptr, 0, 0, 0, next_generation(c->generation)};
    unlock(m);
    free(samples);
    return true;
}

static bool valid_gain(float volume, float pan) {
    return isfinite(volume) && isfinite(pan) && volume >= 0.0f && volume <= 1.0f && fabsf(pan) <= 1.0f;
}
static void set_gain(AudioVoice* v, float volume, float pan) {
    v->left = volume * (pan > 0.0f ? 1.0f - pan : 1.0f);
    v->right = volume * (pan < 0.0f ? 1.0f + pan : 1.0f);
}
AudioVoiceId audio_play(AudioMixer* m, AudioClipId id, const AudioPlay& play) {
    if (!m || !valid_gain(play.volume, play.pan) || !lock(m)) return {};
    const AudioClip* c = find_clip(m, id);
    if (!c) { unlock(m); return {}; }
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice* v = m->voices + i;
        if (v->active || !v->generation) continue;
        *v = {id.slot, v->generation, 0.0, static_cast<double>(c->rate) / m->config.sample_rate,
              0.0f, 0.0f, true, play.loop};
        set_gain(v, play.volume, play.pan);
        AudioVoiceId result{i, v->generation};
        unlock(m);
        return result;
    }
    unlock(m);
    return {};
}
bool audio_stop(AudioMixer* m, AudioVoiceId id) {
    if (!m || !lock(m)) return false;
    AudioVoice* v = find_voice(m, id);
    if (v) finish_voice(v);
    unlock(m);
    return v != nullptr;
}
bool audio_set_voice(AudioMixer* m, AudioVoiceId id, float volume, float pan) {
    if (!m || !valid_gain(volume, pan) || !lock(m)) return false;
    AudioVoice* v = find_voice(m, id);
    if (v) set_gain(v, volume, pan);
    unlock(m);
    return v != nullptr;
}
bool audio_is_playing(AudioMixer* m, AudioVoiceId id) {
    if (!m || !lock(m)) return false;
    const bool playing = find_voice(m, id) != nullptr;
    unlock(m);
    return playing;
}

static void mix(AudioMixer* m, float* stereo, size_t frames) {
    memset(stereo, 0, frames * stereo_frame_bytes);
    for (uint32_t i = 0; i < m->config.max_voices; ++i) {
        AudioVoice* v = m->voices + i;
        if (!v->active) continue;
        const AudioClip* c = m->clips + v->clip;
        double position = v->position;
        for (size_t j = 0; j < frames; ++j) {
            const uint32_t a = static_cast<uint32_t>(position);
            const uint32_t b = a + 1 < c->frames ? a + 1 : (v->loop ? 0 : a);
            const float fraction = static_cast<float>(position - a);
            const float* x = c->samples + static_cast<size_t>(a) * c->channels;
            const float* y = c->samples + static_cast<size_t>(b) * c->channels;
            const uint32_t right_channel = c->channels - 1;
            stereo[2*j] += (x[0] + (y[0] - x[0]) * fraction) * v->left;
            stereo[2*j+1] += (x[right_channel] + (y[right_channel] - x[right_channel]) * fraction) * v->right;
            position += v->step;
            if (position >= c->frames) {
                if (!v->loop) { finish_voice(v); break; }
                position = fmod(position, c->frames);
            }
        }
        v->position = position;
    }
    for (size_t i = 0; i < frames * 2; ++i) {
        stereo[i] = fminf(1.0f, fmaxf(-1.0f, stereo[i]));
    }
}

bool audio_mix(AudioMixer* m, float* stereo, size_t frames) {
    if (!m || m->stream || frames > SIZE_MAX / stereo_frame_bytes || (!stereo && frames)) return false;
    if (frames) mix(m, stereo, frames);
    return true;
}

static void SDLCALL device_callback(void* userdata, SDL_AudioStream* stream, int additional, int) {
    auto* m = static_cast<AudioMixer*>(userdata);
    ++m->stats.callbacks;
    if (additional <= 0) return;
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

bool audio_open_device(AudioMixer* m) {
    if (!m || m->stream || !SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, static_cast<int>(m->config.sample_rate)};
    m->stats = {};
    m->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, device_callback, m);
    if (!m->stream) { SDL_QuitSubSystem(SDL_INIT_AUDIO); return false; }
    if (!SDL_ResumeAudioStreamDevice(m->stream)) { audio_close_device(m); return false; }
    return true;
}
void audio_close_device(AudioMixer* m) {
    if (!m || !m->stream) return;
    SDL_DestroyAudioStream(m->stream); // joins callback before returning
    m->stream = nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
bool audio_backend_stats(AudioMixer* m, AudioBackendStats* stats) {
    if (!m || !stats || !lock(m)) return false;
    *stats = m->stats;
    unlock(m);
    return true;
}

} // namespace veingine
