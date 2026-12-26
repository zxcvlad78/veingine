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
},
shadow_resolution=1024, -- existing field, now resolution per atlas tile
shadow_bias=.0012,     -- provisional authored value for this atlas preset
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

The original normalized single-map bias .00065 visibly caused ground self-shadow
striping on this CSM preset. In an actual initial scene, .0012 reduced the
striping substantially; .0018 and .003 also reduced it but increase the risk
of detached contact shadows. This is a provisional authored value, not a
general physical correction; it must be calibrated for different slice fits,
resolutions and light angles. A slope/texel/world-aware bias remains future work.

Current CSM uses discrete depth-slice selection and tile-local PCF taps.
Different texel footprints/bias at slice transitions can still cause visible
edges; blending requires overlapping actual light volumes and its own render
and performance validation. No default activation until visual quality and
hardware budget have been accepted. Keep the existing 60 FPS foreground and
20 FPS background limits.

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
