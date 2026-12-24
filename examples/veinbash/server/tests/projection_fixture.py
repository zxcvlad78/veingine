#!/usr/bin/env python3
"""Generate bounded authored test-only scenes; never change runtime limits."""
import math
import pathlib
import subprocess
import sys


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"Fixture source changed: {before}")
    return text.replace(before, after, 1)


def replace_budgets(text, changes):
    for key, old, new in changes:
        text = replace_once(text, f"{key}={old}", f"{key}={new}")
    return text


def spawn_loop(owner, count, x, z, width):
    # Compact authored script executes bounded Lua loops rather than huge literal bytecode.
    return (f'for i=0,{count-1} do spawns[#spawns+1]={{owner="{owner}",definition="worker",'
            f'x={x}+(i%{width})*.55,z={z}+math.floor(i/{width})*.55}} end\n')


def hidden(source, target, own, foreign):
    size = 128
    west, east = -size / 2 + 1.5, size / 2 - 3.5
    scenario = replace_once((source/'veinbash.lua').read_text(), '20*20', f'{size}*{size}')
    starts = f'{{id="west",building="hall",x={west},z={west}}},{{id="east",building="hall",x={east},z={east}}}'
    scenario = scenario[:scenario.index(' map={')] + f' map={{columns={size},rows={size},cell_size=1,costs=costs,starts={{{starts}}}' + '}}\n'
    (target/'veinbash.lua').write_text(scenario)
    spawns = 'local spawns={}\n' + spawn_loop('blue', own, west+4.5, west+4.5, 30) + spawn_loop('red', foreign, 2, 2, 100)
    match = (source/'match.lua').read_text()
    match = spawns + match[:match.index(' players=')] + (
        ' players={{id="blue",start="west",place_at_start=true},{id="red",start="east",place_at_start=true}},\n'
        ' spawns=spawns,\n') + match[match.index(' appearances='):]
    count = own + foreign
    match = replace_budgets(match, [('max_entities',128,count*2+32),('actor_limit',8,count),('body_limit',16,count),
        ('inventory_stacks',128,count*2+32),('construction_limit',8,2),('inventory_budget_mib',1,64),
        ('economy_budget_mib',1,64),('order_queue_budget_mib',1,64),('identity_budget_mib',1,16),('terrain_budget_mib',1,4)])
    (target/'match.lua').write_text(match)
    economy = (source/'economy.lua').read_text()
    (target/'economy.lua').write_text(economy[:economy.index(' deposits=')]+' deposits={}}\n')
    (target/'session_catalog.lua').write_text((source/'session_catalog.lua').read_text())


def dense(source, target, seats, per_seat):
    # Reuse the authoritative multiseat fixture layout and authored resources.
    subprocess.run([sys.executable, str(source.parent/'scaling_fixture.py'), str(source), str(target), str(seats)], check=True)
    cols, rows = math.ceil(math.sqrt(seats)), math.ceil(seats / math.ceil(math.sqrt(seats)))
    width, height = (cols+1)*8, (rows+1)*8
    spawns = 'local spawns={}\n'
    for i in range(seats):
        x, z = -width//2+8+i%cols*8+.5, -height//2+8+i//cols*8+.5
        spawns += spawn_loop(f'seat{i:03}', per_seat, x+1, z+1, 12)
    # Smaller authored sight keeps adjacent dense groups mostly hidden;
    # no test-specific changes to the runtime visibility algorithm.
    scenario = replace_once((target/'veinbash.lua').read_text(), 'sight=16', 'sight=1.5')
    scenario = replace_once(scenario, 'sight=8', 'sight=1.5')
    # Real native nonempty attachment slots on dense actors exercise the
    # protocol12 equipment section rather than benchmark empty cosmetics.
    scenario = replace_once(scenario, '{id="worker",components=',
        '{id="fixture_tool",components={identity={name="Fixture tool"},item_mass={unit_mass=1}}},\n{id="worker",components=')
    (target/'veinbash.lua').write_text(scenario)
    economy = replace_once((target/'economy.lua').read_text(), 'equipment_layouts={}',
        'equipment_layouts={{prefab="worker",slots={{id="held",items={"fixture_tool"},initial="fixture_tool"}}}}')
    (target/'economy.lua').write_text(economy)
    match = (target/'match.lua').read_text()
    match = spawns + match[:match.index(' spawns=')] + ' spawns=spawns,\n' + match[match.index(' appearances='):]
    count = seats * per_seat
    match = replace_budgets(match, [('max_entities',seats*12,count*2+seats*8),('actor_limit',seats*2,count),
        ('body_limit',seats*4,count),('inventory_stacks',seats*32,count*2+seats*8),('inventory_budget_mib',1,64),
        ('economy_budget_mib',1,64),('order_queue_budget_mib',1,64),('identity_budget_mib',1,16)])
    (target/'match.lua').write_text(match)


source, target = map(pathlib.Path, sys.argv[1:3])
target.mkdir(parents=True, exist_ok=True)
mode = sys.argv[3]
if mode == 'hidden':
    hidden(source, target, *map(int, sys.argv[4:6]))
elif mode == 'dense':
    dense(source, target, *map(int, sys.argv[4:6]))
else:
    raise ValueError('unknown fixture mode')
