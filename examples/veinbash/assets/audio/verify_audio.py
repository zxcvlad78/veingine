#!/usr/bin/env python3
"""Offline asset QA: real Lua content, reviewed PCM onsets, source/clip provenance."""
from pathlib import Path
import hashlib, json, subprocess, wave
ROOT=Path(__file__).resolve().parent

def require(condition, reason):
    if not condition: raise RuntimeError(reason)

def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    # Execute the shipped authored config with the installed LuaJIT CLI. The
    # runtime independently uses the restricted script/AssetServer validation.
    script='''local c=dofile("audio.lua"); print(c.pcm_budget_mib)
for _,e in ipairs(c.events) do for _,p in ipairs(e.clips) do print("event\\t"..e.event.."\\t"..(e.key or "").."\\t"..p) end end
for _,z in ipairs(c.ambience) do print("ambient\\t"..z.kind.."\\t"..z.driver.."\\t"..z.day_clip); print("ambient\\t"..z.kind.."\\t"..z.driver.."\\t"..z.night_clip) end'''
    data=subprocess.check_output(["luajit","-e",script],cwd=ROOT.parent,text=True).splitlines()
    budget=int(data[0])*1024*1024
    records=json.loads((ROOT/"wav/provenance.json").read_text())
    entries={x["output"]:x for x in records}
    require(len(entries)==len(records),"Duplicate provenance output")
    mixes=json.loads((ROOT/"mixes.json").read_text())
    require(all(x["layers"] and len(x["layers"])>=2 and x["meaning"] for x in mixes),"Unreviewed or unlayered mix")
    used=set(); events=set(); mix_used=set();total=0;worst=0
    for row in data[1:]:
        kind,key,resource,path=row.split("\t"); name=Path(path).name
        require(path=="audio/wav/"+name and name in entries,"Unreviewed audio path: "+path)
        e=entries[name];p=ROOT/"wav"/name
        require(sha(p)==e["output_sha256"],"PCM changed after review: "+name)
        with wave.open(str(p),"rb") as f:
            rate,frames,ch=f.getframerate(),f.getnframes(),f.getnchannels()
            require(f.getsampwidth()==2 and ch==1 and frames==e["frames"],"Invalid PCM format: "+name)
            if name not in used: total+=frames*ch*4;used.add(name)
            if kind=="event":
                events.add((key,resource))
                onset=e["first_strong_ms"]
                # 35ms source tolerance: at most ~2 simulation ticks, separate
                # from action dispatch, physical device latency not measured.
                require(onset<=35,"Late strong sample onset: "+name)
                require(e["seam_delta_pcm16"]<=2,"One-shot did not fade to silence: "+name)
                worst=max(worst,onset)
            if "layers" in e:
                mix_used.add(name)
                require(e["first_strong_ms"]<=20,"Late authored mix onset: "+name)
        require(e["peak_dbfs"] < -1,"Clipped or unsafe peak: "+name)
    require(total<=budget,"Runtime PCM budget exceeded")
    for m in mixes:
        require(m["output"] in mix_used,"Unused authored mix: "+m["output"])
        for layer in m["layers"]:
            origin,n=layer["source"].rsplit("/",1)
            require(origin in ("wav","Downloads") and Path(n).name==n and len(layer["sha256"])==64,"Untrusted mix provenance")
            if origin=="wav":require(sha(ROOT/"wav"/n)==layer["sha256"],"Recorded layer changed: "+n)
    print(f"PASS: {len(events)} action/material mappings, {len(used)} unique runtime recordings, {len(mix_used)} used layered mixes; strongest-onset threshold worst {worst:.2f}ms; PCM {total} / {budget} bytes")
if __name__=="__main__": main()
