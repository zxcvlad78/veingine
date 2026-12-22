"""Original timber/stone river bridge for Veinbash.
Reproduce with Blender --background --threads 2 --python-exit-code 1 --python bridge_author.py.
No rendering. The editable source and native indexed mesh share metre units.
Engine X = Blender X; engine Y = Blender Z; engine Z = -Blender Y.
"""
from pathlib import Path
import math
import random
import struct
import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parent
REGIONS = ("masonry", "basalt", "limestone", "timber", "steel", "brass", "team_cloth", "leather",
           "black_iron", "slate", "skin", "banner", "copper", "rag", "door", "ash_stone")
STRIDE, BORDER, TILE, SIZE = 128, 4, 120, 512
UV, TINT = "Authored atlas UV", "Tint"
SPAN, CLEAR_WIDTH, DECK_WIDTH = 12., 4., 5.04
HALF_SPAN, HALF_CLEAR, HALF_DECK = SPAN / 2, CLEAR_WIDTH / 2, DECK_WIDTH / 2
FOUNDATION_DEPTH, DECK_DEPTH, RAIL_HEIGHT = 3., .18, 1.16
rng = random.Random(427)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = "River bridge | original editable metre geometry"
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 1.
with bpy.data.libraries.load(str(ROOT / "sources" / "veinbash.blend"), link=False) as (source, dest):
    dest.materials = ["Veinbash | painted surface atlas"]
surface = dest.materials[0]
if not surface:
    raise RuntimeError("Shared authored PBR surface unavailable")
# The source atlas has packed maps and real ORM/normal nodes. Keep the same
# material; multiply the original base colour by the authored geometry tint.
nodes, links = surface.node_tree.nodes, surface.node_tree.links
bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
base = bsdf.inputs["Base Color"]
old = base.links[0].from_socket
links.remove(base.links[0])
tint_node = nodes.new("ShaderNodeVertexColor")
tint_node.layer_name = TINT
tint_node.location = (-120, 535)
mul = nodes.new("ShaderNodeMixRGB")
mul.blend_type = "MULTIPLY"
mul.inputs[0].default_value = 1
mul.location = (85, 290)
links.new(old, mul.inputs[1])
links.new(tint_node.outputs["Color"], mul.inputs[2])
links.new(mul.outputs[0], base)


def collection(name):
    col = bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col


deck = collection("01 | Hewn transverse timber deck")
frame = collection("02 | Longitudinal beams and crossheads")
abutments = collection("03 | Dressed masonry bank abutments")
pier = collection("04 | River pier with tapered cutwaters")
parapets = collection("05 | Stone posts and timber guard rails")
ironwork = collection("06 | Forged joinery straps")


def atlas_uv(region, u, v):
    i = REGIONS.index(region)
    return ((i % 4 * STRIDE + BORDER + .5 + min(1., max(0., u)) * (TILE - 1)) / SIZE,
            (i // 4 * STRIDE + BORDER + .5 + min(1., max(0., v)) * (TILE - 1)) / SIZE)


def surface_rect(region, grain):
    # Source timber tile contains four individual vertical wood grain boards;
    # choose a single interior band, not four false seams across every plank.
    if grain is not None:
        band = rng.randrange(4)
        return ((band * 30 + 4) / TILE, (band * 30 + 26) / TILE, .025, .975)
    if region in ("basalt", "limestone", "masonry", "ash_stone"):
        # Use the actual interior of one painted stone in a full row of the
        # shared material, avoiding a second repeating mortar grid on each
        # separately modelled ashlar. Coordinates in native v-up convention.
        if region in ("masonry", "ash_stone"):
            x0, x1 = rng.choice(((6, 40), (54, 94)))
            y0, y1 = 57, 76
        else:
            x0, x1 = rng.choice(((6, 55), (69, 111)))
            y0, y1 = 76, 101
        return x0 / TILE, x1 / TILE, 1 - y1 / TILE, 1 - y0 / TILE
    return .08, .92, .08, .92


def make_mesh(col, name, verts, faces, region, color, grain=None):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts, [], faces)
    data.update()
    obj = bpy.data.objects.new(name, data)
    col.objects.link(obj)
    data.materials.append(surface)
    data.uv_layers.new(name=UV)
    data.color_attributes.new(name=TINT, type="FLOAT_COLOR", domain="CORNER")
    tex, tint = data.uv_layers[UV], data.color_attributes[TINT]
    rect = surface_rect(region, grain)
    lo = tuple(min(v[i] for v in verts) for i in range(3))
    hi = tuple(max(v[i] for v in verts) for i in range(3))
    dims = tuple(hi[i] - lo[i] for i in range(3))
    if min(dims) <= 0:
        raise RuntimeError(f"{name}: invalid solid dimensions")
    for polygon in data.polygons:
        # Keep the actual bevel faces faceted; a physically wide bevel catches
        # light without smoothing a flat timber top into a rounded plastic slab.
        polygon.use_smooth = False
        axis = max(range(3), key=lambda i: abs(polygon.normal[i]))
        p, q = ((1, 2), (0, 2), (0, 1))[axis]
        if grain is not None and grain in (p, q):
            if p == grain:
                p, q = q, p
        for k in polygon.loop_indices:
            v = data.vertices[data.loops[k].vertex_index].co
            u, w = (v[p] - lo[p]) / dims[p], (v[q] - lo[q]) / dims[q]
            tex.data[k].uv = atlas_uv(region, rect[0] + (rect[1] - rect[0]) * u,
                                     rect[2] + (rect[3] - rect[2]) * w)
            tint.data[k].color = (*color, 1.)
    obj["authored_surface"] = region
    return obj


def corner_ring(x0, x1, y0, y1, corner, adjust):
    # Small irregular chamfers are expressed as actual geometry. End plank
    # joints can remain flush at x=±6; all top corners still bevel around Y.
    a, b, c, d = (corner * k for k in adjust)
    return [(x0 + a, y0), (x1 - b, y0), (x1, y0 + b), (x1, y1 - c),
            (x1 - c, y1), (x0 + d, y1), (x0, y1 - d), (x0, y0 + a)]


def solid_profile(col, name, rings, region, color, grain=None):
    n = len(rings[0][1])
    if n < 3 or any(len(ring) != n for _, ring in rings):
        raise RuntimeError("Inconsistent closed profile")
    verts = [(x, y, z) for z, ring in rings for x, y in ring]
    faces = [tuple(reversed(range(n)))]
    for k in range(len(rings) - 1):
        for j in range(n):
            i, q = k * n + j, k * n + (j + 1) % n
            faces.append((i, q, q + n, i + n))
    faces.append(tuple((len(rings) - 1) * n + j for j in range(n)))
    return make_mesh(col, name, verts, faces, region, color, grain)


def block(col, name, x0, x1, y0, y1, z0, z1, region, color,
          bevel=.045, grain=None, flush_x=None, worn=False):
    # Four closed profile rings chamfer the horizontal edges as well as the
    # upright corners. No engine primitive or material-only mockup.
    b = min(bevel, (x1 - x0) * .19, (y1 - y0) * .19, (z1 - z0) * .22)
    adjust = tuple(rng.uniform(.72, 1.28) for _ in range(4)) if worn else (1.,) * 4
    rings = []
    for z, inset in ((z0, b * .6), (z0 + b, 0), (z1 - b, 0), (z1, b * .6)):
        left = inset if flush_x != "left" else 0
        right = inset if flush_x != "right" else 0
        rings.append((z, corner_ring(x0 + left, x1 - right, y0 + inset, y1 - inset, b, adjust)))
    return solid_profile(col, name, rings, region, color, grain)


def stone(col, name, x0, x1, y0, y1, z0, z1, cap=False, dark=False, bevel=.05):
    region = "limestone" if cap else "basalt" if dark else "masonry"
    value = rng.uniform(.86, .98)
    color = (value * .88, value * .94, value) if cap else (value, value * .98, value * .94)
    return block(col, name, x0, x1, y0, y1, z0, z1, region, color, bevel, worn=True)


def timber(col, name, x0, x1, y0, y1, z0, z1, grain, bevel=.016, flush_x=None):
    shade = rng.uniform(.77, .98)
    return block(col, name, x0, x1, y0, y1, z0, z1, "timber",
                 (shade, shade * .95, shade * .86), bevel, grain, flush_x, True)


# Individual 4.5-5m long transverse planks fit the exact path endpoints.
# Irregular width/seams and bevels are authored at centimetre scale only.
plank_count = 32
edges = [-HALF_SPAN] + [-HALF_SPAN + SPAN * i / plank_count + rng.uniform(-.041, .041)
                        for i in range(1, plank_count)] + [HALF_SPAN]
joint_width = .008
for i in range(plank_count):
    left = edges[i] + (joint_width * .5 if i else 0)
    right = edges[i + 1] - (joint_width * .5 if i + 1 < plank_count else 0)
    flush = "left" if i == 0 else "right" if i + 1 == plank_count else None
    timber(deck, f"Transverse deck plank {i + 1:02}", left, right, -HALF_DECK, HALF_DECK,
           -DECK_DEPTH, 0., grain=1, bevel=.012, flush_x=flush)

# Six longitudinal bearers carry two manageable 6m spans, resting on three
# substantial stone foundations. Outer beams underpin the stone rail curbs.
for j, y in enumerate((-2.30, -1.48, -.49, .49, 1.48, 2.30)):
    width = .30 if abs(y) > 2. else .27
    for side, (x0, x1) in enumerate(((-HALF_SPAN, 0), (0, HALF_SPAN))):
        timber(frame, f"Longitudinal bearer {j + 1}-{side + 1}", x0, x1,
               y - width / 2, y + width / 2, -.66, -.165, grain=0, bevel=.025)
for i, x in enumerate((-5.49, 0., 5.49)):
    timber(frame, f"Crosshead on foundation {i + 1}", x - .34, x + .34,
           -2.48, 2.48, -.83, -.56, grain=1, bevel=.025)
for i, x in enumerate((-3., 3.)):
    timber(frame, f"Midspan lateral tie {i + 1}", x - .16, x + .16,
           -2.45, 2.45, -.41, -.175, grain=1, bevel=.019)

# End abutments: dressed, stagger-bond masonry courses, broader foundations at
# the bed. The continuous underlying stonework is shaded through each seam.
for sign in (-1, 1):
    label = "West" if sign < 0 else "East"
    def end_bounds(depth):
        return (-HALF_SPAN, -HALF_SPAN + depth) if sign < 0 else (HALF_SPAN - depth, HALF_SPAN)
    x0, x1 = end_bounds(1.05)
    stone(abutments, label + " foundation footing", x0, x1, -2.58, 2.58,
          -FOUNDATION_DEPTH, -2.65, dark=True, bevel=.065)
    course_z = (-2.67, -2.23, -1.79, -1.35, -.91)
    for k in range(len(course_z) - 1):
        x0, x1 = end_bounds(.88 - .037 * k)
        z0, z1 = course_z[k], course_z[k + 1]
        # Stagger the visible vertical joints. Individual blocks touch in the
        # inner volume; the bevel creates the dark mortar recess at the face.
        count = 4 if k % 2 == 0 else 5
        row = [-2.46] + [-2.46 + 4.92 * j / count + rng.uniform(-.065, .065)
                          for j in range(1, count)] + [2.46]
        for j in range(count):
            stone(abutments, f"{label} abutment course {k + 1} ashlar {j + 1}",
                  x0, x1, row[j], row[j + 1], z0, z1, dark=k == 0, bevel=.048)
    x0, x1 = end_bounds(.94)
    stone(abutments, label + " dressed upper cap", x0, x1, -2.53, 2.53,
          -.93, -.73, cap=True, bevel=.037)


# Broad central pier with opposed cutwater noses. Foundation and cap are full
# six-sided solids; the intermediate courses have three actual ashlar blocks
# and individual beveled cutwater stones at both exposed ends.
def pier_outline(w, body, tip):
    return [(-w, -body), (0, -tip), (w, -body), (w, body), (0, tip), (-w, body)]


def cutwater(sign, z0, z1, width, body, tip, k):
    def ring(inset):
        a, b = width - inset, body - .2 * inset
        t = tip - inset
        points = [(-a, b), (a, b), (a * .53, t - .075), (0, t), (-a * .53, t - .075)]
        return points if sign > 0 else [(x, -y) for x, y in reversed(points)]
    b = .035
    rings = [(z0, ring(b)), (z0 + b, ring(0)), (z1 - b, ring(0)), (z1, ring(b))]
    solid_profile(pier, f"Cutwater {'north' if sign > 0 else 'south'} course {k + 1}",
                  rings, "basalt" if k == 0 else "masonry", (.83, .85, .83))


solid_profile(pier, "Pier footing, pointed at both ends", [
    (-FOUNDATION_DEPTH, pier_outline(.64, 2.00, 2.57)),
    (-2.95, pier_outline(.69, 2.06, 2.64)),
    (-2.65, pier_outline(.69, 2.06, 2.64)),
    (-2.60, pier_outline(.61, 2.00, 2.56))], "basalt", (.81, .83, .80))
for k, (z0, z1) in enumerate(zip((-2.62, -2.19, -1.76, -1.33), (-2.19, -1.76, -1.33, -.90))):
    w = .60 - .025 * k
    body, tip = 1.99 - .035 * k, 2.58 - .035 * k
    count = 3 if k % 2 == 0 else 4
    row = [-body] + [-body + 2 * body * j / count + rng.uniform(-.045, .045)
                     for j in range(1, count)] + [body]
    for j in range(count):
        stone(pier, f"Central pier course {k + 1} ashlar {j + 1}",
              -w, w, row[j], row[j + 1], z0, z1, dark=k == 0, bevel=.045)
    for sign in (-1, 1):
        cutwater(sign, z0, z1, w, body, tip, k)
solid_profile(pier, "Dressed pier cap with cutwater profile", [
    (-.93, pier_outline(.57, 1.94, 2.47)),
    (-.89, pier_outline(.65, 2.03, 2.58)),
    (-.77, pier_outline(.65, 2.03, 2.58)),
    (-.73, pier_outline(.60, 1.98, 2.52))], "limestone", (.81, .86, .90))

# Low dressed stone curbs and massive capstones recall the bridge silhouette
# in the art reference. Timber handrails span from bank to central masonry
# posts, rather than a massive unsupported all-masonry wall over a wood deck.
def side_range(sign, inner, outer):
    return (inner, outer) if sign > 0 else (-outer, -inner)


for sign in (-1, 1):
    label = "North" if sign > 0 else "South"
    y0, y1 = side_range(sign, HALF_CLEAR + .025, 2.60)
    for i, (x0, x1) in enumerate(zip((-6., -4., -2., 0., 2., 4.), (-4., -2., 0., 2., 4., 6.))):
        stone(parapets, f"{label} curb sill {i + 1}", x0, x1, y0, y1,
              -.035, .20, dark=True, bevel=.035)
    for i, x in enumerate((-5.58, 0., 5.58)):
        y0, y1 = side_range(sign, HALF_CLEAR + .025, 2.63)
        stone(parapets, f"{label} post {i + 1} plinth", x - .40, x + .40, y0, y1,
              .16, .37, bevel=.052)
        y0, y1 = side_range(sign, HALF_CLEAR + .08, 2.57)
        stone(parapets, f"{label} post {i + 1} chamfered shaft", x - .28, x + .28, y0, y1,
              .35, .91, bevel=.052)
        y0, y1 = side_range(sign, HALF_CLEAR + .02, 2.65)
        # Beveled and tapered crown catches light above the handrail.
        stone(parapets, f"{label} post {i + 1} dressed coping", x - .39, x + .39, y0, y1,
              .88, RAIL_HEIGHT, cap=True, bevel=.068)
    for j, (x0, x1) in enumerate(((-5.31, -.27), (.27, 5.31))):
        y0, y1 = side_range(sign, 2.15, 2.48)
        timber(parapets, f"{label} guard rail {j + 1} massive cap", x0, x1, y0, y1,
               .70, .91, grain=0, bevel=.034)
        y0, y1 = side_range(sign, 2.19, 2.44)
        timber(parapets, f"{label} guard rail {j + 1} lower brace", x0, x1, y0, y1,
               .35, .49, grain=0, bevel=.022)
        x = (x0 + x1) * .5
        y0, y1 = side_range(sign, 2.15, 2.49)
        timber(parapets, f"{label} guard rail {j + 1} mid post", x - .15, x + .15, y0, y1,
               .19, .74, grain=2, bevel=.026)
        # Forged straps at mortised joints, not small high-frequency bolts.
        for n, offset in enumerate((x0 + .22, x1 - .22)):
            y0, y1 = side_range(sign, 2.13, 2.50)
            block(ironwork, f"{label} rail strap {j + 1}-{n + 1}", offset - .065, offset + .065,
                  y0, y1, .77, .92, "black_iron", (.80, .83, .86), bevel=.018)


def validate_and_export():
    # Test the actual geometry and atlas payload, rather than declared size.
    # All deck tops are horizontal at exactly zero and no rail encroaches
    # upon the four-metre lane. Real end-board vertices reach both banks.
    tops = []
    for obj in deck.objects:
        vertices = [v.co for v in obj.data.vertices]
        top = max(v.z for v in vertices)
        if abs(top) > 1e-7:
            raise RuntimeError(f"{obj.name}: walking surface not flush")
        flat = [v for v in vertices if abs(v.z) < 1e-7]
        if len(flat) < 4 or min(v.y for v in flat) > -HALF_CLEAR or max(v.y for v in flat) < HALF_CLEAR:
            raise RuntimeError("Deck clear-width coverage invalid")
        tops.append((min(v.x for v in flat), max(v.x for v in flat)))
    tops.sort()
    max_gap = max(b[0] - a[1] for a, b in zip(tops, tops[1:]))
    if abs(tops[0][0] + HALF_SPAN) > 1e-6 or abs(tops[-1][1] - HALF_SPAN) > 1e-6 or max_gap > .03:
        raise RuntimeError("Deck span/end alignment or joint gap invalid")

    row = struct.Struct("<11f")
    unique, indices, lookup = bytearray(), [], {}
    bounds = [[math.inf] * 3, [-math.inf] * 3]
    for obj in scene.objects:
        if obj.type != "MESH":
            raise RuntimeError("Unexpected non-mesh runtime source")
        data = obj.data
        data.calc_loop_triangles()
        tex, tint = data.uv_layers[UV], data.color_attributes[TINT]
        expected = REGIONS.index(obj["authored_surface"])
        for tri in data.loop_triangles:
            if tri.area <= 1e-11:
                raise RuntimeError(f"{obj.name}: degenerate triangle {tri.area}")
            for k in tri.loops:
                v = data.vertices[data.loops[k].vertex_index].co
                normal = data.corner_normals[k].vector
                p = (v.x, v.z, -v.y)
                n = (normal.x, normal.z, -normal.y)
                rgb = tuple(tint.data[k].color[:3])
                uv = tuple(tex.data[k].uv)
                values = (*p, *rgb, *n, *uv)
                if not all(math.isfinite(x) for x in values) or abs(math.hypot(*n) - 1) > .001:
                    raise RuntimeError(f"{obj.name}: invalid vertex normal or coordinates")
                if any(c < 0 or c > 1 for c in uv + rgb) or int(uv[0] * 4) + 4 * int(uv[1] * 4) != expected:
                    raise RuntimeError(f"{obj.name}: UV outside authored atlas region")
                if p[1] > 1e-7 and abs(p[2]) < HALF_CLEAR - 1e-6:
                    raise RuntimeError(f"{obj.name}: solid obstructs the clear walking deck")
                for i in range(3):
                    bounds[0][i] = min(bounds[0][i], p[i])
                    bounds[1][i] = max(bounds[1][i], p[i])
                rec = row.pack(*values)
                index = lookup.get(rec)
                if index is None:
                    index = len(unique) // row.size
                    lookup[rec] = index
                    unique.extend(rec)
                indices.append(index)
    expected_lo, expected_hi = (-HALF_SPAN, -FOUNDATION_DEPTH, -2.65), (HALF_SPAN, RAIL_HEIGHT, 2.65)
    if any(abs(a - b) > 1e-5 for a, b in zip(bounds[0] + bounds[1], expected_lo + expected_hi)):
        raise RuntimeError(f"Unexpected bridge bounds {bounds}")
    count = len(unique) // row.size
    if len(indices) % 3 or max(indices) >= count:
        raise RuntimeError("Invalid native indices")
    (ROOT / "bridge.mesh").write_bytes(struct.pack("<4I", count, 1, len(indices), 1) + unique +
                                        struct.pack(f"<{len(indices)}I", *indices))
    print("bridge.mesh", len(indices) // 3, "triangles", count, "indexed vertices",
          len(unique) + 4 * len(indices), "GPU payload bytes", flush=True)
    print("actual engine bounds", bounds, "deck top", tops[0][0], tops[-1][1],
          "max seam at walking surface", max_gap, "clear width", CLEAR_WIDTH, flush=True)
    print("source mesh objects", len(scene.objects), "texture slots", len(surface.node_tree.nodes), flush=True)


validate_and_export()
scene["deck_span_m"] = SPAN
scene["clear_width_m"] = CLEAR_WIDTH
scene["walking_height_m"] = 0.
scene["foundation_lowest_m"] = -FOUNDATION_DEPTH
scene["source_reference"] = "Design language of user reference 4; original geometry and shared Veinbash atlas."
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT / "bridge.blend"))
