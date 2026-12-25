"""Build cfp-000005 — 2.5 m Boattail, CF25R realistic hardware.

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_boattail_real.py -- Art/CF25R/cfp-000005

Envelope: 2.5 m diameter x 0.90 m high, origin at centre, +Z mates to the tank aft ring.
Tapered white composite boattail (r 1.195 m at top -> 0.920 m at bottom), two 56 deg TVC
clearance cutouts at az 45/315 with heat-tinted Inconel edge beams, internal heat-shield
liner, bottom titanium lip ring with drain ports, 2 ring frames, 7 stringers, 4 louver
vent sets, inspection port, umbilical connectors, top 32-bolt ring, markings.
"""
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000005'
W, D, H = 2.5, 2.5, 0.90

K.init_scene('Boattail Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
CARBON, CERAMIC, BRASS, WHITE, AMBER, RED, COPPER = M['MB.Carbon'], M['MB.CeramicWhite'], M['MB.Brass'], M['MB.MarkingWhite'], M['MB.AmberAnodized'], M['MB.SafetyRed'], M['MB.CopperBraid']
HEAT, ABL, INCONEL = M['MB.HeatTintedInconel'], M['MB.Ablator'], M['MB.Inconel718']
K.start_group(PART)

Z_S0, Z_S1 = 0.340, -0.360
R_S0, R_S1 = 1.195, 0.920
DRDZ = (R_S1 - R_S0) / (Z_S1 - Z_S0)
RING_TOP = 1.242


def shell_r(z):
    return R_S0 + DRDZ * (z - Z_S0)


def shell_frame(az_deg, zc, extra=0.0):
    a = radians(az_deg)
    radial = Vector((sin(a), -cos(a), 0.0))
    x_axis = Vector((cos(a), sin(a), 0.0))
    up = Vector((0.0, 0.0, 1.0))
    y_axis = (DRDZ * radial + up).normalized()
    n_axis = (radial - DRDZ * up).normalized()
    origin = radial * (shell_r(zc) + extra) + up * zc
    return K.frame_at(origin, x_axis, y_axis, n_axis)


# ---------------------------------------------------------------------------
# Top interface ring (32 bolts to z=+0.45, 8 lugs)
# ---------------------------------------------------------------------------
top_ring = [(1.060, 0.340), (1.200, 0.340), (RING_TOP, 0.356), (RING_TOP, 0.414),
            (1.222, 0.432), (1.080, 0.432), (1.060, 0.418)]
K.lathe('Top interface ring', top_ring, AL, n=128, sharp=0.38)
K.bolt_circle_z('Top ring bolt', 32, 1.115, 0.432, sign=+1, rad=0.022, h=0.014, mat=STEEL, start_deg=5.625)
for i in range(8):
    a = radians(22.5 + 45.0 * i)
    K.box_at(f'Top ring hoist lug {i + 1}', a, 1.224, 0.382, 0.070, 0.048, 0.092, TITAN, bevel=0.010, segments=2)
    K.radial_hex(f'Top ring lug screw {i + 1}', a, 1.248, 0.382, 0.009, 0.0012, DARK)
for i in range(12):
    K.radial_hex(f'Top ring index {i + 1}', radians(15.0 + 30.0 * i), RING_TOP, 0.364, 0.010, 0.003, AMBER)
for i, az in enumerate((15.0, 105.0, 195.0, 285.0)):
    K.box_at(f'Top ring ground strap {i + 1}', radians(az), RING_TOP, 0.386, 0.050, 0.006, 0.058, COPPER, bevel=0.002, segments=1)
    K.radial_hex(f'Top ring ground screw {i + 1}', radians(az), 1.246, 0.386, 0.008, 0.004, STEEL)
for i, az in enumerate((157.5, 247.5)):
    K.radial_disc(f'Vent boss {i + 1}', radians(az), RING_TOP, 0.398, 0.026, 0.006, BRASS, n=20)
    K.radial_hex(f'Vent boss cap {i + 1}', radians(az), RING_TOP, 0.398, 0.017, 0.007, STEEL)

# ---------------------------------------------------------------------------
# Tapered composite shell with TVC clearance cutouts (az 45 & 315, 56 deg wide)
# ---------------------------------------------------------------------------
SHELL = [(R_S0, Z_S0), (R_S1, Z_S1), (R_S1 - 0.032, Z_S1), (R_S0 - 0.032, Z_S0)]
K.arc_solid('Boattail shell rear', SHELL, radians(73.0), radians(287.0), 56, CERAMIC)
K.arc_solid('Boattail shell front spine', SHELL, radians(343.0), radians(377.0), 12, CERAMIC)

# internal heat shield liner (visible through the TVC cutouts and from below)
LINER = [(shell_r(0.322) - 0.034, 0.322), (shell_r(-0.376) - 0.034, -0.376),
         (shell_r(-0.376) - 0.056, -0.376), (shell_r(0.322) - 0.056, 0.322)]
K.arc_solid('Heat shield liner rear', LINER, radians(74.0), radians(286.0), 54, HEAT)
K.arc_solid('Heat shield liner front', LINER, radians(344.0), radians(376.0), 12, HEAT)

# bottom titanium lip ring
K.lathe('Bottom lip ring', K.ring_profile(0.882, 0.955, -0.450, -0.360, 0.010), TITAN, n=128, sharp=0.40)
for i in range(24):
    K.radial_hex(f'Bottom lip rivet {i + 1}', radians(7.5 + 15.0 * i), 0.955, -0.405, 0.0075, 0.004, DARK)
# drain / vent ports in the bottom lip
for i, az in enumerate((105.0, 135.0, 225.0, 255.0)):
    a = radians(az)
    K.axial_disc(f'Drain port {i + 1} fitting', a, 0.918, -0.436, 0.030, 0.026, BRASS, n=20)
    K.axial_disc(f'Drain port {i + 1} bore', a, 0.918, -0.4465, 0.013, 0.007, DARK, n=14)

# taper-aligned cutout edge beams + fasteners
for az in (17.0, 73.0, 287.0, 343.0):
    F = shell_frame(az, -0.010, extra=0.0)
    beam = K.box_centered(f'TVC cutout edge beam {az:.0f}', 0.064, 0.760, 0.054, HEAT, bevel=0.008, segments=2)
    K.place(beam, F, dz=0.012)
    for k, dy in enumerate((-0.30, -0.15, 0.0, 0.15, 0.30)):
        b = K.lathe(f'TVC beam bolt {az:.0f}-{k + 1}', K.disc_profile(0.013, 0.010, 0.0015), STEEL, n=6, smooth=False)
        K.place(b, F, dx=0.0, dy=dy, dz=0.044)

# ---------------------------------------------------------------------------
# External ring frames + stringers on the solid arcs
# ---------------------------------------------------------------------------
for j, zc in enumerate((0.150, -0.110)):
    r0, r1 = shell_r(zc - 0.022), shell_r(zc + 0.022)
    prof = [(r0 - 0.006, zc - 0.022), (r0 + 0.014, zc - 0.018), (r1 + 0.014, zc + 0.018), (r1 - 0.006, zc + 0.022)]
    K.arc_solid(f'Boattail ring frame {j + 1} rear', prof, radians(74.0), radians(286.0), 44, ANOD)
    K.arc_solid(f'Boattail ring frame {j + 1} front', prof, radians(344.0), radians(376.0), 8, ANOD)
    for k in range(18):
        az = 82.0 + (300.0 - 34.0) * k / 17.0
        if 287.0 < az < 343.0:
            continue  # skip the TVC cutout sector
        r_mid = shell_r(zc) + 0.015
        K.radial_hex(f'Ring frame rivet {j + 1}-{k + 1:02d}', radians(az), r_mid, zc, 0.0065, 0.003, STEEL)

for k, az in enumerate((95.0, 125.0, 155.0, 185.0, 215.0, 245.0, 275.0)):
    F = shell_frame(az, -0.010, extra=0.0)
    st = K.box_centered(f'Boattail stringer {k + 1}', 0.028, 0.630, 0.024, ANOD, bevel=0.005, segments=1)
    K.place(st, F, dz=0.008)

# ---------------------------------------------------------------------------
# Louver vents (4 sets on the rear shell)
# ---------------------------------------------------------------------------
for idx, az in enumerate((110.0, 140.0, 230.0, 260.0)):
    F = shell_frame(az, 0.238, extra=0.002)
    plate = K.rounded_rect_prism(f'Louver {idx + 1} frame', 0.240, 0.150, 0.020, 0.030, ANOD, corner_seg=4, bevel=0.004)
    K.place(plate, F, dz=0.010)
    for s in (-1, 0, 1):
        slat = K.box_centered(f'Louver {idx + 1} slat {s + 2}', 0.190, 0.026, 0.030, DARK, bevel=0.004, segments=1)
        K.place(slat, F, dy=s * 0.042, dz=0.024)
    for k, (dx, dy) in enumerate(((-0.098, -0.056), (0.098, -0.056), (-0.098, 0.056), (0.098, 0.056))):
        b = K.lathe(f'Louver {idx + 1} screw {k + 1}', K.disc_profile(0.009, 0.008, 0.0015), STEEL, n=6, smooth=False)
        K.place(b, F, dx=dx, dy=dy, dz=0.022)

# ---------------------------------------------------------------------------
# Rear inspection port + umbilical connectors
# ---------------------------------------------------------------------------
F = shell_frame(200.0, 0.020, extra=0.002)
frame = K.rounded_rect_prism('Inspection port frame', 0.260, 0.200, 0.024, 0.045, ANOD, corner_seg=5, bevel=0.005)
K.place(frame, F, dz=0.012)
cover = K.rounded_rect_prism('Inspection port cover', 0.205, 0.150, 0.018, 0.032, AL, corner_seg=5, bevel=0.005)
K.place(cover, F, dz=0.030)
for k, (dx, dy) in enumerate(((-0.090, 0.060), (0.0, 0.060), (0.090, 0.060), (-0.090, -0.060), (0.0, -0.060), (0.090, -0.060))):
    b = K.lathe(f'Inspection port bolt {k + 1}', K.disc_profile(0.011, 0.010, 0.002), STEEL, n=6, smooth=False)
    K.place(b, F, dx=dx, dy=dy, dz=0.040)
K.place(K.box_centered('Inspection port pull', 0.080, 0.020, 0.016, ANOD, bevel=0.004, segments=1), F, dy=-0.090, dz=0.042)

for i, az in enumerate((170.0, 230.0)):
    F = shell_frame(az, -0.215, extra=0.002)
    box = K.rounded_rect_prism(f'Umbilical box {i + 1}', 0.130, 0.150, 0.050, 0.022, ANOD, corner_seg=4, bevel=0.005)
    K.place(box, F, dz=0.020)
    face = K.rounded_rect_prism(f'Umbilical box {i + 1} face', 0.100, 0.118, 0.012, 0.016, DARK, corner_seg=4, bevel=0.003)
    K.place(face, F, dz=0.050)
    for k, dx in enumerate((-0.026, 0.0, 0.026)):
        pin = K.lathe(f'Umbilical box {i + 1} pin {k + 1}', K.disc_profile(0.007, 0.012, 0.0012), BRASS, n=10)
        K.place(pin, F, dx=dx, dy=0.018, dz=0.060)
    # short braided tail to the bottom lip
    p0 = F @ Vector((-0.050, -0.075, 0.030)); p1 = Vector(K.point(radians(az - 2.0), 0.948, -0.392))
    K.pipe_smooth(f'Umbilical tail {i + 1}', [p0, (p0 + p1) * 0.5 + Vector((0, 0, -0.01)), p1], 0.010, COPPER, res=1, samples=6)

# ---------------------------------------------------------------------------
# Markings
# ---------------------------------------------------------------------------
F = shell_frame(0.0, 0.075, extra=0.002)
plate = K.rounded_rect_prism('Boattail data plate', 0.440, 0.165, 0.016, 0.028, ANOD, corner_seg=4, bevel=0.004)
K.place(plate, F, dz=0.013)
K.local_text('BOATTAIL BT-25', F, 0.0, 0.028, 0.022, 0.046, WHITE)
K.local_text('MB-X3-STR-BOATTAIL-BT25-A', F, 0.0, -0.034, 0.022, 0.0145, WHITE)
strip = K.box_centered('Boattail data plate strip', 0.13, 0.012, 0.006, AMBER, bevel=0.001, segments=1)
K.place(strip, F, dx=-0.125, dy=0.058, dz=0.022)
F = shell_frame(0.0, 0.235, extra=0.002)
t = K.local_text('TVC CLEARANCE', F, 0.0, 0.0, 0.004, 0.032, RED); t.data.extrude = 0.0006
F = shell_frame(180.0, 0.300, extra=0.002)
t = K.local_text('NO STEP', F, 0.0, 0.0, 0.004, 0.034, WHITE); t.data.extrude = 0.0006
F = shell_frame(90.0, -0.215, extra=0.002)
arrow = K.box_centered('Boattail flow arrow', 0.038, 0.145, 0.005, AMBER, bevel=0.001, segments=1)
K.place(arrow, F, dz=0.006)
head = K.box_centered('Boattail flow arrow head', 0.088, 0.058, 0.005, AMBER, bevel=0.001, segments=1)
K.place(head, F, dy=0.094, dz=0.006)

# ---------------------------------------------------------------------------
# Bake / export
# ---------------------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, W, D, H, assert_bounds=True)
assert abs(bounds['z'][0] + 0.45) < 0.0005 and abs(bounds['z'][1] - 0.45) < 0.0005, bounds['z']
assert bounds['max_r'] <= 1.2505 and bounds['max_r'] >= 1.245, bounds['max_r']
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), W, D, H)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X3-STR-BOATTAIL-BT25-A',
    'display_name': '2.5 m Boattail',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'engine_side': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'interfaces': {
        'top_ring': {'z_m': [0.340, 0.450], 'outer_radius_m': RING_TOP, 'bolts': 32, 'hoist_lugs': 8},
        'bottom_lip_ring': {'z_m': [-0.450, -0.360], 'outer_radius_m': 0.955},
    },
    'shape': {'z_top': Z_S0, 'r_top': R_S0, 'z_bottom': Z_S1, 'r_bottom': R_S1, 'wall_thickness_m': 0.032},
    'tvc_clearance_cutouts': [
        {'center_az_deg': 45.0, 'width_deg': 56.0, 'z_range_m': [-0.36, 0.34]},
        {'center_az_deg': 315.0, 'width_deg': 56.0, 'z_range_m': [-0.36, 0.34]},
    ],
    'heat_shield': {'liner_material': 'HeatTintedInconel', 'liner_z_m': [-0.376, 0.322], 'edge_beams': 4},
    'vents': {'louver_sets_az_deg': [110.0, 140.0, 230.0, 260.0], 'drain_ports_az_deg': [105.0, 135.0, 225.0, 255.0]},
    'main_components': [
        {'key': 'top_ring', 'description': '2.5 m Al-Li top interface ring, 32 bolts + 8 hoist lugs'},
        {'key': 'shell', 'description': 'White composite tapered boattail shell (r 1.195 -> 0.920 m) split around two 56 deg TVC cutouts (az 45/315)'},
        {'key': 'heat_shield', 'description': 'Internal heat-tinted Inconel liner + 4 heat-tinted cutout edge beams with fasteners'},
        {'key': 'stiffening', 'description': '2 anodized external ring frames + 7 stringers on the rear arc'},
        {'key': 'bottom_lip', 'description': 'Titanium bottom lip ring (r 0.955 m, 24 rivets) + 4 brass drain ports'},
        {'key': 'vents', 'description': '4 louver vent sets (3 slats each) + 2 vent bosses on top ring'},
        {'key': 'access', 'description': 'Rear bolted inspection port (az 180) + 2 umbilical connector boxes with braided tails'},
        {'key': 'markings', 'description': 'BOATTAIL BT-25 data plate, TVC CLEARANCE, NO STEP, flow arrow'},
    ],
    'statistics': {'triangles': stats['triangles'], 'vertices': stats['vertices'],
                   'material_slots': stats['slots'], 'editable_components': stats['components'],
                   'max_radius_m': stats['max_radius_m'], 'z_min_m': stats['min_z'], 'z_max_m': stats['max_z']},
}
K.write_json(OUT / 'mechanisms.json', mechanisms)

# ---------------------------------------------------------------------------
# Studio renders / save
# ---------------------------------------------------------------------------
st = K.Studio(floor_z=-(H / 2.0 + 0.001))
st.render(OUT, PART, (2.55, -4.35, 1.70), (0.0, 0.0, -0.03), 58.0, 1500, 1150)
st.render(OUT, PART + '_rear', (-2.20, 4.45, 1.60), (0.0, 0.0, -0.02), 58.0, 1500, 1150)
st.render(OUT, PART + '_front', (0.95, -4.55, 0.62), (0.0, 0.0, 0.0), 62.0, 1400, 1100)
st.render(OUT, PART + '_base', (1.75, -3.10, -1.55), (0.0, 0.0, -0.10), 58.0, 1400, 1100, floor=False)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
