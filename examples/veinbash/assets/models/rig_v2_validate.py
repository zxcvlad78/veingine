"""Staged rig migration report: exact layout/clip checks, cargo fit and pose AABBs."""
import argparse
from pathlib import Path
import struct
import numpy as np
from skeleton_v2 import rig_read, skin_read

VERTEX = np.dtype([("pos","<f4",(3,)),("rgb","<f4",(3,)),("normal","<f4",(3,)),
                   ("uv","<f4",(2,)),("joints","<u4",(4,)),("weights","<f4",(4,))])
ROLE_RIG = {"roadwarden":"roadwarden_rigged","salvager":"salvager_rigged","ash_wolf":"ash_wolf"}
CARGO = ("timber","iron","stone","plank","iron_ingot")


def palette(raw, count, clips, offset):
    payload = []
    for _ in range(clips):
        n, _ = struct.unpack_from("<If", raw, offset)
        offset += 8
        payload.append(np.frombuffer(raw,"<f4",count=n*count*12,offset=offset).reshape(n,count,3,4))
        offset += n*count*48
    return np.concatenate(payload, axis=0)


def data(path, expected):
    raw = path.read_bytes()
    layout, n, k, offset = skin_read(raw)
    if layout != expected:
        raise ValueError(f"{path}: wrong canonical bind records")
    vertices = np.frombuffer(raw,VERTEX,count=n,offset=offset)
    indices = np.frombuffer(raw,"<u4",count=k,offset=offset+76*n)
    if (k and (k%3 or np.max(indices)>=n)) or (not k and n%3):
        raise ValueError(f"{path}: invalid triangle indices")
    if np.max(vertices["joints"])>=layout[0] or np.any(vertices["weights"]<0) or not np.allclose(vertices["weights"].sum(axis=1),1,atol=1e-4):
        raise ValueError(f"{path}: malformed joint indices or weights")
    if not all(np.isfinite(vertices[field]).all() for field in ("pos","rgb","normal","uv","weights")):
        raise ValueError(f"{path}: nonfinite vertex")
    return vertices, indices


def joint(layout, wanted):
    count, bind = layout
    p = 0
    for i in range(count):
        fields = struct.unpack_from("<I12fI",bind,p)
        key = bind[p+56:p+56+fields[-1]].decode("ascii")
        if key == wanted:
            matrix = np.identity(4)
            matrix[:3,:] = np.asarray(fields[1:-1]).reshape(3,4)
            return i, matrix
        p += 56+fields[-1]
    raise ValueError("Missing cargo chest key")


def cargo_local(vertices, indices, layout):
    i, inverse = joint(layout,"chest")
    used = vertices[indices] if len(indices) else vertices
    if np.any(used["joints"][:,0]!=i) or not np.array_equal(used["weights"][:,0],np.ones(len(used))) or np.any(used["weights"][:,1:]):
        raise ValueError("Cargo has non-rigid socket weights")
    coords = np.hstack((used["pos"],np.ones((len(used),1)))) @ inverse.T
    normal = used["normal"] @ np.linalg.inv(inverse[:3,:3])
    normal /= np.linalg.norm(normal,axis=1)[:,None]
    return coords, normal, used["rgb"], used["uv"]


def bounds(vertices, poses):
    lo = np.full(3,np.inf); hi = np.full(3,-np.inf)
    pos = np.hstack((vertices["pos"],np.ones((len(vertices),1),dtype=np.float32)))
    for pose in poses:
        xyz = np.einsum("nvij,nj,nv->ni",pose[vertices["joints"]],pos,vertices["weights"],optimize=True)
        lo=np.minimum(lo,xyz.min(axis=0));hi=np.maximum(hi,xyz.max(axis=0))
    return lo,hi


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("models",type=Path)
    parser.add_argument("--baseline",type=Path,help="legacy asset directory; compare exact clip bytes")
    args=parser.parse_args()
    layouts={}
    for role, name in ROLE_RIG.items():
        raw=(args.models/f"{name}.rig").read_bytes()
        layout, clips, start=rig_read(raw);layouts[role]=layout
        poses=palette(raw,layout[0],clips,start)
        if args.baseline:
            original=(args.baseline/f"{name}.rig").read_bytes()
            if original[:4]==b"VRIG":
                old_layout, old_clips, old_start=rig_read(original)
                if old_layout!=layout or old_clips!=clips:raise ValueError(f"{name}: baseline layout/clip count")
            else:
                joints, old_clips=struct.unpack_from("<2I",original)
                old_start=8+52*joints
                if joints!=layout[0] or old_clips!=clips:raise ValueError(f"{name}: legacy baseline clip count")
            if raw[start:]!=original[old_start:]:raise ValueError(f"{name}: earlier animation clip bytes changed")
        paths=sorted(args.models.glob(f"{role}*.skmesh"))
        expected=3 if role=="ash_wolf" else 24
        if len(paths)!=expected:raise ValueError(f"{role}: expected {expected} V2 assets, got {len(paths)}")
        for group in (False,True):
            pairs=[]
            for path in paths:
                if ("_cargo_" in path.name)!=group:continue
                vertices,_=data(path,layout);pairs.append(bounds(vertices,poses))
            if pairs:
                low=np.min([pair[0] for pair in pairs],axis=0)-.006
                high=np.max([pair[1] for pair in pairs],axis=0)+.006
                print(role,"cargo" if group else "body/tool/hair","bounds",np.floor(low*1e6)/1e6,np.ceil(high*1e6)/1e6,
                      "meshes",len(pairs),"pose samples",len(poses))
    for key in CARGO:
        rows=[]
        for role in ("roadwarden","salvager"):
            raw=data(args.models/f"{role}_cargo_{key}.skmesh",layouts[role])
            rows.append(cargo_local(*raw,layouts[role]))
        for source,target in zip(rows[0],rows[1]):
            if source.shape!=target.shape or not np.allclose(source,target,atol=2e-6,rtol=0):
                raise ValueError(f"{key}: retarget did not preserve actual chest-local geometry/material")
    print("51 V2 skinned outputs and all five paired chest fits validated")


if __name__=="__main__":
    main()
