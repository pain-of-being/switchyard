"""Bake or cold-verify the local 2017 TBR-Prime pilot interior. See ArtSource/Chassis/TimberWolfCockpit."""
import hashlib
import json
import os
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, edit, node, prop, tools, wire

DEST = "/Game/LocalPlaytests/TimberWolfCockpit"
NAME = "SM_TimberWolfCockpit"
TARGET = "SK_TimberWolfRangeTarget"
SHELL = "SM_TimberWolfCockpitShell"
JOYSTICK = "SM_TimberWolfJoystick"
THROTTLE = "SM_TimberWolfThrottle"
PART_TRIANGLES = {SHELL: 26095, JOYSTICK: 424, THROTTLE: 135}
REFERENCE_GLB = "1748105febfd8195c6aecf955a8ed9778a74f02d468192c58f3b16f84380c737"
SLOTS = {
    "timberwolf_a_cockpit_standard_main": "main", "timberwolf_a_cockpit_standard": "shell",
    "cockpit_shared": "cockpit_shared", "Cables": "Cables", "Steel": "Steel", "leather": "leather",
    "monitor_1": "monitor_1", "monitor_2": "monitor_2", "monitor_3": "monitor_3", "monitor_8": "monitor_8",
    "glass": "glass",
}


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save {obj.get_path_name()}")


def check_file(path, expected):
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != expected:
        raise ValueError(f"{path} has SHA-256 {digest}, expected {expected}. Regenerate the October cabin inputs.")


def source_directory():
    project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
    return project / os.environ.get("SWITCHYARD_TBR_COCKPIT_SOURCE", "Saved/TimberWolfCockpit")


def read_inputs():
    source = source_directory()
    manifest = json.loads((source / "CabinManifest.json").read_text(encoding="utf-8"))
    inputs = json.loads((source / "MaterialInputs.json").read_text(encoding="utf-8"))
    if manifest["binding"]["glb_sha256"] != REFERENCE_GLB:
        raise ValueError("Expected the approved 2017 cabin GLB. Use the extractor and image encoder in the art README.")
    check_file(source / (NAME + ".glb"), REFERENCE_GLB)
    if {m["name"] for m in inputs["materials"]} != SLOTS.keys() or len(inputs["textures"]) != 26:
        raise ValueError("Expected 11 donor material slots and 26 textures")
    for texture in inputs["textures"]:
        check_file(source / texture["png"], texture["sha256"])
    return source, manifest, inputs


def import_textures(source, inputs):
    folder = DEST + "/Textures"
    tasks = []
    for texture in inputs["textures"]:
        task = ue.AssetImportTask()
        task.filename = str(source / texture["png"])
        task.destination_path = folder
        task.destination_name = texture["name"]
        task.automated = True
        task.replace_existing = True
        task.save = False
        tasks.append(task)
    tools.import_asset_tasks(tasks)
    compression = ue.TextureCompressionSettings
    modes = {"normal": compression.TC_NORMALMAP, "mask": compression.TC_MASKS, "color": compression.TC_DEFAULT}
    textures = []
    for texture in inputs["textures"]:
        obj = assets.load_asset(folder + "/" + texture["name"])
        if not isinstance(obj, ue.Texture2D):
            raise RuntimeError(f"Missing local texture {texture['name']}")
        role = texture["role"]
        obj.set_editor_property("compression_settings", modes[role])
        obj.set_editor_property("srgb", role == "color")
        # UE's glTF translator uses this same tangent-space conversion for normal maps.
        obj.set_editor_property("flip_green_channel", role == "normal")
        save(obj)
        textures.append(obj)
    return textures


def build_material(data, textures, inputs, manifest):
    slot = data["name"]
    mat = asset(DEST + "/Materials", "M_TBR_" + SLOTS[slot], ue.Material, ue.MaterialFactoryNew())
    # UE 5.8 bulk removal mutates its expression array during iteration.
    for expression in list(edit.get_material_expressions(mat)):
        edit.delete_material_expression(mat, expression)

    def vector(rgb, x, y):
        return node(mat, ue.MaterialExpressionConstant3Vector, x, y, constant=ue.LinearColor(*rgb[:3], 1.0))

    def scalar(value, x, y):
        return node(mat, ue.MaterialExpressionConstant, x, y, r=value)

    def multiply(a, b, x, y):
        product = node(mat, ue.MaterialExpressionMultiply, x, y)
        wire(a, product, "A")
        wire(b, product, "B")
        return product

    def sample(ref, x, y):
        index = inputs["texture_indices"][ref["index"]]
        kind = {"color": "COLOR", "mask": "MASKS", "normal": "NORMAL"}[inputs["textures"][index]["role"]]
        return node(mat, ue.MaterialExpressionTextureSample, x, y, texture=textures[index],
                    sampler_type=getattr(ue.MaterialSamplerType, "SAMPLERTYPE_" + kind))

    pbr = data["pbrMetallicRoughness"]
    tint = vector(pbr["baseColorFactor"], -900, -90)
    base = tint
    if "baseColorTexture" in pbr:
        diffuse = sample(pbr["baseColorTexture"], -1120, -380)
        base = multiply(diffuse, tint, -530, -300)
    if slot == "glass":
        mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property("two_sided", True)
        mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
        prop(base, "EMISSIVE_COLOR")
        prop(diffuse, "OPACITY", "A")
    else:
        if "VERTCOLORS" in manifest["drawn_materials"][slot]["features"]:
            base = multiply(base, node(mat, ue.MaterialExpressionVertexColor, -680, -510), -300, -420)
        prop(base, "BASE_COLOR")
        prop(scalar(pbr["metallicFactor"], -200, 400), "METALLIC")
        if "metallicRoughnessTexture" in pbr:
            prop(sample(pbr["metallicRoughnessTexture"], -650, 150), "ROUGHNESS", "G")
        else:
            prop(scalar(pbr["roughnessFactor"], -200, 150), "ROUGHNESS")
        if "normalTexture" in data:
            prop(sample(data["normalTexture"], -650, 450), "NORMAL")
        if "emissiveTexture" in data:
            prop(sample(data["emissiveTexture"], -650, 750), "EMISSIVE_COLOR")
        specular = data.get("extensions", {}).get("KHR_materials_specular", {})
        if "specularColorTexture" in specular:
            image = sample(specular["specularColorTexture"], -1080, 970)
            luminance = node(mat, ue.MaterialExpressionDotProduct, -450, 960)
            wire(image, luminance, "A")
            wire(vector((.2126, .7152, .0722), -830, 1250), luminance, "B")
            prop(luminance, "SPECULAR")
    edit.recompile_material(mat)
    save(mat)
    return mat


def import_geometry(source, name, skeleton=None):
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.reimport_strategy = ue.ReimportStrategyFlags.APPLY_PIPELINE_PROPERTIES
    common = pipeline.common_meshes_properties
    common.bake_meshes = skeleton is None
    common.bake_pivot_meshes = False
    common.recompute_normals = False
    common.recompute_tangents = False
    common.remove_degenerates = False
    common.use_high_precision_tangent_basis = True
    common.use_full_precision_u_vs = True

    meshes = pipeline.mesh_pipeline
    meshes.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.ALL
    meshes.import_static_meshes = skeleton is None
    meshes.import_skeletal_meshes = skeleton is not None
    if skeleton is not None:
        pipeline.common_skeletal_meshes_and_animations_properties.skeleton = skeleton
        meshes.update_skeleton_reference_pose = False
    meshes.create_physics_asset = False
    meshes.collision = False
    meshes.build_nanite = False
    meshes.generate_lightmap_u_vs = False
    pipeline.animation_pipeline.import_animations = False
    pipeline.material_pipeline.import_materials = False
    pipeline.material_pipeline.texture_pipeline.import_textures = False
    pipeline.use_source_name_for_asset = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.destination_name = name
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    glb = source / (name + ".glb")
    if not manager.import_asset(DEST, manager.create_source_data(str(glb)), args):
        raise RuntimeError(f"Interchange failed on {glb}")
    mesh = assets.load_asset(DEST + "/" + name)
    if not isinstance(mesh, ue.StaticMesh if skeleton is None else ue.SkeletalMesh):
        raise RuntimeError(f"Missing {DEST}/{name}")
    return mesh


def configure_static_mesh(mesh, materials):
    slots = list(mesh.static_materials)
    if {str(s.material_slot_name) for s in slots} != materials.keys() or len(slots) != len(materials):
        raise RuntimeError("Imported mesh material slots differ from the cabin MTL")
    for slot in slots:
        slot.set_editor_property("material_interface", materials[str(slot.material_slot_name)])
    mesh.set_editor_property("static_materials", slots)
    mesh.set_editor_property("allow_cpu_access", True)
    mesh.set_editor_property("has_navigation_data", False)
    # Existing imports may retain half UVs on reimport. Some panel UVs tile above 63.
    editor = ue.get_default_object(ue.StaticMeshEditorSubsystem)
    flags = editor.get_lod_build_settings(mesh, 0)
    if not flags.use_full_precision_u_vs:
        flags.use_full_precision_u_vs = True
        editor.set_lod_build_settings(mesh, 0, flags)


def set_socket(mesh, name, location, rotation):
    socket = mesh.find_socket(name)
    if not socket:
        socket = ue.StaticMeshSocket(outer=mesh)
        socket.set_editor_property("socket_name", name)
        mesh.add_socket(socket)
    socket.set_editor_property("relative_location", location)
    socket.set_editor_property("relative_rotation", rotation)
    socket.set_editor_property("relative_scale", ue.Vector(1, 1, 1))


def import_mesh(source, materials, camera, manifest):
    mesh = import_geometry(source, NAME)
    configure_static_mesh(mesh, materials)
    rotation = ue.MathLibrary.make_rot_from_xz(ue.Vector(*camera["forward"]), ue.Vector(*camera["up"]))
    set_socket(mesh, manifest["eye"]["camera"], ue.Vector(*camera["eye_cm"]), rotation)
    assets.set_metadata_tag(mesh, "PilotVerticalFov1x", str(manifest["eye"]["field_of_view_degrees"]["vertical"]))
    assets.set_metadata_tag(mesh, "SourceReferenceSHA256", manifest["binding"]["glb_sha256"])
    save(mesh)


def import_controls(source):
    manifest = json.loads((source / "ControlsManifest.json").read_text(encoding="utf-8"))
    if (manifest["source_sha256"] != REFERENCE_GLB
            or {n: record["triangles"] for n, record in manifest["meshes"].items()} != PART_TRIANGLES
            or set(manifest["sockets"]) != {"Control_Joystick", "Control_Throttle"}):
        raise ValueError("Expected the October 2017 split cockpit inputs")
    check_file(source / (NAME + ".glb"), REFERENCE_GLB)
    for name, record in manifest["meshes"].items():
        check_file(source / (name + ".glb"), record["sha256"])
    full = assets.load_asset(DEST + "/" + NAME)
    if not full or assets.get_metadata_tag(full, "SourceReferenceSHA256") != REFERENCE_GLB:
        raise RuntimeError("Import the approved full Timber Wolf cockpit first")
    materials = {str(slot.material_slot_name): slot.material_interface for slot in full.static_materials}
    eye = full.find_socket("PilotEye_1x")
    for name in PART_TRIANGLES:
        mesh = import_geometry(source, name)
        configure_static_mesh(mesh, materials if name == SHELL else {"cockpit_shared": materials["cockpit_shared"]})
        if name == SHELL:
            set_socket(mesh, "PilotEye_1x", eye.relative_location, eye.relative_rotation)
            assets.set_metadata_tag(mesh, "PilotVerticalFov1x", assets.get_metadata_tag(full, "PilotVerticalFov1x"))
            for socket, frame in manifest["sockets"].items():
                rotation = ue.MathLibrary.make_rot_from_xz(ue.Vector(*frame["forward"]), ue.Vector(*frame["up"]))
                set_socket(mesh, socket, ue.Vector(*frame["location_cm"]), rotation)
        assets.set_metadata_tag(mesh, "SourceReferenceSHA256", REFERENCE_GLB)
        save(mesh)


def verify_controls():
    # The saved native meshes can be checked with the source archives and the intermediate GLBs offline.
    def xyz(vector):
        return vector.x, vector.y, vector.z

    def angles(rotator):
        return rotator.pitch, rotator.yaw, rotator.roll

    def near(actual, expected, tolerance):
        return max(abs(a - b) for a, b in zip(actual, expected)) <= tolerance

    full = assets.load_asset(DEST + "/" + NAME)
    materials = {str(slot.material_slot_name): slot.material_interface for slot in full.static_materials}
    editor = ue.get_default_object(ue.StaticMeshEditorSubsystem)
    for name, count in PART_TRIANGLES.items():
        mesh = assets.load_asset(DEST + "/" + name)
        if (not isinstance(mesh, ue.StaticMesh) or mesh.get_num_lods() != 1 or mesh.get_num_triangles(0) != count
                or assets.get_metadata_tag(mesh, "SourceReferenceSHA256") != REFERENCE_GLB
                or not editor.get_lod_build_settings(mesh, 0).use_full_precision_u_vs or mesh.get_editor_property("has_navigation_data")):
            raise RuntimeError(f"Invalid split pilot mesh {name}, expected {count} donor triangles")
        expected = materials if name == SHELL else {"cockpit_shared": materials["cockpit_shared"]}
        actual = {str(slot.material_slot_name): slot.material_interface for slot in mesh.static_materials}
        if actual != expected or mesh.get_num_sections(0) != len(expected):
            raise RuntimeError(f"{name} must use the existing donor materials")
        box = mesh.get_bounding_box()
        if name == SHELL:
            original_bounds = full.get_bounding_box()
            bounds = xyz(original_bounds.min), xyz(original_bounds.max)
            for label, pos, pitch, yaw, roll in (
                    ("Control_Joystick", (301.431333, 43.551222, 1159.442785), .0037286, -.0000286, .0000713),
                    ("Control_Throttle", (292.833376, -47.476099, 1157.294501), .0018642, .0225804, .0000634)):
                socket = mesh.find_socket(label)
                if (not socket or not near(xyz(socket.relative_location), pos, .002)
                        or not near(angles(socket.relative_rotation), (pitch, yaw, roll), .0001)
                        or not near(xyz(socket.relative_scale), (1, 1, 1), .00001)):
                    raise RuntimeError(f"Invalid neutral donor socket {label}")
            camera = mesh.find_socket("PilotEye_1x")
            eye = full.find_socket("PilotEye_1x")
            if (not camera or not near(xyz(camera.relative_location), xyz(eye.relative_location), .002)
                    or not near(angles(camera.relative_rotation), angles(eye.relative_rotation), .0001)
                    or float(assets.get_metadata_tag(mesh, "PilotVerticalFov1x")) != 60.):
                raise RuntimeError("Split shell changed the approved cockpit eye")
        elif name == JOYSTICK:
            bounds = ((-4.156265, -4.749287, -.829106), (9.241036, 6.656037, 24.716146))
        else:
            bounds = ((-6.109749, -5.621105, -.348686), (6.234871, 14.565524, 13.122131))
        if not near(xyz(box.min), bounds[0], .002) or not near(xyz(box.max), bounds[1], .002):
            raise RuntimeError(f"Unexpected pivot-space bounds on {name}: {box.min} to {box.max}")
    ue.log("Timber Wolf controls verified: 26,095 shell + 424 joystick + 135 throttle; donor eye, pivots and materials")


def import_range_target(source):
    chassis = assets.load_asset("/Game/Switchyard/Chassis/Rig/SK_TimberWolf")
    cabin = assets.load_asset(DEST + "/" + NAME)
    if not chassis or not cabin:
        raise RuntimeError("Import the Timber Wolf chassis and pilot cabin before the Canyon target.")
    finishes = {str(slot.material_slot_name): slot.material_interface for slot in chassis.materials}
    for slot in cabin.static_materials:
        name = str(slot.material_slot_name)
        material = slot.material_interface
        if not material.get_editor_property("used_with_skeletal_mesh"):
            edit.set_material_usage(material, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH)
            save(material)
        # The pilot art leaves the roof, rails and frame open on their outside faces.
        if SLOTS[name] in {"main", "shell", "Steel", "cockpit_shared", "Cables"}:
            exterior = asset(DEST + "/Materials", "MI_TBR_Exterior_" + SLOTS[name],
                             ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
            edit.set_material_instance_parent(exterior, material)
            overrides = exterior.get_editor_property("base_property_overrides")
            overrides.set_editor_property("override_two_sided", True)
            overrides.set_editor_property("two_sided", True)
            exterior.set_editor_property("base_property_overrides", overrides)
            edit.update_material_instance(exterior)
            save(exterior)
            material = exterior
        finishes["Cabin_" + name] = material

    mesh = import_geometry(source, TARGET, chassis.skeleton)
    slots = list(mesh.materials)
    for slot in slots:
        slot.material_interface = finishes[str(slot.material_slot_name)]
    mesh.set_editor_property("materials", slots)
    # The live damage model traces the rigidly posed faces of this mesh, including its glass.
    ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem).set_allow_cpu_access(mesh, True)
    save(mesh)
    ue.log(f"Imported Canyon Timber Wolf target {mesh.get_path_name()}")


def verify():
    """Read the saved asset and all its material slots; this mode also works without the donor files."""
    mesh = assets.load_asset(DEST + "/" + NAME)
    if not isinstance(mesh, ue.StaticMesh) or mesh.get_num_lods() != 1 or mesh.get_num_triangles(0) != 26654:
        raise RuntimeError("Expected the 26,654-triangle cabin LOD 0")
    editor = ue.get_default_object(ue.StaticMeshEditorSubsystem)
    if not editor.get_lod_build_settings(mesh, 0).use_full_precision_u_vs or mesh.get_editor_property("has_navigation_data"):
        raise RuntimeError("Cabin LOD build or navigation flags differ from the reference")
    box = mesh.get_bounding_box()
    eye = mesh.find_socket("PilotEye_1x")
    if not eye:
        raise RuntimeError("Missing PilotEye_1x socket")
    for value, expected in [(box.min, (51.91954, -111.70822, 1095.68161)),
                            (box.max, (437.11228, 111.31323, 1336.79308)),
                            (eye.relative_location, (277.71, .00011, 1229.17))]:
        if max(abs(a - b) for a, b in zip((value.x, value.y, value.z), expected)) > .002:
            raise RuntimeError(f"Unexpected feet-origin transform {value}, expected {expected} cm")
    if float(assets.get_metadata_tag(mesh, "PilotVerticalFov1x")) != 60.:
        raise RuntimeError("Unexpected 1x vertical field of view")
    if assets.get_metadata_tag(mesh, "SourceReferenceSHA256") != REFERENCE_GLB:
        raise RuntimeError("Native asset refers to a different GLB")
    if mesh.get_num_sections(0) != len(SLOTS) or {str(s.material_slot_name) for s in mesh.static_materials} != SLOTS.keys():
        raise RuntimeError("Missing native cockpit material sections")
    textures = set()
    for entry in mesh.static_materials:
        slot = str(entry.material_slot_name)
        mat = entry.material_interface
        if not isinstance(mat, ue.Material) or mat.get_path_name().split(".")[0] != DEST + "/Materials/M_TBR_" + SLOTS[slot]:
            raise RuntimeError(f"{slot} has the wrong native material")
        for expr in edit.get_material_expressions(mat):
            if isinstance(expr, ue.MaterialExpressionTextureSample):
                if not isinstance(expr.texture, ue.Texture2D) or not expr.texture.get_path_name().startswith(DEST + "/Textures/"):
                    raise RuntimeError(f"{slot} has a missing or external texture")
                textures.add(expr.texture.get_path_name())
        if slot == "glass":
            opacity = ue.MaterialProperty.MP_OPACITY
            grime = edit.get_material_property_input_node(mat, opacity)
            if (mat.get_editor_property("blend_mode") != ue.BlendMode.BLEND_TRANSLUCENT
                    or not mat.get_editor_property("two_sided") or mat.get_editor_property("shading_model") != ue.MaterialShadingModel.MSM_UNLIT
                    or not isinstance(grime, ue.MaterialExpressionTextureSample)
                    or grime.texture.get_name() != "T_TBR_glass_grime_and_coverage"
                    or edit.get_material_property_input_node_output_name(mat, opacity) != "A"):
                raise RuntimeError("Glazing must use the two-sided translucent donor grime alpha")
    if len(textures) != 26:
        raise RuntimeError(f"Expected 26 native textures, resolved {len(textures)}")
    ue.log(f"Timber Wolf cockpit verified: {mesh.get_path_name()}, 26,654 triangles, 11 materials, 26 textures, eye {eye.relative_location}")


def main():
    flags = ue.SystemLibrary.get_command_line().lower().split()
    if "-verifytimberwolfcontrols" in flags:
        verify_controls()
        return
    if "-timberwolfcontrolsonly" in flags:
        import_controls(source_directory())
        verify_controls()
        return
    if "-timberwolfrangetargetonly" in flags:
        import_range_target(source_directory())
        return
    if "-verifytimberwolfcockpit" not in flags:
        source, manifest, inputs = read_inputs()
        textures = import_textures(source, inputs)
        materials = {m["name"]: build_material(m, textures, inputs, manifest) for m in inputs["materials"]}
        import_mesh(source, materials, inputs["camera"], manifest)
        if (source / "ControlsManifest.json").is_file():
            import_controls(source)
            verify_controls()
        if (source / (TARGET + ".glb")).is_file():
            import_range_target(source)
    verify()


if __name__ == "__main__":
    main()
