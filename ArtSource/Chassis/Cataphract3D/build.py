"""Build the original gray CTF study GLB, optional editable Blender rig and local native hit data."""
from collections import defaultdict
from pathlib import Path
import argparse
import json
import sys

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
ASSET = "SK_Cataphract3D"
sys.path.insert(0, str(HERE.parent / "DragonSlayer"))
from geometry import FINISH, linear
from gltfwrite import Glb

BLENDER = np.array([[0,1,0],[-1,0,0],[0,0,1]], dtype=float)
ROOT_ROT = np.array([[1,0,0],[0,0,1],[0,-1,0]],dtype=float)


def rotation(joint):
    native = np.array(joint.get("helper_rotation", np.eye(3)))
    return BLENDER @ native @ BLENDER.T


def quaternion(m):
    # All CTF muzzle helpers are within 12 degrees of the stock forward basis.
    d = 2 * np.sqrt(np.trace(m)+1)
    return [(m[2,1]-m[1,2])/d,(m[0,2]-m[2,0])/d,(m[1,0]-m[0,1])/d,d/4]


def write_glb(parts, joints, path, *, finishes=FINISH, asset=ASSET, rig_name="Cataphract3D",
              label="Cataphract 3D", description="Switchyard Cataphract field refit"):
    writer = Glb(description)
    names = list(joints)
    slots = defaultdict(lambda: dict(pos=[], norm=[], tri=[], uv=[], ids=[], regions=[]))
    for part in parts:
        for face in part.faces:
            slot = slots[face.finish]
            first = len(slot["pos"])
            # Distinct polygon corners keep lip/paint creases and rolled normals.
            slot["pos"].extend(face.points[:,[1,2,0]])
            slot["norm"].extend(face.normals[:,[1,2,0]])
            slot["ids"].extend([names.index(part.bone)]*len(face.points))
            slot["regions"].extend([[part.region/7,.5]]*len(face.points))
            axis = np.argmax(np.abs(np.mean(face.normals,axis=0)))
            uv = getattr(face, "uv", None)
            slot["uv"].extend(uv if uv is not None else np.delete(face.points,axis,axis=1)*.2)
            slot["tri"].extend([[first, first+i, first+i+1] for i in range(1,len(face.points)-1)])
    mats, prim = [], []
    for finish, (swatch, metal, rough, *emission) in finishes.items():
        b=slots[finish]
        count=len(b["pos"])
        ids=np.zeros((count,4),dtype="<u2")
        ids[:,0]=b["ids"]
        weights=np.zeros((count,4),dtype="<f4")
        weights[:,0]=1
        prim.append(writer.primitive(len(mats),np.array(b["pos"]),np.array(b["norm"]),np.array(b["uv"]),
                                    np.array(b["tri"]),np.array(b["regions"]),ids,weights))
        rgb = linear(swatch)
        material = dict(name=finish,pbrMetallicRoughness=dict(baseColorFactor=[*rgb,1],
                        metallicFactor=metal,roughnessFactor=rough))
        if emission:
            material["emissiveFactor"] = [channel*emission[0] for channel in rgb]
        mats.append(material)
    nodes=[dict(name=rig_name,children=[1,2]),dict(name=asset,mesh=0,skin=0)]
    inverse=[]
    for name,joint in joints.items():
        node=dict(name=name)
        pos=np.array(joint["cm"])
        parent=joint["parent"]
        if parent:
            delta=(pos-joints[parent]["cm"])*.01
            node["translation"]=(delta*[1,-1,1]).tolist()
            if "helper_rotation" in joint:
                node["rotation"]=quaternion(rotation(joint))
        else:
            node["rotation"]=[-2**-.5,0,0,2**-.5]
        children=[2+i for i,other in enumerate(joints.values()) if other["parent"]==name]
        if children:
            node["children"]=children
        nodes.append(node)
        rest=np.eye(4)
        rest[:3,:3]=ROOT_ROT@rotation(joint)
        rest[:3,3]=pos[[0,2,1]]*.01
        inverse.append(np.linalg.inv(rest).T.ravel())
    ibm=writer.accessor(np.array(inverse,dtype="<f4"),"MAT4",5126)
    skin=dict(name=rig_name,inverseBindMatrices=ibm,joints=list(range(2,len(names)+2)))
    writer.save(path,nodes,[dict(name=asset,primitives=prim)],mats,[0],[skin],label)
    return sum(len(b["tri"]) for b in slots.values())


def write_blend(parts, joints, path, *, finishes=FINISH, label="CTF-3D"):
    import bpy
    from mathutils import Vector

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene=bpy.context.scene
    scene.unit_settings.system="METRIC"
    armature=bpy.data.armatures.new(label+" bind pivots")
    rig=bpy.data.objects.new(label+" control rig",armature)
    scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active=rig
    rig.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    for name,joint in joints.items():
        bone=armature.edit_bones.new(name)
        head=np.array(joint["cm"])*[.01,-.01,.01]
        basis=rotation(joint)
        bone.head=head
        bone.tail=head+.24*basis[:,1]
        bone.align_roll(Vector(basis[:,2]))
        if joint["parent"]:
            bone.parent=armature.edit_bones[joint["parent"]]
    bpy.ops.object.mode_set(mode="OBJECT")
    armature.display_type="STICK"
    materials={}
    for name,(swatch,metal,rough,*emission) in finishes.items():
        char=bpy.data.materials.new(name)
        char.diffuse_color=(*linear(swatch),1)
        char.use_nodes=True
        bsdf=char.node_tree.nodes.get("Principled BSDF")
        bsdf.inputs["Base Color"].default_value=char.diffuse_color
        bsdf.inputs["Metallic"].default_value=metal
        bsdf.inputs["Roughness"].default_value=rough
        if emission:
            bsdf.inputs["Emission Color"].default_value=char.diffuse_color
            bsdf.inputs["Emission Strength"].default_value=emission[0]
        materials[name]=char
    collections={}
    for part in parts:
        if part.bone not in collections:
            collections[part.bone]=bpy.data.collections.new(part.bone+" castings")
            scene.collection.children.link(collections[part.bone])
        mesh=bpy.data.meshes.new(part.name)
        obj=bpy.data.objects.new(part.name,mesh)
        collections[part.bone].objects.link(obj)
        vertices, indices, loop_normals, finishes=[],[],[],[]
        # Shared topology within each casting makes section-ring editing practical.
        indices_by_position={}
        for face in part.faces:
            ids=[]
            for vertex in face.points:
                pos=tuple((BLENDER@vertex).round(8))
                if pos not in indices_by_position:
                    indices_by_position[pos]=len(vertices)
                    vertices.append(pos)
                ids.append(indices_by_position[pos])
            indices.append(ids)
            loop_normals.extend(face.normals@BLENDER.T)
            if face.finish not in finishes:
                finishes.append(face.finish)
        mesh.from_pydata(vertices,[],indices)
        for name in finishes:
            mesh.materials.append(materials[name])
        region_uv=mesh.uv_layers.new(name="Surface UV")
        damage_uv=mesh.uv_layers.new(name="Damage region")
        for poly,face in zip(mesh.polygons,part.faces):
            poly.material_index=finishes.index(face.finish)
            poly.use_smooth=True
            axis=np.argmax(np.abs(np.mean(face.normals,axis=0)))
            uv = getattr(face, "uv", None)
            for corner,(index,pt) in enumerate(zip(poly.loop_indices,face.points)):
                region_uv.data[index].uv=(uv[corner,0], 1-uv[corner,1]) if uv is not None else np.delete(pt,axis)*.2
                damage_uv.data[index].uv=(part.region/7,.5)
        mesh.normals_split_custom_set(loop_normals)
        mesh.update()
        group=obj.vertex_groups.new(name=part.bone)
        group.add(list(range(len(vertices))),1.0,"REPLACE")
        obj.parent=rig
        mod=obj.modifiers.new("Rigid CTF bind","ARMATURE")
        mod.object=rig
    for area in bpy.context.screen.areas:
        if area.type=="VIEW_3D":
            space=area.spaces.active
            space.shading.color_type="MATERIAL"
            space.overlay.show_overlays=False
            space.region_3d.view_rotation=Vector((.94,-.40,.14)).to_track_quat("Z","Y")
            space.region_3d.view_distance=28
            space.region_3d.view_location=(0,0,7.6)
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.wm.save_as_mainfile(filepath=str(path),compress=True)


def main():
    from donor import chassis, read
    from model import build

    arg=argparse.ArgumentParser(description=__doc__)
    arg.add_argument("game",type=Path)
    arg.add_argument("--blend",action="store_true",help="Also save the editable source rig (requires bpy)")
    args=arg.parse_args()
    donor=read(args.game)
    parts=build(donor["joints"])
    for part in parts:
        if not part.use_as_hit_proxy:
            continue
        triangles = [face.points[[0,i,i+1]] for face in part.faces for i in range(1,len(face.points)-1)]
        vertices, indices = np.unique(np.concatenate(triangles, axis=0), axis=0, return_inverse=True)
        donor["pieces"].append(dict(source=part.name, bone=part.bone, surface="left_arm",
                                   region=part.region, rear=False, vertices=chassis(vertices).round(5).tolist(),
                                   indices=indices.tolist()))
        donor["counts"]["shield_triangles"] = len(triangles)
    tri=write_glb(parts,donor["joints"],HERE/(ASSET+".glb"))
    if args.blend:
        write_blend(parts,donor["joints"],HERE/(ASSET+".blend"))
    out=ROOT/"Saved/CataphractStudy"
    out.mkdir(parents=True,exist_ok=True)
    donor["visual_triangles"]=tri
    donor["finishes"]=FINISH
    donor["visual_parts"]=len(parts)
    (out/"Cataphract3D.json").write_text(json.dumps(donor,separators=(",",":"))+"\n")
    print(f"{len(parts)} original parts, {tri} visual triangles, {len(donor['joints'])} bones, {donor['counts']}")


if __name__=="__main__":
    main()
