"""Bake the generated Siltbreak survey, full-resolution Landscape and solid ceilings in UE 5.8."""
from array import array
import binascii
import json
import math
from pathlib import Path
import struct
import sys
import zlib

import unreal as ue

ROOT = Path(__file__).resolve().parents[1]
GENERATED = ROOT / "ArtSource" / "SiltbreakCanyon" / "Generated"
FOLDER = "/Game/Switchyard/Siltbreak"
LEVEL = "/Game/Switchyard/Maps/SiltbreakCanyon"
SIDE = 2017
HALF = 1008
TAG = "SiltbreakGenerated"
sys.path.insert(0, str(ROOT / "Scripts"))


def height_at(raw, xy):
    c, r = max(0., min(SIDE-1., HALF+xy[0])), max(0., min(SIDE-1., HALF-xy[1]))
    ci, ri = min(SIDE-2, int(c)), min(SIDE-2, int(r))
    u, v = c-ci, r-ri
    i = ri*SIDE+ci
    return (raw[i]*(1-max(u,v)) + raw[i+SIDE]*max(v-u,0) +
            raw[i+1]*max(u-v,0) + raw[i+SIDE+1]*min(u,v)) * (150. / 65535.)


def world_point(raw, xy):
    return ue.Vector(100*xy[1], 100*xy[0], 100*height_at(raw, xy))


def import_chart(raw):
    # Pure stdlib so the stock UE Python installation can rebuild the in-game display.
    size = 768
    rows = bytearray()
    for j in range(size):
        rows.append(0)
        r = min(SIDE-2, max(1, round(j*(SIDE-1)/(size-1))))
        for i in range(size):
            c = min(SIDE-2, max(1, round(i*(SIDE-1)/(size-1))))
            k = r*SIDE+c
            z = raw[k]*150./65535
            dx = (raw[k+1]-raw[k-1])*75./65535
            dy = (raw[k-SIDE]-raw[k+SIDE])*75./65535
            sun = (0.49*dx-0.48*dy+0.73) / math.sqrt(1+dx*dx+dy*dy)
            light = 0.62+0.48*max(-0.5, sun)
            mix = min(1., max(0., (z-13)/95.))
            color = [104+68*mix, 121+21*mix, 106-4*mix]
            rows.extend(min(255,max(0,round(ch*light))) for ch in color)

    def chunk(key,data):
        crc = binascii.crc32(key+data) & 0xffffffff
        return struct.pack(">I",len(data))+key+data+struct.pack(">I",crc)
    scratch=ROOT/"Saved"/"SiltbreakImport"
    scratch.mkdir(parents=True,exist_ok=True)
    png=scratch/"T_SiltbreakRelief.png"
    png.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",size,size,8,2,0,0,0))+
                    chunk(b"IDAT",zlib.compress(rows,6))+chunk(b"IEND",b""))
    task=ue.AssetImportTask()
    task.filename=str(png)
    task.destination_path=FOLDER
    task.automated=True
    task.replace_existing=True
    task.save=True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    chart=ue.EditorAssetLibrary.load_asset(FOLDER+"/T_SiltbreakRelief")
    if not isinstance(chart,ue.Texture2D):
        raise RuntimeError("Radar terrain chart import failed")
    chart.set_editor_property("compression_settings",ue.TextureCompressionSettings.TC_EDITOR_ICON)
    chart.set_editor_property("lod_group",ue.TextureGroup.TEXTUREGROUP_UI)
    ue.EditorAssetLibrary.save_loaded_asset(chart,False)
    return chart


def deployment_lookahead(points, distance_m=150.):
    """Face the first traversable heading when the pilot loads in."""
    for a,b in zip(points, points[1:]):
        length=math.dist(a,b)
        if length>=distance_m and length:
            return [v+(w-v)*distance_m/length for v,w in zip(a,b)]
        distance_m-=length
    return points[-1]

def sample_walk(points, stride_m=5.):
    for a,b in zip(points,points[1:]):
        segments=max(1,math.ceil(math.dist(a,b)/stride_m))
        for i in range(segments):
            yield [a[0]+(b[0]-a[0])*i/segments,a[1]+(b[1]-a[1])*i/segments]
    if points:
        yield points[-1]


def inside_roof(bounds,xy,inset=0.):
    x0,y0,x1,y1=bounds
    return x0+inset<=xy[0]<=x1-inset and y0+inset<=xy[1]<=y1-inset


def audit_points(raw,layout):
    decks={r['id']:r for r in layout.get('bridges_overhangs',[])}
    walks=[]
    paths=list(layout.get('playtest_traverses',[]))
    for deck in decks.values():
        if deck.get('walkable_deck') and deck.get('upper_path_xy'):
            paths.append(dict(polyline=deck['upper_path_xy'],over_deck_ids=[deck['id']]))
        if deck.get('lower_path_xy'):
            paths.append(dict(polyline=deck['lower_path_xy']))
    for route in paths:
        above=[decks[k] for k in route.get('over_deck_ids',[])]
        for p in sample_walk(route['polyline']):
            site=world_point(raw,p)
            for deck in above:
                if inside_roof(deck['bounds_xy'],p):
                    site.z=max(site.z,100*deck['top_m'])
            walks.append(site)
    routes={f['id']:f['polyline'] for key in ('lanes','connectors') for f in layout[key]}
    soffits=[]
    tops=[]
    for deck in decks.values():
        bounds=deck['bounds_xy']
        mid=[(bounds[0]+bounds[2])*.5,(bounds[1]+bounds[3])*.5]
        path=deck.get('lower_path_xy') or routes.get(deck.get('route_id'),[])
        candidates=list(sample_walk(path,2.))
        if deck.get('underpass_xy'):
            candidates.append(deck['underpass_xy'])
        candidates.append(mid)
        passage=[p for p in candidates if inside_roof(bounds,p,3.) and
                 height_at(raw,p)+14.38 < deck['bottom_m']]
        if not passage:raise ValueError('No standing passage under '+deck['id'])
        xy=min(passage,key=lambda p:math.dist(p,mid))
        soffits.append(ue.Vector(100*xy[1],100*xy[0],100*deck['bottom_m']))
        tops.append(ue.Vector(100*xy[1],100*xy[0],100*deck['top_m']))
    return walks,soffits,tops


def camera_sites(raw,layout):
    # Camera coordinates are terrain-relative, so each revision uses its own horizon.
    f=layout.get('water_pools') or [{'xy':[-61,559]}]
    px,py=f[0]['xy']
    positions={
        'overview':dict(xy=[-480,-638],aim_xy=[100,250],eye_m=365.,target_above_m=5.),
        'riverbank':dict(xy=[px-3,py+21],aim_xy=[px+22,py-62],eye_m=4.5,
                         target_above_m=height_at(raw,[px-3,py+21])+1.4-height_at(raw,[px+22,py-62])),
        'upland':dict(xy=[-331,435],aim_xy=[-31,435],eye_m=12.29,
                      target_above_m=height_at(raw,[-331,435])-4.2-height_at(raw,[-31,435])),
    }
    rail=next((r for r in layout['bridges_overhangs'] if 'trestle' in r['name'].lower()),None)
    if rail:
        x,y=rail['xy']
        positions['crossing']=dict(xy=[x+24,y+128],aim_xy=[x,y],eye_m=5.2,
                                   target_above_m=rail['bottom_m']-1.-height_at(raw,rail['xy']))
    arch=next((r for r in layout['bridges_overhangs'] if 'arch' in r['name'].lower()),None)
    if arch and len(arch.get('lower_path_xy',[]))>1:
        path=arch['lower_path_xy']
        xy=arch.get('underpass_xy',arch['xy'])
        shore=path[0]
        dx,dy=shore[0]-xy[0],shore[1]-xy[1]
        span=max(1.,math.hypot(dx,dy))
        camera=[xy[0]+(dx*78+dy*11)/span,xy[1]+(dy*78-dx*11)/span]
        positions['arch']=dict(xy=camera,aim_xy=xy,eye_m=6.8,
                               target_above_m=(arch['bottom_m']-height_at(raw,xy))*.76)
    positions.update(layout.get('playtest_views',{}))
    if layout.get('river_reaches') and 'riverpilot' not in positions:
        v=dict(positions['riverbank'])
        dh=12.29-v.get('eye_m',4.)
        v['eye_m']=12.29;v['target_above_m']=v.get('target_above_m',8.)+dh-6.
        positions['riverpilot']=v
    sites={}
    for key,view in positions.items():
        eye=world_point(raw,view['xy'])+ue.Vector(0,0,100*view.get('eye_m',12.29))
        target=world_point(raw,view['aim_xy'])+ue.Vector(0,0,100*view.get('target_above_m',8.8))
        sites['Camera_'+key]=eye
        sites['Aim_'+key]=target
    return sites


def configure_arena(arena, raw, layout):
    south, north = sorted(layout["spawns"],key=lambda s:s["xy"][1])
    path=next(r["polyline"] for r in layout["lanes"] if r["id"]=="middle")
    if math.dist(path[0],north["xy"]) > math.dist(path[-1],north["xy"]):
        path=list(reversed(path))
    ahead=deployment_lookahead(path[::-1])
    sites={"PilotStart":south["xy"], "Flank":north["xy"],
           "TargetNear":north["slots_xy"][0], "TargetFar":path[len(path)//3],
           "PilotForward":ahead,
           "Friendly":south["slots_xy"][0], "Theta":[0,0]}
    for s in layout["spawns"]:
        for i,p in enumerate(s["slots_xy"]): sites["Spawn"+s["id"]+str(i+1)]=p
    labels=[]
    for f in layout["landmarks"]:
        if len(labels) >= 9: break
        labels.append(f["name"])
        sites[f["name"]]=f["xy"]
    world_sites={k:world_point(raw,v) for k,v in sites.items()}
    world_sites.update(camera_sites(raw,layout))
    arena.set_editor_property("survey_title",layout["name"])
    arena.set_editor_property("sites",world_sites)
    arena.set_editor_property("landmarks",labels)
    arena.set_editor_property("survey_texture",import_chart(raw))
    walks,soffits,tops=audit_points(raw,layout)
    arena.set_editor_property("traverse_samples",walks)
    arena.set_editor_property("passage_soffits",soffits)
    arena.set_editor_property("passage_decks",tops)


def add_team_starts(actors,raw,teams,arena):
    if len(teams)!=2 or any(len(team['slots_xy'])!=8 for team in teams):
        raise ValueError('Siltbreak requires two eight-slot deployment fans')
    for team,opponent in ((teams[0],teams[1]),(teams[1],teams[0])):
        for index,xy in enumerate(team['slots_xy'],start=1):
            marker=arena.grounded_deployment(world_point(raw,xy))
            east=opponent['xy'][0]-xy[0]
            north=opponent['xy'][1]-xy[1]
            yaw=math.degrees(math.atan2(east,north))
            start=actors.spawn_actor_from_class(ue.PlayerStart,marker,ue.Rotator(yaw=yaw))
            team_tag='Team_'+team['id']
            slot_tag=f'Slot_{index:02}'
            start.set_editor_property('player_start_tag',team_tag+'_'+slot_tag)
            start.set_editor_property('tags',[team_tag,slot_tag])
            start.set_actor_label(f"{team['name']} / {team['id']}{index:02}")
            capsule=start.get_component_by_class(ue.CapsuleComponent)
            capsule.set_capsule_size(250.,719.,False)
            capsule.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)


def trestle_ironwork(actors,cube,deck):
    """Fit plate girders and broken lengths of ore rail to the walkable deck."""
    steel=ue.EditorAssetLibrary.load_asset('/Game/Switchyard/Range/Materials/MI_YardSteel')
    dark=ue.EditorAssetLibrary.load_asset('/Game/Switchyard/Range/Materials/MI_Deck')
    west,south,east_edge,north_edge=deck['bounds_xy']
    center_e,center_n=(west+east_edge)*.5,(south+north_edge)*.5
    eastward=(east_edge-west)>=(north_edge-south)
    span=max(east_edge-west,north_edge-south)
    half=min(east_edge-west,north_edge-south)*.5
    z0,z1=deck['bottom_m'],deck['top_m']
    east,north,x0,x1=0.,0.,-.5*span,.5*span
    def piece(label,x,y,z,size,mat,roll=0.):
        e,n=(center_e+x,center_n+y) if eastward else (center_e-y,center_n+x)
        a=actors.spawn_actor_from_class(ue.StaticMeshActor,ue.Vector(n*100,e*100,z*100),
                                       ue.Rotator(yaw=0. if eastward else -90.,roll=roll))
        a.set_actor_label(deck['name']+' '+label)
        c=a.static_mesh_component
        c.set_static_mesh(cube);c.set_material(0,mat);c.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
        a.set_actor_scale3d(ue.Vector(size[1],size[0],size[2]));a.set_actor_enable_collision(False)
    length=x1-x0
    count=math.ceil(length/8.)
    for side in (-1,1):
        face=north+side*(half+.04)
        for level in (z0+.35,z1-.43):
            piece('girder flange',east,face,level,[length,.48,.54],steel)
        for i in range(1,count):
            piece('web stiffener',x0+i*length/count,face,(z0+z1)*.5,[.36,.32,z1-z0-.7],dark)
        pitch=length/count
        depth=z1-z0-.97
        for i in range(count):
            slope=(1 if i%2==0 else -1)*math.degrees(math.atan2(depth,pitch))
            piece('riveted diagonal stiffener',x0+(i+.5)*pitch,face+side*.16,(z0+z1)*.5,
                  [math.hypot(pitch,depth),.26,.35],steel,roll=slope)
    for i in range(1,math.floor(length/3)):
        station=x0+i*3.
        if i%19 not in (0,1):
            piece('rail sleeper',station,north,z1+.06,[.36,5.6,.12],dark)
    for side in (-1,1):
        for lo,hi in ((.03,.34),(.36,.72),(.74,.97)):
            piece('ore rail',x0+length*(lo+hi)*.5,north+side*1.63,z1+.20,[length*(hi-lo),.20,.24],steel)


def stone_portal(actors,deck,raw):
    """Wrap the solid arch in photographed bedrock and carry its springers into solid banks."""
    from SiltbreakField import scenic_rock_materials
    mats=scenic_rock_materials(FOLDER)
    face=ue.EditorAssetLibrary.load_asset('/Game/Switchyard/Range/Meshes/SM_QuarryFace')
    block=ue.EditorAssetLibrary.load_asset('/Game/Switchyard/Range/Meshes/SM_TalusB')
    west,south,east,north=deck['bounds_xy']
    ce,cn=(west+east)*.5,(south+north)*.5
    ew=east-west>=north-south
    length=max(east-west,north-south);half=min(east-west,north-south)*.5
    z0,z1=deck['bottom_m'],deck['top_m']
    at=deck.get('underpass_xy',deck['xy'])
    under=(at[0]-ce if ew else at[1]-cn)
    def at_uv(u,v):
        return (ce+u,cn+v) if ew else (ce-v,cn+u)
    def mount(label,mesh,x,y,z,yaw,size):
        actor=actors.spawn_actor_from_class(ue.StaticMeshActor,ue.Vector(y*100,x*100,z*100),ue.Rotator(yaw=yaw))
        actor.set_actor_label(deck['name']+' '+label)
        component=actor.static_mesh_component
        component.set_static_mesh(mesh)
        for i,slot in enumerate(mesh.static_materials):
            m='Stone' if mesh==block else ('Skirt' if 'scree' in str(slot.material_slot_name).lower() else 'Cliff')
            component.set_material(i,mats[m])
        component.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
        actor.set_actor_scale3d(ue.Vector(*size));actor.set_actor_enable_collision(False)
    segments=max(3,round(length/20.));stride=length/segments
    for side in (-1,1):
        for i in range(segments):
            u=(i+.5)*stride-length*.5
            v=side*(half+1.25)
            x,y=at_uv(u,v)
            ground=height_at(raw,(x,y))
            protected=abs(u-under)<22.+stride*.5
            foot=z0+.10 if protected or ground<z0-4. else min(z0,max(ground-.60,z0-4.5))
            heading=(-90. if ew else 180.) if side>0 else (90. if ew else 0.)
            # The scanned face's +Y plane forms the brow. Its broad skirt remains buried in the deck.
            mount('brow sandstone',face,x,y,foot,heading+(i%3-1)*1.6,
                  (stride/19.4,.83+(i%3)*.12,(z1-foot+.14)/7.10))
            # Scanned, overlapping blocks weather the straight silhouette of a thin horizontal bed.
            # Their broken tops lie along the outer edge; the traveled cap remains a continuous plane.
            for joint in (0,1):
                along=u+(.25 if joint else -.26)*stride
                ex,ny=at_uv(along,side*(half+.36+(.23 if i%3 else .76)))
                crest=z1+.33+.49*math.sin(i*3.12+joint*1.74)
                bottom=z0+.03+.20*math.cos(i*1.93+joint*2.5)
                mount('weathered brow block',block,ex,ny,bottom,heading+12*math.sin(i*4.1+joint),
                      (stride*1.63,6.4+(i%3),max(.5,crest-bottom)/.208))
            if not protected and ground>z0-3.8 and ground<z1-.8:
                x,y=at_uv(u+stride*.17,side*(half+.25))
                buried=height_at(raw,(x,y))-.8
                top=min(z1-.45,buried+5.1)
                if top>buried+1.:
                    mount('abutment block',block,x,y,buried,heading+39.,(stride*1.25,12.,(top-buried)/.21))

        for hand in (-1,1):
            # The outer 20 m of the abutment is an actual 50-65 degree landform.
            # Seat the fall blocks on that scarp, well outside either edge of the clear opening.
            candidates=[under+hand*step for step in range(28,round(length*.56),2)]
            candidates=[u for u in candidates if abs(u)<length*.5-2.]
            if not candidates:continue
            def springer_fit(u):
                p=at_uv(u,side*(half+1.2))
                return abs(height_at(raw,p)-(z0-7.5))
            springer=min(candidates,key=springer_fit)
            for j in range(4):
                u=springer+hand*(j-1.2)*2.55
                x,y=at_uv(u,side*(half+1.1+.95*math.sin(j*1.13)))
                toe=at_uv(u-hand*1.0,side*(half+1.1))
                base=height_at(raw,toe)-1.05
                height=min(z1+.45-base,4.9+(j%3)*1.7)
                if height>2.:
                    heading=(-90. if ew else 180.) if side>0 else (90. if ew else 0.)
                    mount('fallen arch springer',block,x,y,base,heading+j*19.,
                          (20.+j*3.,14.+j*.95,height/.208))

def add_roofs(actors,layout,material,raw):
    cube=ue.EditorAssetLibrary.load_asset("/Engine/BasicShapes/Cube")
    for f in layout["bridges_overhangs"]:
        if "bounds_xy" not in f: raise ValueError("Missing solid roof bounds: "+f["id"])
        x0,y0,x1,y1=f["bounds_xy"]
        z0,z1=f["bottom_m"],f["top_m"]
        actor=actors.spawn_actor_from_class(ue.StaticMeshActor, ue.Vector(50*(y1+y0),50*(x1+x0),50*(z1+z0)))
        actor.set_actor_label(f["name"])
        mesh=actor.static_mesh_component
        mesh.set_static_mesh(cube)
        trestle='trestle' in f['name'].lower()
        mesh.set_material(0,ue.EditorAssetLibrary.load_asset('/Game/Switchyard/Range/Materials/MI_YardConcrete') if trestle else material)
        mesh.set_collision_profile_name("BlockAll")
        actor.set_actor_scale3d(ue.Vector(y1-y0,x1-x0,z1-z0))
        if trestle:trestle_ironwork(actors,cube,f)
        else:stone_portal(actors,f,raw)


def bake():
    from DressSiltbreak import canyon_atmosphere,dress_siltbreak,terrain_material
    source=GENERATED/"heightmap.r16"
    raw=array("H")
    raw.frombytes(source.read_bytes())
    if sys.byteorder!="little":raw.byteswap()
    if len(raw)!=SIDE*SIDE:raise ValueError("Expected a 2017 square north-first R16")
    layout=json.loads((GENERATED/"layout.json").read_text(encoding="utf8"))
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    ue.EditorAssetLibrary.make_directory(FOLDER)
    if ue.EditorAssetLibrary.does_asset_exist(LEVEL):
        if not levels.load_level(LEVEL):raise RuntimeError("Cannot reopen Siltbreak")
        for a in actors.get_all_level_actors():
            if TAG in [str(t) for t in a.tags]:
                if not actors.destroy_actor(a):raise RuntimeError("Cannot replace a previously baked actor")
    elif not levels.new_level(LEVEL,False):
        raise RuntimeError("Cannot create Siltbreak Canyon")
    existing={a.get_path_name() for a in actors.get_all_level_actors()}
    world=ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    material=terrain_material()
    if not isinstance(material,ue.MaterialInterface):raise RuntimeError("Expected a Siltbreak terrain material")
    arena=actors.spawn_actor_from_class(ue.SiltbreakArena,ue.Vector())
    arena.set_actor_label(layout["name"]+" survey & lighting")
    canyon_atmosphere(arena)
    configure_arena(arena,raw,layout)
    if not arena.bake_landscape(str(source),material,0.,150.):
        raise RuntimeError("Native landscape import did not create 256 terrain components")
    add_roofs(actors,layout,material,raw)
    add_team_starts(actors,raw,layout["spawns"],arena)
    dress_siltbreak(layout,world,raw)
    for a in actors.get_all_level_actors():
        if a.get_path_name() not in existing:
            a.set_editor_property("tags",list(a.tags)+[TAG])
    if not levels.save_current_level():raise RuntimeError("Failed to save Siltbreak Canyon")
    slots=sum(len(spawn["slots_xy"]) for spawn in layout["spawns"])
    ue.log(f"{layout['name']} bake passed with 2017x2017 terrain, 256 native components, "
           f"{len(layout['bridges_overhangs'])} physical roof solids and {slots} player starts.")


if __name__=="__main__":
    bake()
