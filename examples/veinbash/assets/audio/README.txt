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
warehouse pickup/drop, and depletion recordings. Current footfalls are based
on distance actually moved, not key presses, and use the provided gravel
variants (no distinct authored grass/mud sound yet). Work sounds correspond
to committed inventory extraction and transfer, not physical collision
forces or actual skeletal contact. A bounded ECS emitter pool, shared
AssetServer WAV decoder, positional attenuation, master gain and mixer
run in the client. Forest and recorded rain ambience are quiet spatial loops; no acoustic
reflection/occlusion or material-specific footsteps are claimed. No user-speaker test was run;
native offline mix and waveform/loop metrics are the QA evidence.


Climate and ambience: only owner-supplied recordings, never generated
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
