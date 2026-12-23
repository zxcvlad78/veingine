-- User-provided samples, offline converted to PCM; provenance in audio/wav.
-- No synthesized category defaults: an unlisted resource has no authored clip.
local function clips(...)
 local result={}
 for i,name in ipairs({...}) do result[i]="audio/wav/"..name..".wav" end
 return result
end
return {
 version=1,sample_rate=48000,max_voices=32,scratch_frames=1024,pcm_budget_mib=16,
 master=.58,stride_m=.64,
 -- Only owner-provided recordings. Actual forest mesh groups anchor
 -- the spatial day and night recordings. Rain dampens forest ambience;
 -- real heavy rain and general bad-weather recordings follow rain intensity.
 -- Owner-recorded foliage follows wind; small waterfall recording is
 -- spatially anchored to the actual wet terrain, not screen coordinates.
 ambience={
  {kind="objects",driver="normal",meshes={"models/forest_spruce.mesh","models/forest_pine.mesh","models/forest_shrub.mesh"},
   day_clip="audio/wav/forest_morning.wav",night_clip="audio/wav/forest_ambience.wav",
   cluster_m=16,max_sources=3,height_m=2,reference_distance=22,max_distance=85,
   day_gain=.68,night_gain=.72,rain_mask=.6,wind_boost=.1,smooth_seconds=1.2},
  {kind="terrain",driver="rain",day_clip="audio/wav/rain_heavy_recorded.wav",night_clip="audio/wav/rain_heavy_recorded.wav",
   cluster_m=24,max_sources=2,height_m=.3,reference_distance=22,max_distance=90,
   day_gain=.68,night_gain=.68,rain_mask=0,wind_boost=0,smooth_seconds=1.5},
  {kind="terrain",driver="rain",day_clip="audio/wav/bad_weather_recorded.wav",night_clip="audio/wav/bad_weather_recorded.wav",
   cluster_m=32,max_sources=1,height_m=1,reference_distance=22,max_distance=90,
   day_gain=.26,night_gain=.26,rain_mask=0,wind_boost=.1,smooth_seconds=2.0},
  {kind="objects",driver="wind",meshes={"models/forest_spruce.mesh","models/forest_pine.mesh","models/forest_shrub.mesh"},
   day_clip="audio/wav/foliage_rustle_recorded.wav",night_clip="audio/wav/foliage_rustle_recorded.wav",
   cluster_m=16,max_sources=2,height_m=2.8,reference_distance=18,max_distance=65,
   day_gain=.58,night_gain=.58,rain_mask=.2,wind_boost=0,smooth_seconds=1.1},
  {kind="water",driver="normal",day_clip="audio/wav/small_waterfall_recorded.wav",night_clip="audio/wav/small_waterfall_recorded.wav",
   cluster_m=12,max_sources=2,height_m=0,reference_distance=10,max_distance=55,
   day_gain=.46,night_gain=.46,rain_mask=.1,wind_boost=0,smooth_seconds=1.2}
 },
 -- Surface names resolve actual authored path/bridge cells, not movement state.
 -- No catch-all surface default in this scenario: each is a selected recording or foley blend.
 events={
  {event="footstep_path",gain=.56,reference_distance=14,max_distance=60,clips=clips(
   "gravel_footstep_0","gravel_footstep_1","gravel_footstep_2","gravel_footstep_3","gravel_footstep_5",
   "gravel_footstep_7","gravel_footstep_8","gravel_footstep_9","gravel_footstep_10")},
  {event="footstep_ground",gain=.52,reference_distance=14,max_distance=60,clips=clips(
   "ground_step_0","ground_step_1","ground_step_2","ground_step_3")},
  {event="footstep_bridge",gain=.54,reference_distance=14,max_distance=60,clips=clips(
   "bridge_step_0","bridge_step_1","bridge_step_2")},
  {event="extract",key="timber",gain=.85,reference_distance=16,max_distance=65,clips=clips("axe_chip_0","axe_chip_1")},
  {event="extract",key="iron",gain=.74,reference_distance=16,max_distance=65,clips=clips("ore_pick_0","ore_pick_1")},
  {event="extract",key="stone",gain=.70,reference_distance=16,max_distance=65,clips=clips("stone_pick_0","stone_pick_1")},
  {event="extract",key="fiber",gain=.48,reference_distance=12,max_distance=45,clips=clips("fiber_handle_0","fiber_handle_1")},
  {event="pickup",key="timber",gain=.66,reference_distance=14,max_distance=60,clips=clips("wood_pickup_0")},
  {event="drop",key="timber",gain=.78,reference_distance=14,max_distance=60,clips=clips("wood_drop_0","wood_drop_1")},
  {event="pickup",key="plank",gain=.62,reference_distance=14,max_distance=60,clips=clips("wood_pickup_0")},
  {event="drop",key="plank",gain=.72,reference_distance=14,max_distance=60,clips=clips("wood_drop_0","wood_drop_1")},
  -- Ore is unprocessed stone, not a finished piece of metal.
  {event="pickup",key="iron",gain=.65,reference_distance=14,max_distance=60,clips=clips("mineral_handle_0")},
  {event="drop",key="iron",gain=.69,reference_distance=14,max_distance=60,clips=clips("mineral_drop_0","mineral_drop_1")},
  {event="pickup",key="stone",gain=.62,reference_distance=14,max_distance=60,clips=clips("mineral_handle_0")},
  {event="drop",key="stone",gain=.65,reference_distance=14,max_distance=60,clips=clips("mineral_drop_0","mineral_drop_1")},
  {event="pickup",key="iron_ingot",gain=.55,reference_distance=14,max_distance=60,clips=clips("iron_impact_muffled_1")},
  {event="drop",key="iron_ingot",gain=.66,reference_distance=14,max_distance=60,clips=clips("iron_impact_resonant")},
  {event="pickup",key="fiber",gain=.44,reference_distance=12,max_distance=45,clips=clips("fiber_handle_0","fiber_handle_1")},
  {event="drop",key="fiber",gain=.38,reference_distance=12,max_distance=45,clips=clips("fiber_handle_0","fiber_handle_1")},
  -- Final resource exhaustion only; do not make a stone shatter on every cargo drop.
  {event="depleted",key="timber",gain=.88,reference_distance=18,max_distance=78,clips=clips("wood_brake_0")},
  {event="depleted",key="iron",gain=.80,reference_distance=18,max_distance=78,clips=clips("stone_broke","stone_crumbled_0")},
  {event="depleted",key="stone",gain=.85,reference_distance=18,max_distance=78,clips=clips("stone_crumbled_0","stone_broke")}
 }
}
