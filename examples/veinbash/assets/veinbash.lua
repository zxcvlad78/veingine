-- Original Veinbash scenario. Content schema v2, no renderer-specific fields.
-- Scenario dimensions and world-space obstacle authoring (metres).
local columns, rows, cell_size = 72, 56, 2
local costs={}
for i=1,columns*rows do costs[i]=1 end
local function cell(wx,wz)
 local x=math.floor(wx/cell_size+columns*.5)
 local z=math.floor(wz/cell_size+rows*.5)
 if x>=0 and x<columns and z>=0 and z<rows then return 1+x+z*columns end
end
local function block(wx,wz,cost)
 local i=cell(wx,wz)
 if i and costs[i]~=0 then costs[i]=cost end
end
-- Ancient collapsed wall with three traversable breaches.
for z=3,28 do
 if not ((z>=7 and z<=10) or (z>=15 and z<=18) or (z>=24 and z<=26)) then
  local wz=-31+2*z
  block(-1,wz,0)
  if z%3==0 then block(1,wz,0) end
 end
end
-- Sparse debris on both sides of the old basin road.
for z=4,27 do
 if z%4==0 then block(-27,-31+2*z,0);block(27,-31+2*z,0) end
end
for z=12,23 do for x=17,23 do
 if (x+z)%4==0 then block(-39+x*2,-31+z*2,2) end
end end
-- Authored world elevations in metres at shared vertices. Broad ridges and
-- basins; smooth transition around settlement platforms. No renderer-only hills.
local hills={
 {x=-14,z=-15,rx=25,rz=20,h=3.0},
 {x=2,z=6,rx=21,rz=25,h=4.8},
 {x=26,z=18,rx=24,rz=19,h=2.8},
 {x=-34,z=-6,rx=16,rz=19,h=-1.7},
 {x=33,z=-25,rx=22,rz=14,h=2.3},
 {x=-5,z=29,rx=22,rz=12,h=2.0},
 {x=-53,z=22,rx=24,rz=28,h=4.5},
 {x=51,z=13,rx=26,rz=25,h=3.0},
 {x=-42,z=-33,rx=29,rz=19,h=4.2},
 {x=17,z=47,rx=36,rz=22,h=3.5},
 {x=16,z=-45,rx=40,rz=21,h=2.8}
}
local starts_height={{x=-23,z=8,h=-.65},{x=23,z=-8,h=.6}}
local heights={}
for z=0,rows do for x=0,columns do
 local wx=(x-columns*.5)*cell_size
 local wz=(z-rows*.5)*cell_size
 local h=-.7
 for _,b in ipairs(hills) do
  local q=((wx-b.x)/b.rx)^2+((wz-b.z)/b.rz)^2
  if q<1 then h=h+b.h*(1-q)^2 end
 end
 for _,site in ipairs(starts_height) do
  local r=math.sqrt((wx-site.x)^2+(wz-site.z)^2)
  local t=math.max(0,math.min(1,(r-7)/7))
  t=t*t*(3-2*t)
  h=site.h+(h-site.h)*t
 end
 heights[#heights+1]=h
end end
return {
 version=2,
 resources={
  {id="timber",name="Timber",unit_mass=4.8},
  {id="stone",name="Darkstone",unit_mass=12},
  {id="iron",name="Iron ore",unit_mass=7.8},
  {id="axe",name="Wood axe",unit_mass=1.6},
  {id="pickaxe",name="Pickaxe",unit_mass=3.1},
  {id="plank",name="Sawn plank",unit_mass=2.4},
  {id="iron_ingot",name="Iron ingot",unit_mass=10}
 },
 actors={
  {id="roadwarden",name="Roadwarden",mesh="models/roadwarden.mesh",hp=120,speed=3.0,radius=.55},
  {id="salvager",name="Salvager",mesh="models/salvager.mesh",hp=85,speed=3.5,radius=.45}
 },
 buildings={
  {id="hearth",name="Cinder Hearth",mesh="models/hearth.mesh",hp=780,width=6,depth=6,foundation_max_height_delta=.05}
 },
 map={
  columns=columns,rows=rows,cell_size=cell_size,costs=costs,heights=heights,max_gradient=.85,
  starts={
   {id="west_basin",building="hearth",x=-23,z=8},
   {id="east_rise",building="hearth",x=23,z=-8}
  }
 }
}
