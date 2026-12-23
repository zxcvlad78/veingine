"""Original Veinbash one-handed melee strike, editable and native clip 7.

Blender --background --threads 2 --python-exit-code 1 --python people_attack_author.py
Run after people_work_author.py. Appends only melee to the prior six authored
clips, preserving every previous bind/clip payload byte. Same 20 joints,
actual tool follows the right-hand attachment if equipped; no invented weapon.
Planted stance, guarded left hand and right-side winding swing, with short
forward strike/follow-through and slower thoughtful recovery. CPU only.
"""
from pathlib import Path
import math
import os
import struct
import sys
import bpy
from mathutils import Matrix
import numpy as np

ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT));sys.dont_write_bytecode=True
os.environ['VEIN_WORK_SOURCE']='people_work.blend'
import people_work_author as work

COUNT=40 # 1.25 s at 32 Hz; authored impact around phase .56.
work.GUIDES['attack']=(
    work.guide(0,(.245,-.18,1.27),(.17,.10,.98),(1,0,0),(.01,0,-.08),.065,-.10,(-.22,-.28,1.29)),
    work.guide(.19,(.29,-.09,1.46),(.52,.25,.81),(0,-1,.12),(.04,.015,-.07),-.015,-.27,(-.17,-.28,1.35)),
    work.guide(.33,(.30,-.10,1.58),(.70,.20,.69),(-.10,-1,.12),(.04,.02,-.08),-.025,-.41,(-.16,-.31,1.34)),
    work.guide(.44,(.19,-.29,1.41),(.31,-.42,.85),(.10,-1,0),(.015,-.045,-.115),.10,-.04,(-.14,-.34,1.38)),
    work.guide(.56,(.015,-.45,1.21),(-.43,-.58,.69),(0,-1,0),(-.035,-.11,-.17),.25,.33,(-.13,-.39,1.42)),
    work.guide(.66,(-.055,-.37,1.12),(-.69,-.18,.71),(0,-1,0),(-.045,-.08,-.16),.23,.43,(-.15,-.36,1.40)),
    work.guide(.83,(.15,-.25,1.24),(-.05,-.16,.98),(1,0,0),(0,-.025,-.095),.08,.06,(-.20,-.28,1.34)),
    work.guide(1,(.245,-.18,1.27),(.17,.10,.98),(1,0,0),(.01,0,-.08),.065,-.10,(-.22,-.28,1.29)))


def first_six(path):
    data=path.read_bytes();layout,c,start=work.rig_read(data);j,_=layout
    if c not in (6,7):raise RuntimeError('expected first six work clips before melee')
    p=start;clips=[];counts=[]
    for _ in range(6):
        n,rate=struct.unpack_from('<If',data,p);p+=8;counts.append(n)
        if rate!=32.:raise RuntimeError('previous clip rates changed')
        clips.append(np.frombuffer(data,dtype='<f4',count=n*j*12,offset=p).reshape(n,j,3,4));p+=n*j*48
    if counts!=[1,32,40,48,40,32]:raise RuntimeError('prior work clip layout changed')
    return work.rig_header(layout,7)+data[start:p],clips


def export():
    pending=[];cargo_lo=np.full(3,np.inf);cargo_hi=np.full(3,-np.inf)
    for name,rig in work.rigs.items():
        path=ROOT/(name+'.rig');header,previous=first_six(path)
        layout=work.layout_from_armature(rig.data)
        if work.rig_read(path.read_bytes())[0]!=layout:raise RuntimeError("attack source bind layout differs")
        palette,action,ok=work.work_action(rig,'attack',COUNT)
        if not ok:raise RuntimeError('melee IK/continuity failed '+rig.name)
        native=header+struct.pack('<If',COUNT,work.RATE)+palette.astype('<f4').tobytes()
        all_frames=np.concatenate(previous+[palette],axis=0);stem='roadwarden' if name=='roadwarden_rigged' else 'salvager'
        meshes=[ROOT/(name+'.skmesh'),ROOT/(name+'_lod1.skmesh'),ROOT/(name+'_lod2.skmesh'),ROOT/(stem+'_axe.skmesh'),ROOT/(stem+'_pickaxe.skmesh')]
        meshes += [ROOT / f"{stem}_{piece}{suffix}.skmesh"
                   for piece in ("torso","legs","boots","headwear")
                   for suffix in ("","_lod1","_lod2")]
        lo,hi=work.mesh_bounds(meshes,all_frames,layout);c_lo,c_hi=work.mesh_bounds(sorted(ROOT.glob(stem+'_cargo_*.skmesh')),all_frames,layout)
        cargo_lo=np.minimum(cargo_lo,c_lo);cargo_hi=np.maximum(cargo_hi,c_hi)
        print(name,'all 7 clip body+tools+LOD padded',np.round(lo-.006,6),np.round(hi+.006,6),'frames',len(all_frames),flush=True)
        print(name,'all 7 clip cargo padded',np.round(c_lo-.006,6),np.round(c_hi+.006,6),flush=True)
        pending.append((path,native))
        rig.animation_data.action=None
        for b in rig.pose.bones:b.matrix_basis=Matrix.Identity(4)
    print('Shared all 7 clip cargo padded min/max',np.round(cargo_lo-.006,6),np.round(cargo_hi+.006,6),flush=True)
    for path,data in pending:path.write_bytes(data)
    work.scene.frame_set(1);bpy.context.window.scene=work.model_scene
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'people_attack.blend'))


if __name__=='__main__':export()
