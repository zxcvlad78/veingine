"""Actual Blender source-level fitted anatomy QA, not runtime combat proof.
Matched cameras, exact partitioned native mesh records, original VRIG pose
optional, no synthetic limb recreation or gameplay state injection.
"""
import bpy,pathlib,os,struct,numpy as np
from mathutils import Vector,Matrix
ROOT=pathlib.Path(os.environ['ANATOMY_ART_ROOT']); INPUT=pathlib.Path(os.environ['ANATOMY_ART_INPUT'])
MODELS=ROOT/'export/assets/models';PRIOR=pathlib.Path(os.environ['ANATOMY_PRIOR_MODELS'])
rig=os.environ.get('ANATOMY_QA_RIG','roadwarden');scene=bpy.context.scene;co=scene.camera
C=Matrix(((1,0,0,0),(0,0,-1,0),(0,1,0,0),(0,0,0,1)))
def to_b(p):return Vector((p[0],-p[2],p[1]))
b=(INPUT/'models'/f'{rig}_rigged.rig').read_bytes();magic,version,jc,clips,size=struct.unpack_from('<4s4I',b)
assert magic==b'VRIG' and version==2
wire=b[20:20+size];offset=20+size;names=[];bind=[];o=0
for j in range(jc):
 pa,*m,k=struct.unpack_from('<I12fI',wire,o);o+=56;name=wire[o:o+k].decode('ascii');o+=k;names.append(name)
 inv=Matrix((tuple(m[0:4]),tuple(m[4:8]),tuple(m[8:12]),(0,0,0,1)));bind.append(inv.inverted().translation)
assert o==len(wire)
fore=names.index('forearm.L');hand=names.index('hand.L');elbow=bind[fore];wrist=bind[hand]
knee_l=bind[names.index('shin.L')];knee_r=bind[names.index('shin.R')]
palette=None;pose=os.environ.get('ANATOMY_QA_CLIP')
if pose is not None:
 clip=int(pose);assert 0<=clip<clips
 for c in range(clips):
  count,rate=struct.unpack_from('<If',b,offset);offset+=8
  if c==clip:
   frames=np.frombuffer(b,dtype='<f4',count=count*jc*12,offset=offset).reshape(count,jc,3,4)
   chosen=count//2;palette=frames[chosen].copy();print('Actual native palette',rig,'clip',clip,'frame',chosen,'of',count,'rate',rate);break
  offset+=count*jc*48
 assert palette is not None
 dtype=np.dtype([('pos','<f4',(3,)),('color','<f4',(3,)),('normal','<f4',(3,)),('uv','<f4',(2,)),('joints','<u4',(4,)),('weights','<f4',(4,))])
 for coll in bpy.data.collections:
  if not coll.name.startswith(rig+' reference '):continue
  for ob in coll.objects:
   filename=pathlib.Path(ob['native_source']).name;path=MODELS/filename
   if not path.exists():path=PRIOR/filename
   if not path.exists():path=INPUT/'models'/filename
   data=path.read_bytes();_,v,n,ic,k,w=struct.unpack_from('<4s5I',data)
   assert v==2 and data[24:24+w]==wire
   verts=np.frombuffer(data,dtype=dtype,count=n,offset=24+w)
   assert len(ob.data.vertices)==n
   matrices=palette[verts['joints']]
   position=np.einsum('vjik,vk->vji',matrices[:,:,:,:3],verts['pos'])+matrices[:,:,:,3]
   pos=np.einsum('vji,vj->vi',position,verts['weights'])
   normal=np.einsum('vjik,vk->vji',matrices[:,:,:,:3],verts['normal'])
   normal=np.einsum('vji,vj->vi',normal,verts['weights'])
   normal/=np.maximum(1e-10,np.linalg.norm(normal,axis=1,keepdims=True))
   for i,p in enumerate(pos):ob.data.vertices[i].co=to_b(p)
   ob.data.normals_split_custom_set([to_b(normal[l.vertex_index]) for l in ob.data.loops]);ob.data.update()
 for coll in bpy.data.collections:
  if not coll.name.startswith(rig+'_'):continue
  for ob in coll.objects:
   j=int(ob['skin_joint']);A=Matrix(tuple(tuple(row) for row in palette[j])+((0,0,0,1),))
   ob.matrix_world=C@A@C.inverted() @ ob.matrix_world
A=Matrix(tuple(tuple(row) for row in palette[fore])+((0,0,0,1),)) if palette is not None else Matrix.Identity(4)
arm_center=C@(A@((elbow+wrist)*.5))
outward=(C.to_3x3()@A.to_3x3()@Vector((-1,0,0))).normalized()
leg_center=C@((knee_l+knee_r)*.5);leg_center.z-=.16
regions=('left_arm','right_arm','left_leg','right_leg')
def view(arm=None,legs=(),overview=False,isolated=False,leg_focus=False):
 for coll in scene.collection.children:
  if ' reference ' in coll.name or '_stump_cuff' in coll.name or '_ashwood_left_prosthesis' in coll.name:
   coll.hide_viewport=True;coll.hide_render=True
 def show(name):
  c=bpy.data.collections[name];c.hide_render=False;c.hide_viewport=False
 if not isolated:
  show(rig+' reference retained core')
  for key in regions:
   if key=='left_arm' and arm is not None:continue
   if key in legs:continue
   show(rig+' reference intact '+key)
 suffix='_lod2' if overview else ''
 if arm=='missing':show(rig+'_left_stump_cuff'+suffix)
 elif arm=='installed':show(rig+'_ashwood_left_prosthesis'+suffix)
 for key in legs:show(rig+'_'+key+'_stump_cuff'+suffix)
 if overview:
  center=Vector((0,0,.88));co.location=center+Vector((-2.3,-4.5,5.4));co.data.ortho_scale=15.
 elif leg_focus:
  center=leg_center;co.location=center+Vector((.22,-1.7,.50));co.data.ortho_scale=.95
 else:
  center=arm_center;co.location=center+outward*.85+Vector((0,-.8,.40));co.data.ortho_scale=.72 if not isolated else .60
 co.data.type='ORTHO';co.rotation_euler=(center-co.location).to_track_quat('-Z','Y').to_euler()
 resolution=int(os.environ.get("ANATOMY_QA_RES","720"));scene.render.resolution_x=resolution;scene.render.resolution_y=resolution;scene.render.resolution_percentage=100
scene.render.engine='CYCLES';scene.cycles.device='CPU';scene.cycles.samples=int(os.environ.get('ANATOMY_QA_SAMPLES','32'));scene.cycles.use_denoising=False;scene.render.threads_mode='FIXED';scene.render.threads=1
jobs=[(None,(),False,False,False,'arm-intact'),('missing',(),False,False,False,'arm-missing'),
      ('installed',(),False,False,False,'arm-installed'),('installed',(),False,True,False,'arm-isolated'),
      (None,(),False,False,True,'leg-intact'),(None,('left_leg',),False,False,True,'leg-left-missing'),
      (None,('right_leg',),False,False,True,'leg-right-missing'),(None,('left_leg','right_leg'),False,False,True,'legs-both-missing'),
      (None,(),True,False,False,'rts-intact'),('installed',('left_leg',),True,False,False,'rts-left-replacement-leg-missing'),
      (None,('left_leg','right_leg'),True,False,False,'rts-both-legs-missing')]
selected=os.environ.get('ANATOMY_RENDER_LABELS',','.join(j[-1] for j in jobs)).split(',')
for arm,legs,overview,isolated,leg_focus,label in jobs:
 if label not in selected:continue
 view(arm,legs,overview,isolated,leg_focus);tag=(f'-clip{pose}' if pose is not None else '')+os.environ.get('ANATOMY_QA_TAG','')
 scene.render.filepath=str(ROOT/'qa'/f'{rig}-{label}{tag}.png');bpy.ops.render.render(write_still=True)
