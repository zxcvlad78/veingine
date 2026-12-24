"""Native asset verification: exact bind IDs, finite vertices/UVs/color,
valid rigid per-piece bone assignment, nondegenerate tris, all actual poses.
"""
import pathlib,struct,numpy as np,sys,json
root=pathlib.Path(sys.argv[1]);source=pathlib.Path(sys.argv[2]);models=root/'export/assets/models'
dtype=np.dtype([('pos','<f4',(3,)),('color','<f4',(3,)),('normal','<f4',(3,)),('uv','<f4',(2,)),('joints','<u4',(4,)),('weights','<f4',(4,))])
def rig(path):
 b=path.read_bytes();magic,version,jc,clips,size=struct.unpack_from('<4s4I',b)
 assert magic==b'VRIG' and version==2
 wire=b[20:20+size];offset=20+size;frames=[]
 for c in range(clips):
  n,rate=struct.unpack_from('<If',b,offset);offset+=8
  assert n and rate>0
  frames.append(np.frombuffer(b,dtype='<f4',count=n*jc*12,offset=offset).reshape(n,jc,3,4).copy())
  offset+=n*jc*48
 assert offset==len(b)
 names=[];off=0
 for j in range(jc):
  p,*m,k=struct.unpack_from('<I12fI',wire,off);off+=56;names.append(wire[off:off+k].decode());off+=k
 assert off==len(wire)
 return wire,jc,names,np.concatenate(frames)
def mesh(path,wire,jc,pal,allowed):
 b=path.read_bytes();magic,version,n,ind,k,size=struct.unpack_from('<4s5I',b)
 assert (magic,version,k,size)==(b'VSKM',2,jc,len(wire)) and b[24:24+size]==wire
 assert ind%3==0 and len(b)==24+size+n*76+ind*4
 v=np.frombuffer(b,dtype=dtype,count=n,offset=24+size)
 for f in ('pos','color','normal','uv','weights'):assert np.isfinite(v[f]).all()
 assert np.array_equal(np.unique(v['joints']),np.array(sorted(allowed))) and (v['joints']==v['joints'][:,0,None]).all() and (v['weights']==[1,0,0,0]).all()
 assert (v['uv']>=0).all() and (v['uv']<=1).all()
 assert (v['color']>=.6).all() and (v['color']<=1).all() and (v['color'][:,0]==v['color'][:,1]).all() and (v['color'][:,1]==v['color'][:,2]).all()
 assert abs(np.linalg.norm(v['normal'],axis=1)-1).max()<1e-4
 idx=np.frombuffer(b,dtype='<u4',offset=24+size+n*76);assert idx.max()<n
 tile=np.floor(v['uv'][idx].reshape(-1,3,2)*2).astype(int);assert (tile[:,0]==tile[:,1]).all() and (tile[:,0]==tile[:,2]).all()
 tri=v['pos'][idx].reshape(-1,3,3);area=np.linalg.norm(np.cross(tri[:,1]-tri[:,0],tri[:,2]-tri[:,0]),axis=1)*.5
 assert (area>1e-10).all(),(path,float(area.min()))
 lo=[];hi=[]
 for j in allowed:
  points=v['pos'][v['joints'][:,0]==j]
  posed=np.einsum('fij,vj->fvi',pal[:,j,:,:3],points)+pal[:,j,:,3][:,None,:]
  lo.append(posed.min(axis=(0,1)));hi.append(posed.max(axis=(0,1)))
 lo=np.min(lo,axis=0);hi=np.max(hi,axis=0)
 print(path.name,'triangles',len(idx)//3,'verts',n,'bytes',len(b),'pose_bounds',lo.round(5),hi.round(5),'min_area',f'{area.min():.2g}','joint set',allowed)
 return len(idx)//3,lo,hi
bounds={}
original_bounds={'roadwarden':([-0.652,-0.005,-0.509],[0.854,2.383,1.108]),'salvager':([-0.609,-0.005,-0.475],[0.797,2.224,1.034])}
for r in ('roadwarden','salvager'):
 wire,jc,names,pal=rig(source/'models'/f'{r}_rigged.rig');assert jc==20
 upper=names.index('upper_arm.L');fore=names.index('forearm.L');hand=names.index('hand.L');left=names.index('thigh.L');right=names.index('thigh.R')
 lo_all=[];hi_all=[]
 for key,allowed in [('left_stump_cuff',[upper]),('ashwood_left_prosthesis',[upper,fore,hand]),('left_leg_stump_cuff',[left]),('right_leg_stump_cuff',[right])]:
  counts=[]
  for suffix in ('','_lod1','_lod2'):
   count,lo,hi=mesh(models/f'{r}_{key}{suffix}.skmesh',wire,jc,pal,allowed);counts.append(count);lo_all.append(lo);hi_all.append(hi)
  assert counts[0]>counts[1]>counts[2],counts
 lo=np.min(lo_all,axis=0);hi=np.max(hi_all,axis=0);bounds[r]=[lo.tolist(),hi.tolist()]
 print(r,'all',len(pal),'animation palettes bounds',bounds[r])
 old_lo,old_hi=np.array(original_bounds[r]);print('Existing actor authored bounds contain all:',bool((lo>=old_lo).all() and (hi<=old_hi).all()))
(root/'qa'/'pose_bounds.json').write_text(json.dumps(bounds,indent=2))
