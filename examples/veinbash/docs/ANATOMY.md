# Jointed anatomical state (authoring grammar 2)

The existing Scarred Roads 1.4 bytes use grammar 1 (the original grammar
has no version field). They retain their explicit threshold-based loss and
old wardrobe presentation. The new grammar must declare `version=2` and
cannot use `loss` or reuse the old schema bytes. Mod/map source fingerprints
still identify exact authored inputs. Base entities without an anatomy
component remain unchanged.

A v2 anatomy is an acyclic forest of authored physical regions. There are
no native names or fixed count. Each region references one normalized tissue
condition (f32), has its own damage-equivalent capacity and weighted hit and
attack contribution, and optionally names a parent. A detachable region
has a `joint={field=...,capacity=...,slots={...}}` with a different normalized
mechanical connection to its parent. Fields must be exact distinct f32
properties of the same ECSDB component, with no extras or overlap. Parent
references resolve once to numeric part indices; cycles, unknown parents,
invalid defaults and fatal prefab defaults reject before publication.
A joint is not a second local HP value: it measures the physical connection,
while tissue condition measures local function. Tissue condition can reach
zero without detachment; a joint may reach zero with intact tissue.
Independent scalar Attack damage is tissue-only in grammar 2 until a typed
damage profile supplies explicit joint damage.

Effective region state is derived from the connection chain. A severed
joint whose parent is attached is a real cut boundary. Descendants of
a severed ancestor are absent from this body, even if their own mechanical
connection and tissue remain intact. Those original values are not copied,
cleared or converted into invented injury. Only the boundary may display
a stump or accept its compatible replacement; absent descendants cannot
receive phantom hits, caps, ordinary gear or replacements. Retained
ancestral dependencies invalidate actual equipped slots atomically; the
existing ledger releases reservations without deleting, dropping or
duplicating items. Actual physical ground pickup/drop location and item
section topology are separate future capabilities.

A region may explicitly be fatal when detached, or fatal when it loses all
function. These properties may apply to any authored anatomy, not just
human heads. The combat system retains sole ownership of global vitality
and the existing corpse lifecycle. For each sorted target batch it stages
the changed ECSDB payload in two bounded world scratch snapshots (not
per-actor storage), samples the remaining present regions deterministically,
validates fatal consequences and actual ledger release preflight, then
performs fallible route retirement before committing. A successful ledger
commit changes only existing reservations; no structural ECS mutation
occurs before the tissue/connection payload is published. Global vitality
is written once by combat, including zero on a fatal regional result.
A stale or failed plan is explicitly aborted.

Current v2 body sections can bind all authored regions, including retained
core portions; a missing mesh requires a directly detachable region. The
renderer suppresses absent descendants and renders a cap only at a direct
cut boundary. A v2 wearable section cannot reuse the old biological
visibility gate: it is rejected until the independent item section state
is implemented. This intentionally does not claim torn armor, ground
pickup, joint-specific movement, detached limb objects, or remote custom
anatomy projection. A full garment may remain an intact separate physical
item; its future geometry follows its own authored anchors and wear,
not whether a biological region is missing. Item instances and item
durability/coverage belong to the existing inventory/ECSDB authority.

The test-only jointed anatomy author fixture uses 15 independent tissues
and 14 explicit joints. It tests a disabled but still attached hand,
individual hand/foot loss and whole arm/leg loss, inherited slot release,
staged missing-region hit exclusion, failed owner preflight, fatal head
tissue injury through actual combat/corpse lifecycle, and exact portable
save state. An independently staged fatal neck detachment is aborted
rather than inventing a second global vitality writer.
