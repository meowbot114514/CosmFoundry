"""Survey aircraft and the optional payload pallet (non-catalogue demo art).

Axes follow the assembler's aircraft frame: +X nose, +Z up, +Y left. Every part
is centred and fills its declared envelope so the shared MeshScaleM applies.
The caller owns the scene, materials, baking and export. The first object of
each build uses Al-Li so material slot 0 matches the catalogue convention.
"""
from math import cos, pi, sin

import bpy
from mathutils import Matrix

import cf25r_kit as K


def _palette():
    m = K.materials
    return {name: m['MB.' + key] for name, key in {
        'al': 'AlLithium2195', 'dark': 'AlAnodized7075', 'white': 'CeramicWhite',
        'glass': 'SapphireGlass', 'heat': 'HeatTintedInconel', 'amber': 'AmberAnodized',
        'carbon': 'Carbon', 'steel': 'Steel17-7', 'red': 'SafetyRed', 'brass': 'Brass'}.items()}


def _box(name, center, size, mat, bevel=.004, segments=2):
    o = K.box_centered(name, *size, mat, bevel=bevel, segments=segments)
    o.location = center
    return o


def _lathe_x(name, profile, mat, n=48):
    """Bodies of revolution along the aircraft's +X axis."""
    o = K.lathe(name, profile, mat, n=n)
    o.rotation_euler = (0.0, pi / 2, 0.0)
    return o


def _ring_x(name, r_in, r_out, x, width, mat, n=48):
    o = K.lathe(name, K.ring_profile(r_in, r_out, -width / 2, width / 2, width * .2), mat, n=n)
    o.rotation_euler = (0.0, pi / 2, 0.0)
    o.location = (x, 0.0, 0.0)
    return o


def _rotate_group_to_x():
    """Turn one lathe-frame assembly so its +Z axis becomes the aircraft nose."""
    bpy.context.view_layer.update()
    turn = Matrix.Rotation(pi / 2, 4, 'Y')
    for obj in K.group.objects:
        obj.matrix_world = turn @ obj.matrix_world
    bpy.context.view_layer.update()


def _fuselage(m, dims):
    length, width, height = dims
    half, r = length / 2.0, width / 2.0
    stations = [(-1.00, .01), (-.985, .16), (-.94, .30), (-.80, .46), (-.58, .64),
                (-.30, .82), (0.0, 1.0), (.28, 1.0), (.52, .96), (.70, .84),
                (.834, .62), (.93, .34), (.985, .16), (1.0, .04)]
    body = _lathe_x('Pressure fuselage',
                    [(r * f, z * half) for z, f in stations] + [(0.0, half)],
                    m['al'], n=72)
    assert body
    for z, f in stations[1:]:
        if .2 <= f < 1.0:
            outer = r * min(f * 1.012, 1.0)
            _ring_x('Frame hoop', r * f * .90, outer, z * half, .055, m['dark'])
    _ring_x('Wing carry-through', r * .80, r, -.02 * half, .16, m['dark'])
    _ring_x('Anti-glare band', r * .93, r, .50 * half, .09, m['carbon'])
    _ring_x('Datum stripe', r * .96, r, -.46 * half, .06, m['amber'])
    for side, tag in ((1, 'L'), (-1, 'R')):
        for i in range(7):
            _box('Cabin window ' + tag, ((.36 - i * .14) * half, side * r * .93, .26),
                 (.145, .04, .22), m['glass'], .012)
        _box('Access door ' + tag, (-.22 * half, side * r * .96, .06),
             (.52, .05, .40), m['dark'], .012)
        for k in range(4):
            K.rod('Door hinge ' + tag, (-.44 * half + k * .17, side * r * .94, -.13),
                  (-.44 * half + k * .17, side * r * .94, -.03), .013, m['steel'], n=8)
        _box('Engine pylon ' + tag, (-.74 * half, side * r * .48, -.10),
             (.42, .10, .26), m['al'], .010)
        for k in range(3):
            K.rod('Pylon bolt ' + tag, (-.90 * half + k * .13, side * r * .53, -.10),
                  (-.90 * half + k * .13, side * r * .58, -.10), .014, m['steel'], n=8)
    _box('Nose sensor', (.985 * half, 0.0, .10), (.07, .22, .14), m['dark'], .02)
    decal = K.frame_at(K.Vector((0.0, r * .99, .02)), K.Vector((1, 0, 0)),
                       K.Vector((0, 0, 1)), K.Vector((0, 1, 0)))
    K.local_text('SURVEY 01', decal, 0, 0, 0, .10, m['white'])
    return dict(archetype='survey fuselage', nose='+X', up='+Z', cabin_windows=14, pylons=2)


def _cockpit(m, dims):
    w, d, h = dims
    # Sill first: it carries the Al-Li slot zero and closes the canopy bottom.
    _box('Canopy sill', (0.0, 0.0, -.5 * h + .014), (w * .96, d * .96, .028), m['al'], .006)
    n = 44
    verts = []
    for j in range(13):
        a = .5 * pi * (j / 12) * .98
        verts.extend((.5 * w * cos(a) * cos(t), .5 * d * cos(a) * sin(t),
                      -.5 * h + h * sin(a)) for t in K.angles(n))
    faces = [tuple(reversed(range(n))), tuple(range(12 * n, 13 * n))]
    for j in range(12):
        for k in range(n):
            a = j * n + k
            b = j * n + (k + 1) % n
            faces.append((a, b, b + n, a + n))
    K.mesh_obj('Smoked canopy', verts, faces, m['glass'], smooth=True)
    for station in (0.0, .25, .5, .75, 1.0):
        x0 = (station - .5) * w * .92
        arc = [(x0, .5 * d * .975 * sin(-.5 * pi + pi * i / 24),
                -.5 * h + h * .975 * cos(-.5 * pi + pi * i / 24)) for i in range(25)]
        for a, b in zip(arc, arc[1:]):
            K.rod('Canopy bow', a, b, .012, m['dark'], n=8)
    for side in (-1, 1):
        _box('Sill latch', (-.30 * w, side * .47 * d, -.44 * h), (.12, .03, .04),
             m['amber'], .004)
        for i in range(6):
            K.rod('Sill fastener', (-.42 * w + i * .16 * w, side * .48 * d, -.42 * h),
                  (-.42 * w + i * .16 * w, side * .50 * d, -.42 * h), .010, m['steel'], n=8)
    return dict(archetype='survey canopy', glazing='five bow', frame='+X')


def _aerofoil(pid, dims, m):
    vertical = pid == 'tail_fin'
    paired = pid == 'stabilizer'
    if vertical:
        chord, thick, span = dims        # X chord, Y thickness, Z span
    else:
        chord, span, thick = dims        # X chord, Y span, Z thickness
    profile = [(0.0, .04), (.025, .48), (.10, .84), (.24, 1.0), (.42, .95),
               (.70, .59), (.92, .27), (1.0, .06)]
    outline = profile + [(t, -v) for t, v in reversed(profile)]
    cuts = [0.0, .06, .12, .30, .48, .62, .78, .90, 1.0]

    def place(u, t, v, sign):
        c = chord * (1.0 - .58 * u)
        x = -.5 * chord + .30 * chord * u + t * c
        th = v * thick * .5 * (1.0 - .62 * u)
        if vertical:
            return (x, th, (u - .5) * span)
        if paired:
            return (x, sign * u * span * .5, th)
        lateral = (u - .5) if pid == 'wing_left' else (.5 - u)
        return (x, lateral * span, th)

    for sign in ((1, -1) if paired else (1,)):
        verts, faces, slots = [], [], []
        for u in cuts:
            for t, v in outline:
                verts.append(place(u, t, v, sign))
        n = len(outline)
        for row in range(len(cuts) - 1):
            for j in range(n):
                a = row * n + j
                b = row * n + (j + 1) % n
                faces.append((a, b, b + n, a + n))
                t = outline[j][0]
                if cuts[row] < .06:
                    slots.append(0)
                elif t < .10:
                    slots.append(2)
                elif cuts[row] > .90:
                    slots.append(3)
                else:
                    slots.append(1)
        faces.append(tuple(range(n)))
        faces.append(tuple(reversed(range(len(verts) - n, len(verts)))))
        slots.extend([0, 3])
        skin = K.mesh_obj('Spar and shaped skin', verts, faces, m['al'], smooth=True, sharp=.57)
        for material in (m['white'], m['dark'], m['carbon']):
            skin.data.materials.append(material)
        for face, slot in zip(skin.data.polygons, slots):
            face.material_index = slot
        # Trailing-edge flap runners and a tip navigation light.
        for side in (-1, 1):
            for u in (.22, .55, .82):
                p = place(u, .80, side * .42, sign)
                q = place(u + .04, .62, side * .46, sign)
                K.rod('Flap runner', p, q, thick * .10, m['dark'], n=12)
        lit = m['red'] if sign > 0 else m['glass']
        K.rod('Position light', place(.94, .22, 0.0, sign), place(.995, .22, 0.0, sign),
              thick * .22, lit, n=14)
        if vertical:
            _box('Fin root fairing', (-.05 * chord, 0.0, -span * .5 + .026),
                 (chord * .46, thick * .96, .05), m['dark'], .008)
    return dict(archetype='swept lifting surface', chord='+X', vertical=vertical, paired=paired)


def _nacelle(pid, dims, m):
    side = 1 if pid == 'jet_left' else -1
    length, width, _ = dims
    r, half = width / 2.0, length / 2.0
    # Build in the lathe frame (local Z is the axis), then turn the whole group
    # so every detail shares one orientation.
    K.lathe('Intake lip', K.ring_profile(r * .74, r, half * .90, half * .999, .008),
            m['al'], n=56)
    K.lathe('Nacelle', [(r * f, z) for f, z in
                        ((.0, half * .999), (.20, half * .999), (.30, half * .94),
                         (.34, half * .72), (.36, half * .2), (.33, -half * .52),
                         (.26, -half * .88), (.20, -half * .999))], m['white'], n=56)
    K.lathe('Inlet duct', [(0.0, half * .62), (r * .80, half * .62),
                           (r * .82, half * .60), (0.0, half * .60)], m['carbon'], n=48)
    K.lathe('Spinner', [(0.0, half * .80), (r * .30, half * .78),
                        (r * .28, half * .60), (0.0, half * .52)], m['dark'], n=32)
    for a in K.angles(16):
        K.rod('Fan blade', K.point(a, r * .20, half * .70),
              K.point(a + .28, r * .74, half * .66), r * .075, m['steel'], n=10)
    K.lathe('Fan case flange', K.ring_profile(r * .70, r * .98, half * .571, half * .599, .006),
            m['dark'], n=48)
    K.lathe('Nacelle stripe', K.ring_profile(r * .96, r, -half * .13, -half * .07, .012),
            m['amber'], n=48)
    K.lathe('Exhaust barrel', [(r * .50, -half * .999), (r * .56, -half * .97),
                               (r * .60, -half * .72), (r * .62, -half * .55),
                               (r * .56, -half * .52)], m['heat'], n=48)
    K.lathe('Exhaust plug', [(0.0, -half * .985), (r * .16, -half * .94),
                             (r * .30, -half * .70), (r * .28, -half * .56),
                             (0.0, -half * .52)], m['dark'], n=32)
    for a in K.angles(12):
        K.rod('Petal spline', K.point(a, r * .57, -half * .99),
              K.point(a, r * .60, -half * .56), r * .022, m['dark'], n=8)
    inboard = 0.0 if side > 0 else pi
    K.box_at('Inboard access plate', inboard, r * .92, half * .10,
             half * .34, .03, r * .52, m['al'], bevel=.008)
    for i in range(5):
        K.box_at('Drain', inboard, r * .96, r * (-.18 + i * .09),
                 half * .24, .012, .014, m['dark'], bevel=.002)
    _rotate_group_to_x()
    return dict(archetype='survey turbofan', side=side, fan_blades=16, exhaust='-X')


def _payload(m, dims):
    w, d, h = dims
    _box('Instrument case', (0.0, 0.0, 0.0), (w * .94, d * .94, h * .96), m['al'], .045)
    for sx in (-1, 1):
        for sy in (-1, 1):
            _box('Load post', (sx * w * .46, sy * d * .46, 0.0), (.07, .07, h), m['dark'], .010)
            for sz in (-1, 1):
                _box('Tie fixture', (sx * w * .46, sy * d * .46, sz * h * .46),
                     (.07, .07, .05), m['steel'], .008)
    for a in K.angles(4, pi / 4):
        K.box_at('Thermal cladding', a, w * .46, 0.0, w * .25, .022, h * .86, m['white'],
                 bevel=.004)
        for sz in (-1, 1):
            K.box_at('Restraint', a, w * .475, sz * h * .36, w * .26, .016, .05, m['amber'],
                     bevel=.003)
        K.box_at('Cargo label', a, w * .470, 0.0, w * .17, .014, h * .18, m['dark'],
                 bevel=.003)
    _box('Lifting eye', (0.0, 0.0, h * .48), (w * .18, d * .10, .036), m['steel'], .008)
    return dict(archetype='pressurised payload pallet', posts=4)


def build(pid, size):
    m = _palette()
    dims = tuple(float(v) for v in size)
    if pid == 'fuselage':
        return _fuselage(m, dims)
    if pid == 'cockpit':
        return _cockpit(m, dims)
    if pid in ('wing_left', 'wing_right', 'tail_fin', 'stabilizer'):
        return _aerofoil(pid, dims, m)
    if pid in ('jet_left', 'jet_right'):
        return _nacelle(pid, dims, m)
    if pid == 'payload':
        return _payload(m, dims)
    raise KeyError(pid)
