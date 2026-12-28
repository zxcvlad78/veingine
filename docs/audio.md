# Veingine audio

The module is independent of applications, renderer and Lua VM. It owns a bounded stereo mixer. An application supplies sample rate, maximum clip/voice/bus counts, scratch frames and resident PCM budget. All functions use plain data and explicit lifetimes.

## Public API

All types and functions are in `veingine::audio`. Include only the headers needed:

- `veingine/audio/mixer.hpp`: mixer ownership/configuration, bus and master gain, offline mixing.
- `veingine/audio/clip.hpp`: PCM/WAV clips and lifetime.
- `veingine/audio/voice.hpp`: voice playback, gain, routing, lifetime.
- `veingine/audio/spatial.hpp`: listener and positional source controls.
- `veingine/audio/device.hpp`: SDL playback device selection and statistics.

Each header can be included independently. The previous flat `veingine/audio.hpp` and `veingine`-level audio symbols have been removed; no compatibility aliases remain.

## Lifecycle

1. `audio_create(config)` allocates clip/voice tables and callback scratch buffer. Failure returns `nullptr`.
2. Load mono/stereo float PCM with `audio_load_pcm` or a WAV file with `audio_load_wav`. Mixer owns the PCM (copy for raw PCM, ownership transfer for direct WAV). WAV parsing is implemented by `veingine::assets::pcm_read_wav_file`; `audio_load_wav` delegates and transfers the bounded allocation. WAV loading validates little-endian RIFF/WAVE PCM8/16/24/32 or float32 mono/stereo (including WAVE_FORMAT_EXTENSIBLE PCM/float) and decodes directly into owned float PCM without changing sample rate. WAVE_FORMAT_EXTENSIBLE channel masks must be zero (unspecified), front-center for mono, or front-left/front-right for stereo; other layouts are rejected, not silently mapped. Source float samples must be finite and in [-1,1]. Compressed WAV, RF64 and big-endian RIFX are unsupported; convert these assets offline to a supported PCM format.
3. `audio_play(mixer, clip, play)` returns a voice handle independent of the clip. Voice capacity exhaustion fails: no implicit voice eviction. Volume and stereo balance are in [0,1] and [-1,1]. Looping wraps and interpolates across the seam. One-shot clips sustain their final sample until their nominal duration expires.
4. Use `audio_mix` to render interleaved stereo float frames into caller storage, or `audio_open_device` for SDL default playback. Offline mixing and device playback are mutually exclusive. Different source rates are handled by linear interpolation at playback, not an expensive decoder per output sample. Mixed output is saturated to [-1,1].
5. `audio_stop`, `audio_set_voice`, `audio_is_playing` act on generation-checked voice handles. Unloading a clip invalidates it and stops all associated voices. Slots retire after generation overflow to prevent stale-handle aliasing. Already queued device audio cannot be withdrawn.
6. `audio_close_device` stops callback access without discarding the SDL audio subsystem reference. `audio_destroy` closes playback, releases the subsystem reference and frees all owned resources.

## Buses and 3D point sources

`max_buses` defaults to one, so existing aggregate config and `audio_play` calls retain behavior. Bus 0 serves legacy voices. Set the master and each bus gain independently in [0,1] and route voices through `audio_play_on_bus`/`audio_set_voice_bus`. Coefficients multiply voice volume and apply before final saturation, with no intermediate bus clipping. Silent/muted voices still advance their exact resampling positions and lifecycle. When both current channel coefficients are zero with no pending ramp, or the effective bus/master gain is zero, the mixer skips PCM reads, interpolation and accumulation, without skipping the playback clock, gain envelope or per-bus accounting. Bus/master changes take effect at the next mix buffer. The optional `gain_ramp_frames` dezipper applies to subsequent positional/voice coefficient changes, not initial clip onset or bus/master gain.

`audio_play_spatial` places a point source in the listener's Cartesian world coordinates; `audio_set_voice_spatial` moves it or enables spatialization on a current voice. `audio_clear_voice_spatial` restores ordinary stereo playback. Supply `reference_distance > 0` and `max_distance > reference_distance` in the same units as positions. At distance d <= reference r the gain is 1; at d >= maximum m the gain is 0; in between, gain = `(r/d - r/m)/(1-r/m)`, continuously reaching zero at the boundary. The stereo pan is the normalized source direction projected onto the normalized listener right vector, plus the manual pan offset, clamped to [-1,1]. Coincident source/listener is centered. Stereo clips spatialized as point sources are downmixed to mono by averaging input channels, then panned. `audio_set_listener` recalculates only active spatial voices by walking the compact active mask; worst-case scan is one 64-bit word per 64 reserved slots plus actual active voices. Per-voice spatial changes are direct slot lookups. Distance and projection calculations happen on the control thread, not per output sample. This is a stereo spatial mixer, not physically accurate binaural rendering.

## Voice slot index

Voice IDs, smallest reusable slot selection and ascending slot mix order are
unchanged. The mixer owns two contiguous 64-bit masks, active and reusable,
with a first-free-word hint. No dense active-list sort, no callback allocation,
no duplicated per-voice active flag. Reuse never includes a retired generation
or out-of-range tail bit; play, stop, clip unload and one-shot completion
maintain the same membership under the existing SDL stream lock. Fully
populated words traverse contiguously, sparse words enumerate set bits,
and empty words do no voice-table reads. Both peak accounting and PCM
accumulation keep the original ascending order, including removals during
the mix. The index costs 16 bytes times ceil(max_voices/64) plus the fixed
mixer fields (25,008 bytes for 100,000 slots). No extra per-active allocation
and no change to public config/IDs, resampling, gain ramp or bus semantics.

## Device enumeration and selection

Use `audio_list_devices` with null output and zero capacity to query total count, then with caller storage for IDs. Names can be queried with the same sizing pattern via `audio_device_name`; names/IDs are not persistent identifiers. The first enumeration or open initializes SDL audio without starting a device; default playback remains available with `audio_open_device(mixer)` or device ID 0, while `audio_open_device(mixer, id)` selects an enumerated playback device. Recording IDs are rejected. The SDL subsystem reference remains live until mixer destruction, so a close/reopen does not invalidate device IDs (hotplug may still do so). SDL performs platform device-format conversion. Device enumeration/selection is verified against the dummy driver, not actual speakers.

## Concurrency and budget

There is one owning control thread. SDL playback may call the mixer concurrently; changes to shared voices, PCM pointers and statistics synchronize with the SDL stream lock. No user lock is taken inside the stream callback (SDL already holds it). Caller must not destroy/quit SDL globally while playback is active or use the mixer from multiple control threads. Clip loading/copying and freeing do not hold the audio stream lock except for publication/removal. Mixing itself allocates nothing and iterates fixed-capacity voice data; device callback chunks requests using the preallocated scratch buffer. SDL's own stream submission/buffering can allocate internally. `max_pcm_bytes` bounds resident and pending decoded PCM. WAV parsing validates file/chunk extents, format, block alignment, decoded size and available clip slot before allocating. Decoding uses a fixed 4 KiB scratch buffer with no second file-sized buffer; SDL file I/O itself may allocate small management buffers. Duplicate format/data chunks, nonfinite/out-of-range float samples, malformed lengths and unsupported encodings are rejected. This is a bounded asset loader, not a general compressed streaming decoder.

Linear resampling is a basic, predictable quality/performance tradeoff; downsampling does not apply an anti-aliasing low-pass filter. The audio module does not claim HRTF, occlusion, Doppler, effects, compressed streaming, or real-hardware latency guarantees. These should be independently measured and tested before adding them to the public API.

## Regression test

```sh
cmake -S modules/audio -B out/audio -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/audio --parallel 2
ctest --test-dir out/audio -N -R '^veingine_audio_(test|system_test)$'
ctest --test-dir out/audio --output-on-failure -R '^veingine_audio_(test|system_test)$'
```

The regression checks source ownership, invalid samples, memory/slot budgets, silence, interpolation per frame and across loop boundaries, independent stereo mixing, pan, gain, clipping, stale handles, unloading active voices, WAV decoding, listener orientation/position changes, attenuation, stereo point-source conversion, master/bus gain and routing, device enumeration/selection, and SDL device lifecycle. It forces SDL's dummy driver so the test cannot produce audible sound. Dummy driver callback operation proves end-to-end software submission; real device playback and latency have not been tested.

## Standalone example and performance

Build the standalone CMake example from repository root:

```sh
cmake -S examples/audio -B out/audio-demo -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/audio-demo --parallel 2
out/audio-demo/veingine_audio_demo --dummy --list
out/audio-demo/veingine_audio_demo --dummy --play --device 0 --master 0.3 --bus 0.7 --milliseconds 300
out/audio-demo/veingine_audio_demo --benchmark
out/audio-demo/veingine_audio_demo --benchmark-spatial
```

The example synthesizes short integral-period harmonic PCM tones, uses two independent buses and moves a point source from left to right. These tones are original diagnostic signals, not production sound assets. `--wav PATH` substitutes a supplied WAV for the moving source. `--list` does not open a device; `--play` explicitly starts playback, and `--dummy` keeps it silent. To hear it on actual speakers, a user can intentionally invoke `--play` without `--dummy`. `--device INDEX` selects the currently enumerated output by index (omitting it uses SDL default). No real speaker playback was triggered during verification.

Benchmark: 48 kHz stereo output, 256-frame blocks (5.333 ms playback duration), 3 resident mono/stereo assets at 32 / 44.1 / 48 kHz, looping 16 / 64 / 128 voices with a mix of positional and ordinary routes. All clip and voice creation is outside the timing; each block is consumed with a nonzero checksum. Timing uses 64 warmup blocks and 512 measured blocks, sorted offline for p50 and p95. This measures the CPU-only mixing path and does not include device I/O, SDL conversion, rendering, game simulation, or frame scheduling. The mixer itself has no allocation calls on the timed path; this is not a claim about SDL's internal stream allocations.

Recorded on the Arch desktop, release `-O3`, pinned CPU 2 (`taskset -c 2 /tmp/veingine-audio-demo --benchmark`):

| Active voices | p50 | p95 | p95 share of block budget |
|---:|---:|---:|---:|
| 16 | 15.319 µs | 22.011 µs | 0.41% |
| 64 | 57.791 µs | 59.626 µs | 1.12% |
| 128 | 113.982 µs | 122.558 µs | 2.30% |

These are one-run measurements, not hard latency limits. Dummy playback produced 9 additional callbacks and 9,216 frames in a 200 ms observation window at the 48 kHz source rate; 300 ms dummy example run submitted 15,360 frames over 15 callbacks with zero submission failures. The tests additionally check downsampling, fractional rate and chunk-boundary continuity, large loop-step wrapping, exact clip budget and voice capacity. Optimized and ASan/UBSan/leak test runs passed. Real-device buffer timing remains unverified.

## V260: silent spatial voices (27 December 2026)

A dense voice pool previously interpolated and accumulated every PCM sample
even when all its output channels were exactly zero. The mixer now shares
one compile-time voice traversal for audible and silent paths. The silent
path preserves the same floating-point incremental phase, loop seam,
one-shot completion, dezipper updates and per-bus peak/count accounting.
It never freezes or removes a distant voice, nor approximates phase with
a block-length multiplication. No extra per-voice bytes or allocation.

`--benchmark-spatial`: 128/512/2048 live looping voices, three
PCM sources at 32/44.1/48 kHz, listener shifts between two independent
clusters every 32 blocks, 64-frame voice dezipper, 1/8 voices audible after
each transition. 48 kHz output and 256-frame blocks, same clip/voice and
listener inputs for baseline and candidate. Four AB/BA runs each, cloud
GCC14 Release, one pinned CPU1, median of per-run p50/p95:

| Workload | p50 before → after (µs) | p95 before → after (µs) |
|---|---:|---:|
| dense 16 | 21.175 → 21.309 | 60.418 → 46.311 |
| dense 64 | 71.314 → 71.128 | 229.866 → 172.338 |
| dense 128 | 135.319 → 137.523 | 251.101 → 277.370 |
| distant 128 | 135.665 → 49.483 | 341.560 → 95.032 |
| distant 512 | 567.949 → 184.501 | 947.635 → 429.193 |
| distant 2048 | 2348.860 → 774.626 | 3940.401 → 1504.032 |

All six output digests match across baseline/candidate runs. Exact
bytewise reference tests cover resuming a muted/distant voice, six source
rates including extreme ratios, loop/one-shot completion, gain changes
while muted and release. Dense128 median is 1.63% slower and p95 varies;
this is not a general mixer speedup. The measured workload with 2048
distant voices cut median CPU mixing time by 67.02%. These are offline
actual mixer blocks, not game frame time, speaker listening quality or
a hardware/device callback latency guarantee. The listener update itself
is outside the measured mixing window.

## Stabilization audit: bounded WAV loading

A reproduced regression exposed a hidden memory-budget violation: a sparse 1 MiB PCM WAV was rejected by a mixer with only 16 bytes of PCM budget, but the prior SDL decoder allocated a 2,097,152-byte buffer before that rejection. The asset loader now validates RIFF format and decoded length before allocation, and decodes PCM directly into one budgeted buffer using SDL file I/O. The same allocation-instrumented regression now rejects the file with a largest SDL allocation of 96 bytes. Tests also cover PCM8, extensible PCM24 stereo, IEEE float32, padded unknown chunks, data preceding format, malformed/truncated extents, incorrect GUID, incomplete frames, duplicate chunks, nonfinite data and clean slot reuse. The mixer/callback algorithm was not altered.

### Asset boundary

Native PCM wire encode/decode (`assets::pcm_asset_size`, `assets::pcm_asset_encode`, `assets::pcm_decode_native`) and strict WAV CPU decode (`assets::pcm_decode_wav`, `assets::pcm_read_wav_file`) are declared in `veingine/assets/pcm.hpp`, headless and independent of SDL. `audio::pcm_asset_loader` and `audio::wav_asset_loader` use those decoders, then publish mixer-owned `AudioClipId` on the owner thread. The mixer is responsible for playback, device and resident PCM budget.

## ECS authored update transaction

`audio_system_update` checks the optional listener and every requested
source's gain/pan, bus, spatial transform and distance before touching mixer
or system-owned playback state. Malformed requested controls reject the
entire tick, even if the asset is not ready or a new voice's bus is invalid;
valid unavailable handles and voice capacity exhaustion are still ordinary
per-source rejections. An inactive source does not need valid audible controls.
Validation runs before acquiring the callback lock on the owning control thread
(no concurrent ECS mutation permitted). Backend synchronization failures
are not promised full rollback. Control-thread retirement before admission
is preserved. A generation-qualified live binding validated during retirement
can reuse its clip proof within the same locked update; no retained borrowed
asset pointers or extra per-source allocations.

V307 real defect: failed update with requested first-source volume changed
and second-source NaN played partial values (.0625/.0625→.25/.0625).
V308 same failed update produces identical prior PCM .0625/.0625. Nine
malformed controls preserve playback, stats and listener; normal reload,
one-shot/revision, capacity, asset and retirement semantics pass.

Paired real AudioSystem 50 updates/mix buffers (10 warmup), 3 interleaved
pairs each Linux Cloud CPU2,4, identical PCM hashes and binding bytes:
10k active median update489.41→542.26us (+10.8%), 10k/2500 active
209.91→212.67us, 100k active6192.32→6434.29us (+3.9%), 100k/25k
2755.04→3083.16us (+11.9%), noisy p95. This is a correctness change,
not an overall throughput win. Callback lock time and actual device
latency are not measured by this offline benchmark; the dummy SDL playback
test verifies callback lifecycle, not real speakers.

## Actual SDL dummy lock-hold reference (V309)

Exact V307 before authored preflight versus V308, test-only linker wrapper
on control-thread outer `SDL_LockAudioStream`/unlock; no production
instrumentation. Actual SDL dummy stream and callbacks, 80 control ticks
(20 warmup), 60Hz target, CPU2,4, 3 alternating paired processes per scene.
Median hold p50 (microseconds), short 4-frame loop:

| Actual ECS sources / active voices | V307 | V308 |
|---|---:|---:|
| 100/100 | 13.46 | 9.44 |
| 1000/1000 | 80.33 | 72.12 |
| 10000/2500 | 356.62 | 286.13 |
| 100000/1000 | 2082.97 | 1246.49 |
| 10000/2500, moving listener | 359.65 | 305.62 |
| 10000/10000 | 769.40 | 668.47 |

One-second 48k frame loop: 1000 active86.55→76.75us; 10000/2500 moving
383.16→344.23us; 10000 active864.12→735.53us. All median hold p50
values lower, total/wait/tails vary. Actual dummy device at48kHz, 1024
frame period: with 10000 active voices short-loop p95 wait ~83ms and
~10240 submitted frames per ~1s; long clip p95 wait ~54ms and ~14336
frames. This overload indicates expensive callback mixing; it is not
a hardware underrun measurement or proof of enough capacity for game
100k units. 1000 active long clip ~36864 frames/s in this Cloud
measurement; no submit failures. Code unchanged from V308.

## V310 — exact matched-rate PCM clock (2026-12-28)

- For the exact matching clip and mixer sample rate, the cursor starts
  at zero, step is one and integer position is invariant. Select once
  per voice, use exact integer wrap/retirement and direct finite normal
  PCM (admitted samples bounded to [-1,1]); preserve original arithmetic for zero/subnormal samples and gain
  ramp/accumulation/downmix/clip order. Inaudible matching-rate voices
  without ramps advance in O(1), exact modulo/one-shot retirement.
  Fractional clocks and pending gain ramps retain original recurrence.
  No additional voice storage, ABI changes or approximations.
- Independent actual mixer differential V309→V310: 400 cases, mono/stereo,
  one-shot/loop, 1–1024-frame clips, 1/44100/48000/96000/INT_MAX rates,
  ramps 0/17, signed zero/subnormal/finite extremes, mute/resume and
  65,537-frame blocks, bit-exact PCM, lifecycle and mix/bus statistics
  (digest ce693b74248562bb). Native focused5/5.
- Native offline mixing, CPU2,4, three alternating paired processes per
  workload, 50 x 256-frame measured blocks after 10 warmups and actual
  resumed block; exact PCM hashes in all cases. Median p50/p95 in us:
  1k short 2167.97/3115.76→572.93/2460.72; 1k long
  1360.62/2484.20→512.02/807.38; 10k short dense
  23571.55/56877.01→6420.25/11402.16; 10k long dense
  13984.45/19735.08→5488.99/9876.34; 10k long mixed
  8747.07/12209.60→2641.69/3562.44; 10k long silent
  3407.66/5664.23→124.69/1027.60; 100k long silent
  34491.94/53309.86→1611.03/2823.93. Fractional controls:
  44.1k mixed 7558.37/17275.19→8014.12/12743.61 (+6.03% median);
  96k short dense 30720.14/39213.65→30565.92/38786.69.
  No generic fractional throughput claim.
- Actual SDL dummy callback in overload, 10k active long clip:
  submitted callbacks per run median 14→24, frames 14336→24576,
  control lock wait p95 46.06→18.90 ms, missed control deadlines31→7.
  10k short clip callbacks9→21, wait92.80→26.40ms, misses45→14.
  Moving 10k/2500 long clip wait14.49→5.32ms but deadline misses2→4.
  1k long callbacks37→42. Still not real-time at 10k active voices,
  not a physical audio device latency measurement, not game FPS.

Release Werror CPU287/287 (60.50s), SDL/Mesa GL56/56 (264.46s), relocated SDK14/14,
Audio ASan/UBSan5/5 (0.77s). LSan disabled, no native TSan, physical audio
device, owner GPU, native Windows/macOS or binary revalidation.
