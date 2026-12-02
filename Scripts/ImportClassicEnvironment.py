"""Apply the exported October 2017 Canyon Network morning to its local Unreal level.

Run through UnrealEditor-Cmd after ArtSource/Canyon/retail_environment.py and after the level itself is written:

    UnrealEditor-Cmd.exe MechPrototype.uproject /Engine/Maps/Entry -run=pythonscript
        -script=Scripts/ImportClassicEnvironment.py -unattended -nullrhi -nosound -NoSplash [-ClassicEnvironment=light,sky,cards]

It sets the arena's own sun, sky fill, haze and sky dome from Saved/ClassicCanyon2017/Environment/Environment.json and
places the level's cloud sheets and horizon set pieces. The level pass rebuilds the arena, so run this after it.
Use -ClassicEnvironment=planet to update just the planet material on an existing import.
"""
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import sys

import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

ROOT = Path(__file__).resolve().parents[1]
INPUT = ROOT / "Saved" / "ClassicCanyon2017" / "Environment"
LEVEL = "/Game/LocalPlaytests/CanyonNetwork2017"
BASE = "/Game/LocalPlaytests/ClassicCanyon2017/Environment"
TAG = "ClassicEnvironment"
PLANET_TEXTURE = "textures/skys/planets/cn_planet_a.dds"
env = json.loads((INPUT / "Environment.json").read_text())
if not env["source"]["classic_2017"]:
    raise ValueError("The exported environment is not from the October 2017 level")


def colour(rgb, scale=1.):
    return ue.LinearColor(rgb[0] * scale, rgb[1] * scale, rgb[2] * scale, 1.)


def image(path):
    task = ue.AssetImportTask()
    task.filename = str(path)
    task.destination_path = BASE
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    return assets.load_asset(BASE + "/" + path.stem)


def ambient_map():
    """The level's environment probe, already laid out and scaled for Unreal."""
    path = INPUT / env["ambient"]["file"]
    package = BASE + "/" + path.stem
    if assets.does_asset_exist(package):
        cube = assets.load_asset(package)
        source = assets.get_tag_values(package).get("AssetImportData")
        if isinstance(cube, ue.TextureCube) and source and cube.get_editor_property("max_texture_size") == 256:
            imports = json.loads(source)
            if len(imports) == 1 and imports[0].get("FileMD5", "").lower() == hashlib.md5(path.read_bytes()).hexdigest():
                ue.log(f"Classic environment reusing matching probe {cube.get_path_name()}")
                return cube
    cube = image(path)
    if not isinstance(cube, ue.TextureCube):
        raise ValueError(f"The ambient map did not import as a cube map: {cube}")
    cube.set_editor_property("max_texture_size", 256)
    assets.save_loaded_asset(cube, False)
    return cube


def sky_gradient():
    # One colour per measured band of height above the horizon, blended between band centres.
    sky = env["sky"]
    bands = [(.5 * (b["elevation"][0] + b["elevation"][1]), b["colour"]) for b in sky["bands"]]
    lines = ["float3 v=normalize(D); float e=degrees(asin(clamp(v.z,0.,1.)));",
             "float3 sky=float3(%.5f,%.5f,%.5f);" % tuple(bands[0][1])]
    for (low, _), (high, rgb) in zip(bands, bands[1:]):
        lines.append("sky=lerp(sky,float3(%.5f,%.5f,%.5f),smoothstep(%.2f,%.2f,e));" % (*rgb, low, high))
    return lines


def sky_material():
    """Clear sky from the colours measured in the level's probe, with the sun at the level's bearing."""
    sky = env["sky"]
    mat = asset(BASE, "M_ClassicSky", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("is_sky", True)
    view = node(mat, ue.MaterialExpressionCameraVectorWS, -950, -200)
    invert = node(mat, ue.MaterialExpressionMultiply, -750, -200, const_b=-1.)
    wire(view, invert, "A")
    lines = sky_gradient()
    to_sun = env["sun"]["to_sun_unreal"]
    disc = [c * env["sun"]["intensity"] for c in sky["sun_disc"]]
    lines.append("float s=saturate(dot(v,float3(%.6f,%.6f,%.6f)));" % tuple(to_sun))
    lines.append("return sky+float3(%.4f,%.4f,%.4f)*(pow(s,320.)*.17+smoothstep(.99968,.99991,s)*1.4);" % tuple(disc))
    glow = custom(mat, "Canyon Network 2017 morning sky", "\n".join(lines), ue.CustomMaterialOutputType.CMOT_FLOAT3,
                  {"D": invert}, -160, -150)
    prop(glow, "EMISSIVE_COLOR")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    return mat


def sky_card_tint(params):
    values = env["source"]["time_of_day"]
    sun_gain = values["Sun color multiplier"] * params.get("SunColorMultiplier", 1.)
    sky_gain = values["Sky color multiplier"] * params.get("SkyColorMultiplier", 1.)
    exposure = env["exposure"]["unreal_per_source_unit"]
    return [exposure * (s * sun_gain + k * sky_gain) for s, k in zip(values["Sun color"], values["Sky color"])]


def planet_instance(slot, texture, spec):
    """The donor bakes its phase into RGB and alpha. Give the body its own silhouette."""
    # Keep all 256 source pixels across the distant disc available when the pilot zooms in.
    texture.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_SKYBOX)
    texture.set_editor_property("never_stream", True)
    assets.save_loaded_asset(texture, False)
    mat = asset(BASE, "M_ClassicPlanet", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", .5)
    mat.set_editor_property("two_sided", True)
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1000, 0)
    # Circle fitted to the lit rim of the native 256 px plate in its original UVs.
    disc = custom(mat, "Planet disc coordinates", "return (UV - float2(.493, .498)) / .489;",
                  ue.CustomMaterialOutputType.CMOT_FLOAT2, {"UV": uv}, -720, 120)
    coverage = custom(mat, "Planet silhouette", "return 1.5 - length(P);",
                      ue.CustomMaterialOutputType.CMOT_FLOAT1, {"P": disc}, -330, 260)
    prop(coverage, "OPACITY_MASK")

    plate = node(mat, ue.MaterialExpressionTextureObjectParameter, -1000, -220,
                 parameter_name="Image", texture=texture, sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
    view = node(mat, ue.MaterialExpressionCameraVectorWS, -1000, -370)
    outward = node(mat, ue.MaterialExpressionMultiply, -720, -370, const_b=-1.)
    wire(view, outward, "A")
    # The dark side of the plate contains little colour. Borrow relief from its lit surface,
    # attenuate it in shadow, then use the donor alpha to restore its original daylight markings.
    sky = "\n".join(sky_gradient()) if env.get("sky") else "float3 sky = float3(.37, .52, .70);"
    tint = node(mat, ue.MaterialExpressionConstant3Vector, -720, -520,
                constant=colour(sky_card_tint(spec.get("parameters", {}))))
    surface = custom(mat, "Sunlit surface and atmospheric fill", sky + """
float4 plateSample = Texture2DSample(Plate, PlateSampler, UV);
float3 luma = float3(.2126, .7152, .0722);
float nz = sqrt(saturate(1. - dot(P, P)));
float2 reliefUV = float2(.10, .26) + UV * float2(.32, .43);
float relief = dot(Texture2DSample(Plate, PlateSampler, reliefUV).rgb, luma);
float average = dot(Texture2DSampleLevel(Plate, PlateSampler, reliefUV, 3.).rgb, luma);
float variation = clamp((relief - average) / (.065 + average) + .22 * (average - .16) / (.12 + average), -.8, .8);
float3 shadow = sky * lerp(.40, .56, (1. - nz) * (1. - nz)) * (1. + .32 * variation);
return lerp(shadow, plateSample.rgb * Tint, plateSample.a);
""", ue.CustomMaterialOutputType.CMOT_FLOAT3,
                     {"D": outward, "Plate": plate, "UV": uv, "P": disc, "Tint": tint}, -330, -170)
    prop(surface, "EMISSIVE_COLOR")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    instance = asset(BASE, "MI_" + slot, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
    edit.set_material_instance_parent(instance, mat)
    edit.set_material_instance_texture_parameter_value(instance, "Image", texture)
    edit.update_material_instance(instance)
    assets.save_loaded_asset(instance, False)
    return instance


def card_materials(defs):
    """Build the translucent clouds, lit scenery cutouts and the planet's shaded disc."""
    images = {name: image(INPUT / name) for name in sorted({spec["diffuse"] for spec in defs.values()})}
    first = next(iter(images.values()))
    masters = {}
    for lit in (False, True):
        parent = asset(BASE, "M_ClassicSkyCard" + ("Lit" if lit else ""), ue.Material, ue.MaterialFactoryNew())
        edit.delete_all_material_expressions(parent)
        parent.set_editor_property("two_sided", True)
        source = node(parent, ue.MaterialExpressionTextureSampleParameter2D, -620, -110, parameter_name="Image", texture=first,
                      sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
        tint = node(parent, ue.MaterialExpressionVectorParameter, -540, 90, parameter_name="Tint",
                    default_value=ue.LinearColor(1, 1, 1, 1))
        shade = custom(parent, "Source map and tint", "return Image*Tint;", ue.CustomMaterialOutputType.CMOT_FLOAT3,
                       {"Image": source, "Tint": tint}, -270, -140)
        cut = node(parent, ue.MaterialExpressionScalarParameter, -540, 230, parameter_name="Cutoff", default_value=.5)
        gain = node(parent, ue.MaterialExpressionScalarParameter, -540, 320, parameter_name="AlphaGain", default_value=1.)
        if lit:
            parent.set_editor_property("blend_mode", ue.BlendMode.BLEND_MASKED)
            prop(shade, "BASE_COLOR")
            prop(node(parent, ue.MaterialExpressionConstant, -260, 70, r=1.), "ROUGHNESS")
            alpha = custom(parent, "Authored cutout", "return A>=Cutoff ? 1.0 : 0.0;", ue.CustomMaterialOutputType.CMOT_FLOAT1,
                           {"A": source, "Cutoff": cut}, -270, 220)
            wire(source, alpha, "A", "A")
            prop(alpha, "OPACITY_MASK")
        else:
            parent.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
            parent.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
            prop(shade, "EMISSIVE_COLOR")
            alpha = custom(parent, "Cloud cover", "return saturate(A*Gain);", ue.CustomMaterialOutputType.CMOT_FLOAT1,
                           {"A": source, "Gain": gain}, -270, 220)
            wire(source, alpha, "A", "A")
            prop(alpha, "OPACITY")
        edit.recompile_material(parent)
        assets.save_loaded_asset(parent, False)
        masters[lit] = parent
    materials = {}
    for slot, spec in defs.items():
        if spec.get("source_texture", "").lower() == PLANET_TEXTURE:
            materials[slot] = planet_instance(slot, images[spec["diffuse"]], spec)
            continue
        lit = spec["shader"].lower() != "distanceclouds"
        mi = asset(BASE, "MI_" + slot, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi, masters[lit])
        edit.set_material_instance_texture_parameter_value(mi, "Image", images[spec["diffuse"]])
        if lit:
            edit.set_material_instance_vector_parameter_value(mi, "Tint", colour(spec["tint"]))
            edit.set_material_instance_scalar_parameter_value(mi, "Cutoff", max(.01, spec["alpha_test"]))
        else:
            # The cloud shader lights its density map with the sun and sky colours times these two multipliers.
            params = spec.get("parameters", {})
            edit.set_material_instance_vector_parameter_value(mi, "Tint", colour(sky_card_tint(params)))
            edit.set_material_instance_scalar_parameter_value(mi, "AlphaGain", params.get("AlphaSaturation", 1.) * spec["opacity"])
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi, False)
        materials[slot] = mi
    return materials


def glb_header(path):
    with path.open("rb") as f:
        magic, version, total, length, kind = struct.unpack("<4sIII4s", f.read(20))
        if magic != b"glTF" or version != 2 or total != path.stat().st_size or kind != b"JSON":
            raise ValueError(f"Incomplete glTF: {path}")
        return json.loads(f.read(length))


def meshes(path, materials):
    doc = glb_header(path)
    pipe = ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes = False
    pipe.mesh_pipeline.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE
    pipe.mesh_pipeline.import_skeletal_meshes = False
    pipe.mesh_pipeline.collision = False
    pipe.mesh_pipeline.build_nanite = False
    pipe.material_pipeline.import_materials = False
    pipe.use_source_name_for_asset = False
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipe.get_path_name())]
    if not manager.import_asset(BASE, manager.create_source_data(str(path)), args):
        raise RuntimeError(f"Unreal failed to read {path.name}")
    names = []
    for model in doc["meshes"]:
        mesh = assets.load_asset(BASE + "/" + model["name"])
        if not isinstance(mesh, ue.StaticMesh) or mesh.get_num_triangles(0) <= 0:
            raise RuntimeError("Missing imported mesh " + model["name"])
        for i, slot in enumerate(mesh.static_materials):
            mesh.set_material(i, materials[str(slot.material_slot_name)])
        assets.save_loaded_asset(mesh, False)
        names.append(model["name"])
    ue.log(f"Classic environment imported {path.name} | {len(names)} static meshes")
    return names


def part(arena, cls, name, modify=True):
    found = [c for c in arena.get_components_by_class(cls) if c.get_name() == name]
    if len(found) != 1:
        raise RuntimeError(f"The arena has no single {name}")
    if modify:
        found[0].modify()
    return found[0]


def load_arena():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    if not assets.does_asset_exist(LEVEL) or not levels.load_level(LEVEL):
        raise RuntimeError("Cannot open the 2017 Canyon level; write the level first")
    arenas = [a for a in actors.get_all_level_actors() if a.get_class().get_name() == "RangeArena"]
    if len(arenas) != 1:
        raise RuntimeError(f"Expected one arena in the level, found {len(arenas)}")
    return levels, actors, arenas[0]


def verify_lighting():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    if not levels.load_level("/Engine/Maps/Entry"):
        raise RuntimeError("Cannot release Canyon before checking its saved lighting")
    _, _, arena = load_arena()
    light = part(arena, ue.DirectionalLightComponent, "MorningSun", False)
    fill = part(arena, ue.SkyLightComponent, "CanyonSkyFill", False)
    haze = part(arena, ue.ExponentialHeightFogComponent, "MorningHaze", False)
    fog = env["fog"]
    actual_rotation = light.get_world_rotation()
    checks = [(axis, getattr(actual_rotation, axis), env["sun"]["rotator"][axis], .001)
              for axis in ("pitch", "yaw", "roll")]
    checks.append(("sun intensity", light.get_editor_property("intensity"), env["sun"]["intensity"], .0001))
    for axis, target in zip("rgb", env["sun"]["light_colour"]):
        checks.append(("sun " + axis, getattr(light.get_light_color(), axis), target, .006))
    if env.get("ambient"):
        cube = fill.get_editor_property("cubemap")
        if not cube or cube.get_path_name().split(".")[0] != BASE + "/" + Path(env["ambient"]["file"]).stem:
            raise RuntimeError(f"Reopened Canyon references the wrong ambient probe: {cube}")
        checks.extend([("sky intensity", fill.get_editor_property("intensity"), env["ambient"]["intensity"], .0001),
                       ("black lower hemisphere", fill.get_editor_property("lower_hemisphere_is_black"), False, 0.)])
    checks.append(("fog height", haze.get_world_location().z, fog["height_unreal_cm"], .1))
    for prop_name, target in (("fog_density", fog["density"]), ("fog_height_falloff", fog["height_falloff"]),
                              ("fog_max_opacity", fog["max_opacity"]), ("start_distance", fog["start_distance_cm"]),
                              ("fog_cutoff_distance", fog.get("cutoff_distance_cm", 0.))):
        checks.append((prop_name, haze.get_editor_property(prop_name), target, .00001))
    for prop_name, key in (("fog_inscattering_luminance", "inscattering"),
                           ("directional_inscattering_luminance", "directional_inscattering")):
        for axis, target in zip("rgb", fog[key]):
            checks.append((prop_name + " " + axis, getattr(haze.get_editor_property(prop_name), axis), target, .00001))
    for label, actual, expected, tolerance in checks:
        if not math.isclose(actual, expected, abs_tol=tolerance, rel_tol=1e-6):
            raise RuntimeError(f"Reopened Canyon {label} is {actual}, expected {expected}")
    ue.log(f"Reopened Canyon lighting verified | {len(checks)} values and the ambient probe")


def apply(stages, cube, sky, cards):
    levels, actors, arena = load_arena()
    arena.modify()
    done = []
    if "light" in stages:
        sun, rot = env["sun"], env["sun"]["rotator"]
        light = part(arena, ue.DirectionalLightComponent, "MorningSun")
        light.set_world_rotation(ue.Rotator(pitch=rot["pitch"], yaw=rot["yaw"], roll=rot["roll"]), False, False)
        light.set_light_color(colour(sun["light_colour"]), True)
        light.set_intensity(sun["intensity"])
        done.append(f"sun pitch {rot['pitch']:.2f} yaw {rot['yaw']:.2f}")
        if cube:
            fill = part(arena, ue.SkyLightComponent, "CanyonSkyFill")
            fill.set_editor_property("source_type", ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
            fill.set_cubemap(cube)
            fill.set_source_cubemap_angle(0.)
            fill.set_light_color(ue.LinearColor(1, 1, 1, 1))
            fill.set_intensity(env["ambient"]["intensity"])
            fill.set_editor_property("lower_hemisphere_is_black", False)
            done.append("ambient probe")
        fog = env["fog"]
        haze = part(arena, ue.ExponentialHeightFogComponent, "MorningHaze")
        where = haze.get_world_location()
        haze.set_world_location(ue.Vector(where.x, where.y, fog["height_unreal_cm"]), False, False)
        haze.set_editor_property("fog_density", fog["density"])
        haze.set_editor_property("fog_height_falloff", fog["height_falloff"])
        haze.set_editor_property("fog_max_opacity", fog["max_opacity"])
        haze.set_editor_property("start_distance", fog["start_distance_cm"])
        cutoff = fog.get("cutoff_distance_cm", 0.)
        haze.set_editor_property("fog_cutoff_distance", cutoff)
        haze.set_editor_property("fog_inscattering_luminance", colour(fog["inscattering"]))
        haze.set_editor_property("directional_inscattering_luminance", colour(fog["directional_inscattering"]))
        done.append(f"fog density {fog['density']:.5f}, cutoff {cutoff / 100.:.0f} m")
    if "cards" in stages:
        for old in actors.get_all_level_actors():
            if TAG in [str(t) for t in old.tags]:
                actors.destroy_actor(old)
        for name in cards:
            actor = actors.spawn_actor_from_class(ue.StaticMeshActor, ue.Vector(), ue.Rotator())
            actor.set_actor_label(name)
            actor.set_editor_property("tags", [TAG])
            body = actor.static_mesh_component
            body.set_static_mesh(assets.load_asset(BASE + "/" + name))
            body.set_mobility(ue.ComponentMobility.STATIC)
            body.set_editor_property("generate_overlap_events", False)
            body.set_collision_profile_name("NoCollision")
            body.set_cast_shadow(False)
        done.append(f"{len(cards)} sky cards")
    if "sky" in stages and sky:
        dome = part(arena, ue.StaticMeshComponent, "CanyonSky")
        dome.set_material(0, sky)
        # The engine sphere is a metre across. Keep every cloud sheet and horizon piece inside the dome.
        radius = max(5500., 1.25 * env["reach_metres"])
        dome.set_relative_scale3d(ue.Vector(radius * 2., radius * 2., radius * 2.))
        done.append(f"sky dome {radius:.0f} m")
    if not levels.save_current_level():
        raise RuntimeError("Cannot save the 2017 Canyon level")
    ue.log("Classic environment applied | " + " | ".join(done))


def main():
    assets.make_directory(BASE)
    mode = re.search(r"-ClassicEnvironment=([\w,]+)", ue.SystemLibrary.get_command_line())
    stages = set(mode.group(1).lower().split(",")) if mode else {"light", "sky", "cards"}
    if stages - {"light", "sky", "cards", "planet"}:
        raise ValueError(f"Unknown -ClassicEnvironment stage in {sorted(stages)}")
    if "planet" in stages and "cards" not in stages:
        slots = json.loads((INPUT / "Materials.json").read_text())["slots"]
        planet = next(((k, v) for k, v in slots.items() if v.get("source_texture", "").lower() == PLANET_TEXTURE), None)
        if planet is None:
            raise ValueError(f"The Canyon environment export is missing {PLANET_TEXTURE}")
        slot, spec = planet
        tex_path = INPUT / spec["diffuse"]
        texture = assets.load_asset(BASE + "/" + tex_path.stem) or image(tex_path)
        planet_instance(slot, texture, spec)
        ue.log(f"Classic planet material saved for {slot}")
        if stages == {"planet"}:
            return
    cube = ambient_map() if "light" in stages and env.get("ambient") else None
    sky = sky_material() if "sky" in stages and env.get("sky") else None
    cards = []
    if "cards" in stages and env["files"]:
        slots = json.loads((INPUT / "Materials.json").read_text())["slots"]
        finishes = card_materials(slots)
        for glb in sorted(env["files"]):
            cards += meshes(INPUT / glb, finishes)
    apply(stages, cube, sky, cards)
    if "light" in stages:
        verify_lighting()
    ue.log(f"Classic environment pass {sorted(stages)} complete")


if __name__ == "__main__":
    main()
