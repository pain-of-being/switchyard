"""Read the October 2017 Canyon sound volumes and sounding particles from the mission."""
import xml.etree.ElementTree as ET
from pathlib import PurePosixPath

LEVEL = "Levels/canyonnetwork/level.pak"
LEVEL_SHA1 = "1c545451afce03842de9dd9a3148ea6218c197ce"
BANK = "Sounds/enviroment/enviroment.fsb"
PROJECT = "Sounds/enviroment/enviroment.fdp"
GUST_EVENT = "Sounds/enviroment:enviroment/frozen_city:cold_wind_gusts"
GUST_PARTICLE = "environment_ambient.dust.whirlwind_light"


def to_unreal(point):
    x, y, z = point
    return ((y - 2048.) * 100., (x - 2048.) * 100., (z - 180.) * 100.)


def position(entity):
    return tuple(float(v) for v in entity.get("Pos").split(","))


def events(archive, wanted):
    project = ET.fromstring(archive.read(PROJECT))
    definitions = {d.findtext("name"): d for d in project.iter("sounddef")}
    result = {}

    def visit(group, parents):
        groups = [*parents, group.findtext("name")]
        for event in group.findall("event"):
            key = "Sounds/enviroment:" + "/".join(groups) + ":" + event.findtext("name")
            if key not in wanted:
                continue
            layer = event.find("layer")
            source = definitions[layer.findtext("sound/name")]
            volume = next(e for e in layer.findall("envelope") if e.findtext("dsp_name") == "Volume"
                          and e.findtext("parametername") == "distance" and e.findtext("dsp_paramindex") == "0")
            result[key] = {"waves": [PurePosixPath(w.findtext("filename")).stem for w in source.findall("waveform")],
                           "pitch": float(event.findtext("pitch")),
                           "gain": 10.**(float(event.findtext("volume_db")) / 20.) * float(volume.findtext("point").split(",")[1]),
                           "loop": event.findtext("oneshot") == "No" and layer.findtext("sound/loopmode") == "0"}
        for child in group.findall("eventgroup"):
            visit(child, groups)

    for group in project.findall("eventgroup"):
        visit(group, [])
    if result.keys() != wanted:
        raise ValueError(f"Missing placed Canyon sound events: {wanted - result.keys()}")
    return result


def placements(mission, archive):
    entities = mission.findall("./Objects/Entity")
    volumes = {e.get("EntityId"): e for e in entities if e.get("EntityClass") == "AmbientVolume"
               and e.get("Layer") == "main" and e.find("Properties").get("bEnabled") == "1"}
    wanted = {volume.find("Properties").get("soundName") for volume in volumes.values()} | {GUST_EVENT}
    sources = events(archive, wanted)
    beds = []
    gusts = []
    for entity in entities:
        link = entity.find("Area/Entities/Entity")
        if entity.get("EntityClass") == "AreaShape" and link is not None and link.get("Id") in volumes:
            volume = volumes.pop(link.get("Id"))
            props = volume.find("Properties")
            source = sources[props.get("soundName")]
            if not source["loop"] or len(source["waves"]) != 1 or float(entity.find("Area").get("Height")) != 0.:
                raise ValueError("Unexpected Canyon ambient volume")
            offset = position(entity)
            polygon = [to_unreal(tuple(a + b for a, b in zip(offset, position(v)))) for v in entity.findall("Area/Points/Point")]
            beds.append(dict(source, name="Canyon" + volume.get("Name").title(),
                             radius=100. * float(props.get("OuterRadius")), polygon=polygon))
        if entity.get("EntityClass") == "ParticleEffect" and entity.get("Layer") == "main":
            props = entity.find("Properties")
            if props.get("ParticleEffect") == GUST_PARTICLE and props.get("bActive") == props.get("bEnableSound") == "1":
                gusts.append(position(entity))
    if volumes or {b["name"] for b in beds} != {"CanyonLake", "CanyonRiver"} or len(gusts) != 26:
        raise ValueError("Incomplete October 2017 Canyon audio survey")
    return beds, [to_unreal(p) for p in sorted(gusts)], sources[GUST_EVENT]["waves"]
