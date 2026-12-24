-- Simulation clock is fixed-step. Tone channels are multipliers of client.lua noon lighting.
-- Day phase 0 midnight, 0.25 dawn, 0.5 noon, 0.75 dusk; weather times are simulation seconds.
-- Rain is normalized precipitation intensity; wind is a fraction of maximum authored mesh bend.
local function tone(direct,ambient,sky,ground,fog,clear,density,sight)
 return {direct=direct,ambient=ambient,sky=sky,ground=ground,fog_color=fog,clear=clear,
         fog_density=density,sight=sight}
end
local same={1,1,1}
local noon=tone(same,same,same,same,same,same,1,1)
-- Moonlit gameplay must remain distinguishable from unexplored fog of war.
local night=tone({.16,.22,.38},{.46,.52,.70},{.50,.62,.90},{.36,.41,.58},
                 {.40,.48,.75},{.35,.42,.70},1.42,.65)
local dawn=tone({.55,.29,.12},{.50,.49,.59},{.54,.56,.81},{.44,.36,.25},
                {1.24,.91,.85},{1.25,.84,.82},1.6,.83)
local dusk=tone({.65,.37,.22},{.60,.56,.68},{.62,.55,.80},{.53,.39,.30},
                {1.15,.85,.96},{1.04,.68,.92},1.5,.80)
local morning=tone({.84,.77,.71},{.83,.89,.98},{.90,.96,1.05},{.90,.81,.70},
                   {1.03,1.01,1.07},{1.04,.96,.96},1.14,.96)
local afternoon=tone({.97,.91,.80},{.95,.96,.95},{.95,.97,1},{1.05,.96,.80},
                     {1.06,1.03,1},{1.12,1.03,.96},1.05,1)
local function day(phase,azimuth,elevation,night,light)
 light={direct=light.direct,ambient=light.ambient,sky=light.sky,ground=light.ground,
  fog_color=light.fog_color,clear=light.clear,fog_density=light.fog_density,sight=light.sight}
 light.phase=phase;light.azimuth=azimuth;light.elevation=elevation;light.night=night;return light
end
local function weather(name,weight,minimum,maximum,wind,rain,light)
 light={direct=light.direct,ambient=light.ambient,sky=light.sky,ground=light.ground,
  fog_color=light.fog_color,clear=light.clear,fog_density=light.fog_density,sight=light.sight}
 light.name=name;light.weight=weight;light.duration_min=minimum;light.duration_max=maximum
 light.wind=wind;light.rain=rain;return light
end
environment_config{
 day_seconds=1200,initial_phase=.5,transition_seconds=12,seed=602914,sight_steps=16,
 wind_direction={.88,.47},
 day={
  day(0,-2.62,.58,1,night),day(.17,-1.80,.24,1,night),day(.25,-1.14,.12,.48,dawn),
  day(.36,-.35,.49,0,morning),
  -- Same incoming unit direction as the initial authored client sun quaternion.
  day(.5,.7046550084468366,.8663681125046123,0,noon),
  day(.65,1.58,.66,0,afternoon),day(.77,2.38,.13,.55,dusk),day(.85,2.88,.30,1,night)
 },
 initial_weather=1,
 weather={
  weather("Clear",42,180,300,.52,0,noon),
  weather("Overcast",25,90,160,.64,0,tone({.54,.60,.69},{.86,.94,1.06},{.77,.86,.96},{.68,.74,.80},
     {1.07,1.16,1.23},{.78,.88,1.03},1.55,.92)),
  weather("Rain",20,80,150,.82,.62,tone({.48,.55,.65},{.95,1,1.10},{.75,.84,1},{.70,.78,.85},
     {1.18,1.25,1.32},{.65,.76,.9},2.0,.79)),
  weather("Storm",7,45,95,1,.95,tone({.26,.34,.48},{.80,.89,1.05},{.60,.72,.92},{.60,.68,.82},
     {1.18,1.28,1.45},{.44,.55,.74},3.2,.66)),
  weather("Mist",6,60,130,.26,0,tone({.65,.68,.73},{.82,.88,.94},{.74,.81,.94},{.65,.69,.76},
     {1.30,1.37,1.44},{.88,.95,1.08},4.4,.70))
 },
 -- Optional map climate, keyed by explicit geometry contract version.
 -- Wooded riverlands v4 have longer mist/rain and shorter clear intervals.
 -- Entries correspond to the existing weather array; no duplicate tones.
 map_climates={
  {generation_version=4,weather={
   {weight=25,duration_min=110,duration_max=210},
   {weight=24,duration_min=80,duration_max=150},
   {weight=30,duration_min=110,duration_max=200},
   {weight=7,duration_min=45,duration_max=95},
   {weight=14,duration_min=90,duration_max=170}
  }}
 },
 rain_fx={cells_per_axis=24,drops_per_cell=4,cell_metres=4,height_metres=36,base_y_offset=-6,fall_speed=18,
  wind_speed=8,length=.75,width=.025,opacity=.30,colour={.48,.70,.90}}
}
