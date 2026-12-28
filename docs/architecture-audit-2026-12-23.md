# Architectural review: Veingine / Veinbash (23 December 2026, 17:11 MSK)

Owner's constraint is system-wide: simple and flexible data-driven C++20, ECS-first, no OOP/STL, no hidden kind/name dispatch, no duplicate authoritative data/schema, minimal abstractions, separate module/CMake/namespace and SRP. `ActorDef`/`BuildingDef` were examples, not scope limits. Existing static resource assets, grids, compact immutable payloads, physical constants, bounded resource limits, backend services and domain-specific algorithms are legitimate. Do not force them to be individual ECS entities or convert necessary technical enum/state to unsafe arbitrary strings.

## Verified prior changes

- `78b8274`: previous playability fixes, 104/104 Cloud real GL CTest, full production/recruit + combat, actual wolf and wardrobe. Art quality remains below target.
- `fc650c1`: single Lua v3 prefab catalog, native component schemas and custom tags, no flat ActorDef/BuildingDef/ResourceDef, one immutable payload arena and overlapping capability views. CPU 28/28, Cloud 105/105 + extended recruit/combat, max pixel change 0.0168%. No legacy flat mirror.
- `9392e69`: generic ECSDB named require, defaults from same schema, bulk direct ECS row initialization, shared numeric adapter/signature, level V3 buffer cleanup. Synthetic 100k actual uniform ECS rows 1.197ms after reserve, 5.2MB requested ECS memory; not 100k mixed gameplay FPS.
- `286f4ee`: actual native runtime Health/Motion/Vision/Attack/Footprint reflect prefab, custom aligned payload/tag and tag-only entity; duplicate HP removed. CPU 27/27 and scale2/2; Cloud 105/105, actual full/crowd PASS, combat final pending at writing. Audio system now rejects wrong-mixer AssetServer loader contexts at construction; PCM/WAV regression native/Cloud passed.
- Current follow-up: ECSDB reflected-extras bypass and invalid implicit requirement defaults rejected before any entity publication; single immutable registry shared by schema/ECSDB/net, unbound authored catalog, binary codec signature and stable IDs (native targeted tests and ASan original safety step passed, final integration pending). Runtime formerly had remaining Actor/Building metadata; current independent migration removes them and shared Owner authority, no claim complete yet.

## P0: architecture / authoritative state

1. **Client owns simulation lifecycle.** `examples/veinbash/src/client/app/world_runtime.cpp` bootstrap (~140–257) creates players/HQ, ECS/systems/inventory and selects local/nonlocal startup state; `app/runtime.cpp` interleaves gameplay ticks with render/audio/FX/animation, presentation failure aborts gameplay. Extract CPU-only `MatchConfig`/`MatchRuntime`, deterministic fixed schedule, authoritative command boundary, transactional placement + inventory registration, publication of committed events, separately initialized local view. Match should produce equal authoritative state/hash for same command stream headless and with presentation present/failing, independent of render FPS.
2. **Presentation writes authoritative pose.** `client/render/actor_visuals.cpp` attach/update writes scene Transform.rotation. Move facing to simulation if gameplay needs it; otherwise body render child/pose owns visual yaw, with actual root transform untouched. A/B headless + client authoritative transform tests, preserve visible turn interpolation/attachments/portrait.
3. **Ownership duplicate.** `simulation/economy/inventory.cpp` Container embeds owner separate from Actor/Building; transfer/capture can diverge. One native Owner component, shared queries including storage authorization; no copy in Container. Actual resource quantities live in compact authoritative stack pool, not fake inventory per category. Runtime group checks use current Owner, not stale grants.
4. **MapObject duplicates actual entity.** `content/content.hpp` MapObject mixed mesh/placement/footprint/harvest; `world.cpp` static blocker, `world_runtime.cpp` render-only ECS copy, `economy_content.cpp` duplicate deposit arrays, `logistics.cpp` depletion tracks old index/coordinates, assets select resource mesh vs actual source. Instantiate one generic prefab/placement ECS entity with current Transform/Footprint/HarvestState/visual asset, centralized occupancy observer and reversible lifecycle. Terrain/road/bridge grids stay shared bounded spatial data; bridge visual binds stable placement key. Test actual tree/ore depletion, construct, passable props, save/load changed positions and quantity.
5. **Current runtime type composition.** Replace Actor/Building registration with actual Owner, PrefabRef, AppearanceState, ConstructionState + native capability components. No implied render mesh/Health solely from Motion/Footprint, Footprint alone must not imply constructible. Native/portable components can be installed from independent prefab; runtime-only handles not serialized. Use native typed archetype column queries and avoid string/prefab scans per actor. Actual entity creation/placement has transaction across footprints, components and inventory.

## P1: data-driven schemas, modding, presentation, safety

6. **Economy category schemas and dummy entries.** `content/economy_content.hpp` ActorEconomyDef/BuildingEconomyDef, parallel resolved tables, `economy_content.cpp` mandatory row per actor/building, zero-capacity wolf dummy. Independent cargo/inventory/stock/access/build requirements/equipment layout/process capabilities in prefab components or typed AssetServer list resources; no raw pointers in codec. Shared production/training process inputs/duration and registered output actions. Current separate `EquippedTool` alongside slots duplicates equip concepts; derive tool capability from actual equipped item and authored slot fit rather than per-item name allowlists. Introduce actual ItemInstance for unique durable/prosthesis equipment, commodities stay aggregated stacks. Test ownership transfer equipped/queued and resource conservation.
7. **Fixed command/HUD dispatch.** `simulation/orders.hpp/.cpp` OrderKind payload and switch; `content/client_config.hpp` fixed HudAction/ProductionControl/CursorRole with resource kinds; `client/input/commands.cpp` repeated predicate, name/help/key/status mapping. Register stable command keys with schema payload, authoritative authorize/execute/observe/cancel callbacks and authored view metadata/key/cursor/icon. Queue bounded command/payload; same descriptor eligible and executed, no arbitrary code from network packet. Per-action state machine remains valid mechanics. Lua mod registration/unknown action rejection, replay determinism, contextual HUD/actions.
8. **World persistence/network is not ready.** Inventory pools/relations, queue/task states, fog exploration, weather clock/seed, stable entity/prefab/item/owner references need portable reflected/bounded relation codecs. Never save raw native handles, pointer pools or derived route/spatial/shader/audio caches. Reconstruct caches; replicate actual per-peer interest/fog and enforce authority at session boundary; net existing API only for caller-authorized mapped entities, not server inbound arbitrary snapshot. Typed RPC schema/permission registration around low-level opaque transport, no manual game IDs. Fresh-world save/load and replay/hash, hostile schema/permission tests. Lua-defined `.schema`/AssetServer leases and bounded script callbacks need actual mod registration (current additional native schema descriptors are supported, not full Lua-defined type behavior).
9. **Schema registry/dependency preflight.** Previously ECSDB/net each sorted/validated bindings, wire size repeated. Current shared registry refactor in flight (unbound prefab catalog avoids empty temporary ECS world). Compile wire layouts/size once for hot net loop; benchmark. Reject reflected component ID passed as native-only extra, validate actual implicit requirement defaults (not schema initial if ECS default differs) before publication. Shared schema signatures not auth hashes; level `Schema.required` contextual editor policy not universal ECS presence (use require for native dependencies). One registry ownership/pin schema leases throughout asset/world/replication. Level fixed Object/Metadata/ParentValue/MeshPath and builtin adapter dispatch should evolve generic ECS compositions; stable portable parent ID remap is necessary, preserve V1–V3 readers.
10. **Visual profiles tied to mesh key.** `client/assets/assets.cpp` (310–321,366,391) selects rig/animation profile by mesh path, two prefabs sharing geometry cannot vary gait/equipment/action visual. Explicit visual profile stable key/ref independent of mesh; author cosmetic choices stable IDs independent of order/rig revision. Native rig/LOD/skin compatibility currently compares joint_count only (`assets.cpp`, `renderer3d/lod.cpp`, `skin.cpp`): add skeleton fingerprint based on canonical bone topology/rest/inverse bind and versioned native asset validation, verify whole base/gear/LOD/palette set and reload atomically. `.rig` decodes separately in animation and palette loader; share data/revision, retain only CPU clip metadata if full frames not consumed. Preserve original authored assets and backward migration tests.
11. **Asset lifetime/reload.** `client/render/impact_fx.cpp` persistent borrowed definition/texture/effect pointers may dangle on AssetServer successful reload; store handles/revision/index and reacquire per read-only phase, stage rebind and fail closed. No active reload trigger observed. `editor/viewport.cpp` registers fresh renderer IDs/camera/light on rebinding, destroy releases assets but may not despawn runtime entities. Fix single registration per document/world and proper detach on valid world, preflight failed bind; repeated bind/unbind test. Editor Refresh Assets only rescans catalog, same path lease remains stale or failed—separate explicit payload reload/invalidation. Typed schema asset reference metadata rather than treating every text field as assignable file path.
12. **HUD** `hud_view.cpp` immediate UI although engine has ECS UI; retained nodes/components/Interaction and authored data bindings. n-resource strip currently disappears when stride<18; use actual grouped/wrapped/paged list and shared occupied inventory view for click/render (currently O(resources×stocks)). Avoid whole population/selection/minimap scans and huge texture uploads every frame without revision change; dirty tiles, cached actual sim/fog state, cursor/view polygon interpolated separately. Validate arbitrary N resources, 100k population CPU budget and actual WC3-style gameplay/GL. Editor list virtualization: current per-potential-object/catalog ECS nodes and 192 vertices/node can reserve ~96MiB unnecessarily at 16384 items. Savepoint dirty false-positive after undo-to-saved-state: separate monotonic mutation revision from content savepoint.
13. **Schedule/data access.** `schedule/system.hpp` raw ECS pointer trusted callback, declares read/write sets but no real access enforcement. Native callbacks must honor declarations, structure-lock ownership, external service purity; introduce checked query/access view and optional debug validation (not raw C++ sandbox, preserve release hot path). Veinbash currently hand-sequences sim/render, move MatchRuntime schedule and declared system dependencies; do not nest owner structural locks (e.g. actor tick) in parallel scheduled guard. Shared explicit worker budget across jobs/asset workers/audio service; platform WindowDesc framebuffer config (depth/doublebuffer) rather than fixed values, distinguish required shader capability. Heterogeneous multi-GL-context support not validated; no speculative rewrite.

## P2 performance and SRP follow-up

- View-gate expensive animation/attachment work; actual visual event stream not actor scan for commits. Pre-resolve asset LOD sets/material/attachment/rig validation per revision; current full actor queries incl fog-hidden and repeated linear mesh lookup / all LOD validation each pass. Share inherited visibility and render packets between shadow/color where possible but preserve frusta. Separate hierarchy/fog/audio staging from renderer client function. Shader source raw file helper should use typed AssetServer IO/dependencies for production reload. Actual reference screenshots and frame timing on software GL, not claim GTX FPS.
- AssetServer, ECS, jobs, loop, spatial independently reviewed: no additional confirmed arithmetic/lifetime defects in inspected core loops. World-local ECS handles intentionally compact; validate world identity at external boundary, don't bloat every 100k native handle. Scheduler unsafe raw native callback is a trust contract, not sandbox. Script restrictions/whitelist are security boundaries, not business-specific hardcode.
- Every fix receives Werror native+standalone tests; sanitizer/negative regressions where relevant; real software GL/capture compared to previous and references. All findings remain open until concrete test evidence/commit, no broad 'all architecture fixed' assertion.

## Итог текущего исправляющего прохода (23 декабря, 20:31 MSK)

Независимый новый раздел Astra (33 пункта) и собственный архитектурный аудит обработаны проверенными срезами. Оригинальный отчёт Astra сохранён без правок. Не утверждаем, что весь проект не содержит неизвестных багов; здесь перечислены конкретно проверенные исправления и оставшиеся продуктовые/масштабные задачи.

| Пункты Astra | Итог и проверка |
|---|---|
| 1, 26 | Раздельный active/draft document path, явное подтверждение замены нового пути, prepared schema offsets/keys, atomic save-new. Реальный viewport и три темы. |
| 2, 6, 7, 18, 19 | Отдельная физическая резервируемая точка на складе, явное завершение blocked queue, visibility на авторитетной выдаче, согласованная геометрия касания, точный route-clearance cache, одно групповое snapshot. Группа/очередь/добыча реально проверены. |
| 3, 5, 33 | Aligned required values, preflight всех прав записи replica apply, const read contracts checked ECS. Native + scoped sanitizers. |
| 4, 8, 9, 10, 11, 15 | Appearance serial после успешного найма; optional Health/InventoryCapacity/InteractionAccess; native mixed mobile composition с enclosing circle; универсальные занятые слоты; одна реальная entity/placement stamp. Все 2388 объектов карты из 7 общих prefab, 362 blockers, geometry/stock/positions exact; stable item identities и отдельные durable instances, физический loot. |
| 12, 13, 14, 21, 22, 30, 32 | Registered native action handlers, authored metadata, immediate authority, shared cursor/dispatch and displayed ID pinning. Portable single actor command through ECSDB and stable world IDs. Independent presentation ECS and reusable profiles; real inventory rows/paged actions/materials, mesh LOD rebound and visual yaw only child. |
| 16 | VRIG/VSKM V2 ordered stable joint IDs/hierarchy/inverse bind validation; Blender regenerated per-rig cargo; original 41 mesh payloads and all authored clips unchanged. Real skin/shadow/LOD and visual cargo alignment inspected. |
| 17, 20, 23, 24, 25 | Reused bounded actor occupancy placement scope, matched policy before pool creation, dirty minimap exact same observed pixels, audio nearest selection cached, both startup batch proposals measured and rejected (one +68.4% peak payload; no convincing latency win), safer simple serial startup. |
| 27, 28, 29, 31 | Minimized audio handling, valid tick/pacing budgets, fog after death, corpse retention quota/empty disposal and exact committed lethal hit before terminal task, skin scratch capacity uses retained bodies. Real lethal regression found missed final strike despite green tests and fixed; actual same-tick strike+visible corpse passed. |

Additional SRP and lifetime work: ECS split by storage/system responsibility, editor viewport/UI, movement/logistics, shared allocation-free heap sort, Impact FX typed revisions, reusable visual profiles, editor savepoint state identity and explicit mesh reload with failed-reload preservation. See exact commit-by-commit measurements in root PROGRESS.md.

**Final evidence:** clean cumulative Cloud baseline + 28 exact overlay stages, 768 source/runtime paths byte-verified, 0 mismatches, 5 obsolete generated V1 cargo meshes absent. GCC14 Release `-Werror` aggregate, 111/111 actual CPU + SDL/OpenGL Mesa software GL CTest passed. Actual full/recruit/crowd/queue/combat/environment all exit0, grid/free placement, production4 planks+2 ingots, trained/equipped13→14 population, actual crowd27/41.12s conserved, real queue3 FIFO arrivals, normal combat74→62, rain/day/night/portrait. Separate lethal diagnostic 7 hits74→0, death/current tick5753, retained visible corpse, one committed hit same tick; corpse RGB exactly earlier corrected frame. Post-probe product source hashes and ELF identical. Native scoped ASan/UBSan/LSan multiple passes; last whole standalone33/33 CPU, body-aware cap2/2. User standard build synced 191/191 assets, cap60/20, no owner GPU/speaker unattended. Software GL is real rendering verification, not GTX FPS. Over-live skinned count tested in native fixture (6>previous3, new cap9), not massive actual graphical stress.

**Remaining intentional scope / next roadmap:** exact dynamic rectangular movers/runtime static relocation (currently explicit supported circle/static rules); further logistics-source visibility/access spatial indexing and full UI/tick profiling at scale; actual fully retained ECS HUD/menu/popup migration and keyboard focus; general mod ability callback/typed RPC auth/interest filtering/remote group and immediate commands, full save/replay stable relation codecs; ItemInstance shipped acquisition/production/wear/repair/UI (core opt-in bootstrap only, ambiguous quantity requests explicitly denied); full server replica lifecycle/prediction, native Windows/macOS builds; shared rig reload/pose allocation and full 100k actual gameplay benchmark. Owner's 19:34 plan supersedes feature priority: clean project, menu/settings/maps/mods/server, console/popup/debug, saves, vngpck, Viewer, content and authoritative multiplayer. These are not verified completed features. No broad security or release-readiness claim.


## V288 targeted P2 recheck (28 December 2026)

The user-named original `codex-code-review-2026-12-23.md` and the existing
33-item closure matrix were consulted (not the superseded tracked report).
The P2 shader source observation was still concrete at V287:
Graphics contained a separate raw file/stdio/heap loader. V288 routes the
compatibility API through the owning assets module, introduces immutable
typed source resources and exact-revision dependency admission, and splits
one shared GL stage lifecycle into shader.cpp. Failure/ready-revision,
actual disk/package pixel and installed SDK tests now cover this finding.
Root 270 CPU allowlist + 44 real software GL, standalone assets19/19 and
graphics GL2/2 under ASan/UBSan (LSan disabled), Veinbash river unchanged
614400/614400 pixels. See PROGRESS and validation for precise scope.
No full-project re-audit or all-defects-closed assertion. Other P2,
portability, material/view authoring, UI ergonomics and game-scale goals
remain open; built-in internal shader source is not an AssetServer asset.


## V289 retained UI sort recheck (28 December 2026)

Remaining repeated work: global UI tree sort and a local duplicate heap
implementation compared children belonging to unrelated parents. Group
actual parent ranges in already reserved scratch and use common
algorithm::heap_sort for local ordering; retain already sorted path.
Independent geometry/paint/hit oracle and real SDL/Mesa tests verify
unchanged semantics. Four final paired process-CPU fixture runs showed
17–24% median layout reduction for the 128/2048-parent mixed workload
with exact retained allocation sizes and paint digests. Ordered/flat
fixtures remain approximately neutral; no global FPS or full-project
closure claim. CPU allowlist271/271, real GL44/44, standalone UI
ASan/UBSan13/13 (LSan disabled). Other audit and roadmap items remain open.


## V290 shared algorithm P2 recheck (28 December 2026)

Nine identical integer output permutations and the separate AssetCatalog
heap sort are now consolidated under the algorithm module. Caller-owned
key construction/RNG state and lexical path policy are unchanged.
Independent reference digest f07cf2a785f774fb for one million values,
installed SDK mixer test, identical optimized leaf codegen and actual
1024-path catalog oracle. Fresh Werror root CPU272/272, GL44/44,
SDK recheck13/13, standalone scene+dependencies ASan/UBSan37/37
(LSan disabled). Actual river framebuffer unchanged 614400/614400 pixels.
No blanket replacement of unrelated sorts, crypto/authorization or
global performance assertion. Remaining source monoliths and core
capabilities still require targeted verification.


## V291 schema file responsibility P2 recheck (28 December 2026)

The 936-line schema implementation mixed native validation/property/wire
operations with authored TSV parsing, native file IO and AssetServer
SchemaFile ownership. Cold responsibility now resides in schema_file.cpp;
native/codec path in schema.cpp, a small private internal-linkage header
shares only scalar/lexical rules. No alternate descriptor authority,
codec or new installed header. Native strong public symbol set unchanged
(26); actual direct/heap/rooted/memory/pack descriptor and canonical bytes
agree, plus required-edge, pinned graph, save and SDK regressions.
Root CPU272/272, real GL44/44, SDK13/13, standalone ASan/UBSan
36/36 (LSan disabled). This prepares a clearer native filesystem
portability boundary; it is not a port or full-project closure.


## V292 native file metadata portability P2 recheck (28 December 2026)

Native opened-file observation and comparison are now distinct from
path admission, ownership and publication. Eight reader files use a
compact portable value; native-stat compatibility derives only the
fields relevant to each comparison. Actual Linux x64 metadata144→64 B
and one-entry mounted package223→143 B, unchanged bytes.
A native Windows HANDLE implementation and fixture cross-compile to
real PE; native macOS member selection added, neither runtime verified.
Existing root/chosen path and native permission checks remain intact.
Root CPU272/272, actual GL44/44, SDK13/13, ASan/UBSan standalone
Level/deps41/41 and headless game3/3. The larger filesystem
portability and final architecture audit remain open.


## V293 immutable asset shutdown P1 recheck (28 December 2026)

The native server previously consumed live immutable leases on destroy.
Checked busy refusal is now constant-time via first/last pinned-slot
transitions (no server/slot size increase). The actual canceled startup
ownership case uses terminal worker join followed by normal consumer
release, unpin and destroy rather than exceptional discard of metadata.
No new work accepted after the join. Baseline failure, actual delayed
decoder, group rollback and installed API verified. Root CPU272/272,
GL44/44, SDK13/13, standalone ASan/UBSan41/41 and headless
game4/4. Larger review remains open.


## V294 sorted archetype query hot-path P2 recheck (28 December 2026)

Repeated native sorted membership searches replaced by adjacent matches
and adaptive ordered wide intersection, with the original narrow
fallback, one derived flag byte in existing cursor padding, no signature
width cap or extra cursor/world allocation. Pure sparse table filtering
bypassed; rejected initial regression measured and eliminated.
Actual 100k/1025/4096 wide mixed query CPU2
51.490→10.923ms, CPU4
51.334→10.962ms, exact native row/batch order.
Small/missing tradeoffs recorded; no FPS claim. Root CPU273/273,
GL44/44, SDK13/13, checked ASan/UBSan ECS/deps13/13 and
headless game6/6. The larger ECS workload and final audit
remain open.


## V295 rare sparse index memory (28 December 2026)

Confirmed actual 4KiB first sparse-page and directory overhead on
100k entities/4096 independent sparse types. Bounded dense scan for at
most four live handles removes duplicate index allocations; transactional
one-way promotion and page reserve preserve authoritative rows, generations
and exact version rules. Explicit range allocation fails atomically.
Native four-value incremental bytes70,370,304→196,608, no new pool/view
fields; dense performance tradeoff +1.04–4.02% and unchanged memory
recorded. Tests include 16 allocation failures, retry, required
components and bulk spawning. Root CPU273/273, GL44/44, SDK13/13,
checked ASan/UBSan ECS/deps13/13, game6/6. Broader audit remains open.
