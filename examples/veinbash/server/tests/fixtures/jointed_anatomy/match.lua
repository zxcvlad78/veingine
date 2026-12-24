data.anatomy_budget_kib=128
local parts={
 {field="torso",capacity=40,hit_weight=1,attack_weight=2},
 {field="neck",parent="torso",capacity=10,hit_weight=1,attack_weight=1,joint={field="neck_joint",capacity=10,slots={}}},
 -- Deterministic native fatal boundary fixture: the vulnerable head is the
 -- overwhelming target weight, with a deliberately small tissue capacity.
 {field="head",parent="neck",capacity=1,hit_weight=1000000,attack_weight=1,
  joint={field="head_joint",capacity=10,slots={}},fatal_on_detach=true,fatal_on_function_loss=true}
}
for _,side in ipairs({"left","right"}) do
 local function segment(name,parent,weight,slots)
  parts[#parts+1]={field=side.."_"..name,parent=parent,capacity=12,hit_weight=1,attack_weight=weight,
   joint={field=side.."_"..name.."_joint",capacity=10,slots=slots or {}}}
 end
 segment("upper_arm","torso",1)
 segment("forearm",side.."_upper_arm",1)
 segment("hand",side.."_forearm",2,side=="right" and {"held"} or {})
 segment("thigh","torso",1)
 segment("shin",side.."_thigh",1)
 segment("foot",side.."_shin",1)
end
data.anatomies={{version=2,component="jointed.human",parts=parts}}
