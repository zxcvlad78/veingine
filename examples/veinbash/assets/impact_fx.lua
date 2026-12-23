-- Original authored contact bursts. Asset atlas is sRGB pigment + coverage;
-- dimensions, motion, lifetimes in metres/seconds and straight alpha.
-- Only a successful authoritative extraction can create these particles.
local function dust(tint,opacity,size,count)
 return {count=count,tile_first=1,tile_count=2,life={.36,.63},speed={.32,.90},rise={.20,.46},
  size=size,aspect=.84,gravity=-.05,drag=2.2,growth=1.35,spin=1.6,opacity=opacity,fade_in=.10,colour=tint}
end
local function debris(tile,tint,amount,size,speed)
 return {count=amount,tile_first=tile,tile_count=2,life={.30,.62},speed=speed,rise={.56,1.30},
  size=size,aspect=.68,gravity=4.8,drag=.3,growth=0,spin=9.0,opacity=.94,fade_in=0,colour=tint}
end
impact_fx {
 atlas="textures/vein_impact.tex",columns=4,rows=2,capacity=1024,
 effects={
  {resource="timber",height=.88,radius=.32,styles={
   dust({.74,.61,.42},.56,{.16,.27},3),
   debris(5,{1.0,.91,.72},8,{.08,.14},{.68,1.75})}},
  {resource="stone",height=.46,radius=.46,styles={
   dust({.70,.69,.62},.64,{.20,.31},4),
   debris(3,{.94,.97,.90},9,{.085,.15},{.85,1.95})}},
  {resource="iron",height=.48,radius=.46,styles={
   dust({.75,.58,.43},.61,{.19,.30},4),
   debris(3,{1.0,.75,.52},9,{.075,.145},{.82,1.92})}},
  {resource="fiber",height=.20,radius=.20,styles={
   debris(7,{.90,1.0,.75},6,{.08,.125},{.4,.86})}},
 }
}
