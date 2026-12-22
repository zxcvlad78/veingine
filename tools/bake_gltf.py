#!/usr/bin/env python3
"""Bake selected CC0 glTF assets to immutable colored, normal-bearing triangle frames.
Skinning and clip evaluation are performed offline; the runtime uploads each frame once.
This importer supports the specific uncompressed glTF 2.0 features used by the source assets.
"""
import base64
import io
import json
import struct
from pathlib import Path
import numpy as np
from PIL import Image

DT={5120:'i1',5121:'u1',5122:'<i2',5123:'<u2',5125:'<u4',5126:'<f4'}
WIDTH={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4,'MAT4':16}

def quaternion(q):
    x,y,z,w=q/np.linalg.norm(q)
    return np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],
                     [2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
                     [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])

def transform(n):
    if 'matrix' in n:return np.array(n['matrix']).reshape(4,4).T
    m=np.eye(4);m[:3,:3]=quaternion(np.array(n.get('rotation',[0,0,0,1.0]))) @ np.diag(n.get('scale',[1,1,1]))
    m[:3,3]=n.get('translation',[0,0,0]);return m

def normalized(a):
    return a/np.maximum(np.linalg.norm(a,axis=-1,keepdims=True),1e-12)

class Gltf:
    def __init__(self,path):
        self.path=path
        if path.suffix=='.glb':
            raw=path.read_bytes(); magic,version,length=struct.unpack_from('<4sII',raw)
            assert magic==b'glTF' and version==2 and length==len(raw)
            chunks={};offset=12
            while offset<len(raw):
                n,kind=struct.unpack_from('<I4s',raw,offset);chunks[kind]=raw[offset+8:offset+8+n];offset+=8+n
            self.j=json.loads(chunks[b'JSON']);self.buffers=[chunks[b'BIN\x00']]
        else:
            self.j=json.loads(path.read_text())
            self.buffers=[self.uri(b['uri']) for b in self.j['buffers']]
        self.nodes=self.j['nodes']
        self.textures=[]
        for t in self.j.get('textures',[]):
            image=self.j['images'][t['source']]
            raw=self.view(image['bufferView']) if 'bufferView' in image else self.uri(image['uri'])
            self.textures.append(np.asarray(Image.open(io.BytesIO(raw)).convert('RGB'))/255.0)
    def uri(self,uri):
        return base64.b64decode(uri.split(',',1)[1]) if uri.startswith('data:') else (self.path.parent/uri).read_bytes()
    def view(self,index):
        v=self.j['bufferViews'][index];a=v.get('byteOffset',0)
        return self.buffers[v['buffer']][a:a+v['byteLength']]
    def accessor(self,index):
        a=self.j['accessors'][index];v=self.j['bufferViews'][a['bufferView']];dt=np.dtype(DT[a['componentType']]);n=WIDTH[a['type']]
        offset=v.get('byteOffset',0)+a.get('byteOffset',0);stride=v.get('byteStride',dt.itemsize*n)
        arr=np.ndarray((a['count'],n),dtype=dt,buffer=self.buffers[v['buffer']],offset=offset,strides=(stride,dt.itemsize)).copy()
        if a.get('normalized'):
            arr=arr.astype(float)/np.iinfo(dt).max
        return arr
    def pose(self,clip,t):
        nodes=[dict(n) for n in self.nodes]
        if clip:
            for c in clip['channels']:
                sampler=clip['samplers'][c['sampler']]
                times=self.accessor(sampler['input'])[:,0];values=self.accessor(sampler['output'])
                i=max(0,min(len(times)-1,int(np.searchsorted(times,t,side='right')-1)));k=min(i+1,len(times)-1)
                f=(t-times[i])/(times[k]-times[i]) if k!=i else 0
                a,b=values[i],values[k]
                if c['target']['path']=='rotation':
                    if np.dot(a,b)<0:b=-b
                    value=normalized((1-f)*a+f*b)
                else:value=(1-f)*a+f*b
                nodes[c['target']['node']][c['target']['path']]=value.tolist()
        world={}
        def visit(i,parent):
            world[i]=parent@transform(nodes[i])
            for child in nodes[i].get('children',[]):visit(child,world[i])
        for i in self.j['scenes'][self.j.get('scene',0)]['nodes']:visit(i,np.eye(4))
        return world
    def mesh(self,clip=None,t=0,extras=None):
        world=self.pose(clip,t);out=[]
        for i,node in enumerate(self.nodes):
            if 'mesh' not in node or i not in world:continue
            if extras is not None and 'skin' not in node and node['name'] not in extras:continue
            for p in self.j['meshes'][node['mesh']]['primitives']:
                assert p.get('mode',4)==4
                a=p['attributes'];pos=self.accessor(a['POSITION']);nor=self.accessor(a['NORMAL'])
                uv=self.accessor(a['TEXCOORD_0']);indices=self.accessor(p['indices'])[:,0]
                material=self.j['materials'][p['material']]['pbrMetallicRoughness']
                tex=self.textures[material['baseColorTexture']['index']]
                # The KayKit gradient atlas supplies palette colors; sample the authored atlas per vertex.
                xi=np.clip((uv[:,0]*tex.shape[1]).astype(int),0,tex.shape[1]-1)
                yi=np.clip((uv[:,1]*tex.shape[0]).astype(int),0,tex.shape[0]-1)
                color=tex[yi,xi]
                hp=np.concatenate((pos,np.ones((len(pos),1))),axis=1)
                if 'skin' in node:
                    skin=self.j['skins'][node['skin']]
                    inv=self.accessor(skin['inverseBindMatrices']).reshape(-1,4,4).transpose(0,2,1)
                    mats=np.array([world[n]@m for n,m in zip(skin['joints'],inv)])
                    joints=self.accessor(a['JOINTS_0']).astype(int);weights=self.accessor(a['WEIGHTS_0'])
                    blended=(mats[joints]*weights[:,:,None,None]).sum(axis=1)
                    pos=np.einsum('nij,nj->ni',blended,hp)[:,:3]
                    nor=normalized(np.einsum('nij,nj->ni',blended[:,:3,:3],nor))
                else:
                    pos=(hp@world[i].T)[:,:3]
                    nor=normalized(nor@np.linalg.inv(world[i][:3,:3]))
                out.append(np.concatenate((pos,color,nor),axis=1)[indices])
        return np.concatenate(out).astype('<f4')
    def bake(self,output,clip_name=None,frames=1,extras=None,normalize_height=None):
        clip=next((x for x in self.j.get('animations',[]) if x['name']==clip_name),None)
        duration=max((float(self.accessor(x['input'])[-1,0]) for x in clip['samplers']),default=1) if clip else 1
        values=[self.mesh(clip,duration*k/frames,extras) for k in range(frames)]
        base=values[0]
        if clip_name:
            idle=next(x for x in self.j['animations'] if x['name']=='Idle')
            reference=self.mesh(idle,0,extras)
        else:reference=base
        lower=reference[:,:3].min(axis=0);upper=reference[:,:3].max(axis=0)
        center=np.array([(lower[0]+upper[0])/2,lower[1],(lower[2]+upper[2])/2])
        scale=normalize_height/(upper[1]-lower[1]) if normalize_height else 1.0
        for v in values:v[:,:3]=(v[:,:3]-center)*scale
        with output.open('wb') as f:
            f.write(struct.pack('<4sIIf',b'RTM1',len(base),frames,duration))
            for v in values:f.write(v.tobytes())
        print(output.name,len(base)//3,'triangles',frames,'frames','bounds',np.round((upper-lower)*scale,3))

def main():
    root=Path(__file__).resolve().parents[1]/'assets'
    source=root/'source/kaykit';output=root/'meshes'
    for name,extras in [('Knight',{'1H_Sword','Badge_Shield','Knight_Helmet','Knight_Cape'}),('Barbarian',{'1H_Axe','Barbarian_Round_Shield','Barbarian_Hat','Barbarian_Cape'})]:
        g=Gltf(source/'characters'/f'{name}.glb')
        for clip,frames in [('Idle',6),('Walking_A',12)]:
            g.bake(output/f'{name.lower()}_{clip.lower()}.rtm',clip,frames,extras,1.35)
    for name,height in [('building_barracks_blue',2.2),('building_barracks_red',2.2),('tree_single_A',2.5),('tree_single_B',2.2),('rock_single_A',.8),('rock_single_C',1.0)]:
        Gltf(source/'medieval'/f'{name}.gltf').bake(output/f'{name}.rtm',normalize_height=height)

if __name__=='__main__':main()
