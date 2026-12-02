"""Verify the paired PNGs made by -RangeSmoke -RangePresentation on October 2017 Canyon."""
import argparse
import json
import re
import wave
from collections import Counter
from pathlib import Path

import numpy as np
from PIL import Image


def pixels(folder, name):
    with Image.open(folder / (name + ".png")) as frame:
        return np.asarray(frame.convert("RGB"), dtype=np.int16)


def probes(folder):
    pattern = r"FX pixel \| [^|]+ \| (\w+) \| ([-\d.]+) ([-\d.]+)"
    text = (folder / "Run.log").read_text(encoding="utf-8-sig", errors="replace")
    return {key: np.array([float(x), float(y)]) for key, x, y in re.findall(pattern, text)}


def box(frame, center, radius):
    x, y = np.rint(center).astype(int)
    if x-radius < 0 or y-radius < 0 or x+radius >= frame.shape[1] or y+radius >= frame.shape[0]:
        raise ValueError(f"Projected effect is outside the capture at {x},{y}")
    return frame[y-radius:y+radius+1, x-radius:x+radius+1]


def localized_gain(clear, lit, center, radius):
    # Discount small shifts in exposure using a ring outside the effect.
    difference = lit - clear
    outer = box(difference, center, radius * 2)
    yy, xx = np.ogrid[-2*radius:2*radius+1, -2*radius:2*radius+1]
    ring = outer[xx*xx + yy*yy > (1.7*radius)**2]
    local = box(difference, center, radius) - np.median(ring, axis=0)
    gain = np.max(local, axis=2)
    return dict(peak=float(gain.max()), bright_pixels=int((gain >= 24).sum()))


def beam_gain(clear, lit, center, axis, half_length=22, radius=5):
    # Several perpendicular slices keep a one-pixel core measurable at its native resolution.
    delta = (lit - clear)[:, :, 1]
    tangent = axis / np.linalg.norm(axis)
    normal = np.array([-tangent[1], tangent[0]])
    gains = []
    for d in range(-half_length, half_length + 1):
        p = center + tangent*d
        sample = np.rint(p + np.arange(-radius, radius+1)[:, None]*normal).astype(int)
        around = np.rint(p + np.array([-3*radius, 3*radius])[:, None]*normal).astype(int)
        gains.append(delta[sample[:, 1], sample[:, 0]].max() - np.median(delta[around[:, 1], around[:, 0]]))
    return float(np.median(gains))


def beams(folder, pulse):
    clear = pixels(folder, "Beam-Before")
    points = probes(folder)
    result = {}
    names = ["Peak1","Trough1","Peak2","Trough2","Peak3"] if pulse else ["Peak1"]
    for index,name in enumerate(names):
        frame = pixels(folder, "Beam-" + name)
        samples = [points[f"{where}{index}"] for where in ("Near","Optimal","Far")]
        axis = samples[-1] - samples[0]
        result[name] = [beam_gain(clear, frame, point, axis) for point in samples]
    if pulse:
        peaks = [result[f"Peak{i}"][0] for i in (1, 2, 3)]
        troughs = [result[f"Trough{i}"][0] for i in (1, 2)]
        if min(peaks) < 20 or min(peaks) < max(troughs) + 14:
            raise ValueError(f"IS pulse peak and trough separation failed {result}")
    else:
        near_gain, optimal_gain, far_gain = result["Peak1"]
        if far_gain < 5 or near_gain < 18 or optimal_gain < far_gain + 8 or near_gain < far_gain * 1.8 + 6:
            raise ValueError(f"Laser near-to-far pixel attenuation failed {result}")
    return result


def ordnance(folder):
    points = probes(folder)
    flight = localized_gain(pixels(folder, "Flight-Before"), pixels(folder, "Flight"), points["RenderedHead"], 16)
    contact = localized_gain(pixels(folder, "Contact-Before"), pixels(folder, "Contact"), points["Hit"], 55)
    impact = localized_gain(pixels(folder, "Contact-Before"), pixels(folder, "Impact"), points["Hit"], 55)
    for event, measurement in (("flight",flight),("contact",contact),("surface effect after the trail",impact)):
        if measurement["peak"] < 36 or measurement["bright_pixels"] < 5:
            raise ValueError(f"{folder.name} {event} has too few changed pixels at its projected location: {measurement}")
    return dict(flight=flight, arrival=contact, impact=impact)


def charge(folder):
    names = ["Idle","Winding","Ready","Vented"]
    frames = {state:pixels(folder, "Charge-"+state) for state in names}
    clear = frames["Idle"]
    h,w = clear.shape[:2]
    unit = min(w/1152., h/720.)
    data = {}
    for state in names:
        values=[]
        for cell in range(8):
            x = round(w*.5 + (-32 + 8*cell + 3)*unit)
            y = round(h*.5 + 84*unit)
            values.append(float(np.median(frames[state][y-1:y+2,x-1:x+2,1])))
        data[state] = values
    counts = {s:sum(v>base+35 for v,base in zip(data[s],data["Idle"])) for s in names}
    if counts["Ready"] != 8 or not 2 <= counts["Winding"] <= 6 or counts["Vented"] != 0:
        raise ValueError(f"Charge bar pixels do not match real winding, ready and vented states {counts}: {data}")
    return counts


def master(folder):
    with wave.open(str(folder / "WeaponShowcase.wav")) as recording:
        if (recording.getnchannels(), recording.getframerate(), recording.getsampwidth()) != (2, 48000, 2):
            raise ValueError(f"{folder.name} has no 48 kHz stereo mixer capture")
        stereo = np.frombuffer(recording.readframes(recording.getnframes()), dtype="<i2").astype(np.int32).reshape((-1,2))
    peak = int(np.abs(stereo).max())
    if peak < 320 or peak == 32767 or np.array_equal(stereo[:,0],stereo[:,1]):
        raise ValueError(f"{folder.name} stereo master level or channel separation failed")
    return {"frames":len(stereo), "peak":peak}


def footsteps(folder, surface):
    text = (folder / "Run.log").read_text(encoding="utf-8-sig", errors="replace")
    contacts = re.findall(r"Foot contact \| (\w+) \| (\w+) \| (\w+) \|", text)
    played = Counter(re.findall(r"New ActiveSound (Step\w+) Comp:", text))
    counts = Counter()
    for kind, material, voice in contacts:
        if kind != surface:
            continue
        if (kind == "Water" and material != "CanyonWater") or (kind != "Water" and not material.startswith("MI_Layer")):
            raise ValueError(f"{folder.name} has an unresolved sole material {material}")
        if not re.fullmatch(r"Step"+surface+r"(Outside)?[1-4]",voice) or played[voice] <= 0:
            raise ValueError(f"{folder.name} missing mixer event for {voice}")
        counts["exterior" if "Outside" in voice else "cockpit"] += 1
        played[voice] -= 1
    if min(counts["cockpit"],counts["exterior"]) < 2:
        raise ValueError(f"{folder.name} needs multiple actual contacts of the requested material in each view: {counts}")
    return dict(counts)



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("proof", type=Path)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()
    result = {name:ordnance(args.proof/name) for name in ("PPCArmor","PPCTerrain","GaussArmor","GaussTerrain")}
    result["Pulse"] = beams(args.proof/"Pulse", True)
    result["Falloff"] = beams(args.proof/"Falloff", False)
    result["Charge"] = charge(args.proof/"Charge")
    for label, voice in (("Sand","Sand"),("Dirt","Ground"),("Rock","Rock"),("Water","Water")):
        result["Step"+label] = footsteps(args.proof/("Step"+label),voice)
    result["Stereo"] = {name:master(args.proof/name) for name in tuple(result)}
    output = json.dumps(result, indent=2)
    print(output)
    if args.json:
        args.json.write_text(output+"\n")


if __name__ == "__main__":
    main()
