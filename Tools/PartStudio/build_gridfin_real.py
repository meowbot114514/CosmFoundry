"""Build cfp-000006 — 2.5 m Class Grid Fin, CF25R realistic hardware.

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_gridfin_real.py -- Art/CF25R/cfp-000006

Titanium waffle grid fin (5 x 5 cells) in a rounded box frame with heat-tinted leading
edge, root hinge shaft + bearings at the root edge, Al-Li body mounting bracket, an
electro-mechanical actuator pack with crank / pushrod linkage, braided harness, data plate.
The FBX is unit-cube mapped to the final bounding box (origin at bbox centre).
"""
import sys
from pathlib import Path
from math import pi, radians, sin, cos
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000006'

K.init_scene('Grid Fin Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
CARBON, CERAMIC, BRASS, WHITE, AMBER, RED, COPPER = M['MB.Carbon'], M['MB.CeramicWhite'], M['MB.Brass'], M['MB.MarkingWhite'], M['MB.AmberAnodized'], M['MB.SafetyRed'], M['MB.CopperBraid']
HEAT, INCONEL = M['MB.HeatTintedInconel'], M['MB.Inconel718']
K.start_group(PART)

# ---------------------------------------------------------------------------
# Local placement helpers (fin plane = YZ, thickness along X)
# ---------------------------------------------------------------------------
def put(o, x, y, z, bevel_rot=None):
    o.matrix_world = K.Matrix.Translation((x, y, z))
    if bevel_rot is not None:
        o.rotation_euler = bevel_rot
    return o


def box_at_xyz(name, x, y, z, w, d, h, mat, bevel=0.005, segments=2, rot=None):
    o = K.box_centered(name, w, d, h, mat, bevel=bevel, segments=segments)
    o.matrix_world = K.Matrix.Translation((x, y, z))
    if rot is not None:
        o.rotation_euler = rot
    return o


def cyl_x(name, x, y, z, rad, length, mat, n=28, chamfer=0.003):
    o = K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n)
    o.matrix_world = K.Matrix.Translation((x, y, z)) @ K.Matrix.Rotation(pi / 2, 4, 'Y')
    return o


def cyl_y(name, x, y, z, rad, length, mat, n=28, chamfer=0.003):
    o = K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n)
    o.matrix_world = K.Matrix.Translation((x, y, z)) @ K.Matrix.Rotation(pi / 2, 4, 'X')
    return o


def cyl_z(name, x, y, z, rad, length, mat, n=28, chamfer=0.003):
    return K.lathe(name, K.disc_profile(rad, length, chamfer), mat, n=n, loc=(x, y, z))


def zbolt(name, x, y, z_base, sign=1, rad=0.018, h=0.014, mat=STEEL):
    K.lathe(name + ' washer', K.disc_profile(rad * 1.25, 0.004, 0.001), DARK, n=16, loc=(x, y, z_base + sign * 0.002))
    prof = [(0.0, -h / 2), (rad, -h / 2), (rad, h / 2), (0.0, h / 2)]
    K.lathe(name, prof, mat, n=6, loc=(x, y, z_base + sign * (0.004 + h / 2)), smooth=False)


T = 0.060  # half thickness of the fin (lattice depth 0.12 m)

# ---------------------------------------------------------------------------
# Outer frame (rounded box, span y -0.64..0.66, chord z -0.52..0.52)
# ---------------------------------------------------------------------------
Y0, Y1 = -0.64, 0.66
Z0, Z1 = -0.52, 0.52
box_at_xyz('Leading edge bar', 0.0, 0.01, Z1, 0.132, Y1 - Y0, 0.050, TITAN, bevel=0.012, segments=2)
box_at_xyz('Leading edge thermal strip', 0.0, 0.01, Z1 + 0.027, 0.138, Y1 - Y0, 0.008, HEAT, bevel=0.002, segments=1)
box_at_xyz('Trailing edge bar', 0.0, 0.01, Z0, 0.124, Y1 - Y0, 0.050, TITAN, bevel=0.012, segments=2)
box_at_xyz('Root bar', 0.0, Y0, 0.0, 0.132, 0.060, Z1 - Z0 - 0.04, TITAN, bevel=0.012, segments=2)
box_at_xyz('Tip bar', 0.0, Y1, 0.0, 0.118, 0.052, Z1 - Z0 - 0.04, TITAN, bevel=0.012, segments=2)
# corner gussets
for sx, (yy, zz) in enumerate(((Y0 + 0.015, Z1 - 0.015), (Y1 - 0.015, Z1 - 0.015),
                               (Y0 + 0.015, Z0 + 0.015), (Y1 - 0.015, Z0 + 0.015))):
    box_at_xyz(f'Corner gusset {sx + 1}', 0.0, yy, zz, 0.140, 0.105, 0.105, TITAN, bevel=0.022, segments=3)

# ---------------------------------------------------------------------------
# Waffle lattice: 4 chordwise ribs (along Y) + 4 spanwise ribs (along Z), 5 x 5 cells
# ---------------------------------------------------------------------------
for i, zc in enumerate((-0.30, -0.10, 0.10, 0.30)):
    box_at_xyz(f'Chordwise lattice rib {i + 1}', 0.0, 0.01, zc, 0.112, Y1 - Y0 - 0.068, 0.016, TITAN, bevel=0.003, segments=1)
for i, yc in enumerate((-0.402, -0.136, 0.136, 0.416)):
    box_at_xyz(f'Spanwise lattice rib {i + 1}', 0.0, yc, 0.0, 0.112, 0.016, Z1 - Z0 - 0.064, TITAN, bevel=0.003, segments=1)
# 2 diagonal stiffening ribs in the root-adjacent cells (load path into hinge)
for k, (y_a, z_a, y_b, z_b) in enumerate(((-0.61, 0.41, -0.42, 0.50), (-0.61, -0.41, -0.42, -0.50))):
    p0 = Vector((0.0, y_a, z_a)); p1 = Vector((0.0, y_b, z_b))
    K.rod(f'Lattice diagonal {k + 1}', p0, p1, 0.0085, TITAN, n=10, chamfer=0.002)

# frame side fasteners (visible on the +/-X faces of the bars)
for i, yc in enumerate((-0.55, -0.25, 0.05, 0.35, 0.58)):
    for sx in (-1, 1):
        cyl_x(f'Leading edge bolt {i + 1} {sx:+d}', sx * 0.0675, yc, Z1, 0.011, 0.010, STEEL, n=6, chamfer=0.0015)

# ---------------------------------------------------------------------------
# Root hinge: shaft along Z at (x=-0.080, y=-0.675), bearings, arms, caps
# ---------------------------------------------------------------------------
HX, HY = -0.080, -0.675
K.rod('Root hinge shaft', (HX, HY, -0.345), (HX, HY, 0.345), 0.030, STEEL, n=28, chamfer=0.004)
for k, zc in enumerate((-0.255, 0.255)):
    box_at_xyz(f'Hinge bearing block {k + 1}', HX - 0.010, HY, zc, 0.090, 0.128, 0.082, ANOD, bevel=0.008, segments=2)
    cyl_z(f'Hinge bearing cap {k + 1}', HX, HY, zc, 0.044, 0.104, BRASS, n=24, chamfer=0.005)
for k, zc in enumerate((-0.175, 0.175)):
    box_at_xyz(f'Hinge arm {k + 1}', -0.040, -0.654, zc, 0.034, 0.120, 0.056, TITAN, bevel=0.006, segments=2)
# shaft end caps + locking nut + red lock pin
for sign in (-1, 1):
    cyl_z(f'Hinge shaft end cap {sign:+d}', HX, HY, sign * 0.352, 0.040, 0.018, TITAN, n=24, chamfer=0.004)
cyl_z('Hinge shaft lock nut', HX, HY, 0.370, 0.034, 0.026, STEEL, n=6, chamfer=0.002)
K.rod('Hinge lock pin', (HX - 0.055, HY, 0.372), (HX + 0.020, HY, 0.372), 0.008, RED, n=12)
cyl_x('Hinge lock pin ring', HX - 0.062, HY, 0.372, 0.017, 0.010, RED, n=16)

# ---------------------------------------------------------------------------
# Body mounting bracket (Al-Li) + mounting bolts
# ---------------------------------------------------------------------------
BR_X0, BR_X1 = -0.226, -0.016
box_at_xyz('Mounting bracket plate', (BR_X0 + BR_X1) / 2, -0.705, 0.0, BR_X1 - BR_X0, 0.036, 0.700, AL, bevel=0.010, segments=2)
box_at_xyz('Bracket harness shelf', -0.075, -0.688, 0.300, 0.085, 0.050, 0.060, AL, bevel=0.008, segments=2)
box_at_xyz('Bracket lower web', -0.170, -0.690, -0.300, 0.110, 0.050, 0.060, AL, bevel=0.008, segments=2)
for k, (yy, zz) in enumerate(((-0.735, 0.285), (-0.735, -0.285))):
    box_at_xyz(f'Bracket mount lug {k + 1}', -0.120, -0.735, zz, 0.120, 0.062, 0.050, AL, bevel=0.010, segments=2)
for k, xc in enumerate((-0.196, -0.044)):
    for s, zc in enumerate((0.245, -0.245)):
        cyl_y(f'Bracket mounting bolt {k + 1}-{s + 1} washer', xc, -0.7425, zc, 0.024, 0.008, DARK, n=16)
        cyl_y(f'Bracket mounting bolt {k + 1}-{s + 1}', xc, -0.752, zc, 0.018, 0.016, STEEL, n=6, chamfer=0.002)

# ---------------------------------------------------------------------------
# Actuator pack: servo cylinder + motor + gearbox + crank + pushrod linkage
# ---------------------------------------------------------------------------
AX, AY = -0.170, -0.656
cyl_z('Actuator servo housing', AX, AY, 0.010, 0.047, 0.380, ANOD, n=32, chamfer=0.006)
for k, zc in enumerate((-0.10, -0.03, 0.04, 0.11)):
    cyl_z(f'Actuator cooling rib {k + 1}', AX, AY, zc, 0.054, 0.014, ANOD, n=32, chamfer=0.002)
box_at_xyz('Actuator gearbox', AX, AY, -0.235, 0.104, 0.100, 0.100, DARK, bevel=0.010, segments=2)
cyl_z('Actuator motor can', AX, AY, 0.290, 0.034, 0.130, DARK, n=24, chamfer=0.004)
cyl_z('Actuator motor end cap', AX, AY, 0.360, 0.038, 0.020, TITAN, n=24, chamfer=0.004)
cyl_x('Actuator motor connector', AX - 0.040, AY, 0.336, 0.016, 0.036, BRASS, n=14)
cyl_z('Actuator gearbox cap', AX, AY, -0.295, 0.040, 0.030, TITAN, n=24, chamfer=0.004)

# crank arm + pushrod to a lug on the hinge arm
crank_pin = Vector((AX, AY - 0.020, -0.305))
lever_tip = Vector((-0.095, -0.622, -0.400))
box_at_xyz('Actuator crank', AX, AY - 0.010, -0.305, 0.034, 0.050, 0.100, TITAN, bevel=0.006, segments=2)
box_at_xyz('Fin control lever', -0.088, -0.622, -0.372, 0.040, 0.050, 0.100, TITAN, bevel=0.006, segments=2)
K.rod('Control pushrod', crank_pin, lever_tip, 0.014, STEEL, n=16, chamfer=0.003)
for k, p in enumerate((crank_pin, lever_tip)):
    cyl_x(f'Pushrod rod-end {k + 1}', p.x, p.y, p.z, 0.026, 0.030, BRASS, n=20, chamfer=0.004)
    K.rod(f'Pushrod pin {k + 1}', (p.x - 0.026, p.y, p.z), (p.x + 0.026, p.y, p.z), 0.009, STEEL, n=12)

# harness from motor connector to bracket connector box
h0 = Vector((AX - 0.060, AY, 0.336))
h1 = Vector((-0.196, -0.690, 0.336))
K.pipe_smooth('Actuator harness', [h0, Vector((-0.200, -0.630, 0.336)), Vector((-0.215, -0.672, 0.330)), h1], 0.010, COPPER, res=1, samples=6)
box_at_xyz('Harness connector box', -0.198, -0.712, 0.330, 0.058, 0.040, 0.072, ANOD, bevel=0.006, segments=2)
cyl_y('Harness connector plug', -0.198, -0.737, 0.330, 0.020, 0.024, BRASS, n=18)
for k, zc in enumerate((0.12, 0.24)):
    box_at_xyz(f'Actuator saddle clamp {k + 1}', AX, AY, zc, 0.108, 0.092, 0.028, DARK, bevel=0.006, segments=2)
    box_at_xyz(f'Actuator saddle arm {k + 1}', -0.196, AY + 0.010, zc, 0.060, 0.050, 0.028, TITAN, bevel=0.005, segments=2)

# ---------------------------------------------------------------------------
# Markings / data plate on the inboard face of the bracket (-X normal)
# ---------------------------------------------------------------------------
TF = K.frame_at(Vector((BR_X0 - 0.001, -0.700, 0.070)), Vector((0, -1, 0)), Vector((0, 0, 1)), Vector((-1, 0, 0)))
plate = K.rounded_rect_prism('Grid fin data plate', 0.360, 0.128, 0.014, 0.024, ANOD, corner_seg=4, bevel=0.004)
K.place(plate, TF, dz=0.008)
K.local_text('GF-25', TF, 0.0, 0.022, 0.016, 0.046, WHITE)
K.local_text('MB-X3-AER-GRIDFIN-GF25-A', TF, 0.0, -0.032, 0.016, 0.014, WHITE)
strip = K.box_centered('Grid fin data plate strip', 0.105, 0.010, 0.005, AMBER, bevel=0.001, segments=1)
K.place(strip, TF, dx=-0.102, dy=0.050, dz=0.016)
# amber witness stripe on the root bar and tip bar
box_at_xyz('Root bar amber stripe', 0.0675, Y0 + 0.02, 0.36, 0.006, 0.036, 0.110, AMBER, bevel=0.001, segments=1)
box_at_xyz('Tip bar amber stripe', 0.0595, Y1 + 0.012, 0.36, 0.006, 0.032, 0.110, AMBER, bevel=0.001, segments=1)
# small stencil on leading edge strip
TF2 = K.frame_at(Vector((0.0, -0.15, Z1 + 0.031)), Vector((0, 1, 0)), Vector((-1, 0, 0)), Vector((0, 0, 1)))
t = K.local_text('NO STEP', TF2, 0.0, 0.0, 0.002, 0.032, WHITE); t.data.extrude = 0.0006

# ---------------------------------------------------------------------------
# Bake / export (origin centred to final bounding box)
# ---------------------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, 0.30, 1.42, 1.10, center_origin=True, assert_bounds=False)
Wd = round(bounds['x'][1] - bounds['x'][0], 4)
Dd = round(bounds['y'][1] - bounds['y'][0], 4)
Hd = round(bounds['z'][1] - bounds['z'][0], 4)
print('BOUNDS', PART, bounds, 'dims', Wd, Dd, Hd, flush=True)
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), Wd, Dd, Hd)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X3-AER-GRIDFIN-GF25-A',
    'display_name': '2.5 m Class Grid Fin',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'root': '-Y', 'thickness': 'X'},
    'envelope_m': {'x_thickness': Wd, 'y_span': Dd, 'z_chord': Hd, 'diameter': Dd, 'height': Hd},
    'fin': {'plane': 'YZ', 'lattice_cells': [5, 5], 'lattice_cells_span_x_chord': [5, 5],
            'lattice_depth_m': 0.120, 'rib_thickness_m': 0.016,
            'frame_span_m': round(Y1 - Y0, 3), 'frame_chord_m': round(Z1 - Z0, 3),
            'hinge_axis': 'Z', 'hinge_center_before_centering_m': [HX, HY, 0.0],
            'hinge_center_centered_m': [round(HX - stats['center_origin_shift'][0], 4), round(HY - stats['center_origin_shift'][1], 4), 0.0],
            'center_origin_shift_m': [round(c, 5) for c in stats['center_origin_shift']],
            'hinge_bearings': 2, 'deploy_fold_deg': 90.0, 'control_deflection_deg': 20.0},
    'actuator': {'type': 'electro-mechanical servo + crank/pushrod', 'axis': 'Z', 'center_local_m': [AX, AY, 0.0],
                 'mounting_bolts': 4},
    'main_components': [
        {'key': 'grid', 'description': '5 x 5 cell titanium waffle lattice (4 chordwise + 4 spanwise ribs, 2 root diagonals) in a rounded titanium frame'},
        {'key': 'leading_edge', 'description': 'Heat-tinted Inconel leading-edge strip + leading-edge hex bolts'},
        {'key': 'hinge', 'description': 'Root hinge shaft along Z at the root edge, 2 anodized bearing blocks with brass caps, 2 hinge arms, red lock pin'},
        {'key': 'bracket', 'description': 'Al-Li body mounting bracket plate, upper/lower webs, 2 mount lugs and 4 mounting bolts'},
        {'key': 'actuator', 'description': 'Servo housing with 4 cooling ribs, gearbox, motor can, crank, control lever and steel pushrod with brass rod-ends'},
        {'key': 'harness', 'description': 'Braided harness from motor connector to an anodized connector box; 2 saddle clamps'},
        {'key': 'markings', 'description': 'GF-25 data plate, amber witness stripes, NO STEP stencil'},
    ],
    'statistics': {'triangles': stats['triangles'], 'vertices': stats['vertices'],
                   'material_slots': stats['slots'], 'editable_components': stats['components'],
                   'max_radius_m': stats['max_radius_m'], 'z_min_m': stats['min_z'], 'z_max_m': stats['max_z']},
}
K.write_json(OUT / 'mechanisms.json', mechanisms)

# ---------------------------------------------------------------------------
# Studio renders / save
# ---------------------------------------------------------------------------
st = K.Studio(floor_z=bounds['z'][0] - 0.02, lights_scale=1.0)
st.render(OUT, PART, (1.72, 1.15, 0.72), (0.0, 0.0, 0.0), 50.0, 1500, 1200, floor=False)   # outboard 3/4
st.render(OUT, PART + '_inboard', (-1.70, 1.05, 0.66), (0.0, 0.0, 0.0), 50.0, 1500, 1200, floor=False)  # inboard/actuator 3/4
st.render(OUT, PART + '_hinge', (-0.96, -0.12, 0.62), (-0.02, -0.50, 0.12), 64.0, 1400, 1100, floor=False)
st.render(OUT, PART + '_edge', (0.55, 1.75, 0.85), (0.0, 0.0, 0.0), 52.0, 1400, 1050, floor=False)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
