# Veingine audio

The module is independent of the RTS simulation, renderer and Lua VM. It owns a bounded stereo mixer. An application supplies sample rate, maximum clip/voice/bus counts, scratch frames and resident PCM budget. All functions use plain data and explicit lifetimes.

## Lifecycle

1. `audio_create(config)` allocates clip/voice tables and callback scratch buffer. Failure returns `nullptr`.
2. Load mono/stereo float PCM with `audio_load_pcm` or a WAV file with `audio_load_wav`. Mixer owns a copy. WAV loading calls SDL's decoder and converts to native float PCM without changing sample rate. Source samples must be finite and in [-1,1].
3. `audio_play(mixer, clip, play)` returns a voice handle independent of the clip. Voice capacity exhaustion fails: no implicit voice eviction. Volume and stereo balance are in [0,1] and [-1,1]. Looping wraps and interpolates across the seam. One-shot clips sustain their final sample until their nominal duration expires.
4. Use `audio_mix` to render interleaved stereo float frames into caller storage, or `audio_open_device` for SDL default playback. Offline mixing and device playback are mutually exclusive. Different source rates are handled by linear interpolation at playback, not an expensive decoder per output sample. Mixed output is saturated to [-1,1].
5. `audio_stop`, `audio_set_voice`, `audio_is_playing` act on generation-checked voice handles. Unloading a clip invalidates it and stops all associated voices. Slots retire after generation overflow to prevent stale-handle aliasing. Already queued device audio cannot be withdrawn.
6. `audio_close_device` stops callback access without discarding the SDL audio subsystem reference. `audio_destroy` closes playback, releases the subsystem reference and frees all owned resources.

## Buses and 3D point sources

`max_buses` defaults to one, so existing aggregate config and `audio_play` calls retain behavior. Bus 0 serves legacy voices. Set the master and each bus gain independently in [0,1] and route voices through `audio_play_on_bus`/`audio_set_voice_bus`. Coefficients multiply voice volume and apply before final saturation, with no intermediate bus clipping. Silent/muted voices still advance their positions. Control changes are immediate at the next mix buffer, not sample-ramped.

`audio_play_spatial` places a point source in the listener's Cartesian world coordinates; `audio_set_voice_spatial` moves it or enables spatialization on a current voice. `audio_clear_voice_spatial` restores ordinary stereo playback. Supply `reference_distance > 0` and `max_distance > reference_distance` in the same units as positions. At distance d <= reference r the gain is 1; at d >= maximum m the gain is 0; in between, gain = `(r/d - r/m)/(1-r/m)`, continuously reaching zero at the boundary. The stereo pan is the normalized source direction projected onto the normalized listener right vector, plus the manual pan offset, clamped to [-1,1]. Coincident source/listener is centered. Stereo clips spatialized as point sources are downmixed to mono by averaging input channels, then panned. `audio_set_listener` recalculates only active spatial voices, with fixed worst-case work proportional to configured voice count; per-voice spatial changes are slot lookups. Distance and projection calculations happen on the control thread, not per output sample. This is a stereo spatial mixer, not physically accurate binaural rendering.

## Device enumeration and selection

Use `audio_list_devices` with null output and zero capacity to query total count, then with caller storage for IDs. Names can be queried with the same sizing pattern via `audio_device_name`; names/IDs are not persistent identifiers. The first enumeration or open initializes SDL audio without starting a device; default playback remains available with `audio_open_device(mixer)` or device ID 0, while `audio_open_device(mixer, id)` selects an enumerated playback device. Recording IDs are rejected. The SDL subsystem reference remains live until mixer destruction, so a close/reopen does not invalidate device IDs (hotplug may still do so). SDL performs platform device-format conversion. Device enumeration/selection is verified against the dummy driver, not actual speakers.

## Concurrency and budget

There is one owning control thread. SDL playback may call the mixer concurrently; changes to shared voices, PCM pointers and statistics synchronize with the SDL stream lock. No user lock is taken inside the stream callback (SDL already holds it). Caller must not destroy/quit SDL globally while playback is active or use the mixer from multiple control threads. Clip loading/copying and freeing do not hold the audio stream lock except for publication/removal. Mixing itself allocates nothing and iterates fixed-capacity voice data; device callback chunks requests using the preallocated scratch buffer. SDL's own stream submission/buffering can allocate internally. `max_pcm_bytes` bounds *resident* PCM; trusted asset WAV decoding temporarily uses SDL buffers before publication. This API is not a streaming decoder or a parser for adversarial WAV files.

Linear resampling is a basic, predictable quality/performance tradeoff; downsampling does not apply an anti-aliasing low-pass filter. The audio module does not claim HRTF, occlusion, Doppler, effects, compressed streaming, gain smoothing, or real-hardware latency guarantees. These should be independently measured and tested before adding them to the public API.

## Regression test

`c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -Iengine/include engine/src/audio.cpp engine/tests/audio_test.cpp $(pkg-config --cflags --libs sdl3) -o /tmp/veingine-audio-test && /tmp/veingine-audio-test`

The regression checks source ownership, invalid samples, memory/slot budgets, silence, interpolation per frame and across loop boundaries, independent stereo mixing, pan, gain, clipping, stale handles, unloading active voices, WAV decoding, listener orientation/position changes, attenuation, stereo point-source conversion, master/bus gain and routing, device enumeration/selection, and SDL device lifecycle. It forces SDL's dummy driver so the test cannot produce audible sound. Dummy driver callback operation proves end-to-end software submission; real device playback and latency have not been tested.
