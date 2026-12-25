# Ground transfer action/renderer binding (read-only design, 25 Dec)

**Status:** source-only. Motion art candidate has exact native contact and
idle endpoints but remaining right tool/body/cuff fit and old clothes
segmentation defects. Do not bind these clips in production until compatible
tool support/hold or explicit real holster/release pose and cloth clearance
pass. No code change in this note.

## Distinguish real ground transfer from existing warehouse work

Current ActorActionSample (simulation/actors/action_sample.hpp/.cpp)
has generic PICKUP/DROP from LogisticsTask LOADING/DELIVERING. Existing
map_pose_action selects skin.handle_clip, with windup
action_pose_progress(...)*handle_clip_seconds; it intentionally maps
first work period only to contact and handles repeats. The new actions are
finite reach/contact/recovery, not the old chest/warehouse clip. Current
manual execute_pickup_stack/drop_stack are immediate authority transactions
and do not have a pre-contact actor action timeline; cannot play a pickup
reach after transaction and pretend the hand met still-existing ground ore.

- Add explicit distinct ground pickup/drop action kinds (and similarly
  actual ground extraction/stow only as needed). Preserve legacy kinds,
  timing, clips, old network behavior. Reuse shared ActorActionSample
  and observation rather than a second UI animation state machine.
  Extend validation of action kind/flags and only enable in opt-in
  physical profile after actual timed action transaction implemented.
- Ground transfer is one authoritative native task with real destination
  endpoint, ground stable identity/revisions, requested quantity, support
  policy, actual aligned stance/target pose, phase/time and commit.
  Order admission does not mutate inventory. At actual allowed contact
  (tick from authored shared authority duration/contact policy), revalidate
  live actor, ground identity/revision, destination, support, quantity and
  reach; call existing exact atomic pickup/drop once. On failed contact
  leave both records unchanged, finish/cancel/retry according to actual
  reason. Worker extraction into ground is separate canonical commit.
  Hold stance through recovery; only then resume travel. Stop before/after
  contact preserves real quantities and never invents rollback.
- Timing uses existing native elapsed/phase/commit observations. Don't add
  a renderer/SFX-specific timer or independently copied task. Dedicated
  server must not load rig frames: authoritative reach/recovery durations
  authored in shared capability/policy; client visual action binding points
  to real rig clip index and exact contact frame. Resolve once and validate
  finite authored clip/contact and valid nonloop range against actual
  AssetServer RigData. Convert clip frame marker t_contact=frame/rate,
  T=(frame_count-1)/rate (not generic looping duration). Current native
  clip_sample(...,loop=false) clamps to inclusive endpoint. Map normalized
  authoritative **whole action** phase piecewise to visual pre-/post-contact
  ranges with explicit committed contact sample exactly t_contact. Visual
  rate may retime to native simulation interval; no authority derived from
  renderer events. For failed contact use a legitimate recovery without
  inventing pickup or hiding stack. DO NOT reuse legacy repeated work
  action_pose_progress formula for finite recovery.
- Author bindings by action and actual grip/support profile, not by race,
  clip number in code, item name or a generic all-actor fallback. Extend
  existing VisualActorRig/resolved ActorSkinAsset named binding data
  (no new separate asset server). Stable action key, grip slot binding
  resolved to ordinal, compatible tool/support configuration, clip and
  contact-frame/finite duration validated. Existing wearables keyed by
  (slot,resource) stay authoritative via ledger_slot →
  inventory_slot_resource and existing material/LOD. No legacy chest
  cargo for slot-only actors; private bag contents stay invisible.
- The contact tick must not be overridden by movement interpolation:
  advance_pose currently selects walk when distance>0, sets face via
  shortest turn and disables blending on committed stationary action.
  Explicit authoritative ground-action stationary/aligned state clears
  residual visual movement during contact/recovery and sets nonloop player
  sample from actual phase. Don't snap/teleport authority or blend another
  palette across exact contact. Ground event triggers sound from actual
  commit once, not from authored contact playback alone.

## Alignment and target retirement

Art uses actor-relative *off-axis* left-forward anchor and scale1 flat stance,
with ground model orientation/placement supplied by actual GroundStack.
Current actor_action_observe samples direct target vector from live entity
Transform; this is insufficient if ground is retired at successful pickup,
and simply looking straight toward target gives hand offset error.

- Author reach anchor/required aligned action frame in shared physical
  capability data; authority uses actual ground world position, orientation
  and terrain, computes legal root approach and orientation before action.
  Need root+body yaw that transforms authored grip anchor into actual
  ground model transform (yaw relative to ground orientation), not a
  renderer-only aim at center. Unit scale & slope must match validated
  contact model: candidate scale1 flat only; fail unsupported or author
  parametric fit/terrain-safe variant. Existing GroundStackView exposes
  x/y/z, no rotation; use actual ECS Transform orientation (even default
  identity) as authority for ground model, don't add duplicate visual pose.
  If ground orientation not authored/recoverable, gate exact supported
  alignment rather than fabricate per-actor yaw or rotate ground at contact.
- Native task/commit observation carries actual aligned target pose/world
  location needed for authority, including committed final target before
  inventory transaction may retire ground identity. Extend existing
  MatchActorFrame prequeue/commit observation for the explicit ground
  action; retain sampled pose/face and action elapsed/commit after target
  despawn, not dereference retired entity or infer from destination stock.
  Store just shared task/observation data, no duplicate durable inventory
  amount or renderer tracker. Local actor mapping reads same observation.
  Remote permitted only after ECSDB/wire gate: project visible sanitized
  action kind/phase/facing and allowed slot appearances, not private
  ground target identity/coords or nested bag content. Authoritative
  ground visible entity row separate and fog-gated.

## Actual ground renderer and validation

- Current GroundStack ledger ECS entity is ownerless resource PrefabRef +
  actual canonical quantity, and inventory_ground_stack_view validates
  actual state. No current client renderer/picking registry for GroundStack.
  Add generic bounded read/dirty ECS view of canonical ground entities
  (including unique items through existing ground view), not scan inventories
  or create decorative duplicate. Key presentation proxy by actual entity
  generation + stable identity, use authored typed ground mesh/material/LOD
  binding keyed by resource/prefab, AssetServer loader validation + existing
  scene Transform/visibility/render/picking. Update real quantity/pose on
  committed revisions, retire exactly when underlying actual entity removed;
  split/partial pickup keeps remaining source visible. Apply actual fog
  and authorization before projection/picking/details; no hidden resources
  read/visible. For multi-unit quantity, authored bounded visible geometry
  tiers later, not one fake mesh per hidden unit.
- Actual picked commodity in allowed grip is one real wearable through
  existing slot projection; bag continues independent exact item, contents
  hidden. Ground entity and grip appearance swap only on actual native
  transaction (partial source may remain), not script that forces visibility
  on a timeline. Show matching source/held geometry at contact; no extra
  chest bundle or late ore ghost. Real pickup/drop clips must remain
  incompatible until remaining right tool/forearm/cuff and segmented
  clothing fit resolved; real holster/release if support rules require,
  no rendering deception.
- Regression: authored binding wrong slot/rig/frame/action rejected; exact
  old legacy behavior; actual contact sample survives last ground entity
  retirement; failed/stale pickup, competing pickup, Stop before/after,
  source partial retained, wrong support/pose/terrain/scale fail closed,
  valid actual pickup/drop exact once and actual sound event. Native clip
  sampling/contact + exact root alignment and no residual walk; actual
  client SDL/OpenGL own ground/drop/partial/fog visibility, one grip mesh
  no legacy chest, bag content invisible, actual all rigs/actions/LOD
  clearance screenshots. Save/reload mid-action and authenticated
  network only after explicit physical gate updated. No owner GPU
  unattended; preserve capped 60 FPS and thermal policy.

## Verified local ground rendering 25 December 13:11
Canonical local ground query and typed ground_models mapping implemented. Actual software GL fixture used native bag/ore assets, fog hide/reveal, actual partial/full stack pickup, exact same unique entity picked and alive, real native LOD0/1/2/0, missing/duplicate mapping failure. Root combined25 native + ground GL1/1 + legacy actual gameplay/menu/inventory GL3/3. Actual rendered neutral-background asset fixtures only; world art, interaction, physical clips, alignment and remote support remain gated.
