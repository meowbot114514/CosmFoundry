"""Build cfp-000048 — ATL-1 Adjustable Telescopic Landing Leg (unified opaque ID).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_cfp_000048_real.py -- Art/CF25R/cfp-000048

The staging asset is posed DEPLOYED for inspection: 24 deg oblique splay, inner piston
extended, foot on the ground; stowed catalogue envelope is 0.5 x 0.5 x 2.8 m.
Mechanism: top trunnion clevis + 8-position tilt sector (9..44 deg step 5, lock pin),
diagonal electro-mechanical trim actuator between base bracket and barrel lug (changes
oblique angle), 2-stage telescopic strut (outer barrel + mid sleeve + inner piston rod),
gimbal foot pad with ablator underside, braided hydraulics + accumulator, data plate.
"""
import sys
from pathlib import Path
from math import pi, sin, cos, radians, atan2, sqrt, degrees
from mathutils import Vector, Matrix

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000048'

K.init_scene('Landing Leg Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
CARBON, CERAMIC, BRASS, WHITE, AMBER, RED, COPPER = M['MB.Carbon'], M['MB.CeramicWhite'], M['MB.Brass'], M['MB.MarkingWhite'], M['MB.AmberAnodized'], M['MB.SafetyRed'], M['MB.CopperBraid']
ABL, HEAT = M['MB.Ablator'], M['MB.HeatTintedInconel']
K.start_group(PART)

T = Matrix.Translation
R = Matrix.Rotation


def mtx(*ops):
    m = Matrix.Identity(4)
    for op in ops:
        m = m @ op
    return m


# ---- leg deployed pose ------------------------------------------------------
PIVOT = Vector((0.0, 0.0, 1.080))
ANGLE_DEG = 24.0
ANG = radians(ANGLE_DEG)
Z_L = Vector((sin(ANG), 0.0, -cos(ANG)))      # along the strut toward the foot
X_L = Vector((cos(ANG), 0.0, sin(ANG)))       # outward normal of the strut
Y_L = Vector((0.0, -1.0, 0.0))                # lateral (world -Y)
F_L = K.frame_at(PIVOT, X_L, Y_L, Z_L)


def leg_matrix(dx=0.0, dy=0.0, dz=0.0):
    return F_L @ T((dx, dy, dz))


def leg_lathe(name, profile, mat, dx=0.0, dy=0.0, n=48, sharp=0.46):
    return K.lathe_at(name, profile, mat, F_L @ T((dx, dy, 0.0)), n=n, sharp=sharp)


def leg_box(name, dx, dy, dz, w, d, h, mat, bevel=0.006, seg=2):
    o = K.box_centered(name, w, d, h, mat, bevel=bevel, segments=seg)
    o.matrix_world = F_L @ T((dx, dy, dz))
    return o


def cyl_y(name, xyz, rad, length, mat, n=28, chamfer=0.003):
    o = K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n)
    o.matrix_world = T(xyz) @ R(pi / 2, 4, 'X')
    return o


def cyl_x(name, xyz, rad, length, mat, n=28, chamfer=0.003):
    o = K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n)
    o.matrix_world = T(xyz) @ R(pi / 2, 4, 'Y')
    return o


def box_xyz(name, xyz, w, d, h, mat, bevel=0.006, seg=2):
    o = K.box_centered(name, w, d, h, mat, bevel=bevel, segments=seg)
    o.matrix_world = T(xyz)
    return o


# ---------------------------------------------------------------------------
# Fixed vehicle-side mounting bracket + trunnion clevis
# ---------------------------------------------------------------------------
box_xyz('Body mounting plate', (-0.185, 0.0, 1.130), 0.070, 0.440, 0.400, AL, bevel=0.014, seg=3)
box_xyz('Mounting plate top flange', (-0.170, 0.0, 1.305), 0.120, 0.320, 0.050, AL, bevel=0.010, seg=2)
for k, (yy, zz) in enumerate(((-0.140, 1.000), (0.140, 1.000), (-0.140, 1.250), (0.140, 1.250),
                              (-0.070, 1.250), (0.070, 1.250))):
    cyl_x(f'Mounting plate bolt {k + 1} washer', (-0.225, yy, zz), 0.026, 0.008, DARK, n=16)
    cyl_x(f'Mounting plate bolt {k + 1}', (-0.234, yy, zz), 0.019, 0.018, STEEL, n=6, chamfer=0.002)
for s in (-1, 1):
    yc = s * 0.105
    ear = K.rounded_rect_prism(f'Trunnion clevis ear {s:+d}', 0.250, 0.320, 0.038, 0.070, TITAN, corner_seg=6, bevel=0.010, bevel_seg=3)
    ear_frame = K.frame_at(Vector((-0.030, yc, 1.085)), Vector((-s, 0, 0)), Vector((0, 0, 1)), Vector((0, s, 0)))
    K.place(ear, ear_frame)
    cyl_y(f'Pivot boss {s:+d}', (0.0, s * 0.126, PIVOT.z), 0.072, 0.020, ANOD, n=28, chamfer=0.004)
K.rod('Trunnion pivot pin', (0.0, -0.158, PIVOT.z), (0.0, 0.158, PIVOT.z), 0.042, STEEL, n=32, chamfer=0.005)
for s in (-1, 1):
    cyl_y(f'Pivot end cap {s:+d}', (0.0, s * 0.170, PIVOT.z), 0.056, 0.022, TITAN, n=28, chamfer=0.004)
K.rod('Pivot lock pin', (-0.030, 0.186, PIVOT.z), (0.085, 0.186, PIVOT.z), 0.010, RED, n=14)
cyl_x('Pivot lock pin ring', (0.092, 0.186, PIVOT.z), 0.024, 0.010, RED, n=18, chamfer=0.003)

# ---------------------------------------------------------------------------
# Tilt sector plate (8 index positions: 9..44 deg step 5, pin at 24 deg)
# ---------------------------------------------------------------------------
SECTOR_ANGLES = [9.0, 14.0, 19.0, 24.0, 29.0, 34.0, 39.0, 44.0]


def sector_plate(name, y0, y1, r0, r1, a0, a1, nseg, mat):
    pts_in = [(PIVOT.x + sin(a0 + (a1 - a0) * i / nseg) * r0,
               PIVOT.z - cos(a0 + (a1 - a0) * i / nseg) * r0) for i in range(nseg + 1)]
    pts_out = [(PIVOT.x + sin(a0 + (a1 - a0) * i / nseg) * r1,
                PIVOT.z - cos(a0 + (a1 - a0) * i / nseg) * r1) for i in range(nseg + 1)]
    verts = []
    for y in (y0, y1):
        for (px, pz) in pts_in:
            verts.append((px, y, pz))
        for (px, pz) in pts_out:
            verts.append((px, y, pz))
    n = nseg + 1
    faces = []
    for i in range(nseg):
        faces.append((i, i + 1, n + i + 1, n + i))                   # y0 face
        faces.append((2 * n + i, 2 * n + i + 1, 3 * n + i + 1, 3 * n + i))  # y1 face
        faces.append((i + 1, i, 2 * n + i, 2 * n + i + 1))           # inner rim r0
        faces.append((n + i, n + i + 1, 3 * n + i + 1, 3 * n + i))   # outer rim r1
    faces.append((0, n, 3 * n, 2 * n))                                # start cap (a0)
    faces.append((nseg, 2 * n + nseg, 3 * n + nseg, n + nseg))        # end cap (a1)
    return K.mesh_obj(name, verts, faces, mat, smooth=False)


sector_plate('Tilt sector plate', -0.152, -0.120, 0.145, 0.262, radians(5.0), radians(48.0), 20, ANOD)
for i, deg in enumerate(SECTOR_ANGLES):
    th = radians(deg)
    p = Vector((PIVOT.x + sin(th) * 0.205, 0.0, PIVOT.z - cos(th) * 0.205))
    cyl_y(f'Tilt index bushing {i + 1}', (p.x, -0.155, p.z), 0.016, 0.010, BRASS, n=18, chamfer=0.002)
    cyl_y(f'Tilt index bore {i + 1}', (p.x, -0.160, p.z), 0.007, 0.004, DARK, n=12, chamfer=0.001)
th_cur = radians(ANGLE_DEG)
p_lock = Vector((PIVOT.x + sin(th_cur) * 0.205, 0.0, PIVOT.z - cos(th_cur) * 0.205))
K.rod('Tilt lock pin', (p_lock.x, -0.146, p_lock.z), (p_lock.x, -0.200, p_lock.z), 0.011, STEEL, n=16)
cyl_y('Tilt lock pin red pull', (p_lock.x, -0.208, p_lock.z), 0.026, 0.016, RED, n=20, chamfer=0.004)

# ---------------------------------------------------------------------------
# Rotating leg head + 2-stage telescopic strut
# ---------------------------------------------------------------------------
leg_box('Leg head block', 0.0, 0.0, 0.010, 0.150, 0.166, 0.170, AL, bevel=0.016, seg=3)
leg_lathe('Leg head collar', [(0.0, 0.085), (0.088, 0.085), (0.096, 0.100), (0.096, 0.165), (0.0, 0.165)], AL, n=48)
# outer barrel
leg_lathe('Outer barrel', [(0.0, 0.160), (0.095, 0.165), (0.105, 0.185), (0.105, 1.560), (0.098, 1.585), (0.0, 1.585)], TITAN, n=48)
# white thermal boot + 2 anodized clamp bands
leg_lathe('Thermal boot', K.ring_profile(0.104, 0.113, 0.260, 1.120, 0.006), CERAMIC, n=56, sharp=0.40)
for k, zc in enumerate((0.360, 1.020)):
    leg_lathe(f'Boot clamp band {k + 1}', K.ring_profile(0.112, 0.120, zc - 0.018, zc + 0.018, 0.004), ANOD, n=56)
    leg_box(f'Boot clamp screw block {k + 1}', 0.122, 0.0, zc, 0.022, 0.036, 0.030, TITAN, bevel=0.004, seg=1)
# barrel upper gland / collar at the head end
leg_lathe('Barrel upper collar', K.ring_profile(0.098, 0.132, 0.185, 0.230, 0.006), ANOD, n=48)
# lower gland nut + wiper for stage 1
leg_lathe('Stage-1 gland nut', [(0.081, 1.550), (0.196, 1.560), (0.202, 1.585), (0.202, 1.632),
                               (0.188, 1.655), (0.081, 1.655)], DARK, n=56, sharp=0.40)
# mid sleeve (stage 2)
leg_lathe('Stage-2 mid sleeve', [(0.0, 1.500), (0.071, 1.500), (0.0775, 1.520), (0.0775, 2.020),
                                 (0.069, 2.050), (0.0, 2.050)], TITAN, n=44)
leg_lathe('Stage-1 wiper seal', K.ring_profile(0.077, 0.103, 1.655, 1.692, 0.004), DARK, n=48)
leg_lathe('Stage-2 stop collar', K.ring_profile(0.079, 0.094, 1.982, 2.028, 0.004), ANOD, n=48)
leg_lathe('Stage-2 gland nut', [(0.050, 2.040), (0.086, 2.045), (0.090, 2.058), (0.090, 2.090),
                                (0.080, 2.105), (0.050, 2.105)], DARK, n=44, sharp=0.40)
# inner piston rod (stage 3)
leg_lathe('Stage-3 piston rod', [(0.0, 1.940), (0.050, 1.940), (0.055, 1.965), (0.055, 2.500),
                                 (0.048, 2.530), (0.0, 2.530)], STEEL, n=40, sharp=0.40)
leg_lathe('Stage-2 wiper seal', K.ring_profile(0.055, 0.082, 2.070, 2.108, 0.004), DARK, n=44)
# rod-end clevis
leg_box('Rod-end clevis', 0.0, 0.0, 2.590, 0.112, 0.124, 0.125, TITAN, bevel=0.018, seg=3)
leg_lathe('Rod-end ball seat', [(0.0, 2.640), (0.050, 2.640), (0.064, 2.660), (0.064, 2.700), (0.0, 2.700)], DARK, n=32)

# ---------------------------------------------------------------------------
# Foot: ball joint + gimbal links + pad with ablator underside
# ---------------------------------------------------------------------------
FOOT_S = 2.70
FOOT = PIVOT + Z_L * FOOT_S
FX, FZ = FOOT.x, FOOT.z
# ball
o = K.lathe('Foot ball joint', K.disc_profile(0.058, 0.090, 0.030), STEEL, n=36, sharp=0.30); o.location = (FX, 0.0, FZ)
# ankle socket housing
K.lathe('Ankle socket housing', [(0.0, FZ + 0.040), (0.072, FZ + 0.040), (0.105, FZ - 0.012),
                                 (0.125, FZ - 0.062), (0.110, FZ - 0.090), (0.0, FZ - 0.090)], TITAN, n=48, loc=(FX, 0, 0), sharp=0.40)
ZT = FZ - 0.060
# main foot pad
pad = [(0.0, ZT + 0.032), (0.070, ZT + 0.028), (0.135, ZT + 0.014), (0.215, ZT + 0.004),
       (0.250, ZT - 0.016), (0.250, ZT - 0.054), (0.232, ZT - 0.072), (0.0, ZT - 0.072)]
K.lathe('Foot pad', pad, TITAN, n=96, loc=(FX, 0, 0), sharp=0.42)
# ablator underside + retaining ring
K.lathe('Foot ablator', K.disc_profile(0.228, 0.018, 0.004), ABL, n=72, loc=(FX, 0, ZT - 0.080), sharp=0.40)
K.lathe('Foot ablator retainer', K.ring_profile(0.226, 0.250, ZT - 0.078, ZT - 0.060, 0.004), DARK, n=80)
# pad ribs + rim bolts
for k in range(4):
    th = radians(45.0 + 90.0 * k)
    o = K.box_centered(f'Foot pad rib {k + 1}', 0.036, 0.200, 0.022, TITAN, bevel=0.006, segments=2)
    o.matrix_world = T((FX, 0.0, ZT + 0.030)) @ R(th, 4, 'Z') @ T((0.0, 0.135, 0.0))
for k in range(8):
    th = radians(22.5 + 45.0 * k)
    loc = (FX + sin(th) * 0.205, -cos(th) * 0.205, ZT + 0.004)
    K.lathe(f'Foot rim bolt {k + 1}', K.disc_profile(0.016, 0.014, 0.003), STEEL, n=6, loc=loc, smooth=False)
# 3 gimbal links from pad top to the ankle socket
for k in range(3):
    th = radians(0.0 + 120.0 * k)
    p0 = Vector((FX + sin(th) * 0.165, -cos(th) * 0.165, ZT + 0.032))
    p1 = Vector((FX + sin(th) * 0.070, -cos(th) * 0.070, FZ - 0.020))
    K.rod(f'Gimbal link {k + 1}', p0, p1, 0.015, STEEL, n=14)
    b0 = K.lathe(f'Gimbal link {k + 1} lower end', K.disc_profile(0.026, 0.032, 0.004), BRASS, n=18)
    b0.location = p0
    b1 = K.lathe(f'Gimbal link {k + 1} upper end', K.disc_profile(0.024, 0.030, 0.004), BRASS, n=18)
    b1.location = p1

# ---------------------------------------------------------------------------
# Hydraulics: accumulator + fittings + braided hoses on the outer barrel
# ---------------------------------------------------------------------------
leg_lathe('Accumulator body', [(0.0, 0.560), (0.040, 0.575), (0.045, 0.600), (0.045, 0.860),
                               (0.040, 0.885), (0.0, 0.900)], ANOD, dx=0.152, dy=-0.078, n=32)
for k, zc in enumerate((0.600, 0.860)):
    leg_lathe(f'Accumulator clamp band {k + 1}', K.ring_profile(0.044, 0.052, zc - 0.016, zc + 0.016, 0.003), DARK, dx=0.152, dy=-0.078, n=28)
    leg_box(f'Accumulator clamp arm {k + 1}', 0.116, -0.042, zc, 0.085, 0.050, 0.028, ANOD, bevel=0.005, seg=1)
o = K.lathe('Accumulator top fitting', K.disc_profile(0.020, 0.045, 0.004), BRASS, n=18)
o.matrix_world = F_L @ T((0.152, -0.078, 0.920))
for k, (lx, lz) in enumerate(((0.105, 0.315), (0.105, 1.430))):
    o = K.lathe(f'Barrel hydraulic fitting {k + 1}', K.disc_profile(0.024, 0.060, 0.005), BRASS, n=18)
    o.matrix_world = F_L @ T((lx + 0.020, 0.0, lz)) @ R(pi / 2, 4, 'Y')
# braided hoses (accumulator -> barrel fittings and accumulator top)
pts_a = [F_L @ Vector((0.152, -0.078, 0.925)), F_L @ Vector((0.172, -0.040, 0.985)), F_L @ Vector((0.168, 0.0, 0.930)), F_L @ Vector((0.130, 0.0, 0.360 - 0.045))]
K.pipe_smooth('Hose A (accumulator to upper barrel port)', pts_a, 0.011, COPPER, res=1, samples=8)
pts_b = [F_L @ Vector((0.152, -0.078, 0.565)), F_L @ Vector((0.150, -0.045, 0.470)), F_L @ Vector((0.136, 0.0, 0.520)), F_L @ Vector((0.130, 0.0, 1.430))]
K.pipe_smooth('Hose B (accumulator to lower barrel port)', pts_b, 0.011, COPPER, res=1, samples=8)
for k, zc in enumerate((0.72, 1.14, 1.38)):
    leg_box(f'Hose clip {k + 1}', 0.120, -0.012, zc, 0.026, 0.040, 0.024, DARK, bevel=0.004, seg=1)

# ---------------------------------------------------------------------------
# Diagonal oblique-angle trim actuator (anchor A -> barrel lug B)
# ---------------------------------------------------------------------------
anchor_bracket = box_xyz('Trim actuator anchor bracket', (-0.166, 0.0, 0.890), 0.080, 0.160, 0.100, AL, bevel=0.010, seg=2)
for s in (-1, 1):
    box_xyz(f'Trim actuator clevis ear {s:+d}', (-0.135, s * 0.050, 0.870), 0.060, 0.026, 0.080, TITAN, bevel=0.008, seg=2)
A = Vector((-0.135, 0.0, 0.870))
B = PIVOT + Z_L * 0.550 + X_L * (-0.140)
cyl_y('Trim actuator anchor pin', A, 0.018, 0.140, STEEL, n=18, chamfer=0.003)
# barrel lug from outer barrel to B (in leg local coords B has dx=-0.140, z=0.550)
leg_box('Trim actuator barrel lug', -0.115, 0.0, 0.550, 0.085, 0.070, 0.070, TITAN, bevel=0.008, seg=2)
leg_box('Trim actuator barrel saddle', -0.070, 0.0, 0.550, 0.070, 0.110, 0.060, ANOD, bevel=0.008, seg=2)
cyl_y('Trim actuator rod-end pin', B, 0.016, 0.120, STEEL, n=16, chamfer=0.003)

e_axis = (B - A).normalized()
length_ab = (B - A).length
y_j = Vector((0.0, -1.0, 0.0))
x_j = y_j.cross(e_axis).normalized()
F_J = K.frame_at(A, x_j, y_j, e_axis)

# eye at A, gearbox, motor, outer screw tube, threaded rod, eye at B
o = K.lathe('Trim actuator anchor eye', K.disc_profile(0.034, 0.070, 0.007), TITAN, n=24)
o.matrix_world = F_J @ R(pi / 2, 4, 'X')
o = K.box_centered('Trim actuator gearbox', 0.092, 0.082, 0.100, ANOD, bevel=0.010, segments=2)
o.matrix_world = F_J @ T((0, 0, 0.100))
# motor can offset beside the gearbox
o = K.lathe('Trim actuator motor', K.disc_profile(0.034, 0.150, 0.006), DARK, n=28)
o.matrix_world = F_J @ T((0.070, 0.0, 0.125)) @ R(pi / 2, 4, 'X')
o = K.box_centered('Trim actuator motor mount', 0.050, 0.060, 0.060, TITAN, bevel=0.006, segments=2)
o.matrix_world = F_J @ T((0.040, 0.0, 0.105))
o = K.lathe('Trim actuator outer tube', K.disc_profile(0.028, 0.190, 0.005), ANOD, n=28)
o.matrix_world = F_J @ T((0, 0, 0.245))
o = K.lathe('Trim actuator tube nut', K.disc_profile(0.034, 0.026, 0.004), BRASS, n=6, smooth=False)
o.matrix_world = F_J @ T((0, 0, 0.165))
o = K.lathe('Trim actuator threaded rod', K.disc_profile(0.015, 0.145, 0.003), STEEL, n=20)
o.matrix_world = F_J @ T((0, 0, 0.345))
for k, dz in enumerate((0.300, 0.335, 0.370)):
    o = K.lathe(f'Trim actuator thread ring {k + 1}', K.disc_profile(0.019, 0.010, 0.002), STEEL, n=20)
    o.matrix_world = F_J @ T((0, 0, dz))
o = K.lathe('Trim actuator rod-end eye', K.disc_profile(0.030, 0.058, 0.006), TITAN, n=22)
o.matrix_world = F_J @ T((0, 0, length_ab - 0.020)) @ R(pi / 2, 4, 'X')
# actuator cable to a connector block on the anchor bracket
box_xyz('Trim actuator connector block', (-0.195, -0.070, 0.935), 0.070, 0.060, 0.050, ANOD, bevel=0.006, seg=2)
cyl_y('Trim actuator connector plug', (-0.195, -0.108, 0.935), 0.019, 0.024, BRASS, n=18)
c0 = F_J @ Vector((0.085, 0.0, 0.165)); c1 = Vector((-0.195, -0.070, 0.935))
K.pipe_smooth('Trim actuator cable', [c0, (c0 + c1) * 0.5 + Vector((0.03, -0.03, 0.02)), c1], 0.009, COPPER, res=1, samples=8)

# ---------------------------------------------------------------------------
# Markings
# ---------------------------------------------------------------------------
# data plate on the thermal boot, facing outward (+X_L); narrow enough to sit on the Ø0.23 m boot
F_TXT = K.frame_at(F_L @ Vector((0.1145, 0.0, 0.700)), Y_L, Z_L, X_L)
plate = K.rounded_rect_prism('Leg data plate', 0.172, 0.290, 0.012, 0.022, ANOD, corner_seg=4, bevel=0.004)
K.place(plate, F_TXT, dz=0.008)
K.local_text('ATL-1', F_TXT, 0.0, 0.086, 0.016, 0.048, WHITE)
K.local_text('TELESCOPIC LEG', F_TXT, 0.0, 0.034, 0.016, 0.026, WHITE)
K.local_text('2-STAGE  /  24° OBLIQUE', F_TXT, 0.0, -0.022, 0.016, 0.013, WHITE)
K.local_text('MAX 22 m/s  ADJ 9°-44°', F_TXT, 0.0, -0.058, 0.016, 0.012, WHITE)
strip = K.box_centered('Leg data plate amber strip', 0.095, 0.010, 0.004, AMBER, bevel=0.001, segments=1)
K.place(strip, F_TXT, dx=-0.032, dy=0.120, dz=0.015)
for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
    b = K.lathe(f'Leg data plate screw {k + 1}', K.disc_profile(0.007, 0.007, 0.0015), STEEL, n=6, smooth=False)
    K.place(b, F_TXT, dx=sx * 0.068, dy=sy * 0.126, dz=0.016)
# amber witness band at the foot end of the boot
leg_lathe('Boot warning band', K.ring_profile(0.112, 0.1145, 1.095, 1.120, 0.001), AMBER, n=56)
# angle tick marks around the sector plate
for i, deg in enumerate((9.0, 19.0, 29.0, 39.0)):
    th = radians(deg)
    o = K.box_centered(f'Angle tick {deg:.0f}', 0.014, 0.008, 0.030, WHITE, bevel=0.0, segments=1)
    o.matrix_world = T((PIVOT.x, -0.158, PIVOT.z)) @ R(-th, 4, 'Y') @ T((0.0, 0.0, -0.280))

# ---------------------------------------------------------------------------
# Bake / export (origin centred to final bounding box)
# ---------------------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, 1.62, 0.50, 2.80, center_origin=True, assert_bounds=False)
Wd = round(bounds['x'][1] - bounds['x'][0], 4)
Dd = round(bounds['y'][1] - bounds['y'][0], 4)
Hd = round(bounds['z'][1] - bounds['z'][0], 4)
C = Vector(stats['center_origin_shift'])
print('BOUNDS', PART, bounds, 'dims', Wd, Dd, Hd, 'center', C, flush=True)
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), Wd, Dd, Hd)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X0-REC-LEG-ATL1-A',
    'display_name': 'Adjustable Telescopic Landing Leg',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'outboard': '+X'},
    'pose': 'deployed for inspection: 24 deg oblique splay, piston extended, foot grounded',
    'envelope_m': {'deployed_x_width': Wd, 'deployed_y_depth': Dd, 'deployed_z_height': Hd,
                   'stowed_catalog_m': [0.5, 0.5, 2.8], 'diameter': Dd, 'height': Hd},
    'tilt': {
        'pivot_local_before_centering_m': [round(PIVOT.x, 3), round(PIVOT.y, 3), round(PIVOT.z, 3)],
        'pivot_centered_m': [round(PIVOT.x - C.x, 4), round(PIVOT.y - C.y, 4), round(PIVOT.z - C.z, 4)],
        'center_origin_shift_m': [round(c, 5) for c in stats['center_origin_shift']],
        'deployed_oblique_angle_deg': ANGLE_DEG,
        'adjustable_index_angles_deg': SECTOR_ANGLES,
        'lock_pin_angle_deg': ANGLE_DEG,
        'angle_trim_actuator': {'anchor_m': [round(A.x, 3), round(A.y, 3), round(A.z, 3)],
                                'barrel_lug_m': [round(B.x, 3), round(B.y, 3), round(B.z, 3)],
                                'length_m': round(length_ab, 3), 'type': 'electro-mechanical screw jack'},
    },
    'telescoping': {'stages': 2, 'outer_barrel_length_m': 1.42, 'mid_sleeve_length_m': 0.55,
                    'piston_rod_length_m': 0.59, 'stroke_m': 0.90,
                    'gland_nuts': 2, 'wiper_seals': 2, 'stop_collar': True},
    'foot': {'pad_diameter_m': 0.50, 'pad_z_local_m': round(FZ, 3), 'ball_joint': True,
             'gimbal_links': 3, 'ablator_underside': True},
    'main_components': [
        {'key': 'mount', 'description': 'Al-Li body mounting plate (6 bolts) with titanium trunnion clevis ears, 84 mm pivot pin and red lock pin'},
        {'key': 'tilt_sector', 'description': 'Anodized tilt sector plate with 8 brass index bushings (9..44 deg step 5) and red pull-pin at 24 deg'},
        {'key': 'trim_actuator', 'description': 'Diagonal electro-mechanical screw-jack actuator from base bracket to barrel lug (changes the oblique angle)'},
        {'key': 'strut', 'description': '2-stage telescopic strut: titanium outer barrel with ceramic thermal boot + 2 clamp bands, stage-2 mid sleeve, steel piston rod, 2 gland nuts + wiper seals'},
        {'key': 'hydraulics', 'description': 'Accumulator with 2 clamp arms, 2 barrel hydraulic fittings, 2 braided hoses with 3 clips'},
        {'key': 'foot', 'description': 'Gimbal foot: ball joint, ankle socket, 0.50 m titanium pad with 4 ribs, 8 rim bolts, ablator underside and 3 gimbal links'},
        {'key': 'markings', 'description': 'ATL-1 TELESCOPIC LEG data plate (2-stage / 24 deg oblique / max 22 m/s / adj 9-44 deg), amber witness band'},
    ],
    'statistics': {'triangles': stats['triangles'], 'vertices': stats['vertices'],
                   'material_slots': stats['slots'], 'editable_components': stats['components'],
                   'max_radius_m': stats['max_radius_m'], 'z_min_m': stats['min_z'], 'z_max_m': stats['max_z'],
                   'original_bounds_m': {'x': list(bounds['x']), 'y': list(bounds['y']), 'z': list(bounds['z'])}},
}
K.write_json(OUT / 'mechanisms.json', mechanisms)

# ---------------------------------------------------------------------------
# Studio renders / save (cameras specified in original world coords, shifted by -C)
# ---------------------------------------------------------------------------
st = K.Studio(floor_z=bounds['z'][0] - C.z - 0.002, lights_scale=1.0)
st.render(OUT, PART, (2.35 - C.x, -3.95 - C.y, 0.85 - C.z), (0.45 - C.x, 0.0, -0.02 - C.z), 48.0, 1300, 1500)
st.render(OUT, PART + '_angle', (1.05 - C.x, -1.72 - C.y, 1.72 - C.z), (-0.03 - C.x, -0.05 - C.y, 1.02 - C.z), 64.0, 1400, 1100)
st.render(OUT, PART + '_foot', (2.35 - C.x, -2.00 - C.y, -0.72 - C.z), (0.95 - C.x, 0.0, -1.12 - C.z), 60.0, 1400, 1100)
st.render(OUT, PART + '_trim', (-0.10 - C.x, -1.85 - C.y, 0.80 - C.z), (0.05 - C.x, 0.0, 0.72 - C.z), 58.0, 1400, 1050)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
