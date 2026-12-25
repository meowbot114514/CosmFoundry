"""Build cfp-000049 — Quad RCS Nozzle Block (4-nozzle attitude control thruster block).

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_cfp_000049_real.py -- Art/CF25R/cfp-000049

Conventions: mount base faces local -X (vehicle side), +X is outboard, +Z up.
Four small pressure-fed thruster nozzles (firing +Z, -Z, +Y, -Y, each canted 35 deg
outboard) on a common manifold block: Al-Li mounting plate with 4 bolts + 2 dowels,
thermal pad, Ti/Inconel thruster bodies, radiation-cooled Inconel bells with heat-tinted
exit lips and carbon-carbon liners, 2 redundant solenoid valves, propellant inlet with
red protective cap, braided harness to a 6-pin connector box, gold MLI blanket + straps,
data plate. FBX is unit-cube mapped to the final bounding box (origin at bbox centre).
"""
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector, Matrix

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000049'

K.init_scene('RCS Nozzle Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
BRASS, WHITE, RED, COPPER, GOLD = M['MB.Brass'], M['MB.MarkingWhite'], M['MB.SafetyRed'], M['MB.CopperBraid'], M['MB.GoldMLI']
INCONEL, HEAT, CC = M['MB.Inconel718'], M['MB.HeatTintedInconel'], M['MB.CarbonCarbon']
K.start_group(PART)

T = Matrix.Translation
R = Matrix.Rotation


def mtx(*ops):
    m = Matrix.Identity(4)
    for op in ops:
        m = m @ op
    return m


def box_xyz(name, xyz, w, d, h, mat, bevel=0.006, seg=2):
    o = K.box_centered(name, w, d, h, mat, bevel=bevel, segments=seg)
    o.matrix_world = T(xyz)
    return o


def cyl_x(name, xyz, rad, length, mat, n=28, chamfer=0.003):
    o = K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n)
    o.matrix_world = T(xyz) @ R(pi / 2, 4, 'Y')
    return o


def cyl_z(name, xyz, rad, length, mat, n=28, chamfer=0.003):
    return K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n, loc=xyz)


def cyl_prof(rad, t0, t1, ch=0.0025):
    c = min(ch, (t1 - t0) * 0.25, rad * 0.2)
    return [(0.0, t0), (rad - c, t0), (rad, t0 + c), (rad, t1 - c), (rad - c, t1), (0.0, t1)]


def frame_along(S, d):
    z = Vector(d).normalized()
    ref = Vector((0, 0, 1)) if abs(z.z) < 0.9 else Vector((0, 1, 0))
    x = ref.cross(z).normalized()
    y = z.cross(x)
    return K.frame_at(Vector(S), x, y, z)


# ---------------------------------------------------------------------------
# Mounting plate (local -X faces the vehicle), thermal pad, manifold block
# ---------------------------------------------------------------------------
PLATE_X0, PLATE_X1 = -0.200, -0.160
box_xyz('Mounting plate', (-0.180, 0.0, 0.0), 0.040, 0.300, 0.290, AL, bevel=0.012, seg=3)
# mounting bolts on the outboard face of the plate (4 corners) + 2 dowel pins
for k, (yy, zz) in enumerate(((-0.118, 0.108), (0.118, 0.108), (-0.118, -0.108), (0.118, -0.108))):
    cyl_x(f'Mounting bolt {k + 1} washer', (-0.152, yy, zz), 0.021, 0.008, DARK, n=16)
    cyl_x(f'Mounting bolt {k + 1}', (-0.142, yy, zz), 0.016, 0.014, STEEL, n=6, chamfer=0.002)
for k, zz in enumerate((-0.125, 0.125)):
    cyl_x(f'Dowel pin {k + 1}', (-0.150, 0.0, zz), 0.010, 0.026, STEEL, n=14)
# thermal insulator pad + central titanium manifold block
box_xyz('Thermal pad', (-0.148, 0.0, 0.0), 0.020, 0.220, 0.200, ANOD, bevel=0.005, seg=2)
box_xyz('Manifold block', (-0.062, 0.0, 0.0), 0.150, 0.150, 0.150, TITAN, bevel=0.014, seg=3)
# 4 load gussets from plate to block
for k, (sy, sz) in enumerate(((1, 1), (1, -1), (-1, 1), (-1, -1))):
    o = K.box_centered(f'Mount gusset {k + 1}', 0.045, 0.085, 0.016, AL, bevel=0.005, segments=2)
    o.matrix_world = T((-0.140, 0.0, 0.0)) @ R(0.0, 4, 'X') @ T((0.0, sy * 0.058, sz * 0.058)) @ R(-sy * sz * pi / 4, 4, 'X')

# ---------------------------------------------------------------------------
# 4 canted thruster nozzles
# ---------------------------------------------------------------------------
CANT = radians(35.0)
S_CANT, C_CANT = sin(CANT), cos(CANT)
THRUSTERS = [
    ('T1 +Z', (-0.030, 0.0, 0.075), (S_CANT, 0.0, C_CANT)),
    ('T2 -Z', (-0.030, 0.0, -0.075), (S_CANT, 0.0, -C_CANT)),
    ('T3 +Y', (-0.030, 0.075, 0.0), (S_CANT, C_CANT, 0.0)),
    ('T4 -Y', (-0.030, -0.075, 0.0), (S_CANT, -C_CANT, 0.0)),
]
T_TOTAL = 0.180


def bell_r(u, r_throat=0.022, r_exit=0.041):
    return r_throat + (r_exit - r_throat) * (u ** 0.62)


for idx, (label, S, d) in enumerate(THRUSTERS, start=1):
    F = frame_along(S, d)
    # mounting collar + flange bolts
    K.lathe_at(f'{label} mounting collar', cyl_prof(0.032, 0.0, 0.022, 0.003), ANOD, F, n=32, sharp=0.42)
    for b in range(6):
        ang = radians(30.0 + 60.0 * b)
        p = Vector((0.036 * cos(ang), 0.036 * sin(ang), 0.012))
        bolt = K.lathe(f'{label} collar bolt {b + 1}', K.disc_profile(0.006, 0.008, 0.001), STEEL, n=6, smooth=False)
        bolt.matrix_world = F @ T(p)
    # valve / injector body + injector head
    K.lathe_at(f'{label} thruster body', cyl_prof(0.026, 0.022, 0.070, 0.003), TITAN, F, n=32, sharp=0.42)
    K.lathe_at(f'{label} injector head', cyl_prof(0.031, 0.070, 0.088, 0.004), INCONEL, F, n=32, sharp=0.42)
    # catalyst / combustion chamber with 2 heater bands
    K.lathe_at(f'{label} chamber', cyl_prof(0.030, 0.088, 0.116, 0.004), INCONEL, F, n=32, sharp=0.42)
    for hb, tz in enumerate((0.095, 0.108)):
        K.lathe_at(f'{label} heater band {hb + 1}', K.ring_profile(0.030, 0.0335, tz - 0.004, tz + 0.004, 0.001), GOLD, F, n=28, sharp=0.38)
    # throat ring
    K.lathe_at(f'{label} throat ring', K.ring_profile(0.018, 0.032, 0.112, 0.122, 0.003), DARK, F, n=32, sharp=0.40)
    # radiation-cooled bell nozzle (closed outer+inner loop)
    t0, t1 = 0.118, T_TOTAL
    outer = []
    inner = []
    steps = 7
    for j in range(steps + 1):
        u = j / steps
        r = bell_r(u)
        outer.append((r, t0 + (t1 - t0) * u))
        inner.append((r - 0.006, t0 + (t1 - t0) * u))
    K.lathe_at(f'{label} bell nozzle', outer + list(reversed(inner)), HEAT, F, n=36, sharp=0.42)
    # carbon-carbon inner liner ring visible at the exit
    K.lathe_at(f'{label} liner ring', K.ring_profile(bell_r(1.0) - 0.0075, bell_r(1.0) - 0.0055, 0.158, T_TOTAL - 0.002, 0.0004), CC, F, n=36, sharp=0.38)
    # exit lip + 2 stiffener hoops
    K.lathe_at(f'{label} exit lip', K.ring_profile(0.040, 0.047, T_TOTAL - 0.007, T_TOTAL + 0.003, 0.002), INCONEL, F, n=36, sharp=0.38)
    for hk, u in enumerate((0.36, 0.68)):
        tz = t0 + (t1 - t0) * u
        rr = bell_r(u)
        K.lathe_at(f'{label} bell hoop {hk + 1}', K.ring_profile(rr - 0.001, rr + 0.003, tz - 0.0025, tz + 0.0025, 0.001), INCONEL, F, n=36, sharp=0.38)
    # short propellant feed stub from manifold block into the thruster body
    body_in = F @ Vector((0.0, 0.0, 0.050))
    block_pt = Vector((-0.050, S[1] * 0.72, S[2] * 0.72))
    K.rod(f'{label} feed tube', block_pt, body_in, 0.0085, STEEL, n=14, chamfer=0.0015)
    nut = K.lathe(f'{label} feed nut', K.disc_profile(0.014, 0.016, 0.002), BRASS, n=6, smooth=False)
    nut.matrix_world = F @ T((0.0, 0.030, 0.050)) @ R(pi / 2, 4, 'Y')

# ---------------------------------------------------------------------------
# 2 redundant solenoid valves + propellant inlet + harness
# ---------------------------------------------------------------------------
for k, yy in enumerate((0.094, -0.094)):
    K.lathe(f'Valve {k + 1} body', cyl_prof(0.029, -0.062, 0.062, 0.006), ANOD, n=28, loc=(-0.040, yy, 0.0), sharp=0.42)
    for s in (-1, 1):
        K.lathe(f'Valve {k + 1} end cap {s:+d}', K.disc_profile(0.032, 0.016, 0.004), DARK, n=28, loc=(-0.040, yy, s * 0.068))
        K.lathe(f'Valve {k + 1} union nut {s:+d}', K.disc_profile(0.017, 0.018, 0.003), BRASS, n=6, loc=(-0.040, yy, s * 0.083), smooth=False)
    # coil connector + braided harness to the connector box
    box_xyz(f'Valve {k + 1} connector', (-0.040, yy, 0.098), 0.034, 0.042, 0.028, DARK, bevel=0.004, seg=2)
    c0 = Vector((-0.040, yy * 0.96, 0.106)); c1 = Vector((-0.150, -0.090, -0.050))
    mid = Vector((-0.075, yy * 0.60, 0.150 if k == 0 else 0.128))
    mid2 = Vector((-0.135, yy * 0.25 - 0.05, 0.060))
    K.pipe_smooth(f'Valve {k + 1} harness', [c0, mid, mid2, c1], 0.0075, COPPER, res=1, samples=8)
# propellant inlet with red protective cap (bottom of manifold)
K.rod('Propellant inlet stub', (-0.080, 0.0, -0.075), (-0.080, 0.0, -0.112), 0.019, STEEL, n=22)
K.lathe('Propellant inlet fitting', K.disc_profile(0.026, 0.028, 0.004), BRASS, n=6, loc=(-0.080, 0.0, -0.112), smooth=False)
box_xyz('Propellant inlet cap', (-0.080, 0.0, -0.134), 0.052, 0.052, 0.020, RED, bevel=0.006, seg=2)
K.pipe('Inlet cap tether', [(-0.100, 0.012, -0.140), (-0.112, 0.030, -0.128), (-0.116, 0.040, -0.100)], 0.0035, STEEL, res=1)
# electrical connector box on the lower corner of the mounting plate
box_xyz('Harness connector box', (-0.146, -0.092, -0.088), 0.042, 0.070, 0.085, ANOD, bevel=0.008, seg=2)
box_xyz('Harness connector face', (-0.123, -0.092, -0.088), 0.010, 0.056, 0.066, DARK, bevel=0.003, seg=1)
for k, (dy, dz) in enumerate(((-0.016, 0.018), (0.0, 0.018), (0.016, 0.018), (-0.016, -0.004), (0.0, -0.004), (0.016, -0.004), (-0.016, -0.026), (0.0, -0.026), (0.016, -0.026))):
    cyl = K.lathe(f'Harness connector pin {k + 1}', K.disc_profile(0.004, 0.010, 0.0008), BRASS, n=8)
    cyl.matrix_world = T((-0.116, -0.092 + dy, -0.088 + dz)) @ R(pi / 2, 4, 'Y')

# ---------------------------------------------------------------------------
# Gold MLI blanket + anodized tie straps + data plate
# ---------------------------------------------------------------------------
box_xyz('MLI top blanket', (-0.062, 0.0, 0.079), 0.138, 0.142, 0.010, GOLD, bevel=0.004, seg=2)
box_xyz('MLI bottom blanket', (-0.062, 0.0, -0.079), 0.138, 0.142, 0.010, GOLD, bevel=0.004, seg=2)
for k, xc in enumerate((-0.108, -0.026)):
    for j, (dy, dz, w, d, h) in enumerate(((0, 0.086, 0.020, 0.160, 0.009), (0, -0.086, 0.020, 0.160, 0.009),
                                            (0.081, 0, 0.020, 0.009, 0.162), (-0.081, 0, 0.020, 0.009, 0.162))):
        box_xyz(f'Tie strap {k + 1}-{j + 1}', (xc, dy, dz), w, d, h, ANOD, bevel=0.002, seg=1)
# small buckle blocks on the straps
for k, xc in enumerate((-0.108, -0.026)):
    box_xyz(f'Tie strap buckle {k + 1}', (xc, 0.0, 0.094), 0.026, 0.034, 0.014, TITAN, bevel=0.003, seg=1)
# data plate on the outboard face of the manifold block
F_TXT = K.frame_at(Vector((0.014, 0.0, 0.0)), Vector((0, 1, 0)), Vector((0, 0, 1)), Vector((1, 0, 0)))
plate = K.rounded_rect_prism('RCS data plate', 0.100, 0.044, 0.008, 0.010, ANOD, corner_seg=4, bevel=0.002)
K.place(plate, F_TXT, dz=0.004)
K.local_text('RCS-4Q', F_TXT, 0.0, 0.004, 0.010, 0.020, WHITE)
t = K.local_text('4 x 220 N', F_TXT, 0.0, -0.016, 0.010, 0.0085, WHITE); t.data.extrude = 0.0005

# ---------------------------------------------------------------------------
# Bake / export (origin centred to final bounding box)
# ---------------------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, 0.30, 0.47, 0.47, center_origin=True, assert_bounds=False)
Wd = round(bounds['x'][1] - bounds['x'][0], 4)
Dd = round(bounds['y'][1] - bounds['y'][0], 4)
Hd = round(bounds['z'][1] - bounds['z'][0], 4)
C = Vector(stats['center_origin_shift'])
print('BOUNDS', PART, bounds, 'dims', Wd, Dd, Hd, 'center', C, flush=True)
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), Wd, Dd, Hd)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X0-RCS-RCSBLOCK-QUAD4-A',
    'display_name': 'Quad RCS Nozzle Block',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'outboard': '+X', 'mount_face': '-X'},
    'envelope_m': {'x_depth': Wd, 'y_width': Dd, 'z_height': Hd, 'diameter': Dd, 'height': Hd},
    'mount': {'face_local': '-X', 'bolts': 4, 'dowel_pins': 2, 'center_origin_shift_m': [round(c, 5) for c in C]},
    'thrusters': [
        {'id': 'T1', 'fires': '+Z', 'cant_outboard_deg': 35.0, 'exit_diameter_m': 0.082, 'thrust_n': 220.0},
        {'id': 'T2', 'fires': '-Z', 'cant_outboard_deg': 35.0, 'exit_diameter_m': 0.082, 'thrust_n': 220.0},
        {'id': 'T3', 'fires': '+Y', 'cant_outboard_deg': 35.0, 'exit_diameter_m': 0.082, 'thrust_n': 220.0},
        {'id': 'T4', 'fires': '-Y', 'cant_outboard_deg': 35.0, 'exit_diameter_m': 0.082, 'thrust_n': 220.0},
    ],
    'propellant': {'type': 'monopropellant (hydrazine) pressure-fed', 'inlet': 'bottom of manifold (-Z) with red protective cap',
                   'isolated_by': '2 redundant solenoid valves'},
    'main_components': [
        {'key': 'mount', 'description': 'Al-Li mounting plate (4 bolts + 2 dowels), anode thermal pad, 4 load gussets'},
        {'key': 'manifold', 'description': 'Titanium manifold block with gold MLI blankets and 2 anodized tie straps'},
        {'key': 'nozzles', 'description': '4 canted (35 deg outboard) thruster assemblies: Ti body, Inconel injector/chamber, 2 gold heater bands, heat-tinted Inconel bell (exit 82 mm) with Inconel lip, 2 bell hoops, carbon-carbon liner ring'},
        {'key': 'valves', 'description': '2 redundant solenoid valves with end caps, brass union nuts and braided harness'},
        {'key': 'feed', 'description': '4 steel feed tubes with brass nuts; bottom propellant inlet with brass fitting and red protective cap on tether'},
        {'key': 'harness', 'description': 'Anodized 9-pin connector box with brass pins on the lower mounting-plate corner'},
        {'key': 'markings', 'description': 'RCS-4Q / 4 x 220 N data plate'},
    ],
    'statistics': {'triangles': stats['triangles'], 'vertices': stats['vertices'],
                   'material_slots': stats['slots'], 'editable_components': stats['components'],
                   'max_radius_m': stats['max_radius_m'], 'z_min_m': stats['min_z'], 'z_max_m': stats['max_z'],
                   'original_bounds_m': {'x': list(bounds['x']), 'y': list(bounds['y']), 'z': list(bounds['z'])}},
}
K.write_json(OUT / 'mechanisms.json', mechanisms)

# ---------------------------------------------------------------------------
# Studio renders / save (cameras in original coords, shifted by -C)
# ---------------------------------------------------------------------------
st = K.Studio(floor_z=bounds['z'][0] - C.z - 0.08, lights_scale=1.0)
st.render(OUT, PART, (0.78 - C.x, -0.92 - C.y, 0.52 - C.z), (0.0 - C.x, 0.0 - C.y, 0.0 - C.z), 58.0, 1500, 1200, floor=False)
st.render(OUT, PART + '_nozzle', (0.52 - C.x, -0.56 - C.y, 0.56 - C.z), (-0.02 - C.x, 0.03 - C.y, 0.11 - C.z), 68.0, 1400, 1100, floor=False)
st.render(OUT, PART + '_mount', (-0.80 - C.x, -0.55 - C.y, 0.38 - C.z), (0.0 - C.x, 0.0 - C.y, 0.0 - C.z), 56.0, 1400, 1150, floor=False)
st.render(OUT, PART + '_top', (0.10 - C.x, -0.18 - C.y, 0.95 - C.z), (0.0 - C.x, 0.0 - C.y, 0.0 - C.z), 54.0, 1300, 1250, floor=False)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
