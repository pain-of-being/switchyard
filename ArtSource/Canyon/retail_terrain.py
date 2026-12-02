"""Convert a local Canyon Network installation for Scripts/ImportRetailCanyon.py.

Run with Python, Pillow and NumPy, passing the MWO Game directory.
All generated data goes under Saved. World metres are north, east, up relative
to MWO (2048, 2048, 180). The glTF writer converts those axes for Unreal.
"""
import argparse
from collections import defaultdict
import hashlib
from io import BytesIO
import json
import math
from pathlib import Path
import struct
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np
from PIL import Image
from terrain_gltf import TerrainGlb

ROOT = Path(__file__).resolve().parents[2]
RETAIL_FOLDER = "RetailCanyonPort"
CLASSIC_FOLDER = "ClassicCanyon2017"
CLASSIC_LEVEL_HASH = "d015fa54f2c7b414ab320047d1591f007a1647679929cb115da252a958320895"
SIDE = 64
UNITS = 32
GRID = SIDE * UNITS + 1
ORIGIN = np.array([2048., 2048., 180.])


def sectors(data):
    version, _, _, _, size, dimension, unit, width, count = struct.unpack_from("<4B5I", data)
    if (version, size, dimension, unit, width, count) != (24, len(data), 2048, 2, 64, 64):
        raise ValueError("Unrecognized Canyon terrain header")
    cursor = 36 + 336 * struct.unpack_from("<I", data, 32)[0]
    for _ in range(2):  # model paths, material paths
        cursor += 4 + 256 * struct.unpack_from("<I", data, cursor)[0]
    found = {}
    for _ in range((4**7 - 1) // 3):
        ver, holes, east, north, _, right, top, _, base, _, n, colors = struct.unpack_from("<HH8f2i", data, cursor)
        if ver != 7 or holes or right-east != top-north or not 0 <= colors <= 16:
            raise ValueError(f"Unexpected terrain node at {cursor}")
        cursor += 44
        raw = np.frombuffer(data, dtype="<u2", count=n*n, offset=cursor).reshape(n,n)
        cursor += (n*n*2 + 3) // 4 * 4 + 20
        ids = data[cursor:cursor+colors]
        cursor += (colors + 3) // 4 * 4
        if n:
            if right-east != 64 or n not in (3,5,9,17,33):
                raise ValueError("Unexpected terrain leaf")
            used = np.unique(raw[:-1,:-1] & 15)
            if len(used) > len(ids):
                raise ValueError("Surface palette truncated")
            palette = np.zeros(16, dtype=np.uint8)
            palette[used] = list(ids[:len(used)])
            found[int(east)//64, int(north)//64] = (
                base + .05 * (raw >> 4).astype(np.float32), palette[raw[:-1,:-1] & 15])
    if len(found) != SIDE**2:
        raise ValueError("Incomplete terrain")
    return found,cursor


def export_water(data,start,mission,destination,game=None):
    # The level stores water patch vertices and its physics polygon separately.
    # Keep visible patches on the playable map; the long off-map river strips
    # belong to the environment outside the combat boundary.
    bound=next(e for e in mission.findall("./Objects/Entity") if e.get("Name")=="Shape1")
    offset=np.fromstring(bound.get("Pos"),sep=",")[:2]
    ring=np.array([np.fromstring(p.get("Pos"),sep=",")[:2]+offset for p in bound.findall("./Area/Points/Point")])
    low,high=ring.min(axis=0),ring.max(axis=0)
    points=[]; triangles=[]; groups=[]
    finishes={}
    if game is not None:
        from retail_scenery import asset_tables
        from retail_materials import Library
        _,material_names=asset_tables(data)
        library=Library(game)

    def water_slot(at):
        if game is None: return 0
        material=material_names[struct.unpack_from("<i",data,at+56)[0]].lower()+".mtl"
        fog=struct.unpack_from("<3f",data,at+64)
        key=(material,fog)
        if key not in finishes:
            archive,path=library.files[material]
            m=ET.fromstring(archive.read(path))
            finishes[key]={"slot":len(finishes),"material":path,"color":fog,
                           "specular":[float(v) for v in m.get("Specular").split(",")],
                           "shininess":float(m.get("Shininess"))}
        return finishes[key]["slot"]
    def valid_header(at,end):
        if at+44>end: return False
        kind=struct.unpack_from("<I",data,at)[0]
        if not 1<=kind<=30 or struct.unpack_from("<I",data,at+40)[0]!=0: return False
        box=struct.unpack_from("<6f",data,at+4)
        return all(math.isfinite(c) and abs(c)<200000 for c in box) and all(box[i]<=box[i+3] for i in range(3))
    def read_node(at):
        ver,children=struct.unpack_from("<HH",data,at)
        if ver!=4: raise ValueError("Unknown scene node")
        pos=at+32
        end=pos+struct.unpack_from("<I",data,at+28)[0]
        while pos<end:
            kind=struct.unpack_from("<I",data,pos)[0]
            if kind==9:
                count=struct.unpack_from("<I",data,pos+108)[0]
                physics=struct.unpack_from("<I",data,pos+120)[0]
                src=np.frombuffer(data,dtype="<f4",offset=pos+124,count=count*3).reshape(-1,3)
                size=124+12*(count+physics)
                if np.all(src[:,:2].max(axis=0)>=low) and np.all(src[:,:2].min(axis=0)<=high):
                    up=struct.unpack_from("<4f",data,pos+76)
                    verts=src.copy()
                    verts[:,2]=-(up[0]*verts[:,0]+up[1]*verts[:,1]+up[3])/up[2]
                    first=len(points)
                    points.extend((verts-ORIGIN)[:,[1,0,2]])
                    volume=struct.unpack_from("<I",data,pos+44)[0]&0xffff
                    before=len(triangles)
                    if volume==3 and count==4:
                        triangles.extend([(first,first+1,first+2),(first+2,first+1,first+3)])
                    else:
                        triangles.extend((first,first+i,first+i+1) for i in range(1,count-1))
                    groups.extend([water_slot(pos)]*(len(triangles)-before))
            else:
                size={1:104,2:64,7:120,12:72}.get(kind)
                if size is None:
                    size=44
                    while pos+size<end and not valid_header(pos+size,end): size+=4
            pos+=size
        if pos!=end: raise ValueError("Incomplete scene record")
        for bit in range(8):
            if children&(1<<bit): pos=read_node(pos)
        return pos
    if read_node(start)!=len(data) or not points: raise ValueError("Incomplete water survey")
    p=np.asarray(points); t=np.asarray(triangles)
    inverted=np.cross(p[t[:,1]]-p[t[:,0]],p[t[:,2]]-p[t[:,0]])[:,2]<0
    t[inverted]=t[inverted][:,[0,2,1]]
    if destination is None:
        return p[t]  # The audio importer samples the same wetted surface without making another mesh.
    slots={f"Water{spec['slot']:02d}":spec for spec in finishes.values()}
    g=TerrainGlb([{"name":slot} for slot in slots] if slots else [{"name":"Pool"}])
    if slots:
        (destination/"WaterMaterials.json").write_text(json.dumps(slots,indent=2)+"\n")
    g.mesh("CN_SurfaceWater",p,t,groups,np.tile([0.,0.,1.],(len(p),1)))
    g.save(destination/"SurfaceWater.glb")


def height_grid(leaves):
    height = np.empty((GRID, GRID), dtype=np.float32)
    # A shared edge takes the samples of its more detailed sector.
    for (east,north),(h,_) in sorted(leaves.items(), key=lambda entry: len(entry[1][0])):
        q = np.linspace(0, len(h)-1, UNITS+1)
        lo = np.minimum(q.astype(int), len(h)-2)
        mix = q-lo
        rows = h[lo]*(1-mix[:,None]) + h[lo+1]*mix[:,None]
        values = rows[:,lo]*(1-mix) + rows[:,lo+1]*mix
        height[north*UNITS:north*UNITS+UNITS+1, east*UNITS:east*UNITS+UNITS+1] = values.T
    return height


def sector_faces(east,north,leaves):
    h,types = leaves[east,north]
    cells = len(h)-1
    step = UNITS // cells
    def adjacent_step(key):
        return min(step, UNITS // (len(leaves[key][0])-1)) if key in leaves else step
    west,up,right,down = [adjacent_step(k) for k in [(east-1,north),(east,north+1),(east+1,north),(east,north-1)]]
    x,y = np.meshgrid(east*UNITS+np.arange(cells)*step, north*UNITS+np.arange(cells)*step)
    lower = y*GRID+x
    regular = np.ones_like(lower,dtype=bool)
    if west<step: regular[:,0]=False
    if right<step: regular[:,-1]=False
    if down<step: regular[0,:]=False
    if up<step: regular[-1,:]=False
    a=lower[regular]; b=a+step*GRID; c=b+step; d=a+step
    indices=[np.column_stack((a,b,c)),np.column_stack((a,c,d))]
    surface=[types.T[regular],types.T[regular]]
    # A finer adjacent sector contributes the extra edge vertices. A fan joins
    # those vertices to the interior without a T-junction or collision gap.
    extra=[]; extra_types=[]
    for row,col in zip(*np.where(~regular)):
        a=int(lower[row,col]); b=a+step*GRID; c=b+step; d=a+step
        sides=[(a, GRID, west if col==0 else step),
               (b, 1, up if row==cells-1 else step),
               (c,-GRID, right if col==cells-1 else step),
               (d,-1, down if row==0 else step)]
        edge=[start+i*axis for start,axis,spacing in sides for i in range(0,step,spacing)]
        center=a+(step//2)*(GRID+1)
        extra.extend((center,v,w) for v,w in zip(edge,edge[1:]+edge[:1]))
        extra_types.extend([types[col,row]]*len(edge))
    if extra:
        indices.append(np.asarray(extra)); surface.append(np.asarray(extra_types))
    return np.concatenate(indices),np.concatenate(surface)


def export_ground(leaves,height,destination):
    dn,de=np.gradient(height,2.)
    total=0
    for band in range(8):
        glb=TerrainGlb([{"name":f"Layer{i:02}"} for i in range(15)])
        for block in range(8):
            chunks=[sector_faces(e,n,leaves) for n in range(band*8,band*8+8) for e in range(block*8,block*8+8)]
            packed=np.concatenate([v[0] for v in chunks])
            unique,t=np.unique(packed.ravel(),return_inverse=True)
            n,e=np.divmod(unique,GRID)
            vertices=np.column_stack((n*2.-ORIGIN[1],e*2.-ORIGIN[0],height[n,e]-ORIGIN[2]))
            normals=np.column_stack((-dn[n,e],-de[n,e],np.ones(len(n))))
            normals/=np.linalg.norm(normals,axis=1,keepdims=True)
            glb.mesh(f"CN_Ground_{band}_{block}",vertices,t.reshape(-1,3),np.concatenate([v[1] for v in chunks]),normals)
            total+=len(packed)
        glb.save(destination/f"Terrain{band}.glb")
    return total


def write_textures(level,game_files,textures,destination):
    raw_map=game_files.read("Levels/canyonnetwork/canyonnetwork.dds")
    chart=Image.open(BytesIO(raw_map)).convert("RGB").transpose(Image.Transpose.ROTATE_90)
    chart.save(destination/"T_RetailChart.png")
    ctc=level.read("terrain/cover.ctc")
    if ctc[:4]!=b"CRY\0" or struct.unpack_from("<H",ctc,6)[0]!=9:
        raise ValueError("Unsupported terrain cover")
    count=struct.unpack_from("<H",ctc,40)[0]
    entries=iter(struct.unpack_from(f"<{count}h",ctc,42))
    begin=42+2*count
    header=bytearray(raw_map[:128])
    header[84:88]=b"DXT5"
    struct.pack_into("<II",header,12,256,256)
    struct.pack_into("<I",header,20,65536)
    struct.pack_into("<I",header,28,1)
    cover=Image.new("RGB",(4096,4096))
    def read(u,v,span):
        index=next(entries)
        if index<0: return
        if span==256:
            at=begin+index*2*65536
            tile=Image.open(BytesIO(header+ctc[at:at+65536])).convert("RGB")
            cover.paste(tile,(u,v))
        size=span//2
        for dx,dy in ((0,0),(0,size),(size,0),(size,size)):
            read(u+dx,v+dy,size)
    read(0,0,4096)
    if next(entries,None) is not None: raise ValueError("Unused terrain cover entries")
    cover.transpose(Image.Transpose.ROTATE_90).save(destination/"T_RetailCover.png")
    materials={p.lower():p for p in game_files.namelist()}
    sources={p.lower():p for p in textures.namelist()}
    layers={}
    for layer in ET.fromstring(level.read("leveldata.xml")).find("SurfaceTypes"):
        idx=int(layer.get("SurfaceTypeID"))
        mat=ET.fromstring(game_files.read(materials[layer.get("Name").lower()+".mtl"]))
        sub=mat.find("./SubMaterials/Material[@Name='z']")
        mat=sub if sub is not None else mat
        diffuse=mat.find("./Textures/Texture[@Map='Diffuse']")
        path=str(Path(diffuse.get("File")).with_suffix(".dds")).replace("\\","/").lower()
        im=Image.open(BytesIO(textures.read(sources[path]))).convert("RGB")
        im.thumbnail((1024,1024))
        im.save(destination/f"T_RetailLayer{idx:02}.png")
        mean=np.array(im.resize((32,32))).mean(axis=(0,1))/255.
        scale=diffuse.find("TexMod")
        layers[f"Layer{idx:02}"]={"u":float(scale.get("TileU","1")),"v":float(scale.get("TileV","1")),
                                  "mean":mean.tolist()}
    return layers


def site_data(level,game_files,height,classic=False):
    sites={}
    def add(name,pos,yaw=0.):
        sites[name]={"location":np.round((np.asarray(pos)-ORIGIN)[[1,0,2]]*100.,3).tolist(),"yaw":round(yaw,5)}
    def elevation(east,north):
        gx,gy=east/2,north/2
        i,j=int(gx),int(gy)
        u,v=gx-i,gy-j
        return (1-v)*((1-u)*height[j,i]+u*height[j,i+1])+v*((1-u)*height[j+1,i]+u*height[j+1,i+1])
    mission=ET.fromstring(level.read("mission_mission0.xml"))
    slots=defaultdict(list)
    for obj in mission.findall("./Objects/Entity"):
        kind=obj.get("EntityClass"); mode=obj.get("Layer"); name=obj.get("Name")
        if kind not in ("MechSpawner","MWCapturePoint","MWOSpawnPoint"): continue
        pos=list(map(float,obj.get("Pos").split(",")))
        w,x,y,z=map(float,obj.get("Rotate","1,0,0,0").split(","))
        yaw=math.degrees(math.atan2(2*(x*y-w*z),1-2*(x*x+z*z)))
        if kind=="MechSpawner" and mode=="traininggrounds":
            add(name.replace("MechSpawner","TrainingTarget"),pos,yaw)
            if name=="MechSpawner6":
                e,n=pos[:2]
                add("BridgeGround",(e,n,elevation(e,n)))
        elif kind=="MWCapturePoint" and mode=="conquest":
            add(obj.find("Properties").get("sName"),pos,yaw)
        elif kind=="MWOSpawnPoint":
            if mode=="traininggrounds":
                add("TrainingStart",pos,yaw)
                add("PilotStart",pos,yaw)
            else:
                props=obj.find("Properties")
                team="AB"[int(props.get("teamId"))]
                lance=("Alpha","Bravo","Charlie")[int(props.get("lanceId"))]
                slots[f"Drop_{mode.title()}_{team}_{lance}"].append((int(obj.get("EntityId")),pos,yaw))
    for group,entries in slots.items():
        for i,(_,pos,yaw) in enumerate(sorted(entries),1):
            add(f"{group}_{i}",pos,yaw)
    meta=ET.fromstring(game_files.read("Levels/canyonnetwork/canyonnetwork.xml")).find("MiniMap")
    add("ChartSW",(float(meta.get("startX")),float(meta.get("startY")),0))
    add("ChartNE",(float(meta.get("endX")),float(meta.get("endY")),400))
    if classic:
        # Measured intersections with the October 2017 mid_a physics mesh at the western span.
        east,north=1239.80,2320.41
        add("ClassicSpanDeck",(east,north,227.46))
        add("ClassicSpanUnderside",(east,north,221.18))
        add("ClassicSpanGround",(east,north,elevation(east,north)))
    if len(slots)!=32 or sum(k.startswith("TrainingTarget") for k in sites)!=8 or "Theta" not in sites:
        raise ValueError("Incomplete drop or objective survey")
    return sites


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game",type=Path,help="MWO Game folder containing GameData.pak")
    ap.add_argument("--classic-2017",action="store_true",help="Import the 19 October 2017 Canyon into its own level")
    passes=ap.add_mutually_exclusive_group()
    passes.add_argument("--water-only",action="store_true")
    passes.add_argument("--terrain-only",action="store_true")
    args=ap.parse_args()
    g=args.game
    output=ROOT/"Saved"/(CLASSIC_FOLDER if args.classic_2017 else RETAIL_FOLDER)
    ground=output/"Ground"
    ground.mkdir(parents=True,exist_ok=True)
    level_path=g/"Levels/canyonnetwork/level.pak"
    with level_path.open("rb") as stream:
        level_hash=hashlib.file_digest(stream,"sha256").hexdigest()
    if args.classic_2017 and level_hash!=CLASSIC_LEVEL_HASH:
        raise ValueError("The selected level does not match the October 2017 release")
    with ZipFile(level_path) as level, ZipFile(g/"GameData.pak") as game_files, ZipFile(g/"Textures.pak") as textures:
        data=level.read("terrain/terrain.dat")
        leaves,objects=sectors(data)
        export_water(data,objects,ET.fromstring(level.read("mission_mission0.xml")),ground,g if args.classic_2017 else None)
        if args.water_only: return
        height=height_grid(leaves)
        layers=write_textures(level,game_files,textures,ground)
        sites=site_data(level,game_files,height,args.classic_2017)
        total=export_ground(leaves,height,ground)
    survey={"level_sha256":level_hash,"sites":sites,"layers":layers,"triangles":total}
    (ground/"Survey.json").write_text(json.dumps(survey,indent=2)+"\n")
    print(f"Wrote {total:,} terrain triangles, {len(layers)} surface layers and {len(sites)} map locations to {ground}")
    if not args.terrain_only:
        import retail_scenery
        import retail_materials
        import retail_dressing
        retail_scenery.convert(g,output/"Scenery",objects)
        retail_materials.convert(g,output/"TexturedScenery",objects)
        retail_dressing.convert(g,output/"MissionScenery",objects)
        if args.classic_2017:
            import classic_breakable_flora
            classic_breakable_flora.bake(g)
            import retail_environment
            retail_environment.export(g,output/"Environment")


if __name__=="__main__":
    main()
