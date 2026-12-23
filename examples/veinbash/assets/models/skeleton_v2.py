"""Native bind-layout wire for Blender authoring; no clip data in the layout."""
import math
import struct

BLOCK_HEADER = struct.Struct("<I12fI")
SKIN_HEADER = struct.Struct("<4sIIIII")
RIG_HEADER = struct.Struct("<4sIIII")


def layout_from_armature(armature):
    from mathutils import Matrix

    basis = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
    inverse = basis.inverted()
    bones = list(armature.bones)
    ids = {bone.name: i for i, bone in enumerate(bones)}
    if not 0 < len(bones) <= 1024 or len(ids) != len(bones):
        raise ValueError("Invalid joint count or duplicate stable key")
    data = bytearray()
    for i, bone in enumerate(bones):
        key = bone.name.encode("ascii")
        if not 0 < len(key) <= 127 or any(c < 0x21 or c > 0x7e for c in key):
            raise ValueError(f"Invalid stable key: {bone.name!r}")
        parent = ids[bone.parent.name] if bone.parent else 0xffffffff
        if parent != 0xffffffff and parent >= i:
            raise ValueError(f"Parent must precede {bone.name}")
        bind = basis @ bone.matrix_local.inverted() @ inverse
        values = [float(bind[r][c]) for r in range(3) for c in range(4)]
        if not all(math.isfinite(x) for x in values):
            raise ValueError(f"Nonfinite inverse bind: {bone.name!r}")
        data.extend(BLOCK_HEADER.pack(parent, *(x if x else 0. for x in values), len(key)))
        data.extend(key)
    return len(bones), bytes(data)


def rig_header(layout, clips):
    count, bind = layout
    return RIG_HEADER.pack(b"VRIG", 2, count, clips, len(bind)) + bind


def rig_read(raw):
    magic, version, joints, clips, layout_bytes = RIG_HEADER.unpack_from(raw)
    if magic != b"VRIG" or version != 2 or not joints or not clips or not layout_bytes:
        raise ValueError("V2 rig required for native exporter")
    first = RIG_HEADER.size + layout_bytes
    if first >= len(raw):
        raise ValueError("Truncated rig layout")
    p = first
    for _ in range(clips):
        count, rate = struct.unpack_from("<If", raw, p)
        if not count or not math.isfinite(rate) or rate <= 0:
            raise ValueError("Invalid rig clip")
        p += 8 + count * joints * 48
        if p > len(raw):
            raise ValueError("Truncated clip data")
    if p != len(raw):
        raise ValueError("Unexpected trailing rig bytes")
    return (joints, raw[RIG_HEADER.size:first]), clips, first


def skin_header(layout, vertices, indices):
    count, bind = layout
    return SKIN_HEADER.pack(b"VSKM", 2, vertices, indices, count, len(bind)) + bind


def skin_read(raw):
    magic, version, vertices, indices, joints, layout_bytes = SKIN_HEADER.unpack_from(raw)
    start = SKIN_HEADER.size + layout_bytes
    if magic != b"VSKM" or version != 2 or not joints or not vertices or not layout_bytes or len(raw) != start + 76*vertices + 4*indices:
        raise ValueError("Invalid V2 skinned mesh")
    return (joints, raw[SKIN_HEADER.size:start]), vertices, indices, start
