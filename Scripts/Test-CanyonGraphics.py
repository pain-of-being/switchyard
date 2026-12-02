"""Check an October Canyon -RangeGraphics bundle with one run per rendering backend, captured at 1600x900 or 2560x1440.

By default the fixture directory holds D3D11, D3D12 and Vulkan subdirectories. --runs names other run folders (for example D3D12-SM5 and
D3D12-SM6) and --expect-platform RUN=PLATFORM requires the shader platform the fixture logs beside the API. Runs are compared with each other
only when they share the project's renderer feature settings; a run with different features is reported in its own group.
"""
import argparse
import json
import math
import re
from collections import Counter, namedtuple
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter


APIS = ("D3D11", "D3D12", "Vulkan")
BACKENDS = APIS
Run = namedtuple("Run", "name api")
PRESETS = ("0Low", "1Medium", "2High", "3Epic", "4Cinematic")
# Every rectangle and threshold below was calibrated on a 1600x900 frame. A 2560x1440 frame has the same 16:9 framing, so each rectangle
# scales with the viewport and is then area-averaged back to its 1600x900 pixel size: the measurements keep their meaning at either size.
REFERENCE_SIZE = (1600, 900)
SIZES = (REFERENCE_SIZE, (2560, 1440))
# These rectangles contain static scenery inside the windshield or in the exterior camera.
SCENE = {"Cockpit": (618, 505, 1048, 605),
         "Close": (170, 260, 1360, 750), "Medium": (170, 260, 1360, 750)}
COCKPIT_HORIZON = (560, 308, 1020, 418)  # Ridgeline and towers between the compass and reticle.
GROUND = (160, 568, 672, 824)  # Close camera, exposed gravel and cracked earth with no HUD or moving actors.
CVARS = ("r.Streaming.MipBias", "r.MaxAnisotropy", "r.ShadowQuality", "r.Shadow.MaxCSMResolution")
# Project-level renderer features. They do not change with the quality preset, so a different value means a different renderer configuration.
FEATURES = ("r.Shadow.Virtual.Enable", "r.DynamicGlobalIlluminationMethod", "r.ReflectionMethod", "r.AntiAliasingMethod",
            "r.AllowStaticLighting", "r.Nanite")
VECTOR = r"V\(X=([-\d.]+), Y=([-\d.]+), Z=([-\d.]+)\)"
POSE_LINE = re.compile(r"Graphics \| pose (Close|Medium) \| eye " + VECTOR +
                       r" \| looking at " + VECTOR + r", ([\d.]+) m away")
MAP_LINE = re.compile(r"Graphics \| map (\S+) \| RHI (\S+) \| adapter ([^|\r\n]*?) \| feature level (-?\d+)(?: \| shader platform (\S+))?")


def scale_rect(rect, size):
    """A 1600x900 rectangle at another 16:9 capture size, in whole pixels."""
    sx, sy = size[0] / REFERENCE_SIZE[0], size[1] / REFERENCE_SIZE[1]
    left, top, right, bottom = rect
    return tuple(int(math.floor(v + .5)) for v in (left * sx, top * sy, right * sx, bottom * sy))


def detect_resolution(paths):
    """The supported size most of the existing captures have; a bundle with none uses the original 1600x900."""
    sizes = Counter()
    for path in paths:
        try:
            with Image.open(path) as image:
                sizes[image.size] += 1
        except OSError:
            pass
    supported = [(count, -SIZES.index(size), size) for size, count in sizes.items() if size in SIZES]
    return max(supported)[2] if supported else REFERENCE_SIZE


def parse_size(text):
    width, _, height = text.partition("x")
    return int(width), int(height)


def inspect_log(folder, report_errors, backend=None, cvars=CVARS, expect_platform=None, info=None, run_name=None):
    """Check one run's log. info, when given, receives the logged API, shader platform and renderer feature settings."""
    name = f"{run_name or folder.name}/Run.log"
    try:
        log = (folder / "Run.log").read_text(encoding="utf-8-sig", errors="replace")
    except OSError as exc:
        report_errors[name] = [str(exc)]
        return {}, {}

    errors = []
    api = backend or folder.name
    if f"Graphics | map CanyonNetwork2017 | RHI {api} |" not in log:
        errors.append("Wrong map or rendering backend")
    # Older fixture builds log no shader platform after the feature level.
    logged = MAP_LINE.search(log)
    platform = logged[5] if logged else None
    if expect_platform:
        if platform is None:
            errors.append(f"The log records no shader platform, so the expected {expect_platform} cannot be verified")
        elif platform.lower() != expect_platform.lower():
            errors.append(f"Expected shader platform {expect_platform}, the log reports {platform}")
    if "Graphics fixture done" not in log or "Graphics capture timed out" in log:
        errors.append("The capture sequence did not complete")
    sun = re.search(r"Graphics \| sun [^\n]+? \| intensity ([\d.]+) \| casts 1 dynamic 1", log)
    if not sun or float(sun[1]) <= 0:
        errors.append("Missing active shadow-casting sun")

    cameras = {}
    for match in POSE_LINE.finditer(log):
        pose = match[1]
        eye, target = np.array(match.groups()[1:7], dtype=float).reshape(2, 3)
        distance = target - eye
        # SetPose projects both points onto terrain 24 or 140 horizontal metres apart.
        nominal = 24 if pose == "Close" else 140
        if abs(np.linalg.norm(distance[:2]) / 100 - nominal) > 1 or abs(np.linalg.norm(distance) / 100 - float(match[8])) > 1:
            errors.append(f"{pose} camera has an unexpected view distance")
        cameras[pose] = np.concatenate((eye, target)).tolist()
    for pose in ("Close", "Medium"):
        if pose not in cameras:
            errors.append(f"Missing {pose} camera placement")

    settings, features = {}, {}
    for shot, line in re.findall(r"Graphics \| (Gfx-[\w-]+) \| [^\n]*? \| ([^\r\n]+)", log):
        values = dict(re.findall(r"([\w.]+)=([^\s(]+)\(", line))
        features[shot] = {key: values[key] for key in FEATURES if key in values}
        try:
            settings[shot] = {key: float(values[key]) for key in cvars}
            if not all(math.isfinite(v) for v in settings[shot].values()):
                raise ValueError("nonfinite setting")
        except (ValueError, KeyError):
            settings.pop(shot, None)
    run_features = next(iter(features.values()), {})
    for shot, found in features.items():
        changed = sorted(key for key in found.keys() & run_features.keys() if found[key] != run_features[key])
        if changed:
            errors.append(f"Renderer features changed during the run ({shot}: {', '.join(f'{k} {run_features[k]} to {found[k]}' for k in changed)})")
            break
    if info is not None:
        info.update(api=api, shaderPlatform=platform, expectedShaderPlatform=expect_platform,
                    adapter=logged[3] if logged else None, featureLevel=int(logged[4]) if logged else None, features=run_features)
    if errors:
        report_errors[name] = errors
    return cameras, settings


def read_frame(path, pose, size=REFERENCE_SIZE):
    with Image.open(path) as image:
        if image.size != tuple(size):
            raise ValueError(f"Expected {size[0]}x{size[1]}, got {image.width}x{image.height}")
        luma = image.convert("RGB").convert("L", (.2126, .7152, .0722, 0))

    def region(rect):
        # At the reference size this is the plain crop; otherwise the scaled rectangle area-averaged to the reference pixel size.
        crop = luma.crop(scale_rect(rect, size))
        reference = (rect[2] - rect[0], rect[3] - rect[1])
        return crop if crop.size == reference else crop.resize(reference, Image.Resampling.BOX)

    scene = region(SCENE[pose])
    pixels = np.asarray(scene, dtype=np.float32)
    spread = float(np.percentile(pixels, 90) - np.percentile(pixels, 10))
    edges = float(np.abs(np.diff(pixels, axis=1)).mean())
    # A sky or fog gradient can span many display levels but has almost no local texture.
    if spread < 15 or edges < .55:
        raise ValueError(f"Canyon scenery is missing or flat (luma span {spread:.1f}, adjacent difference {edges:.2f})")
    # The ridgeline is visible in every preset even when Low removes shadows from the foreground rocks.
    landmarks = region(COCKPIT_HORIZON) if pose == "Cockpit" else scene
    signature = np.asarray(landmarks.resize((40, 20), Image.Resampling.BOX), dtype=float).ravel()
    return signature, region(GROUND) if pose == "Close" else None


def correlation(a, b):
    a, b = a - np.mean(a), b - np.mean(b)
    denominator = np.linalg.norm(a) * np.linalg.norm(b)
    return float(np.dot(a.ravel(), b.ravel()) / denominator) if denominator else 0.


def terrain_detail(image):
    # Separate gravel/crack contrast at several-pixel scales from broad exposure changes.
    fine = np.asarray(image.filter(ImageFilter.GaussianBlur(.8)), dtype=np.float32)
    coarse = np.asarray(image.filter(ImageFilter.GaussianBlur(4)), dtype=np.float32)
    return (fine - coarse)[4:-4, 4:-4]


def ground_change(low, high):
    a, b = (np.asarray(im, dtype=np.float32) for im in (low, high))
    # The broad arrangement of the dry wash should agree even as shadows and individual cracks change.
    layout = [np.asarray(im.resize((32, 16), Image.Resampling.BOX), dtype=float) for im in (low, high)]
    low_band, high_band = (terrain_detail(im) for im in (low, high))
    # Remove a uniform exposure offset and fit a single contrast gain to corresponding rock detail.
    low_band -= low_band.mean()
    high_band -= high_band.mean()
    low_power = float(np.mean(low_band * low_band))
    gain = float(np.mean(low_band * high_band)) / low_power if low_power else 0.
    residual = np.abs(high_band - gain * low_band)
    return {"layoutCorrelation": round(correlation(*layout), 3),
            "percentPixelsChangedBy4Levels": round(100 * float(np.mean(np.abs(b - a) >= 4)), 2),
            "lowDetailRms": round(math.sqrt(low_power), 3),
            "highDetailRms": round(float(np.std(high_band)), 3),
            "meanAbsSpatialDetailDelta": round(float(residual.mean()), 3),
            "percentDetailSamplesChangedBy2Levels": round(100 * float(np.mean(residual >= 2)), 2)}


def feature_groups(runs, info):
    """Split the runs into groups that share their logged renderer features. A feature a run did not log never separates it."""
    groups = []
    for run in runs:
        features = info.get(run.name, {}).get("features", {})
        for group in groups:
            reference = info[group[0].name].get("features", {})
            if all(features[key] == reference[key] for key in features.keys() & reference.keys()):
                group.append(run)
                break
        else:
            groups.append([run])
    return [[run.name for run in group] for group in groups]


def validate(root, runs=None, size=None, expect=None, require_matched=False):
    runs = list(runs or (Run(api, api) for api in APIS))
    expect = expect or {}
    shots = [f"Gfx-{pose}-{preset}" for pose in SCENE for preset in PRESETS]
    size = tuple(size or detect_resolution(root / run.name / (shot + ".png") for run in runs for shot in shots))
    errors, cameras, tiers, changes, info = {}, {}, {}, {}, {}
    scenes = {pose: {} for pose in SCENE}
    for run in runs:
        folder = root / run.name
        info[run.name] = {}
        cameras[run.name], settings = inspect_log(folder, errors, backend=run.api, expect_platform=expect.get(run.name),
                                                  info=info[run.name], run_name=run.name)
        ground = {}
        for pose in SCENE:
            for preset in PRESETS:
                shot = f"Gfx-{pose}-{preset}"
                capture = f"{run.name}/{shot}.png"
                if shot not in settings and (folder / "Run.log").is_file():
                    errors.setdefault(capture, []).append("Missing or invalid quality CVars for this frame")
                try:
                    signature, crop = read_frame(folder / (shot + ".png"), pose, size)
                except (OSError, ValueError) as exc:
                    errors.setdefault(capture, []).append(str(exc))
                    continue
                scenes[pose][capture] = signature
                if crop is not None and preset in ("0Low", "2High"):
                    ground[preset] = crop

        tiers[run.name] = {p: settings[f"Gfx-Close-{p}"] for p in PRESETS if f"Gfx-Close-{p}" in settings}
        for pose in SCENE:
            for preset, reference in tiers[run.name].items():
                shot = f"Gfx-{pose}-{preset}"
                if shot in settings and settings[shot] != reference:
                    errors.setdefault(f"{run.name}/{shot}.png", []).append("Quality CVars differ from the same preset in the Close view")
        if "0Low" in tiers[run.name] and "2High" in tiers[run.name]:
            low, high = tiers[run.name]["0Low"], tiers[run.name]["2High"]
            if not (high["r.Streaming.MipBias"] < low["r.Streaming.MipBias"] and
                    high["r.MaxAnisotropy"] > low["r.MaxAnisotropy"] and
                    high["r.ShadowQuality"] > low["r.ShadowQuality"] and
                    high["r.Shadow.MaxCSMResolution"] >= low["r.Shadow.MaxCSMResolution"]):
                errors.setdefault(f"{run.name}/Run.log", []).append("Low and High did not raise texture filtering and shadows")
        if "0Low" in ground and "2High" in ground:
            result = changes[run.name] = ground_change(ground["0Low"], ground["2High"])
            # Require texture in both images and distributed spatial differences above 8-bit rounding noise.
            if (result["layoutCorrelation"] < .80 or result["percentPixelsChangedBy4Levels"] < 4 or
                    min(result["lowDetailRms"], result["highDetailRms"]) < 1 or
                    result["meanAbsSpatialDetailDelta"] < .75 or result["percentDetailSamplesChangedBy2Levels"] < 5):
                errors.setdefault(f"{run.name}/Gfx-Close-0Low.png + Gfx-Close-2High.png", []).append(
                    f"Expected matched Canyon ground with changed spatial detail, measured {result}")

    # Captures are matched against each other only within a group of runs that share renderer features.
    groups = feature_groups(runs, info)
    if len(groups) > 1 and require_matched:
        errors.setdefault("Run.log files", []).append(
            "The runs do not share renderer features: " + "; ".join(" + ".join(group) for group in groups))
    for pose, captures in scenes.items():
        for members in groups:
            peers_of_group = {name: sig for name, sig in captures.items() if name.rsplit("/", 1)[0] in members}
            if not peers_of_group:
                continue
            # Match against the shared view across captures without assuming any one renderer is good.
            median = np.median(list(peers_of_group.values()), axis=0)
            for capture, signature in peers_of_group.items():
                score = correlation(signature, median)
                if score < .85:
                    errors.setdefault(capture, []).append(f"{pose} scenery differs from the matched camera (correlation {score:.3f})")
            for preset in PRESETS:
                peers = {name: sig for name, sig in peers_of_group.items() if name.endswith(f"-{preset}.png")}
                if len(peers) < 2:
                    continue
                median = np.median(list(peers.values()), axis=0)
                for capture, signature in peers.items():
                    score = correlation(signature, median)
                    if score < .90:
                        errors.setdefault(capture, []).append(f"{pose} {preset} differs across backends (correlation {score:.3f})")
    # The camera poses come from the terrain, not from renderer features, so every run must agree on them.
    for pose in ("Close", "Medium"):
        positions = [by_pose[pose] for by_pose in cameras.values() if pose in by_pose]
        if positions:
            center = np.median(positions, axis=0)
            for name, positions_by_pose in cameras.items():
                if pose in positions_by_pose and np.max(np.abs(np.asarray(positions_by_pose[pose]) - center)) > 5:
                    errors.setdefault(f"{name}/Run.log", []).append(f"{pose} camera differs from other backends by over 5 cm")

    return {"expectedCaptures": len(runs) * len(SCENE) * len(PRESETS), "resolution": list(size),
            "groundCrop": scale_rect(GROUND, size), "runs": info, "comparisonGroups": groups,
            "cameraCm": cameras, "closePresetCVars": tiers, "lowToHighGround": changes, "failures": errors}


def validate_surface_groups(root, errors, size=None, expect_platform=None, info=None):
    changes = {}
    cvars = ("r.MaterialQualityLevel", "r.Streaming.MipBias", "r.ScreenPercentage")
    groups = ("Textures", "Shading", "Effects")
    size = tuple(size or detect_resolution(root / group / f"Gfx-Close-{group}{preset}.png" for group in groups for preset in PRESETS))
    if info is not None:
        info["resolution"] = list(size)
    for group in groups:
        folder = root / group
        _, settings = inspect_log(folder, errors, backend="D3D11", cvars=cvars, expect_platform=expect_platform)
        frames, scales = [], set()
        for i, preset in enumerate(PRESETS):
            shot = f"Gfx-Close-{group}{preset}"
            key = f"{group}/{shot}.png"
            try:
                values = settings[shot]
                _, ground = read_frame(folder / (shot + ".png"), "Close", size)
            except (KeyError, OSError, ValueError) as exc:
                errors.setdefault(key, []).append(f"Missing or invalid surface capture: {exc}")
                continue
            material = (0, 2, 1, 3, 3)[i] if group == "Shading" else 3
            mip_bias = (2, 1, 0, 0, 0)[i] if group == "Textures" else 0
            if values["r.MaterialQualityLevel"] != material or values["r.Streaming.MipBias"] != mip_bias:
                errors.setdefault(key, []).append("The selected group did not control its own surface setting")
            scales.add(values["r.ScreenPercentage"])
            frames.append(ground)
        if len(frames) != len(PRESETS):
            continue
        if len(scales) != 1:
            errors.setdefault(group, []).append("Render scale changed during the surface comparison")
        change = changes[group] = ground_change(frames[0], frames[2])
        if group != "Effects" and (change["highDetailRms"] <= change["lowDetailRms"] or
                                   change["percentDetailSamplesChangedBy2Levels"] < 5):
            errors.setdefault(group, []).append("Low to High did not increase visible terrain detail")
        if group == "Shading":
            for i in range(3):
                if ground_change(frames[i], frames[i + 1])["percentDetailSamplesChangedBy2Levels"] < 2:
                    errors.setdefault(group, []).append(f"{PRESETS[i]} and {PRESETS[i + 1]} rendered the same material detail")
    return changes


def parse_run(text):
    name, _, api = text.partition(":")
    if not api:
        matches = [a for a in APIS if name.lower().startswith(a.lower())]
        if len(matches) != 1:
            raise argparse.ArgumentTypeError(f"{text!r}: name a backend ({', '.join(APIS)}) or write NAME:API")
        api = matches[0]
    if api not in APIS:
        raise argparse.ArgumentTypeError(f"{text!r}: the backend must be one of {', '.join(APIS)}")
    return Run(name, api)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("root", type=Path, help="Fixture directory with one subdirectory per run")
    parser.add_argument("--runs", nargs="+", type=parse_run, metavar="NAME[:API]",
                        help="Run folders to check instead of D3D11, D3D12 and Vulkan. The API defaults to the backend the name starts with")
    parser.add_argument("--expect-platform", action="append", default=[], metavar="RUN=PLATFORM",
                        help="Require the shader platform the run's log reports beside its API, for example D3D12=PCD3D_SM6. "
                             "Logs that predate the field fail this check. D3D11 also applies to --surface-groups")
    parser.add_argument("--resolution", choices=("auto",) + tuple(f"{w}x{h}" for w, h in SIZES), default="auto",
                        help="Capture size of every frame. auto uses the supported size most captures have")
    parser.add_argument("--require-matched-features", action="store_true",
                        help="Fail when the runs do not share renderer features instead of comparing each feature group on its own")
    parser.add_argument("--surface-groups", type=Path, metavar="DIR",
                        help="Also check D3D11 -RangeGraphicsGroup captures in Textures, Shading and Effects subdirectories")
    parser.add_argument("--json", type=Path, metavar="PATH", help="Write the measurements and failures as JSON")
    args = parser.parse_args()
    runs = args.runs or [Run(api, api) for api in APIS]
    names = [run.name for run in runs]
    if len(set(names)) != len(names):
        parser.error("--runs names a folder twice")
    expect = {}
    for item in args.expect_platform:
        name, _, platform = item.partition("=")
        if not platform or (name not in names and not (name == "D3D11" and args.surface_groups)):
            parser.error(f"--expect-platform {item!r}: write RUN=PLATFORM for one of the checked runs")
        expect[name] = platform
    size = None if args.resolution == "auto" else parse_size(args.resolution)
    result = validate(args.root, runs, size, expect, args.require_matched_features)
    if args.surface_groups:
        surface = {}
        result["singleGroupLowToHighGround"] = validate_surface_groups(args.surface_groups, result["failures"], size, expect.get("D3D11"), surface)
        result["surfaceGroupResolution"] = surface["resolution"]
        result["expectedCaptures"] += 3 * len(PRESETS)
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    for api, change in result["lowToHighGround"].items():
        print(f"{api} Low to High  {change['percentPixelsChangedBy4Levels']:.1f}% of ground pixels changed by 4+ levels, "
              f"{change['percentDetailSamplesChangedBy2Levels']:.1f}% of exposure-matched detail samples changed by 2+ levels, "
              f"view correlation {change['layoutCorrelation']:.3f}")
    if expect:
        for name, found in result["runs"].items():
            print(f"{name} {found.get('api')} shader platform {found.get('shaderPlatform') or 'not logged'}"
                  f"{' (expected ' + found['expectedShaderPlatform'] + ')' if found.get('expectedShaderPlatform') else ''}")
    if len(result["comparisonGroups"]) > 1:
        print("NOTE renderer features differ, so captures were compared only within each group: " +
              "; ".join(" + ".join(group) for group in result["comparisonGroups"]))
    for entry, messages in result["failures"].items():
        print(f"FAIL {entry}  {' | '.join(messages)}")
    resolution = tuple(result["resolution"])
    print(f"Canyon graphics {'FAILED' if result['failures'] else 'PASSED'} across {result['expectedCaptures']} expected captures"
          + ("" if resolution == REFERENCE_SIZE else f" at {resolution[0]}x{resolution[1]}"))
    return int(bool(result["failures"]))


if __name__ == "__main__":
    raise SystemExit(main())
