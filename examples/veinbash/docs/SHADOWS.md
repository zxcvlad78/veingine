# Optional cascaded directional shadows

The default `assets/client.lua` keeps the existing single shadow map. To opt in,
edit a **client view** asset (or a mod's selected SESSION_CLIENT source) by adding
one optional table to the existing `client_config{ ... }`:

```lua
shadow_cascades={
    target_distance_ratios={.65,1.4,2.1},
    caster_extension=24,
    margin=3,
    stabilize=true,
    receiver_plane={world_bias=.005,max_correction=.5},
    transition_fraction=.15, -- optional overlap; zero/absent is discrete
},
shadow_resolution=1024, -- existing field, now resolution per atlas tile
shadow_bias=.0012,     -- normalized fallback only if receiver_plane is absent
```

The example is a testable quality preset, not the default or a promise of
60 FPS. The ratios multiply the distance from the actual camera eye to its
target (world metres); they define the **far** depth of each slice. The first
slice starts at the camera near plane; beyond the last slice no directional
shadow is sampled. Supply 2–4 finite, positive, strictly increasing ratios
(survive float conversion). Each resulting depth must lie in the actual
camera near/far range at every used zoom; an invalid configuration or atlas
allocation fails with an error, never falls back to a silent quality setting.
`caster_extension` extrudes the receiver volume toward the light in metres;
`margin` is radial metres. Both are nonnegative authored values.
`stabilize` explicitly enables sub-texel snapping.

The existing `shadow_resolution`, `shadow_bias`, and `shadow_pcf` apply to each
tile. A three-tile 1024² atlas has a 3072×1024 depth texture; the existing
single 2048² map has 2048×2048. Actual GPU texture/viewport limits are checked
at creation. CPU scratch is bounded by the existing presentation ECS capacity
(unique casters across the atlas); the skinned budget remains per tile.
Weather and light direction come from the authoritative environment sample;
local and replicated rendering use the same camera-relative projection and
material/pose renderer. Legacy-only volume fields remain unchanged when the
optional table is absent. This is purely presentation, not a match rule or
network authority setting.

### Optional receiver-plane correction
The original normalized single-map bias .00065 visibly caused ground self-shadow
striping on this CSM preset. .0012 reduced it but higher normalized bias can
detach actual contact shadows and the same value represents different world
depth offsets in different tiles. The optional `receiver_plane` table selects
a physically scaled alternative. `world_bias` is a nonnegative distance along
the light depth axis in metres; `max_correction` is the maximum absolute
signed receiver-plane adjustment, also in metres, for each PCF tap. Both
fields are required if the table is present. The example uses 5 mm of base
bias and a bounded 0.5 m per-tap correction. These are authored test values,
not universal defaults. Zero correction means only world bias, not a return
to normalized bias. The old `shadow_bias` is unused in this optional mode.

The renderer transforms derivatives of actual interpolated world position
into each actual affine tile projection, computes that triangle's local
light-space depth gradient, then compares depth at the sampled texel center.
This includes the fractional center offset even with a hard one-tap shadow.
Physical distances are converted to normalized depth from the projection's
actual depth row. The gradient is taken from geometry, not normal-mapped
shading normals, and works for skinned/bent geometry. Grazing or degenerate
projected triangles fall back to the explicit world bias with zero correction;
the bound prevents arbitrary extrapolation at steep slopes. Nonfinite,
negative, non-affine or unrepresentable physical settings fail closed. No
receiver-plane setting changes saved/configured depth geometry or allocation.
Existing single-map and atlas normalized-bias paths remain unchanged when
the table is absent. Engine callers can also select receiver-plane comparison
on a single directional map.

### Optional cascade transition
The two neighboring tiles may have different world sizes per texel, causing
visible discontinuity even with physically scaled receiver bias. Optional
`transition_fraction` in [0, 0.5) defines a symmetric half-width around each
internal split, as a fraction of the smaller adjacent camera-depth interval.
Zero or absence preserves discrete selection and the old fitted depth maps.
For each nonzero transition both neighboring light projections include the
actual expanded camera slice and caster extrusion, using the same narrowed
depth bounds as the shader. Degenerate or overlapping transition bands after
float conversion are rejected, and there is no transition after the final
split. In the band only, smoothstep blends two independent visibility results
(including each tile's world-depth bias/receiver plane gradient and isolated
PCF taps); outside it only the selected tile participates. It does not blend
depth values or fetch across atlas boundaries.
Overlap expands caster volumes, reduces spatial texel density and can increase
geometry submissions and color cost. It is not a guarantee of identical
penumbra size, temporal stability, or equivalent hardware performance. The
example .15 value is opt-in and not a universal setting. No default activation
until visual quality and hardware budget have been accepted. Keep the existing
60 FPS foreground and 20 FPS background limits.

## Diagnostic captures
Existing client command on an isolated local test config with a deterministic
map, `--smoke --environment-smoke --map-seed 0 --map-generation 4
--environment-capture-prefix /tmp/veinbash-shadow/world --profile`, records day,
rain and night at authored minimum and maximum camera heights as well as
ordinary weather frames. Use an existing writable output parent and isolated
save/settings paths; do not run on the owner's GPU unattended. The diagnostic
checks completed atlas dimensions/counts and actual submission statistics;
`--profile` logs hardware/software GL timestamp measurements, not game FPS.
The replicated capture diagnostic uses the same completed-pass checks and keeps
the server as the sole source of weather.
