#include "veingine/algorithm/identity.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/audio/clip.hpp"
#include "veingine/audio/device.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/audio/voice.hpp"
#include "voice_slots.hpp"
#include "control_validation.hpp"

#include <SDL3/SDL.h>
#include <limits.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::audio {

struct AudioClip {
    float *samples;
    uint32_t frames, channels, rate, generation;
    float peak;
};
struct AudioVoice {
    uint32_t clip, generation, bus;
    double position, step;
    float volume, pan, left, right, current_left, current_right;
    uint32_t ramp_remaining;
    AudioSpatial source;
    bool loop, spatial;
};
struct AudioBus {
    float gain,budget,release_seconds,scale;
    double left_peak,right_peak;
    uint32_t voices;
};
struct AudioMixer {
    uint64_t id;
    AudioConfig config;
    AudioClip *clips;
    AudioVoice *voices;
    detail::VoiceSlots slots;
    float *scratch;
    AudioBus *buses;
    float master_gain;
    AudioListener listener;
    size_t pcm_bytes;
    SDL_AudioStream *stream;
    AudioBackendStats stats;
    AudioMixStats mix_stats;
    bool audio_initialized;
};

static constexpr size_t stereo_frame_bytes = 2 * sizeof(float);

static bool config_valid(const AudioConfig &c) {
    return c.sample_rate > 0 && c.sample_rate <= INT_MAX && c.max_clips > 0 && c.max_voices > 0 &&
           c.scratch_frames > 0 && c.scratch_frames <= INT_MAX / stereo_frame_bytes && c.max_pcm_bytes > 0 &&
           size_t(c.max_clips) <= SIZE_MAX / sizeof(AudioClip) &&
           size_t(c.max_voices) <= SIZE_MAX / sizeof(AudioVoice) && c.max_buses > 0 &&
           size_t(c.max_buses) <= SIZE_MAX / sizeof(AudioBus);
}

static bool lock(AudioMixer *m) { return !m->stream || SDL_LockAudioStream(m->stream); }
static void unlock(AudioMixer *m) {
    if (m->stream)
        SDL_UnlockAudioStream(m->stream);
}
bool audio_begin_update(AudioMixer *m){return m&&lock(m);}
void audio_end_update(AudioMixer *m){if(m)unlock(m);}
static uint32_t next_generation(uint32_t generation) {
    ++generation;
    return generation; // Wrapped slots are permanently retired to prevent ABA.
}

static uint64_t next_mixer_id;
AudioMixer *audio_create(const AudioConfig &config) {
    if (!config_valid(config))
        return nullptr;
    auto *m = static_cast<AudioMixer *>(calloc(1, sizeof(AudioMixer)));
    if (!m)
        return nullptr;
    m->id = algorithm::next_identity(next_mixer_id);
    if (!m->id) {
        free(m);
        return nullptr;
    }
    m->config = config;
    m->clips = static_cast<AudioClip *>(calloc(config.max_clips, sizeof(AudioClip)));
    m->voices = static_cast<AudioVoice *>(calloc(config.max_voices, sizeof(AudioVoice)));
    m->scratch = static_cast<float *>(malloc(config.scratch_frames * stereo_frame_bytes));
    m->buses = static_cast<AudioBus *>(calloc(config.max_buses,sizeof(AudioBus)));
    if (!m->clips || !m->voices || !m->scratch || !m->buses ||
        !detail::voice_slots_create(m->slots,config.max_voices)) {
        audio_destroy(m);
        return nullptr;
    }
    m->master_gain = 1.0f;
    m->listener = {{0, 0, 0}, {1, 0, 0}};
    for (uint32_t i = 0; i < config.max_buses; ++i)
        m->buses[i].gain=m->buses[i].scale=1.0f;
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
    free(m->slots.active);
    free(m->scratch);
    free(m->buses);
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
    return detail::voice_slot_active(m->slots,id.slot) && v->generation == id.generation ? v : nullptr;
}
static void finish_voice(AudioMixer *m,uint32_t slot) {
    auto &v=m->voices[slot];
    v.generation=next_generation(v.generation);
    detail::voice_slot_release(m->slots,slot,v.generation!=0);
}

// Reserve only a slot/accounting budget, not storage or a lock. A single
// control thread owns clip publication; playback cannot change these fields.
static bool free_clip_slot(AudioMixer *m, uint32_t *slot) {
    *slot = 0;
    while (*slot < m->config.max_clips && (m->clips[*slot].samples || !m->clips[*slot].generation))
        ++*slot;
    return *slot < m->config.max_clips;
}
static bool clip_capacity(AudioMixer *m, uint32_t frames, uint32_t channels, uint32_t rate, uint32_t *slot,
                          size_t *bytes) {
    if (!m || !frames || (channels != 1 && channels != 2) || !rate || rate > INT_MAX ||
        frames > SIZE_MAX / (channels * sizeof(float)))
        return false;
    *bytes = static_cast<size_t>(frames) * channels * sizeof(float);
    if (*bytes > m->config.max_pcm_bytes - m->pcm_bytes)
        return false;
    return free_clip_slot(m, slot);
}

static AudioClipId publish_clip(AudioMixer *m, uint32_t slot, float *samples, uint32_t frames,
                                uint32_t channels, uint32_t rate, size_t bytes,float peak) {
    // Peak is computed during PCM validation (or a single pass over decoded WAV).
    if (!lock(m)) {
        free(samples);
        return {};
    }
    AudioClip *c = m->clips + slot;
    *c = {samples, frames, channels, rate, c->generation,peak};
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
    float peak=0;
    for (size_t i = 0; i < count; ++i) {
        const float amplitude=fabsf(samples[i]);
        if (!(amplitude<=1.0f))return {}; // rejects NaN and infinity too
        peak=fmaxf(peak,amplitude);
    }
    auto *copy = static_cast<float *>(malloc(bytes));
    if (!copy)
        return {};
    memcpy(copy, samples, bytes);
    return publish_clip(m, slot, copy, frames, channels, rate, bytes,peak);
}

AudioClipId audio_load_wav(AudioMixer *m, const char *path) {
    if (!m || !path)
        return {};
    uint32_t slot{};
    if (!free_clip_slot(m, &slot))
        return {};
    assets::PcmData data{};
    if (assets::pcm_read_wav_file(path, m->config.max_pcm_bytes - m->pcm_bytes, &data).status !=
        assets::ASSET_OK)
        return {};
    size_t bytes{};
    if (!clip_capacity(m, data.frames, data.channels, data.rate, &slot, &bytes)) {
        assets::pcm_free_file(&data);
        return {};
    }
    // Transfer the already validated, single heap allocation to the mixer.
    float peak=0;
    for(size_t i=0;i<bytes/sizeof(float);++i)peak=fmaxf(peak,fabsf(data.samples[i]));
    return publish_clip(m, slot, const_cast<float *>(data.samples), data.frames, data.channels, data.rate,
                        bytes,peak);
}

bool audio_unload(AudioMixer *m, AudioClipId id) {
    if (!m || !lock(m))
        return false;
    AudioClip *c = find_clip(m, id);
    if (!c) {
        unlock(m);
        return false;
    }
    detail::visit_voices(m->slots,[&](uint32_t i){
        if(m->voices[i].clip==id.slot)finish_voice(m,i);
    });
    float *samples = c->samples;
    m->pcm_bytes -= static_cast<size_t>(c->frames) * c->channels * sizeof(float);
    *c = {nullptr, 0, 0, 0, next_generation(c->generation),0};
    unlock(m);
    free(samples);
    return true;
}

uint32_t detail::bus_capacity(const AudioMixer *m){return m?m->config.max_buses:0;}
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
    const float left=volume*(pan>0.f?1.f-pan:1.f),right=volume*(pan<0.f?1.f+pan:1.f);
    if(left==v->left&&right==v->right)return;
    v->left=left;v->right=right;v->ramp_remaining=m->config.gain_ramp_frames;
    if(!v->ramp_remaining){v->current_left=left;v->current_right=right;}
}
static AudioVoiceId play_voice(AudioMixer *m, AudioClipId id, const AudioPlay &play, uint32_t bus,
                               const AudioSpatial *source) {
    if (!m || bus >= m->config.max_buses || !detail::valid_gain(play.volume, play.pan) ||
        (source && !detail::valid_source(*source)) || !lock(m))
        return {};
    const AudioClip *c = find_clip(m, id);
    if (!c) {
        unlock(m);
        return {};
    }
    const uint32_t i=detail::voice_slot_acquire(m->slots);
    if(i==UINT32_MAX){unlock(m);return {};}
    AudioVoice *v=m->voices+i;
    const uint32_t generation=v->generation;
    *v={};
    v->clip=id.slot;
    v->generation=generation;
    v->bus=bus;
    v->step=static_cast<double>(c->rate)/m->config.sample_rate;
    v->volume=play.volume;
    v->pan=play.pan;
    v->loop=play.loop;
    if(source){v->source=*source;v->spatial=true;}
    update_gain(m,v);
    // Play starts at its authored PCM onset; dezipper target changes only.
    v->current_left=v->left;v->current_right=v->right;v->ramp_remaining=0;
    const AudioVoiceId result{i,v->generation,m->id};
    unlock(m);
    return result;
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
    if (!m || !detail::valid_level(gain) || !lock(m))
        return false;
    m->master_gain = gain;
    unlock(m);
    return true;
}
bool audio_set_bus_gain(AudioMixer *m, uint32_t bus, float gain) {
    if (!m || bus >= m->config.max_buses || !detail::valid_level(gain) || !lock(m))
        return false;
    m->buses[bus].gain = gain;
    unlock(m);
    return true;
}
bool audio_set_bus_peak_budget(AudioMixer *m,uint32_t bus,float budget,float release_seconds){
    if(!m||bus>=m->config.max_buses||!detail::valid_level(budget)||!isfinite(release_seconds)||
       !(release_seconds>0)||!lock(m))return false;
    auto &b=m->buses[bus];b.budget=budget;b.release_seconds=release_seconds;
    if(!budget)b.scale=1;
    unlock(m);return true;
}
bool audio_bus_mix_stats(AudioMixer *m,uint32_t bus,AudioBusMixStats *out){
    if(!m||!out||bus>=m->config.max_buses||!lock(m))return false;
    const auto &b=m->buses[bus];
    *out={float(fmax(b.left_peak,b.right_peak)*b.scale),b.scale,b.voices};
    unlock(m);return true;
}
bool audio_mix_stats(AudioMixer *m,AudioMixStats *out){
    if(!m||!out||!lock(m))return false;
    *out=m->mix_stats;unlock(m);return true;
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
    if (!m || !detail::valid_listener(listener))
        return false;
    const AudioVec3 &right = listener.right;
    const double x = right.x, y = right.y, z = right.z;
    const double length = sqrt(x * x + y * y + z * z);
    if (length == 0.0 || !lock(m))
        return false;
    m->listener = {
        listener.position,
        {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)}};
    detail::visit_voices(m->slots,[&](uint32_t i){
        auto *v=m->voices+i;
        if(v->spatial)update_gain(m,v);
    });
    unlock(m);
    return true;
}
bool audio_set_voice_spatial(AudioMixer *m, AudioVoiceId id, const AudioSpatial &source) {
    if (!m || !detail::valid_source(source) || !lock(m))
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
    if (!m || !detail::valid_gain(volume, pan) || bus >= m->config.max_buses || (source && !detail::valid_source(*source)) ||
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
        finish_voice(m,id.slot);
    unlock(m);
    return v != nullptr;
}
bool audio_set_voice(AudioMixer *m, AudioVoiceId id, float volume, float pan) {
    if (!m || !detail::valid_gain(volume, pan) || !lock(m))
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

// The matched-rate cursor starts at zero and advances by exactly one.
// Addition/wrapping of uint32 coordinates is exact in binary64; a muted
// voice with no ramp can advance the integer clock without a sample loop.
static void advance_silent_unit(AudioMixer *m,uint32_t slot,const AudioClip &c,size_t frames){
    auto &v=m->voices[slot];
    const auto cursor=uint32_t(v.position);
    if(v.loop){
        // Reduce first: even a maximal size_t frame count cannot overflow.
        const uint64_t next=uint64_t(cursor)+frames%c.frames;
        v.position=double(next>=c.frames?next-c.frames:next);
    }else{
        const auto until_end=c.frames-cursor;
        if(frames>=until_end){v.position=c.frames;finish_voice(m,slot);}
        else v.position=double(cursor+frames);
    }
}
// Finite PCM at a zero fractional offset is its original sample. Preserve
// the generic arithmetic for signed zero and subnormal samples (including
// native FP flush-to-zero behavior).
static float unit_sample(float x,const float *next,uint32_t channel){
    return fabsf(x)<FLT_MIN?x+(next[channel]-x)*0.f:x;
}
// Preserve exact fractional clock, looping, gain ramp and completion for
// all rates. Unit and audible choices are made once per actual voice.
template<bool Audible,bool UnitStep>
static void mix_voice(AudioMixer *m,uint32_t slot,const AudioClip *c,float gain,float *stereo,size_t frames){
    auto *v=m->voices+slot;
    uint32_t remaining=v->ramp_remaining;
    if constexpr(!Audible&&UnitStep){
        if(!remaining){advance_silent_unit(m,slot,*c,frames);return;}
    }
    double position = v->position;
    uint32_t cursor=UnitStep?uint32_t(position):0;
    float left_gain=v->current_left,right_gain=v->current_right;
    const float left_step=remaining?(v->left-left_gain)/remaining:0;
    const float right_step=remaining?(v->right-right_gain)/remaining:0;
    const uint32_t right_channel = c->channels - 1;
    const bool point_stereo = v->spatial && c->channels == 2;
    for (size_t j = 0; j < frames; ++j) {
        if constexpr (Audible) {
            const uint32_t a=UnitStep?cursor:static_cast<uint32_t>(position);
            const uint32_t b = a + 1 < c->frames ? a + 1 : (v->loop ? 0 : a);
            const float *x = c->samples + static_cast<size_t>(a) * c->channels;
            const float *y = c->samples + static_cast<size_t>(b) * c->channels;
            float left{},right{};
            if constexpr(UnitStep){
                left=unit_sample(x[0],y,0);right=unit_sample(x[right_channel],y,right_channel);
            }else{
                const float fraction=static_cast<float>(position-a);
                left=x[0]+(y[0]-x[0])*fraction;
                right=x[right_channel]+(y[right_channel]-x[right_channel])*fraction;
            }
            if (point_stereo)
                left = right = (left + right) * 0.5f;
            stereo[2*j]+=left*(left_gain*gain);stereo[2*j+1]+=right*(right_gain*gain);
        }
        if(remaining&&!--remaining){left_gain=v->left;right_gain=v->right;}
        else if(remaining){left_gain+=left_step;right_gain+=right_step;}
        if constexpr(UnitStep){
            if(++cursor==c->frames){
                if(!v->loop){finish_voice(m,slot);break;}
                cursor=0;
            }
        }else{
            position += v->step;
            if (position >= c->frames) {
                if (!v->loop) {
                    finish_voice(m,slot);
                    break;
                }
                position = fmod(position, c->frames);
            }
        }
    }
    v->position = UnitStep?double(cursor):position;
    v->ramp_remaining=remaining;v->current_left=left_gain;v->current_right=right_gain;
}

static void mix(AudioMixer *m, float *stereo, size_t frames) {
    memset(stereo, 0, frames * stereo_frame_bytes);
    // Per-block conservative headroom. The sum of interpolated PCM peaks
    // times the already calculated actual positional channel gains is an
    // upper bound for every output sample. No new PCM scan or allocation.
    for(uint32_t i=0;i<m->config.max_buses;++i){
        auto &b=m->buses[i];b.left_peak=b.right_peak=0;b.voices=0;
    }
    detail::visit_voices(m->slots,[&](uint32_t i){
        const auto &v=m->voices[i];
        auto &b=m->buses[v.bus];const double peak=double(m->clips[v.clip].peak)*b.gain;
        b.left_peak+=peak*fmaxf(v.left,v.current_left);b.right_peak+=peak*fmaxf(v.right,v.current_right);++b.voices;
    });
    for(uint32_t i=0;i<m->config.max_buses;++i){
        auto &b=m->buses[i];
        if(!b.budget){b.scale=1;continue;}
        const double peak=fmax(b.left_peak,b.right_peak);
        const float target=peak>b.budget?float(b.budget/peak):1.f;
        if(target<b.scale)b.scale=target;
        else if(target>b.scale){
            const double elapsed=double(frames)/m->config.sample_rate;
            b.scale+=float((target-b.scale)*(1-exp(-elapsed/b.release_seconds)));
        }
    }
    detail::visit_voices(m->slots,[&](uint32_t i){
        auto *v=m->voices+i;
        const AudioClip *c = m->clips + v->clip;
        const auto &bus=m->buses[v->bus];
        const float gain=bus.gain*bus.scale*m->master_gain;
        const bool silent=gain==0||(!v->ramp_remaining&&v->current_left==0&&v->current_right==0);
        const bool unit=c->rate==m->config.sample_rate;
        if(silent){
            if(unit)mix_voice<false,true>(m,i,c,gain,stereo,frames);
            else mix_voice<false,false>(m,i,c,gain,stereo,frames);
        }else{
            if(unit)mix_voice<true,true>(m,i,c,gain,stereo,frames);
            else mix_voice<true,false>(m,i,c,gain,stereo,frames);
        }
    });
    m->mix_stats.mixed_frames+=frames;
    for (size_t i = 0; i < frames * 2; ++i) {
        const float peak=fabsf(stereo[i]);
        m->mix_stats.preclip_peak=fmaxf(m->mix_stats.preclip_peak,peak);
        if(peak>1.0f)++m->mix_stats.clipped_samples;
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
    SDL_AudioSpec actual{};int period{};
    if(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(m->stream),&actual,&period)&&actual.freq>0&&period>0){
        m->stats.device_sample_rate=uint32_t(actual.freq);
        m->stats.device_buffer_frames=uint32_t(period);
    }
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
