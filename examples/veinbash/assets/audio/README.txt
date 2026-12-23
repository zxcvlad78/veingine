Veinbash audio source provenance and current implementation

Original MP3 samples in this directory were supplied by the owner. Never
overwrite or remove them during conversion. Additional selected recordings
were supplied in the owner's Downloads folder (stone_broke.mp3, nocturnal-forest-amb.mp3, ing_01.mp3, ad43e5fdcdddb29.mp3, 00971.mp3, leave_rustling.mp3 and nebolshoj-vodopad.mp3); only derived excerpts are included here.
wav/provenance.json lists each source filename, exact SHA256, trim times,
gain and measured native PCM properties. No claim is made about commercial
redistribution rights; confirm those with the owner before publication.

prepare_audio.py is the reproducible offline exporter using FFmpeg:
  python3 prepare_audio.py --downloads "$HOME/Downloads"
It limits FFmpeg to one thread, applies only the individually reviewed
intervals/gains in edits.json, fades the sample edges and writes 32kHz mono
signed PCM16 WAV. It does not scan or auto-trim new downloads. The owner
asked for manual review; the current 36 waveforms, clip boundaries and
all six loop junctions were inspected individually. Auditory perception
is unavailable to this agent; actual listening remains owner QA.
The forest recording uses seconds 20–53, crossfades a three-second seam
to make a 30s 24kHz mono spatial loop. Source recordings stay intact.

audio.lua is the only content mapping: actual resource keys map to extraction,
warehouse pickup/drop, and depletion recordings. Footfalls use actual movement and authored rig stance contacts, not key presses.
The path, vegetated ground and timber bridge use separate recorded variants.
Distinct mud/snow-specific sounds remain unimplemented. Work sounds correspond
to committed inventory extraction and transfer, not physical collision
forces or actual skeletal contact. A bounded ECS emitter pool, shared
AssetServer WAV decoder, positional attenuation, master gain and mixer
run in the client. Forest and recorded rain ambience are quiet spatial loops; no acoustic
reflection/occlusion or material-specific footsteps are claimed. No user-speaker test was run;
native offline mix and waveform/loop metrics are the QA evidence.


Climate and ambience: recorded sources only, never generated
noise. Morning and nocturnal forest excerpts crossfade gradually across
the actual world time; heavy rain and outdoor bad-weather recordings fade
with the authoritative rain state. Forest sources group actual authored
tree/shrub mesh positions and disappear when their source cluster is
harvested. Rain sources group actual terrain cells. The shared mixer
attenuates by three-dimensional distance including actual camera height.
The owner-supplied foliage-rustling recording follows wind intensity and
actual forest/shrub clusters. The named small-waterfall recording is used
as flowing-water sound at actual wet terrain cells. It is not described as
a river field recording. No synthetic noise or unverified ordinary wind
recording is used.
The two longer weather recordings correspond to the same filenames and
durations matched to the owner's source page by the parent investigation.

15:01 revision: the authoritative logistics task stamps actual successful
extract/pickup/drop transfers; replaying the same tick does not replay
audio. Work pose is sampled at the authored contact phase on this exact
commit, not an independent free-running action clip. Walk sound uses
actual rig stance crossings, with a measured-distance fallback for
unrigged fixtures. Actual authored path and bridge surface footprints
select their own recorded variations; ground has muted tread + leaf
rustle, timber deck uses muted wood knock + tread. Iron ore is mineral
rock, not refined metal; only ingots use the metallic placement sound.
Ordinary stone delivery does not use a breaking clip. Fiber uses short
foliage handling. No made-up combat or construction sounds.

`mixes.json` contains individually selected source intervals, gains,
short layer offsets, low-pass filtering, source SHA256 and purpose.
The derived PCM is just layers of user-supplied recordings, no synthetic
noise. `python3 prepare_audio.py --downloads "$HOME/Downloads" --mix-only`
rebuilds the authored mixtures only. `python3 verify_audio.py` uses LuaJIT
to read the actual shipped config, confirms outputs and sources, checks
PCM endpoints, 10%-peak onset tolerances and the actual unique decoded
PCM budget. 22 event/material mappings, 41 unique runtime samples, 18
layered mixtures; all within 16MiB. Manual waveform review and source
verification are not a subjective headphone audition. Device latency and
actual tool surface collision are not claimed.

Owner audition 15:12: stone mining sounded like sharpening a blade. Removed
the entire sustained stone-scratch layer from stone and ore extraction,
retaining short tool strikes, real stone fracture and a very short scattering
of small stones. Both stone variants now 0.237/0.294s, first strong PCM
onset 3.84/8.06ms; ore 0.440/0.297s, 3.84/1.72ms. The real scrape recording
is still available solely for careful mineral handling, not extraction.
Corrected four-sample reel and waveform supplied to the owner. Actual
source waveform review performed, subjective acceptance pending feedback.
Final unique decoded PCM 15,983,324 bytes, all 54 WAVs reproduce byte-for-byte.

15:19–15:21 mix balance revision. Owner explicitly allows additional actual
Internet recordings when needed. Licensed CC0 field tracks by Joseph Sardin
replace the previous exclusively approximated nature and footsteps: actual
boots in tall grass and exterior wooden deck steps supplement the earlier
recorded foley, actual small stream replaces waterfall approximation. Raw
files and attribution are in recordings/, and manually reviewed exact cut
intervals in edits.json; no generated sounds or automatic segmentation.

Four authored mix groups (ambience, footsteps, work, cargo) have static group
gains, conservative peak bounds and release intervals, plus optional voice
caps for one-shot density. `balance_review.json` records per-variant reviewed
levels as maximum 100ms RMS at the reference distance (center pan, isolated
source before concurrent voice budgets), not a claim of psychoacoustic LUFS
or subjective mastering. Gains are explicitly authored in audio.lua, not
automatic normalization at playback. Master .70 with sum of named group peak
budgets 1.25 gives conservative all-group .875 peak bound. 49 unique decoded
recordings and 18 layered variants fit the 16MiB PCM budget. User's no-synth
constraint preserved; new recording license explicitly verified CC0.
