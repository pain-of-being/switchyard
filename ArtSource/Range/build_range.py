"""Build the original works and prepare both CC0 scans for instancing in Unreal. Units are metres."""

import math
from pathlib import Path

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
SCANS = HERE / "Scans"
bpy.ops.wm.read_factory_settings(use_empty=True)
MATS = {}


def material(name):
    if name not in MATS:
        MATS[name] = bpy.data.materials.new(name)
    return MATS[name]


def axes(point):
    return (point[0], -point[1], point[2])


class Kit:
    def __init__(self, name):
        self.name = name
        self.vertices, self.faces, self.slots = [], [], []

    def rings(self, rings, slot):
        start = len(self.vertices)
        n = len(rings[0])
        for ring in rings:
            self.vertices.extend(axes(v) for v in ring)
        self.faces.append(tuple(start + i for i in range(n)))
        for j in range(len(rings) - 1):
            a = start + n * j
            for i in range(n):
                k = (i + 1) % n
                self.faces.append((a + i, a + n + i, a + n + k, a + k))
        self.faces.append(tuple(start + (len(rings) - 1) * n + i for i in reversed(range(n))))
        self.slots.extend([slot] * (2 + (len(rings) - 1) * n))

    def box(self, x, y, z, w, d, h, slot, bevel=0.035):
        a, b, c = w / 2, d / 2, h / 2
        e = min(bevel, a * 0.28, b * 0.28, c * 0.28)
        outline = [
            (a - e, b),
            (-a + e, b),
            (-a, b - e),
            (-a, -b + e),
            (-a + e, -b),
            (a - e, -b),
            (a, -b + e),
            (a, b - e),
        ]
        rings = []
        for height, inset in [(-c, e), (-c + e, 0), (c - e, 0), (c, e)]:
            rings.append([(x + u * (1 - inset / a), y + v * (1 - inset / b), z + height) for u, v in outline])
        self.rings(rings, slot)

    def beam(self, a, b, radius, slot, sides=8):
        a, b = Vector(a), Vector(b)
        axis = (b - a).normalized()
        helper = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((0, 1, 0))
        u = axis.cross(helper).normalized()
        v = axis.cross(u)
        radial = [
            radius * (u * math.cos(math.tau * i / sides) + v * math.sin(math.tau * i / sides))
            for i in range(sides)
        ]
        self.rings([[center + r for r in radial] for center in (a, b)], slot)

    def lattice(self, a, b, height, bays, radius, slot):
        a, b = Vector(a), Vector(b)
        up = Vector((0, 0, height))
        self.beam(a, b, radius, slot)
        self.beam(a + up, b + up, radius, slot)
        for i in range(bays):
            p = a.lerp(b, i / bays)
            q = a.lerp(b, (i + 1) / bays)
            self.beam(p, q + up, radius * 0.64, slot)
            self.beam(p + up, q, radius * 0.64, slot)
            self.beam(p, p + up, radius * 0.63, slot)

    def rails(self, a, b, count):
        a, b = Vector(a), Vector(b)
        for z in (0.48, 0.98):
            h = Vector((0, 0, z))
            self.beam(a + h, b + h, 0.035, "YardOchre")
        for i in range(count + 1):
            p = a.lerp(b, i / count)
            self.beam(p, p + Vector((0, 0, 1.02)), 0.045, "YardAlloy")

    def letters(self, word, origin, size, along, slot="YardWhite"):
        # Font is triangulated into this same mesh. Local character Y runs up the face.
        curve = bpy.data.curves.new("stencil", "FONT")
        curve.body, curve.size, curve.align_x, curve.align_y = word, size, "CENTER", "CENTER"
        curve.resolution_u = 3
        obj = bpy.data.objects.new("lettering", curve)
        bpy.context.collection.objects.link(obj)
        ev = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        mesh = ev.to_mesh()
        mesh.calc_loop_triangles()
        start = len(self.vertices)
        along = Vector(along)
        for v in mesh.vertices:
            p = Vector(origin) - along * v.co.x + Vector((0, 0, v.co.y))
            self.vertices.append(axes(p))
        for tri in mesh.loop_triangles:
            self.faces.append(tuple(start + i for i in tri.vertices))
            self.slots.append(slot)
        ev.to_mesh_clear()
        bpy.data.objects.remove(obj, do_unlink=True)
        bpy.data.curves.remove(curve)

    def finish(self):
        mesh = bpy.data.meshes.new(self.name)
        mesh.from_pydata(self.vertices, [], self.faces)
        mesh.update()
        keys = list(dict.fromkeys(self.slots))
        for k in keys:
            mesh.materials.append(material(k))
        uv = mesh.uv_layers.new(name="SurfaceMetres")
        for p, k in zip(mesh.polygons, self.slots):
            p.material_index = keys.index(k)
            n = p.normal
            for j in p.loop_indices:
                v = mesh.vertices[mesh.loops[j].vertex_index].co
                if abs(n.z) > max(abs(n.x), abs(n.y)):
                    uv.data[j].uv = (v.x, v.y)
                elif abs(n.x) > abs(n.y):
                    uv.data[j].uv = (v.y if n.x > 0 else -v.y, v.z)
                else:
                    uv.data[j].uv = (-v.x if n.y > 0 else v.x, v.z)
        bpy.context.collection.objects.link(bpy.data.objects.new(self.name, mesh))


def service_crane():
    k = Kit("SM_ServiceCrane")
    for x in (-2.45, 2.45):
        for y in (-2.25, 2.25):
            k.box(x, y, 0.64, 1.85, 1.85, 1.28, "YardConcrete", 0.13)
            k.box(x, y, 1.3, 1.2, 1.2, 0.20, "YardAlloy")
            k.box(x, y, 8.60, 0.54, 0.56, 14.6, "YardOchre")
        for level in range(5):
            z = 1.6 + 2.78 * level
            k.beam((x, -2.24, z), (x, 2.24, z + 2.74), 0.16, "YardOchre")
            k.beam((x, 2.24, z), (x, -2.24, z + 2.74), 0.16, "YardOchre")
            k.beam((x, -2.24, z), (x, 2.24, z), 0.13, "YardSteel")
    for y in (-2.25, 2.25):
        k.lattice((-2.45, y, 4.45), (2.45, y, 4.45), 4.05, 2, 0.14, "YardOchre")
        k.lattice((-2.45, y, 10), (2.45, y, 10), 4.65, 2, 0.14, "YardOchre")
    k.box(0, 0, 15.86, 6.4, 6, 0.58, "YardSteel")
    # Beam and trolley span the service apron inward from the left perimeter.
    for x in (-1.28, 1.28):
        k.lattice((x, -7.2, 16.1), (x, 22.0, 16.1), 2.20, 12, 0.17, "YardOchre")
    for i in range(13):
        y = -7.2 + 29.2 * i / 12
        k.beam((-1.28, y, 18.3), (1.28, y, 18.3), 0.12, "YardOchre")
        if i < 12:
            k.beam((-1.28, y, 18.3), (1.28, y + 29.2 / 12, 18.3), 0.105, "YardSteel")
    k.box(0, -5.9, 17.15, 3.4, 3.6, 3.0, "YardSteel", 0.16)
    for y in (-7.0, -6.3, -5.6, -4.9):
        k.box(0, y, 17.16, 3.5, 0.10, 2.65, "YardAlloy")
    k.box(0, 15.1, 15.90, 3.25, 2.15, 0.8, "YardSteel")
    for x in (-0.75, 0.75):
        k.beam((x, 15.1, 15.5), (x * 0.34, 15.1, 11.8), 0.047, "YardSteel")
    k.box(0, 15.1, 11.65, 1.05, 0.65, 0.48, "YardOchre")
    k.beam((0, 15.1, 11.5), (0, 15.1, 10.8), 0.12, "YardAlloy")
    k.beam((0, 15.1, 10.78), (0, 15.45, 10.72), 0.12, "YardAlloy")
    k.beam((0, 15.45, 10.72), (0, 15.64, 11.03), 0.10, "YardAlloy")
    # Cab, access ladder, counterweight and a load warning beacon.
    k.box(-2.5, 2.4, 14.82, 2.2, 2.8, 2.15, "YardOchre", 0.13)
    k.box(-3.63, 2.4, 15.05, 0.06, 2.33, 1.02, "YardGlass")
    k.box(-2.5, 3.82, 15.05, 1.78, 0.07, 1.02, "YardGlass")
    for y in (-0.32, 0.32):
        k.beam((-2.83, y, 1.4), (-2.83, y, 15.62), 0.045, "YardAlloy")
    for i in range(36):
        z = 1.62 + i * 0.385
        k.beam((-2.85, -0.32, z), (-2.85, 0.32, z), 0.038, "YardAlloy")
    k.box(-2.78, 0, 8.9, 0.20, 4.15, 2.6, "YardSteel")
    k.letters("04", (-2.89, 0, 8.90), 2.05, (0, -1, 0))
    k.box(0, 21.8, 18.58, 0.36, 0.36, 0.46, "YardLamp")
    k.finish()


def operations():
    k = Kit("SM_Operations")
    k.box(0, 0, 0.72, 19.4, 7.3, 1.44, "YardConcrete", 0.20)
    k.box(0, 0, 3.55, 18.3, 6.6, 4.3, "YardSteel", 0.16)
    k.box(-1, 0, 6.55, 14.9, 6.2, 2.68, "YardWhite", 0.15)
    # Ribbon glazing faces inward; thick reveals keep bays separate in the distance.
    for x in (-6.85, -4.88, -2.91, -0.94, 1.03, 3.0, 4.97):
        k.box(x, -3.12, 6.64, 1.76, 0.13, 1.35, "YardGlass", 0.055)
    for y in (-1.93, 0, 1.93):
        k.box(-8.49, y, 6.64, 0.14, 1.69, 1.34, "YardGlass")
    k.box(-1, 0, 7.97, 15.6, 6.92, 0.32, "YardOchre", 0.09)
    for x in (-6.8, -4.8, -2.8, -0.8, 1.2, 3.2):
        k.box(x, -3.33, 3.25, 1.62, 0.19, 2.3, "YardAlloy")
        for j in range(5):
            k.box(x, -3.45, 2.40 + 0.34 * j, 1.45, 0.09, 0.085, "YardSteel")
    k.box(6.6, -3.34, 3.0, 2.45, 0.22, 3.55, "YardRubber")
    k.box(6.59, -3.48, 3.0, 2.12, 0.12, 3.20, "YardOchre")
    k.box(-1, -3.72, 5.44, 18.4, 1.35, 0.24, "YardSteel")
    k.rails((-9.9, -4.23, 5.57), (7, -4.23, 5.57), 9)
    # Roof ventilators and communications whip.
    for x in (-5.9, -3.28, 0):
        k.box(x, 1.12, 8.40, 1.7, 2.55, 0.79, "YardSteel")
        for i in range(6):
            k.box(x - 0.62 + i * 0.24, 1.12, 8.82, 0.10, 2.16, 0.10, "YardAlloy")
    k.beam((4.38, 1.05, 8.13), (4.38, 1.05, 12.25), 0.084, "YardAlloy")
    for z in (9.7, 10.3, 10.9):
        k.beam((3.76, 1.05, z), (5.0, 1.05, z), 0.055, "YardAlloy")
    k.box(4.38, 1.05, 12.36, 0.16, 0.16, 0.20, "YardLamp")
    k.box(-9.24, 0, 3.48, 0.18, 5.55, 2.16, "YardOchre")
    k.letters("OPS", (-9.35, 0, 3.5), 1.46, (0, -1, 0))
    k.finish()


def depot():
    k = Kit("SM_ServiceHangar")
    k.box(0, 0, 0.62, 27.3, 13.45, 1.24, "YardConcrete", 0.20)
    k.box(0, 0, 5.72, 26.5, 12.8, 9.1, "YardSteel", 0.18)
    k.box(0, 0, 10.32, 27.6, 13.8, 0.52, "YardOchre", 0.11)
    for x in (-9, 0, 9):
        k.box(x, -6.46, 4.36, 7.2, 0.25, 6.63, "YardRubber")
        for i in range(11):
            k.box(x, -6.63, 1.53 + i * 0.53, 6.8, 0.18, 0.43, "YardAlloy")
        k.box(x, -6.66, 8.03, 7.1, 0.20, 0.16, "YardLamp")
    for sign in (-1, 1):
        for y in range(-5, 6, 2):
            k.box(13.29 * sign, y, 5.85, 0.2, 0.19, 8.45, "YardAlloy")
    k.box(0, -6.49, 9.26, 19, 0.18, 1.47, "YardSteel")
    k.letters("SWITCHYARD", (0, -6.61, 9.30), 1.30, (1, 0, 0))
    k.finish()


def light_mast():
    k = Kit("SM_FloodMast")
    k.box(0, 0, 0.46, 1.4, 1.4, 0.92, "YardConcrete")
    k.beam((0, 0, 0.88), (0, 0, 12.35), 0.19, "YardAlloy", 10)
    k.box(0, 0, 12.35, 3.44, 0.42, 0.31, "YardSteel")
    for x in (-1.08, 0, 1.08):
        k.box(x, -0.10, 12.71, 0.91, 0.69, 0.74, "YardSteel")
        k.box(x, -0.455, 12.68, 0.73, 0.035, 0.52, "YardLamp")
    k.finish()


def utility_bay():
    # One wall bay, facing the range in local +Y.
    k = Kit("SM_UtilityBay")
    for z in (3.65, 3.95):
        k.beam((-7.45, 0.09, z), (7.45, 0.09, z), 0.082, "YardAlloy", 10)
        for x in (-6, -2, 2, 6):
            k.box(x, 0.09, z, 0.12, 0.24, 0.25, "YardSteel")
    k.box(-3.8, 0.15, 2.47, 1.35, 0.27, 1.53, "YardSteel")
    k.box(-3.8, 0.31, 2.47, 1.14, 0.10, 1.31, "YardAlloy")
    k.box(-3.8, 0.38, 2.85, 0.93, 0.04, 0.145, "YardOchre")
    k.beam((-4.30, 0.15, 3.2), (-4.30, 0.15, 3.65), 0.065, "YardAlloy")
    k.beam((-3.44, 0.15, 3.2), (-3.44, 0.15, 3.95), 0.065, "YardAlloy")
    k.box(4.4, 0.16, 4.77, 0.70, 0.29, 0.28, "YardSteel")
    k.box(4.4, 0.32, 4.77, 0.54, 0.045, 0.17, "YardLamp")
    k.finish()


def barrier():
    k = Kit("SM_BlastBarrier")
    # A visual jacket over each existing concrete cover collider.
    for x in (-1.71, 1.71):
        sign = 1 if x > 0 else -1
        k.box(x, 0, 2.63, 0.10, 9.48, 3.74, "YardConcrete", 0.08)
        k.box(x + sign * 0.07, 0, 3.85, 0.08, 9.35, 0.71, "YardRubber")
        for i in range(10):
            y = -4.08 + 0.87 * i
            points = [
                (x + sign * 0.12, y - 0.29, 3.51),
                (x + sign * 0.12, y + 0.04, 3.51),
                (x + sign * 0.12, y + 0.35, 4.18),
                (x + sign * 0.12, y + 0.02, 4.18),
            ]
            j = len(k.vertices)
            k.vertices.extend(axes(v) for v in points)
            k.faces.append(tuple(j + j0 for j0 in ((0, 3, 2, 1) if sign > 0 else (0, 1, 2, 3))))
            k.slots.append("YardOchre")
        k.box(x + sign * 0.07, 0, 2.52, 0.06, 3.48, 1.10, "YardSteel")
        k.letters("R / 04", (x + sign * 0.115, 0, 2.54), 0.74, (0, sign, 0))
    for y in (-4.53, -2.65, 2.65, 4.53):
        k.box(0, y, 4.82, 3.49, 0.22, 0.14, "YardAlloy")
    for y in (-4.61, 4.61):
        for x in (-1.72, 1.72):
            k.box(x, y, 2.34, 0.22, 0.27, 4.66, "YardAlloy")
    k.finish()


def cliff_skirt(obj):
    # A cliff photoscan records its exposed face. Build the unseen shoulder and banks
    # from its measured cross sections so observers can circle the cut from either end.
    points = [(v.co.x, -v.co.y, v.co.z) for v in obj.data.vertices]
    lo = min(p[0] for p in points)
    hi = max(p[0] for p in points)
    kit = Kit("QuarryBank")
    rings = []
    for i in range(37):
        x = lo - 2.2 + (hi - lo + 4.4) * i / 36
        center = max(lo + 0.5, min(hi - 0.5, x))
        strip = [p for p in points if abs(p[0] - center) < 0.55]
        if not strip:
            strip = sorted(points, key=lambda p: abs(p[0] - center))[:20]
        zmax = max(p[2] for p in strip)
        top = [p[1] for p in strip if p[2] > zmax - 0.68]
        crown = sum(top) / len(top)
        taper = max(0.015, min(1.0, (x - lo + 2.2) / 2.6, (hi + 2.2 - x) / 2.6))
        h = max(0.18, (zmax - 0.35) * taper)
        wobble = 0.24 * math.sin(x * 1.24) + 0.27 * math.sin(x * 0.52)
        ring = [
            (2.05, -0.82),
            (1.22, h * 0.17),
            (crown + 0.26, h * 0.68),
            (crown - 0.35, h * 0.96),
            (crown - 1.25, h + wobble),
            (crown - 3.4 - wobble, h * 0.86),
            (crown - 6.8 - wobble, h * 0.49),
            (crown - 11.3 + wobble, -0.75),
        ]
        rings.append([(x, y, z) for y, z in ring])
    kit.rings(rings, "YardScree")
    kit.finish()
    bank = bpy.data.objects["QuarryBank"]
    # Recalculate outward normals on the closed bank, then share the scan UV channel name.
    bpy.ops.object.select_all(action="DESELECT")
    bank.select_set(True)
    bpy.context.view_layer.objects.active = bank
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.normals_make_consistent(inside=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    for face in bank.data.polygons:
        face.use_smooth = True
    bank.data.uv_layers.active.name = obj.data.uv_layers.active.name
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.join()


def rock(asset_id, names, slot, fraction):
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(SCANS / asset_id / (asset_id + ".gltf")))
    rocks = sorted(
        (o for o in set(bpy.context.scene.objects) - before if o.type == "MESH"), key=lambda o: o.name
    )
    if len(rocks) != len(names):
        raise ValueError(f"Unexpected {asset_id} mesh count")
    for obj, name in zip(rocks, names):
        obj.name = obj.data.name = name
        obj.location = (0, 0, 0)
        obj.data.materials.clear()
        obj.data.materials.append(material(slot))
        bpy.context.view_layer.objects.active = obj
        modifier = obj.modifiers.new("Preserve scanned silhouette", "DECIMATE")
        modifier.ratio = fraction
        bpy.ops.object.modifier_apply(modifier=modifier.name)
        if slot == "YardCliff":
            cliff_skirt(obj)


service_crane()
operations()
depot()
light_mast()
utility_bay()
barrier()
rock("namaqualand_cliff_02", ["SM_QuarryFace"], "YardCliff", 0.13)
rock("namaqualand_boulders_01", ["SM_TalusA", "SM_TalusB"], "YardBoulders", 0.28)
for obj in bpy.context.scene.objects:
    if obj.type == "MESH":
        obj.data.calc_loop_triangles()
        print(f"{obj.name}: {len(obj.data.loop_triangles)} triangles")
bpy.ops.export_scene.gltf(
    filepath=str(HERE / "RangeKit.glb"),
    export_yup=True,
    export_animations=False,
    export_cameras=False,
    export_lights=False,
)
