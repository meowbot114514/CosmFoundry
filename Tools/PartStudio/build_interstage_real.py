"""Build cfp-000004 — 2.5 m Interstage Adapter, CF25R realistic hardware.

Blender 5.x background:
    blender --background --python Tools/PartStudio/build_interstage_real.py -- Art/CF25R/cfp-000004

Envelope: 2.5 m diameter x 1.20 m high, origin at centre, +Z = upper stage side.
Truss/longeron interstage: top + bottom 2.5 m Al-Li interface rings (36 bolts each,
8 lugs), 8 carbon longerons, 2 anodized ring frames, 4 white composite panels,
2 bays with bolted access doors, 2 open bays, internal Al-Li thrust plate with
0.60 m engine mount bore + 8 radial gussets, bottom separation plane (8 spring
pushers, 4 guide pins, 2 umbilicals), cable conduit, vents, grounding straps, markings.
"""
import sys
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cf25r_kit as K

OUT = Path(sys.argv[sys.argv.index('--') + 1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
PART = 'cfp-000004'
W, D, H = 2.5, 2.5, 1.20

K.init_scene('Interstage Studio')
K.init_materials()
M = K.materials
AL, ANOD, STEEL, TITAN, DARK = M['MB.AlLithium2195'], M['MB.AlAnodized7075'], M['MB.Steel17-7'], M['MB.Titanium6Al4V'], M['MB.Gunmetal']
CARBON, CERAMIC, BRASS, WHITE, AMBER, RED, COPPER = M['MB.Carbon'], M['MB.CeramicWhite'], M['MB.Brass'], M['MB.MarkingWhite'], M['MB.AmberAnodized'], M['MB.SafetyRed'], M['MB.CopperBraid']
K.start_group(PART)

# ---------------------------------------------------------------------------
# Interface rings (top + mirrored bottom)
# ---------------------------------------------------------------------------
TOP_RING = [(1.060, 0.460), (1.200, 0.460), (1.242, 0.478), (1.242, 0.560),
            (1.222, 0.582), (1.080, 0.582), (1.060, 0.566)]
K.lathe('Upper interface ring', TOP_RING, AL, n=128, sharp=0.38)
K.lathe('Lower interface ring', K.mirror_z(TOP_RING), AL, n=128, sharp=0.38)
for sign, tag in ((+1, 'Upper'), (-1, 'Lower')):
    for i in range(36):
        a = radians(5.0 + 10.0 * i)
        K.axial_bolt(f'{tag} ring bolt {i + 1:02d}', a, 1.115, sign * 0.582, sign=sign, rad=0.022, h=0.014, mat=STEEL)
    for i in range(8):
        a = radians(22.5 + 45.0 * i)
        K.box_at(f'{tag} ring hoist lug {i + 1}', a, 1.224, sign * 0.520, 0.070, 0.048, 0.110, TITAN, bevel=0.010, segments=2)
        K.radial_hex(f'{tag} lug screw {i + 1}', a, 1.248, sign * 0.520, 0.009, 0.0012, DARK)
        K.radial_hex(f'{tag} lug pin {i + 1}', a, 1.246, sign * 0.495, 0.011, 0.004, STEEL)
    # index marks around the ring outer wall
    for i in range(12):
        a = radians(15.0 + 30.0 * i)
        K.radial_hex(f'{tag} ring index {i + 1}', a, 1.242, sign * 0.512, 0.010, 0.003, AMBER)
    # grounding straps on ring OD
    for i, az in enumerate((12.0, 102.0, 192.0, 282.0)):
        K.box_at(f'{tag} ring ground strap {i + 1}', radians(az), 1.242, sign * 0.528, 0.050, 0.006, 0.060, COPPER, bevel=0.002, segments=1)
        K.radial_hex(f'{tag} ring ground screw {i + 1}', radians(az), 1.246, sign * 0.528, 0.008, 0.004, STEEL)

# ---------------------------------------------------------------------------
# 8 longerons + 2 ring frames
# ---------------------------------------------------------------------------
LON_ANGLES = [22.5 + 45.0 * k for k in range(8)]
for k, az in enumerate(LON_ANGLES):
    a = radians(az)
    K.box_at(f'Longeron web {k + 1}', a, 1.172, 0.0, 0.044, 0.055, 0.900, CARBON, bevel=0.008, segments=2)
    K.box_at(f'Longeron outer cap {k + 1}', a, 1.206, 0.0, 0.094, 0.026, 0.900, CARBON, bevel=0.008, segments=2)
    K.box_at(f'Longeron inner cap {k + 1}', a, 1.150, 0.0, 0.080, 0.020, 0.900, CARBON, bevel=0.006, segments=2)
    for s in (-1, 1):
        K.radial_hex(f'Longeron end bolt {k + 1} {s:+d}', a, 1.219, s * 0.400, 0.011, 0.005, STEEL)
        K.radial_disc(f'Longeron end washer {k + 1} {s:+d}', a, 1.219, s * 0.400, 0.023, 0.004, DARK)

for j, zc in enumerate((-0.155, 0.155)):
    K.lathe(f'Ring frame {j + 1}', K.ring_profile(1.150, 1.196, zc - 0.024, zc + 0.024, 0.006), ANOD, n=128, sharp=0.40)

# ---------------------------------------------------------------------------
# Panel bays: 1,3,6,7 fixed white panels; 2,5 doors; 0,4 open
# ---------------------------------------------------------------------------
BAY_MID = {k: 22.5 + 45.0 * k + 22.5 for k in range(8)}  # 45,90,135,180,225,270,315,360(0)

PANEL_PROFILE = [(1.166, -0.446), (1.192, -0.441), (1.197, -0.432), (1.197, 0.432),
                 (1.192, 0.441), (1.166, 0.446)]


def add_panel(bay, mat=CERAMIC):
    a0 = radians(22.5 + 45.0 * bay + 2.6)
    a1 = radians(22.5 + 45.0 * (bay + 1) - 2.6)
    mid = (a0 + a1) / 2.0
    K.arc_solid(f'Bay {bay + 1} panel', PANEL_PROFILE, a0, a1, 22, mat)
    # fastener rows (top/bottom edges) + side rows
    for zi, zc in enumerate((-0.404, 0.404)):
        for t in (0.16, 0.34, 0.50, 0.66, 0.84):
            az = (BAY_MID[bay] - 22.5 + 2.6) + (45.0 - 5.2) * t
            K.radial_hex(f'Bay {bay + 1} edge bolt {zi + 1}-{t:.2f}', radians(az), 1.197, zc, 0.009, 0.005, STEEL)
    for side, az in ((0, (BAY_MID[bay] - 22.5 + 3.9)), (1, (BAY_MID[bay] + 22.5 - 3.9))):
        for zc in (-0.27, -0.09, 0.09, 0.27):
            K.radial_hex(f'Bay {bay + 1} side bolt {side + 1}-{zc:+.2f}', radians(az), 1.197, zc, 0.009, 0.005, STEEL)
    return a0, a1


for bay in (1, 3, 6, 7):
    add_panel(bay)

# ---------------------------------------------------------------------------
# Internal thrust structure (visible through the two open bays and from above)
# ---------------------------------------------------------------------------
THRUST_Z0, THRUST_Z1 = 0.300, 0.345
thrust_prof = [(0.300, THRUST_Z0), (1.140, THRUST_Z0), (1.162, 0.312), (1.162, 0.334),
               (1.140, THRUST_Z1), (0.300, THRUST_Z1)]
K.lathe('Thrust plate', thrust_prof, AL, n=96, sharp=0.40)
# reinforced engine mount ring under the thrust plate
K.lathe('Engine mount ring', K.ring_profile(0.300, 0.405, 0.185, 0.345, 0.010), AL, n=96, sharp=0.40)
for i in range(16):
    a = radians(11.25 + 22.5 * i)
    K.axial_bolt(f'Engine mount bolt {i + 1:02d}', a, 0.355, 0.195, sign=-1, rad=0.015, h=0.011, mat=STEEL)
# 8 radial gussets under the thrust plate
for k in range(8):
    a = radians(45.0 * k)
    K.box_at(f'Thrust gusset {k + 1}', a, 0.760, 0.228, 0.032, 0.700, 0.150, AL, bevel=0.006, segments=2)
    K.box_at(f'Thrust gusset foot {k + 1}', a, 0.930, 0.160, 0.070, 0.240, 0.030, AL, bevel=0.005, segments=1)
# 4 lightening holes modelled as recessed rings on the thrust plate top face
for k in range(4):
    a = radians(45.0 + 90.0 * k)
    K.axial_disc(f'Thrust plate lightening port {k + 1}', a, 0.88, THRUST_Z1 - 0.004, 0.058, 0.008, DARK, n=28)
    K.axial_disc(f'Thrust plate lightening ring {k + 1}', a, 0.88, THRUST_Z1 + 0.0005, 0.070, 0.010, ANOD, n=28)
# internal cable conduits in open bays 0 & 4
for idx, az in enumerate((40.0, 230.0)):
    a = radians(az)
    p0 = Vector(K.point(a, 1.135, -0.43)); p1 = Vector(K.point(a, 1.135, 0.43))
    K.rod(f'Open bay conduit {idx + 1}', p0, p1, 0.018, ANOD, n=14)
    for zc in (-0.34, -0.17, 0.0, 0.17, 0.34):
        K.radial_hex(f'Open bay conduit clamp {idx + 1}-{zc:+.2f}', a, 1.152, zc, 0.010, 0.008, DARK)
    c0 = Vector(K.point(radians(az + 7.0), 1.130, -0.40)); c1 = Vector(K.point(radians(az + 7.0), 1.130, 0.40))
    K.rod(f'Open bay harness {idx + 1}', c0, c1, 0.011, COPPER, n=10)

# ---------------------------------------------------------------------------
# Access doors in bays 2 and 5 (mid az 135, 270)
# ---------------------------------------------------------------------------
for bay in (2, 5):
    add_panel(bay, CERAMIC)
    mid = BAY_MID[bay]
    F, c, x, y, n = K.radial_frame(mid, 0.0, 1.197, extra=0.0)
    frame = K.rounded_rect_prism(f'Access door {bay} frame', 0.340, 0.680, 0.022, 0.060, ANOD, corner_seg=5, bevel=0.006)
    K.place(frame, F, dz=0.012)
    leaf = K.rounded_rect_prism(f'Access door {bay} leaf', 0.280, 0.600, 0.026, 0.050, CERAMIC, corner_seg=5, bevel=0.007)
    K.place(leaf, F, dz=0.026)
    # 8 bolts follow the cylindrical surface (polar placement keeps the 1.25 m envelope)
    for k, (daz, zc) in enumerate(((-7.4, 0.290), (7.4, 0.290), (-7.4, -0.290), (7.4, -0.290),
                                   (-7.4, 0.050), (7.4, 0.050), (0.0, 0.290), (0.0, -0.290))):
        K.radial_disc(f'Access door {bay} washer {k + 1}', radians(mid + daz), 1.218, zc, 0.018, 0.005, DARK, n=14)
        K.radial_hex(f'Access door {bay} bolt {k + 1}', radians(mid + daz), 1.220, zc, 0.012, 0.008, STEEL)
    # 2 hinges on the left edge + latch and red handle on the right (polar boxes)
    for k, dy in enumerate((-0.200, 0.200)):
        K.box_at(f'Access door {bay} hinge {k + 1}', radians(mid - 8.6), 1.230, dy, 0.052, 0.032, 0.082, TITAN, bevel=0.008, segments=2)
        K.rod(f'Access door {bay} hinge pin {k + 1}', K.cyl(mid - 9.0, 1.237, dy - 0.055), K.cyl(mid - 9.0, 1.237, dy + 0.055), 0.010, STEEL, n=12)
    K.box_at(f'Access door {bay} latch', radians(mid + 8.6), 1.230, 0.0, 0.044, 0.032, 0.120, TITAN, bevel=0.008, segments=2)
    K.box_at(f'Access door {bay} handle', radians(mid + 8.6), 1.244, -0.020, 0.030, 0.010, 0.072, RED, bevel=0.004, segments=1)
    K.local_text('ACCESS', F, 0.0, 0.395, 0.004, 0.032, WHITE)

# ---------------------------------------------------------------------------
# Separation plane hardware (bottom face z=-0.60)
# ---------------------------------------------------------------------------
for i, az in enumerate((22.5 + 45.0 * k for k in range(8))):
    a = radians(az)
    K.axial_disc(f'Separation pusher {i + 1} body', a, 1.020, -0.580, 0.036, 0.032, TITAN, n=24)
    K.axial_disc(f'Separation pusher {i + 1} cap', a, 1.020, -0.590, 0.026, 0.016, BRASS, n=20)
    K.axial_disc(f'Separation pusher {i + 1} lock', a, 1.020, -0.597, 0.010, 0.006, RED, n=14)
for i, az in enumerate((45.0, 135.0, 225.0, 315.0)):
    a = radians(az)
    K.axial_disc(f'Guide pin {i + 1} flange', a, 0.905, -0.575, 0.040, 0.040, ANOD, n=24)
    K.axial_disc(f'Guide pin {i + 1} tip', a, 0.905, -0.594, 0.024, 0.012, STEEL, n=24)
for i, az in enumerate((90.0, 270.0)):
    a = radians(az)
    K.box_at(f'Umbilical plate {i + 1}', a, 1.075, -0.485, 0.150, 0.050, 0.090, ANOD, bevel=0.006, segments=2)
    for k, dx in enumerate((-0.045, 0.0, 0.045)):
        K.radial_disc(f'Umbilical plate {i + 1} pin {k + 1}', a, 1.100, -0.485, 0.012, 0.010, BRASS, n=3, dx=dx)
# red separation-plane witness stripes on outer bottom ring
for az in (7.5, 97.5, 187.5, 277.5):
    K.radial_hex(f'Separation witness {az:.0f}', radians(az), 1.242, -0.512, 0.014, 0.003, RED)

# ---------------------------------------------------------------------------
# External fittings: cable conduit, purge/drain bosses
# ---------------------------------------------------------------------------
for i, zc in enumerate((-0.34, -0.11, 0.11, 0.34)):
    K.box_at(f'Cable conduit saddle {i + 1}', radians(337.5), 1.2305, zc, 0.064, 0.021, 0.050, ANOD, bevel=0.004, segments=1)
    K.radial_hex(f'Cable conduit saddle screw {i + 1}', radians(337.5), 1.241, zc, 0.008, 0.004, STEEL)
K.box_at('Cable conduit', radians(337.5), 1.228, 0.0, 0.036, 0.026, 0.860, ANOD, bevel=0.006, segments=2)
for k, zc in enumerate((-0.408, 0.408)):
    K.box_at(f'Cable junction box {k + 1}', radians(337.5), 1.220, zc, 0.115, 0.048, 0.075, ANOD, bevel=0.008, segments=2)
    K.radial_hex(f'Cable junction box connector {k + 1}', radians(337.5), 1.235, zc, 0.014, 0.008, BRASS)
for i, az in enumerate((10.0, 190.0)):
    K.radial_disc(f'Purge port {i + 1} boss', radians(az), 1.242, -0.500, 0.028, 0.006, BRASS, n=20)
    K.radial_hex(f'Purge port {i + 1} cap', radians(az), 1.242, -0.500, 0.018, 0.008, STEEL)

# ---------------------------------------------------------------------------
# Markings
# ---------------------------------------------------------------------------
F, *_ = K.radial_frame(315.0, 0.235, 1.197, extra=0.001)
plate = K.rounded_rect_prism('Interstage data plate', 0.46, 0.145, 0.014, 0.028, ANOD, corner_seg=4, bevel=0.004)
K.place(plate, F, dz=0.011)
K.local_text('INTERSTAGE IS-25', F, 0.0, 0.022, 0.020, 0.043, WHITE)
K.local_text('MB-X3-STR-INTERSTAGE-IS25-A', F, 0.0, -0.032, 0.020, 0.0145, WHITE)
strip = K.box_centered('Interstage data plate amber strip', 0.13, 0.012, 0.005, AMBER, bevel=0.001, segments=1)
K.place(strip, F, dx=-0.13, dy=0.052, dz=0.020)
F, *_ = K.radial_frame(0.0, -0.080, 1.197, extra=0.001)
t = K.local_text('NO STEP', F, 0.0, 0.0, 0.004, 0.034, WHITE); t.data.extrude = 0.0006
F, *_ = K.radial_frame(90.0, 0.260, 1.197, extra=0.001)
arrow = K.box_centered('Interstage flow arrow', 0.038, 0.150, 0.005, AMBER, bevel=0.001, segments=1)
K.place(arrow, F, dz=0.005)
head = K.box_centered('Interstage flow arrow head', 0.090, 0.060, 0.005, AMBER, bevel=0.001, segments=1)
K.place(head, F, dy=0.098, dz=0.005)
F, *_ = K.radial_frame(180.0, 0.300, 1.197, extra=0.001)
t = K.local_text('SEP PLANE -Z', F, 0.0, 0.0, 0.004, 0.030, RED); t.data.extrude = 0.0006

# ---------------------------------------------------------------------------
# Bake / export
# ---------------------------------------------------------------------------
merged, verts, stats, bounds = K.bake_group(PART, W, D, H, assert_bounds=True)
assert abs(bounds['z'][0] + 0.60) < 0.0005 and abs(bounds['z'][1] - 0.60) < 0.0005, bounds['z']
assert bounds['max_r'] <= 1.2505 and bounds['max_r'] >= 1.245, bounds['max_r']
K.export_glb(merged, OUT / (PART + '.glb'))
K.export_fbx_unit(merged, OUT / ('SM_' + PART + '.fbx'), W, D, H)

mechanisms = {
    'schema': 'cosmfoundry.mechanisms', 'schema_version': 1,
    'part_id': PART, 'designation': 'MB-X3-STR-INTERSTAGE-IS25-A',
    'display_name': '2.5 m Interstage Adapter',
    'asset_glb': PART + '.glb', 'units': 'metres', 'axes': {'up': '+Z', 'separation_plane': '-Z'},
    'envelope_m': {'diameter': W, 'height': H},
    'interfaces': {
        'upper_ring': {'z_m': [0.460, 0.600], 'outer_radius_m': 1.242, 'bolts': 36, 'hoist_lugs': 8},
        'lower_ring': {'z_m': [-0.600, -0.460], 'outer_radius_m': 1.242, 'bolts': 36, 'hoist_lugs': 8},
    },
    'separation_plane': {'z_m': -0.600, 'normal': [0.0, 0.0, -1.0], 'spring_pushers': 8, 'guide_pins': 4, 'umbilicals': 2},
    'structure': {
        'longerons': {'count': 8, 'angles_deg': LON_ANGLES, 'material': 'carbon composite'},
        'ring_frames_z_m': [-0.155, 0.155],
        'open_bays': [45.0, 225.0],
        'access_door_bays': [135.0, 270.0],
        'panel_bays': [90.0, 180.0, 315.0, 0.0],
        'thrust_plate': {'z_m': [0.300, 0.345], 'outer_radius_m': 1.162,
                         'engine_mount_bore_radius_m': 0.300, 'mount_bolts': 16,
                         'mount_ring_z_m': [0.185, 0.345], 'radial_gussets': 8},
    },
    'main_components': [
        {'key': 'rings', 'description': 'Upper/lower 2.5 m Al-Li interface rings, 36 bolts + 8 hoist lugs each'},
        {'key': 'longerons', 'description': '8 carbon composite I-section longerons + 2 anodized ring frames'},
        {'key': 'panels', 'description': '4 bolted white composite barrel panels + 2 raised bolted access doors (az 135/270) + 2 open bays (az 45/225)'},
        {'key': 'thrust_structure', 'description': 'Internal Al-Li thrust plate with 0.60 m engine mount ring (16 bolts) and 8 radial gussets'},
        {'key': 'separation', 'description': 'Bottom separation plane: 8 spring pushers, 4 guide pins, 2 umbilical connector plates'},
        {'key': 'fittings', 'description': 'Cable conduit with saddles + 2 junction boxes, 2 purge ports'},
        {'key': 'markings', 'description': 'INTERSTAGE IS-25 data plate, NO STEP, flow arrow, SEP PLANE -Z'},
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
st.render(OUT, PART, (2.75, -4.85, 2.05), (0.0, 0.0, 0.0), 56.0, 1500, 1200)
st.render(OUT, PART + '_interior', (0.50, -1.30, 3.35), (0.0, 0.0, 0.22), 44.0, 1300, 1300, floor=False)
st.render(OUT, PART + '_door', (-2.35, -3.15, 0.85), (-0.85, -0.35, -0.02), 68.0, 1400, 1100)
st.render(OUT, PART + '_base', (2.05, -3.85, -2.10), (0.0, 0.0, -0.38), 58.0, 1400, 1100, floor=False)
K.save_blend(OUT, PART)
print('DONE', OUT, flush=True)
