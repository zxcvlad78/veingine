"""Exact authored human region triangle partitions, no mesh reconstruction.
Four distal regions match actual Scarred human left_arm/right_arm and
left_leg/right_leg loss: forearm+hand, lower leg+foot. Existing right files
verified byte-identical to prior authored mod asset, not duplicated.
Boots have no geometric core; no dummy file emitted.
"""
import pathlib,struct,sys,collections,hashlib
source=pathlib.Path(sys.argv[1]); prior=pathlib.Path(sys.argv[2]);out=pathlib.Path(sys.argv[3])
out.mkdir(parents=True,exist_ok=True)
regions=(('left_forearm',('forearm.L','hand.L')),('right_forearm',('forearm.R','hand.R')),
         ('left_lower_leg',('shin.L','foot.L')),('right_lower_leg',('shin.R','foot.R')))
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
def encode(jc,wire,vertices,triangles,indexed):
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
    return b,len(out)
def parity(vertices,triangles):return collections.Counter(b''.join(vertices[i] for i in t) for t in triangles)
def touches(v,bones):
    joints=struct.unpack_from('<4I',v,44);weights=struct.unpack_from('<4f',v,60)
    return any(j in bones and w>0 for j,w in zip(joints,weights))
emitted=[]
for r in ('roadwarden','salvager'):
    for part in ('rigged','torso','legs','boots'):
        for lod in ('','_lod1','_lod2'):
            orig=source/f'{r}_{part}{lod}.skmesh'
            jc,wire,names,v,tri,indexed=load(orig)
            bones=[tuple(names.index(j) for j in js) for _,js in regions]
            cut=[[touches(vertex,b) for vertex in v] for b in bones]
            groups=[[] for _ in range(len(regions)+1)]
            for t in tri:
                matches=[i for i,mask in enumerate(cut) if any(mask[j] for j in t)]
                assert len(matches)<=1,(orig,'ambiguous original triangle')
                groups[matches[0]+1 if matches else 0].append(t)
            assert all(not touches(v[j],b) for t in groups[0] for j in t for b in bones)
            before=parity(v,tri);after=collections.Counter();counts=[];new_vertices=0
            for i,triangles in enumerate(groups):
                if not triangles:counts.append(0);continue
                suffix='anatomy_core' if i==0 else regions[i-1][0]
                dst=out/f'{r}_{part}_{suffix}{lod}.skmesh'
                data,vn=encode(jc,wire,v,triangles,indexed)
                old=prior/dst.name
                if old.exists():
                    assert suffix=='right_forearm' and data==old.read_bytes(),('prior right partition changed',dst.name)
                    verified=old
                    print('  preserved exact existing',dst.name,hashlib.sha256(data).hexdigest()[:12])
                else:
                    dst.write_bytes(data);verified=dst;emitted.append(dst.name)
                c=load(verified);assert c[:3]==(jc,wire,names)
                after+=parity(c[3],c[4]);counts.append(len(c[4]));new_vertices+=vn
            assert after==before and sum(counts)==len(tri)
            if part=='boots':assert not groups[0] and groups[3] and groups[4]
            print(orig.name,'tris',len(tri),'=',counts,'verts',len(v),'->',new_vertices,'full native triangle parity PASS')
(out.parent.parent/'partition-generated.manifest').write_text(''.join(f'models/{p}\n' for p in sorted(emitted)))
print('New partition assets',len(emitted),'(existing right bytes not duplicated)')
