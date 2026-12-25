-- Existing real equipment loads exceed the first profile's locomotion limit.
-- The other worker remains mobile while real delivered goods change speed.
data.locomotion_budget_kib=128
data.locomotion_profiles={
 {id="overloaded",load_curve={{load=0,speed=1},{load=.2,speed=0},{load=1,speed=0}}},
 {id="carrier",load_curve={{load=0,speed=1},{load=1,speed=.65}}}
}
