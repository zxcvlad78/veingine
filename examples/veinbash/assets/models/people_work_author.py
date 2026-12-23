"""Original Veinbash planted work actions, appended to the existing native rigs.

Blender --background --threads 2 --python-exit-code 1 --python people_work_author.py
Reads people.blend (same skeleton/bind), preserves original native idle/walk
records byte-for-byte, saves editable people_work.blend and only revises .rig
palettes. Clip IDs in scenario config are 1-based: 3 axe chop (40f), 4 pickaxe
mine (48f), 5 construction alignment (40f), 6 handling (32f), all 32Hz.
Own action paths, measured joint lengths, planted-foot IK, actual tool local
grip frames; no external motion or asset. No rendering, no GPU.
"""
from pathlib import Path
import math
import os
import struct
import bpy
from mathutils import Matrix, Vector, Quaternion
import numpy as np

ROOT=Path(__file__).resolve().parent
import sys
sys.path.insert(0,str(ROOT))
from skeleton_v2 import layout_from_armature, rig_header, rig_read, skin_read
RATE=32.
CLIPS=(('chop',40),('mine',48),('construct',40),('handle',32))
BASIS=Matrix(((1,0,0,0),(0,0,1,0),(0,-1,0,0),(0,0,0,1)))
INV_BASIS=BASIS.inverted()
ARM_POLES={}
ARM_AXIS_TRACE=None

bpy.ops.wm.open_mainfile(filepath=str(ROOT/os.environ.get('VEIN_WORK_SOURCE','people.blend')))
model_scene=next(s for s in bpy.data.scenes if s.name=='People | original articulated models')
rigs={name:next(o for o in bpy.data.collections[name].objects if o.type=='ARMATURE')
      for name in ('roadwarden_rigged','salvager_rigged')}
# Rig-only authoring dependency graph avoids evaluating hundreds of original
# skinned mesh parts on every iterative IK update. Original editable model
# and preview scenes remain present in the new .blend.
scene=bpy.data.scenes.get('Work action authoring | rig-only') or bpy.data.scenes.new('Work action authoring | rig-only')
scene.render.fps=int(RATE)
for rig in rigs.values():
    if rig.name not in scene.objects:scene.collection.objects.link(rig)
bpy.context.window.scene=scene


def smooth(t):return t*t*(3.-2.*t)


def vec(value):return Vector(value)


def normalized(v):
    if v.length<1e-7:raise RuntimeError('invalid author guide axis')
    return v.normalized()


def basis(up,side):
    up=normalized(up);side=normalized(side-up*up.dot(side));return Matrix((up,side,up.cross(side))).transposed()


def actor_scale(rig):return rig.data.bones['pelvis'].length/.16


def guide(t,grip,axis,cut,shift,lean,twist,left=None):
    return (t,vec(grip),vec(axis),vec(cut),vec(shift),float(lean),float(twist),vec(left) if left is not None else None)


# Measured hand guides in the unscaled original character (height ~1.84m).
# Feet, torso, arms and carried tool are solved against these authored targets.
# Contact portions are short; load-up and recovery are longer, avoiding a
# mechanical symmetric metronome. Left support remains on the tool shaft for
# chop/mine and works independently during hand assembly and cargo handling.
GUIDES={
 'chop':(
  guide(0,(.075,-.145,1.35),(.12,-.06,.99),(0,-1,0),(.01,0,-.09),.06,-.06),
  guide(.21,(.16,-.08,1.49),(.44,.16,.89),(0,-1,0),(.035,.025,-.07),-.04,-.30),
  guide(.37,(.16,-.12,1.61),(.70,.18,.69),(-.13,-1,.12),(.04,.02,-.08),-.03,-.38),
  guide(.47,(.12,-.25,1.43),(.34,-.16,.93),(0,-1,0),(.005,-.025,-.115),.08,-.08),
  guide(.58,(.04,-.36,1.18),(-.19,-.22,.96),(0,-1,0),(-.025,-.055,-.15),.17,.23),
  guide(.67,(-.035,-.31,1.10),(-.43,-.23,.87),(0,-1,0),(-.04,-.06,-.15),.19,.34),
  guide(.82,(.070,-.17,1.33),(.03,-.17,.98),(0,-1,0),(.005,-.015,-.09),.08,.03),
  guide(1,(.075,-.145,1.35),(.12,-.06,.99),(0,-1,0),(.01,0,-.09),.06,-.06)),
 'mine':(
  guide(0,(.055,-.15,1.32),(.10,-.31,.94),(0,0,-1),(.01,0,-.09),.09,0),
  guide(.23,(.15,-.065,1.46),(.15,.16,.98),(0,-1,-.35),(.015,.005,-.07),-.025,-.08),
  guide(.41,(.11,-.10,1.60),(.10,.59,.80),(0,-1,-.10),(.015,-.01,-.075),-.065,-.05),
  guide(.53,(.08,-.32,1.12),(.05,-.96,.28),(0,0,-1),(0,-.035,-.145),.20,.04),
  guide(.62,(.07,-.32,.87),(.03,-.55,-.835),(0,0,-1),(0,-.095,-.29),.34,.08),
  guide(.70,(.09,-.28,.91),(.05,-.70,-.71),(0,0,-1),(0,-.085,-.27),.31,.06),
  guide(.85,(.075,-.22,1.16),(.09,-.89,.45),(0,0,-1),(.005,-.02,-.12),.12,.02),
  guide(1,(.055,-.15,1.32),(.10,-.31,.94),(0,0,-1),(.01,0,-.09),.09,0)),
 'construct':(
  # Assembly without a fictitious hammer: left hand reaches to align and
  # press real material, right keeps the actually carried tool upright and
  # clear to the side. Torso lowers against the planted working stance.
  guide(0,(.34,-.10,1.05),(.18,.08,.98),(1,0,0),(.01,0,-.08),.08,-.02,(-.28,-.20,1.13)),
  guide(.22,(.31,-.10,.93),(.18,.16,.97),(1,0,0),(-.035,-.035,-.16),.20,.12,(-.17,-.37,.99)),
  guide(.46,(.29,-.13,.91),(.27,.12,.95),(1,0,0),(-.055,-.055,-.20),.29,.18,(-.08,-.46,.92)),
  guide(.63,(.30,-.10,.96),(.22,.08,.97),(1,0,0),(-.025,-.025,-.15),.22,.10,(-.12,-.43,1.02)),
  guide(.84,(.33,-.10,1.08),(.20,.08,.98),(1,0,0),(.015,0,-.07),.08,-.02,(-.24,-.24,1.19)),
  guide(1,(.34,-.10,1.05),(.18,.08,.98),(1,0,0),(.01,0,-.08),.08,-.02,(-.28,-.20,1.13))),
 'handle':(
  # Loading/unloading: bend to reachable load, lift to chest and adjust
  # harness near the left shoulder. Actual cargo mesh remains inventory-bound.
  guide(0,(.34,-.10,1.04),(.15,.14,.97),(1,0,0),(0,0,-.06),.06,0,(-.23,-.20,1.08)),
  guide(.23,(.32,-.13,.86),(.26,.17,.95),(1,0,0),(-.025,-.03,-.20),.28,.13,(-.18,-.34,.88)),
  guide(.43,(.30,-.14,.83),(.25,.22,.93),(1,0,0),(-.035,-.05,-.23),.32,.14,(-.17,-.35,.84)),
  guide(.65,(.33,-.12,1.03),(.20,.12,.97),(1,0,0),(-.02,-.02,-.10),.12,-.02,(-.08,-.26,1.25)),
  guide(.81,(.33,-.10,1.08),(.15,.10,.98),(1,0,0),(0,0,-.055),.04,-.16,(-.14,-.045,1.44)),
  guide(1,(.34,-.10,1.04),(.15,.14,.97),(1,0,0),(0,0,-.06),.06,0,(-.23,-.20,1.08)))
}


def sample(kind,t):
    keys=GUIDES[kind]
    for k in range(len(keys)-1):
        a,b=keys[k:k+2]
        if a[0]<=t<=b[0]+1e-9:
            q=smooth(min(1.,max(0.,(t-a[0])/(b[0]-a[0]))))
            v=[a[i].lerp(b[i],q) for i in range(1,5)]
            v.extend(a[i]*(1.-q)+b[i]*q for i in (5,6))
            v.append(a[7].lerp(b[7],q) if a[7] is not None else None)
            return v
    raise RuntimeError('guide outside a cycle')


def world_rotation(bone,R):
    m=R.to_4x4()@bone.matrix.copy();m.translation=bone.head.copy();bone.matrix=m
    bpy.context.view_layer.update()


def orient_chain_bone(bone,rest_bone,head,tail,plane,rest_plane):
    """Stable anatomical roll from the two-bone bend plane. A shortest-arc
    quaternion from rest becomes singular when the arm crosses overhead;
    preserve rest roll in the actual IK plane instead."""
    y=normalized(tail-head)
    rest_y=normalized(rest_bone.tail_local-rest_bone.head_local)
    rest_x=normalized(rest_bone.matrix_local.to_3x3().col[0])
    roll=math.atan2(rest_y.dot(rest_plane.cross(rest_x)),rest_plane.dot(rest_x))
    x=normalized(Quaternion(y,roll)@plane)
    z=normalized(x.cross(y));x=normalized(y.cross(z))
    m=Matrix((x,y,z)).transposed().to_4x4();m.translation=head;bone.matrix=m
    bpy.context.view_layer.update()


def solve_two(rig,first,second,goal,pole):
    """Length-preserving two-bone IK. Clamp only physical reach, then measure
    remaining target error. The caller rejects unreasonable guide deviation."""
    bones=rig.data.bones;pose=rig.pose.bones
    head=pose[first].head.copy();delta=goal-head;dist=delta.length;axis=normalized(delta)
    if first.startswith('upper_arm.'):
        side=first[-1]
        if ARM_AXIS_TRACE is not None:ARM_AXIS_TRACE[side].append(tuple(axis))
    l1=bones[first].length;l2=bones[second].length
    reach=max(abs(l1-l2)+.004,min(l1+l2-.008,dist));target=head+axis*reach
    a=(l1*l1-l2*l2+reach*reach)/(2*reach)
    bend=normalized(pole-axis*pole.dot(axis))
    elbow=head+axis*a+bend*math.sqrt(max(0,l1*l1-a*a))
    plane=normalized((elbow-head).cross(target-elbow))
    rest_plane=normalized((bones[first].tail_local-bones[first].head_local).cross(bones[second].tail_local-bones[second].head_local))
    orient_chain_bone(pose[first],bones[first],head,elbow,plane,rest_plane)
    orient_chain_bone(pose[second],bones[second],pose[second].head.copy(),target,plane,rest_plane)
    if (pose[second].tail-target).length>4e-5:raise RuntimeError('two-bone reach mismatch')
    return target,abs(reach-dist)


def tool_frame(rig,kind):
    """Tool donor hand local vectors. Fitted alternates use exactly the same
    source/destination local length ratio as tool_fit_author.py, so grips
    and head/tip follow real authored native props, not a cosmetic socket."""
    donor=rigs['salvager_rigged' if kind=='chop' else 'roadwarden_rigged']
    d=donor.data.bones['hand.R'];b=rig.data.bones['hand.R'];s=actor_scale(donor)
    ratio=b.length/d.length;inv=d.matrix_local.inverted()
    grip=d.head_local+vec((0,-.025,-.065))*s
    top=grip+vec((.017,-.08,.43 if kind=='chop' else .58))*s
    tip=top+vec((.237,0,.018) if kind=='chop' else (.35,0,-.055))*s
    local_grip=(inv@grip)*ratio;local_top=(inv@top)*ratio;local_tip=(inv@tip)*ratio
    shaft=normalized(local_top-local_grip)
    side=inv.to_3x3()@vec((1,0,0))
    return local_grip,local_top,local_tip,basis(shaft,side)


def hand_grip(rig,side):
    b=rig.data.bones['hand.'+side];s=actor_scale(rig);inv=b.matrix_local.inverted()
    g=inv@(b.head_local+vec((0,-.025,-.065))*s)
    return g,basis(inv.to_3x3()@vec((0,0,1)),inv.to_3x3()@vec((1,0,0)))


def place_hand(rig,side,grip,R,local_grip):
    pose=rig.pose.bones
    wrist=grip-R@local_grip
    actual,miss=solve_two(rig,'upper_arm.'+side,'forearm.'+side,wrist,ARM_POLES.get(side,vec(((-1 if side=='L' else 1)*.52,.23,-1))))
    b=pose['hand.'+side];m=R.to_4x4();m.translation=actual;b.matrix=m
    bpy.context.view_layer.update()
    if (b.head-actual).length>3e-5:raise RuntimeError('hand disconnected from wrist')
    return b.matrix@local_grip,miss


def pose_work(rig,kind,t):
    bones=rig.data.bones;pose=rig.pose.bones;s=actor_scale(rig)
    grip,shaft,cut,shift,lean,twist,left=sample(kind,t)
    for b in pose:b.rotation_mode='QUATERNION';b.matrix_basis=Matrix.Identity(4)
    bpy.context.view_layer.update()
    pelvic=pose['pelvis'];rest=bones['pelvis'].matrix_local
    pm=Matrix.Rotation(twist*.30,4,'Z')@rest;pm.translation=bones['pelvis'].head_local+shift*s
    pelvic.matrix=pm;bpy.context.view_layer.update()
    # Planted staggered stance, same foot sole orientation as the original bind.
    max_leg=0.
    for side,sign in (('L',-1),('R',1)):
        f=bones['foot.'+side];ankle=f.head_local+vec((sign*.024,(-.065 if side=='L' else .065),0))*s
        actual,miss=solve_two(rig,'thigh.'+side,'shin.'+side,ankle,vec((sign*.12,-1,0)))
        max_leg=max(max_leg,miss)
        m=f.matrix_local.copy();m.translation=actual;pose['foot.'+side].matrix=m;bpy.context.view_layer.update()
        if (pose['foot.'+side].head-ankle).length>3e-5:raise RuntimeError('work foot moved from authored stance')
    if max_leg>3e-5:raise RuntimeError('unreachable work stance')
    world_rotation(pose['spine'],Matrix.Rotation(lean*.65,3,'X')@Matrix.Rotation(twist*.24,3,'Z'))
    world_rotation(pose['chest'],Matrix.Rotation(lean*.35,3,'X')@Matrix.Rotation(twist*.67,3,'Z'))
    # Eyes/head follow the target with a controlled pitch; neck keeps continuity.
    h=pose['head'];m=Matrix.Rotation(.08+lean*.72,4,'X')@bones['head'].matrix_local;m.translation=h.head.copy();h.matrix=m
    bpy.context.view_layer.update()
    shaft=normalized(shaft)
    if kind in ('chop','mine'):
        lg,lt,tip,localbasis=tool_frame(rig,kind)
        dest=basis(shaft,cut);R=dest@localbasis.transposed()
        actual,right_miss=place_hand(rig,'R',grip*s,R,lg)
        # Left hand is positioned down the actual rigid shaft, not an arbitrary
        # pose. Move the desired grasp closer to right grip for shorter arms.
        gl,lb=hand_grip(rig,'L');lr=dest@lb.transposed()
        # The supporting hand may naturally slide down the shaft as the
        # worker cocks the tool. Choose the closest reachable point to the
        # nominal two-hand separation, not a detached free wrist.
        offset=actual-lr@gl-pose['upper_arm.L'].head
        along=offset.dot(shaft);perp=(offset-shaft*along).length
        reach=bones['upper_arm.L'].length+bones['forearm.L'].length-.010
        span=math.sqrt(max(0,reach*reach-perp*perp))
        low=max(.10*s,along-span);high=min(.36*s,along+span)
        separation=min(high,max(low,.16*s)) if low<=high else min(.36*s,max(.10*s,along))
        support=actual-shaft*separation
        left_actual,left_miss=place_hand(rig,'L',support,lr,gl)
        tip_world=pose['hand.R'].matrix@tip
        support_error=(left_actual-support).length
    else:
        # Keep the actual equipped tool in the right hand, upright/retracted.
        gr,rb=hand_grip(rig,'R');R=basis(shaft,cut)@rb.transposed()
        actual,right_miss=place_hand(rig,'R',grip*s,R,gr)
        gl,lb=hand_grip(rig,'L');lr=Matrix.Rotation(.65+lean*.55,3,'X')@bones['hand.L'].matrix_local.to_3x3()
        left_actual,left_miss=place_hand(rig,'L',left*s,lr,gl)
        tip_world=actual;support_error=0.
    return right_miss,left_miss,support_error,tuple(tip_world),tuple(actual),tuple(left_actual)


def rows(m):return tuple(float(m[r][k]) for r in range(3) for k in range(4))


def choose_pole(axes,side):
    """Choose a single anatomically plausible outward/back/down bend guide
    for the complete authored arm path. Maximize its angular separation
    from *every* wrist axis, so projection cannot pass through a pole
    singularity as the hammer/axe swings overhead. This is offline art
    authoring only; no runtime optimization, no per-frame snapping."""
    axes=np.asarray(axes,dtype=np.float64)
    sign=-1. if side=='L' else 1.
    preferred=np.asarray((sign*.60,.45,-.60));preferred/=np.linalg.norm(preferred)
    best=None
    for x in (.22,.45,.72,1.):
        for y in (.08,.35,.72,1.):
            for z in (-1.,-.66,-.32,0.,.26,.55):
                p=np.asarray((sign*x,y,z));p/=np.linalg.norm(p)
                proj=axes@p;bend=p[None,:]-axes*proj[:,None]
                length=np.linalg.norm(bend,axis=1);slack=float(length.min())
                if slack<.16:continue
                bend/=length[:,None]
                ang=np.arccos(np.clip(np.sum(bend*np.roll(bend,-1,axis=0),axis=1),-1,1))
                turn=float(ang.max());outside=sign*bend[:,0]
                score=2.*slack-.45*turn+.18*float(p@preferred)+.16*float(outside.mean())-.20*max(0.,-float(outside.min()))
                if best is None or score>best[0]:best=(score,p,slack,turn)
    if best is None:raise RuntimeError('no stable anatomical arm pole')
    print('Arm bend guide',side,tuple(np.round(best[1],3)),'minimum projected slack',best[2],'max bend turn degrees',math.degrees(best[3]),flush=True)
    return vec(best[1])


def work_action(rig,kind,count):
    rig.animation_data_create();action=bpy.data.actions.new(rig.name+' | work '+kind)
    action.use_fake_user=True;rig.animation_data.action=None
    ordered=list(rig.data.bones);bind=[b.matrix_local.inverted() for b in ordered]
    global ARM_AXIS_TRACE
    ARM_POLES.clear();ARM_AXIS_TRACE={'L':[],'R':[]}
    for frame in range(count):pose_work(rig,kind,frame/count)
    for side,axes in ARM_AXIS_TRACE.items():ARM_POLES[side]=choose_pole(axes,side)
    ARM_AXIS_TRACE=None
    records=[];metrics=[];previous={}
    # Evaluate from independent pose guides and record all frames including
    # the exact repeated loop seam; only the nonduplicate samples are exported.
    for frame in range(count+1):
        scene.frame_set(frame+1)
        rig.animation_data.action=None
        metric=pose_work(rig,kind,frame/count);metrics.append(metric)
        records.append(tuple(rows(BASIS@rig.pose.bones[b.name].matrix@inv@INV_BASIS) for b,inv in zip(ordered,bind)))
        transforms={b.name:(b.location.copy(),b.rotation_quaternion.copy()) for b in rig.pose.bones}
        rig.animation_data.action=action
        for b in rig.pose.bones:
            loc,q=transforms[b.name]
            if b.name in previous and q.dot(previous[b.name])<0:q.negate()
            b.location=loc;b.rotation_quaternion=q;previous[b.name]=q.copy()
            b.keyframe_insert('location',frame=frame+1);b.keyframe_insert('rotation_quaternion',frame=frame+1)
    rig.animation_data.action=None
    seam=max(abs(a-b) for joint0,joint1 in zip(records[0],records[-1]) for a,b in zip(joint0,joint1))
    if seam>1e-5:raise RuntimeError('work loop seam mismatch')
    right=max(m[0] for m in metrics);left=max(m[1] for m in metrics);support=max(m[2] for m in metrics)
    tips=[m[3] for m in metrics];lo=[min(p[i] for p in tips) for i in range(3)];hi=[max(p[i] for p in tips) for i in range(3)]
    # A two-handed visible tool must not visibly detach from the left grasp.
    # Report actual clamp corrections and reject excessive errors to refine guides.
    print(rig.name,kind,'loop seam',seam,'right/left IK clamp',right,left,'support',support,'worst right/left/support phase',tuple(max(range(len(metrics)),key=lambda i:metrics[i][k])/count for k in range(3)),'tool tip Blender bounds',lo,hi,flush=True)
    palette=np.asarray(records[:-1],dtype=np.float32).reshape(count,len(ordered),3,4)
    rotation=palette[:,:,:,:3];relative=np.swapaxes(rotation,-1,-2)@np.roll(rotation,-1,axis=0)
    angles=np.degrees(np.arccos(np.clip((np.trace(relative,axis1=-1,axis2=-2)-1)/2.,-1.,1.)))
    worst=np.unravel_index(angles.argmax(),angles.shape)
    max_angle=float(angles[worst]);print('Adjacent sample rotation',max_angle,'degrees at frame',int(worst[0]),'bone',ordered[worst[1]].name,flush=True)
    ok=right<=.035 and left<=.035 and support<=.008 and max_angle<=45.
    for b in rig.pose.bones:b.matrix_basis=Matrix.Identity(4)
    bpy.context.view_layer.update()
    return palette,action,ok


def base_records(path):
    data=path.read_bytes();layout,c,start=rig_read(data);j,_=layout
    if c not in (2,6,7):raise RuntimeError('unexpected original rig, inspect before changing')
    clips=[];p=start
    for _ in range(2):
        count,rate=struct.unpack_from('<If',data,p);p+=8
        clips.append(np.frombuffer(data,dtype='<f4',count=count*j*12,offset=p).reshape(count,j,3,4));p+=count*j*48
    if clips[0].shape[0]!=1 or clips[1].shape[0]!=32:raise RuntimeError('original idle/walk sample counts changed')
    return rig_header(layout,6)+data[start:p],clips


def mesh_bounds(paths,palettes,expected_layout):
    lo=np.full(3,np.inf);hi=np.full(3,-np.inf)
    dtype=np.dtype([('pos','<f4',(3,)),('attrs','<f4',(8,)),('joints','<u4',(4,)),('weights','<f4',(4,))])
    for path in paths:
        raw=path.read_bytes();layout,n,k,start=skin_read(raw)
        if layout!=expected_layout:raise RuntimeError("mismatched bind layout "+path.name)
        data=np.frombuffer(raw,dtype=dtype,count=n,offset=start);pos=np.hstack((data['pos'],np.ones((n,1),dtype=np.float32)))
        # All original/high and reduced, both tools, all cargo props; exact
        # skin weighted vertices in every palette, not approximate joint AABBs.
        for p in palettes:
            x=np.einsum('nvij,nj,nv->ni',p[data['joints']],pos,data['weights'],optimize=True)
            lo=np.minimum(lo,x.min(axis=0));hi=np.maximum(hi,x.max(axis=0))
    return lo,hi


def export_all():
    pending=[];errors=[];cargo_lo=np.full(3,np.inf);cargo_hi=np.full(3,-np.inf)
    for name,rig in rigs.items():
        if tuple(b.name for b in rig.data.bones)!=tuple(b.name for b in next(iter(rigs.values())).data.bones):raise RuntimeError('shared rig layout diverged')
        path=ROOT/(name+'.rig');header,base=base_records(path);native=bytearray(header);actions=[];all_frames=list(base)
        layout=layout_from_armature(rig.data)
        if rig_read(path.read_bytes())[0]!=layout:raise RuntimeError("work source bind layout differs")
        for kind,count in CLIPS:
            palette,action,ok=work_action(rig,kind,count)
            if not ok:errors.append(rig.name+' '+kind)
            native.extend(struct.pack('<If',count,RATE));native.extend(palette.astype('<f4').tobytes());actions.append(action);all_frames.append(palette)
        if errors:continue
        palettes=np.concatenate(all_frames,axis=0);stem='roadwarden' if name=='roadwarden_rigged' else 'salvager'
        meshes=[ROOT/(name+'.skmesh'),ROOT/(name+'_lod1.skmesh'),ROOT/(name+'_lod2.skmesh'),ROOT/(stem+'_axe.skmesh'),ROOT/(stem+'_pickaxe.skmesh')]
        meshes += [ROOT / f"{stem}_{piece}{suffix}.skmesh"
                   for piece in ("torso","legs","boots","headwear")
                   for suffix in ("","_lod1","_lod2")]
        lo,hi=mesh_bounds(meshes,palettes,layout)
        c_lo,c_hi=mesh_bounds(sorted(ROOT.glob(stem+'_cargo_*.skmesh')),palettes,layout);cargo_lo=np.minimum(cargo_lo,c_lo);cargo_hi=np.maximum(cargo_hi,c_hi)
        print(name,'body + both tools + LOD conservative padded min/max',np.round(lo-.006,6),np.round(hi+.006,6),'total frames',len(palettes),flush=True)
        print(name,'cargo padded min/max',np.round(c_lo-.006,6),np.round(c_hi+.006,6),flush=True)
        pending.append((path,native))
        # Actions kept as independent editable assets; leave the original
        # rest pose/world geometry unchanged, not permanently posed.
        rig.animation_data.action=None
        for b in rig.pose.bones:b.matrix_basis=Matrix.Identity(4)
    if errors:raise RuntimeError('unreachable work arm guides: '+', '.join(errors))
    print('Shared cargo padded min/max',np.round(cargo_lo-.006,6),np.round(cargo_hi+.006,6),flush=True)
    # All checks first, then replace the two native resources as one batch.
    for path,data in pending:path.write_bytes(data)
    scene.frame_set(1)
    bpy.context.window.scene=model_scene
    bpy.context.preferences.filepaths.save_version=0 # no redundant authoring backup
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'people_work.blend'))


if __name__=='__main__':
    export_all()
