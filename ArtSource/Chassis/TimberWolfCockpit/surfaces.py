"""Translate the Timber Wolf cockpit MTL into the reference GLB and editable UE texture inputs."""
import hashlib
import io
from pathlib import Path
import struct
import zlib

import numpy as np
from PIL import Image

from DragonSlayer.convert import decode


def reference_png(pixels):
    """Keep Pillow's scanline filters and the approved classic-zlib IDAT stream on both Win64 and Linux."""
    buffer = io.BytesIO()
    pixels.save(buffer, format="PNG", compress_level=4)
    png = buffer.getvalue()
    # The two Pillow wheels select identical PNG filters. Their bundled compressors differ.
    idat = bytearray()
    offset = 8
    prefix_end = suffix_start = None
    while offset < len(png):
        length, kind = struct.unpack_from(">I4s", png, offset)
        end = offset + length + 12
        if kind == b"IDAT":
            if prefix_end is None:
                prefix_end = offset
            idat.extend(png[offset + 8:end - 4])
            suffix_start = end
        offset = end
    if prefix_end is None:
        raise ValueError("PNG has no image data")
    encoder = zlib.compressobj(level=4, wbits=15, memLevel=9, strategy=zlib.Z_FILTERED)
    compressed = encoder.compress(zlib.decompress(idat)) + encoder.flush()
    chunks = [png[:prefix_end]]
    for start in range(0, len(compressed), 65536):
        block = compressed[start:start + 65536]
        chunks.append(struct.pack(">I", len(block)) + b"IDAT" + block + struct.pack(">I", zlib.crc32(b"IDAT" + block)))
    chunks.append(png[suffix_start:])
    return b"".join(chunks)


class CabinSurfaces:
    def __init__(self, source, texture_index, read_member, writer, output):
        self.source = source
        self.index = texture_index
        self.read_member = read_member
        self.writer = writer
        self.output = output
        self.glb_images = []
        self.glb_textures = []
        self.glb_materials = []
        self.import_textures = []
        self.drawn = {}
        self.slot_indices = {}
        self.image_indices = {}

    def image(self, name, pixels, role="color"):
        if name in self.image_indices:
            return self.image_indices[name]

        data = reference_png(pixels)
        writer = self.writer
        writer.blob.extend(b"\0" * (-len(writer.blob) % 4))
        view = len(writer.views)
        writer.views.append(dict(buffer=0, byteOffset=len(writer.blob), byteLength=len(data)))
        writer.blob.extend(data)
        self.glb_images.append(dict(name=name, mimeType="image/png", bufferView=view))
        index = len(self.glb_textures)
        self.glb_textures.append(dict(sampler=0, source=len(self.glb_images) - 1))
        self.image_indices[name] = index

        label = name.replace("timberwolf_a_cockpit_standard_main", "main").replace("timberwolf_a_cockpit_standard", "shell")
        native_name = "T_TBR_" + label
        relative = Path("Textures", native_name + ".png")
        (self.output / relative).write_bytes(data)
        self.import_textures.append(dict(name=native_name, role=role, png=relative.as_posix(),
                                         pixels=list(pixels.size), sha256=hashlib.sha256(data).hexdigest()))
        return index

    def material(self, slot):
        if slot in self.slot_indices:
            return self.slot_indices[slot]
        source = self.source[slot]
        name = source["name"]
        source_maps = {}
        decoded = {}
        for role, path in source["maps"].items():
            if path.lower().endswith(".ui"):
                source_maps[role] = path
                continue
            entry = self.index.find(path)
            if entry is None:
                raise FileNotFoundError(f"{name}: missing donor {role} texture {path}")
            self.read_member(*entry)
            source_maps[role] = entry[1]
            if role in ("Diffuse", "Specular", "Bumpmap", "Detail"):
                decoded[role] = decode(entry)[0]

        extras = dict(source_slot=slot, source_shader=source["shader"], source_maps=source_maps)
        pbr = dict(metallicFactor=.12, roughnessFactor=.55)
        material = dict(name=name, pbrMetallicRoughness=pbr, extras=extras)
        if source["shader"].lower() == "glass":
            rgba = decoded["Diffuse"][""].convert("RGBA")
            dirt = np.asarray(decoded["Diffuse"]["_alpha"], dtype=float) / 255
            coverage = np.rint(255 * (.017 + .20 * dirt)).astype("uint8")
            rgba.putalpha(Image.fromarray(coverage))
            pbr.update(baseColorTexture={"index": self.image("glass_grime_and_coverage", rgba)},
                       baseColorFactor=[*source["tint"], 1.], metallicFactor=0., roughnessFactor=.18)
            material.update(doubleSided=True, alphaMode="BLEND")
            extras["preview"] = "Clear pane + native grime; source tint and reflection shader retained in material manifest."
        elif "Diffuse" not in decoded:
            pbr.update(baseColorFactor=[.014, .023, .024, 1.], metallicFactor=0., roughnessFactor=.38)
            extras["preview"] = "Inactive runtime monitor face; no monitor imagery fabricated."
        else:
            diffuse = decoded["Diffuse"][""]
            pbr.update(baseColorFactor=[*source["tint"], 1.],
                       baseColorTexture={"index": self.image(name + "_base", diffuse)})
            if "Specular" in decoded:
                specular = decoded["Specular"]
                index = self.image(name + "_specular", specular[""])
                material["extensions"] = {"KHR_materials_specular": {"specularColorTexture": {"index": index}}}
                if "_alpha" in specular:
                    gloss = np.asarray(specular["_alpha"], dtype=float) / 255.
                    roughness = np.rint(255 * np.clip(1. - gloss, .12, .94)).astype("uint8")
                    white = np.full_like(roughness, 255)
                    packed = Image.fromarray(np.stack([white, roughness, white], axis=-1))
                    pbr.update(roughnessFactor=1.,
                               metallicRoughnessTexture={"index": self.image(name + "_roughness", packed, "mask")})
            normal = decoded.get("Bumpmap") or decoded.get("Detail")
            if normal:
                material["normalTexture"] = {"index": self.image(name + "_normal", normal[""], "normal")}
            if "ALPHAGLOW" in source["features"] and "_alpha" in decoded["Diffuse"]:
                # The shared panel's lamp mask scales light in linear space.
                rgb = np.asarray(diffuse, dtype=float) / 255.
                mask = np.asarray(decoded["Diffuse"]["_alpha"], dtype=float)[:, :, None] / 255.
                linear = np.where(rgb <= .04045, rgb / 12.92, ((rgb + .055) / 1.055) ** 2.4) * mask
                srgb = np.where(linear <= .0031308, 12.92 * linear, 1.055 * linear ** (1 / 2.4) - .055)
                lamps = Image.fromarray(np.rint(srgb * 255).astype("uint8"))
                material["emissiveTexture"] = {"index": self.image(name + "_native_panel_lamps", lamps)}
                material["emissiveFactor"] = [1, 1, 1]

        index = len(self.glb_materials)
        self.slot_indices[slot] = index
        self.glb_materials.append(material)
        self.drawn[name] = dict(source_index=slot, shader=source["shader"], maps=source_maps,
                                tint=source["tint"], features=source["features"], triangles=0)
        return index
