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
                "rms_dbfs":round(20*math.log10(rms/32768),2),"seam_delta_pcm16":seam,
                "first_strong_ms":round(next(i for i,v in enumerate(samples) if abs(v)>maximum*.1)*1000/rate/channels,2),
                "output_sha256":digest(path)}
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
        # For newly authored cuts this can be selected explicitly, preserving
        # old byte-exact reviewed edits; fade after resampling to avoid tiny endpoint ringing.
        if edit.get("fade_after_resample"): trim+=",aresample=32000,aformat=channel_layouts=mono"
        run(["-y","-i",str(src),"-af",trim+f",volume={gain:.4f}dB,afade=t=in:d=0.004,afade=t=out:st={max(0.,end-start-fade):.6f}:d={fade:.6f}","-ar","32000","-ac","1","-c:a","pcm_s16le",str(dst)])
    return {**edit,**metrics(dst)}
def export_mix(edit, downloads):
    # Authored, sample-only layering. No noise generation, detector or randomisation.
    output=edit["output"]
    if Path(output).name!=output or not edit["layers"]: raise RuntimeError("Invalid mix output")
    rate=32000
    mixed=array.array("f")
    for layer in edit["layers"]:
        origin,name=layer["source"].rsplit("/",1)
        if origin not in ("Downloads","wav") or Path(name).name!=name: raise RuntimeError("Invalid mix source")
        src=(downloads if origin=="Downloads" else OUT)/name
        if digest(src)!=layer["sha256"]: raise RuntimeError(f"Source changed: {src}")
        start,end=layer["trim_s"]; delay=layer["delay_s"]
        if not 0<=start<end<=duration(src)+.001 or not 0<=delay<=2: raise RuntimeError(f"Invalid mix edit: {src}")
        fade=min(.018,(end-start)/4)
        filt=f"atrim=start={start}:end={end},asetpts=PTS-STARTPTS"
        if "lowpass_hz" in layer: filt+=f",lowpass=f={layer['lowpass_hz']}"
        filt+=f",volume={layer['gain_db']}dB,afade=t=in:d=0.004,afade=t=out:st={end-start-fade}:d={fade}"
        data=subprocess.check_output(["ffmpeg","-hide_banner","-loglevel","error","-nostdin","-threads","1","-filter_threads","1","-i",str(src),"-af",filt,"-ac","1","-ar",str(rate),"-f","f32le","pipe:1"])
        samples=array.array("f");samples.frombytes(data)
        offset=round(rate*delay);need=offset+len(samples)
        if len(mixed)<need:mixed.extend([0.]*(need-len(mixed)))
        for i,value in enumerate(samples): mixed[offset+i]+=value
    if not mixed or max(abs(v) for v in mixed)>=.95:raise RuntimeError(f"Mix has unsafe peak: {output}")
    # Explicit PCM16 quantization, no generated dither; preserve waveform and source layers.
    pcm=array.array("h",(round(v*32767) for v in mixed))
    dst=OUT/output
    with wave.open(str(dst),"wb") as w:
        w.setparams((1,2,rate,len(pcm),"NONE","not compressed"));w.writeframes(pcm.tobytes())
    return {**edit,**metrics(dst)}
def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--downloads",type=Path,required=True)
    parser.add_argument("--mix-only",action="store_true",help="Rebuild only explicitly authored layered recordings")
    opts=parser.parse_args();OUT.mkdir(exist_ok=True)
    entries=[]
    for edit in json.loads((ROOT/"edits.json").read_text()):
        origin,name=edit["source"].rsplit("/",1)
        if origin not in ("Downloads","assets/audio","assets/audio/recordings") or Path(edit["output"]).name!=edit["output"]:
            raise RuntimeError("Invalid edit path")
        src=(opts.downloads if origin=="Downloads" else ROOT/"recordings" if origin=="assets/audio/recordings" else ROOT)/name
        entries.append({**edit,**metrics(OUT/edit["output"])} if opts.mix_only and (OUT/edit["output"]).exists() else export(src,edit))
    for edit in json.loads((ROOT/"mixes.json").read_text()):
        entries.append(export_mix(edit,opts.downloads))
    (OUT/"provenance.json").write_text(json.dumps(entries,indent=2)+"\n")
    for e in entries: print(e["output"],e["duration"],e["peak_dbfs"],e["rms_dbfs"],"seam",e["seam_delta_pcm16"])
if __name__=="__main__":main()
