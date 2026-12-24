-- Local capacity in damage-equivalent units; hit and attack weights authored.
-- A depleted region can reduce attack output without reducing vitality twice.
data.anatomy_budget_kib=128
data.anatomies={
 {component="scarred.human",parts={
  {field="head",capacity=26,hit_weight=1,attack_weight=1},
  {field="torso",capacity=40,hit_weight=4,attack_weight=2},
  {field="left_arm",capacity=12,hit_weight=2,attack_weight=3,loss={threshold=.15,slots={}},
   supports={{slot="left_arm_support",resource="ashwood_left_armature",floor=.85}},
   replacements={{slot="left_arm_support",resource="ashwood_left_prosthesis",floor=.70}}},
  {field="right_arm",capacity=12,hit_weight=2,attack_weight=4,loss={threshold=.15,slots={"held"}},
   supports={{slot="right_arm_support",resource="ashwood_right_armature",floor=.85}},
   replacements={{slot="right_arm_support",resource="ashwood_right_prosthesis",floor=.70}}},
  {field="left_leg",capacity=24,hit_weight=2,attack_weight=1,loss={threshold=0,slots={}}},
  {field="right_leg",capacity=24,hit_weight=2,attack_weight=1,loss={threshold=0,slots={}}}}},
 {component="scarred.canid",parts={
  {field="muzzle",capacity=16,hit_weight=2,attack_weight=5},
  {field="torso",capacity=28,hit_weight=4,attack_weight=2},
  {field="left_foreleg",capacity=18,hit_weight=1.5,attack_weight=1,loss={threshold=0,slots={}}},
  {field="right_foreleg",capacity=18,hit_weight=1.5,attack_weight=1,loss={threshold=0,slots={}}},
  {field="left_hindleg",capacity=19,hit_weight=1.5,attack_weight=.5,loss={threshold=0,slots={}}},
  {field="right_hindleg",capacity=19,hit_weight=1.5,attack_weight=.5,loss={threshold=0,slots={}}},
  {field="tail",capacity=14,hit_weight=.7,attack_weight=.2}}}
}
