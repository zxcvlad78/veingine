# Roadwarden and Salvager: original actors

Editable sources in Blender 5.3: `people.blend` (layered geometry, 20-joint rigs and walk actions), `people_work.blend` (working and handling), `people_attack.blend` (all seven actions). The first four clothing/equipment slots are independent skinned meshes: torso (coat and loadout body defenses/accents), legs (trousers and knee defense), feet (boots), head (helmet or hood). The base is distinct anatomical geometry, not an already clothed mesh. Tools and carried goods stay separate. No hair, race variants or fitted prosthesis meshes were authored in this pass.

Blender object property `wear_slot` records separation. Each component shares its actor's exact rest joint layout; the base mesh's filename remains `<actor>_rigged.skmesh`. The item names are `<actor>_{torso,legs,boots,headwear}.skmesh`. Each base and wear piece has `_lod1.skmesh` and `_lod2.skmesh` variants. Existing authored PBR albedo/ORM/normal and team mask use the `sources/veinbash.blend` packed atlas; relative tonality is authored in the named Tint layer, not a directional light baked into a color map. No third-party model, texture or animation data.

With the original material source, existing fitted opposite tools and cargo meshes in this directory, execute sequentially in Blender from this directory. Use the approved CPU thermal guard on the owner's machine, no GPU render:

```sh
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python people_author.py
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python-expr "import sys; sys.path.insert(0,'.'); import lod_author as d; import bpy; d.bpy=bpy; d.people()"
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python people_work_author.py
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python people_attack_author.py
```

Validation: 233 native palette samples and all high/reduced skin payloads per actor. Bind transforms and all five work/handling/melee clips exactly match the previous release; only the 32-frame walk clip changes. The sampled planted-pivot error below 0.001 mm is a planar authoring solver check, not a claim about runtime feet on slopes. Model-space pelvis sway is 41.8/39.0 mm, with heel-to-toe pitch from −13.18° to +17.67° and the previously matched nominal walk speeds 1.184/1.105 m/s. Total dressed rendered geometry (without tools/cargo) is 9,788/3,840/1,750 triangles for Roadwarden and 7,496/2,946/1,340 for Salvager depending on LOD. More layered geometry costs more than the earlier clothed-only draw; FPS/mass-draw costs are not measured here.

Reviewed the locally saved owner-provided Warcraft screenshot `0842-graphics/image(20261223-084240).png`: bright beveled iron against broad colored textile, angular shoulder/weapon profiles and bronze details read at distance. Compare to the previous Veinbash game capture `veinbash-final-palette-select.png`: dome highlights and repeated tubular joints dominate. New geometry adopts a dark angle-cut forged shoulder crown, bright physical edge/lip, faction-color surcoat/mantle and continuous weighted cloth at elbow/knee, not copied shapes. Three Cycles **CPU** art-review stills `veinbash-people-art-cpu-walk-{03,11,20}.png` and the matching before frame are in the sibling reference collection (not part of the project). This is an asset-level comparison, not live renderer, terrain-foot IK, complete character customization or final artistic acceptance.
