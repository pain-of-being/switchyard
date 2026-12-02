"""Import a prepared native world into private LocalPlaytests content in the current Unreal project.

Set SWITCHYARD_MAP_IMPORT to the world basename produced by ArtSource/Maps/prepare.py.
"""

import json
import os
from pathlib import Path
import re
import struct
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
WORLD = os.environ.get("SWITCHYARD_MAP_IMPORT", "")
if not re.fullmatch(r"[A-Za-z][A-Za-z0-9]*2017", WORLD) or WORLD == "CanyonNetwork2017":
    raise ValueError("Set SWITCHYARD_MAP_IMPORT to a prepared additional 2017 world")
INPUT = ROOT / "Saved/NativeMaps2017" / WORLD
survey = json.loads((INPUT / "Survey.json").read_text())
if survey.get("schema") != 1 or survey.get("world") != WORLD or survey["source"]["kind"] != "combat":
    raise ValueError("Invalid map survey")
LEVEL = "/Game/LocalPlaytests/" + WORLD
BASE = "/Game/LocalPlaytests/Maps2017/" + WORLD
GEO, MATS, TEX = (BASE + "/" + p for p in ("Geometry", "Materials", "Textures"))
TAG = "Native2017_" + WORLD
STAGE = os.environ.get("SWITCHYARD_MAP_STAGE", "all")
if STAGE not in ("all", "level", "materials", "scenery", "collision", "forest-details", "forest-water", "forest-wreck"):
    raise ValueError("Unknown SWITCHYARD_MAP_STAGE: " + STAGE)
if STAGE in ("forest-details", "forest-water", "forest-wreck") and WORLD != "ForestColony2017":
    raise ValueError(f"The {STAGE} stage requires Forest Colony")
if STAGE == "collision" and not any(n.startswith("Physics_") for n in survey["scene"]["mesh_files"]):
    raise ValueError("This world needs separate collision sources for a collision-only rebuild")
REBUILD_LEVEL = STAGE == "level"
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)


def color(values):
    return ue.LinearColor(*values[:3], 1.0)


def save_asset(value):
    if not assets.save_loaded_asset(value, False):
        raise RuntimeError("Failed to save " + value.get_path_name())


def textures():
    tasks = []
    for path in sorted((INPUT / "Textures").iterdir()):
        wreck_texture = WORLD == "ForestColony2017" and path.stem.startswith("T_FW_")
        if STAGE == "forest-wreck" and not wreck_texture:
            continue
        forest_detail = WORLD == "ForestColony2017" and path.stem.startswith(("T_FF_", "T_FC_"))
        if STAGE == "forest-details" and not forest_detail:
            continue
        if (
            STAGE in ("level", "materials", "collision")
            and (STAGE == "materials" or path.stem != "T_Ambient")
            and not (STAGE == "materials" and (forest_detail or wreck_texture))
            and assets.does_asset_exist(TEX + "/" + path.stem)
        ):
            continue
        task = ue.AssetImportTask()
        task.filename = str(path)
        task.destination_path = TEX
        task.automated = True
        task.replace_existing = True
        task.save = True
        tasks.append(task)
    tools.import_asset_tasks(tasks)
    result = {}
    wreck_inputs = None
    if STAGE == "forest-wreck":
        slots = json.loads((INPUT / "ForestWreck.json").read_text())["slots"]
        wreck_inputs = {name for slot in slots.values() for name in slot.values()}
    for path in sorted((INPUT / "Textures").iterdir()):
        if wreck_inputs is not None and path.stem not in wreck_inputs:
            continue
        label = path.stem
        image = assets.load_asset(TEX + "/" + label)
        expected = ue.TextureCube if path.suffix == ".hdr" else ue.Texture2D
        if not isinstance(image, expected):
            raise RuntimeError("Texture import failed: " + label)
        result[label] = image
        if STAGE in ("level", "materials", "collision", "forest-details", "forest-wreck"):
            continue
        if label == "T_Chart":
            image.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_UI)
            image.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_EDITOR_ICON)
        if label == "T_Cover":
            image.set_editor_property("srgb", True)
        save_asset(image)
    return result


def vector_parameter(mat, key, values, x, y):
    return node(
        mat,
        ue.MaterialExpressionVectorParameter,
        x,
        y,
        parameter_name=key,
        default_value=ue.LinearColor(*values),
    )


def finish_instance(name, master, params):
    material = asset(MATS, name, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
    edit.set_material_instance_parent(material, master)
    for key, value in params.items():
        if isinstance(value, ue.Texture):
            edit.set_material_instance_texture_parameter_value(material, key, value)
        elif isinstance(value, ue.LinearColor):
            edit.set_material_instance_vector_parameter_value(material, key, value)
        else:
            edit.set_material_instance_scalar_parameter_value(material, key, value)
    edit.update_material_instance(material)
    save_asset(material)
    return material


def forest_details(images, materials):
    import ForestColonyCliffs

    updated = set()
    for name, helper in (("ForestFoliage", ForestColonyFoliage), ("ForestCliffs", ForestColonyCliffs)):
        manifest = INPUT / (name + ".json")
        if not manifest.is_file():
            continue
        slots = json.loads(manifest.read_text())["slots"]
        # A targeted rebake reuses the exact material objects referenced by the saved meshes.
        for slot in slots:
            if slot not in survey["scene"]["materials"] or slot in updated:
                raise ValueError("Unknown or repeated detail material " + slot)
            if slot not in materials:
                original = assets.load_asset(MATS + "/" + slot)
                if not isinstance(original, ue.MaterialInstanceConstant):
                    raise ValueError("Import the full Forest Colony scenery before updating " + slot)
                materials[slot] = original
        helper.apply(INPUT, images, MATS, materials, finish_instance)
        updated.update(slots)
    if STAGE == "forest-details" and not updated:
        raise ValueError("Prepare the Forest Colony detail textures before a forest-details bake")
    return len(updated)


def finishes(images):
    white = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    result = {"Physics": assets.load_asset("/Engine/EngineMaterials/DefaultMaterial")}
    mat = asset(MATS, "M_Ground", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    if WORLD == "ForestColony2017":
        mat.set_editor_property("used_with_nanite", True)
    world = node(mat, ue.MaterialExpressionWorldPosition, -1150, 80)
    ratio = vector_parameter(mat, "Repeat", (1.0, 1.0, 0.0, 1.0), -1100, 220)
    ox, oy, oz = survey["origin_m"]
    uv = custom(
        mat,
        "Source detail coordinates",
        "float3 p=P*.01+float3(%f,%f,%f); float3 n=abs(cross(ddx(P),ddy(P))); return (n.z>=max(n.x,n.y)?p.yx:(n.x>=n.y?p.yz:p.xz))*S.xy;"
        % (oy, ox, oz),
        ue.CustomMaterialOutputType.CMOT_FLOAT2,
        {"P": world, "S": ratio},
        -850,
        110,
    )
    cover = node(mat, ue.MaterialExpressionTextureSample, -620, -120, texture=images["T_Cover"])
    detail = node(
        mat, ue.MaterialExpressionTextureSampleParameter2D, -620, 100, parameter_name="Detail", texture=white
    )
    wire(uv, detail, "")
    mean = vector_parameter(mat, "Mean", (0.25, 0.25, 0.25, 1.0), -600, 330)
    c = custom(
        mat,
        "Native cover and surface grain",
        "return saturate(C*clamp(D/max(M,float3(.007,.007,.007)),.45,1.85));",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {"C": cover, "D": detail, "M": mean},
        -280,
        60,
    )
    prop(c, "BASE_COLOR")
    prop(node(mat, ue.MaterialExpressionConstant, -240, 270, r=0.9), "ROUGHNESS")
    edit.recompile_material(mat)
    save_asset(mat)
    for layer, s in survey["ground"]["layers"].items():
        srgb = s["mean_srgb"]
        linear = [((v + 0.055) / 1.055) ** 2.4 if v > 0.04045 else v / 12.92 for v in srgb]
        result[layer] = finish_instance(
            "MI_" + layer,
            mat,
            dict(
                Detail=images.get(s["image"], white),
                Repeat=ue.LinearColor(*s["tile"], 0.0, 1.0),
                Mean=color(linear),
            ),
        )
    if WORLD == "ForestColony2017":
        import ForestColonyGround

        if ForestColonyGround.applies(survey, INPUT):
            result.update(ForestColonyGround.finish_layers(survey, INPUT, images, MATS))
    masters = {}
    for kind in ("Opaque", "Masked", "Translucent", "Cloud"):
        m = asset(MATS, "M_Props" + kind, ue.Material, ue.MaterialFactoryNew())
        edit.delete_all_material_expressions(m)
        edit.set_material_usage(m, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
        if kind != "Opaque":
            m.set_editor_property(
                "blend_mode", ue.BlendMode.BLEND_MASKED if kind == "Masked" else ue.BlendMode.BLEND_TRANSLUCENT
            )
            m.set_editor_property("two_sided", True)
        src = node(
            m, ue.MaterialExpressionTextureSampleParameter2D, -600, 0, parameter_name="Image", texture=white
        )
        uv = node(m, ue.MaterialExpressionTextureCoordinate, -1140, -80)
        scale = vector_parameter(m, "Repeat", (1.0, 1.0, 0.0, 1.0), -1140, 100)
        tile = custom(
            m,
            "Original material tiling",
            "return U*S.xy;",
            ue.CustomMaterialOutputType.CMOT_FLOAT2,
            {"U": uv, "S": scale},
            -860,
            0,
        )
        wire(tile, src, "")
        tint = vector_parameter(m, "Tint", (1.0, 1.0, 1.0, 1.0), -610, 180)
        rgb = custom(
            m,
            "Original diffuse and tint",
            "return I*T;",
            ue.CustomMaterialOutputType.CMOT_FLOAT3,
            {"I": src, "T": tint},
            -290,
            -30,
        )
        if kind == "Cloud":
            m.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
            prop(rgb, "EMISSIVE_COLOR")
        else:
            prop(rgb, "BASE_COLOR")
        if kind == "Masked":
            cutoff = node(
                m, ue.MaterialExpressionScalarParameter, -650, 370, parameter_name="Cut", default_value=0.5
            )
            alpha = custom(
                m,
                "Original cutout",
                "return A>=C ? 1.0 : 0.0;",
                ue.CustomMaterialOutputType.CMOT_FLOAT1,
                {"A": src, "C": cutoff},
                -280,
                220,
            )
            wire(src, alpha, "A", "A")
            prop(alpha, "OPACITY_MASK")
        elif kind in ("Translucent", "Cloud"):
            opacity = node(
                m, ue.MaterialExpressionScalarParameter, -650, 370, parameter_name="Opacity", default_value=1.0
            )
            alpha = custom(
                m,
                "Source transparency",
                "return A*O;",
                ue.CustomMaterialOutputType.CMOT_FLOAT1,
                {"A": src, "O": opacity},
                -280,
                210,
            )
            wire(src, alpha, "A", "A")
            prop(alpha, "OPACITY")
        else:
            prop(node(m, ue.MaterialExpressionConstant, -250, 290, r=0.78), "ROUGHNESS")
        edit.recompile_material(m)
        save_asset(m)
        masters[kind] = m
    for key, s in survey["scene"]["materials"].items():
        if s["shader"] == "distanceclouds":
            kind = "Cloud"
        elif s["alpha_test"] > 0:
            kind = "Masked"
        elif s.get("terrain_overlay") or s["opacity"] < 0.98 or s["shader"] == "templbeamproc":
            kind = "Translucent"
        else:
            kind = "Opaque"
        params = dict(
            Image=images.get(s["image"], white),
            Tint=color(s["tint"]),
            Repeat=ue.LinearColor(*s["tile"], 0.0, 1.0),
        )
        if kind == "Masked":
            params["Cut"] = s["alpha_test"]
        if kind == "Cloud":
            lighting = survey["lighting"]
            peak = max(max(lighting["sun"]), 1e-9)
            params["Tint"] = color(
                [
                    sky + v / peak * lighting["sun_intensity"] / 3.14159265
                    for v, sky in zip(lighting["sun"], lighting["sky"])
                ]
            )
        if kind in ("Translucent", "Cloud"):
            params["Opacity"] = s["opacity"]
        result[key] = finish_instance(key, masters[kind], params)
    if WORLD == "ForestColony2017":
        forest_details(images, result)
        if (INPUT / "ForestWreck.json").exists():
            ForestColonyWreck.apply(INPUT, images, MATS, result, finish_instance)
    return result


def forest_surface_textures():
    forest = survey["water"]["forest"]
    names = {forest["wave_normal"]}
    for slot, flow in forest["flows"].items():
        names.add(flow["normal"])
        names.add(survey["scene"]["materials"][slot]["image"])
        if flow.get("detail"):
            names.add(flow["detail"]["image"])
    images = {}
    for name in sorted(names):
        texture = assets.load_asset(TEX + "/" + name)
        if not isinstance(texture, ue.Texture2D):
            raise RuntimeError("Missing Forest water source texture " + TEX + "/" + name)
        images[name] = texture
    return images


def water_finishes():
    if not survey["water"]["materials"]:
        return {}
    master = asset(MATS, "M_Water", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(master)
    master.set_editor_property("two_sided", True)
    tint = vector_parameter(master, "Tint", (0.1, 0.1, 0.1, 1.0), -440, -45)
    prop(tint, "BASE_COLOR")
    for key, output, y in (("Roughness", "ROUGHNESS", 100), ("Specular", "SPECULAR", 240)):
        prop(
            node(master, ue.MaterialExpressionScalarParameter, -440, y, parameter_name=key, default_value=0.25),
            output,
        )
    edit.recompile_material(master)
    save_asset(master)
    return {
        key: finish_instance(
            "MI_" + key,
            master,
            dict(
                Tint=color(v["color"]),
                Roughness=(2.0 / (v["shininess"] + 2)) ** 0.25,
                Specular=min(1.0, max(v["specular"])),
            ),
        )
        for key, v in survey["water"]["materials"].items()
    }


def glb_meshes(path):
    with path.open("rb") as f:
        magic, version, _, length, kind = struct.unpack("<4sIII4s", f.read(20))
        if magic != b"glTF" or version != 2 or kind != b"JSON":
            raise ValueError(f"Invalid GLB: {path}")
        return [m["name"] for m in json.loads(f.read(length))["meshes"]]


def geometry(finish):
    ground = set(survey["ground"]["meshes"])
    pipe = ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes = False
    pipe.mesh_pipeline.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE
    pipe.mesh_pipeline.import_skeletal_meshes = False
    pipe.mesh_pipeline.collision = False
    pipe.mesh_pipeline.build_nanite = False
    pipe.material_pipeline.import_materials = False
    pipe.use_source_name_for_asset = False
    mgr = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipe.get_path_name())]
    meshes = {}
    files = survey["ground"]["files"] + survey["scene"]["mesh_files"]
    if survey["water"]["mesh"]:
        files = files + ["Water.glb"]
    for name in files:
        path = INPUT / "Geometry" / name
        import_file = not REBUILD_LEVEL or name == "Water.glb"
        if STAGE == "scenery" and name in survey["ground"]["files"]:
            import_file = False
        if STAGE == "collision":
            import_file = name.startswith("Physics_")
        if WORLD == "ForestColony2017":
            collision_only = name.startswith("Physics_")
            pipe.mesh_pipeline.distance_field_resolution_scale = 0.0 if collision_only else 1.0
            pipe.mesh_pipeline.max_lumen_mesh_cards = 0 if collision_only else 12
        if import_file and not mgr.import_asset(GEO, mgr.create_source_data(str(path)), args):
            raise RuntimeError("Mesh import failed: " + name)
        for meshname in glb_meshes(path):
            mesh = assets.load_asset(GEO + "/" + meshname)
            if not isinstance(mesh, ue.StaticMesh) or mesh.get_num_triangles(0) <= 0:
                raise RuntimeError("Missing imported geometry " + meshname)
            meshes[meshname] = mesh
            if not import_file:
                continue
            # Each edit can rebuild Nanite and distance fields. Set all slots on the tile together.
            slots = list(mesh.static_materials)
            for slot in slots:
                slot.material_interface = finish[str(slot.material_slot_name)]
            mesh.set_editor_property("static_materials", slots)
            if meshname in ground or meshname.endswith("_Physics"):
                body = mesh.get_editor_property("body_setup")
                body.set_editor_property(
                    "collision_trace_flag", ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
                )
                body.set_editor_property("double_sided_geometry", True)
            if WORLD == "ForestColony2017" and meshname.endswith("_Physics"):
                # Interchange may preserve a previously imported asset's per-LOD settings.
                mesh_tools = ue.get_default_object(ue.StaticMeshEditorSubsystem)
                build = mesh_tools.get_lod_build_settings(mesh, 0)
                if build.distance_field_resolution_scale or build.max_lumen_mesh_cards:
                    build.distance_field_resolution_scale = 0
                    build.max_lumen_mesh_cards = 0
                    mesh_tools.set_lod_build_settings(mesh, 0, build)
            if WORLD == "ForestColony2017" and meshname in ground:
                settings = mesh.get_editor_property("nanite_settings")
                settings.enabled = True
                # Movement and traces also use these triangles on the fallback render path.
                settings.set_editor_property("generate_fallback", ue.NaniteGenerateFallback.ENABLED)
                settings.set_editor_property("fallback_target", ue.NaniteFallbackTarget.PERCENT_TRIANGLES)
                settings.set_editor_property("fallback_percent_triangles", 1.0)
                mesh.set_editor_property("nanite_settings", settings)
            save_asset(mesh)
        ue.log("Native map mesh batch: " + name)
    anchor = meshes[survey["ground"]["meshes"][0]]
    def add_socket(name, location, yaw):
        socket = anchor.find_socket(name)
        if not socket:
            socket = ue.StaticMeshSocket(outer=anchor)
            socket.set_editor_property("socket_name", name)
            anchor.add_socket(socket)
        socket.set_editor_property("relative_location", ue.Vector(*location))
        socket.set_editor_property("relative_rotation", ue.Rotator(yaw=yaw))

    for name, site in survey["sites"].items():
        add_socket(name, site["cm"], site["yaw"])
        if "landing_cm" in site:
            add_socket("Landing_" + name, site["landing_cm"], site["yaw"])
    save_asset(anchor)
    return meshes


def instance_blueprint():
    path = BASE + "/BP_MapInstances"
    if assets.does_asset_exist(path):
        return assets.load_asset(path).generated_class()
    factory = ue.BlueprintFactory()
    factory.set_editor_property("parent_class", ue.Actor)
    bp = tools.create_asset("BP_MapInstances", BASE, ue.Blueprint, factory)
    subsystem = ue.get_engine_subsystem(ue.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_blueprint(bp)[0]
    _, error = subsystem.add_new_subobject(
        ue.AddNewSubobjectParams(
            parent_handle=root, new_class=ue.InstancedStaticMeshComponent, blueprint_context=bp
        )
    )
    if str(error):
        raise RuntimeError(str(error))
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    save_asset(bp)
    return bp.generated_class()


def spawn(cls, label, tag):
    actor = actors.spawn_actor_from_class(cls, ue.Vector(), ue.Rotator())
    actor.set_actor_label(label)
    actor.set_editor_property("tags", [TAG, tag])
    return actor


def add_instances(cls, mesh, values, physics, pawn_only):
    if not values:
        return
    actor = spawn(cls, mesh.get_name(), "Native2017Physics" if physics else "Native2017Visual")
    actor.root_component.set_mobility(ue.ComponentMobility.STATIC)
    c = actor.get_component_by_class(ue.InstancedStaticMeshComponent)
    c.set_mobility(ue.ComponentMobility.STATIC)
    c.set_static_mesh(mesh)
    c.set_collision_profile_name("BlockAll" if physics else "NoCollision")
    if WORLD == "ForestColony2017" and not physics:
        cloud_slot = survey["lighting"]["forest_sky"]["cloud_slot"]
        if any(str(slot.material_slot_name) == cloud_slot for slot in mesh.static_materials):
            c.set_receives_decals(False)
    if physics:
        c.set_visibility(False)
        c.set_hidden_in_game(True)
        c.set_cast_shadow(False)
        if pawn_only:
            c.set_collision_response_to_channel(
                ue.CollisionChannel.ECC_VISIBILITY, ue.CollisionResponseType.ECR_IGNORE
            )
            c.set_collision_response_to_channel(
                ue.CollisionChannel.ECC_CAMERA, ue.CollisionResponseType.ECR_IGNORE
            )
    transforms = []
    for row in values:
        t = ue.Transform()
        t.translation = ue.Vector(*row[:3])
        t.rotation = ue.Quat(*row[3:7])
        t.scale3d = ue.Vector(*row[7:])
        transforms.append(t)
    c.add_instances(transforms, False, True)
    if c.get_instance_count() != len(values):
        raise RuntimeError(f"{mesh.get_name()} retained {c.get_instance_count()} of {len(values)} instances")


def environment(arena, images):
    s = survey["lighting"]
    sun = arena.get_component_by_class(ue.DirectionalLightComponent)
    sun.set_world_rotation(ue.Rotator(pitch=s["sun_pitch"], yaw=s["sun_yaw"]), False, False)
    sun.set_light_color(color([v / max(max(s["sun"]), 1e-9) for v in s["sun"]]), True)
    sun.set_intensity(s["sun_intensity"])
    fill = arena.get_component_by_class(ue.SkyLightComponent)
    if "T_Ambient" in images:
        fill.set_editor_property("source_type", ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
        fill.set_cubemap(images["T_Ambient"])
        fill.set_light_color(ue.LinearColor(1.0, 1.0, 1.0, 1.0))
        fill.set_source_cubemap_angle(0.0)
        fill.set_intensity(1.0)
        fill.set_editor_property("lower_hemisphere_is_black", False)
    else:
        fill.set_editor_property("cubemap", None)
        fill.set_light_color(color(s["sky"]))
    fog = s["fog"]
    haze = arena.get_component_by_class(ue.ExponentialHeightFogComponent)
    haze.set_world_location(ue.Vector(0, 0, (fog["height_mwo"] - survey["origin_m"][2]) * 100), False, False)
    haze.set_editor_property("fog_density", fog["density"])
    haze.set_editor_property("fog_height_falloff", fog["height_falloff"])
    haze.set_editor_property("fog_max_opacity", fog["max_opacity"])
    haze.set_editor_property("start_distance", fog["start_distance_cm"])
    haze.set_editor_property("fog_inscattering_luminance", color(fog["inscattering"]))
    haze.set_editor_property("directional_inscattering_luminance", color(fog["directional_inscattering"]))
    if WORLD == "ForestColony2017":
        import ForestColonyEnvironment

        haze.set_editor_property("fog_cutoff_distance", fog["cutoff_distance_cm"])
        ForestColonyEnvironment.apply_sky(arena, survey, mats=MATS)
        return
    sky = asset(MATS, "M_NativeSky", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(sky)
    sky.set_editor_property("two_sided", True)
    sky.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    direction = node(sky, ue.MaterialExpressionCameraVectorWS, -850, 0)
    high = vector_parameter(sky, "Zenith", tuple(s["sky"]) + (1.0,), -850, 145)
    low = vector_parameter(sky, "Horizon", tuple(fog["inscattering"]) + (1.0,), -850, 305)
    rgb = custom(
        sky,
        "Mission sky and fog",
        "return lerp(L,H,saturate(-V.z*1.8));",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {"L": low, "H": high, "V": direction},
        -450,
        30,
    )
    prop(rgb, "EMISSIVE_COLOR")
    edit.recompile_material(sky)
    save_asset(sky)
    for component in arena.get_components_by_class(ue.StaticMeshComponent):
        if component.get_name() == "CanyonSky":
            component.set_material(0, sky)


def support_buried_starts(world, anchor):
    """Preserve original markers when a deployment needs a terrain height within trace reach."""
    lowest = (survey["height_range_m"][0] - survey["origin_m"][2]) * 100.
    for name, site in survey["sites"].items():
        if not name.startswith(("Drop_", "Training")) or site["terrain_m"] is None:
            continue
        x, y, z = site["cm"]
        terrain_z = (site["terrain_m"] - survey["origin_m"][2]) * 100.0
        if terrain_z <= z + 500.0:
            continue

        def landing(top, bottom):
            hit = ue.SystemLibrary.line_trace_single_for_objects(
                world,
                ue.Vector(x, y, top),
                ue.Vector(x, y, bottom),
                [ue.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
                True,
                [],
                ue.DrawDebugTrace.NONE,
                False,
            )
            if hit:
                parts = hit.to_dict()
                if parts["blocking_hit"]:
                    return parts["hit_actor"]
            return None

        contact = landing(z + 500, min(z - 10000, lowest - 100))
        if contact and (
            contact.actor_has_tag("Native2017Physics") or contact.actor_has_tag("Native2017Ground")
        ):
            ue.log("Native underground socket supported at " + name + " on " + contact.get_actor_label())
            continue
        if not landing(terrain_z + 100, terrain_z - 100):
            raise RuntimeError("No terrain at " + name)
        original_name = "Source_" + name
        original = anchor.find_socket(original_name)
        if not original:
            original = ue.StaticMeshSocket(outer=anchor)
            original.set_editor_property("socket_name", original_name)
            anchor.add_socket(original)
        original.set_editor_property("relative_location", ue.Vector(x, y, z))
        original.set_editor_property("relative_rotation", ue.Rotator(yaw=site["yaw"]))
        anchor.find_socket(name).set_editor_property("relative_location", ue.Vector(x, y, terrain_z))
        ue.log(
            f"Native deployment {name}: retained source marker, raised runtime socket {(terrain_z - z) * 0.01:.4f} m"
        )
    save_asset(anchor)


def write_level(meshes, images, unit_class, materials):
    if assets.does_asset_exist(LEVEL):
        if not levels.load_level(LEVEL):
            raise RuntimeError("Cannot reopen map")
        old = [a for a in actors.get_all_level_actors() if TAG in [str(t) for t in a.tags]]
        if not old:
            raise RuntimeError("Refusing to replace a world owned by another importer")
        for a in old:
            actors.destroy_actor(a)
    else:
        ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    arena = spawn(
        ue.load_class(None, "/Script/MechPrototype.RangeArena"),
        survey["source"]["name"] + " / Testing Grounds",
        "Native2017Ground",
    )
    arena.set_editor_property("relief_chart", images["T_Chart"])
    if WORLD == "ForestColony2017":
        import ForestColonyFootsteps

        ForestColonyFootsteps.assign(arena, survey, INPUT)
    first, *ground = survey["ground"]["meshes"]
    for c in arena.get_components_by_class(ue.StaticMeshComponent):
        if c.get_name() == "Bedrock":
            c.set_static_mesh(meshes[first])
        elif c.get_name() in ("Crossings", "KappaRelay", "Outcrops"):
            c.set_static_mesh(None)
    for c in arena.get_components_by_class(ue.BoxComponent):
        c.set_collision_profile_name("NoCollision")
    for name in ground:
        actor = spawn(ue.StaticMeshActor, name, "Native2017Ground")
        c = actor.static_mesh_component
        c.set_static_mesh(meshes[name])
        c.set_collision_profile_name("BlockAll")
        c.set_mobility(ue.ComponentMobility.STATIC)
    if survey["water"]["mesh"]:
        actor = spawn(ue.StaticMeshActor, "Source water surfaces", "Native2017Water")
        c = actor.static_mesh_component
        c.set_static_mesh(meshes[survey["water"]["mesh"]])
        c.set_collision_profile_name("NoCollision")
        if WORLD == "ForestColony2017":
            c.set_receives_decals(False)
        c.set_cast_shadow(False)
    start = survey["sites"]["TrainingStart"]
    pos = start["cm"]
    pilot = spawn(ue.PlayerStart, "Testing Grounds pilot", "Native2017Start")
    pilot.set_actor_location_and_rotation(
        ue.Vector(pos[0], pos[1], pos[2] + 400), ue.Rotator(yaw=start["yaw"]), False, True
    )
    for p in survey["scene"]["prototypes"]:
        for kind in ("visual", "collision"):
            if p[kind]:
                add_instances(unit_class, meshes[p[kind]], p["instances"], kind == "collision", p["pawn_only"])
    if "decals" in survey:
        ForestColonyDecals.place(survey["decals"], materials, spawn)
    environment(arena, images)
    if WORLD == "ForestColony2017":
        ForestColonyEnvironment.place_spray(survey, images, base=BASE, mats=MATS, spawn=spawn)
        ForestColonyFoliage.apply_needle_shadow_cache(actors.get_all_level_actors())
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    if not ue.EditorLoadingAndSavingUtils.save_map(world, LEVEL):
        raise RuntimeError("Native map save failed")
    if not levels.load_level("/Engine/Maps/Entry") or not levels.load_level(LEVEL):
        raise RuntimeError("Cannot reopen saved native collision")
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    bedrock = assets.load_asset(GEO + "/" + first)
    support_buried_starts(world, bedrock)
    ue.log(
        f"NATIVE 2017 MAP IMPORT PASSED | {LEVEL} | {len(meshes)} meshes | {len(survey['sites'])} survey sockets"
    )


def run():
    if STAGE == "forest-water":
        materials = ForestColonyEnvironment.surface_finishes(survey, forest_surface_textures(), MATS, finish_instance)
        expected = set(survey["water"]["materials"]) | set(survey["water"]["forest"]["flows"])
        if set(materials) != expected:
            raise RuntimeError("Forest water refresh returned unexpected material slots")
        ue.log(f"NATIVE 2017 MAP IMPORT PASSED | {WORLD} | {len(materials)} water surface slots refreshed")
        return
    for dest in (BASE, GEO, MATS, TEX):
        assets.make_directory(dest)
    images = textures()
    if STAGE == "forest-wreck":
        count = ForestColonyWreck.apply(INPUT, images, MATS, {}, finish_instance)
        ue.log(f"NATIVE 2017 MAP IMPORT PASSED | {WORLD} | {count} wreck slots refreshed")
        return
    if STAGE == "forest-details":
        count = forest_details(images, {})
        if assets.does_asset_exist(LEVEL):
            if not levels.load_level(LEVEL):
                raise RuntimeError("Cannot open Forest Colony for the tree shadow update")
            if ForestColonyFoliage.apply_needle_shadow_cache(actors.get_all_level_actors()):
                if not levels.save_current_level():
                    raise RuntimeError("Cannot save Forest Colony tree shadows")
        ue.log(f"NATIVE 2017 MAP IMPORT PASSED | {WORLD} | {count} existing scenery materials refreshed")
        return
    materials = {} if REBUILD_LEVEL else finishes(images)
    if WORLD == "ForestColony2017":
        materials.update(ForestColonyEnvironment.water_finishes(survey, images, MATS, finish_instance))
        materials.update(ForestColonyDecals.finishes(survey["decals"], images, MATS, finish_instance))
    else:
        materials.update(water_finishes())
    if STAGE == "materials":
        ue.log(f"NATIVE 2017 MAP IMPORT PASSED | {WORLD} | {len(materials)} materials refreshed")
    else:
        write_level(geometry(materials), images, instance_blueprint(), materials)


if WORLD == "ForestColony2017":
    import ForestColonyDecals
    import ForestColonyWreck
    import ForestColonyEnvironment
    import ForestColonyFoliage

run()
