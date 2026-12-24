# Physical locomotion profiles (native first slice)

A prefab opts in through `locomotion_profile={key="..."}`. The match author
declares `locomotion_profiles` and an explicit `locomotion_budget_kib`.
A load curve contains ordered `{load,speed}` points; both values are
dimensionless [0,1]. It starts at (0,1), ends at load=1, and speed is
nonincreasing. A plateau specifies a comfortable fraction of the actual
hard capacity, after which the actor is overloaded. A curve requires a
real InventoryCapacity and InventoryLedger. Omitting the curve is allowed
for an explicitly locomotor-weighted v2 anatomy without inventory.
Neither policy increases or bypasses hard inventory capacity.

Effective speed is:

`Motion.speed * anatomy_locomotion_scale * load_curve(carried_kg/capacity_kg)`

Motion.speed is the actual native authored base, never overwritten.
The tissue/joint capability factor is used once, separately from the
actual burden. Worn items are already in the canonical ledger mass;
equipping does not add their mass again. The v2 locomotion weights are
authored per regional function. Present function is limited by tissue,
own joint and the actual parent chain. A severed ancestor makes biological
descendants absent, even when a replacement supports its cut boundary.
A compatible item supports its *actual* equipped slot; a unique support
must have real nonzero durability. Existing nonunique support semantics
remain unchanged. No general armor articulation/comfort or hand work
timing changes are included here.

The sole derived per-actor value is an optional native dense ECS
EffectiveMotion cache. Profile keys and curve data are immutable shared
authored inputs. A bounded generation-aware dirty queue coalesces successful
inventory/equipment/trauma commits, and flushes before movement and after
native match/immediate-command publication. No all-actor dirty scan,
per-actor heap allocation, duplicate mass or HP. Legacy prefabs have no
cache or dirty queue registration. Actual movement and route progress use
the same cached speed. Zero speed retains an authorized route without
running obstacle detours/retries; in-range hand work is independent.
The save codec claims the native cache but does not encode it: a restoring
candidate reconstructs from the actual body and ledger before movement.

This first slice is native-only. Protocol v13 does not carry effective
speed, and refuses a profiled authority before opening a listener. Legacy
network matches are unchanged. A future explicit protocol revision must
publish the authoritative visible speed and use it in client prediction;
do not infer it from local authored base speed. Durations for gathering,
construction and attacks, armor articulation and more complex physical
burden are separate authored work-capability slices.
