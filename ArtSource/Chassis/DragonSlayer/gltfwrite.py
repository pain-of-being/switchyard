"""A small binary glTF 2.0 writer for rigid-skinned and static meshes (numpy only).

Positions are written exactly as given. The caller owns the axis convention (see convert.py)."""
import json
import struct

import numpy as np

FLOAT, USHORT, UINT = 5126, 5123, 5125
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963


class Glb:
    def __init__(self, generator):
        self.generator = generator
        self.blob = bytearray()
        self.views = []
        self.accessors = []

    def accessor(self, array, kind, component, target=None, bounds=False):
        data = np.ascontiguousarray(array).tobytes()
        while len(self.blob) % 4:
            self.blob.append(0)
        view = dict(buffer=0, byteOffset=len(self.blob), byteLength=len(data))
        if target:
            view['target'] = target
        self.views.append(view)
        self.blob.extend(data)
        entry = dict(bufferView=len(self.views) - 1, componentType=component, count=len(array), type=kind)
        if bounds:
            entry['min'] = [float(v) for v in np.asarray(array).min(axis=0)]
            entry['max'] = [float(v) for v in np.asarray(array).max(axis=0)]
        self.accessors.append(entry)
        return len(self.accessors) - 1

    def primitive(self, material, position, normal, uv0, triangles, uv1=None, joints=None, weights=None):
        attributes = dict(POSITION=self.accessor(position.astype('<f4'), 'VEC3', FLOAT, ARRAY_BUFFER, True),
                          NORMAL=self.accessor(normal.astype('<f4'), 'VEC3', FLOAT, ARRAY_BUFFER),
                          TEXCOORD_0=self.accessor(uv0.astype('<f4'), 'VEC2', FLOAT, ARRAY_BUFFER))
        if uv1 is not None:
            attributes['TEXCOORD_1'] = self.accessor(uv1.astype('<f4'), 'VEC2', FLOAT, ARRAY_BUFFER)
        if joints is not None:
            attributes['JOINTS_0'] = self.accessor(joints.astype('<u2'), 'VEC4', USHORT, ARRAY_BUFFER)
            attributes['WEIGHTS_0'] = self.accessor(weights.astype('<f4'), 'VEC4', FLOAT, ARRAY_BUFFER)
        indices = self.accessor(np.asarray(triangles).astype('<u4').reshape(-1), 'SCALAR', UINT, ELEMENT_ARRAY_BUFFER)
        return dict(attributes=attributes, indices=indices, material=material, mode=4)

    def save(self, path, nodes, meshes, materials, scene_nodes, skins=None, scene_name='Scene'):
        while len(self.blob) % 4:
            self.blob.append(0)
        document = dict(asset=dict(version='2.0', generator=self.generator), scene=0,
                        scenes=[dict(name=scene_name, nodes=scene_nodes)], nodes=nodes, meshes=meshes,
                        materials=materials, accessors=self.accessors, bufferViews=self.views,
                        buffers=[dict(byteLength=len(self.blob))])
        if skins:
            document['skins'] = skins
        text = json.dumps(document, separators=(',', ':')).encode()
        text += b' ' * (-len(text) % 4)
        with open(path, 'wb') as f:
            f.write(struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(self.blob)))
            f.write(struct.pack('<I4s', len(text), b'JSON') + text)
            f.write(struct.pack('<I4s', len(self.blob), b'BIN\0') + bytes(self.blob))
