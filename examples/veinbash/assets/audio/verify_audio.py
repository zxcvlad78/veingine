#!/usr/bin/env python3
"""Offline asset QA: real Lua content, reviewed PCM onsets, source/clip provenance."""
from pathlib import Path
import hashlib, json, subprocess, wave, array, math
ROOT=Path(__file__).resolve().parent

def require(condition, reason):
    if not condition: raise RuntimeError(reason)

def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    # Execute the shipped authored config with the installed LuaJIT CLI. The
    # runtime independently uses the restricted script/AssetServer validation.
    script='''local c=dofile("audio.lua"); print(c.pcm_budget_mib.."\t"..c.master)
local groups={} for _,g in ipairs(c.groups or {}) do groups[g.id]=g; print("group\t"..g.id.."\t"..g.gain.."\t"..g.peak_budget) end
for _,e in ipairs(c.events) do for _,p in ipairs(e.clips) do local name=type(p)=="table" and p.path or p; local gain=type(p)=="table" and p.gain or 1; print("event\t"..e.event.."\t"..(e.key or "").."\t"..name.."\t"..e.group.."\t"..e.gain*gain*groups[e.group].gain*c.master) end end
for _,z in ipairs(c.ambience) do print("ambient\t"..z.kind.."\t"..z.driver.."\t"..z.day_clip.."\t"..z.group.."\t"..z.day_gain*groups[z.group].gain*c.master); print("ambient\t"..z.kind.."\t"..z.driver.."\t"..z.night_clip.."\t"..z.group.."\t"..z.night_gain*groups[z.group].gain*c.master) end'''
    data=subprocess.check_output(["luajit","-e",script],cwd=ROOT.parent,text=True).splitlines()
    budget_mib,master_text=data[0].split("\t");budget=int(budget_mib)*1024*1024;master=float(master_text)
    groups={row.split("\t")[1]:(float(row.split("\t")[2]),float(row.split("\t")[3])) for row in data[1:] if row.startswith("group\t")}
    require(master*sum(x[1] for x in groups.values())<=.90,"Authored combined bus peak headroom exceeds review limit")
    authored=json.loads((ROOT/"balance_review.json").read_text())
    reviewed={(x["event"],x["resource"],x["clip"]):x for x in authored["rows"]}
    measured={}
    records=json.loads((ROOT/"wav/provenance.json").read_text())
    entries={x["output"]:x for x in records}
    require(len(entries)==len(records),"Duplicate provenance output")
    mixes=json.loads((ROOT/"mixes.json").read_text())
    require(all(x["layers"] and len(x["layers"])>=2 and x["meaning"] for x in mixes),"Unreviewed or unlayered mix")
    used=set(); events=set(); mix_used=set();total=0;worst=0
    for row in data[1:]:
        if row.startswith("group\t"): continue
        kind,key,resource,path,group,level=row.split("\t");name=Path(path).name;gain=float(level)
        require(group in groups and 0<gain<=1,"Invalid authored group or gain: "+path)
        require(path=="audio/wav/"+name and name in entries,"Unreviewed audio path: "+path)
        e=entries[name];p=ROOT/"wav"/name
        require(sha(p)==e["output_sha256"],"PCM changed after review: "+name)
        with wave.open(str(p),"rb") as f:
            rate,frames,ch=f.getframerate(),f.getnframes(),f.getnchannels()
            require(f.getsampwidth()==2 and ch==1 and frames==e["frames"],"Invalid PCM format: "+name)
            if name not in used: total+=frames*ch*4;used.add(name)
            if kind=="event":
                events.add((key,resource))
                record=reviewed.get((key,resource,name))
                require(record is not None and record["group"]==group,"Unreviewed event balance: "+name)
                if name not in measured:
                    samples=array.array("h");samples.frombytes(f.readframes(frames))
                    window=min(len(samples),round(rate*.1));energy=sum(v*v for v in samples[:window]);maximum=energy
                    for i in range(window,len(samples)):
                        energy+=samples[i]*samples[i]-samples[i-window]*samples[i-window]
                        maximum=max(maximum,energy)
                    measured[name]=10*math.log10(maximum/window/(32768**2))
                actual=measured[name]+20*math.log10(gain)
                require(abs(actual-record["near_dbfs_100ms"])<.05,"Measured balance changed: "+name)
                require(abs(actual-record["target_dbfs_100ms"])<=2.5,"Variant too far from reviewed target: "+name)
                onset=e["first_strong_ms"]
                # 35ms source tolerance: at most ~2 simulation ticks, separate
                # from action dispatch, physical device latency not measured.
                require(onset<=35,"Late strong sample onset: "+name)
                require(e["seam_delta_pcm16"]<=2,"One-shot did not fade to silence: "+name)
                worst=max(worst,onset)
            if "layers" in e:
                mix_used.add(name)
                require(e["first_strong_ms"]<=20,"Late authored mix onset: "+name)
        if e.get("source", "").startswith("assets/audio/recordings/"):
            require(e.get("license")=="CC0-1.0" and sha(ROOT/"recordings"/Path(e["source"]).name)==e["sha256"],"Field recording license or SHA mismatch")
        require(e["peak_dbfs"] < -1,"Clipped or unsafe peak: "+name)
    require(total<=budget,"Runtime PCM budget exceeded")
    for m in mixes:
        require(m["output"] in mix_used,"Unused authored mix: "+m["output"])
        for layer in m["layers"]:
            origin,n=layer["source"].rsplit("/",1)
            require(origin in ("wav","Downloads") and Path(n).name==n and len(layer["sha256"])==64,"Untrusted mix provenance")
            if origin=="wav":require(sha(ROOT/"wav"/n)==layer["sha256"],"Recorded layer changed: "+n)
    print(f"PASS: {len(events)} action/material mappings, {len(used)} unique runtime recordings, {len(mix_used)} used layered mixes; strongest-onset threshold worst {worst:.2f}ms; PCM {total} / {budget} bytes; combined conservative authored peak ceiling {master*sum(x[1] for x in groups.values()):.3f}")
if __name__=="__main__": main()
