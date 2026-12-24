for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" then
  p.components["mobility.body"]={}
  p.components.locomotion_profile={key="gait"}
 end
end
data.prefabs[#data.prefabs+1]={id="gait_brace",components={identity={name="Gait brace"},item_mass={unit_mass=2},instance_item={},durability={current=100,maximum=100}}}
-- A finite nonblocking test deposit is in the first authored worker's actual
-- access range. It proves that immobile legs do not disable hand extraction.
data.prefabs[#data.prefabs+1]={id="gait_pile",components={identity={name="Gait test deposit"}}}
data.map.objects[#data.map.objects+1]={prefab="gait_pile",x=-31,z=15,yaw=0,scale=1,
 harvest={resource="fiber",quantity=20,work_ns=100000000,interact_range=4}}
