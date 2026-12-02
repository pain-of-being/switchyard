"""Authored AS7-D armor in metres, with X right, Y forward and Z up."""
import numpy as np

from geometry import Assembly


FINISHES = {
    "Iron": ("3c3a41", .53, .51),
    "Slate": ("57545b", .43, .58),
    "Carbon": ("191c22", .36, .63),
    "Machine": ("77737a", .79, .43),
    "Oxide": ("5e252c", .33, .64),
    "Bone": ("d2c4a7", .15, .46),
    "BoneShade": ("978a75", .17, .57),
    "Soot": ("111017", .10, .73),
    "Graphite": ("222126", .46, .69),
    "Gasket": ("151419", .14, .82),
    "Eye": ("cb2c2b", .22, .24, .72),
    "WitnessMark": ("9d6247", .19, .66),
}


def joint_location(joints, name):
    return np.asarray(joints[name]["cm"])[[1, 0, 2]] * .01


def on_helper(g, joints, name, model):
    local = Assembly()
    local.on(g.bone, g.region)
    model(local)
    tip = joint_location(joints, name)
    basis = np.asarray(joints[name].get("helper_rotation", np.eye(3)))
    for part in local.parts:
        for face in part.faces:
            face.points = face.points @ basis.T + tip
            face.normals = face.normals @ basis.T
    g.parts.extend(local.parts)


def hull(g):
    g.on("Pelvis", 0)
    g.sections("Lower armored cradle", "z", [
        (8.34,0,-.19,1.20,1.06),(8.63,0,-.21,2.28,1.56),(9.42,0,-.23,2.67,1.71),
        (10.15,0,-.28,2.43,1.56),(10.54,0,-.27,1.80,1.25)], "Iron", .43)
    g.sections("Center apron", "z", [
        (8.39,0,1.00,.65,.41),(8.64,0,1.23,1.13,.53),(9.60,0,1.30,1.31,.48),
        (9.97,0,1.18,1.04,.39)], "Slate", .45)
    for side in (-1, 1):
        g.cylinder("Pelvis bearing", (side*1.7,-.09,9.15),(side*3.04,-.09,9.15), .92, "Carbon", 24)
        g.sections("Hip guard", "z", [
            (8.51,side*2.20,1.01,.51,.45),(8.80,side*2.37,1.14,.80,.53),
            (9.60,side*2.43,1.11,.79,.51),(10.05,side*2.25,1.02,.63,.42)], "Iron", .45)
    for z in (10.34,10.58,10.82):
        g.cylinder("Turret ring", (0,-.38,z),(0,-.38,z+.12),1.75,"Machine" if z==10.58 else "Carbon",32)
    g.on("Torso", 0)
    g.sections("Armored citadel", "z", [
        (10.62,0,-.39,1.58,1.33),(10.95,0,-.36,2.03,1.81),(12.30,0,-.38,2.19,2.05),
        (14.46,0,-.63,2.18,2.06),(15.80,0,-.70,2.12,1.95),
        (17.32,0,-.74,1.82,1.62),(17.76,0,-.81,1.49,1.09)], "Iron", .43)
    g.sections("Sternum keel", "z", [
        (11.14,0,1.46,.73,.40),(11.52,0,1.64,1.06,.58),(12.13,0,1.65,1.31,.65),
        (14.20,0,1.79,1.43,.72),(14.75,0,1.73,1.27,.70),(15.39,0,1.36,1.22,.59)],"Slate",.43)
    for side in (-1, 1):
        for i in range(3):
            z = 11.72 + .48*i
            g.sections("Inset sternum ribs", "y", [
                (2.07,side*.85,z,.41,.105),(2.25,side*.82,z+.08,.39,.135),
                (2.31,side*.81,z+.10,.32,.081)], "Carbon", .44)
    g.sections("Aft reactor backplate", "z", [
        (11.52,0,-2.05,.91,.31),(12.10,0,-2.46,1.37,.55),(15.88,0,-2.51,1.52,.54),
        (16.84,0,-2.12,1.37,.49),(17.19,0,-1.92,1.00,.36)], "Carbon", .43)
    for i in range(6):
        z = 12.35 + .52*i
        y = -2.99 + max(i-4,0)*.15
        g.sections("Reactor louver", "y", [
            (y-.05,0,z,.85,.09),(y+.001,0,z+.08,1.08,.12),(y+.27,0,z+.12,1.09,.11)], "Machine", .33)
    g.sections("Rear heat shield ridge", "y", [
        (-3.19,0,15.98,.19,.67),(-3.09,0,15.62,.30,1.05),(-2.80,0,15.57,.41,1.12)], "Iron", .45)


def mask(g):
    # The ivory face surrounds inset optics and a separate jaw. The head sensor
    # follows the native cockpit locator within this armored shell.
    g.on("Cockpit", 0)
    g.sections("Helmet foundation", "z", [
        (14.71,-.25,1.00,.75,.65),(15.14,-.22,1.06,1.19,.91),(16.16,-.24,1.09,1.56,1.18),
        (17.30,-.25,.82,1.62,1.27),(18.03,-.23,.47,1.25,1.10),
        (18.20,-.22,.32,.83,.76)], "Carbon", .44)
    g.sections("Ivory cranial plate", "z", [
        (16.92,-.24,1.86,1.33,.56),(17.17,-.23,1.90,1.54,.67),
        (17.72,-.22,1.72,1.43,.71),(18.11,-.22,1.30,.99,.61),
        (18.23,-.22,.99,.72,.38)], "Bone", .40)
    g.sections("Helmet center ridge", "z", [
        (17.26,-.24,2.45,.10,.12),(17.44,-.24,2.39,.19,.16),
        (17.91,-.23,1.83,.21,.22),(18.151,-.22,1.56,.16,.14)], "BoneShade", .34)
    for side in (-1, 1):
        x=-.24+side*.79
        g.sections("Overhanging brow", "z", [
            (16.82,x,2.39,.50,.24),(16.99,x,2.46,.63,.28),
            (17.21,x,2.40,.67,.29),(17.40,x,2.18,.53,.26)], "Bone", .48)
        g.sections("Zygomatic armor", "z", [
            (15.35,x+side*.11,1.86,.31,.42),(15.66,x+side*.25,2.04,.40,.48),
            (16.01,x+side*.31,2.07,.48,.46),(16.41,x+side*.32,2.15,.51,.46),
            (16.55,x+side*.35,2.08,.40,.35)], "BoneShade", .50)
        xx=-.69 if side<0 else x+.05
        g.sections("Orbital socket", "y", [
            (2.07,xx,16.66,.52,.25),(2.27,xx,16.65,.56,.24),(2.395,xx,16.65,.43,.19)], "Soot", .42)
        # The Left optic tracks the actual native pilot eye; the opposite one is a matching sensor.
        g.on("Cockpit", 1 if side<0 else 0)
        g.new("Recessed sensor slit").poly([
            (xx-.33,2.403,16.752+side*.06),(xx+.33,2.403,16.752-side*.06),
            (xx+.263,2.403,16.574-side*.06),(xx-.263,2.403,16.574+side*.06),
        ], (0,1,0), "Eye")
        g.on("Cockpit", 0)
    g.sections("Nasal bridge", "z", [
        (15.95,-.24,2.33,.21,.23),(16.22,-.24,2.53,.34,.29),
        (16.62,-.24,2.56,.29,.25),(17.08,-.24,2.48,.22,.21)], "Bone", .45)
    g.sections("Jaw shell", "y", [
        (1.60,-.24,15.27,.87,.56),(2.03,-.24,15.19,1.12,.67),
        (2.31,-.24,15.18,1.02,.55),(2.51,-.24,15.14,.87,.45)], "Bone", .43)
    g.sections("Mouth grille recess", "y", [
        (2.46,-.24,15.25,.78,.32),(2.54,-.24,15.25,.63,.26)], "Soot", .37)
    for offset in (-.46,-.15,.15,.46):
        g.sections("Jaw grille tooth", "z", [
            (14.99,-.24+offset*.86,2.515,.061,.056),(15.12,-.24+offset*.92,2.58,.084,.064),
            (15.38,-.24+offset,2.55,.088,.065),(15.49,-.24+offset,2.50,.067,.06)],"BoneShade",.51)


def cells(g):
    g.cylinder("Laser rear insulated cup",(0,-.60,0),(0,-.10,0),.31,"Carbon",20)
    g.cylinder("Laser armored retaining ring",(0,-.22,0),(0,0,0),.245,"Machine",20,.61)
    g.cylinder("Laser optic",(0,-.17,0),(0,-.08,0),.131,"Eye",20)


def ac20(g):
    g.sections("Autocannon recoil guard", "y", [
        (-2.73,0,0,.76,.66),(-2.37,0,.01,.93,.79),(-1.38,0,.02,.84,.67),
        (-.91,0,0,.64,.57)], "Iron", .42)
    g.cylinder("Autocannon recoil tube", (0,-1.5,0), (0,-.79,0), .57, "Carbon", 24)
    g.cylinder("Autocannon barrel", (0,-1.04,0), (0,-.02,0), .436, "Carbon", 28, .60)
    g.cylinder("Autocannon muzzle collar", (0,-.39,0), (0,0,0), .51, "Machine", 28, .65)
    for side in (-1, 1):
        g.sections("Autocannon side rail", "y", [
            (-2.35,side*.73,.17,.16,.42),(-1.46,side*.73,.13,.19,.35),
            (-1.08,side*.57,.08,.13,.26)], "Slate", .42)


def tube(g):
    g.cylinder("Rack tube recessed jacket",(0,-.49,0),(0,-.08,0),.124,"Carbon",16)
    g.cylinder("Rack tube mouth",(0,-.14,0),(0,0,0),.147,"Machine",16,.74)


def shoulder(g, side, joints):
    right = side>0
    lr = "R" if right else "L"
    g.on("Side_"+lr, 7 if right else 6)
    body = [
        (10.97,side*2.68,-.47,1.06,1.09),(11.32,side*2.94,-.48,1.96,1.62),
        (12.37,side*3.07,-.54,2.07,2.34),(14.13,side*3.16,-.54,2.13,2.19),
        (15.42,side*3.30,-.62,2.11,2.07),(16.62,side*3.20,-.66,1.93,1.86)]
    if not right:
        body = [(z,x,-1.34,w,min(depth,1.56)) for z,x,y,w,depth in body]
    g.sections("Side torso armor casemate", "z", body, "Iron", .48)
    crown = [
        (side*1.69,-.90,16.60,1.38,.96),(side*2.17,-.89,16.88,1.97,1.15),
        (side*3.37,-.91,16.94,2.14,1.27),(side*4.74,-1.00,16.81,2.08,1.18),
        (side*5.68,-1.07,16.62,1.94,1.05),(side*6.14,-1.17,16.29,1.54,.71)]
    belt = [
        (side*2.06,-.44,15.17,1.48,.36),(side*3.38,-.55,15.35,2.03,.56),
        (side*4.76,-.62,15.27,1.91,.48),(side*5.76,-.65,15.19,1.59,.37)]
    if not right:
        crown = [(x,y,z,min(depth,.18-y),h) if abs(x)<4.0 else (x,y,z,depth,h) for x,y,z,depth,h in crown]
        belt = [(x,y,z,min(depth,-.08-y),h) if abs(x)<4.0 else (x,y,z,depth,h) for x,y,z,depth,h in belt]
    g.sections("Raked shoulder crown", "x", crown, "Oxide", .51)
    g.sections("Lower overhanging shoulder belt", "x", belt, "Slate", .43)
    g.sections("Aft swept pauldron reinforcement", "x", [
        (side*3.05,-2.21,17.75,.49,.22),(side*3.47,-2.20,17.81,.65,.41),
        (side*4.23,-2.29,17.65,.68,.44),(side*4.92,-2.25,17.41,.53,.32),
        (side*5.43,-2.20,17.16,.33,.22)],"Iron",.53)
    g.sections("Aft shoulder gill", "y", [
        (-3.15,side*3.18,15.59,.96,.79),(-2.90,side*3.18,15.65,1.13,.90),
        (-2.72,side*3.18,15.72,1.10,.90)], "Carbon", .41)
    for i in range(3):
        z = 15.17+.40*i
        g.sections("Shoulder rear grille vane", "y", [
            (-3.24,side*3.18,z,.82,.06),(-3.18,side*3.18,z+.046,.94,.079),
            (-3.04,side*3.18,z+.12,.92,.081)], "Slate", .38)
    if right:
        on_helper(g,joints,"AS7_RT_AC20",ac20)
    else:
        for name in joints:
            if name.startswith(("AS7_LT_LRM20", "AS7_LT_SRM6")):
                on_helper(g,joints,name,tube)
        g.sections("Outer rack armor rail", "z", [
            (11.74,-4.62,.14,.38,.45),(12.23,-4.66,.41,.48,.58),
            (14.62,-4.69,.39,.58,.74),(15.64,-4.68,.36,.61,.72),(16.29,-4.63,.26,.49,.70)], "Slate",.44)
        g.sections("Inner rack armor rail", "z", [
            (11.88,-2.13,.24,.22,.36),(12.52,-2.15,.41,.29,.47),
            (15.12,-2.10,.42,.31,.63),(15.61,-2.10,.22,.25,.62),(16.21,-2.06,.17,.21,.44)], "Iron",.50)


def arms(g, side, joints):
    lr, reg = ("R",3) if side>0 else ("L",2)
    shoulder_at=joint_location(joints,"UpperArm_"+lr)
    elbow=joint_location(joints,"Forearm_"+lr)
    x, y, z = shoulder_at
    g.on("UpperArm_"+lr, reg)
    g.cylinder("Shoulder joint", (x-side*.77,y,z), (x+side*.69,y,z), 1.05,"Carbon",24)
    g.sections("Pauldron outer casting", "z", [
        (z-1.32,x+side*.36,y,.78,1.16),(z-1.04,x+side*.45,y+.04,1.13,1.40),
        (z+.62,x+side*.32,y-.07,1.26,1.46),(z+1.43,x+side*.06,y-.28,.91,1.11),
        (z+1.66,x-side*.13,y-.32,.58,.86)], "Iron", .38)
    g.sections("Pauldron strike plate", "z", [
        (z-.73,x+side*.37,y+.94,.86,.40),(z-.26,x+side*.37,y+1.04,1.11,.46),
        (z+.69,x+side*.29,y+1.03,1.11,.49),(z+1.03,x+side*.17,y+.91,.83,.36)], "Slate", .40)
    x, y, z = elbow
    g.cylinder("Elbow actuator", (x-side*.83,y,z),(x+side*.89,y,z),.81,"Carbon",24)
    g.on("Forearm_"+lr, reg)
    g.cylinder("Elbow bearing cap",(x+side*.82,y,z),(x+side*1.09,y,z),.57,"Machine",20,.60)
    g.sections("Armor-clad gauntlet", "z", [
        (z-2.24,x+side*.26,y+.42,.83,.88),(z-1.97,x+side*.36,y+.53,1.13,1.22),
        (z-.93,x+side*.42,y+.52,1.44,1.57),(z+.18,x+side*.27,y+.33,1.42,1.50),
        (z+.70,x+side*.09,y+.07,1.14,1.22)], "Iron", .43)
    g.sections("Gauntlet outer vanes", "z", [
        (z-1.80,x+side*1.28,y+.71,.37,.76),(z-1.39,x+side*1.35,y+.63,.54,1.00),
        (z+.02,x+side*1.31,y+.31,.52,.99),(z+.41,x+side*1.13,y+.15,.35,.73)],"Oxide",.39)
    g.sections("Arm laser mount", "y", [
        (y+.73,side*7.06,z-.42,.50,.57),(y+1.8,side*7.10,z-.42,.52,.58),
        (y+2.87,side*7.13,z-.42,.43,.43),(y+3.03,side*7.13,z-.44,.32,.34)], "Slate", .40)
    on_helper(g,joints,"AS7_"+lr+"A_ML",cells)
    gy=y+.07
    g.sections("Fist armored palm","z", [
        (z-2.78,x+side*.42,gy+.37,.77,.70),(z-2.62,x+side*.45,gy+.35,1.,.84),
        (z-2.08,x+side*.42,gy+.31,.94,.91)],"Carbon",.35)
    for i in range(4):
        finger=x+side*.45+(i-1.5)*.40
        g.sections("Paired knuckle plate","z", [
            (z-2.79,finger,gy+.99,.15,.22),(z-2.58,finger,gy+1.08,.195,.27),
            (z-2.24,finger,gy+1.02,.175,.255)],"Slate",.42)


def legs(g, side, joints):
    lr, reg = ("R",5) if side>0 else ("L",4)
    hip = joint_location(joints,"Thigh_"+lr)
    knee = joint_location(joints,"Shin_"+lr)
    ankle = joint_location(joints,"Foot_"+lr)
    hx, hy, hz = hip
    x, y, z = knee
    fx, fy, fz = ankle
    g.on("Thigh_"+lr, reg)
    g.sections("Thigh armored load path","z", [
        (z+.35,x,y,.89,.91),(z+.81,x,y+.01,1.31,1.16),
        (hz-1.75,(x+hx)*.5,hy-.07,1.57,1.47),(hz-.44,hx,hy-.17,1.53,1.39),
        (hz+.23,hx,hy-.16,1.13,1.10)],"Iron",.37)
    g.sections("Raked upper leg cover","z", [
        (z+1.12,x,y+.71,1.00,.57),(z+1.65,x-side*.13,y+.84,1.23,.65),
        (hz-.77,hx,hy+.92,1.26,.67),(hz-.24,hx,hy+.81,.93,.51)],"Slate",.42)
    g.cylinder("Knee pivot",(x-side*1.14,y,z),(x+side*1.19,y,z),.86,"Carbon",24)
    g.cylinder("Knee stop",(x+side*1.16,y,z),(x+side*1.36,y,z),.52,"Machine",20,.59)
    g.on("Shin_"+lr, reg)
    g.sections("Greave", "z", [
        (fz-.29,fx,fy,1.03,.93),(fz+.01,fx,fy,1.47,1.19),
        (fz+.86,fx-side*.15,fy,1.63,1.37),(z-1.20,x+side*.15,y+.02,1.45,1.38),
        (z-.48,x,y,1.27,1.11),(z+.14,x,y,1.01,.94)],"Iron",.48)
    g.sections("Raised shin strike plate","z", [
        (fz+.43,fx,fy+1.08,.93,.41),(fz+.91,fx,fy+1.17,1.18,.48),
        (z-1.14,x,y+1.13,1.12,.51),(z-.50,x,y+1.07,1.01,.47),
        (z+.21,x,y+.97,.74,.36),(z+.38,x,y+.86,.56,.30)],"Slate",.47)
    for i in (-1,1):
        x0=fx+1.11*i
        g.sections("Outer shin sacrificial rail","z", [
            (fz+.62,x0,fy+.58,.31,.48),(fz+1.02,x0,fy+.73,.37,.54),
            (z-1.00,x+1.08*i,y+.64,.32,.55),(z-.51,x+.90*i,y+.58,.28,.41)],"Oxide",.40)
    g.on("Foot_"+lr,reg)
    g.sections("Boot heel block","y", [
        (fy-2.05,fx,.47,1.05,.43),(fy-1.79,fx,.59,1.42,.57),(fy-.87,fx,.83,1.64,.81),
        (fy+.35,fx,.83,1.66,.80),(fy+1.49,fx,.57,1.40,.54)],"Iron",.37)
    for i in (-1,1):
        xx=fx+i*.82
        g.sections("Individual armored toe","y", [
            (fy+.46,xx,.58,.68,.55),(fy+1.29,xx,.50,.75,.48),
            (fy+2.04,xx,.37,.74,.34),(fy+2.26,xx,.29,.55,.25)],"Slate",.35)
        for d in (-1.61,-.93,-.14,.61,1.32,1.97):
            g.sections("Replaceable tread plate","y", [
                (fy+d,xx,.10,.58,.099),(fy+d+.19,xx,.12,.72,.119),
                (fy+d+.39,xx,.11,.60,.109)],"Carbon",.31)
    g.sections("Toe center witness strip","y", [(fy+1.38,fx,.825,.31,.025),
               (fy+1.69,fx,.742,.27,.024),(fy+1.85,fx,.653,.24,.020)],"WitnessMark",.39)


def build(joints):
    g = Assembly()
    hull(g)
    mask(g)
    g.on("Torso", 0)
    for name in ("AS7_CT_ML1", "AS7_CT_ML2"):
        on_helper(g,joints,name,cells)
    for side in (-1, 1):
        shoulder(g,side,joints)
        arms(g,side,joints)
        legs(g,side,joints)
    return g.parts
