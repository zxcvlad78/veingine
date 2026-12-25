# Opt-in anchored armor, local native authority

The item prefab declares **metadata**, not a duplicated persistent armor
component: `armor_profile={key="coat"}`. It must be an actual unique
`instance_item` with valid item mass and `durability={current,maximum}`.
The exact item's existing Durability and ItemLocation are the only mutable
armor condition/ownership state. Ordinary commodity stock is not protection.

An optional authored match block `armor={budget_kib=..., profiles={...}}`
requires a typed damage catalog. Each profile has a stable key, v2 anatomy
component key, equipment slot key, anchor region key, layer order, covered
region fractions and type responses. See the native armor_anatomy fixture.
Lower layer ordinal is outermost. Identical order across simultaneously
worn slots covering the same region is ambiguous and rejected. Alternatives
in one slot can share layer order. Unknown component/region/type/item profile,
unsupported attachment, commodity armor, duplicate coverage/type and invalid
coefficients fail before deployment.

**Attachment is not coverage.** Two authored fittings are admitted:

- An independent slot and a permanent anchor whose complete parent chain
  cannot detach (also supported by the legacy inventory).
- A physical-inventory slot whose exact v2 anatomy rule owns the specified
  anchor and whose anchor or ancestor can detach. The slot's actual item
  uses the same previously admitted ground-custody transaction as any other
  attached object; no support/replacement item is admitted as ordinary armor.

Any other relationship fails at cold match creation. A torso-anchored coat
can cover a distal arm without being born torn, automatically disappearing,
or having its condition changed when that arm is already absent. A broken
item remains worn with zero protection until its actual attachment is lost.
A cut of a detachable anchor or its ancestor publishes the exact worn item
at the authoritative terrain/bridge contact, including its resulting
condition and any real contents. This is not a projectile or a tear mesh:
localized garment deformation and physically plausible flight/landing
remain separate presentation and simulation work.

Each actual sorted typed impact chooses one present anatomical region. For
each typed incident term, each worn layer attenuates only that region
according to authored coverage and attenuation fractions and its staged
remaining durability divided by maximum. Incident absorption is capped by
remaining durability / authored positive wear coefficient; the latter is
durability units per absorbed damage-equivalent unit. The residual continues
to the next layer and then the existing typed vitality/tissue/joint and
fluid-release resolver. These are gameplay damage-equivalent units, not
physical Joules or geometric hit points. Partial coverage is a deterministic
fractional model, not a sampled collision point.

Within an impact, term wear is accumulated against the remaining capacity.
Round positive accumulated wear upward once per actual impact to the
existing integer Durability resolution, not once per term. There is no
hidden fractional persistence or schema change. Next sorted impact sees the
new staged condition and the staged anatomy anchor state; a newly detached
anchor cannot protect another region even before the custody transaction
commits. Zero remaining confers zero protection. Legacy scalar
damage retains its explicit prior behavior (no fabricated type or armor rule).

Only one bounded owner-thread target plan exists; cold fittings resolve
stable region/type/slot metadata and allocate staging capacity from actual
eligible equipment slots, not actor population. No allocation or string
lookup at impact time. All worn identity, owner, container, exact reservation,
current/max and target anatomy checks precede publication; after fallible
route retirement the item write pointers are revalidated. Physical movement
of native ECS composition is staged first, including any private ground
closure. Anatomy commit updates existing slot reservations/payload and
exact ground custody nonstructurally; the ledger then publishes the already
validated Durability values, before any observer can read that ground
revision, and combat alone writes global vitality. Blood receives the same transmitted typed effect and its
existing tick-level pending commit remains unchanged. Failed preflight
aborts scratch; no partial wear is written. Save/restore already encodes the
same item identity/condition and anatomy; no parallel armor save format.

When native locomotion is enabled, both direct and staged worn durability
writes use the same ledger invalidation hook; the derived effective speed
cache is dirtied only on a real condition change. Wear preflight is read-only.
Protocol v14 does not project exact individual armor condition, so the
dedicated listener independently refuses opt-in armor or physical inventory
matches before READY. The ordinary
unprofiled network path and explicit locomotion refusal remain unchanged.
