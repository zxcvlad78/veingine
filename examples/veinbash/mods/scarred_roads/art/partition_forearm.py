"""Loss geometry authoring. Splits real original VSKM triangles, never reconstructs.
All core/section native vertex records retained byte-for-byte, same exact v2 bind
contract, no left region removed. Actor body and torso separate.
"""
import pathlib,struct,sys,collections,hashlib
source=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2])
out.mkdir(parents=True,exist_ok=True)
def load(path):
    b=path.read_bytes();magic,version,n,ind,jc,sz=struct.unpack_from('<4s5I',b)
    assert magic==b'VSKM' and version==2 and len(b)==24+sz+n*76+ind*4
    wire=b[24:24+sz];offset=0;names=[]
    for _ in range(jc):
        parent,*m,k=struct.unpack_from('<I12fI',wire,offset);offset+=56
        names.append(wire[offset:offset+k].decode('ascii'));offset+=k
    assert offset==sz
    vertices=[b[24+sz+i*76:24+sz+(i+1)*76] for i in range(n)]
    ids=list(struct.unpack_from(f'<{ind}I',b,24+sz+n*76)) if ind else list(range(n))
    assert len(ids)%3==0 and max(ids)<n
    triangles=[tuple(ids[i:i+3]) for i in range(0,len(ids),3)]
    return jc,wire,names,vertices,triangles,ind!=0
def write(path,jc,wire,vertices,triangles,indexed):
    if indexed:
        remap={};out=[];inds=[]
        for tri in triangles:
            for i in tri:
                if i not in remap:remap[i]=len(out);out.append(vertices[i])
                inds.append(remap[i])
    else:
        out=[vertices[i] for t in triangles for i in t];inds=[]
    b=struct.pack('<4s5I',b'VSKM',2,len(out),len(inds),jc,len(wire))+wire+b''.join(out)
    if inds:b+=struct.pack(f'<{len(inds)}I',*inds)
    path.write_bytes(b)
    return len(out),len(b)
def parity(vertices,triangles):
    # Ordered triangles + complete original native skin vertex bytes.
    return collections.Counter(b''.join(vertices[i] for i in t) for t in triangles)
def touches(v,bones):
    joints=struct.unpack_from('<4I',v,44);weights=struct.unpack_from('<4f',v,60)
    return any(j in bones and w>0 for j,w in zip(joints,weights))
for r in ('roadwarden','salvager'):
    for part in ('rigged','torso'):
        for lod in ('','_lod1','_lod2'):
            orig=source/f'{r}_{part}{lod}.skmesh'
            jc,wire,names,v,tri,indexed=load(orig)
            bones=(names.index('forearm.R'),names.index('hand.R'))
            left=(names.index('forearm.L'),names.index('hand.L'))
            cut=[touches(vertex,bones) for vertex in v]
            keep=[];section=[]
            for t in tri:
                if any(cut[i] for i in t):section.append(t)
                else:keep.append(t)
            assert keep and section and all(not any(touches(v[i],left) for i in t) for t in section)
            core_path=out/f'{r}_{part}_core{lod}.skmesh';region_path=out/f'{r}_{part}_right_forearm{lod}.skmesh'
            cv,cb=write(core_path,jc,wire,v,keep,indexed);rv,rb=write(region_path,jc,wire,v,section,indexed)
            c=load(core_path);d=load(region_path)
            assert c[:3]==d[:3]==(jc,wire,names)
            assert parity(c[3],c[4])+parity(d[3],d[4])==parity(v,tri)
            assert not any(touches(vertex,bones) for vertex in c[3])
            assert len(keep)+len(section)==len(tri)
            print(orig.name,'triangles',len(tri),'=',len(keep),'+',len(section),'vertices',len(v),'->',cv+rv,'bytes',cb+rb,'parity exact PASS')
