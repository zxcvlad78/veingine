# Anatomical joint partitions (asset-only candidate)

Source: original Roadwarden and Salvager naked body VSKM2, 3 LODs, from exact1131 isolated source. Source file and rig wire SHA256 recorded in qa/measurements.json. No mesh was generated from a different humanoid, no renderer/runtime/game config edits, no owner changes. Prior combined forearm+hand and lower-leg+foot partitions/caps/replacement art remain intact until the new hierarchy is actually integrated.

Each original body has 14 anatomical sections (left/right upper arm, forearm, hand, thigh, shin, foot; neck, head) plus one shared torso/pelvis core. The extraction preserves original complete ordered triangle records (positions, tint, normals, UVs, native joint indices, weights, winding), reindexes indexed geometry without changing triangle order within each section, and verifies that the multiset union is exactly source. It rejects mixed skin weights across anatomical sections rather than guessing. The core retains all original chest/pelvis/spine cross weights and has no region-weighted vertices. All 84 anatomy outputs (2 rigs × 3 LOD × 14) have zero boundary and non-manifold edges after 0.00001m coordinate weld; closure is measured, not a cut or new skin. Native wire exact and distinct between the two profiles. Total 90 files, 1,859,488 bytes including independently encoded native rig wire per existing VSKM2 schema. Only one core would render per entity. Manifest is candidate-only, not published.

Both source bodies have exactly 3000/1170/514 tris. In each LOD:
- Core 356/142/68.
- Each upper arm and forearm 108/42/20; hand 288/110/48.
- Each thigh and shin 108/42/20; foot 156/62/30.
- Neck 92/36/16; head 800/312/114.

## Fitting boundaries for later retained stump/garment art

All values metres, engine Y up, measured left-side rest-space AABB overlap on Y, not joint-axis depth or medical anatomy. Actual measured original bone pair and vertex geometry must guide fit; source on each rig independent. Right side use its own mirrored/separate authored exact coordinates from measurements.json. No arbitrary mid-bone cut.

| Loss root | Remains / proposed cap support | Roadwarden Y overlap | Salvager |
|---|---|---:|---:|
| hand | forearm; small wrist cuff if supported and no replacement covers | 0.01072 | 0.00991 |
| forearm | upper arm; previous elbow cuff/replacement scope | 0.03565 | 0.03110 |
| upper arm | chest/core; fitted shoulder pad/cap re-authored, no floating upper-arm bone | core/upper arm touch: overlap is not seam depth | same |
| foot | shin; ankle cap / actual supported boot independent | 0.00619 | 0.00578 |
| shin | thigh; previous knee cuff scope | 0.01323 | 0.01234 |
| thigh | pelvis/core; new hip cap/support, not upper-thigh bone | core/thigh overlap not seam depth | same |
| head | neck; fitted neck collar, or actual retained scarf | 0.03971 | 0.03705 |
| neck | chest/core; distinct collar/neck loss if supported by authored hierarchy | core/neck overlap not seam depth | same |

Loss of an ancestor should remove its dependent anatomy sections through authored hierarchy, not delete the skeleton/palette. Loss of only a child leaves parent geometry intact. Do not retain old combined body region output simultaneously with these split sections. A cap is not compulsory magic gear: visual conditions depend on actual item/equipment/approved authored appearance; current meshes are existing closed segment ends, not exposed wound art.

Garments remain independent; no garment or attachment authored here. Source torso contains upper-arm↔forearm mixed-weight triangles (96/side high); trousers mixed thigh↔shin (64/side high). Need actual authored loose/hanging intact material states anchored to nearest remaining support, explicit damage/tear/change/drop/transfer state. Boots are foot rigid per side; hair is head rigid; Roadwarden headwear only head, Salvager distinct neck scarf; hand.R tools and chest cargo require independent authoritative equipment support. Runtime must not infer clothing deletion solely from anatomical visibility. No claims of arbitrary mid-bone severance, animation gait adaptation, limb collision, armor/persistence/network proof, new species, or gameplay integration. No Blender render or build requested in this asset-only tranche.
