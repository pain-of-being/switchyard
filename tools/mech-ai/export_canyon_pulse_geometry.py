"""Run with UnrealEditor-Cmd -run=pythonscript to read the installed LargePulse2017 collision LOD."""
import hashlib
import json
from pathlib import Path

import unreal

root = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
cache = root / "Saved/CanyonAI2017/donors/large_pulse_geometry.json"
source = root / "Content/LocalPlaytests/LargePulse2017"
meshes = {}
library = getattr(unreal, "KismetProceduralMeshLibrary", None) or unreal.ProceduralMeshLibrary
for file in sorted(source.glob("SM_*.uasset")):
    name = file.stem
    if not name.startswith(("SM_tbr_", "SM_vtr_")):
        continue
    mesh = unreal.load_asset(f"/Game/LocalPlaytests/LargePulse2017/{name}")
    if not mesh or mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag") != unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE:
        raise RuntimeError(f"expected a complex collision mesh for {name}")
    collision = mesh.get_editor_property("complex_collision_mesh") or mesh
    socket = mesh.find_socket("Exit").get_editor_property("relative_location")
    parts = []
    for i in range(collision.get_num_sections(0)):
        verts, indices, *_ = library.get_section_from_static_mesh(collision, 0, i)
        parts.append({"vertices": [[v.x, v.y, v.z] for v in verts], "indices": list(indices)})
    if sum(len(p["indices"]) // 3 for p in parts) != collision.get_num_triangles(0):
        raise RuntimeError(f"incomplete collision export for {name}")
    meshes[name] = {"asset_sha256": hashlib.sha256(file.read_bytes()).hexdigest(),
                    "exit": [socket.x, socket.y, socket.z], "parts": parts}
if not meshes:
    raise RuntimeError("missing installed large pulse housings")
cache.parent.mkdir(parents=True, exist_ok=True)
temp = cache.with_suffix(".tmp")
temp.write_text(json.dumps(meshes, separators=(",", ":")))
temp.replace(cache)
unreal.log(f"Canyon geometry exported {len(meshes)} fitted pulse housings to {cache}")
