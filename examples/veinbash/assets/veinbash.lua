-- Original Veinbash scenario. Content schema v2, no renderer-specific fields.
local columns, rows, cell_size = 40, 32, 2
local costs = {}
for i=1,columns*rows do costs[i]=1 end
-- Ancient collapsed wall with three traversable breaches.
for z=3,28 do
 if not ((z>=7 and z<=10) or (z>=15 and z<=18) or (z>=24 and z<=26)) then
  costs[20 + z*columns]=0
  if z%3==0 then costs[21 + z*columns]=0 end
 end
end
-- Impassable cliff debris on both margins, with high-cost rubble on approaches.
for x=0,columns-1 do
 if x%5<3 then costs[1+x]=0; costs[1+x+(rows-1)*columns]=0 end
end
for z=4,27 do
 if z%4==0 then costs[7+z*columns]=0; costs[34+z*columns]=0 end
end
for z=12,23 do for x=17,23 do
 local i=1+x+z*columns
 if costs[i]~=0 and (x+z)%4==0 then costs[i]=2 end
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
  {id="hearth",name="Cinder Hearth",mesh="models/hearth.mesh",hp=780,width=6,depth=6}
 },
 map={
  columns=columns,rows=rows,cell_size=cell_size,costs=costs,
  starts={
   {id="west_basin",building="hearth",x=-23,z=8},
   {id="east_rise",building="hearth",x=23,z=-8}
  }
 }
}
