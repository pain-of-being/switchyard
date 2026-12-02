"""Render Mech Lab portraits from Weapons.glb with Blender's Python.

    python render_portraits.py
    python render_portraits.py SM_ERLargeLaser
"""

import argparse
from pathlib import Path

import bpy
from mathutils import Matrix, Vector


HERE = Path(__file__).resolve().parent
GUNS = ("SM_ERLargeLaser", "SM_ERMediumLaser", "SM_MediumPulseLaser", "SM_MachineGun", "SM_GaussRifle", "SM_AutoCannon")
WIDTH, HEIGHT = 1024, 512


def softbox(name, location, size, watts, rgb):
    light = bpy.data.lights.new(name, 'AREA')
    light.shape = 'RECTANGLE'
    light.size, light.size_y = size
    light.energy, light.color = watts, rgb
    fixture = bpy.data.objects.new(name, light)
    bpy.context.scene.collection.objects.link(fixture)
    fixture.location = location
    fixture.rotation_euler = (-Vector(location)).to_track_quat('-Z', 'Y').to_euler()


def studio():
    scene = bpy.context.scene
    scene.world = bpy.data.worlds.new("Studio ambient")
    scene.world.use_nodes = True
    background = scene.world.node_tree.nodes['Background']
    background.inputs['Color'].default_value = (.43, .49, .57, 1)
    background.inputs['Strength'].default_value = .36
    softbox("Key", (2.1, -3.5, 4.2), (4.0, 2.2), 520, (1, .93, .82))
    softbox("Edge", (-2, 2.3, 2.9), (3.6, .85), 870, (.65, .84, 1))
    softbox("Front strip", (3.0, 2.5, .5), (.95, 2.8), 320, (.89, .95, 1))
    softbox("Low bounce", (-1.4, -2.3, -.65), (2.8, 1.1), 100, (.75, .83, 1))
    lens = bpy.data.cameras.new("Product lens")
    lens.lens, lens.sensor_fit = 56, 'HORIZONTAL'
    camera = bpy.data.objects.new("Camera", lens)
    scene.collection.objects.link(camera)
    scene.camera = camera
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 40
    scene.cycles.use_denoising = True
    scene.render.threads_mode, scene.render.threads = 'FIXED', 3
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.render.resolution_x, scene.render.resolution_y = WIDTH, HEIGHT
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA'
    return scene


def frame(obj, camera):
    # Uniform studio scale gives the same highlights and framing to each original mesh.
    original = obj.matrix_world.copy()
    points = [original @ vertex.co for vertex in obj.data.vertices]
    low = Vector(min(p[i] for p in points) for i in range(3))
    high = Vector(max(p[i] for p in points) for i in range(3))
    center = (high + low) * .5
    scale = 2 / max(high - low)
    obj.matrix_world = Matrix.Scale(scale, 4) @ Matrix.Translation(-center) @ original

    # Rack faces face +X. A slightly more frontal view keeps the individual tubes legible.
    view = Vector((1, -.70, .39) if obj.name.startswith("SM_LRM20") else (1, -1.15, .49)).normalized()
    rotation = (-view).to_track_quat('-Z', 'Y')
    inverse = rotation.inverted()
    points = [inverse @ ((p - center) * scale) for p in points]
    horizontal = camera.data.sensor_width / (2 * camera.data.lens)
    vertical = horizontal * HEIGHT / WIDTH
    near, far = max(p.z for p in points) + .01, 12.
    for _ in range(20):
        distance = (near + far) * .5
        x = [p.x / (distance - p.z) for p in points]
        y = [p.y / (distance - p.z) for p in points]
        if max(x) - min(x) > horizontal * 1.84 or max(y) - min(y) > vertical * 1.73:
            near = distance
        else:
            far = distance
    camera.location = view * distance
    camera.rotation_euler = rotation.to_euler()
    camera.data.shift_x = (max(x) + min(x)) / (4 * horizontal)
    camera.data.shift_y = (max(y) + min(y)) / (4 * horizontal)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('meshes', nargs='*', help='Render these mesh names only')
    parser.add_argument('--source', type=Path, default=HERE / 'Weapons.glb')
    parser.add_argument('--out', type=Path, default=HERE / 'Portraits')
    args = parser.parse_args()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(args.source.resolve()))
    meshes = {obj.name: obj for obj in bpy.context.scene.objects if obj.type == 'MESH'}
    targets = args.meshes or [*GUNS, *sorted(name for name in meshes if name.startswith('SM_LRM20'))]
    for obj in meshes.values():
        obj.hide_render = True
    scene = studio()
    args.out.mkdir(parents=True, exist_ok=True)
    for name in targets:
        obj = meshes[name]
        frame(obj, scene.camera)
        obj.hide_render = False
        scene.render.filepath = str((args.out / f'T_{name}.png').resolve())
        bpy.ops.render.render(write_still=True)
        obj.hide_render = True


if __name__ == '__main__':
    main()
