"""Insert optional physical inventory viewer style into a copy of authored client Lua.
No physical profile activation or production writes. This is only explicit test authoring.
Usage: stage_client.py source_client.lua output_client.lua
"""
from pathlib import Path
import sys
source=Path(sys.argv[1]);out=Path(sys.argv[2]);assert source.resolve()!=out.resolve()
text=source.read_text();anchor='inventory_popup={input='
assert text.count(anchor)==1
physical='physical={vicinity="Vicinity",read_only="READ-ONLY",body_load="Body load",capacity="Capacity",portrait_size=96},'
out.write_text(text.replace(anchor,'inventory_popup={'+physical+'input=',1))
