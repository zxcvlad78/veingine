-- Recorded samples (owner supplied + approved CC0 field audio), converted to PCM.
-- No synthesized category defaults: an unlisted resource has no authored clip.
local function v(name,gain) return {path="audio/wav/"..name..".wav",gain=gain} end
local function clips(...) return {...} end
return {
 version=1,sample_rate=48000,max_voices=32,scratch_frames=1024,pcm_budget_mib=16,
 master=.70,stride_m=.64,gain_ramp_ms=5, -- short PCM dezipper, separate from seconds-long weather envelope
 -- Authored bus gains and conservative pre-master peak budgets. Four
 -- groups sum to 1.25; master .70 gives a maximum .875 before rounding.
 -- A quiet instance remains unaffected; clustered voices share headroom.
 groups={
  {id="ambience",gain=1,peak_budget=.38,release_seconds=.65},
  {id="footsteps",gain=.80,peak_budget=.25,release_seconds=.22,max_voices=6},
  {id="work",gain=.94,peak_budget=.38,release_seconds=.32,max_voices=10},
  {id="cargo",gain=.86,peak_budget=.24,release_seconds=.30,max_voices=5}
 },
 -- Real recordings only. Actual forest mesh groups anchor
 -- the spatial day and night recordings. Rain dampens forest ambience;
 -- real heavy rain and general bad-weather recordings follow rain intensity.
 -- Owner-provided foliage follows wind; real small-stream recording is
 -- spatially anchored to the actual wet terrain, not screen coordinates.
 ambience={
  {kind="objects",group="ambience",driver="normal",meshes={"models/forest_spruce.mesh","models/forest_pine.mesh","models/forest_shrub.mesh"},
   day_clip="audio/wav/forest_morning.wav",night_clip="audio/wav/forest_ambience.wav",
   cluster_m=16,max_sources=3,height_m=2,reference_distance=22,max_distance=85,
   day_gain=.84,night_gain=.90,rain_mask=.6,wind_boost=.1,smooth_seconds=1.2},
  {kind="terrain",group="ambience",driver="rain",day_clip="audio/wav/rain_heavy_recorded.wav",night_clip="audio/wav/rain_heavy_recorded.wav",
   cluster_m=24,max_sources=2,height_m=.3,reference_distance=22,max_distance=90,
   day_gain=.58,night_gain=.58,rain_mask=0,wind_boost=0,smooth_seconds=1.5},
  {kind="terrain",group="ambience",driver="rain",day_clip="audio/wav/bad_weather_recorded.wav",night_clip="audio/wav/bad_weather_recorded.wav",
   cluster_m=32,max_sources=1,height_m=1,reference_distance=22,max_distance=90,
   day_gain=.25,night_gain=.25,rain_mask=0,wind_boost=.1,smooth_seconds=2.0},
  {kind="objects",group="ambience",driver="wind",meshes={"models/forest_spruce.mesh","models/forest_pine.mesh","models/forest_shrub.mesh"},
   day_clip="audio/wav/foliage_rustle_recorded.wav",night_clip="audio/wav/foliage_rustle_recorded.wav",
   cluster_m=16,max_sources=2,height_m=2.8,reference_distance=18,max_distance=65,
   day_gain=.46,night_gain=.46,rain_mask=.2,wind_boost=0,smooth_seconds=1.1},
  {kind="water",group="ambience",driver="normal",day_clip="audio/wav/field_stream_recorded.wav",night_clip="audio/wav/field_stream_recorded.wav",
   cluster_m=12,max_sources=2,height_m=0,reference_distance=14,max_distance=60,
   day_gain=.50,night_gain=.50,rain_mask=.1,wind_boost=0,smooth_seconds=1.2}
 },
 -- Surface names resolve actual authored path/bridge cells, not movement state.
 -- No catch-all surface default in this scenario: each is a selected recording or foley blend.
 events={
  -- Calibrated against the manually reviewed recording (100ms RMS).
  {event="footstep_path",group="footsteps",gain=0.82,reference_distance=14,max_distance=60,clips=clips(v("gravel_footstep_0",0.73),v("gravel_footstep_1",0.57),v("gravel_footstep_2",0.48),v("gravel_footstep_3",0.83),v("gravel_footstep_5",0.99),v("gravel_footstep_7",0.53),v("gravel_footstep_8",0.66),v("gravel_footstep_9",0.58),v("gravel_footstep_10",0.77))},
  {event="footstep_ground",group="footsteps",gain=1.00,reference_distance=13,max_distance=55,clips=clips(v("ground_step_0",1.00),v("ground_step_1",0.94),v("ground_step_2",0.86),v("ground_step_3",0.89),v("field_grass_step_0",0.39),v("field_grass_step_1",0.42),v("field_grass_step_2",0.41),v("field_grass_step_3",0.42))},
  {event="footstep_bridge",group="footsteps",gain=1.00,reference_distance=14,max_distance=60,clips=clips(v("bridge_step_0",1.00),v("bridge_step_1",0.61),v("bridge_step_2",0.55),v("field_wood_step_0",0.82),v("field_wood_step_1",0.79),v("field_wood_step_2",0.46),v("field_wood_step_3",0.54))},
  {event="extract",key="timber",group="work",gain=0.82,reference_distance=16,max_distance=65,clips=clips(v("axe_chip_0",0.99),v("axe_chip_1",0.81))},
  {event="extract",key="iron",group="work",gain=0.94,reference_distance=16,max_distance=65,clips=clips(v("ore_pick_0",0.69),v("ore_pick_1",1.00))},
  {event="extract",key="stone",group="work",gain=0.96,reference_distance=16,max_distance=65,clips=clips(v("stone_pick_0",0.81),v("stone_pick_1",0.99))},
  {event="extract",key="fiber",group="work",gain=0.91,reference_distance=14,max_distance=50,clips=clips(v("fiber_handle_0",0.88),v("fiber_handle_1",0.99))},
  {event="pickup",key="timber",group="cargo",gain=0.52,reference_distance=14,max_distance=60,clips=clips(v("wood_pickup_0",0.99))},
  {event="drop",key="timber",group="cargo",gain=0.52,reference_distance=14,max_distance=60,clips=clips(v("wood_drop_0",0.99),v("wood_drop_1",0.77))},
  {event="pickup",key="plank",group="cargo",gain=0.49,reference_distance=14,max_distance=60,clips=clips(v("wood_pickup_0",0.99))},
  {event="drop",key="plank",group="cargo",gain=0.49,reference_distance=14,max_distance=60,clips=clips(v("wood_drop_0",0.99),v("wood_drop_1",0.77))},
  {event="pickup",key="iron",group="cargo",gain=0.94,reference_distance=14,max_distance=60,clips=clips(v("mineral_handle_0",1.00))},
  {event="drop",key="iron",group="cargo",gain=0.92,reference_distance=14,max_distance=60,clips=clips(v("mineral_drop_0",0.98),v("mineral_drop_1",1.00))},
  {event="pickup",key="stone",group="cargo",gain=0.94,reference_distance=14,max_distance=60,clips=clips(v("mineral_handle_0",1.00))},
  {event="drop",key="stone",group="cargo",gain=0.87,reference_distance=14,max_distance=60,clips=clips(v("mineral_drop_0",0.97),v("mineral_drop_1",1.00))},
  {event="pickup",key="iron_ingot",group="cargo",gain=0.45,reference_distance=14,max_distance=60,clips=clips(v("iron_impact_muffled_1",0.98))},
  {event="drop",key="iron_ingot",group="cargo",gain=0.38,reference_distance=14,max_distance=60,clips=clips(v("iron_impact_resonant",0.98))},
  {event="pickup",key="fiber",group="cargo",gain=0.88,reference_distance=13,max_distance=48,clips=clips(v("fiber_handle_0",0.89),v("fiber_handle_1",1.00))},
  {event="drop",key="fiber",group="cargo",gain=0.79,reference_distance=13,max_distance=48,clips=clips(v("fiber_handle_0",0.88),v("fiber_handle_1",0.99))},
  {event="depleted",key="timber",group="work",gain=0.62,reference_distance=18,max_distance=78,clips=clips(v("wood_brake_0",1.00))},
  {event="depleted",key="iron",group="work",gain=1.00,reference_distance=18,max_distance=78,clips=clips(v("stone_broke",0.69),v("stone_crumbled_0",1.00))},
  {event="depleted",key="stone",group="work",gain=1.00,reference_distance=18,max_distance=78,clips=clips(v("stone_crumbled_0",1.00),v("stone_broke",0.75))},
 }
}
