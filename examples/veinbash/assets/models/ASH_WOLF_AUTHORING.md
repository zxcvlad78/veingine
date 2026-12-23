# Ash Wolf and human scalp cosmetics

Ash Wolf is original Veinbash quadruped content: anatomically high withers, continuous ribcage-to-neck ruff, wedge skull with separate lower jaw, long descending brush tail, upright ears, and true posterior hocks. Two exact shape references inspected: [NPS/Jim Peaco, side/three-quarter profile in snow](https://npgallery.nps.gov/AssetDetail/1189d0dc-0101-459a-848a-57c20e5aa5cd), [NPS/Jim Peaco, Half Black broadside](https://npgallery.nps.gov/AssetDetail/180f55cf-0103-415f-b916-835c7d8f7f91). Used the shoulder-to-rump, wedge, trunk height/hock and tail relationships, not imagery as textures. The strong head/shoulder outline borrows the style goal of the owner's locally preserved Warcraft 084240 reference; no Warcraft or NPS visual asset is included.

Editable Blender 5.3 `ash_wolf.blend` contains 27 species-specific bones, original skinned surfaces, independent ears/tail/mandible and all three actions. The dedicated packed texture maps and Tint colors define coarse fur stroke direction, dark dorsal area and lower-contrast undersides; no baked direction-dependent lighting or metallic coat. Actual sampled padded bounds across base and both LODs, all 128 poses, are x [-0.258929, 0.264099], y [-0.007720, 1.131768], z [-0.989843, 1.015222] m. LOD triangles 4,600 / 2,132 / 942. Collision radius is not the animated visible tail/nose bound.

Clips: 1 alert breathing/listening (2 s), 2 lateral-sequence walk (1 s, 0.666667 m/s in-place nominal, 0/.25/.5/.75 footfalls, 66% stance), 3 planted defensive snap (1 s, jaw opens near .48 cycles and closes at .60). Bone palettes are sampled at 32 Hz. Stance pivot error ≤1.91e-7 m on the authored planar contact paths; no IK clamping over the three sampled cycles. This is a planar authoring calculation, not runtime slope/PATH/terrain contact or a performance result.

`human_hair.blend` contains independently editable skinned cropped and long hair for each human bind, fresh geometry, not inventory. Separate alternatives have 564/816 triangles each, no LOD. Existing hands, clothing, rig bindings, manipulation and body mesh do not depend on these meshes. Bounds of each choice stay inside the corresponding existing actor bound over all seven clips. Shown only if the appearance data selects them and the head slot does not cover them.

Sequential reconstruction (from this directory; use the approved CPU guard on the owner's machine):

```sh
python ash_paint.py    # Pillow + NumPy; regenerates 3 paint PNGs and native textures
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python ash_wolf_author.py
blender -b -t 2 --disable-autoexec --python-exit-code 1 --python human_hair_author.py
install -m0644 ash_wolf_{albedo,orm,normal}.tex ../textures/
```

Set `VEIN_WOLF_PREVIEW=1` for two Cycles CPU stills; actual inspected authoring output is `veinbash-ash-wolf-walk-cpu.png` in the sibling reference collection, with `veinbash-ash-wolf-snap-cpu.png` companion. Appearance is stylized and uses smooth painted value breakup, not photoreal individual hairs. A rendered asset on a review floor is not the final RTS camera acceptance. Hair fit has not been exhaustively checked against poses/headgear as geometric intersections.
