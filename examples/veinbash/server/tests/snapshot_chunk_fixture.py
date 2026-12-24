#!/usr/bin/env python3
"""Large authored deployment with native equipped slots, test-only."""
import pathlib
import subprocess
import sys
source,target=map(pathlib.Path,sys.argv[1:3]);own,foreign=sys.argv[3:5]
subprocess.run([sys.executable,str(source.parent/'projection_fixture.py'),str(source),str(target),'hidden',own,foreign],check=True)
# Actual equipment layout and item; no presentation-only placeholder.
p=target/'veinbash.lua';text=p.read_text();needle='{id="worker",components='
if text.count(needle)!=1: raise ValueError('fixture worker')
p.write_text(text.replace(needle,'{id="fixture_tool",components={identity={name="Fixture tool"},item_mass={unit_mass=1}}},\n'+needle,1))
p=target/'economy.lua';text=p.read_text();needle='equipment_layouts={}'
if text.count(needle)!=1: raise ValueError('fixture equip layout')
p.write_text(text.replace(needle,'equipment_layouts={{prefab="worker",slots={{id="held",items={"fixture_tool"},initial="fixture_tool"}}}}',1))
p=target/'match.lua';text=p.read_text();needle='tick_hz=60'
if text.count(needle)!=1: raise ValueError('fixture tick rate')
# Actual process test intentionally uses authored 15Hz budget, not a 60Hz claim.
p.write_text(text.replace(needle,'tick_hz=15',1))
