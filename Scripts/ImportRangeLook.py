"""Bake the quarry's scanned surfaces, Redwater rocks and photographed sky to native UE assets."""

from pathlib import Path
import json
import struct
import shutil

import unreal as ue

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "ArtSource" / "Range"
DEST = "/Game/Switchyard/Range"
TEXTURES = DEST + "/Textures"
MATERIALS = DEST + "/Materials"
MESHES = DEST + "/Meshes"
edit = ue.MaterialEditingLibrary
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
tools = ue.AssetToolsHelpers.get_asset_tools()


def asset(folder, name, cls, factory):
    path = folder + "/" + name
    obj = (
        assets.load_asset(path)
        if assets.does_asset_exist(path)
        else tools.create_asset(name, folder, cls, factory)
    )
    if not isinstance(obj, cls):
        raise RuntimeError(f"Expected {cls.__name__} at {path}")
    return obj


def textures():
    sources = {
        "Concrete": "concrete_floor_worn_02",
        "Metal": "rusty_metal_02",
        "Scree": "cliff_side",
        "Gravel": "gravel_ground_01",
        "Cliff": "namaqualand_cliff_02",
        "Talus": "namaqualand_boulders_01",
        "Wash": "dry_river_pebbles",
        "Mesa": "red_laterite_soil_stones",
        "Silt": "mud_cracked_dry_riverbed_002",
        "Aerial": "aerial_rocks_02",
    }
    paths = {}
    for label, key in sources.items():
        scanned_mesh = label in ("Cliff", "Talus")
        for tag, name, suffix in (
            ("Color", "Diffuse", "diff"),
            ("Normal", "nor_dx", "nor_gl"),
            ("ARM", "arm", "arm"),
        ):
            tail = f"textures/{key}_{suffix}_2k.jpg" if scanned_mesh else name + ".jpg"
            paths[f"T_{label}_{tag}"] = SOURCE / "Scans" / key / tail
    paths["T_QuarrySky"] = SOURCE / "Scans" / "kloofendal_48d_partly_cloudy" / "sky.hdr"
    scratch = ROOT / "Saved" / "RangeTextureImport"
    scratch.mkdir(parents=True, exist_ok=True)
    batch = []
    for name, path in paths.items():
        alias = scratch / (name + path.suffix)
        if (
            not alias.exists()
            or alias.stat().st_size != path.stat().st_size
            or alias.stat().st_mtime < path.stat().st_mtime
        ):
            shutil.copy2(path, alias)
        task = ue.AssetImportTask()
        task.filename = str(alias)
        task.destination_path = TEXTURES
        task.automated = True
        task.replace_existing = True
        task.save = True
        batch.append(task)
    tools.import_asset_tasks(batch)
    result = {}
    for name in paths:
        obj = assets.load_asset(TEXTURES + "/" + name)
        if name == "T_QuarrySky":
            if not isinstance(obj, ue.TextureCube):
                raise ValueError(f"HDR did not produce a cubemap: {obj}")
            obj.set_editor_property("max_texture_size", 1024)
        else:
            if not isinstance(obj, ue.Texture2D):
                raise ValueError(f"Missing texture {name}")
            normal = name.endswith("_Normal")
            masks = name.endswith("_ARM")
            compression = (
                ue.TextureCompressionSettings.TC_NORMALMAP
                if normal
                else ue.TextureCompressionSettings.TC_MASKS
                if masks
                else ue.TextureCompressionSettings.TC_DEFAULT
            )
            obj.set_editor_property("compression_settings", compression)
            obj.set_editor_property("srgb", not (normal or masks))
            if normal:
                obj.set_editor_property("flip_green_channel", name.startswith(("T_Cliff", "T_Talus")))
        assets.save_loaded_asset(obj, False)
        result[name] = obj
    return result


def graph(name):
    mat = asset(MATERIALS, name, ue.Material, ue.MaterialFactoryNew())
    return mat


def node(mat, cls, x, y, **params):
    matches = (
        n
        for n in edit.get_material_expressions(mat)
        if isinstance(n, cls) and tuple(edit.get_material_expression_node_position(n)) == (x, y)
    )
    obj = next(matches, None) or edit.create_material_expression(mat, cls, x, y)
    for key, value in params.items():
        obj.set_editor_property(key, value)
    return obj


def wire(a, b, port, output=""):
    if not edit.connect_material_expressions(a, output, b, port):
        raise RuntimeError(f"Unable to connect {a.get_name()} to {b.get_name()} {port}")


def prop(src, name, channel=""):
    if not edit.connect_material_property(src, channel, getattr(ue.MaterialProperty, "MP_" + name)):
        raise RuntimeError(f"Unable to wire {name}")


def scalar(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def custom(mat, desc, code, output, inputs, x, y):
    expr = node(mat, ue.MaterialExpressionCustom, x, y, description=desc, code=code, output_type=output)
    pins = []
    for name in inputs:
        pin = ue.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    expr.set_editor_property("inputs", pins)
    for name, src in inputs.items():
        wire(src, expr, name)
    return expr


def instance_use(mat):
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)


def surfaces(tex):
    mat = graph("M_YardSurface")
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1240, -520)
    world = node(mat, ue.MaterialExpressionWorldPosition, -1240, -360)
    # The lane's existing collision cubes stretch by up to 400x; project the scans in metres on those faces.
    coords = custom(
        mat,
        "Metres on structural faces or authored mesh UVs",
        """float3 n=abs(cross(ddx(P),ddy(P)));
float2 planar=n.z>=max(n.x,n.y) ? P.xy : (n.x>=n.y ? P.yz : P.xz);
return lerp(U,planar*.01,WorldUV)*Tile;""",
        ue.CustomMaterialOutputType.CMOT_FLOAT2,
        {
            "P": world,
            "U": uv,
            "WorldUV": scalar(mat, "WorldUV", 0, -1240, -200),
            "Tile": scalar(mat, "Tile", 1, -1240, -40),
        },
        -960,
        -430,
    )
    samples = {}
    for i, (param, tag, kind) in enumerate(
        [("Albedo", "Color", "COLOR"), ("Normals", "Normal", "NORMAL"), ("Packed", "ARM", "MASKS")]
    ):
        expr = node(
            mat,
            ue.MaterialExpressionTextureSampleParameter2D,
            -660,
            -620 + 270 * i,
            parameter_name=param,
            texture=tex["T_Concrete_" + tag],
            sampler_type=getattr(ue.MaterialSamplerType, "SAMPLERTYPE_" + kind),
        )
        wire(coords, expr, "")
        samples[param] = expr
    tint = node(
        mat,
        ue.MaterialExpressionVectorParameter,
        -650,
        260,
        parameter_name="Tint",
        default_value=ue.LinearColor(1, 1, 1, 1),
    )
    coat = scalar(mat, "ColoredCoat", 0, -650, 420)
    color = custom(
        mat,
        "Photographic color or pigmented steel",
        "float value=dot(Base,float3(.30,.55,.15)); return TintRGB*lerp(lerp(Base,value.xxx,Neutral),(.57+1.64*value).xxx,Coat);",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {
            "TintRGB": tint,
            "Base": samples["Albedo"],
            "Coat": coat,
            "Neutral": scalar(mat, "Neutral", 0, -870, 720),
        },
        -250,
        -540,
    )
    deck = custom(
        mat,
        "Slab joints and batch variation",
        """float2 grid=P.xy/float2(780.,485.);
grid.x+=.5*fmod(abs(floor(grid.y)),2.);
float2 edges=min(frac(grid),1.-frac(grid))*float2(780.,485.);
float dist=min(edges.x,edges.y);
float aa=clamp(fwidth(dist),.25,12.);
float joint=1.-smoothstep(.9-aa,2.3+aa,dist);
float variation=frac(sin(dot(floor(grid),float2(13.141,77.97)))*4178.);
return Base*(1.+Enable*(.09*(variation-.5)-.64*joint));""",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {"Base": color, "P": world, "Enable": scalar(mat, "Slabs", 0, -410, -840)},
        20,
        -545,
    )
    prop(deck, "BASE_COLOR")
    # Use the correct handedness for all downloaded scans and soften facade normal detail at large scales.
    normal = custom(
        mat,
        "Relief",
        "return normalize(float3(N.xy*Strength,N.z));",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {"N": samples["Normals"], "Strength": scalar(mat, "Relief", 0.9, -650, 560)},
        -230,
        -340,
    )
    prop(normal, "NORMAL")
    rough = custom(
        mat,
        "Surface roughness",
        "return clamp(R.g*Scale,.08,.99);",
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        {"R": samples["Packed"], "Scale": scalar(mat, "RoughScale", 1, -650, 690)},
        -230,
        -170,
    )
    prop(rough, "ROUGHNESS")
    prop(samples["Packed"], "AMBIENT_OCCLUSION", "R")
    prop(scalar(mat, "Metallic", 0, -220, 30), "METALLIC")
    em = node(mat, ue.MaterialExpressionMultiply, -210, 185)
    wire(tint, em, "A")
    wire(scalar(mat, "Emission", 0, -650, 840), em, "B")
    prop(em, "EMISSIVE_COLOR")
    instance_use(mat)
    # RGB tint values are linear. Rock meshes carry the scan's original UVs.
    styles = {
        "YardCliff": ("Cliff", (0.75, 0.70, 0.67), 0, 0, 1, 0, 0.84, 1.0, 0),
        "YardBoulders": ("Talus", (0.74, 0.72, 0.69), 0, 0, 1, 0, 0.84, 1.0, 0),
        "YardScree": ("Scree", (1.17, 1.10, 0.96), 0, 0, 0.19, 0, 0.82, 1, 0),
        "Deck": ("Concrete", (0.27, 0.335, 0.39), 0, 1, 0.16, 0, 0.80, 0.98, 0),
        "Concrete": ("Concrete", (0.53, 0.57, 0.58), 0, 1, 0.28, 0, 0.72, 0.97, 0),
        "YardConcrete": ("Concrete", (0.88, 0.86, 0.77), 0, 0, 0.25, 0, 0.7, 1, 0),
        "YardSteel": ("Metal", (0.082, 0.12, 0.135), 1, 0, 0.42, 0.54, 0.52, 0.87, 0),
        "YardOchre": ("Metal", (0.81, 0.235, 0.047), 1, 0, 0.48, 0.36, 0.45, 0.80, 0),
        "YardAlloy": ("Metal", (0.32, 0.39, 0.39), 1, 0, 0.44, 0.70, 0.42, 0.83, 0),
        "YardRubber": ("Metal", (0.032, 0.040, 0.042), 1, 0, 0.53, 0.04, 0.36, 1, 0),
        "YardLamp": ("Metal", (0.96, 0.56, 0.20), 1, 0, 0.38, 0.1, 0.10, 0.67, 2.8),
        "HazardPaint": ("Metal", (0.92, 0.34, 0.055), 1, 1, 0.45, 0.13, 0.31, 0.82, 0),
    }
    result = {}
    for name, (family, tint, coat, world_uv, tile, metal, relief, roughness, emission) in styles.items():
        mi = asset(
            MATERIALS, "MI_" + name, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew()
        )
        edit.set_material_instance_parent(mi, mat)
        for param, tag in (("Albedo", "Color"), ("Normals", "Normal"), ("Packed", "ARM")):
            edit.set_material_instance_texture_parameter_value(mi, param, tex["T_" + family + "_" + tag])
        edit.set_material_instance_vector_parameter_value(mi, "Tint", ue.LinearColor(*tint, 1))
        for param, value in (
            ("Slabs", float(name == "Deck")),
            ("Neutral", 0.90 if name == "YardScree" else 0.0),
            ("ColoredCoat", coat),
            ("WorldUV", world_uv),
            ("Tile", tile),
            ("Metallic", metal),
            ("Relief", relief),
            ("RoughScale", roughness),
            ("Emission", emission),
        ):
            edit.set_material_instance_scalar_parameter_value(mi, param, value)
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi, False)
        result[name] = mi
    return result


def rock_source():
    """Build an import file for the three Redwater rocks from the complete art kit."""
    source = SOURCE / "RangeKit.glb"
    with source.open("rb") as stream:
        magic, version, total, size, chunk = struct.unpack("<4sIII4s", stream.read(20))
        if (magic, version, total, chunk) != (b"glTF", 2, source.stat().st_size, b"JSON"):
            raise ValueError(f"Expected a complete glTF 2 file at {source}")
        doc = json.loads(stream.read(size))
        binary_chunk = stream.read()

    names = {"SM_QuarryFace", "SM_TalusA", "SM_TalusB"}
    selected = [i for i, mesh in enumerate(doc["meshes"]) if mesh["name"] in names]
    doc["meshes"] = [doc["meshes"][i] for i in selected]
    if {mesh["name"] for mesh in doc["meshes"]} != names:
        raise ValueError(f"Missing a Redwater rock in {source}")
    indices = {old: new for new, old in enumerate(selected)}
    for node in doc["nodes"]:
        mesh = node.pop("mesh", None)
        if mesh in indices:
            node["mesh"] = indices[mesh]

    header = json.dumps(doc, separators=(",", ":")).encode()
    header += b" " * (-len(header) % 4)
    size = 20 + len(header) + len(binary_chunk)
    target = ROOT / "Saved" / "RangeTextureImport" / "RangeRocks.glb"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(struct.pack("<4sIII4s", b"glTF", 2, size, len(header), b"JSON") + header + binary_chunk)
    return target, doc


def meshes(materials):
    pipe = ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes = False
    pipe.mesh_pipeline.collision = False
    pipe.mesh_pipeline.build_nanite = False
    pipe.material_pipeline.import_materials = False
    pipe.use_source_name_for_asset = False
    mgr = ue.InterchangeManager.get_interchange_manager_scripted()
    params = ue.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [ue.SoftObjectPath(pipe.get_path_name())]
    source, doc = rock_source()
    mgr.import_asset(MESHES, mgr.create_source_data(str(source)), params)
    for exported in doc["meshes"]:
        name = exported["name"]
        mesh = assets.load_asset(MESHES + "/" + name)
        triangles = sum(doc["accessors"][p["indices"]]["count"] // 3 for p in exported["primitives"])
        if not isinstance(mesh, ue.StaticMesh) or mesh.get_num_triangles(0) < triangles * 0.98:
            raise RuntimeError(f"{name} lost its authored geometry on the desktop renderer")
        for i, slot in enumerate(mesh.static_materials):
            mesh.set_material(i, materials[str(slot.material_slot_name)])
        assets.save_loaded_asset(mesh, False)
        ue.log(f"Yard mesh {name}: {mesh.get_num_triangles(0)} triangles; bounds {mesh.get_bounds()}")


if __name__ == "__main__":
    tex = textures()
    meshes(surfaces(tex))
    ue.log(f"Imported three Redwater rocks, {len(tex) - 1} surface maps and a radiance cubemap.")
