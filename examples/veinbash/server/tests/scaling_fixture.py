#!/usr/bin/env python3
"""Generate test-only authored content, never runtime seat defaults."""
import math
import pathlib
import sys

def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"Fixture source changed: {before}")
    return text.replace(before, after, 1)

source, target = map(pathlib.Path, sys.argv[1:3])
n = int(sys.argv[3])
cols = math.ceil(math.sqrt(n))
rows = math.ceil(n / cols)
width, height = (cols + 1) * 8, (rows + 1) * 8
starts, players, spawns, deposits = [], [], [], []
for i in range(n):
    p = f"seat{i:03}"
    x, z = -width // 2 + 8 + i % cols * 8 + .5, -height // 2 + 8 + i // cols * 8 + .5
    starts.append(f'{{id="{p}",building="hall",x={x},z={z}}}')
    players.append(f'{{id="{p}",start="{p}",place_at_start=true}}')
    spawns.append(f'{{owner="{p}",definition="worker",x={x+2},z={z-1}}}')
    deposits.append(f'{{id="grove{i}",resource="timber",quantity=10,work_ns=250000000,x={x+3},z={z+2},interact_range=1.1}}')
# Keep all prefab/economy definitions and map source roles shared with the existing
# authored fixture; only test geometry/population/budgets vary by parameter.
s = (source/'veinbash.lua').read_text()
s = replace_once(s, '20*20', f'{width}*{height}')
s = s[:s.index(' map={')] + f' map={{columns={width},rows={height},cell_size=1,costs=costs,starts={{{",".join(starts)}}}}}}}\n'
(target/'veinbash.lua').write_text(s)
m = (source/'match.lua').read_text()
m = m[:m.index(' players=')] + ' players={' + ','.join(players) + '},\n spawns={' + ','.join(spawns) + '},\n' + m[m.index(' appearances='):]
for before, after in [('max_entities=128', f'max_entities={n*12}'), ('actor_limit=8', f'actor_limit={n*2}'), ('body_limit=16', f'body_limit={n*4}'), ('inventory_stacks=128', f'inventory_stacks={n*32}'), ('construction_limit=8', f'construction_limit={n*2}'), ('fog_budget_mib=1', 'fog_budget_mib=4')]:
    m = replace_once(m, before, after)
(target/'match.lua').write_text(m)
e = (source/'economy.lua').read_text()
(target/'economy.lua').write_text(e[:e.index(' deposits=')]+' deposits={'+','.join(deposits)+'}}\n')
(target/'session_catalog.lua').write_text((source/'session_catalog.lua').read_text().replace('Four-player authority fixture',f'{n}-player authority scaling fixture'))
