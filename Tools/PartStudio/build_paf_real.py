"""Build cfp-000002 — 2.5 m Payload Attach Fitting (PAF), CF25R realistic hardware.

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_paf_real.py -- Art/CF25R/cfp-000002

Envelope: 2.5 m diameter x 0.45 m high, origin at centre, +Z = payload / spacecraft side.
Conical Al-Li/carbon adapter from a 2.5 m 36-bolt lower ring up to a 1.25 m Marman ring
(24 bolts, 4 separation pushers, 4 guide lugs), 16 external stringers, 2 ring frames,
2 bolted inspection ports, 2 vent ports, 2 electrical umbilicals, 4 hoist lugs, markings.
"""
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000002'
W, D, H = 2.5, 2.5, 0.45

scene = K.init_scene('PAF Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
CARBON, CERAMIC, BRASS, WHITE, AMBER, RED, COPPER = M['MB.Carbon'], M['MB.CeramicWhite'], M['MB.Brass'], M['MB.MarkingWhite'], M['MB.AmberAnodized'], M['MB.SafetyRed'], M['MB.CopperBraid']
K.start_group(PART)

# ---- geometry parameters -------------------------------------------------
ZB = -0.207            # lower ring bottom face (bolts extend to -0.225)
Z_C0, Z_C1 = -0.145, 0.145
R_CB, R_CT = 1.185, 0.665   # cone outer radius bottom / top
DRDZ = (R_CT - R_CB) / (Z_C1 - Z_C0)
R_TOP = 0.665
R_BOT_OUT = 1.242


def cone_r(z):
    return R_CB + DRDZ * (z - Z_C0)


def cone_frame(az_deg, zc, extra=0.0):
    a = radians(az_deg)
    radial = Vector((sin(a), -cos(a), 0.0))
    x_axis = Vector((cos(a), sin(a), 0.0))
    up = Vector((0.0, 0.0, 1.0))
    y_axis = (DRDZ * radial + up).normalized()
    n_axis = (radial - DRDZ * up).normalized()
    origin = radial * (cone_r(zc) + extra) + up * zc
    return K.frame_at(origin, x_axis, y_axis, n_axis)


# ---- lower 2.5 m mating ring ----------------------------------------------
lower = [(1.055, ZB), (1.205, ZB), (R_BOT_OUT, ZB + 0.020), (R_BOT_OUT, -0.140),
         (1.215, -0.125), (1.075, -0.125), (1.055, -0.145)]
K.lathe('Lower mating ring', lower, AL, n=128, sharp=0.38)
K.bolt_circle_z('Lower ring bolt', 36, 1.115, ZB, sign=-1, rad=0.020, h=0.014, mat=STEEL, start_deg=5.0)
for i, az in enumerate((0.0, 90.0, 180.0, 270.0)):
    K.box_at(f'Lower ring hoist lug {i + 1}', radians(az + 22.5), 1.222, -0.165, 0.078, 0.050, 0.100, TITAN, bevel=0.010, segments=2)
    K.radial_hex(f'Hoist lug screw {i + 1}', radians(az + 22.5), 1.247, -0.165, 0.010, 0.0015, DARK)
for i, az in enumerate((22.5, 112.5, 202.5, 292.5)):
    K.box_at(f'Grounding strap {i + 1}', radians(az), 1.2435, -0.172, 0.042, 0.006, 0.070, COPPER, bevel=0.002, segments=1)
    K.radial_hex(f'Grounding screw {i + 1}', radians(az), 1.246, -0.150, 0.008, 0.004, STEEL)
# lower ring index marks
for i, az in enumerate((5.0, 35.0, 65.0, 95.0, 125.0, 155.0, 185.0, 215.0, 245.0, 275.0, 305.0, 335.0)):
    K.radial_hex(f'Lower ring index {i + 1}', radians(az), 1.242, -0.158, 0.012, 0.004, AMBER)

# ---- conical carbon shell --------------------------------------------------
shell = [(R_CB, Z_C0), (R_CT, Z_C1), (R_CT - 0.030, Z_C1), (R_CB - 0.030, Z_C0)]
K.lathe('Carbon cone shell', shell, CARBON, n=128, sharp=0.42)

# 16 external Al-Li hat-stringers along the cone
for i in range(16):
    az = 11.25 + 22.5 * i
    F = cone_frame(az, 0.0, extra=0.0)
    o = K.box_centered(f'Cone stringer {i + 1:02d}', 0.034, 0.36, 0.034, AL, bevel=0.006, segments=2)
    K.place(o, F, dz=0.014)
    # end clips
    for s in (-1, 1):
        clip = K.box_centered(f'Cone stringer clip {i + 1:02d} {s:+d}', 0.046, 0.022, 0.042, AL, bevel=0.004, segments=1)
        K.place(clip, F, dy=s * 0.165, dz=0.016)

# two external ring frames
for j, zc in enumerate((-0.060, 0.060)):
    r0, r1 = cone_r(zc - 0.017), cone_r(zc + 0.017)
    prof = [(r0 - 0.012, zc - 0.017), (r0 + 0.012, zc - 0.015), (r1 + 0.012, zc + 0.015),
            (r1 - 0.012, zc + 0.017)]
    K.lathe(f'Cone ring frame {j + 1}', prof, ANOD, n=128, sharp=0.40)
    for k in range(24):
        az = 7.5 + 15.0 * k
        r_mid = cone_r(zc) + 0.013
        K.radial_hex(f'Cone ring frame rivet {j + 1}-{k + 1:02d}', radians(az), r_mid, zc, 0.0065, 0.003, STEEL)

# ---- upper 1.25 m Marman interface ring ---------------------------------------
upper = [(0.470, 0.120), (0.600, 0.120), (R_TOP, 0.140), (R_TOP, 0.186), (0.625, 0.200),
         (0.500, 0.200), (0.482, 0.186), (0.482, 0.165), (0.470, 0.160)]
K.lathe('Upper Marman ring', upper, AL, n=128, sharp=0.38)
# machined clamp-band groove shoulder band (titanium witness ring)
K.lathe('Upper ring witness band', [(R_TOP + 0.0005, 0.150), (R_TOP + 0.004, 0.152), (R_TOP + 0.004, 0.174),
                                   (R_TOP + 0.0005, 0.176)], TITAN, n=128, sharp=0.30)
# 24 payload bolts + 4 separation pushers on top face
K.bolt_circle_z('Upper ring bolt', 24, 0.585, 0.200, sign=+1, rad=0.013, h=0.012, mat=STEEL, start_deg=7.5)
for i, az in enumerate((45.0, 135.0, 225.0, 315.0)):
    a = radians(az)
    p = K.point(a, 0.525, 0.0)
    K.axial_disc(f'Separation pusher {i + 1} canister', a, 0.525, 0.2095, 0.030, 0.019, TITAN, n=24)
    K.axial_disc(f'Separation pusher {i + 1} cap', a, 0.525, 0.219, 0.019, 0.012, BRASS, n=20)
    K.axial_disc(f'Separation pusher {i + 1} lock', a, 0.525, 0.222, 0.007, 0.006, RED, n=14)
# 4 alignment lugs on upper ring OD
for i, az in enumerate((0.0, 90.0, 180.0, 270.0)):
    K.box_at(f'Upper ring alignment lug {i + 1}', radians(az), 0.650, 0.166, 0.062, 0.034, 0.050, TITAN, bevel=0.008, segments=2)
    K.radial_hex(f'Alignment lug screw {i + 1}', radians(az), 0.666, 0.166, 0.008, 0.003, DARK)

# ---- inspection ports / vents / umbilicals ----------------------------------
for i, az in enumerate((90.0, 270.0)):
    F = cone_frame(az, -0.012, extra=0.002)
    frame_plate = K.rounded_rect_prism(f'Inspection port {i + 1} frame', 0.235, 0.185, 0.026, 0.040, ANOD, corner_seg=5, bevel=0.006)
    K.place(frame_plate, F, dz=0.010)
    cover = K.rounded_rect_prism(f'Inspection port {i + 1} cover', 0.190, 0.140, 0.018, 0.030, AL, corner_seg=5, bevel=0.005)
    K.place(cover, F, dz=0.030)
    for sx in (-1, 1):
        for sy in (-1, 1):
            bolt = K.lathe(f'Inspection port {i + 1} bolt', K.disc_profile(0.011, 0.010, 0.002), STEEL, n=6, smooth=False)
            K.place(bolt, F, dx=sx * 0.086, dy=sy * 0.056, dz=0.038)
    handle = K.box_centered(f'Inspection port {i + 1} pull', 0.070, 0.020, 0.016, ANOD, bevel=0.004, segments=1)
    K.place(handle, F, dy=-0.094, dz=0.040)

for i, az in enumerate((337.5, 202.5)):
    # vent bosses on the cone mid-band
    F = cone_frame(az, 0.030, extra=0.004)
    base = K.lathe(f'Vent port {i + 1} base', K.disc_profile(0.042, 0.028, 0.006), TITAN, n=24)
    K.place(base, F, dz=0.012)
    stem = K.lathe(f'Vent port {i + 1} boss', K.disc_profile(0.024, 0.050, 0.005), BRASS, n=18)
    K.place(stem, F, dz=0.040)
    cap = K.lathe(f'Vent port {i + 1} cap', K.disc_profile(0.030, 0.012, 0.003), STEEL, n=18)
    K.place(cap, F, dz=0.066)

for i, az in enumerate((135.0, 315.0)):
    F = cone_frame(az, -0.055, extra=0.004)
    box = K.rounded_rect_prism(f'Umbilical connector {i + 1}', 0.130, 0.160, 0.060, 0.024, ANOD, corner_seg=4, bevel=0.006)
    K.place(box, F, dz=0.024)
    plate = K.rounded_rect_prism(f'Umbilical connector {i + 1} face', 0.100, 0.128, 0.014, 0.016, DARK, corner_seg=4, bevel=0.003)
    K.place(plate, F, dz=0.058)
    for k, (dx, dy) in enumerate(((-0.026, 0.030), (0.0, 0.030), (0.026, 0.030), (-0.026, -0.030), (0.0, -0.030), (0.026, -0.030))):
        pin = K.lathe(f'Umbilical connector {i + 1} pin {k + 1}', K.disc_profile(0.008, 0.014, 0.0015), BRASS, n=10)
        K.place(pin, F, dx=dx, dy=dy, dz=0.068)
    # braided harness down to the lower ring
    a = radians(az)
    pts = [F.translation + F.to_3x3() @ Vector((0.0, -0.075, 0.020)),
           Vector((sin(a) * cone_r(-0.12) + sin(a) * 0.02, -cos(a) * cone_r(-0.12) - cos(a) * 0.02, -0.118)),
           Vector((sin(a) * 1.16, -cos(a) * 1.16, -0.140)),
           Vector((sin(a) * 1.238, -cos(a) * 1.238, -0.158))]
    K.pipe_smooth(f'Umbilical harness {i + 1}', pts, 0.011, COPPER, res=1, samples=8)
    K.radial_hex(f'Umbilical harness clamp {i + 1}', radians(az), 1.242, -0.158, 0.010, 0.005, STEEL)

# ---- labels -----------------------------------------------------------------
F = cone_frame(22.5, -0.010, extra=0.004)
plate = K.rounded_rect_prism('PAF data plate', 0.300, 0.165, 0.016, 0.028, ANOD, corner_seg=4, bevel=0.004)
K.place(plate, F, dz=0.014)
K.local_text('PAF-25/125', F, 0.0, 0.028, 0.024, 0.044, WHITE)
K.local_text('MB-X3-PAY-PAF-PAF25-A', F, 0.0, -0.034, 0.024, 0.0155, WHITE)
strip = K.box_centered('PAF data plate amber strip', 0.140, 0.014, 0.006, AMBER, bevel=0.001, segments=1)
K.place(strip, F, dx=-0.070, dy=0.058, dz=0.024)
for k, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
    b = K.lathe(f'PAF data plate screw {k + 1}', K.disc_profile(0.008, 0.008, 0.0015), STEEL, n=6, smooth=False)
    K.place(b, F, dx=sx * 0.132, dy=sy * 0.064, dz=0.024)
F = cone_frame(67.5, 0.040, extra=0.004)
t = K.local_text('NO STEP', F, 0.0, 0.0, 0.006, 0.032, WHITE); t.data.extrude = 0.0006
F = cone_frame(292.5, 0.010, extra=0.004)
arrow = K.box_centered('PAF flow arrow', 0.036, 0.150, 0.006, AMBER, bevel=0.001, segments=1)
K.place(arrow, F, dz=0.006)
head = K.box_centered('PAF flow arrow head', 0.086, 0.060, 0.006, AMBER, bevel=0.001, segments=1)
K.place(head, F, dy=0.098, dz=0.006)
F = cone_frame(247.5, -0.030, extra=0.004)
t = K.local_text('REMOVE BEFORE FLIGHT', F, 0.0, 0.0, 0.006, 0.024, RED); t.data.extrude = 0.0006

# ---- bake / export ------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, W, D, H, assert_bounds=True)
assert abs(bounds['z'][0] + 0.225) < 0.0004 and abs(bounds['z'][1] - 0.225) < 0.0004, bounds['z']
assert bounds['max_r'] <= 1.2505, bounds['max_r']
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), W, D, H)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X3-PAY-PAF-PAF25-A',
    'display_name': '2.5 m Payload Attach Fitting',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'payload': '+Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'interfaces': {
        'lower_mating_ring': {'z_m': [-0.225, -0.125], 'outer_radius_m': 1.242, 'bolts': 36, 'hoist_lugs': 4},
        'cone': {'z_m': [Z_C0, Z_C1], 'outer_radius_bottom_m': R_CB, 'outer_radius_top_m': R_CT,
                 'stringers': 16, 'ring_frames': 2},
        'upper_marman_ring': {'z_m': [0.120, 0.200], 'outer_radius_m': R_TOP, 'bolts': 24,
                              'separation_pushers': 4, 'alignment_lugs': 4, 'nominal_payload_diameter_m': 1.25},
        'ports': {'inspection_ports': [90.0, 270.0], 'vent_ports': [30.0, 210.0],
                  'umbilical_connectors': [135.0, 315.0]},
    },
    'main_components': [
        {'key': 'lower_ring', 'description': '2.5 m Al-Li lower mating ring, 36 bolts + 4 hoist lugs + 12 index marks'},
        {'key': 'cone', 'description': 'Carbon composite conical shell (1.185 m -> 0.665 m over z=-0.145..+0.145), 16 Al-Li hat-stringers, 2 anodized ring frames'},
        {'key': 'upper_ring', 'description': '1.25 m Al-Li Marman interface ring, 24 bolts, 4 separation spring pushers, 4 alignment lugs'},
        {'key': 'ports', 'description': '2 bolted inspection ports (az 90/270), 2 vent/purge ports, 2 electrical umbilical connectors with braided harnesses'},
        {'key': 'grounding', 'description': '4 copper grounding straps on lower ring'},
        {'key': 'markings', 'description': 'PAF-25/125 data plate, NO STEP, flow arrow, REMOVE BEFORE FLIGHT'},
    ],
    'statistics': {'triangles': stats['triangles'], 'vertices': stats['vertices'],
                   'material_slots': stats['slots'], 'editable_components': stats['components'],
                   'max_radius_m': stats['max_radius_m'], 'z_min_m': stats['min_z'], 'z_max_m': stats['max_z']},
}
K.write_json(OUT / 'mechanisms.json', mechanisms)

# ---- studio renders / save -------------------------------------------------------
st = K.Studio(floor_z=-(H / 2.0 + 0.001))
st.render(OUT, PART, (2.25, -4.35, 2.20), (0.0, 0.0, 0.0), 60.0, 1600, 1100)
st.render(OUT, PART + '_top', (0.85, -1.30, 3.05), (0.0, 0.0, 0.07), 54.0, 1300, 1100, floor=False)
st.render(OUT, PART + '_base', (1.85, -3.55, -1.95), (0.0, 0.0, -0.05), 60.0, 1400, 1050, floor=False)
st.render(OUT, PART + '_detail', (1.35, -2.35, 1.05), (0.35, -0.55, 0.04), 72.0, 1400, 1050)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
