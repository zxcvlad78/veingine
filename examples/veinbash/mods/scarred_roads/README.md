# Scarred Roads

Optional single-player rules for the aftermath of the Fall: even hardened
travellers suffer injuries long before their last breath. Existing human
Wardens/Salvagers and Ash Wolves opt in through separate ECS components.
Humans have six independent regions; wolves have seven, including separate
fore/hind limbs and tail. The native system never assumes a species, role,
region name or count.

Each region has normalized remaining function, initially 1, clamped to 0
when destroyed. A body part's authored capacity sets damage-equivalent
local tolerance; positive hit weights determine deterministic location
selection. Attack weights determine how much that region contributes to
outgoing attack force. Global vitality remains the existing Health value:
it measures survival, not a sum of part states. One real hit reduces global
vitality once and impairs a single local region. Simultaneous hits read all
attack factors before publication, preserving mutual strikes. The stable
attacker/target identities and saved fixed tick choose the region; aggregated
impacts from one actor in one fixed tick hit one region, not an unbounded
loop over arbitrary authored periods.

**No new native serialization or per-actor allocation.** The part fields are
ordinary custom ECSDB f32 state: 24 bytes for six human regions, 28 for seven
canid regions, with one shared cold resolved table per anatomy. The existing
portable save serializes exact named fields. Startup validates schema binding,
type/alignment, complete/unique region definitions, finite positive capacity
and weights, prefab membership and initial function. Save capture and candidate
restore reject missing/misplaced components or out-of-range values even with
a valid checksum. The author budget bounds resolved storage.

## Try it
Build the normal client, then use the author builder documented in
`../ashbound/README.md`, substituting `mods/scarred_roads`, a new output
directory, and a new package filename. Select **Scarred Roads** in the
singleplayer Mods menu. Original base game content and art are retained. Version 1.2.1 adds original
separately authored external brace assets.

The optional match role extension adds the authored anatomy layouts.
`anatomy.schema` holds normalized regional ECS state; `scenario.lua` selects
which actual prefabs include those components. The mod is author-time role
composition, not arbitrary additive live mod merging. Mods replacing the
same role still conflict. Existing non-opted-in sessions retain original
combat and exact schema/source fingerprint behavior.

## Physical armature supports

Version 1.1 adds separate left/right external wooden armatures. Craft them in
the Cinder Hearth from harvested timber and plant fiber. At the actual
warehouse access point, select the available armature and equip it on a
compatible human (ordinary equipment action). Each variant has exactly one
corresponding slot, so the existing item selector chooses it unambiguously.
Right-click its occupied inventory item to unequip; the physical item remains
held and can be re-equipped when idle. A wolf has no authored armature slot.

A support is an actual finite inventory reservation. The authored part binding
supplies a function floor of 0.85 only while that same resource is equipped
in the exact compatible slot. Healthy regions gain nothing. The biological
condition and global vitality remain unchanged; detaching the item instantly
removes its mechanical contribution. Save/load reconstructs the effect from
the same saved injury fields and normal inventory reservation, without a
second equipment state or serializer. This rule currently accepts identical
commodity support items (not individually worn/durable instances). It is an
external support apparatus, separate from the missing-region replacements below.

The author-time match extension declares allowed region support mappings as
`supports={{slot="left_arm_support",resource="ashwood_left_armature",floor=.85}}`.
Startup resolves the resource and slot once against the owning prefab's actual
equipment layout, rejects unknown/incompatible entries, duplicate slot/item
bindings, non-normalized floors and supports on regions with no attack effect, and accounts the shared table against the
same authored anatomy budget. A single physical reserved item cannot silently
support multiple regions.

## Real lost regions and replacements (1.2)

An optional authored `loss={threshold=.15,slots={"held"}}` declares when a
region is biologically missing and which ordinary equipment slots require it.
Crossing the threshold on an actual hit canonicalizes that region to zero.
There is no second missing-limb flag or automatic healing. A region with
loss disabled can still reach zero impaired function without amputation.
Other species and regions author their own thresholds and slot relationships.

When a region becomes missing, all its dependent ordinary reservations and
brace reservations are released atomically into the same actor's carried
inventory. Nothing is duplicated, deleted or silently transferred. The
existing equipment, transfer, unique-item equip, bootstrap, selector and
save-restore paths use one shared region/slot predicate; unaffected slots
remain normal. An anatomical support or replacement item is exclusive to
the explicit resolved compatible prefab/slot mappings. A brace is legal only
while its region remains present. A replacement is legal only when missing.
No replacement unlocks ordinary gear: explicit replacement sockets are
future capability data.

Craft left/right **Ashwood prostheses** in the hearth from actual timber and
fiber, then equip one at the owned warehouse access when the corresponding
arm is missing. The existing actual reservation restores a bounded 0.70
effective region function, not biological condition or global vitality.
Removing it removes the effect while the region stays missing. The item
remains finite stock and can be reinstalled. These are identical commodity
replacements with an exclusive actual occupied reservation; individualized
prosthesis durability/crafting is not claimed.

The regression fights an actual wolf until the human's right arm crosses
the authored threshold. Both the pickaxe and brace detach without losing
either item; torso gear remains equipped. The actor physically returns to
the hearth, crafts the replacement from previously harvested finite goods,
installs it through normal owner/distance/stock/slot checks, and deals an
actual restored-strength hit. A correct-CRC save containing stale brace
reservation on a missing region is rejected before publication. The valid
save restores exact missing condition and physical replacement reservation.

No replacement mesh, stump, limb hiding, wound healing, bleed/armor typing
or limb-specific locomotion is claimed in this slice. An actual lost region
is authoritative simulation state; the original visual body is unchanged
until its own compatible art is implemented. Active selected remote mods
remain explicitly unsupported. Earlier mod saves are not silently migrated
across the changed exact authored session fingerprint.

## Original fitted armatures (1.2.1)

The mod now carries its own explicit `assets.manifest` of 15 runtime assets:
12 native VSKM v2 skin meshes (left/right, two fitted human rigs, three
LODs each) and three shared 512² PBR atlas channels (albedo, normal,
packed AO/roughness/metallic). The author-time builder places these under
`mods/scarred_roads/assets/`, without modifying the base catalog or
maintaining duplicate base data. The existing typed AssetServer loads
the exact same compatible rig/mesh/material and existing ECS wearable
binding used for all equipment. Each armature is visible only with its
actual finite equipped reservation. Removing it or losing the supported
region hides its skin attachment; a missing-region prosthesis does not
reuse this brace mesh.

Editable original Blender source, offline author/export and validation
scripts are in `art/`; they are not packed. See `art/AUTHORING.md`.
The original brace art is fitted per rig against their different canonical
bind layouts rather than guessing by count. The art reference is WC3-like
readable silhouette with Kenshi grounded wood, leather and forged fittings.
No new amputation/stump/replacement art is claimed.

For authors: a mod-local `assets.manifest` lists canonical relative paths
under the mod's real `assets/` directory, one per line. Only explicitly
listed regular files are copied; paths must contain no traversal, symlinks,
duplicates or collisions with the base mod namespace. The generated
package keys are `mods/<key>/assets/<relative>`. Reference those keys in
the ordinary typed role files. Source art and author tools remain outside
the runtime manifest. Run the staging builder on stable local source
directories, not concurrently changing untrusted files.
