# ECS particles

The independent particles module owns presentation-only ECS state and fixed
tick simulation. It has no graphics, audio, game logic or resource-name
dispatch. Renderer3D still owns the validated ordered/culling sprite pass.
Use a presentation world, not the authoritative gameplay entity world.

## Lifecycle

1. Register scene components, then particles::register_components. The
   emitter requires local transform and EmitterState; Motion requires
   Lifetime and Visual. The defaults for an emitter are disabled.
2. Create a particles::System with the actual world, registered IDs and
   explicit max emitters, max particles and fixed-step nanoseconds. It
   reserves the exact native particle archetype and bounded scratch. The
   world owns entities and outlives the system.
3. Author Emitter on an entity alongside scene::Transform. Velocity min/max,
   acceleration, lifetime, interval, seed, width/height/growth, rotation/
   spin, atlas UV, linear RGB/straight alpha and fade fractions are data.
   Bind emitter_schema to its registered component for Schema/ECSDB;
   runtime state is not a portable authored prefab.
4. During the owner structural presentation phase, recompute scene
   hierarchy then call particles::tick once for each configured fixed step.
   Do not run a second accumulator or derive time from graphics frame rate.
5. Extract rows with renderer3d::particle_extract_sprites into reusable
   caller-owned ParticleSprite scratch; draw using the existing pass and
   caller-retained actual atlas texture. Count zero accepts null scratch.
   Invalid data/capacity fails with count zero (scratch may be written).
   Extraction does not mutate ECS; existing render pass preserves GL state.
6. Destroy the system before world destruction. This releases its scratch,
   not existing particle/emitter entities (which belong to the world).

Particles use world-space motion, with the emitter GlobalTransform providing
birth position. Velocities are authored in world units/second; no implicit
scale/rotation of the velocity range. Newborns are zero-age at the end of the
fixed step. Existing particles integrate constant acceleration and linear
size/angular changes once per step. Fade fractions apply independently
to normalized age and remaining lifetime; zero-alpha rows are handled by
the existing visible draw path. Deterministic same-step replay uses the
shared unsigned SplitMix64 finalizer, explicit seed and sequence. A changed
interval normalizes remainder modulo the new interval. Disabled emitters pause
phase/sequence, old particles keep aging. Dropped births advance sequence,
not a catch-up backlog; stable emitter entity index resolves capacity
competition. Emitter removal stops future births without deleting existing
particles. Unsigned sequence wraps by definition.

System validates all enabled emitter data before writing particle rows.
Unrepresentable/nonfinite runtime motion or appearance and malformed
lifetime retire that presentation entity instead of reaching rendering.
Expiration/despawn happens outside the dense query, and new particles are
bulk-spawned once. No per-particle allocation on the steady-state tick.
An unexpected structural failure is reported; bulk spawn itself never
partially publishes rows. No automatic ownership of an atlas, gameplay
fog policy, arbitrary multiple texture batches, collisions, GPU compute,
or arbitrary-delta deterministic claims. The existing Veinbash impact
effects still use their prior path until migration is verified.

## V313 validation

- Independent particles module, ECS-first: native authored Emitter
  requires actual scene local/global transform and EmitterState; runtime
  Motion requires Lifetime and Visual. One presentation-world owner
  system, explicitly configured fixed step, max emitters/particles, actual
  dense columns, native archetype reserve and bounded reusable scratch.
  No GL, sound, game categories or persistent parallel particle array.
  Authored emitter Schema includes all scalar fields, validated canonical
  wire roundtrip and actual registry binding; installed SDK core consumes
  the new module and creates real ECS particles.
- Native fixed tick: deterministic shared SplitMix64 output permutation
  for per-axis velocity range, explicit seed and sequence; overflow-safe
  period quotient/remainder, disabled pauses phase, dropped births still
  advance sequence. Old particles survive emitter removal; deterministic
  stable entity-index admission, bulk spawn and expired row retirement
  outside the query. Existing particles integrate finite world-space
  constant acceleration/size/angular changes; invalid authored enabled
  emitter rejects before mutation, invalid runtime particle retires.
  Newborns age zero at end of tick, no arbitrary-delta deterministic claim.
  Owner structural scope only, no per-particle steady-state heap.
- Real renderer3d ECS extraction into the existing ParticleSprite type
  and existing sorted/culling pass, no changed GL shader or ABI type.
  Actual two-emitter smoke/spark test fixture (not production art), 64x64
  SDL/Mesa framebuffer: 172 changed pixels, exact RGBA independent reference
  and expiry/zero submission. Focused capture RGBA SHA256 5e8289ccbc36ff464e9f4ebd74588ed00628328cb147aea7ac5a5905475f3ed5.
- Deterministic replay across identical ECS worlds, stable capacity,
  overflow/wrap, pause/removal, malformed emitter and native lock rejection,
  invalid runtime retirement, actual 10k/100k dense tick test with
  unchanged requested ECS bytes over 60 ticks. Final native CPU2,4:
  Actual ECS particles n=10000 spawn_ms=1.055 tick_p50_ms=0.566 p95_ms=1.158 world_bytes=1322224 scratch_bytes=80176 digest=0a3e2176611ad61e;
  Actual ECS particles n=100000 spawn_ms=52.559 tick_p50_ms=4.887 p95_ms=7.734 world_bytes=13202224 scratch_bytes=800176 digest=e4649bd4ff8b3f60.
  These are actual particle-only CPU workloads, not game FPS or general
  100k unit simulation. No per-particle allocation added per steady tick.
  Veinbash existing impact FX not migrated; generic one-shot bursts,
  advanced effect curves, asset atlas binding, production art, and
  game integration remain open. No user hardware test.
