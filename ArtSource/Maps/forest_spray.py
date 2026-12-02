"""The October Forest Colony waterfall spray emitters and their original particle textures."""

import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np

from archive import index, xml
from scene import Library, retail_dressing, vector

PREFIX = "environment_ambient."
EFFECTS = ("waterfall.splashes_forest_colony", "waterfall.waterfall_splash_forest_colony",
           "waterfall.waterfall_mistline_forest_colony")


def _number(params, name, default):
    return float(params.get(name, "").split(",", 1)[0] or default)


def _vector(text, default):
    parts = (text.strip("()").split(",") + [""] * 3)[:3]
    return [float(value or default) for value in parts]


def prepare(mission, origin, library):
    shared = library.files["materials/water/water_splash.mtl"][0]
    definitions = xml(shared, index(shared), "libs/particles/environment_ambient.xml")
    styles, emitters = {}, []
    for obj in mission.findall("Objects/Entity"):
        p = obj.find("Properties")
        if (obj.get("EntityClass") != "ParticleEffect" or obj.get("Layer", "").lower() != "main" or
                obj.get("HiddenInGame") == "1" or p is None or p.get("bActive") != "1"):
            continue
        name = p.get("ParticleEffect", "").removeprefix(PREFIX)
        if name not in EFFECTS:
            continue
        effect = definitions.find(f"Particles[@Name='{name}']")
        rotation = retail_dressing.quaternion_matrix(*vector(obj.get("Rotate", "1,0,0,0")))
        scale = vector(obj.get("Scale", "1,1,1")) * float(p.get("Scale", "1"))
        centre = vector(obj.get("Pos"))
        for child in effect.findall("Childs/Particles"):
            params = child.find("Params")
            if params is None or params.get("Enabled", "true") == "false":
                continue
            texture = params.get("Texture")
            if not texture and params.get("Material"):
                mat = ET.fromstring(library.raw(params.get("Material").lower() + ".mtl"))
                texture = mat.find("Textures/Texture[@Map='Diffuse']").get("File")
            if not texture:
                continue
            count = max(1, round(_number(params, "Count", 1) * float(p.get("CountScale", "1"))))
            label = f"MI_ForestSpray_{name.split('.')[-1]}_{child.get('Name')}_{count}"
            if label not in styles:
                tiles = (params.get("TextureTiling", "1,1").split(",") + [""] * 5)[:5]
                offset = _vector(params.get("RandomOffset", ""), 0.0)
                radius = _number(params, "Size", 1.0)
                age = _number(params, "ParticleLifeTime", 1.0)
                speed = _number(params, "Speed", 0)
                drag = _number(params, "AirResistance", 0)
                gravity = _number(params, "GravityScale", 0) * 9.81
                # The material integrates the same constant drag and gravity in camera-facing metres.
                t = np.linspace(0.0, age, 80)
                travel = ((speed + gravity / drag) * (-np.expm1(-drag * t)) / drag - gravity * t / drag
                          if drag > 0.001 else speed * t - 0.5 * gravity * t * t)
                sx, sz = max(offset[0], offset[1]), offset[2]
                half = [sx + radius * 1.5 + abs(speed) * min(age, 1.0) * 0.33,
                        sz + radius * 1.5 + max(abs(travel))]
                prefix = params.get("Color", "(1,1,1)").split(")", 1)[0]
                color = _vector(prefix, 1.0)
                channels = prefix.lstrip("(").split(",")
                if (params.get("Material", "").lower() == "materials/water/water_splash"
                        and len(channels) == 3 and channels[1] == "" and channels[0] and channels[2]):
                    # This donor layer uses deformation and environment reflection. For the sprite
                    # approximation keep the atlas highlights, interpolating the absent middle
                    # channel between its authored neighbours instead of emitting full green.
                    color[1] = 0.5 * (color[0] + color[2])
                styles[label] = dict(
                    texture=library.export_texture(library.texture(texture)), source_texture=texture,
                    additive=params.get("BlendType") == "Additive", color=color,
                    light=[_number(params, "DiffuseLighting", 1), _number(params, "EmissiveLighting", 0)],
                    atlas=[int(x or v) for x, v in zip(tiles, (1, 1, 0, 1, 1))],
                    count=count, samples=min(8, count), alpha=_number(params, "Alpha", 1.0),
                    size=radius, life=age, speed=speed, drag=drag, gravity=gravity,
                    spread=[sx, sz], half_extent=half)
            # Spark/mist origins can be tens of metres apart in the same donor emitter.
            local = np.array(_vector(params.get("PositionOffset", ""), 0.0))
            at = centre + rotation @ (local * scale)
            emitters.append(dict(style=label, entity=int(obj.get("EntityId")), source_effect=name,
                cm=((at - origin)[[1, 0, 2]] * 100.0).round(3).tolist(),
                scale=float(max(scale)), source_child=child.get("Name")))
    if not styles or not emitters:
        raise ValueError("Forest Colony's authored splash and mist layers did not resolve")
    return dict(styles=styles, emitters=emitters)


if __name__ == "__main__":
    from forest_environment import refresh_flow_parameters

    parser = argparse.ArgumentParser(description="Refresh just the local spray overlay in a prepared Forest survey")
    parser.add_argument("game", type=Path)
    parser.add_argument("prepared", type=Path)
    args = parser.parse_args()
    survey_path = args.prepared / "Survey.json"
    survey = json.loads(survey_path.read_text())
    if survey["world"] != "ForestColony2017":
        raise ValueError("Expected the private Forest Colony survey")
    with ExitStack() as stack:
        level = stack.enter_context(ZipFile(args.game / "Levels/forestcolony/level.pak"))
        mission = xml(level, index(level), "mission_mission0.xml")
        library = Library(args.game, level, args.prepared, stack)
        spray = prepare(mission, np.array(survey["origin_m"]), library)
        refresh_flow_parameters(survey["scene"]["materials"], survey["water"]["forest"]["flows"], library)
    survey["water"]["forest"]["spray"] = spray
    tmp = survey_path.with_suffix(".spray.tmp")
    tmp.write_text(json.dumps(survey, allow_nan=False, separators=(",", ":")) + "\n")
    tmp.replace(survey_path)
    print(f"Forest spray: {len(spray['styles'])} styles, {len(spray['emitters'])} placed emitter layers.")
