"""Bake the flat 45/300 m measurement lane used by the automated cockpit and handling tests."""
import math
import unreal as ue

assets = ue.EditorAssetLibrary
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
folder = "/Game/Automation"
level = folder + "/ControlCourse"
assets.make_directory(folder)
cube = assets.load_asset("/Engine/BasicShapes/Cube")
floor_asset = folder + "/SM_ControlFloor"
floor = assets.load_asset(floor_asset) if assets.does_asset_exist(floor_asset) else assets.duplicate_asset(cube.get_path_name(), floor_asset)
if not floor:
    raise RuntimeError("Could not create the control course floor")

# Unreal's metre cube is centred on its origin. Keep socket coordinates in world
# centimetres so the instrumented lane uses the same baseline on every machine.
floor_scale = (1000, 800, 1)
sites = {
    "PilotStart": (-2200, 0, 0), "TargetNear": (2300, 0, 0), "TargetFar": (27800, 0, 0),
    "Flank": (10700, -2540, 0), "Friendly": (-850, -2900, 0),
    "DeckWest": (17000, -16000, 4200), "DeckEast": (21000, -16000, 4200),
    "RampFoot": (10000, 9000, 0), "RampCrest": (19000, 9000, 3000),
    "JumpShelf": (5200, 5400, 1430),
}
for name, (x, y, z) in sites.items():
    socket = floor.find_socket(name)
    if not socket:
        socket = ue.StaticMeshSocket(outer=floor)
        socket.set_editor_property("socket_name", name)
        floor.add_socket(socket)
    socket.set_editor_property("relative_location", ue.Vector(x / floor_scale[0], y / floor_scale[1], z + 50))
assets.save_loaded_asset(floor, False)

opened = levels.load_level(level) if assets.does_asset_exist(level) else levels.new_level(level, False)
if not opened:
    raise RuntimeError("Could not open the control course")
for existing in actors.get_all_level_actors():
    if "ControlCourse" in map(str, existing.tags):
        actors.destroy_actor(existing)

def spawn(cls, name):
    actor = actors.spawn_actor_from_class(cls, ue.Vector())
    actor.set_actor_label(name)
    actor.set_editor_property("tags", ["ControlCourse"])
    return actor

arena = spawn(ue.load_class(None, "/Script/MechPrototype.RangeArena"), "Control course")
pieces = {part.get_name(): part for part in arena.get_components_by_class(ue.StaticMeshComponent)}
finish = assets.load_asset("/Game/Switchyard/Range/Materials/MI_Concrete")

def block(name, centre, size, pitch=0, part=None):
    if part is None:
        part = spawn(ue.StaticMeshActor, name).static_mesh_component
        part.set_mobility(ue.ComponentMobility.STATIC)
    part.set_static_mesh(cube)
    part.set_material(0, finish)
    part.set_world_scale3d(ue.Vector(*(side / 100 for side in size)))
    part.set_world_location_and_rotation(ue.Vector(*centre), ue.Rotator(pitch=pitch), False, True)
    part.set_collision_profile_name("BlockAll")

bed = pieces["Bedrock"]
bed.set_static_mesh(floor)
bed.set_material(0, finish)
bed.set_world_scale3d(ue.Vector(*floor_scale))
bed.set_world_location(ue.Vector(0, 0, -50), False, True)
block("Bridge", (19000, -16000, 4000), (10000, 2400, 400), part=pieces["Crossings"])
block("Cover", (-250, 1260, 250), (350, 400, 500))
block("Backstop", (0, -8500, 2400), (70000, 700, 4800), part=pieces["Outcrops"])
# At full torso twist the arm and torso sights look back over the pilot's shoulder.
block("Twist backstop", (-18000, 0, 3500), (600, 50000, 7000))
block("Jet shelf", sites["JumpShelf"][:2] + (715,), (3200, 2300, 1430))
run, rise, thickness = 9000, 3000, 100
angle = math.atan2(rise, run)
block("Handling ramp", (14500 + math.sin(angle) * thickness / 2, 9000, 1500 - math.cos(angle) * thickness / 2),
      (math.hypot(run, rise), 3500, thickness), pitch=math.degrees(angle))
block("Ramp landing", (21000, 9000, 1500), (4000, 3500, 3000))
if not levels.save_current_level():
    raise RuntimeError("Could not save the control course")
ue.log("Control course saved")
