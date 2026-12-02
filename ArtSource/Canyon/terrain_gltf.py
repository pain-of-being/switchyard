"""Write a Canyon terrain band or water surface with shared vertex streams and per-layer indices."""
import json
import struct

import numpy as np


class TerrainGlb:
    def __init__(self, materials):
        self.binary = bytearray()
        self.doc = {"asset": {"version": "2.0", "generator": "Switchyard canyon survey"}, "scene": 0,
                    "scenes": [{"nodes": []}], "nodes": [], "meshes": [], "materials": materials,
                    "bufferViews": [], "accessors": []}

    def accessor(self, data, kind, component, target, bounds=False):
        self.binary.extend(bytes(-len(self.binary) % 4))
        views, accessors = self.doc["bufferViews"], self.doc["accessors"]
        entry = {"bufferView": len(views), "componentType": component, "count": len(data), "type": kind}
        if bounds:
            entry.update(min=data.min(axis=0).tolist(), max=data.max(axis=0).tolist())
        views.append({"buffer": 0, "byteOffset": len(self.binary), "byteLength": data.nbytes, "target": target})
        self.binary.extend(data.tobytes())
        accessors.append(entry)
        return len(accessors) - 1

    def mesh(self, name, vertices, triangles, groups, normals):
        # North, up, east in glTF. The axis exchange also reverses triangle winding.
        vertices = np.asarray(vertices, dtype="<f4")
        triangles = np.asarray(triangles, dtype="<u4")
        groups = np.asarray(groups)
        attrs = {"POSITION": self.accessor(vertices[:, [0, 2, 1]], "VEC3", 5126, 34962, True),
                 "NORMAL": self.accessor(np.asarray(normals[:, [0, 2, 1]], dtype="<f4"), "VEC3", 5126, 34962),
                 "TEXCOORD_0": self.accessor(vertices[:, :2] * .15, "VEC2", 5126, 34962)}
        primitives = []
        for slot in np.unique(groups):
            faces = triangles[groups == slot][:, [0, 2, 1]].ravel()
            primitives.append({"attributes": attrs, "indices": self.accessor(faces, "SCALAR", 5125, 34963),
                               "material": int(slot)})
        index = len(self.doc["meshes"])
        self.doc["meshes"].append({"name": name, "primitives": primitives})
        self.doc["nodes"].append({"name": name, "mesh": index})
        self.doc["scenes"][0]["nodes"].append(index)

    def save(self, path):
        self.doc["buffers"] = [{"byteLength": len(self.binary)}]
        header = json.dumps(self.doc, separators=(",", ":")).encode()
        header += b" " * (-len(header) % 4)
        self.binary.extend(bytes(-len(self.binary) % 4))
        with path.open("wb") as out:
            out.write(struct.pack("<4sIII4s", b"glTF", 2, 28 + len(header) + len(self.binary), len(header), b"JSON"))
            out.write(header)
            out.write(struct.pack("<I4s", len(self.binary), b"BIN\0"))
            out.write(self.binary)
