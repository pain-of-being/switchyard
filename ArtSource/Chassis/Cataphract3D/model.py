"""Cataphract field refit. X is pilot-right, Y forward, Z up, in metres.

The measured landmarks fix the hull envelope and moving joints. All section curves,
castings, glazing, undercuts and details below are new surfaces.
"""
import numpy as np

from geometry import Assembly, ring, rounded_rect


def central(g):
    g.on("Pelvis", 0)
    g.sections("Pelvic cradle", "z", [
        (6.83, 0,-.21,.80,1.10), (7.05,0,-.21,1.17,1.41),
        (7.68,0,-.20,1.47,1.56), (8.30,0,-.14,1.49,1.42),
        (8.52,0,-.19,1.28,1.15)], "ShadowPlate", .31)
    g.sections("Apron casting", "z", [(7.04,0,.85,.57,.29),(7.27,0,.99,.84,.34),
               (8.24,0,1.00,.98,.37),(8.42,0,.89,.81,.22)], "Primer")
    for s in (-1,1):
        g.cylinder("Hip bearing axle", (s*.92,-.02,7.98),(s*2.04,-.02,7.98),.81)
        g.cylinder("Hip bearing inner race",(s*1.35,-.02,7.98),(s*1.52,-.02,7.98),.89,"Steel")
    g.cylinder("Waist turntable lower", (0,-.15,8.34),(0,-.15,8.65),1.40,"Graphite",32)
    g.cylinder("Waist thrust bearing", (0,-.15,8.61),(0,-.15,9.16),1.22,"Steel",32)
    for i in range(3):
        g.cylinder("Turntable labyrinth seal", (0,-.15,8.68+.14*i),(0,-.15,8.75+.14*i),1.29,"Gasket",32)
    g.on("Torso", 0)
    g.sections("Upper hull structural basin","z",[(9.07,0,-.22,1.38,1.40),(9.34,0,-.23,2.58,1.69),
               (10.12,0,-.29,3.12,1.83),(11.76,0,-.39,3.32,1.89),
               (13.53,0,-.66,2.63,1.68),(14.50,0,-.73,1.53,1.35)],"Graphite",.34,True)
    g.sections("Crown and ventral keel","z",[(9.15,0,.55,.58,.65),(9.48,0,.65,.86,1.08),
               (10.25,0,.59,1.08,1.38),(12.1,0,.16,1.24,1.81),
               (13.82,0,-.20,1.22,1.86),(15.02,0,-.65,.98,1.60),
               (15.44,0,-.78,.68,.97),(15.55,0,-.78,.46,.71)],"ShadowPlate",.34,True)
    # The narrow stepped nose projects forwards between two trailing canopy reveals.
    g.on("Cockpit", 0)
    nose=[(9.35,1.18,.45,.36),(9.52,1.38,.55,.50),(10.34,1.50,.70,.63),
          (11.25,1.58,.78,.66),(11.54,1.60,.80,.67),(12.50,1.59,.81,.69),
          (13.42,1.47,.76,.72),(14.26,1.08,.64,.72),(15.07,.45,.55,.64),(15.39,-.06,.43,.55)]
    loops=[]
    for z,y,w,depth in nose:
        cut=float(np.interp(z,[11.24,11.53,13.85,14.26],[0,.24,.24,0]))
        front=y+depth
        contour=[(-.60*w,y-depth),(.60*w,y-depth),(w,y-.58*depth),(w,y+.42*depth),
                 (.80*w,front-.08),(.59*w,front),(.53*w,front-cut),
                 (-.53*w,front-cut),(-.59*w,front),(-.80*w,front-.08),(-w,y+.42*depth),(-w,y-.58*depth)]
        loops.append(ring("z",z,contour))
    g.skin("Canopy casting with glazed recess",loops,"Crown")
    # Rails are defined by stations along the pane so the glass is inset in its armor.
    pane=[]
    for z,w in ((11.46,.25),(11.63,.32),(12.15,.37),(12.79,.38),(13.35,.36),(13.78,.30),(14.04,.23)):
        forward=float(np.interp(z,[r[0] for r in nose],[r[1]+r[3] for r in nose]))
        pane.append((z,forward-.065,w))
    def ribbon(name, rows, mat, side=0, rail=False):
        loops=[]
        for z,y,w in rows:
            if rail:
                center, rw = side*(w+.072), .079
                loops.append(ring("z",z,[(center-rw,y-.19),(center+rw,y-.19),
                              (center+rw,y+.015),(center+.55*rw,y+.075),
                              (center-.55*rw,y+.075),(center-rw,y+.015)]))
            else:
                loops.append(ring("z",z,[(-w,y-.12),(w,y-.12),(w,y+.009),
                              (.62*w,y+.060),(-.62*w,y+.060),(-w,y+.009)]))
        g.skin(name, loops, mat)
    g.on("Cockpit", 0)
    ribbon("Continuous glazing gasket",[(z,y-.045,w+.065) for z,y,w in pane],"Gasket")
    for s in (-1,1):
        ribbon("Canopy edge retainer",pane,"ShadowPlate",s,True)
    def trim_station(z):
        return (z, float(np.interp(z,[r[0] for r in pane],[r[1] for r in pane])),
                float(np.interp(z,[r[0] for r in pane],[r[2] for r in pane])))
    ribbon("Lower sight housing",[r for r in pane if r[0]<12.37]+[trim_station(12.37)],"ShadowPlate")
    ribbon("Upper sight housing",[trim_station(13.03)]+[r for r in pane if r[0]>13.03],"ShadowPlate")
    # The October sight is approximately 45 cm across and 50 cm tall. Its armor
    # plane inclines aft by 7.16 cm over that height. Keep the one amber aperture
    # on that plane, with the remaining tall nose finished as armored service lids.
    def sight_loop(z0,z1,bottom_width,top_width,forward,cut):
        def pt(x,z):
            return [x,2.283884-.143927*(z-12.45325)+forward,z]
        return np.array([pt(-bottom_width+cut,z0),pt(bottom_width-cut,z0),pt(bottom_width,z0+cut),
                         pt(top_width,z1-cut),pt(top_width-cut,z1),pt(-top_width+cut,z1),
                         pt(-top_width,z1-cut),pt(-bottom_width,z0+cut)])
    flange=sight_loop(12.363,13.041,.365,.346,-.002,.035)
    bezel=sight_loop(12.415,12.993,.269,.263,.020,.019)
    lip=sight_loop(12.449,12.955,.230,.224,.006,.008)
    collar=g.new("Armored sight bezel")
    for i in range(8):
        j=(i+1)%8
        collar.poly([flange[i],flange[j],bezel[j],bezel[i]],(0,1,.15),"Graphite")
        collar.poly([bezel[i],bezel[j],lip[j],lip[i]],(0,1,.15),"Steel")
    g.on("Cockpit", 1)
    glass=g.new("Pilot sight glass")
    glass.poly(sight_loop(12.449,12.955,.230,.224,.004,.008),(0,1,.15),"Glazing")
    g.on("Cockpit", 0)
    g.sections("Overhanging armored brow", "z", [
        (12.985,0,2.25,.352,.22), (13.04,0,2.30,.455,.33),
        (13.18,0,2.27,.59,.38), (13.38,0,2.02,.59,.43),
        (13.56,0,1.83,.53,.38)], "Crown", .41)
    for s in (-1,1):
        g.sections("Angled sight cheek guard", "z", [
            (12.14,s*.49,2.12,.13,.13), (12.34,s*.46,2.22,.15,.18),
            (12.95,s*.45,2.28,.17,.19), (13.11,s*.48,2.23,.17,.22)], "ShadowPlate", .44)
    for z,y,w in (pane[0],pane[-1]):
        g.sections("Canopy end stop","z",[(z-.065,0,y,.95*w,.12),(z,0,y+.035,w+.045,.13),
                   (z+.055,0,y,.95*w,.12)],"Steel",.23)
    g.sections("Nose chin service cover","z",[(9.71,0,1.85,.35,.13),(9.87,0,1.99,.47,.13),
               (11.13,0,2.16,.53,.14),(11.43,0,2.13,.44,.14)],"Primer",.36)
    for z in (10.03,10.87):
        for s in (-1,1):
            y = 2.13 if z<10.2 else 2.28
            g.cylinder("Keel cover fastener",(s*.36,y-.06,z),(s*.36,y+.01,z),.042,"Graphite",8,.36)


def place_weapon(g, joint, build_local):
    """Model each weapon behind its measured fire plane, in the helper frame."""
    offset = np.asarray(joint["cm"])[[1,0,2]] * .01
    basis = np.asarray(joint["helper_rotation"])
    local = Assembly()
    local.on(g.bone,g.region)
    build_local(local)
    for part in local.parts:
        for face in part.faces:
            face.points = face.points @ basis.T + offset
            face.normals = face.normals @ basis.T
    g.parts.extend(local.parts)


def ppc(g):
    g.sections("PPC cast breech", "y", [
        (-2.39,0,0,.49,.54), (-2.09,0,0,.66,.61), (-1.33,0,0,.65,.59),
        (-.57,0,0,.45,.41), (-.40,0,0,.36,.35)], "ShadowPlate", .42)
    g.sections("PPC upper insulation cover", "y", [
        (-1.99,0,.44,.45,.16), (-1.75,0,.51,.48,.15), (-.89,0,.43,.38,.14),
        (-.63,0,.32,.29,.105)], "Primer", .44)
    g.cylinder("PPC pulse tube", (0,-1.38,0), (0,-.25,0), .378, "Graphite", 24)
    for y in (-1.20,-.94,-.69,-.44):
        g.cylinder("PPC ceramic insulator", (0,y-.065,0), (0,y+.065,0), .408, "Ceramic", 20)
    g.cylinder("PPC muzzle collar", (0,-.38,0), (0,0,0), .455, "Steel", 24, .70)
    g.cylinder("PPC recessed emitter", (0,-.33,0), (0,-.106,0), .248, "Lens", 20, .49)


def jump_exhaust(g, joints):
    g.on("Torso",0)
    for side in ("L","R"):
        x,y,z = np.asarray(joints["Exhaust_"+side]["cm"])[[1,0,2]] * .01
        g.sections("Jump jet heat shield", "z", [(z-.30,x,y,.44,.36),(z-.11,x,y,.63,.48),
                   (z+.41,x,y+.09,.70,.49),(z+.65,x,y+.21,.65,.42)],"ShadowPlate",.41)
        g.cylinder("Jump jet nozzle", (x,y,z+.32), (x,y,z-.42), .43, "Graphite", 24, .76)
        g.cylinder("Jump jet nozzle lip", (x,y,z-.32), (x,y,z-.44), .46, "Steel", 24, .72)


def mantle(g,s,joints):
    lr = "L" if s<0 else "R"
    g.on("Side_"+lr,6 if s<0 else 7)
    def side_loft(name,stations,profile,finish,edge=None,smooth=True):
        rings=[ring("x",s*x,[(y+u*depth,z+v*height) for u,v in profile])
               for x,y,z,depth,height in stations]
        return g.skin(name,rings,finish,smooth,edge)
    # The heavy side torso is exposed below a separate, broad swept shoulder casting.
    cheek=[(-.86,-.61),(-.59,-.94),(.22,-1),(.77,-.81),(1,-.52),
           (.99,.04),(.81,.45),(.40,.89),(-.10,1),(-.72,.85),(-1,.43),(-1,-.22)]
    side_loft("Reactor cheek",[(.99,-.32,11.69,1.71,2.05),(1.19,-.29,11.80,2.01,2.23),
         (1.79,-.37,11.80,2.21,2.45),(2.51,-.50,11.78,2.13,2.28),
         (2.96,-.57,11.68,1.71,1.80),(3.30,-.61,11.73,1.42,1.26)],cheek,"ShadowPlate")
    # Two independent castings sweep back across the bearing. The narrow gap
    # exposes the dark pivot and the body beneath the upper flange.
    dome=[(-1,-.65),(-.79,-1),(.55,-1),(.91,-.84),(1,-.58),(.86,-.23),(.59,.18),
          (.25,.54),(-.20,.90),(-.48,1),(-.72,.85),(-.97,.37)]
    stations=[(.97,-.55,13.48,1.67,1.08),(1.22,-.59,13.66,2.13,1.32),
              (1.91,-.59,13.68,2.39,1.35),(2.55,-.62,13.60,2.37,1.28),
              (3.16,-.67,13.45,2.21,1.03),(3.83,-.75,13.13,1.96,.74),
              (4.39,-.83,12.92,1.56,.51),(4.60,-.91,12.85,1.12,.28)]
    def paint(i,j):
        if j<4: return "ShadowPlate"
        if s<0 and i>=4: return "Replacement"
        return "Crown" if j>=7 else "Primer"
    side_loft("Swept upper armor mantle",stations,dome,"Primer",paint,False)
    lower=[(-.96,-.34),(-.72,-.88),(.02,-1),(.68,-.73),(1,-.36),(.92,.30),
           (.62,.78),(-.10,1),(-.72,.83),(-1,.23)]
    side_loft("Separate shoulder lower armor", [
        (1.16,-.36,11.97,1.67,.55),(1.66,-.45,11.98,2.10,.68),
        (2.60,-.48,12.00,2.18,.63),(3.31,-.55,12.08,2.00,.58),
        (3.92,-.65,12.10,1.75,.50),(4.40,-.75,12.13,1.24,.34)],
        lower,"Primer",lambda _,j: "ShadowPlate" if j<4 else "Primer",False)
    # Overlapping inboard crown rail reveals a dark seam against the center spine.
    rail=[(-1,-.48),(-.64,-.90),(.64,-1),(1,-.48),(.87,.28),(.35,.78),(-.27,1),(-.83,.64)]
    side_loft("Raised mantle spine",[(1.02,-.72,13.97,1.72,.66),(1.13,-.71,14.02,1.88,.83),
              (1.38,-.74,14.05,1.92,.83),(1.54,-.73,14.02,1.83,.68)],rail,"Crown")
    # A cast dorsal scoop folds into the trailing shoulder. Its actual mouth has
    # an interior and a thin upper lip, so it reads in front and three-quarter views.
    xi=s*2.44
    mouth=ring("y",-.04,rounded_rect(xi,14.66,.45,.269,.40))
    inner=ring("y",-.04,rounded_rect(xi,14.65,.343,.174,.40))
    root=ring("y",-1.42,rounded_rect(xi,14.78,.35,.12,.40))
    throat=ring("y",-.46,rounded_rect(xi,14.66,.30,.14,.40))
    intake=g.new("Shoulder dorsal intake")
    for j in range(len(mouth)):
        k=(j+1)%len(mouth)
        d=(mouth[j]+mouth[k])*.5-np.mean(mouth,axis=0)
        intake.poly([root[j],root[k],mouth[k],mouth[j]],d,"Primer")
        intake.poly([mouth[j],mouth[k],inner[k],inner[j]],(0,1,0),"ShadowPlate")
        intake.poly([inner[j],inner[k],throat[k],throat[j]],-d,"Graphite")
    intake.poly(throat,(0,1,0),"Gasket")
    place_weapon(g,joints["CTF_"+lr+"T_PPC"],ppc)
    g.sections("Lower cheek blanking plate", "y", [
        (1.30,s*2.16,10.65,.53,.47), (1.60,s*2.16,10.66,.61,.54),
        (1.77,s*2.16,10.68,.53,.45)], "ShadowPlate", .56)
    # Rear heat exchanger with raised banks separated by genuine open service gaps.
    back_profile=[(10.67,-1.64),(10.98,-1.75),(11.39,-2.13),(11.81,-2.55),(12.20,-2.86),
                  (12.59,-3.10),(12.84,-3.15),(13.11,-3.07),(13.44,-2.98)]
    cassette=[]
    for z,y in back_profile:
        width=.49 if z in (10.67,13.44) else .63
        cassette.append((z,s*2.06,y+.23,width,.23))
    g.sections("Aft cooling cassette","z",cassette,"Graphite",.26)
    for i in range(7):
        z=11.00+.34*i
        rear=float(np.interp(z,[r[0] for r in back_profile],[r[1] for r in back_profile]))
        g.sections("Recessed cooling louver","y",[(rear-.015,s*2.06,z,.49,.06),(rear+.08,s*2.06,z+.08,.53,.055),
                   (rear+.16,s*2.06,z+.085,.53,.045)],"Steel")
    for offset in (-.61,.61):
        g.sections("Aft cooling grille jamb", "z", [(11.00,s*2.06+offset,-1.67,.12,.17),
                   (12.30,s*2.06+offset,-2.81,.14,.20),(13.28,s*2.06+offset,-3.07,.13,.18)], "ShadowPlate", .36)


def leg(g,s):
    side="L" if s<0 else "R"
    reg=4 if s<0 else 5
    x=s*2.47
    g.on("Thigh_"+side,reg)
    g.cylinder("Hip pivot housing",(x-s*.87,-.02,7.99),(x+s*.88,-.02,7.99),.91,"Graphite",20)
    g.sections("Thigh femoral casting","z",[(5.73,x,-1.90,.62,.61),(5.94,x,-1.85,.78,.75),
               (6.40,x,-1.57,.86,.91),(7.26,x,-.84,1.06,1.06),
               (8.09,x,-.26,1.08,1.10),(8.64,x,-.23,1.04,1.02),(9.01,x,-.34,.83,.79)],"Primer",.30)
    g.sections("Thigh leading plate","z",[(6.25,x,-.99,.51,.33),(6.48,x,-.75,.70,.39),
               (7.38,x,.02,.79,.44),(8.23,x,.57,.80,.43),(8.69,x,.55,.67,.34),
               (8.86,x,.44,.57,.27)],"Crown",.30)
    g.cylinder("Knee articulation",(x-s*.74,-2.20,5.52),(x+s*.86,-2.20,5.52),.68,"Graphite",20)
    g.cylinder("Knee axle cap",(x+s*.83,-2.20,5.52),(x+s*1.03,-2.20,5.52),.57,"ShadowPlate",16)
    g.cylinder("Knee recessed bearing",(x+s*1.02,-2.20,5.52),(x+s*1.055,-2.20,5.52),.31,"Steel",16,.61)
    g.on("Shin_"+side,reg)
    g.sections("Lower leg single casting","z",[(.91,x,.04,.71,.69),(1.23,x,.00,.91,.93),
               (1.81,x,-.13,1.10,1.19),(2.77,x,-.53,1.12,1.31),
               (3.68,x,-1.08,1.02,1.24),(4.73,x,-1.66,.85,1.06),
               (5.31,x,-1.99,.71,.83),(5.76,x,-2.12,.58,.71)],"Primer",.31)
    g.sections("Deep shin strike face","z",[(1.20,x,.75,.49,.26),(1.47,x,1.01,.76,.40),
               (2.26,x,.80,.86,.48),(3.47,x,.30,.76,.42),(4.42,x,-.36,.62,.40),
               (5.03,x,-.76,.54,.31),(5.27,x,-1.02,.43,.25)],"Crown",.43)
    for dx in (-.69,.69):
        g.sections("Shin edge guard","z",[(1.54,x+dx,.61,.19,.30),(1.79,x+dx,.63,.26,.44),
                   (2.69,x+dx,.31,.27,.40),(3.63,x+dx*.89,-.17,.24,.33),
                   (4.29,x+dx*.74,-.62,.19,.24)],"ShadowPlate",.38)
    # A removable trapezoid follows the lower strike plate. Its rear shoulder
    # provides a shallow continuous seam, with the inspection bolts on the lid.
    g.sections("Shin inspection plate bed","z",[(1.62,x,1.219,.44,.054),(1.72,x,1.204,.50,.075),
               (2.60,x,.939,.53,.073),(2.82,x,.817,.45,.064)],"Graphite",.30)
    g.sections("Shin inspection cover","z",[(1.66,x,1.259,.415,.038),(1.75,x,1.246,.457,.065),
               (2.57,x,.988,.487,.072),(2.77,x,.871,.417,.067)],"Primer",.30)
    for dx in (-.50,.50):
        g.cylinder("Posterior shin cable",(x+dx,-1.05,1.37),(x+dx,-2.75,4.65),.18,"Graphite",12)
    for z,y in ((1.79,1.304),(2.55,1.064)):
        for dx in (-.32,.32):
            g.cylinder("Shin inspection fastener",(x+dx,y-.035,z),(x+dx,y+.012,z),.044,"Graphite",8,.41)
    g.on("Foot_"+side,reg)
    g.cylinder("Ankle pivot",(x-s*.77,.087,.84),(x+s*.77,.087,.84),.57,"Graphite",20)
    g.sections("Foot arch and heel","y",[(-1.68,x,.29,.72,.28),(-1.27,x,.39,1.03,.39),
               (-.63,x,.59,1.25,.59),(.16,x,.64,1.28,.64),(.81,x,.48,1.12,.47),
               (1.11,x,.38,.79,.37)],"ShadowPlate",.30)
    # Two separately cast toes have a dark notch between them and a wider stance than the ankle.
    for toe in (-1,1):
        offset=toe*.75
        # The native rear tread spreads almost as far laterally as the forked toes.
        # The two flared heel castings feed back into the ankle arch at their fronts.
        g.sections("Rear heel shoe","y",[(-1.72,x+toe*.99,.204,.605,.202),(-1.53,x+toe*1.025,.252,.644,.250),
                   (-.71,x+toe*1.04,.405,.738,.402),(-.19,x+toe*1.02,.464,.777,.460),
                   (.37,x+toe*.98,.398,.806,.394),(.73,x+toe*.88,.325,.70,.32)],"ShadowPlate",.15)
        g.sections("Split toe shoe","y",[(-.20,x+offset*.81,.44,.47,.41),(.48,x+offset,.53,.58,.51),
                   (1.16,x+offset*1.13,.51,.66,.49),(1.80,x+offset*1.28,.39,.65,.375),
                   (2.34,x+offset*1.35,.28,.57,.265),(2.52,x+offset*1.35,.22,.46,.20)],"Primer",.26)
        for i,y in enumerate((-.97,-.38,.39,1.01,1.60,2.15)):
            center=x+offset*(1.33 if i<2 else .99+.10*(i-2))
            g.sections("Replaceable tread block","y",[(y,center,.102,.55,.101),
                       (y+.18,center,.117,.65,.116),(y+.39,center,.102,.58,.101)],"Graphite",.35)
        g.sections("Toe wear lip", "y", [(2.315,x+offset*1.35,.196,.54,.105),
                   (2.45,x+offset*1.35,.185,.53,.112),(2.53,x+offset*1.35,.176,.456,.098)],"Steel",.38)


def ac5(g):
    g.sections("AC5 squared recoil shroud", "y", [
        (-3.28,0,.18,.63,.58),(-2.99,0,.16,.84,.67),(-2.50,0,.11,.80,.60),
        (-1.92,0,.06,.73,.52),(-1.71,0,.02,.62,.43)], "ShadowPlate", .38)
    g.cylinder("AC5 counter-recoil guide", (0,-2.01,0), (0,-1.35,0), .53, "Steel", 24)
    g.cylinder("AC5 barrel", (0,-1.59,0), (0,-.08,0), .365, "Graphite", 24, .69)
    for y in (-1.30,-1.04):
        g.cylinder("AC5 barrel collar", (0,y,0), (0,y+.092,0), .393, "Steel", 24)
    g.cylinder("AC5 machined muzzle", (0,-.34,0), (0,0,0), .417, "Steel", 24, .71)


def arm(g,s,joints):
    side="L" if s<0 else "R"
    reg=2 if s<0 else 3
    x=s*4.96
    g.on("UpperArm_"+side,reg)
    g.cylinder("Shoulder bearing",(s*3.96,-.649,11.77),(s*4.98,-.649,11.77),1.02,"Graphite",24)
    g.sections("Upper arm tapered shell","z",[(9.88,x,-.64,.53,.56),(10.14,x,-.65,.65,.72),
               (11.22,s*4.70,-.70,.76,.80),(12.04,s*4.52,-.66,.78,.83),
               (12.45,s*4.45,-.64,.71,.70)],"ShadowPlate",.37)
    g.sections("Upper arm shoulder cap","z",[(11.18,s*4.75,-.67,.72,.83),(11.42,s*4.75,-.66,.83,.91),
               (12.12,s*4.56,-.70,.86,.95),(12.85,s*4.44,-.72,.65,.79),
               (13.12,s*4.38,-.82,.40,.52)],"Primer",.34)
    g.cylinder("Elbow gimbal",(x-s*.72,-.65,9.62),(x+s*.77,-.65,9.62),.69,"Graphite",16)
    g.on("Forearm_"+side,reg)
    g.cylinder("Forearm hinge cap",(x+s*.62,-.65,9.62),(x+s*.87,-.65,9.62),.59,"Steel",16,.42)
    if s>0:
        g.sections("Gun arm rectangular receiver","y",[(-1.34,x,9.21,.53,.72),(-1.02,x,9.26,.83,1.09),
                   (.17,x,9.22,.92,1.24),(1.65,x+.10,9.15,1.02,1.19),
                   (3.46,x+.12,9.01,.95,1.08),(3.82,x+.11,8.96,.76,.83)],"Primer",.41)
        g.sections("Gun arm stepped dorsal armor","y",[(-1.05,x,9.97,.58,.31),(-.64,x,10.15,.73,.43),
                   (1.26,x+.08,10.20,.75,.41),(2.68,x+.10,10.10,.68,.32),(3.51,x+.10,9.85,.55,.28)],"Crown",.40)
        g.sections("Receiver side service cover", "x", [(5.75,1.38,9.45,1.47,.45),
                   (5.90,1.39,9.45,1.39,.43),(5.99,1.41,9.44,1.27,.34)],"ShadowPlate",.35)
        place_weapon(g,joints["CTF_RA_AC5"],ac5)
    else:
        g.sections("Manipulator forearm casting","y",[(-1.39,x,9.36,.55,.59),(-1.08,x,9.35,.75,.80),
                   (.21,x,9.33,.88,1.04),(1.57,x,9.41,.88,1.04),
                   (2.78,x,9.43,.81,.92),(3.45,x,9.33,.69,.71)],"Primer",.31)
        g.sections("Shield mount web", "y", [(-1.10,x-.35,9.15,.61,.78),(-.61,x-.32,9.14,.83,1.07),
                   (2.14,x-.35,9.09,.83,1.17),(3.49,x-.27,9.05,.58,.83)],"ShadowPlate",.39)
        shield = g.sections("Left forearm shield", "x", [(-5.17,1.08,9.08,2.04,1.03),
                   (-5.60,1.07,9.01,2.67,1.39),(-6.09,1.12,9.05,2.51,1.26),
                   (-6.26,1.15,9.04,2.32,1.12)],"Crown",.49)
        shield.use_as_hit_proxy = True
        stripe = g.new("Faded shield unit stripe")
        stripe.poly([(-6.268,-.24,8.09),(-6.268,.06,8.09),(-6.268,1.38,9.99),(-6.268,1.08,9.99)],
                    (-1,0,0),"UnitStripe")
        for y in (-.27,2.57):
            g.cylinder("Recessed shield fastener",(-6.29,y,9.62),(-6.17,y,9.62),.126,"Graphite",12,.48)
        g.on("Hand_L",reg)
        g.cylinder("Manipulator wrist",(x,3.23,9.34),(x,3.71,9.34),.55,"Graphite",16)
        g.sections("Manipulator palm","y",[(3.48,x,9.25,.59,.56),(3.78,x,9.25,.72,.67),
                   (4.24,x,9.15,.67,.60),(4.40,x,9.09,.56,.50)],"ShadowPlate",.28)
        for i in range(3):
            xx=x+(i-1)*.40
            g.sections("Closed manipulator knuckle","y",[(3.98,xx,9.37,.145,.29),(4.19,xx,9.48,.19,.35),
                       (4.59,xx,9.36,.19,.35),(4.77,xx,9.22,.15,.27)],"Primer",.31)
            g.sections("Curled manipulator finger","z",[(8.60,xx,4.27,.13,.21),(8.69,xx,4.36,.16,.25),
                       (8.99,xx,4.54,.18,.22),(9.22,xx,4.57,.16,.18)],"Graphite",.35)
        g.sections("Inner opposed thumb","y",[(3.85,x+.63,9.01,.16,.22),(4.05,x+.71,9.02,.21,.28),
                   (4.43,x+.65,8.90,.17,.24),(4.57,x+.49,8.84,.14,.18)],"Primer",.32)


def build(joints):
    g=Assembly()
    central(g)
    jump_exhaust(g,joints)
    for side in (-1,1):
        mantle(g,side,joints)
        leg(g,side)
        arm(g,side,joints)
    return g.parts
