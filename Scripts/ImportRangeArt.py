"""Bake the authored glTF and WAVs to native assets with UE 5.8's Python editor plugin."""
import json
from pathlib import Path
import struct
import wave

import unreal as ue

ART = Path(__file__).resolve().parents[1] / "ArtSource"
MODEL = ART / "Chassis" / "Switchyard.glb"
DEST = "/Game/Switchyard"
MESHES = DEST + "/Chassis/Rig"
MATS = MESHES + "/Materials"
SOUNDS = DEST + "/Audio"
LASER_SOUNDS = ("LaserBurn", "LaserBurnRight", "ERMediumBurn", "ERMediumBurnRight", "PulseFire")
LARGE_PULSE_SOUNDS = ("ISLargePulseFire", "ClanLargePulseFire")
AC5_SOUNDS = ("AC5Fire", "AC5Armor", "AC5Terrain")
ORDNANCE_SOUNDS = (*AC5_SOUNDS, "MGTick", "RackLaunch", "LRMArmor", "LRMTerrain", "GaussCharge",
                   "GaussHold", "GaussFire", "GaussFizzle", "GaussArmor", "GaussTerrain", "PPCFire", "PPCArmor", "PPCTerrain",
                   "ISPulseFire")
TARGET_SOUNDS = {"TargetAcquired": {"loop": False}, "NewTargetAcquired": {"loop": False},
                 "MissileAcquiring": {"loop": True}, "MissileAcquired": {"loop": False}, "MissileLost": {"loop": False}}
DRIVE_LOOPS = ("ReactorIdle", "DriveLoad")
tools = ue.AssetToolsHelpers.get_asset_tools()
edit = ue.MaterialEditingLibrary
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)


def read_glb():
    with MODEL.open("rb") as f:
        magic, version, _, size, kind = struct.unpack("<4sIII4s", f.read(20))
        if (magic, version, kind) != (b"glTF", 2, b"JSON"):
            raise ValueError(f"Expected glTF 2 binary at {MODEL}")
        return json.loads(f.read(size))


def asset(folder, name, cls, factory):
    path = f"{folder}/{name}"
    obj = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, folder, cls, factory)
    if not isinstance(obj, cls):
        raise RuntimeError(f"Expected {cls.__name__} at {path}")
    return obj


def save(obj):
    if not assets.save_loaded_asset(obj, False):
        raise RuntimeError(f"Could not save {obj.get_path_name()}. See LogSavePackage for the file error.")


def make_finish():
    mat = asset(MATS, "M_TimberWolfFinish", ue.Material, ue.MaterialFactoryNew())

    def node(cls, x, y):
        matches = (n for n in edit.get_material_expressions(mat) if isinstance(n, cls)
                   and tuple(edit.get_material_expression_node_position(n)) == (x, y))
        return next(matches, None) or edit.create_material_expression(mat, cls, x, y)

    def scalar(name, value, x, y, primitive_index=None):
        param = node(ue.MaterialExpressionScalarParameter, x, y)
        param.set_editor_property("parameter_name", name)
        param.set_editor_property("default_value", value)
        if primitive_index is not None:
            param.set_editor_property("use_custom_primitive_data", True)
            param.set_editor_property("primitive_data_index", primitive_index)
        return param

    def color(name, rgba, x, y):
        param = node(ue.MaterialExpressionVectorParameter, x, y)
        param.set_editor_property("parameter_name", name)
        param.set_editor_property("default_value", ue.LinearColor(*rgba))
        return param

    def wire(src, dest, port):
        if not edit.connect_material_expressions(src, "", dest, port):
            raise RuntimeError(f"Unable to connect {dest.get_name()} input {port}")

    def multiply(a, b, x, y):
        product = node(ue.MaterialExpressionMultiply, x, y)
        wire(a, product, "A")
        wire(b, product, "B")
        return product

    def mix(a, b, alpha, x, y):
        lerp = node(ue.MaterialExpressionLinearInterpolate, x, y)
        for value, port in ((a, "A"), (b, "B"), (alpha, "Alpha")):
            wire(value, lerp, port)
        return lerp

    base = color("Color", (0.3, 0.3, 0.3, 1), -1050, 0)
    pilot_color = color("PilotPaint", (.355, .367, .378, 1), -1050, 200)
    paint = scalar("PaintSlot", 0, -1050, 390)
    pilot = scalar("Pilot", 0, -1050, 565, 16)
    coat = mix(base, pilot_color, multiply(paint, pilot, -790, 415), -555, 0)
    # UV0 measures metres on the bind pose so scan detail follows the moving plates.
    def scan(tag, sampler, y):
        texture = assets.load_asset(DEST + "/Range/Textures/T_Metal_" + tag)
        if texture is None:
            raise RuntimeError("Bake the quarry finish maps with ImportRangeLook.py first")
        sample = node(ue.MaterialExpressionTextureSample, -785, y)
        sample.set_editor_property("texture", texture)
        sample.set_editor_property("sampler_type", sampler)
        return sample

    def detail(label, code, output, values, x, y):
        expr = node(ue.MaterialExpressionCustom, x, y)
        expr.set_editor_property("description", label)
        expr.set_editor_property("code", code)
        expr.set_editor_property("output_type", output)
        pins = []
        for key in values:
            pin = ue.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        expr.set_editor_property("inputs", pins)
        for key, value in values.items():
            wire(value, expr, key)
        return expr

    patina = scan("Color", ue.MaterialSamplerType.SAMPLERTYPE_COLOR, -720)
    packed = scan("ARM", ue.MaterialSamplerType.SAMPLERTYPE_MASKS, -1000)
    micro = scan("Normal", ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, -1320)
    amount = scalar("SurfaceWear", .65, -1050, -450)
    coat = detail("Pigment, worn edges in the paint, exposed primer",
        """float bare=1.-smoothstep(.085,.18,Patina.g);
float3 chip=float3(.13,.128,.115);
float3 pigment=Coat*(.80+.65*Patina.g);
return lerp(Coat,lerp(pigment,chip,bare*.78),Amount);""",
        ue.CustomMaterialOutputType.CMOT_FLOAT3, {"Coat":coat,"Patina":patina,"Amount":amount}, -435, -230)
    roughness = detail("Broken gloss",
        "return clamp(Rough+(PackedMap.g-.42)*1.35*Amount,.08,.98);",
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        {"Rough":scalar("Roughness", .4, -160, 425),"PackedMap":packed,"Amount":amount}, -180, -810)
    normal = detail("Fine pitting",
        "return normalize(float3(N.xy*Amount*.46,N.z));",
        ue.CustomMaterialOutputType.CMOT_FLOAT3, {"N":micro,"Amount":amount}, -180, -1170)

    region_uv = node(ue.MaterialExpressionTextureCoordinate, -1730, 600)
    region_uv.set_editor_property("coordinate_index", 1)
    def region_value(label, first, row):
        values = {"RegionUV": region_uv}
        for i in range(8):
            values[f"V{i}"] = scalar(f"{label}{i}", 0, -2000, row+i*150, first+i)
        return detail(label,
            "float v[8]={V0,V1,V2,V3,V4,V5,V6,V7}; return v[clamp((int)round(RegionUV.x*7),0,7)];",
            ue.CustomMaterialOutputType.CMOT_FLOAT1, values, -1310, row)

    # The optical anchor sits inside the external head. The cockpit view supplies its own glazing.
    # Keep the outer shell visible to exterior cameras and keep its actual triangles available for hits.
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_MASKED)
    cabin_mask = detail("External head glazing seen from inside",
        "return (Inside > 0.5 && round(RegionUV.x*7)==1 && Depth < 300.0) ? 0.0 : 1.0;",
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        {"Inside": scalar("CockpitView", 0, -2000, 3500, 17), "RegionUV": region_uv,
         "Depth": node(ue.MaterialExpressionPixelDepth, -2000, 3650)}, -1310, 3500)

    wear = region_value("ArmorWear", 0, 800)
    brightness = node(ue.MaterialExpressionOneMinus, -800, 740)
    wire(wear, brightness, "")
    offline = region_value("Offline", 8, 2050)
    steel = color("OfflineColor", (0.028, 0.033, 0.036, 1), -350, 205)
    surface = mix(multiply(coat, brightness, -320, 0), steel, offline, -80, 0)
    on = node(ue.MaterialExpressionOneMinus, -520, 910)
    wire(offline, on, "")
    emission = multiply(base, multiply(scalar("Emission", 0, -790, 1150), on, -300, 940), -60, 690)
    for expression, prop in (
        (surface, ue.MaterialProperty.MP_BASE_COLOR),
        (cabin_mask, ue.MaterialProperty.MP_OPACITY_MASK),
        (scalar("Metallic", 0.45, -160, 245), ue.MaterialProperty.MP_METALLIC),
        (roughness, ue.MaterialProperty.MP_ROUGHNESS),
        (normal, ue.MaterialProperty.MP_NORMAL),
        (emission, ue.MaterialProperty.MP_EMISSIVE_COLOR),
    ):
        if not edit.connect_material_property(expression, "", prop):
            raise RuntimeError(f"Unable to connect material property {prop}")
    edit.recompile_material(mat)
    save(mat)
    return mat


def finishes(doc):
    parent = make_finish()
    if not parent.get_editor_property("used_with_skeletal_mesh"):
        edit.set_material_usage(parent, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH)
        edit.recompile_material(parent)
        save(parent)
    result = {}
    for source in doc["materials"]:
        name = source["name"]
        pbr = source["pbrMetallicRoughness"]
        mi = asset(MATS, "MI_" + name, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi, parent)
        rgba = pbr.get("baseColorFactor", [1,1,1,1])
        edit.set_material_instance_vector_parameter_value(mi, "Color", ue.LinearColor(*rgba))
        if name == "Armor":
            # Allied armor uses a lighter value of the same authored paint, including on reimport.
            allied = [min(1., channel * 1.20) for channel in rgba[:3]]
            edit.set_material_instance_vector_parameter_value(mi, "PilotPaint", ue.LinearColor(*allied, rgba[3]))
        for param, val in (("Metallic", pbr.get("metallicFactor",1)), ("Roughness", pbr.get("roughnessFactor",1)),
                           ("SurfaceWear", {"Signal":0., "Glass":.06, "Seal":.19, "Ceramic":.20,"Armor":.22}.get(name,.58)),
                           ("PaintSlot", float(name == "Armor")), ("Emission", 0.85 if name == "Signal" else 0)):
            edit.set_material_instance_scalar_parameter_value(mi, param, val)
        edit.update_material_instance(mi)
        save(mi)
        result[name] = mi
    return result


def import_meshes(doc, materials):
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = False
    pipeline.mesh_pipeline.import_static_meshes = False
    pipeline.mesh_pipeline.import_skeletal_meshes = True
    pipeline.mesh_pipeline.create_physics_asset = False
    skeleton_path = MESHES + "/SK_TimberWolf_Skeleton"
    if assets.does_asset_exist(skeleton_path):
        pipeline.common_skeletal_meshes_and_animations_properties.skeleton = assets.load_asset(skeleton_path)
        pipeline.mesh_pipeline.update_skeleton_reference_pose = True
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = False
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    params = ue.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    manager.import_asset(MESHES, manager.create_source_data(str(MODEL)), params)

    meshes = [assets.load_asset(path) for path in assets.list_assets(MESHES, recursive=False)]
    meshes = [mesh for mesh in meshes if isinstance(mesh, ue.SkeletalMesh)]
    if len(meshes) != 1 or len(doc["skins"]) != 1 or len(doc["meshes"]) != 1:
        raise RuntimeError(f"Expected one articulated Timber Wolf, got {meshes}")
    mesh = meshes[0]
    if mesh.get_name() != "SK_TimberWolf":
        if not assets.rename_loaded_asset(mesh, MESHES + "/SK_TimberWolf"):
            raise RuntimeError("Could not name the skeletal mesh")
    skeleton = mesh.get_editor_property("skeleton")
    if skeleton is None:
        raise RuntimeError("Missing Timber Wolf skeleton")
    # Unreal's Python array iterator yields struct copies. Write each edited copy
    # into a new list before assigning the entire native array.
    slots = list(mesh.get_editor_property("materials"))
    for slot in slots:
        slot.set_editor_property("material_interface", materials[str(slot.material_slot_name)])
    if {str(slot.material_slot_name) for slot in slots} != set(materials):
        raise RuntimeError("The imported mesh lost material slots")
    mesh.set_editor_property("materials", slots)
    for actual in mesh.get_editor_property("materials"):
        if actual.material_interface != materials[str(actual.material_slot_name)]:
            raise RuntimeError(f"Unassigned Timber Wolf finish on {actual.material_slot_name}")
    # Posed shots read LOD0 position, UV, rigid-weight and index streams in the packaged game.
    ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem).set_allow_cpu_access(mesh, True)
    save(mesh)
    save(skeleton)
    ue.log(f"Timber Wolf rig: {mesh.get_path_name()}, {len(slots)} finishes, {skeleton.get_path_name()}")


def import_doll(doc):
    node = next(n for n in doc["nodes"] if n.get("mesh") == 0)
    shapes = json.loads(node["extras"]["CockpitDoll"])
    factory = ue.DataAssetFactory()
    factory.set_editor_property("data_asset_class", ue.TimberWolfDoll)
    doll = asset(MESHES, "DA_TimberWolfDoll", ue.TimberWolfDoll, factory)
    parts = []
    for shape in shapes:
        part = ue.TimberWolfDollPart()
        part.set_editor_property("bone", shape["bone"])
        part.set_editor_property("region", shape["region"])
        part.set_editor_property("glass", shape["glass"])
        part.set_editor_property("points", [ue.Vector(*p) for p in shape["points"]])
        part.set_editor_property("indices", shape["indices"])
        parts.append(part)
    if {s["region"] for s in shapes} != set(range(8)) or not all(
            len(s["indices"]) % 3 == 0 and 0 <= min(s["indices"]) <= max(s["indices"]) < len(s["points"])
            for s in shapes):
        raise ValueError("Invalid cockpit doll geometry")
    doll.set_editor_property("parts", parts)
    save(doll)


def import_sounds(names, replace=False, source_dir=ART/"Audio", destination=SOUNDS, classic_voices=None):
    batch = []
    for name in names:
        if not replace and assets.does_asset_exist(destination + "/" + name):
            continue
        task = ue.AssetImportTask()
        task.filename = str(source_dir / (name + ".wav"))
        task.destination_path = destination
        task.automated = True
        task.replace_existing = True
        task.save = True
        batch.append(task)
    tools.import_asset_tasks(batch)
    for task in batch:
        name = Path(task.filename).stem
        sound = assets.load_asset(destination + "/" + name)
        with wave.open(task.filename, "rb") as source:
            duration = source.getnframes() / source.getframerate()
            if (not isinstance(sound, ue.SoundWave) or sound.get_editor_property("num_channels") != source.getnchannels()
                    or abs(sound.duration - duration) > .002):
                raise RuntimeError(f"SoundWave does not match {task.filename}")
        if classic_voices is not None:
            if source.getframerate() != 48000:
                raise RuntimeError(f"{name} must be 48 kHz")
            sound.set_editor_property("looping", classic_voices[name]["loop"])
            sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
            sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        elif name in LASER_SOUNDS or name in LARGE_PULSE_SOUNDS or name in ORDNANCE_SOUNDS:
            if source.getnchannels() != 1 or source.getframerate() != 48000:
                raise RuntimeError(f"{name} must be spatial mono 48 kHz")
            sound.set_editor_property("looping", name == "GaussHold")
            # Short mechanical transients and seamless loops must be ready on the emission tick.
            sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
            sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        elif name in DRIVE_LOOPS:
            sound.set_editor_property("looping", True)
            sound.set_editor_property("virtualization_mode", ue.VirtualizationMode.RESTART)
            # Preserve the waveform across each loop boundary in the cooked game.
            sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        save(sound)
        ue.log(f"{sound.get_name()} imported, {sound.duration:.3f} s")


def import_presentation_audio():
    authored = ("PPCFire", "PPCArmor", "PPCTerrain", "ISPulseFire", "GaussFire", "GaussArmor", "GaussTerrain")
    contacts = [stem + phase for stem in ("ISPPC", "ISGauss", "ClanGauss") for phase in ("Fire", "Armor", "Terrain")]
    surfaces = [f"Step{surface}{view}{take}" for surface in ("Sand", "Rock")
                for view in ("", "Outside") for take in range(1, 5)]
    import_sounds(authored, replace=True, classic_voices={name: {"loop": False} for name in authored})
    for folder, names in (("ClassicWeapons2017", contacts + ["ISMediumPulseFire"]), ("PresentationAudio2017", surfaces)):
        source = ART.parent / "Saved" / folder
        bank = json.loads((source / "Voices.json").read_text())
        selected = {name: bank[name] for name in names}
        if any(voice["loop"] for voice in selected.values()):
            raise ValueError(f"Expected one-shot presentation voices in {folder}")
        import_sounds(names, replace=True, source_dir=source / "Waves",
                      destination="/Game/LocalPlaytests/ClassicAudio2017", classic_voices=selected)
    ue.log("Weapon and surface audio import passed: 7 authored and 26 local sound waves.")


def import_classic_actions():
    destination = "/Game/LocalPlaytests/ClassicAudio2017"
    names = set()
    for folder in ("ClassicMech2017", "ClassicWeapons2017"):
        source = ART.parent / "Saved" / folder
        voices = json.loads((source / "Voices.json").read_text())
        if not voices or names.intersection(voices):
            raise ValueError(f"Missing or duplicate action voices in {folder}")
        for name in voices:
            with wave.open(str(source / "Waves" / (name + ".wav")), "rb") as clip:
                if (clip.getnchannels(), clip.getframerate(), clip.getsampwidth()) != (1, 48000, 2):
                    raise ValueError(f"{name} must be spatial mono 48 kHz PCM16")
        import_sounds(voices, replace=True, source_dir=source / "Waves", destination=destination, classic_voices=voices)
        names.update(voices)
    ue.log(f"Classic action audio import passed: {len(names)} waves.")


def import_classic_machinery():
    source = ART.parent / "Saved/ClassicAudio2017"
    dest = "/Game/LocalPlaytests/ClassicAudio2017"
    voices = json.loads((source / "Voices.json").read_text())
    import_sounds(voices, replace=True, source_dir=source / "Waves", destination=dest, classic_voices=voices)
    scene = json.loads((source / "Canyon.json").read_text())
    if scene is None:
        ue.log(f"Classic machinery audio import passed: {len(voices)} waves.")
        return

    def wave_asset(name):
        sound = assets.load_asset(dest + "/" + name)
        if not isinstance(sound, ue.SoundWave):
            raise RuntimeError(f"Missing native ambience clip {name}")
        return sound

    factory = ue.DataAssetFactory()
    factory.set_editor_property("data_asset_class", ue.RangeCanyonAudio)
    canyon = asset(dest, "DA_CanyonAudio", ue.RangeCanyonAudio, factory)
    beds = []
    for entry in scene["beds"]:
        area = ue.RangeAmbientArea()
        area.set_editor_property("sound", wave_asset(entry["sound"]))
        area.set_editor_property("polygon", [ue.Vector(*v) for v in entry["polygon"]])
        area.set_editor_property("gain", entry["gain"])
        area.set_editor_property("outer_radius", entry["radius"])
        beds.append(area)
    canyon.set_editor_property("beds", beds)
    canyon.set_editor_property("gust_sites", [ue.Vector(*v) for v in scene["sites"]])
    canyon.set_editor_property("gust_sounds", [wave_asset(name) for name in scene["gusts"]])
    canyon.set_editor_property("water_triangles", [ue.Vector(*v) for v in scene["water"]])
    save(canyon)
    ue.log(f"Classic machinery and Canyon audio import passed: {len(voices)} waves, {len(beds)} beds, "
           f"{len(scene['sites'])} whirlwind sites, {len(scene['water'])//3} water triangles.")


flags = ue.SystemLibrary.get_command_line().split()
if "-OrdnanceAudioOnly" in flags:
    import_sounds(AC5_SOUNDS if "-AC5Only" in flags else ORDNANCE_SOUNDS, replace=True)
    ue.log("Switchyard ordnance audio import passed.")
elif "-DriveAudioOnly" in flags:
    import_sounds(DRIVE_LOOPS, replace=True)
    ue.log("Switchyard drive audio import passed.")
elif "-PresentationAudioOnly" in flags:
    import_presentation_audio()
elif "-ClassicFootfallsOnly" in flags:
    import_sounds(("FootfallLeft", "FootfallRight"), replace=True)
    source = ART.parent / "Saved/ClassicAudio2017"
    voices = json.loads((source / "Voices.json").read_text())
    steps = {name: voices[name] for name in (
        f"Step{surface}{view}{take}" for surface in ("Ground", "Water")
        for view in ("", "Outside") for take in range(1, 5))}
    import_sounds(steps, replace=True, source_dir=source / "Waves",
                  destination="/Game/LocalPlaytests/ClassicAudio2017", classic_voices=steps)
    ue.log("Footfall import passed: 16 surface and camera variations plus 2 authored footfalls.")
elif "-ClassicActionAudioOnly" in flags:
    import_classic_actions()
elif "-TargetAudioOnly" in flags or "-ClassicTargetAudioOnly" in flags:
    classic = "-ClassicTargetAudioOnly" in flags
    import_sounds(TARGET_SOUNDS, replace=True, classic_voices=TARGET_SOUNDS,
                  source_dir=ART.parent / "Saved/ClassicTargeting2017/Waves" if classic else ART / "Audio",
                  destination="/Game/LocalPlaytests/ClassicTargeting2017" if classic else SOUNDS)
    ue.log("Targeting audio import passed.")
elif "-ClassicDriveAudioOnly" in flags:
    import_classic_machinery()
elif "-ClassicLaserMixOnly" in flags:
    import_sounds(LASER_SOUNDS, replace=True, source_dir=ART.parent / "Saved/LaserMix2017/Waves",
                  destination="/Game/LocalPlaytests/ClassicLaserMix")
    ue.log("Classic laser comparison import passed.")
elif "-LaserAudioOnly" in flags:
    import_sounds((*LASER_SOUNDS, *LARGE_PULSE_SOUNDS), replace=True)
    ue.log("Switchyard laser audio import passed.")
else:
    doc = read_glb()
    import_meshes(doc, finishes(doc))
    import_doll(doc)
    import_sounds(TARGET_SOUNDS, classic_voices=TARGET_SOUNDS)
    import_sounds((*LASER_SOUNDS, *LARGE_PULSE_SOUNDS, *DRIVE_LOOPS, *ORDNANCE_SOUNDS, "PulseArmorHit", "FootfallLeft", "FootfallRight"))
    ue.log("Switchyard armament art import passed.")
