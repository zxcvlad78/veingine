"""Stage original isolated art and actual Stage5 test data. No product import."""
from pathlib import Path
import shutil,re,sys
source=Path(sys.argv[1]);bag=Path(sys.argv[2]);ore=Path(sys.argv[3]);out=Path(sys.argv[4])
base=source/'examples/veinbash'
out.mkdir(parents=True,exist_ok=True)
s=(base/'tests/physical_ground_stack_test.cpp').read_text()
for name,source_name in [('scenario','scenario'),('economy','economy'),('match','match_source')]:
 m=re.search(r'constexpr char '+source_name+r'\[\]=R"LUA\((.*?)\)LUA";',s,re.S);assert m
 (out/(name+'.lua')).write_text(m.group(1))
shutil.copy2(base/'assets/environment.lua',out/'environment.lua')
for directory in ('models','textures'):(out/directory).mkdir(exist_ok=True)
for path in (bag/'export/models').glob('ashroad_pack*.mesh'):shutil.copy2(path,out/'models')
for path in (ore/'export/models').glob('ashroad_ore_chunk*.mesh'):shutil.copy2(path,out/'models')
for path in (bag/'export/textures').glob('ashroad_pack*.tex'):shutil.copy2(path,out/'textures')
for path in (base/'assets/textures').glob('vein_surface_*.tex'):shutil.copy2(path,out/'textures')
# Actual minimal authored VisualConfig, all ground references explicit,
# no fallback path. Parser uses the same native VisualConfig loader.
visual=(base/'assets/visuals.lua').read_text()
visual=visual.replace('        {id="surface",','''        {id="ashroad_pack",albedo="textures/ashroad_pack_albedo.tex",orm="textures/ashroad_pack_orm.tex",
         normal="textures/ashroad_pack_normal.tex",emissive_map="",team_mask="",metallic=1,roughness=1,ao=1,normal_scale=.75,team_strength=0,emissive={0,0,0}},
        {id="surface",''')
visual=visual.replace('        wardrobe_binding("roadwarden","torso")','''        {mesh="models/ashroad_pack.mesh",material="ashroad_pack",lods={{mesh="models/ashroad_pack.mesh",min_pixels=100},{mesh="models/ashroad_pack_lod1.mesh",min_pixels=42},{mesh="models/ashroad_pack_lod2.mesh",min_pixels=0}}},
        {mesh="models/ashroad_ore_chunk.mesh",material="surface",lods={{mesh="models/ashroad_ore_chunk.mesh",min_pixels=100},{mesh="models/ashroad_ore_chunk_lod1.mesh",min_pixels=42},{mesh="models/ashroad_ore_chunk_lod2.mesh",min_pixels=0}}},
        wardrobe_binding("roadwarden","torso")''')
visual=visual.replace('    deposit_models = {','    ground_models={{resource="ore",mesh="models/ashroad_ore_chunk.mesh"},{resource="pack",mesh="models/ashroad_pack.mesh"}},\n    deposit_models = {')
(out/'visuals.lua').write_text(visual)
# Invalid typed ground mapping fixtures (parser must reject duplicate and
# missing material binding). Unknown resource is validated by real preload.
(out/'duplicate.lua').write_text(visual.replace('resource="pack",mesh="models/ashroad_pack.mesh"','resource="ore",mesh="models/ashroad_pack.mesh"'))
(out/'missing_binding.lua').write_text(visual.replace('resource="pack",mesh="models/ashroad_pack.mesh"','resource="pack",mesh="models/nonexistent.mesh"'))
