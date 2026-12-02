"""Local scenic geometry for the Siltbreak river corridor. Ground and collision come from the surveyed Landscape."""
import json
import math
from pathlib import Path
import random
import struct
import unreal as ue

from ImportRangeLook import asset,assets,edit

def add(a,b):
    return tuple(x+y for x,y in zip(a,b))

def mul(a,t):
    return tuple(x*t for x in a)

def sub(a,b):
    return tuple(x-y for x,y in zip(a,b))

def unit(v):
    n=math.sqrt(sum(c*c for c in v))
    return mul(v,1/max(1e-9,n))

def cross(a,b):
    return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])

class Plant:
    def __init__(self,name):
        self.name=name
        self.vertices=[]
        self.colors=[]
        self.indices=[]

    def patch(self,vertices,colors,triangles):
        offset=len(self.vertices)
        self.vertices.extend(vertices);self.colors.extend(colors)
        self.indices.extend(offset+i for tri in triangles for i in tri)

    def twig(self,a,b,rad,top,color,n=5):
        axis=unit(sub(b,a));i=unit(cross(axis,(.31,1.,.14)));j=cross(axis,i)
        rings=[];colors=[]
        for base,r in ((a,rad),(b,top)):
            for k in range(n):
                ang=2*math.pi*k/n
                rings.append(add(base,add(mul(i,r*math.cos(ang)),mul(j,r*math.sin(ang)))))
                colors.append(mul(color,.86+.18*math.cos(ang)))
        faces=[(k,(k+1)%n,k+n) for k in range(n)]+[((k+1)%n,(k+1)%n+n,k+n) for k in range(n)]
        self.patch(rings,colors,faces)

    def blade(self,base,angle,height,reach,width,color):
        f=(math.cos(angle),math.sin(angle),0.)
        side=(-f[1],f[0],0.)
        mid=add(base,add(mul(f,reach*.36),(0,0,height*.71)))
        crest=add(mid,mul(f,-width*.25))
        tip=add(base,add(mul(f,reach),(0,0,height)))
        self.patch([add(base,mul(side,width*.33)),add(base,mul(side,-width*.33)),
                    add(mid,mul(side,width)),add(crest,(0,0,width*.37)),add(mid,mul(side,-width)),tip],
                   [mul(color,.43),mul(color,.48),mul(color,.73),mul(color,1.07),mul(color,.90),mul(color,1.28)],
                   [(0,1,3),(0,3,2),(1,4,3),(2,3,5),(3,4,5)])

def grass(name,rng,reed=False):
    p=Plant(name)
    for i in range(48 if reed else 59):
        angle=rng.random()*math.tau
        radius=rng.random()**.5*(.58 if reed else .46)
        root=(radius*math.cos(angle),radius*math.sin(angle),-.04)
        angle+=rng.uniform(-1.25,1.25)
        height=rng.uniform(.48,1.47) if reed else rng.uniform(.22,.87)*(1.18-.48*radius)
        shade=rng.uniform(.64,1.26)
        p.blade(root,angle,height,rng.uniform(.23,.83)*(1.19 if reed else 1.),
                rng.uniform(.011,.029),mul((.215,.202,.079) if reed else (.212,.149,.056),shade))
        if reed and i%5==0:
            end=(root[0]+.16*math.cos(angle),root[1]+.16*math.sin(angle),height*1.27)
            p.twig(root,end,.011,.006,(.217,.169,.069),3)
            p.twig(end,add(end,(.035,.03,.14)),.025,.004,(.147,.113,.061),4)
    return p

def scrub(name,rng,tall=False):
    p=Plant(name)
    # The saltbush has many basal stems; the taller river tree has a twisted, divided bole.
    trunk=(0.,0.,-.11)
    for j in range(3 if tall else 10):
        a=math.tau*j/(3 if tall else 10)+rng.uniform(-.34,.34)
        scale=rng.uniform(.74,1.18)
        fork=(math.cos(a)*(.61 if tall else .30)*scale,math.sin(a)*(.61 if tall else .30)*scale,(1.7 if tall else .47)*scale)
        brown=(.110,.078,.044) if tall else (.085,.069,.047)
        p.twig(trunk,fork,.22 if tall else .037,.115 if tall else .020,brown,7 if tall else 4)
        for k in range(3):
            b=a+rng.uniform(-1.05,1.05)
            crown=add(fork,(math.cos(b)*(1.03 if tall else .37),math.sin(b)*(1.03 if tall else .37),rng.uniform(.78,1.64) if tall else rng.uniform(.12,.41)))
            p.twig(fork,crown,.125 if tall else .023,.055 if tall else .009,brown)
            for m in range(3 if tall else 2):
                q=b+rng.uniform(-1.33,1.33)
                tip=add(crown,(math.cos(q)*(.63 if tall else .28),math.sin(q)*(.63 if tall else .28),rng.uniform(.13,.43) if tall else rng.uniform(-.04,.20)))
                p.twig(crown,tip,.059 if tall else .013,.014 if tall else .003,brown,4)
                for i in range(17 if tall else 11):
                    orient=rng.random()*math.tau
                    sprig=add(tip,(rng.uniform(-.19,.19),rng.uniform(-.19,.19),rng.uniform(-.07,.12)))
                    if tall:
                        p.blade(sprig,orient,rng.uniform(-.46,.58),rng.uniform(.23,.67),rng.uniform(.031,.068),mul((.153,.184,.082),rng.uniform(.69,1.27)))
                    else:
                        p.blade(sprig,orient,rng.uniform(.025,.15),rng.uniform(.065,.24),rng.uniform(.015,.038),mul((.173,.194,.110),rng.uniform(.72,1.29)))
    return p

def distant_escarpments():
    """Two original ranges beyond the playable rim, formed from interrupted caprock and angular scree."""
    model=Plant('SM_WadiEscarpment')
    slices=416
    for tier in (0,1):
        points=[];colors=[];faces=[]
        radial=(0.,.01,.12,.26,.43,.54,.77,1.,1.02)
        section=(-1.,.03,.22,.45,.67,1.,.86,.14,-1.)
        for i in range(slices):
            theta=i*math.tau/slices
            co,si=math.cos(theta),math.sin(theta)
            warp=theta+.045*math.sin(theta*5.3)+.039*math.sin(theta*3.)
            peak=.51+.23*math.sin(3*warp+1.1*tier)+.15*math.cos(7*warp-1.9)+.11*math.sin(13*warp+tier)
            cap=max(0,min(1,(peak-.38)/.35))
            crag=.65*math.cos(27*warp+.4)+.22*math.sin(49*warp+tier)+.13*math.sin(112*warp-.7)
            shoulder=.65*math.sin(theta*8+.4)+.35*math.cos(theta*17)
            spread=(363.+74.*shoulder)*(1.+.56*tier)
            for j,(r,f) in enumerate(zip(radial,section)):
                distance=1320.+tier*746.+spread*r+43.*math.sin(6*warp)+21.*math.sin(17*warp)*(.65+r)
                # The first row remains outside the playable square even at its corners.
                x=math.copysign(abs(co)**.64,co)*distance
                y=math.copysign(abs(si)**.64,si)*distance
                summit=(68.+88.*cap+24.*crag)*(1.+.30*tier)
                z=(-120. if f<0 else 81.+tier*71.+f*summit+10.*math.sin(37*warp+r*3.)*f)
                points.append((x,y,z))
                palette=(.166,.161,.146) if tier else (.140,.129,.112)
                scale=.85+.10*math.sin(18*warp-j*.57)+.10*r+.05*crag
                colors.append(mul(palette,scale))
        stride=len(radial)
        for i in range(slices):
            for j in range(stride-1):
                a=i*stride+j;b=((i+1)%slices)*stride+j
                faces.extend(((a,b+1,b),(a,a+1,b+1)))
        model.patch(points,colors,faces)
    # A continuous desert floor between ranges remains visible from the aerial survey.
    # Its surface is below the lowest playable height; the outer cliff conceals its inner edge.
    rings=(1020.,1230.,1510.,1850.,2140.,2470.,2850.,3600.)
    verts=[];colors=[];faces=[]
    for i in range(slices):
        t=i*math.tau/slices;co,si=math.cos(t),math.sin(t)
        for j,r in enumerate(rings):
            x=math.copysign(abs(co)**.64,co)*r;y=math.copysign(abs(si)**.64,si)*r
            elevation=-20.+j*9.+8*math.sin(t*13+r*.009)+5*math.cos(t*21-r*.006)
            verts.append((x,y,elevation))
            colors.append(mul((.145,.139,.122),.89+.12*math.sin(t*14+j*.62)))
    stride=len(rings)
    for i in range(slices):
        for j in range(stride-1):
            a=i*stride+j;b=((i+1)%slices)*stride+j
            faces.extend(((a,b+1,b),(a,a+1,b+1)))
    model.patch(verts,colors,faces)
    return model

def write_plant_kit(path):
    """Small reusable meshes, rendered as spatially culled instances by Unreal."""
    rng=random.Random(842191)
    models=[grass('SM_WadiStipa',rng),grass('SM_WadiSedge',rng,True),
            scrub('SM_WadiSaltbush',rng),scrub('SM_WadiFanTree',rng,True),distant_escarpments()]
    binary=bytearray();views=[];accessors=[];nodes=[];meshes=[]
    def block(values,fmt,count,kind,component):
        while len(binary)%4:binary.append(0)
        start=len(binary);binary.extend(struct.pack('<'+str(len(values))+fmt,*values))
        views.append(dict(buffer=0,byteOffset=start,byteLength=len(binary)-start))
        accessors.append(dict(bufferView=len(views)-1,componentType=component,count=count,type=kind))
        return len(accessors)-1
    for model in models:
        # glTF is Y up. Blender/UE Interchange uses meters for imported glTF meshes.
        v=[(x,z,-y) for x,y,z in model.vertices];normals=[[0.,0.,0.] for _ in v]
        for t in range(0,len(model.indices),3):
            i,j,k=model.indices[t:t+3]
            n=cross(sub(v[j],v[i]),sub(v[k],v[i]))
            for vi in (i,j,k):
                for c in range(3):normals[vi][c]+=n[c]
        pos=block([q for xyz in v for q in xyz],'f',len(v),'VEC3',5126)
        accessors[pos].update(min=list(map(min,zip(*v))),max=list(map(max,zip(*v))))
        nrm=block([q for norm in normals for q in unit(norm)],'f',len(v),'VEC3',5126)
        col=block([q for xyz in model.colors for q in xyz],'f',len(v),'VEC3',5126)
        ind=block(model.indices,'H',len(model.indices),'SCALAR',5123)
        nodes.append(dict(name=model.name,mesh=len(meshes)))
        meshes.append(dict(name=model.name,primitives=[dict(attributes=dict(POSITION=pos,NORMAL=nrm,COLOR_0=col),indices=ind,mode=4,material=0)]))
    doc=dict(asset=dict(version='2.0',generator='Siltbreak botanical field kit'),buffers=[dict(byteLength=len(binary))],
             bufferViews=views,accessors=accessors,nodes=nodes,meshes=meshes,scenes=[dict(nodes=list(range(len(nodes))))],scene=0,
             materials=[dict(name='PlantField',doubleSided=True)])
    header=json.dumps(doc,separators=(',',':')).encode();header+=b' '*(-len(header)%4);binary+=b'\0'*(-len(binary)%4)
    payload=struct.pack('<II',len(header),0x4e4f534a)+header+struct.pack('<II',len(binary),0x004e4942)+binary
    path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(struct.pack('<4sII',b'glTF',2,12+len(payload))+payload)
    return [p.name for p in models]

def make_plant_assets(dest,field):
    path=Path(ue.Paths.project_saved_dir()).resolve()/'SiltbreakImport'/'WadiPlantKit.glb'
    names=write_plant_kit(path)
    pipe=ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes=False;pipe.mesh_pipeline.collision=False;pipe.mesh_pipeline.build_nanite=False
    pipe.material_pipeline.import_materials=False;pipe.use_source_name_for_asset=False
    mgr=ue.InterchangeManager.get_interchange_manager_scripted();opts=ue.ImportAssetParameters()
    opts.is_automated=True;opts.replace_existing=True;opts.override_pipelines=[ue.SoftObjectPath(pipe.get_path_name())]
    mgr.import_asset(dest,mgr.create_source_data(str(path)),opts)
    result={}
    for name in names:
        mesh=assets.load_asset(dest+'/'+name)
        if not isinstance(mesh,ue.StaticMesh) or mesh.get_num_triangles(0)<20:raise ValueError('Missing scenic mesh '+name)
        mesh.set_material(0,field);assets.save_loaded_asset(mesh,False)
        result[name[7:]]=mesh
    return result

def scenic_transform(e,n,z,yaw,size):
    rot=ue.Rotator(yaw=yaw)
    return ue.Transform(location=ue.Vector(100*n,100*e,100*z),rotation=rot,scale=ue.Vector(*size))

def stream_lookup(layout):
    xs=[[] for _ in range(2017)]
    def at_rows(line):
        rows={}
        for (xa,ya),(xb,yb) in zip(line,line[1:]):
            if abs(yb-ya)<.01:continue
            for y in range(max(-1008,math.ceil(min(ya,yb))),min(1008,math.floor(max(ya,yb)))+1):
                rows.setdefault(y,[]).append(xa+(xb-xa)*(y-ya)/(yb-ya))
        return rows
    if layout.get('river_reaches'):
        for reach in layout['river_reaches']:
            sections=reach['sections']
            boundary=[r['left_xy'] for r in sections]+[r['right_xy'] for r in reversed(sections)]
            rows=at_rows(boundary+[boundary[0]])
            for y,x in rows.items():
                if len(x)>=2:
                    xs[y+1008].append((min(x),max(x)))
    else:
        for channel in layout.get('channels',[]):
            for y,ex in at_rows(channel.get('polyline',[])).items():
                xs[y+1008].extend((x-8.,x+8.) for x in ex)
    return xs

def sampled_scan_face():
    """Lightweight fit samples of the project's own decimated CC0 photogrammetry, in native local metres."""
    source=Path(__file__).resolve().parents[1]/'ArtSource'/'Range'/'RangeKit.glb'
    with source.open('rb') as stream:
        stream.seek(12);n,_=struct.unpack('<II',stream.read(8))
        doc=json.loads(stream.read(n));stream.read(8);blob=stream.read()
    mesh=next(m for m in doc['meshes'] if m['name']=='SM_QuarryFace')
    index=mesh['primitives'][0]['attributes']['POSITION']
    a=doc['accessors'][index];v=doc['bufferViews'][a['bufferView']]
    offset=a.get('byteOffset',0)+v.get('byteOffset',0)
    stride=v.get('byteStride',12)
    data=[]
    for i in range(0,a['count'],max(1,a['count']//840)):
        x,z,y=struct.unpack_from('<fff',blob,offset+i*stride)
        data.append((x,y,z))
    return data


def scenic_rock_materials(dest):
    rockmats={}
    for label,parent,tint in [('Cliff','YardCliff',(.48,.359,.265)),('Skirt','YardScree',(.67,.49,.35)),('Stone','YardBoulders',(.51,.428,.34))]:
        material=asset(dest,'MI_Wadi'+label,ue.MaterialInstanceConstant,ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(material,assets.load_asset('/Game/Switchyard/Range/Materials/MI_'+parent))
        edit.set_material_instance_vector_parameter_value(material,'Tint',ue.LinearColor(*tint,1.))
        edit.update_material_instance(material)
        assets.save_loaded_asset(material,False)
        rockmats[label]=material
    return rockmats


def plant_field_and_rock(dest,field,world,raw,layout):
    """Scatter patches of grass by reach distance, expose the real cliff survey only on blocked banks."""
    from BakeSiltbreak import height_at
    rng=random.Random(990421)
    dz=150./65535.
    def h(e,n):
        return height_at(raw,(e,n))
    def grid(e,n):
        return raw[(1008-min(1008,max(-1008,round(n))))*2017+1008+min(1008,max(-1008,round(e)))]*dz
    def slope(e,n,r=3):
        de=(grid(e+r,n)-grid(e-r,n))/(2*r);dn=(grid(e,n+r)-grid(e,n-r))/(2*r)
        return de,dn
    def scatter(kind,e,n,z,yaw,size,mirror=False):
        inst[kind].append(scenic_transform(e,n,z,yaw,size))
        if mirror:inst[kind].append(scenic_transform(-e,-n,z,yaw+180.,size))
    meshes=make_plant_assets(dest,field)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    distant=actors.spawn_actor_from_class(ue.StaticMeshActor,ue.Vector(0,0,0))
    distant.set_actor_label('Distant range beyond the outer escarpment')
    component=distant.static_mesh_component
    component.set_static_mesh(meshes.pop('Escarpment'))
    component.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
    component.set_cast_shadow(False)
    distant.set_actor_enable_collision(False)
    meshes.update(Face=assets.load_asset('/Game/Switchyard/Range/Meshes/SM_QuarryFace'),
                  TalusA=assets.load_asset('/Game/Switchyard/Range/Meshes/SM_TalusA'),
                  TalusB=assets.load_asset('/Game/Switchyard/Range/Meshes/SM_TalusB'))
    inst={key:[] for key in meshes}
    channels=stream_lookup(layout)
    def river_distance(e,n):
        row=channels[min(2016,max(0,1008+round(n)))]
        return min((max(lo-e,e-hi) for lo,hi in row),default=3000.)
    def metres(x):
        return (x,x,x)
    # Wet soils support dense colonies. The moving gaps between the colonies reveal bank gravel.
    for ni in range(0,986,9):
        for ei in range(-986,986,9):
            e=ei+rng.uniform(-4.,4.);n=ni+rng.uniform(-4.,4.)
            z=grid(e,n);de,dn=slope(e,n)
            grade=math.hypot(de,dn)
            if grade>.74 or z>120:continue
            river=river_distance(e,n)
            green=math.exp(-(max(0.,river-9.)/68.)**2)
            if river<.5:continue
            rainshadow=.5+.24*math.sin(.036*e+.021*n)+.16*math.sin(.073*n-.017*e)+.10*math.cos(.089*e+.043*n)
            if rng.random() > .08+.19*rainshadow+.43*green:continue
            for k in range(rng.randint(4,10)+round(10*green)):
                a=rng.random()*math.tau;dist=rng.random()**.6*(1.5+3.4*rainshadow+2.9*green)
                x=e+math.cos(a)*dist;y=n+math.sin(a)*dist
                typ='Sedge' if green>.62 and rng.random()<.45 else 'Stipa'
                size=rng.uniform(.62,1.50)*(1.+.35*green)*(.80+.35*rainshadow)
                if river_distance(x,y)<.5:continue
                scatter(typ,x,y,h(x,y)-.05,rng.random()*360.,metres(size),True)
            if rng.random()<.18+.29*green:
                size=rng.uniform(.58,1.67)*(1.12 if green>.5 else .94)
                scatter('Saltbush',e,n,h(e,n)-.08,rng.random()*360.,metres(size),True)
            if 7<river<85 and rainshadow>.56 and rng.random()<.045:
                size=rng.uniform(.82,1.56)
                scatter('FanTree',e,n,h(e,n)-.13,rng.random()*360.,metres(size),True)
    # Interchange maps the scan's 20 m long face to local X. The buried skirt extends along -Y.
    # Select tangentially continuous scarps so each scanned plate nestles into an actual bank.
    for ni in range(12,967,23):
        for ei in range(-967,967,23):
            e=ei+rng.uniform(-7,7);n=ni+rng.uniform(-7,7)
            de,dn=slope(e,n,4);rise=math.hypot(de,dn)
            if rise<1.5 or h(e,n)>137:continue
            east,north=de/rise,dn/rise
            z=grid(e,n)
            tangential=[grid(e+t*north,n-t*east) for t in (-7.,7.)]
            if max(abs(v-z) for v in tangential)>10.:continue
            # At least a mech's worth of solid bank behind the face and dry toe below it.
            lo=grid(e-4*east,n-4*north);hi=grid(e+5*east,n+5*north)
            if hi-lo<13. or min(hi-t for t in tangential)<1.0:continue
            # Find the actual foot of the scarp; a mesh placed on an arbitrary contour would float.
            foot=None
            for d in range(2,30,2):
                x=e-east*d;y=n-north*d
                if math.hypot(*slope(x,y,2))<.88:
                    foot=(x,y)
                    break
            if foot is None:continue
            fe,fn=foot
            width=rng.uniform(22.,35.)
            base=min(grid(fe+t*north,fn-t*east) for t in (-width*.34,0.,width*.34))-.8
            extent=min(grid(fe+east*5.+t*north,fn+north*5.-t*east) for t in (-4.,0.,4.))-base
            if extent<5.:continue
            height=min(14.,extent*.83,(hi-base)*.67)
            depth=rng.uniform(.62,.99)
            toe_e=fe+4.0*depth*east;toe_n=fn+4.0*depth*north
            heading=90.+math.degrees(math.atan2(east,north))
            scale=(width/20.2,depth,height/7.2)
            scatter('Face',toe_e,toe_n,base,heading,scale,True)
            # Small rock cones follow the fallen debris at the base of each bank.
            for i in range(rng.randint(7,19)):
                a=rng.uniform(-1.25,1.25);rr=rng.uniform(4.6,19.)
                x=toe_e+rr*(-east*math.cos(a)+north*math.sin(a))
                y=toe_n+rr*(-north*math.cos(a)-east*math.sin(a))
                if math.hypot(*slope(x,y,1))>1.4:continue
                k='TalusA' if rng.random()<.53 else 'TalusB'
                size=rng.uniform(1.9,7.1)
                scatter(k,x,y,h(x,y)-.085*size,rng.uniform(0,360.),(size*1.1,size,rng.uniform(.71,.99)*size),True)
    # The outer elbow exposes a single bank several stories high. Nest touching slabs at
    # its surveyed toe and embed the backs of fallen blocks in the same solid formation.
    if layout.get('river_reaches'):
        locks=[(734,25.,.86),(712,32.,1.02),(688,35.,1.),(665,28.,.89),
               (426,36.,.98),(404,29.,1.12),(380,34.,1.)]
        for n,width,depth in locks:
            # West scarp on the north elbow, east scarp at the south turn. Re-evaluate x
            # from the final heightfield so an edit to the bend keeps the plates attached.
            wet=channels[1008+n]
            if not wet:continue
            lo,hi=wet[0];outer=-1 if n>500 else 1
            shore=lo if outer<0 else hi
            choices=[shore+outer*d for d in range(16,102)]
            def headroom(x):
                return grid(x+outer*2,n)-grid(x-outer*2,n)
            ex=max(choices,key=headroom)
            if headroom(ex)<4.8:continue
            toe=ex-outer*4.1
            base=min(grid(toe,n-4),grid(toe,n),grid(toe,n+4))-1.15
            high=grid(ex+outer*5.,n)
            rock_height=max(6.,min(14.1,high-base-1.2))
            # Fit the exposed brow to its neighboring bed heights; bind the scanned
            # face to the wall plane and keep the underside below the gravel fan.
            slope_e,slope_n=slope(ex,n,4)
            yaw=90.+math.degrees(math.atan2(slope_e,slope_n))
            scatter('Face',ex-outer*1.05,n,base,yaw,(width/20.2,depth,rock_height/7.2),True)
            for index in range(7):
                o=rng.uniform(-width*.41,width*.41)
                near=ex-outer*rng.uniform(2.6,5.8)
                size=rng.uniform(7.,16.5)
                kind='TalusA' if index%2 else 'TalusB'
                bottom=grid(near-outer*1.0,n+o)-size*.09
                scatter(kind,near,n+o,bottom,yaw+rng.uniform(-28,28),
                        (size*rng.uniform(.90,1.34),size*.74,size*rng.uniform(.82,1.15)),True)
    if layout.get('river_reaches'):
        scan=sampled_scan_face()
        # The far wall of the northern meander carries broken lenses at different horizons.
        # Fit the original scan vertices to the surveyed slope; the rock face is exposed in
        # patches while its base and rear skirt penetrate the same continuous sandstone bed.
        windows=[
            (118,490,20,.9),(102,485,28,1.3),(84,477,27,1.7),(64,470,24,1.65),
            (45,465,32,1.85),(25,468,29,1.52),(8,473,21,1.48),(-17,477,23,1.57),
            (-38,477,34,1.70),(-58,488,25,1.24),(-84,489,23,1.4),
            (108,452,24,1.42),(90,445,29,2.05),(74,444,20,1.48),
            (9,453,29,1.55),(-13,456,26,1.82),(-36,459,25,1.45),
            (110,509,26,1.82),(86,509,34,1.72),(63,516,25,1.32),(43,516,19,1.1),
        ]
        for e,n,extent,zscale in windows:
            # Find the strongest part of this bed after any terrain revision.
            trials=[(e+dx,n+dy) for dx in (-3,0,3) for dy in (-5,-2,0,2,5)]
            mid_e,mid_n=max(trials,key=lambda p:math.hypot(*slope(*p,3.)))
            se,sn=slope(mid_e,mid_n,3.)
            if math.hypot(se,sn)<.93:continue
            heading=90.+math.degrees(math.atan2(se,sn))
            a=math.radians(heading);c,sn2=math.cos(a),math.sin(a)
            sx=extent/20.2;best=None
            for depth in (.86,1.13,1.52,1.93,2.35):
                gaps=[]
                for px,py,pz in scan:
                    x=mid_e+px*sx*sn2+py*depth*c
                    y=mid_n+px*sx*c-py*depth*sn2
                    gaps.append(grid(x,y)-pz*zscale)
                gaps.sort()
                q15=gaps[len(gaps)*15//100];q70=gaps[len(gaps)*70//100]
                if best is None or q70-q15<best[0]:best=(q70-q15,depth,gaps)
            _,depth,gaps=best
            # Set the front surface one or two metres proud of the bed. Quantiles reject
            # the single extreme, almost single-triangle corners of this very detailed scan.
            exposed=min(gaps[len(gaps)*49//100]+.6,gaps[len(gaps)*2//100]+3.05)
            scatter('Face',mid_e,mid_n,exposed,heading,(sx,depth,zscale),True)
        # Two half-buried nose blocks break the otherwise continuous upper contour.
        for e,n,size in ((77.,440.,11.1),(-40.,454.,10.6)):
            floor=grid(e,n)
            scatter('TalusB',e,n,floor-.65,39.,(size*1.65,size,size*.96),True)
    for ni in range(1,970,13):
        for ei in range(-970,970,13):
            e=ei+rng.uniform(-5.,5.);n=ni+rng.uniform(-5.,5.)
            river=river_distance(e,n)
            if river>70. and rng.random()>.07:continue
            if rng.random()>(.44 if river<70 else .4) or math.hypot(*slope(e,n,2))>.7:continue
            for i in range(rng.randint(2,8)):
                x=e+rng.uniform(-4,4);y=n+rng.uniform(-4,4)
                size=rng.uniform(.64,3.25);k='TalusA' if i%2 else 'TalusB'
                scatter(k,x,y,h(x,y)-.075*size,rng.uniform(0,360.),(size,size*rng.uniform(.76,1.35),size*.79),True)
    culls=dict(Stipa=235,Sedge=310,Saltbush=450,FanTree=1300,Face=1800,TalusA=410,TalusB=410)
    rockmats=scenic_rock_materials(dest)
    for name,mesh in meshes.items():
        if not inst[name]:continue
        ft=asset(dest,'FT_Wadi'+name,ue.FoliageType_InstancedStaticMesh,ue.FoliageType_InstancedStaticMeshFactory())
        ft.set_editor_property('mesh',mesh)
        if name=='Face':
            ft.set_editor_property('override_materials',[rockmats['Skirt' if 'scree' in str(slot.material_slot_name).lower() else 'Cliff'] for slot in mesh.static_materials])
        elif name.startswith('Talus'):
            ft.set_editor_property('override_materials',[rockmats['Stone']])
        ft.set_editor_property('cull_distance',ue.Int32Interval(round(culls[name]*77.),round(culls[name]*100.)))
        ft.set_editor_property('cast_shadow',name in ('FanTree','Face','TalusA','TalusB','Saltbush'))
        ft.set_editor_property('cast_contact_shadow',name in ('FanTree','Face','TalusA','TalusB'))
        ft.set_editor_property('visible_in_ray_tracing',False)
        assets.save_loaded_asset(ft,False)
        ue.InstancedFoliageActor.remove_all_instances(world,ft)
        for offset in range(0,len(inst[name]),8192):
            ue.InstancedFoliageActor.add_instances(world,ft,inst[name][offset:offset+8192])
        ue.log('Siltbreak field art | '+name+' '+str(len(inst[name])))
