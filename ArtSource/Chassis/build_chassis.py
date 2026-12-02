"""Author the Switchyard training walker. Run with Blender 4.5's bpy and a C++17 compiler.

    python build_chassis.py            export Switchyard.glb, then verify it in a fresh process
    python build_chassis.py --preview  also render studio previews of the exported file
    python build_chassis.py --from-blend TimberWolf.blend  export hand-edited rigid assemblies
"""
import argparse
import itertools
import json
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import bpy
import bmesh  # Provided by the bpy module once it is loaded.
from mathutils import Matrix, Vector

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GLB = HERE / "Switchyard.glb"
PREVIEW = ROOT / "Artifacts" / "Chassis"
# Display sRGB, metallic, roughness. Names are shared with the Unreal material slots.
PALETTE = {
    "Armor": ("2D8180", 0.19, 0.48),
    "Ceramic": ("E6D9B6", 0.08, 0.54),
    "Steel": ("767E84", 0.92, 0.30),
    "Frame": ("2E343A", 0.45, 0.50),
    "Seal": ("16181A", 0.00, 0.68),
    "Glass": ("203741", 0.24, 0.13),
    "Signal": ("7DF2DA", 0.00, 0.30),
    "Amber": ("F47A30", 0.10, 0.46),
}
# Edges sharper than this stay hard; cylinders and lofted shells shade smooth.
SMOOTH_ANGLE = math.radians(33)
X, Y, Z = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))


def read_layout():
    source = ROOT / "Source" / "MechPrototype"
    with tempfile.TemporaryDirectory() as temp:
        tool = Path(temp) / "chassis-layout"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-I", str(source),
                        str(HERE / "export_layout.cpp"), str(source / "ChassisModel.cpp"),
                        "-o", str(tool)], check=True)
        return json.loads(subprocess.check_output([str(tool)]))


def linear_rgb(hex_color):
    def linear(byte):
        v = int(byte, 16) / 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    return tuple(linear(hex_color[n:n+2]) for n in (0, 2, 4)) + (1,)


def make_material(name, hex_color, metal, rough):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    shader = mat.node_tree.nodes.get("Principled BSDF")
    color = linear_rgb(hex_color)
    mat.diffuse_color = color
    shader.inputs["Base Color"].default_value = color
    shader.inputs["Metallic"].default_value = metal
    shader.inputs["Roughness"].default_value = rough
    if name == "Signal":
        shader.inputs["Emission Color"].default_value = color
        shader.inputs["Emission Strength"].default_value = 0.85
    return mat


def blender_axes(v):
    # glTF Y-up export produces (UE.X, UE.Z, UE.Y), the Interchange glTF basis.
    return Vector((v[0], -v[1], v[2]))


def frame_from(axis):
    w = Vector(axis).normalized()
    u = w.cross(Z if abs(w.z) < 0.9 else X).normalized()
    return u, w.cross(u), w


def octagon(center, u, v, hu, hv, cut):
    c = max(0.0, min(cut, hu * 0.95, hv * 0.95))
    return [center + u * a + v * b for a, b in (
        (hu, hv - c), (hu - c, hv), (-hu + c, hv), (-hu, hv - c),
        (-hu, -hv + c), (-hu + c, -hv), (hu - c, -hv), (hu, -hv + c))]


def circle(center, u, v, radius, sides):
    return [center + (u * math.cos(a) + v * math.sin(a)) * radius
            for a in (math.tau * (i + 0.5) / sides for i in range(sides))]


def around(count, radius, phase=0.0):
    return [(radius * math.cos(phase + math.tau * i / count), radius * math.sin(phase + math.tau * i / count))
            for i in range(count)]


class Part:
    """One editable rigid assembly. Its shapes are given in the assembly's own design space and stored in
    absolute chassis centimetres: a design point p stands at p * scale + offset. With a floor, the finished
    solid is cut off level at that chassis height and closed."""
    def __init__(self, scale=1.0, offset=(0, 0, 0), floor=None):
        self.verts = []
        self.faces = []
        self.face_materials = []
        self.scale = scale
        self.offset = Vector(offset)
        self.floor = floor

    def add(self, points):
        first = len(self.verts)
        for point in points:
            self.verts.append(Vector(point) * self.scale + self.offset)
        return first

    def face(self, indices, material):
        self.faces.append(tuple(indices))
        self.face_materials.append(material)

    def loft(self, rings, material):
        """Closed solid through matching rings; winding is fixed when the mesh is built."""
        count = len(rings[0])
        first = self.add([p for ring in rings for p in ring])
        self.face(range(first, first + count), material)
        for row in range(len(rings) - 1):
            lo = first + row * count
            for i in range(count):
                j = (i + 1) % count
                self.face((lo + i, lo + j, lo + count + j, lo + count + i), material)
        last = first + (len(rings) - 1) * count
        self.face(range(last, last + count), material)

    def block(self, center, half, material, bevel=2.0, axes=(X, Y, Z)):
        ex, ey, ez = (Vector(a).normalized() for a in axes)
        hx, hy, hz = half
        b = max(0.05, min(bevel, hx * 0.45, hy * 0.45, hz * 0.45))
        c = Vector(center)
        self.loft([octagon(c + ez * dz, ex, ey, hx - inset, hy - inset, b)
                   for dz, inset in ((-hz, b), (-hz + b, 0), (hz - b, 0), (hz, b))], material)

    def bar(self, a, b, half_depth, half_width, material, bevel=2.0, extend=0.0):
        """Block from a to b whose width runs as close to Y as the direction allows."""
        a, b = Vector(a), Vector(b)
        w = (b - a).normalized()
        side = (Y - w * Y.dot(w)).normalized()
        self.block((a + b) / 2, (half_depth, half_width, (b - a).length / 2 + extend), material,
                   bevel, axes=(w.cross(side), side, w))

    def taper(self, a, b, stations, material):
        """Octagonal shell along a->b. Stations are (t, half depth, half width, corner cut)."""
        a, b = Vector(a), Vector(b)
        w = (b - a).normalized()
        self.loft([octagon(a.lerp(b, t), w.cross(Y), Y, hd, hw, cut) for t, hd, hw, cut in stations], material)

    def panel(self, quad, material, inset=2.5, lift=0.3, thickness=1.2, outward=Z):
        """Raised plate over the surface quad (a0, a1, b1, b0), inset from its edges."""
        quad = [Vector(q) for q in quad]
        centre = sum(quad, Vector()) / 4
        normal = (quad[3] - quad[0]).cross(quad[1] - quad[0]).normalized()
        if normal.dot(Vector(outward)) < 0:
            normal = -normal
        corners = [q + (centre - q).normalized() * inset for q in quad]
        self.loft([[c + normal * lift for c in corners], [c + normal * (lift + thickness) for c in corners]], material)

    def section_loft(self, axis, rows, material):
        """Octagonal loft along X or Z. Rows are (position, centre a, centre b, half a, half b, cut)."""
        if axis == "x":
            self.loft([octagon(Vector((t, ca, cb)), Y, Z, ha, hb, cut) for t, ca, cb, ha, hb, cut in rows], material)
        else:
            self.loft([octagon(Vector((ca, cb, t)), X, Y, ha, hb, cut) for t, ca, cb, ha, hb, cut in rows], material)

    def cylinder(self, a, b, radius, material, sides=16, bevel=None):
        a, b = Vector(a), Vector(b)
        u, v, w = frame_from(b - a)
        e = min(radius * 0.12 if bevel is None else bevel, (b - a).length * 0.3, radius * 0.4)
        if e < 0.03:
            self.loft([circle(a, u, v, radius, sides), circle(b, u, v, radius, sides)], material)
            return
        self.loft([circle(a, u, v, radius - e, sides), circle(a + w * e, u, v, radius, sides),
                   circle(b - w * e, u, v, radius, sides), circle(b, u, v, radius - e, sides)], material)

    def annulus(self, a, b, outer, inner, material, sides=16):
        """A ring or lip from a to b: outer wall, front face, bore and back face."""
        a, b = Vector(a), Vector(b)
        u, v, _ = frame_from(b - a)
        rings = [circle(p, u, v, r, sides) for p, r in ((a, outer), (b, outer), (b, inner), (a, inner))]
        first = self.add([p for ring in rings for p in ring])
        for k in range(4):
            lo, hi = first + k * sides, first + ((k + 1) % 4) * sides
            for i in range(sides):
                j = (i + 1) % sides
                self.face((lo + i, lo + j, hi + j, hi + i), material)

    def prism(self, polygon, origin, u, v, w, depth, material):
        base = [Vector(origin) + Vector(u) * x + Vector(v) * y for x, y in polygon]
        self.loft([base, [p + Vector(w) * depth for p in base]], material)

    def piston(self, a, b, body, rod, pin=Y):
        """Hydraulic ram: barrel, gland collar, chromed rod and clevis eyes on `pin`."""
        a, b, pin = Vector(a), Vector(b), Vector(pin).normalized()
        split = a.lerp(b, 0.55)
        w = (b - a).normalized()
        self.cylinder(a, split, body, "Frame", 14)
        self.annulus(split - w * 2.5, split + w * 0.8, body + 0.9, rod + 0.4, "Steel", 14)
        self.cylinder(split - w * 2.0, b, rod, "Steel", 12)
        for end, radius in ((a, body * 0.8), (b, rod * 1.35)):
            self.cylinder(end - pin * radius * 1.1, end + pin * radius * 1.1, radius, "Steel", 12)

    def hose(self, points, radius, material="Seal"):
        for p, q in zip(points, points[1:]):
            self.cylinder(p, q, radius, material, 8, bevel=0)

    def bolts(self, centers, normal, radius=1.5, height=0.5):
        n = Vector(normal).normalized()
        for c in centers:
            c = Vector(c)
            self.cylinder(c - n * 0.4, c + n * height, radius, "Steel", 6, bevel=0.2)

    def stripes(self, origin, u, v, w, length, height, depth=0.6):
        """Diagonal hazard stripes on the plane (u along, v up), raised along w."""
        width = height * 0.55
        x = 0.0
        while x + width + height <= length + 1e-6:
            self.prism([(x, 0), (x + width, 0), (x + width + height, height), (x + height, height)],
                       origin, u, v, w, depth, "Amber")
            x += width * 2

    def object(self, name, mats, region_index):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([blender_axes(p) / 100 for p in self.verts], [], self.faces)
        used = list(dict.fromkeys(self.face_materials))
        for key in used:
            mesh.materials.append(mats[key])
        for polygon, key in zip(mesh.polygons, self.face_materials):
            polygon.material_index = used.index(key)
        # Every primitive is closed, so outward winding can be recovered per island.
        bm = bmesh.new()
        bm.from_mesh(mesh)
        if self.floor is not None:
            cut = bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=(0, 0, self.floor / 100),
                                         plane_no=(0, 0, 1), clear_inner=True)["geom_cut"]
            rim = [e for e in cut if isinstance(e, bmesh.types.BMEdge)]
            # Each primitive is cut into its own loop, and takes the finish of the wall it closes.
            for cap in bmesh.ops.edgeloop_fill(bm, edges=rim)["faces"]:
                cap.material_index = next(f.material_index for e in cap.edges for f in e.link_faces if f is not cap)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        bm.to_mesh(mesh)
        bm.free()
        mesh.shade_smooth()
        mesh.set_sharp_from_angle(angle=SMOOTH_ANGLE)
        # Box-projected UVs at 1 UV unit per metre for tiling finishes and weathering.
        uv = mesh.uv_layers.new(name="UVMap")
        for polygon in mesh.polygons:
            axis = max(range(3), key=lambda i: abs(polygon.normal[i]))
            for loop in polygon.loop_indices:
                co = mesh.vertices[mesh.loops[loop].vertex_index].co
                uv.data[loop].uv = [co[i] for i in range(3) if i != axis]
        region_uv = mesh.uv_layers.new(name="DamageRegion")
        for entry in region_uv.data:
            entry.uv = (region_index / 7, .5)
        mesh.uv_layers.active_index = 0
        uv.active_render = True
        obj = bpy.data.objects.new(mesh.name, mesh)
        bpy.context.collection.objects.link(obj)
        return obj


def doll_part(vertices, bone, region, glass):
    # Sample the silhouette of a rigid assembly along 26 directions, then keep its convex envelope.
    # At cockpit-panel size the bevels matter; the fasteners and tube interiors are subpixel.
    corners = set()
    for direction in itertools.product((-1,0,1), repeat=3):
        if any(direction):
            axis = Vector(direction)
            point = max(vertices, key=axis.dot)
            corners.add(tuple(round(value, 2) for value in point))
    hull = bmesh.new()
    for point in sorted(corners):
        hull.verts.new(point)
    bmesh.ops.convex_hull(hull, input=hull.verts[:])
    bmesh.ops.triangulate(hull, faces=hull.faces[:])
    bmesh.ops.recalc_face_normals(hull, faces=hull.faces[:])
    hull.verts.index_update()
    points = [[round(c,2) for c in vertex.co] for vertex in hull.verts]
    indices = [v.index for face in hull.faces for v in face.verts]
    hull.free()
    return dict(bone=bone, region=region, glass=glass, points=points, indices=indices)


def socket_layout(layout, stock_only=False):
    return {mount["name"]: Vector(mount["position"]) for region in layout["regions"] for mount in region["sockets"]
            if not stock_only or mount["stock"]}


def station_joint(name):
    _, location, weapon = name.split("_")
    if location.endswith("A"):
        return "Forearm_" + location[0]
    if location == "CT":
        return "Torso"
    return ("Pod_" if weapon == "LRM20" else "Side_") + location[0]


def skeleton(layout):
    import timberwolf_legs as legs
    import timberwolf_upper as upper
    bones = {}
    def joint(name, parent, position):
        bones[name] = (parent, Vector(position))

    joint("Root", None, (0,0,0))
    joint("Pelvis", "Root", legs.PELVIS)
    joint("Torso", "Pelvis", layout["pivot"])
    joint("Cockpit", "Torso", upper.COCKPIT)
    for sign, side in [(-1,"L"),(1,"R")]:
        pivots = upper.joints(sign)
        joint("Side_"+side, "Torso", pivots["Side"])
        joint("Pod_"+side, "Side_"+side, pivots["Pod"])
        joint("UpperArm_"+side, "Torso", pivots["UpperArm"])
        joint("Forearm_"+side, "UpperArm_"+side, pivots["Forearm"])
        joint("Exhaust_"+side, "Torso", pivots["Exhaust"])
        parent = "Pelvis"
        for label, position in zip(("Thigh","Shin","Hock","Foot"), legs.joints(sign)):
            name = label+"_"+side
            joint(name, parent, position)
            parent = name
    for name, position in socket_layout(layout, stock_only=True).items():
        joint(name, station_joint(name), position)
    # A separate rigid group lets a seated pilot look out through the cowl without hiding the torso or its children.
    joint("CabFairing", "Torso", upper.COCKPIT)
    return bones


def make_armature(bones):
    data = bpy.data.armatures.new("Timber Wolf joints")
    rig = bpy.data.objects.new("TimberWolf", data)
    bpy.context.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    rig.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    for name, (parent, position) in bones.items():
        bone = data.edit_bones.new(name)
        bone.head = blender_axes(position) / 100
        # Give every joint the same rest basis, including muzzle and exhaust locators.
        bone.tail = bone.head + Vector((0, .07 if name.startswith("Muzzle_") else .18, 0))
        if parent:
            bone.parent = data.edit_bones[parent]
    bpy.ops.object.mode_set(mode='OBJECT')
    rig.show_in_front = True
    data.display_type = 'STICK'
    return rig


def build(layout):
    from timberwolf_upper import upper_parts
    from timberwolf_legs import lower_parts
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mats = {name:make_material(name,*values) for name,values in PALETTE.items()}
    bones = skeleton(layout)
    rig = make_armature(bones)
    regions = [r["name"] for r in layout["regions"]]
    parts = {}
    def make(label, bone, region, **fit):
        if label in parts or bone not in bones or region not in regions:
            raise ValueError((label, bone, region))
        part = Part(**fit)
        parts[label] = (part, bone, region)
        return part

    lower_parts(make, Vector(layout["pivot"]))
    sockets = socket_layout(layout)
    for region in layout["regions"]:
        for label, position in region["ports"].items():
            sockets[region["name"] + "/" + label] = Vector(position)
    upper_parts(make, sockets, Vector(layout["pivot"]))
    meshes = []
    doll = []
    for label, (part, bone, region) in parts.items():
        obj = part.object(label, mats, regions.index(region))
        # The silhouette is read from the finished solid, after any cut.
        doll.append(doll_part([blender_axes(v.co) * 100 for v in obj.data.vertices], bone, regions.index(region),
                              "Glass" in part.face_materials))
        obj.parent = rig
        obj["damage_region"] = region
        group = obj.vertex_groups.new(name=bone)
        group.add(list(range(len(obj.data.vertices))), 1., 'REPLACE')
        mod = obj.modifiers.new("Rigid bind", 'ARMATURE')
        mod.object = rig
        meshes.append(obj)
    guides = bpy.data.collections.new("Gameplay damage boxes (cm)")
    bpy.context.scene.collection.children.link(guides)
    for region in layout["regions"]:
        guide = bpy.data.objects.new("Hit " + region["name"], None)
        guides.objects.link(guide)
        guide.empty_display_type = 'CUBE'
        guide.empty_display_size = 1
        guide.parent = rig
        guide.parent_type = 'BONE'
        guide.parent_bone = "Torso" if region["upper"] else "Root"
        world = Vector(region["center"]) + (Vector(layout["pivot"]) if region["upper"] else Vector())
        # Blender parents an object at the tail of a bone. Cancel that rest transform.
        bind = rig.data.bones[guide.parent_bone]
        tail = bind.matrix_local.copy()
        tail.translation = bind.tail_local
        guide.matrix_parent_inverse = tail.inverted()
        guide.location = blender_axes(world) / 100
        guide.scale = Vector(region["half"]) / 100
    guides.hide_viewport = True
    guides.hide_render = True
    board = bpy.data.objects.new("Timber Wolf proportion study", None)
    bpy.context.collection.objects.link(board)
    ref = ROOT/"assets"/"concepts"/"timberwolf-study-01"/"concept.png"
    board.empty_display_type = 'IMAGE'
    board.data = bpy.data.images.load(str(ref))
    board.data.pack()
    board.data.filepath = "//../../assets/concepts/timberwolf-study-01/concept.png"
    board.empty_display_size = 21.
    board.rotation_euler = (math.pi/2,0,math.pi/2)
    board.location = (-2.5,15.,7.)
    board.hide_render = True
    board.hide_set(True)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.object.select_all(action='DESELECT')
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == 'VIEW_3D':
                space = area.spaces.active
                space.shading.color_type = 'MATERIAL'
                space.overlay.show_overlays = False
                space.region_3d.view_location = (0,0,7.2)
                space.region_3d.view_distance = 27
                space.region_3d.view_rotation = Vector((-.85,.50,-.14)).to_track_quat('-Z','Y')
    bpy.ops.wm.save_as_mainfile(filepath=str(HERE/"TimberWolf.blend"), compress=True, relative_remap=False)
    export_rig(rig, meshes, doll)
    print(f"Saved {len(parts)} editable assemblies, {len(bones)} joints, {len(regions)} damage regions.")


def export_rig(rig, meshes, doll):
    # Joining happens in memory after saving or opening the editable source file.
    bpy.ops.object.select_all(action='DESELECT')
    for obj in meshes:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    obj = bpy.context.object
    obj.name = obj.data.name = "SK_TimberWolf"
    obj["CockpitDoll"] = json.dumps(doll, separators=(",", ":"))
    rig.select_set(True)
    bpy.ops.export_scene.gltf(filepath=str(GLB), export_format='GLB', use_selection=True,
                              export_yup=True, export_extras=True, export_animations=False, export_def_bones=False,
                              export_cameras=False, export_lights=False)


def export_edited(layout, source):
    bpy.ops.wm.open_mainfile(filepath=str(source))
    rig = bpy.data.objects["TimberWolf"]
    rig.data.pose_position = 'REST'
    regions = [r["name"] for r in layout["regions"]]
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH' and o.find_armature() == rig]
    doll = []
    for obj in meshes:
        region = regions.index(obj["damage_region"])
        joints = [g for g in obj.vertex_groups if g.name in rig.data.bones]
        if len(joints) != 1:
            raise ValueError(f"{obj.name} needs one rigid joint group")
        if obj.data.users > 1:
            obj.data = obj.data.copy()
        bpy.context.view_layer.objects.active = obj
        for mod in list(obj.modifiers):
            if mod.type != 'ARMATURE' and mod.show_viewport:
                bpy.ops.object.modifier_apply(modifier=mod.name)
        bpy.context.view_layer.update()
        mesh = obj.data
        transform = rig.matrix_world.inverted() @ obj.matrix_world
        mesh.transform(transform, shape_keys=True)
        if transform.to_3x3().determinant() < 0:
            mesh.flip_normals()
        obj.parent = rig
        obj.matrix_parent_inverse = obj.matrix_basis = Matrix.Identity(4)
        joints[0].add(list(range(len(mesh.vertices))), 1., 'REPLACE')
        uv = mesh.uv_layers.get("DamageRegion") or mesh.uv_layers.new(name="DamageRegion")
        for entry in uv.data:
            entry.uv = (region / 7, .5)
        points = [blender_axes(v.co) * 100 for v in mesh.vertices]
        doll.append(doll_part(points, joints[0].name, region, any(m and m.name == "Glass" for m in mesh.materials)))
    export_rig(rig, meshes, doll)


def verify(layout):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(GLB))
    rigs = [o for o in bpy.context.scene.objects if o.type == 'ARMATURE']
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH' and o.find_armature()]
    assert len(rigs) == len(meshes) == 1, "expected one skeletal mesh"
    rig, obj = rigs[0], meshes[0]
    mesh = obj.data
    assert obj.find_armature() == rig and len(mesh.uv_layers) == 2
    for name, (parent, position) in skeleton(layout).items():
        bone = rig.data.bones[name]
        assert (bone.parent.name if bone.parent else None) == parent, name
        error = ((rig.matrix_world @ bone.head_local) * 100 - blender_axes(position)).length
        assert error < .04, (name, error)
    for vertex in mesh.vertices:
        bound = [g for g in vertex.groups if g.weight > .001]
        assert len(bound) == 1 and bound[0].weight > .999
        assert obj.vertex_groups[bound[0].group].name in rig.data.bones
    assert {m.name for m in mesh.materials} == set(PALETTE)
    uv = mesh.uv_layers[1]
    assert {round(a.uv.x*7) for a in uv.data} == set(range(8))
    world = [obj.matrix_world @ v.co for v in mesh.vertices]
    # Verify the free equipment sockets after an actual glTF round trip and check the rigid carrier joints.
    stock, stations = socket_layout(layout, stock_only=True), socket_layout(layout)
    assert len(stock) == 9 and len(stations) == 14
    assert all(rig.data.bones[name].parent.name == station_joint(name) for name in stock)
    assert all(name not in rig.data.bones for name in stations.keys() - stock.keys())
    assert not any(group.name.startswith("Weapon_") for group in obj.vertex_groups)
    assert all(obj.vertex_groups.get(name) for name in ("Forearm_L", "Forearm_R", "Pod_L", "Pod_R"))
    # A hand-edited housing can cover an alternate donor port while all nine stock joints still line up.
    to_local = obj.matrix_world.inverted()
    forward = (to_local.to_3x3() @ X).normalized()
    ports = 0
    for region in layout["regions"]:
        for label, tip in region["ports"].items():
            start = to_local @ (blender_axes(Vector(tip) + .1 * X) * .01)
            hit, point, _, _ = obj.ray_cast(start, forward)
            assert not hit, f"{region['name']} / {label} fires into the chassis at {tuple(obj.matrix_world @ point)}"
            ports += 1
    # The native dimensions, each measured on the skin that carries it (centimetres above the soles).
    import timberwolf_upper as upper
    native = upper.NATIVE
    names = {group.index: group.name for group in obj.vertex_groups}
    joint_of = [names[max(v.groups, key=lambda g: g.weight).group] for v in mesh.vertices]
    points = [blender_axes(p) * 100 for p in world]
    mast = Vector(upper.ANTENNA)
    on_mast = [(p.xy - mast.xy).length < 6 and p.z > mast.z - 1 for p in points]
    carrier = [joint.startswith("Pod_") for joint in joint_of]
    bare = [p for p, pod, thin in zip(points, carrier, on_mast) if not pod and not thin]
    bottom, top = min(p.z for p in points), max(p.z for p in bare)
    assert abs(bottom) < .01 and abs(top - native["shoulder plates"]) < .05, (bottom, top)
    for sign in (-1, 1):
        plates = max(p.z for p, joint in zip(points, joint_of) if joint.startswith("Side_") and p.y * sign > 0)
        assert abs(plates - native["shoulder plates"]) < .05, (sign, plates)
        housing = max(p.z for p, pod in zip(points, carrier) if pod and p.y * sign > 0)
        assert abs(housing - native["rack housing"]) < .05, (sign, housing)
        reach = max(p.y * sign for p in points)
        assert abs(reach - native["width"] / 2) < .05, (sign, reach)
    antenna = max(p.z for p, thin in zip(points, on_mast) if thin)
    assert abs(antenna - native["antenna"]) < .05, antenna
    # The hip, knee and ankle are the native ones, and each knee's scan target is inside that leg's own skin.
    import timberwolf_legs as legs
    def holding(point, direction=Vector((.31, .47, .83)).normalized()):
        """How many closed solids of the skin hold a chassis point: exits less entries along a ray from it."""
        origin, aim = to_local @ (blender_axes(point) * .01), (to_local.to_3x3() @ blender_axes(direction)).normalized()
        count = 0
        for _ in range(400):
            struck, at, normal, _ = obj.ray_cast(origin, aim)
            if not struck:
                break
            count += 1 if normal.dot(aim) > 0 else -1
            origin = at + aim * 1e-5
        return count
    for sign, side in ((-1, "L"), (1, "R")):
        for name, pivot in zip(("Thigh", "Shin", "Hock", "Foot"), legs.joints(sign)):
            head = blender_axes(rig.matrix_world @ rig.data.bones[f"{name}_{side}"].head_local) * 100
            assert (head - pivot).length < .05, (name, side, head)
        target = legs.SCAN_TARGETS[side]
        _, _, _, nearest = obj.closest_point_on_mesh(to_local @ (blender_axes(target) * .01))
        skin = joint_of[mesh.polygons[nearest].vertices[0]]
        assert holding(target) > 0 and skin in (f"Thigh_{side}", f"Shin_{side}"), (side, holding(target), skin)
    # The head stands where the native one does, and a level ray from ahead at the eye's height meets it first.
    head = [p for p, joint in zip(points, joint_of) if joint == "Cockpit"]
    span = [(min(p[axis] for p in head), max(p[axis] for p in head)) for axis in range(3)]
    assert all(abs(low - upper.HEAD_BOUNDS[0][axis]) < 2 and abs(high - upper.HEAD_BOUNDS[1][axis]) < 2
               for axis, (low, high) in enumerate(span)), span
    eye = Vector(upper.EYE)
    hit, glass, _, face = obj.ray_cast(to_local @ (blender_axes(eye + 3000 * X) * .01), -forward)
    glass = blender_axes(obj.matrix_world @ glass) * 100
    assert hit and joint_of[mesh.polygons[face].vertices[0]] == "Cockpit" and 420 < glass.x < 446, (hit, glass)
    assert min(p.x for p in head) < eye.x < glass.x and all(abs(c) < .01 for c in (glass - eye).yz), (eye, glass)
    # Sample through the sill on both cheeks. The old, separately mounted head left open air here.
    for side in (-1, 1):
        for z in (1120, 1140, 1160, 1180):
            cheek = Vector((365, 65 * side, z))
            assert holding(cheek, side * Y) > 0, f"Open gap under the windscreen at {tuple(cheek)}"
    # Nothing else stands near the antenna above the deck it is stepped on: not the shoulder blocks either
    # side of it, the dorsal seats behind it or a fitted carrier. Look out from it all round, every 20 cm
    # of its height, for the nearest surface.
    crowd = math.inf
    for rise in range(20, int(antenna - mast.z), 20):
        for turn in range(24):
            out = Vector((math.cos(math.tau * turn / 24), math.sin(math.tau * turn / 24), 0))
            start = mast + Z * rise + out * 6
            hit, at, _, _ = obj.ray_cast(to_local @ (blender_axes(start) * .01), (to_local.to_3x3() @ blender_axes(out)).normalized())
            if hit:
                crowd = min(crowd, (blender_axes(obj.matrix_world @ at) * 100 - start).length + 6)
    assert crowd > upper.ANTENNA_CLEARANCE, f"{crowd:.1f} cm from the antenna"
    # Rotate a load-bearing joint on the reimported skin and measure a vertex on its foot.
    index = obj.vertex_groups["Foot_L"].index
    vid = next(v.index for v in mesh.vertices if any(g.group == index and g.weight > .999 for g in v.groups))
    pose = rig.pose.bones["Thigh_L"]
    pose.rotation_mode = 'XYZ'
    pose.rotation_euler.x = .28
    bpy.context.view_layer.update()
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    assert ((evaluated.matrix_world @ evaluated.data.vertices[vid].co)-world[vid]).length > .1
    pose.rotation_euler.x = 0
    bpy.context.view_layer.update()
    print(f"Verified {len(rig.data.bones)} joints, {len(stock)} muzzle locators, {len(stations)} empty weapon stations, "
          f"{ports} clear firing points, {len(mesh.polygons):,} triangles, eight damage regions and rigid skinning. "
          f"Bare shoulder plates {top:.2f} cm, antenna {antenna:.2f} cm with {crowd:.0f} cm clear around it, "
          f"rack housings {housing:.2f} cm, {2 * reach:.2f} cm wide. Head X {min(p.x for p in head):.1f} to "
          f"{max(p.x for p in head):.1f}, Z {min(p.z for p in head):.1f} to {max(p.z for p in head):.1f}, "
          f"met at X {glass.x:.1f} by a level ray at the eye.")


def studio(view):
    """Render the re-imported scene: hero three-quarter, profile, close-up, and a 90 m range view
    framed like the 65 degree cockpit camera at 1280 x 720."""
    scene = bpy.context.scene
    objects = bpy.data.objects
    if "Floor" not in objects:
        bpy.ops.mesh.primitive_plane_add(size=400)
        floor = bpy.context.object
        floor.name = "Floor"
        floor.location.z = -0.004
        floor.data.materials.append(make_material("Studio", "2A3036", 0.0, 0.62))
        scene.world = bpy.data.worlds.new("Workshop")
        scene.world.use_nodes = True
        background = scene.world.node_tree.nodes["Background"]
        background.inputs[0].default_value = (0.42, 0.48, 0.56, 1)
        background.inputs[1].default_value = 0.35
        for location, energy, size, color in (((13, -11, 21), 19000, 11, (1.0, 0.88, 0.76)),
                                              ((9.5, 13, 13), 8700, 13, (0.72, 0.84, 1.0)),
                                              ((-15, 2, 17), 19000, 9.5, (0.80, 0.90, 1.0))):
            bpy.ops.object.light_add(type='AREA', location=location)
            light = bpy.context.object
            light.data.energy, light.data.shape, light.data.size, light.data.color = energy, 'DISK', size, color
            light.rotation_euler = (Vector((0, 0, 6.8)) - light.location).to_track_quat('-Z', 'Y').to_euler()
        bpy.ops.object.light_add(type='SUN')
        bpy.context.object.name = "RangeSun"
        bpy.context.object.rotation_euler = Vector((-30, 18, -34)).to_track_quat('-Z', 'Y').to_euler()
        bpy.context.object.data.energy = 3.2
        bpy.ops.object.camera_add()
        scene.camera = bpy.context.object
    for light in (o for o in objects if o.type == 'LIGHT'):
        light.hide_render = (light.name == "RangeSun") != (view == "range")
    camera = scene.camera
    location, target, lens = {
        "hero": ((30, -22, 13), (0.3, 0, 7.4), 58),
        "profile": ((0.6, -40, 7.8), (0.4, 0, 7.6), 58),
        "detail": ((13, -11, 16.5), (1.2, -2.6, 12.2), 50),
        "range": ((90, -14, 12.3), (0, 0, 7.4), 28.3),
    }[view]
    camera.location = location
    camera.rotation_euler = (Vector(target) - Vector(location)).to_track_quat('-Z', 'Y').to_euler()
    camera.data.lens = lens
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 16
    scene.cycles.use_denoising = True
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.exposure = -0.85
    scene.render.resolution_x, scene.render.resolution_y = (1280, 720) if view == "range" else (1100, 1100)
    scene.render.image_settings.file_format = 'PNG'
    scene.render.filepath = str(PREVIEW / {"hero": "Switchyard.png", "profile": "Switchyard_Profile.png",
                                           "detail": "Switchyard_Detail.png", "range": "Switchyard_45m.png"}[view])
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--from-blend", type=Path, help="Export a saved Blender scene with hand-edited assemblies")
    parser.add_argument("--output", type=Path, default=GLB)
    parser.add_argument("--preview", action="store_true")
    parser.add_argument("--verify", action="store_true")
    options = parser.parse_args()
    GLB = options.output.resolve()
    chassis = read_layout()
    if not options.verify:
        destination = GLB
        # Publish the portable export only after a different Blender process can read and pose it.
        with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
            GLB = Path(temp) / destination.name
            if options.from_blend:
                export_edited(chassis, options.from_blend.resolve())
            else:
                build(chassis)
            command = [sys.executable, __file__, "--verify", "--output", str(GLB)]
            subprocess.run(command + (["--preview"] if options.preview else []), check=True)
            os.replace(GLB, destination)
        sys.exit(0)
    verify(chassis)
    print("VERIFY PASSED")
    if options.preview:
        PREVIEW.mkdir(parents=True, exist_ok=True)
        for shot in ("hero", "profile", "detail", "range"):
            studio(shot)
