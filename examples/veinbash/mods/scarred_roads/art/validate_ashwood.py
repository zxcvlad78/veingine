"""Offline byte-level verification of exact runtime bind contracts and baked asset data."""
import pathlib,struct,numpy as np,sys,json
root=pathlib.Path(sys.argv[1]);source=pathlib.Path(sys.argv[2])
models=root/'export/assets/models';textures=root/'export/assets/textures'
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
 return wire,jc,np.concatenate(frames)
def mesh(path,wire,jc,pal,forearm):
 b=path.read_bytes();magic,version,n,ind,k,size=struct.unpack_from('<4s5I',b)
 assert (magic,version,k,size)==(b'VSKM',2,jc,len(wire)) and b[24:24+size]==wire
 dtype=np.dtype([('pos','<f4',(3,)),('color','<f4',(3,)),('normal','<f4',(3,)),('uv','<f4',(2,)),('joints','<u4',(4,)),('weights','<f4',(4,))])
 assert dtype.itemsize==76 and ind%3==0 and len(b)==24+size+n*76+ind*4
 v=np.frombuffer(b,dtype=dtype,count=n,offset=24+size)
 for f in ('pos','color','normal','uv','weights'):assert np.isfinite(v[f]).all()
 assert (v['joints']==forearm).all() and (v['weights']==[1,0,0,0]).all()
 assert (v['uv']>=0).all() and (v['uv']<=1).all()
 assert (v['color']>=.6).all() and (v['color']<=1).all() and (v['color'][:,0]==v['color'][:,1]).all() and (v['color'][:,1]==v['color'][:,2]).all(), 'vertex tint must be achromatic authored edge shading'
 assert abs(np.linalg.norm(v['normal'],axis=1)-1).max()<1e-4
 idx=np.frombuffer(b,dtype='<u4',offset=24+size+n*76)
 assert idx.max()<n
 tile=np.floor(v['uv'][idx].reshape(-1,3,2)*2).astype(int)
 assert (tile[:,0]==tile[:,1]).all() and (tile[:,0]==tile[:,2]).all(), 'a triangle crosses material atlas tile'
 tri=v['pos'][idx].reshape(-1,3,3);area=np.linalg.norm(np.cross(tri[:,1]-tri[:,0],tri[:,2]-tri[:,0]),axis=1)*.5
 assert (area>1e-10).all(),(path,float(area.min()))
 posed=np.einsum('fij,vj->fvi',pal[:,forearm,:,:3],v['pos'])+pal[:,forearm,:,3][:,None,:]
 lo=posed.min(axis=(0,1));hi=posed.max(axis=(0,1))
 print(path.name,'triangles',len(idx)//3,'verts',n,'bytes',len(b),'pose_bounds',lo.round(5),hi.round(5),'min_area',f'{area.min():.2g}')
 return len(idx)//3,lo,hi
bounds={}
for r in ('roadwarden','salvager'):
 wire,jc,pal=rig(source/'models'/f'{r}_rigged.rig');assert jc==20
 names=[];off=0
 for j in range(jc):
  p,*m,k=struct.unpack_from('<I12fI',wire,off);off+=56;names.append(wire[off:off+k].decode());off+=k
 assert off==len(wire)
 lo_all=[];hi_all=[]
 for side,key in (('L','left'),('R','right')):
  joint=names.index(f'forearm.{side}');counts=[]
  for suffix in ('','_lod1','_lod2'):
   count,lo,hi=mesh(models/f'{r}_ashwood_{key}_armature{suffix}.skmesh',wire,jc,pal,joint);counts.append(count);lo_all.append(lo);hi_all.append(hi)
  assert counts[0]>counts[1]>counts[2],counts
 bounds[r]=[np.min(lo_all,axis=0).tolist(),np.max(hi_all,axis=0).tolist()]
 print(r,'all',len(pal),'animation palettes bounds',bounds[r])
for name in ('albedo','normal','orm'):
 b=(textures/f'ashwood_armature_{name}.tex').read_bytes();w,h=struct.unpack_from('<2I',b)
 assert w==h==512 and len(b)==8+w*h*4
 a=np.frombuffer(b[8:],dtype=np.uint8).reshape(h,w,4);assert (a[:,:,3]==255).all()
 print(name,'range',a.reshape(-1,4).min(axis=0),a.reshape(-1,4).max(axis=0))
 if name=='normal':assert abs(np.linalg.norm(a[:,:,:3]/127.5-1,axis=2)-1).max()<.008
 if name=='orm':
  for j in range(2):
   for i in range(2):
    tile=a[j*256:(j+1)*256,i*256:(i+1)*256,:3]
    assert np.ptp(tile[:,:,0])>0 and np.ptp(tile[:,:,1])>0
(root/'qa'/'pose_bounds.json').write_text(json.dumps(bounds,indent=2))
