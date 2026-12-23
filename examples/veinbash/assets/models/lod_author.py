"""Reproducible, editable-source LODs for the original forest and rigged people.
Run Blender --background --threads 2 --python-exit-code 1 --python lod_author.py.
Only writes *_lod{1,2}.{mesh,skmesh}, never changes the source blend, high meshes,
rig palettes, or equipped props. The original source geometry is the authority.
"""
from pathlib import Path
import math
import struct

ROOT = Path(__file__).resolve().parent
import sys
sys.path.insert(0,str(ROOT))
from skeleton_v2 import layout_from_armature, skin_header
UV, TINT = "Authored atlas UV", "Tint"
MESH_ROW = struct.Struct("<11f")
SKIN_ROW = struct.Struct("<11f4I4f")


def source_scene():
    # Keep modifier evaluation independent of the original preview scene and
    # never evaluate or bake Armature modifiers into the rest-space export.
    scene = bpy.data.scenes.new("Temporary LOD authoring")
    bpy.context.window.scene = scene
    return scene.collection


def copy_reduced(obj, destination, ratio, minimum=4):
    copy = obj.copy()
    copy.data = obj.data.copy()
    destination.objects.link(copy)
    copy.name = obj.name + " | reduced"
    for modifier in list(copy.modifiers):
        copy.modifiers.remove(modifier)
    copy.data.calc_loop_triangles()
    target = max(minimum, round(len(copy.data.loop_triangles) * ratio))
    if target < len(copy.data.loop_triangles):
        modifier = copy.modifiers.new("LOD silhouette subdivision reduction", "DECIMATE")
        modifier.decimate_type = "COLLAPSE"
        modifier.ratio = target / len(copy.data.loop_triangles)
        modifier.use_collapse_triangulate = True
        bpy.context.view_layer.objects.active = copy
        copy.select_set(True)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
        copy.select_set(False)
    # Collapse interpolation can extrapolate corner UVs across the padded atlas
    # tile. Every authored part uses exactly one tile; constrain to the actual
    # source part's UV extent rather than sampling an adjacent material.
    source = obj.data.uv_layers[UV].data
    lo = tuple(min(d.uv[i] for d in source) for i in range(2))
    hi = tuple(max(d.uv[i] for d in source) for i in range(2))
    for corner in copy.data.uv_layers[UV].data:
        corner.uv = tuple(max(lo[i], min(hi[i], corner.uv[i])) for i in range(2))
    for corner in copy.data.color_attributes[TINT].data:
        corner.color = tuple(max(0., min(1., c)) for c in corner.color)
    copy.data.update()
    return copy


def reduce_needles(obj, destination, level):
    # The source forest author's curved sprays are individual five-section
    # sheets (10 vertices, 4 adjacent quads). Keep every spray, preserving the
    # crossed, layered canopy. Reduce curvature tessellation rather than
    # collapsing the separate foliage sheets into opaque triangles.
    src = obj.data
    if len(src.vertices) % 10 or len(src.polygons) != len(src.vertices) // 10 * 4:
        raise RuntimeError("Forest source topology changed; review LOD author")
    count = len(src.vertices) // 10
    if count < 10 or (count - 10) % 9:
        raise RuntimeError("Unknown source spray ordering")
    # UVs are coherent per sheet, while tint varies per face.
    uv_by_vertex = {}
    for polygon in src.polygons:
        for index in polygon.loop_indices:
            vertex = src.loops[index].vertex_index
            coord = tuple(src.uv_layers[UV].data[index].uv)
            if vertex in uv_by_vertex and uv_by_vertex[vertex] != coord:
                raise RuntimeError("Unexpected UV seam within a spray")
            uv_by_vertex[vertex] = coord
    verts, faces, coords, colors = [], [], [], []
    for spray in range(count):
        # The first two sprays of a branch cross each other. Keep an extra
        # curvature section on those silhouette-critical sheets in LOD1;
        # leader sprays remain intact as one sheet each in LOD2.
        picks = (0, 2, 4) if level == 1 and (spray >= count - 10 or spray % 9 < 2) else (0, 4)
        start = len(verts)
        for k in picks:
            verts.extend(tuple(src.vertices[spray * 10 + k * 2 + j].co) for j in (0, 1))
        for i, (a, b) in enumerate(zip(picks, picks[1:])):
            faces.append((start + i * 2, start + i * 2 + 1, start + i * 2 + 3, start + i * 2 + 2))
            coords.append([uv_by_vertex[spray * 10 + row * 2 + side]
                           for row, side in ((a, 0), (a, 1), (b, 1), (b, 0))])
            color_samples = [src.color_attributes[TINT].data[src.polygons[spray * 4 + j].loop_start].color
                             for j in range(a, b)]
            colors.append(tuple(sum(c[k] for c in color_samples) / len(color_samples) for k in range(4)))
    data = bpy.data.meshes.new(obj.name + " | reduced sprays")
    data.from_pydata(verts, [], faces)
    data.update()
    result = bpy.data.objects.new(data.name, data)
    destination.objects.link(result)
    result.matrix_world = obj.matrix_world
    for material in src.materials:
        data.materials.append(material)
    data.uv_layers.new(name=UV)
    data.color_attributes.new(name=TINT, type="FLOAT_COLOR", domain="CORNER")
    tex, tint = data.uv_layers[UV], data.color_attributes[TINT]
    for polygon in data.polygons:
        polygon.use_smooth = True
        for index, loop in enumerate(polygon.loop_indices):
            tex.data[loop].uv = coords[polygon.index][index]
            tint.data[loop].color = colors[polygon.index]
    return result


def engine(vec):
    return vec.x, vec.z, -vec.y


def payload(objects, joint_ids=None):
    data = bytearray()
    for obj in objects:
        mesh = obj.data
        mesh.calc_loop_triangles()
        tex, tint = mesh.uv_layers[UV], mesh.color_attributes[TINT]
        matrix = obj.matrix_world.to_3x3().inverted().transposed()
        source_regions = obj.get("valid_atlas_regions")
        tile_count = 4 if joint_ids is not None else 2
        for tri in mesh.loop_triangles:
            if tri.area <= 1e-12:
                raise RuntimeError(f"{obj.name}: zero-area reduced triangle")
            for k in tri.loops:
                vertex = mesh.vertices[mesh.loops[k].vertex_index]
                p = engine(obj.matrix_world @ vertex.co)
                n = engine((matrix @ mesh.corner_normals[k].vector).normalized())
                rgb, t = tuple(tint.data[k].color[:3]), tuple(tex.data[k].uv)
                row = (*p, *rgb, *n, *t)
                region = int(t[0] * tile_count) + int(t[1] * tile_count) * tile_count
                if not all(math.isfinite(x) for x in row) or any(x < 0 or x > 1 for x in t + rgb):
                    raise RuntimeError(f"{obj.name}: invalid reduced vertex")
                if region not in source_regions or abs(math.hypot(*n) - 1) > .001:
                    raise RuntimeError(f"{obj.name}: invalid UV region or normal {region} {source_regions} {n} {t}")
                if joint_ids is None:
                    data.extend(MESH_ROW.pack(*row))
                else:
                    influences = sorted((joint_ids[obj.vertex_groups[g.group].name], g.weight)
                                        for g in vertex.groups if g.weight > 0)
                    total = sum(w for _, w in influences)
                    if not influences or len(influences) > 4 or total <= 0 or not math.isfinite(total):
                        raise RuntimeError(f"{obj.name}: invalid reduced weights")
                    joints = [j for j, _ in influences] + [0] * (4 - len(influences))
                    weights = [w / total for _, w in influences] + [0.] * (4 - len(influences))
                    data.extend(SKIN_ROW.pack(*row, *joints, *weights))
    return data


def index_payload(data, stride):
    """Deduplicate complete serialized vertices, preserving UV/normal seams,
    exact weights, floating-point bits and original triangle order."""
    if len(data) % (3 * stride) or not data:
        raise RuntimeError("Invalid source triangle list")
    unique = bytearray()
    indices = []
    lookup = {}
    for offset in range(0, len(data), stride):
        record = bytes(data[offset:offset + stride])
        index = lookup.get(record)
        if index is None:
            index = len(unique) // stride
            lookup[record] = index
            unique.extend(record)
        indices.append(index)
    restored = b"".join(unique[i * stride:(i + 1) * stride] for i in indices)
    if restored != data:
        raise RuntimeError("Indexed mesh altered source triangle attributes")
    return unique, struct.pack(f"<{len(indices)}I", *indices)


def write_indexed(path, data, layout=None):
    stride = MESH_ROW.size if layout is None else SKIN_ROW.size
    vertices, indices = index_payload(data, stride)
    vertex_count, index_count = len(vertices) // stride, len(indices) // 4
    if layout is None:
        header = struct.pack("<4I", vertex_count, 1, index_count, 1)
    else:
        header = skin_header(layout, vertex_count, index_count)
    path.write_bytes(header + vertices + indices)
    print(path.name, index_count // 3, "triangles", vertex_count, "exact unique vertices",
          f"{len(data)} -> {len(vertices) + len(indices)} payload bytes", flush=True)


def source_regions(obj, tile_count):
    return sorted({int(d.uv[0] * tile_count) + int(d.uv[1] * tile_count) * tile_count
                   for d in obj.data.uv_layers[UV].data})


def forest():
    bpy.ops.wm.open_mainfile(filepath=str(ROOT / "forest.blend"))
    destination = source_scene()
    for name in ("forest_spruce", "forest_pine"):
        source = bpy.data.collections[name]
        for level in (1, 2):
            objects = []
            for obj in source.objects:
                if obj.type != "MESH":
                    continue
                if "needle" in obj.name.lower():
                    result = reduce_needles(obj, destination, level)
                elif obj.name.startswith("Whorl"):
                    # Fine structural wood disappears within the distant crown;
                    # keep the lowest exposed whorl and the continuous trunk.
                    if level == 2 and not obj.name.startswith("Whorl 1 branch"):
                        continue
                    result = copy_reduced(obj, destination, .30 if level == 1 else .20)
                elif obj.name.startswith("Bark trunk"):
                    result = copy_reduced(obj, destination, .65 if level == 1 else .40)
                else:
                    result = copy_reduced(obj, destination, .50 if level == 1 else .25)
                result["valid_atlas_regions"] = source_regions(obj, 2)
                objects.append(result)
            data = payload(objects)
            write_indexed(ROOT / f"{name}_lod{level}.mesh", data)
            for obj in objects:
                bpy.data.objects.remove(obj, do_unlink=True)


def people():
    bpy.ops.wm.open_mainfile(filepath=str(ROOT / "people.blend"))
    destination = source_scene()
    for name in ("roadwarden_rigged", "salvager_rigged"):
        source = bpy.data.collections[name]
        rig = next(obj for obj in source.objects if obj.type == "ARMATURE")
        layout=layout_from_armature(rig.data)
        joint_ids = {b.name: i for i, b in enumerate(rig.data.bones)}
        for b in rig.data.bones:
            if b.parent and joint_ids[b.parent.name] >= joint_ids[b.name]:
                raise RuntimeError("non-parent-first skeleton")
        role=name.removesuffix("_rigged")
        for slot in ("body","torso","legs","boots","headwear"):
            for level in (1,2):
                objects=[]
                for obj in source.objects:
                    if obj.type!="MESH" or obj.get("wear_slot")!=slot or obj.get("equipped_tool"):continue
                    if level==2 and obj.name.startswith(("Skin brow","Narrow eye shadow",
                                                            "Closed mouth seam","Anatomical nose")):continue
                    result=copy_reduced(obj,destination,.40 if level==1 else .19)
                    result["valid_atlas_regions"]=source_regions(obj,4)
                    objects.append(result)
                data=payload(objects,joint_ids)
                key=name if slot=="body" else f"{role}_{slot}"
                write_indexed(ROOT/f"{key}_lod{level}.skmesh",data,layout)
                for obj in objects:bpy.data.objects.remove(obj,do_unlink=True)


if __name__ == "__main__":
    import bpy
    forest()
    people()
