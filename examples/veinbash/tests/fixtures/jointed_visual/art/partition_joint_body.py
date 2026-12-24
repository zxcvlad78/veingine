"""Lossless native VSKM2 partition of authored human naked bodies at existing joints.

This is asset authoring only. Region keys identify actual source skeleton bones;
runtime anatomy hierarchy/gear semantics are authored separately. No mesh
synthesis, skin edits, region cuts inside a bone, or garment changes.
"""
import argparse
import collections
import hashlib
import json
import pathlib
import struct

REGIONS = {
    'left_upper_arm': 'upper_arm.L',
    'left_forearm_only': 'forearm.L',
    'left_hand': 'hand.L',
    'right_upper_arm': 'upper_arm.R',
    'right_forearm_only': 'forearm.R',
    'right_hand': 'hand.R',
    'left_thigh': 'thigh.L',
    'left_shin': 'shin.L',
    'left_foot': 'foot.L',
    'right_thigh': 'thigh.R',
    'right_shin': 'shin.R',
    'right_foot': 'foot.R',
    'neck': 'neck',
    'head': 'head',
}
CORE = {'root', 'pelvis', 'spine', 'chest', 'clavicle.L', 'clavicle.R'}
HEADER = struct.Struct('<4s5I')
VERTEX = struct.Struct('<11f4I4f')
JOINT = struct.Struct('<I12fI')

def load(path):
    data = path.read_bytes()
    magic, version, n, ni, jc, size = HEADER.unpack_from(data)
    if magic != b'VSKM' or version != 2 or len(data) != HEADER.size + size + n * VERTEX.size + ni * 4:
        raise ValueError(f'not an exact VSKM2: {path}')
    wire = data[HEADER.size:HEADER.size + size]
    names, parents, bind = [], [], []
    offset = 0
    for _ in range(jc):
        parent, *matrix, k = JOINT.unpack_from(wire, offset)
        offset += JOINT.size
        names.append(wire[offset:offset + k].decode('ascii'))
        parents.append(parent)
        bind.append(matrix)
        offset += k
    if offset != size or len(set(names)) != jc:
        raise ValueError(f'invalid joint wire: {path}')
    offset = HEADER.size + size
    vertices = [data[offset + i * VERTEX.size:offset + (i + 1) * VERTEX.size] for i in range(n)]
    indices = struct.unpack_from(f'<{ni}I', data, offset + n * VERTEX.size) if ni else range(n)
    if not indices or len(indices) % 3 or max(indices) >= n:
        raise ValueError(f'invalid triangle indices: {path}')
    triangles = [tuple(indices[i:i + 3]) for i in range(0, len(indices), 3)]
    return wire, names, parents, bind, vertices, triangles, bool(ni)

def encode(wire, names, vertices, triangles, indexed):
    output, ids, remap = [], [], {}
    for tri in triangles:
        for i in tri:
            if indexed:
                if i not in remap:
                    remap[i] = len(output)
                    output.append(vertices[i])
                ids.append(remap[i])
            else:
                output.append(vertices[i])
    return (HEADER.pack(b'VSKM', 2, len(output), len(ids), len(names), len(wire)) + wire +
            b''.join(output) + (struct.pack(f'<{len(ids)}I', *ids) if ids else b''))

def parity(vertices, triangles):
    return collections.Counter(b''.join(vertices[i] for i in t) for t in triangles)

def joint_support(vertex):
    v = VERTEX.unpack(vertex)
    return {j for j, w in zip(v[11:15], v[15:]) if w > 0}

def geometry_measure(vertices, triangles):
    # 1e-5 metre coordinate weld measures geometric closure, not topology
    # identity. Exact parity above uses complete original native bytes.
    points = [tuple(round(x, 5) for x in VERTEX.unpack(v)[:3]) for v in vertices]
    ts = [tuple(points[i] for i in t) for t in triangles]
    p = {x for t in ts for x in t}
    e = collections.Counter(tuple(sorted((t[i], t[(i + 1) % 3]))) for t in ts for i in range(3))
    return {'triangles':len(ts), 'welded_vertices':len(p),
            'min_m':[min(v[i] for v in p) for i in range(3)],
            'max_m':[max(v[i] for v in p) for i in range(3)],
            'boundary_edges':sum(n == 1 for n in e.values()),
            'nonmanifold_edges':sum(n > 2 for n in e.values())}

def partition(source, dest):
    wire, names, parents, bind, verts, tri, indexed = load(source)
    if set(names) != set(REGIONS.values()) | CORE:
        raise ValueError(f'not expected authored human rig: {source}')
    authored = {names.index(b): r for r, b in REGIONS.items()}
    supports = [joint_support(v) for v in verts]
    groups = {r: [] for r in ('joint_core', *REGIONS)}
    for t in tri:
        support = set().union(*(supports[i] for i in t))
        if not support or max(support) >= len(names):
            raise ValueError(f'invalid support: {source}')
        regions = {authored[j] for j in support if j in authored}
        if regions and (len(regions) != 1 or len(support) != 1):
            raise ValueError(f'cross-region skin transition needs manual authoring: {source} {support}')
        groups[next(iter(regions)) if regions else 'joint_core'].append(t)
    original = parity(verts, tri)
    assembled = collections.Counter()
    measurements, files = {}, []
    stem = source.stem
    lod = ''
    for suffix in ('_lod1','_lod2'):
        if stem.endswith(suffix):
            stem, lod = stem[:-len(suffix)], suffix
    for region, triangles in groups.items():
        if not triangles:
            raise ValueError(f'missing actual region {region}: {source}')
        path = dest / f'{stem}_{region}{lod}.skmesh'
        payload = encode(wire, names, verts, triangles, indexed)
        path.write_bytes(payload)
        rwire, rnames, rparents, rbind, rverts, rtri, rindexed = load(path)
        assert (rwire, rnames, rparents, rbind, rindexed) == (wire,names,parents,bind,indexed)
        assert sum(len(t) for t in rtri) == sum(len(t) for t in triangles)
        p = parity(rverts,rtri)
        assert p == parity(verts,triangles)
        assembled += p
        measures = geometry_measure(rverts,rtri)
        if region != 'joint_core':
            assert all(joint_support(v) == {names.index(REGIONS[region])} for v in rverts)
            assert measures['boundary_edges'] == 0 and measures['nonmanifold_edges'] == 0, (path, measures)
        measurements[region] = measures
        files.append({'path':path.name,'sha256':hashlib.sha256(payload).hexdigest(),
                      'bytes':len(payload),'region':region,'source':source.name})
    assert assembled == original
    assert sum(m['triangles'] for m in measurements.values()) == len(tri)
    print(source.name, len(tri), '=', '+'.join(str(m['triangles']) for m in measurements.values()), 'native parity PASS')
    return {'source':source.name,'sha256':hashlib.sha256(source.read_bytes()).hexdigest(),
            'rig_wire_sha256':hashlib.sha256(wire).hexdigest(),'triangles':len(tri),
            'regions':measurements},files

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=pathlib.Path)
    parser.add_argument('output',type=pathlib.Path)
    parser.add_argument('qa',type=pathlib.Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    args.qa.mkdir(parents=True,exist_ok=True)
    report,files=[],[]
    for rig in ('roadwarden','salvager'):
        for lod in ('','_lod1','_lod2'):
            entry, assets = partition(args.source/f'{rig}_rigged{lod}.skmesh',args.output)
            report.append(entry); files.extend(assets)
    assert len(files)==90 and len({f['path'] for f in files})==90
    (args.qa/'measurements.json').write_text(json.dumps(report,indent=2)+'\n')
    (args.qa/'native-assets.sha256').write_text(''.join(f"{f['sha256']}  export/models/{f['path']}\n" for f in sorted(files,key=lambda x:x['path'])))
    (args.qa/'candidate.manifest').write_text(''.join(f"models/{f['path']}\n" for f in sorted(files,key=lambda x:x['path'])))
    print('90 assets, six exact distinct body/LOD sources; total bytes',sum(f['bytes'] for f in files))

if __name__ == '__main__':
    main()
