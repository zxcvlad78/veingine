#include "client_audio.hpp"
#include <math.h>
namespace rts::client {
static void expect(FILE *f, const char *name) {
    char t[256];
    required_token(f, t);
    if (!same(t, name))
        fail("expected audio profile key %s", name);
}
static float gain(FILE *f) {
    char t[256];
    required_token(f, t);
    char *end = nullptr;
    errno = 0;
    float n = strtof(t, &end);
    if (errno || end == t || *end || !isfinite(n) || n < 0 || n > 1)
        fail("invalid audio gain");
    return n;
}
static void path(char *out, size_t cap, const char *root, const char *relative) {
    if (relative[0] == '/' || strstr(relative, ".."))
        fail("invalid audio resource path");
    int n = snprintf(out, cap, "%s/%s", root, relative);
    if (n < 0 || static_cast<size_t>(n) >= cap)
        fail("audio resource path too long");
}
void audio_dispose(ClientAudio &a) {
    veingine::audio_destroy(a.mixer);
    free(a.probe);
    a = {};
}
void audio_init(ClientAudio &a, const char *root, const char *profile, bool offline) {
    char full[4096];
    path(full, sizeof(full), root, profile);
    FILE *f = open_file(full, "r");
    try {
        expect(f, "mixer");
        const auto rate = static_cast<uint32_t>(integer(f, 8000, 192000));
        const auto voices = static_cast<uint32_t>(integer(f, 1, 1024));
        const auto block = static_cast<uint32_t>(integer(f, 1, 8192));
        const auto memory = static_cast<size_t>(integer(f, 1024, 64 * 1024 * 1024));
        const float master = gain(f);
        a.mixer = veingine::audio_create(
            {rate, static_cast<uint32_t>(sound_event_count), voices, block, memory, 1});
        if (!a.mixer || !veingine::audio_set_master_gain(a.mixer, master))
            fail("cannot create audio mixer");
        const char *names[sound_event_count] = {"panel", "order"};
        for (unsigned i = 0; i < sound_event_count; ++i) {
            expect(f, names[i]);
            char relative[256];
            required_token(f, relative);
            path(full, sizeof(full), root, relative);
            a.gains[i] = gain(f);
            a.clips[i] = veingine::audio_load_wav(a.mixer, full);
            if (!a.clips[i].generation)
                fail("cannot load audio: %s", relative);
        }
        char extra[256];
        if (token(f, extra))
            fail("unexpected audio profile token %s", extra);
        a.offline = offline;
        if (offline) {
            a.probe_frames = block;
            a.probe = static_cast<float *>(malloc(a.probe_frames * 2 * sizeof(float)));
            if (!a.probe)
                fail("out of memory");
        } else if (!veingine::audio_open_device(a.mixer)) {
            fprintf(stderr, "Audio device unavailable; gameplay will continue without audio\n");
            audio_dispose(a);
        }
    } catch (...) {
        fclose(f);
        audio_dispose(a);
        throw;
    }
    fclose(f);
}
void audio_event(ClientAudio &a, SoundEvent event) {
    if (!a.mixer)
        return;
    const auto i = static_cast<unsigned>(event);
    if (i >= sound_event_count)
        return;
    const auto voice = veingine::audio_play(a.mixer, a.clips[i], {a.gains[i], 0, false});
    if (!voice.generation)
        return;
    if (a.offline && veingine::audio_mix(a.mixer, a.probe, a.probe_frames)) {
        for (size_t j = 0; j < a.probe_frames * 2; ++j)
            if (a.probe[j] != 0) {
                ++a.audible_events[i];
                break;
            }
    }
}
} // namespace rts::client
