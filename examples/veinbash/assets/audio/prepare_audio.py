#!/usr/bin/env python3
"""Offline conversion of the owner's provided recordings, never replaces inputs."""
from pathlib import Path
import argparse, hashlib, json, math, subprocess, wave, array

ROOT=Path(__file__).resolve().parent
OUT=ROOT/"wav"
def run(args):
    p=subprocess.run(["ffmpeg","-hide_banner","-nostdin","-threads","1","-filter_threads","1","-filter_complex_threads","1",*args],
                     stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,text=True,check=True)
    return p.stderr
def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()
def duration(path):
    return float(subprocess.check_output(["ffprobe","-v","error","-show_entries","format=duration","-of","csv=p=0",str(path)],text=True))
def metrics(path):
    with wave.open(str(path),"rb") as w:
        frames=w.getnframes();rate=w.getframerate();channels=w.getnchannels()
        samples=array.array("h",w.readframes(frames))
        maximum=max(abs(v) for v in samples)
        rms=math.sqrt(sum(v*v for v in samples)/len(samples))
        seam=max(abs(samples[i]-samples[-channels+i]) for i in range(channels))
        return {"frames":frames,"rate":rate,"channels":channels,"duration":round(frames/rate,5),
                "peak_dbfs":round(20*math.log10(maximum/32768),2),
                "rms_dbfs":round(20*math.log10(rms/32768),2),"seam_delta_pcm16":seam}
def export(src, edit):
    if digest(src)!=edit["sha256"]:
        raise RuntimeError(f"Source changed: {src}; review and author a new edit first")
    start,end=edit["trim_s"]
    if not 0<=start<end<=duration(src)+.001:
        raise RuntimeError(f"Invalid reviewed interval: {src}")
    gain=edit["gain_db"]
    dst=OUT/edit["output"]
    if "loop_crossfade_s" in edit:
        fade=edit["loop_crossfade_s"]
        if not 0<2*fade<end-start: raise RuntimeError(f"Invalid loop seam: {src}")
        filters=f"[0:a]atrim=start={start}:end={end},asetpts=PTS-STARTPTS,asplit=2[a][b];[a]atrim=start={fade},asetpts=PTS-STARTPTS[main];[b]atrim=end={fade},asetpts=PTS-STARTPTS[intro];[main][intro]acrossfade=d={fade}:c1=tri:c2=tri,volume={gain:.4f}dB[out]"
        run(["-y","-i",str(src),"-filter_complex",filters,"-map","[out]","-ar","24000","-ac","1","-c:a","pcm_s16le",str(dst)])
    else:
        trim=f"atrim=start={start:.6f}:end={end:.6f},asetpts=PTS-STARTPTS"
        fade=min(.018,(end-start)/4)
        run(["-y","-i",str(src),"-af",trim+f",volume={gain:.4f}dB,afade=t=in:d=0.004,afade=t=out:st={max(0.,end-start-fade):.6f}:d={fade:.6f}","-ar","32000","-ac","1","-c:a","pcm_s16le",str(dst)])
    return {**edit,**metrics(dst)}
def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--downloads",type=Path,required=True)
    opts=parser.parse_args();OUT.mkdir(exist_ok=True)
    entries=[]
    for edit in json.loads((ROOT/"edits.json").read_text()):
        origin,name=edit["source"].rsplit("/",1)
        if origin not in ("Downloads","assets/audio") or Path(edit["output"]).name!=edit["output"]:
            raise RuntimeError("Invalid edit path")
        src=(opts.downloads if origin=="Downloads" else ROOT)/name
        entries.append(export(src,edit))
    (OUT/"provenance.json").write_text(json.dumps(entries,indent=2)+"\n")
    for e in entries: print(e["output"],e["duration"],e["peak_dbfs"],e["rms_dbfs"],"seam",e["seam_delta_pcm16"])
if __name__=="__main__":main()
