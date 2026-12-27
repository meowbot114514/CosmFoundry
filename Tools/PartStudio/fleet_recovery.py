"""Editable MB structural, separation, recovery and pad hardware for Blender 5.2.

The caller creates the scene/materials/edit group and performs all exports.
Coordinates: metres, centred, +Z forward, thermal face and shoes down. On
side-mounted fittings -X is the vehicle interface. All labels are real geometry.
"""
from math import cos, pi, sin

from mathutils import Vector

import cf25r_kit as K


# Proposed art envelopes, NOT catalogue activation or new physics values.
RESERVED_SIZE = {
    'cfp-000001': (2.5, 2.5, .34),     # FR25
    'cfp-000003': (2.5, 2.5, .52),     # SP25
    'cfp-000008': (1.10, .82, 1.80),   # LC25: one pad-side clamp
    'cfp-000009': (.48, .82, 1.0),     # UM25: one service plate
    'cfp-000010': (2.5, 2.5, .68),     # EQ25
    'cfp-000015': (5., 5., .60),       # CB5
    'cfp-000016': (5., 5., .48),       # FJ5
    'cfp-000020': (5., 5., 2.2),       # IS5
    'cfp-000021': (5., 5., 1.8),       # BT5
    'cfp-000022': (5., 5., 1.12),      # PAF5
    'cfp-000023': (5., 5., .72),       # HS5
    'cfp-000024': (5., 5., 2.48),      # RC5
    'cfp-000029': (6., 6., .68),       # CB6
    'cfp-000030': (6., 6., .56),       # FJ6
    'cfp-000034': (6., 6., 2.78),      # IS6
    'cfp-000035': (6., 6., 2.15),      # BT6
    'cfp-000036': (6., 6., 1.38),      # PAF6
    'cfp-000037': (6., 6., .85),       # HS6
    'cfp-000038': (6., 6., 2.90),      # RC6
}

_CLAMP = {
    # designation, independent shoes, spring cassettes, release housings
    'decoupler_tiny': ('TD06', 8, 3, 1),
    'decoupler_s': ('TD12', 12, 4, 1),
    'decoupler_xl': ('TD37', 18, 6, 2),
    'cfp-000015': ('CB5', 22, 6, 2),
    'cfp-000029': ('CB6', 26, 8, 4),
}
_FRANGIBLE = {'cfp-000001': ('FR25', 12), 'cfp-000016': ('FJ5', 18), 'cfp-000030': ('FJ6', 24)}
_SHIELDS = {'heat_shield_s': ('HS12', 8), 'heat_shield_m': ('HS25', 10),
            'heat_shield_xl': ('HS37', 12), 'cfp-000023': ('HS5', 14), 'cfp-000037': ('HS6', 16)}
_PACKS = {
    # designation, restraint tapes, top closures, shoulder, top radius
    'parachute_s': ('MK10', 4, 1, .64, .623),
    'parachute_drogue': ('MK2R', 5, 1, .388, .324),
    'parachute': ('MK16', 6, 1, .521, .477),
    'parachute_mk25': ('MK25', 8, 2, .565, .551),
    'parachute_l': ('MK25XL', 9, 3, .66, .672),
    'parachute_xl': ('MK40', 12, 4, .731, .735),
    'cfp-000024': ('RC5', 15, 5, .701, .755),
    'cfp-000038': ('RC6', 18, 6, .742, .801),
}
_LEGS = {'landing_leg': 1, 'landing_leg_m': 2, 'landing_leg_xl': 3}


class _Hardware:
    """Polar geometry in radius fractions; axial stations are [0, 1].

    For non-circular hardware x/y use fractions of the respective half-axis.
    Arbitrary-axis fasteners, struts and sweeps take world-space endpoints.
    """
    def __init__(self, size):
        w, d, self.h = size
        self.r, self.dy = w / 2, d / 2
        (self.al, self.dark, self.steel, self.amber, self.black, self.red,
         self.white, self.bronze, self.ablator) = [K.materials['MB.' + name] for name in (
            'AlLithium2195', 'AlAnodized7075', 'Steel17-7', 'AmberAnodized', 'Carbon',
            'SafetyRed', 'CeramicWhite', 'CopperBraid', 'Ablator')]

    def z(self, t):
        return (t - .5) * self.h

    def p(self, x, y, t):
        return Vector((x * self.r, y * self.dy, self.z(t)))

    def at(self, a, r, t):
        return Vector(K.point(a, r * self.r, self.z(t)))

    def turn(self, name, profile, mat, n=64, xy=(0, 0)):
        return K.lathe(name, [(r * self.r, self.z(t)) for r, t in profile], mat,
                       n=n, loc=(xy[0] * self.r, xy[1] * self.dy, 0))

    def ring(self, name, ri, ro, lo, hi, mat, n=64, xy=(0, 0)):
        return self.turn(name, [(ri, lo), (ro, lo), (ro, hi), (ri, hi)], mat, n, xy)

    def sector(self, name, a, span, profile, mat, segments=6):
        return K.arc_solid(name, [(r * self.r, self.z(t)) for r, t in profile],
                           a - span * .5, a + span * .5, segments, mat)

    def block(self, name, x, y, t, w, d, ht, mat, bevel=.018):
        obj = K.box_centered(name, w * self.r, d * self.dy, ht * self.h, mat,
                             bevel=bevel * min(self.r, self.dy), segments=1)
        obj.location = self.p(x, y, t)
        return obj

    def panel(self, name, a, r, t, w, depth, ht, mat, dx=0., bevel=.007):
        return K.box_at(name, a, r * self.r, self.z(t), w * self.r, depth * self.r,
                        ht * self.h, mat, bevel=bevel * self.r, segments=1, dx=dx * self.r)

    def cheek(self, name, profile, y, thickness, mat):
        # Side plates have real returns at all edges (including hook cutouts).
        verts = [self.p(x, y + offset, t) for offset in (-thickness / 2, thickness / 2)
                 for x, t in profile]
        n = len(profile)
        faces = [tuple(reversed(range(n))), tuple(range(n, n * 2))]
        faces.extend((j, (j + 1) % n, (j + 1) % n + n, j + n) for j in range(n))
        return K.mesh_obj(name, verts, faces, mat)

    def pin(self, name, start, end, rad, mat, n=10, bevel=0.):
        axis = end - start
        if bevel:
            return K.rod(name, start, end, rad * self.r, mat, n=n, chamfer=bevel * self.r)
        r = rad * self.r
        return K.lathe(name, [(0, 0), (r, 0), (r, axis.length), (0, axis.length)],
                       mat, n=n, loc=start, rot=axis.to_track_quat('Z', 'Y').to_euler(),
                       smooth=n >= 10, sharp=.8)

    def beam(self, name, start, end, width, depth, mat):
        axis = end - start
        obj = K.box_centered(name, width * self.r, depth * self.r, axis.length, mat,
                             bevel=.005 * self.r, segments=1)
        obj.location = (start + end) / 2
        obj.rotation_euler = axis.to_track_quat('Z', 'Y').to_euler()
        return obj

    def sleeve(self, name, p, axis, ri, ro, length, mat, n=24):
        return K.lathe(name, [(ri * self.r, 0), (ro * self.r, 0),
                       (ro * self.r, length * self.r), (ri * self.r, length * self.r)],
                       mat, n=n, loc=p, rot=axis.to_track_quat('Z', 'Y').to_euler())

    def sweep(self, name, path, radius, mat, sides=8):
        # Transport a closed section along the path; shared cap vertices keep
        # these watertight after triangulation, unlike detached curve caps.
        verts, faces = [], []
        for i, center in enumerate(path):
            direction = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).normalized()
            if i == 0:
                x = direction.orthogonal().normalized()
            else:
                x = last.rotation_difference(direction) @ x
            last = direction
            y = direction.cross(x)
            verts.extend(center + (x * cos(a) + y * sin(a)) * (radius * self.r)
                         for a in K.angles(sides))
            if i:
                k = (i - 1) * sides
                for j in range(sides):
                    b = k + (j + 1) % sides
                    faces.append((k + j, b, b + sides, k + j + sides))
        faces.extend((tuple(reversed(range(sides))), tuple(range(len(verts) - sides, len(verts)))))
        return K.mesh_obj(name, verts, faces, mat, smooth=True, sharp=1.2)

    def spring(self, start, end, rad, wire, turns, mat):
        axis = (end - start).normalized()
        x = axis.orthogonal().normalized()
        y = axis.cross(x)
        n = turns * 10
        coil = [start.lerp(end, i / n) + (x * cos(i * pi / 5) + y * sin(i * pi / 5)) * (rad * self.r)
                for i in range(n + 1)]
        self.sweep('Compression spring', coil, wire, mat, 6)

    def flange(self, top, inside, outside, depth, holes, mat=None):
        # Two flush mating lands straddle a recessed continuous fastener track.
        def t(v):
            return 1 - depth * v if top else depth * v
        w = outside - inside
        title = 'Upper' if top else 'Lower'
        profile = [(inside, t(.08)), (inside + .04 * w, t(0)), (inside + .2 * w, t(0)),
                   (inside + .24 * w, t(.191)), (inside + .72 * w, t(.191)),
                   (inside + .755 * w, t(0)), (outside - .006, t(0)), (outside, t(.106)),
                   (outside, t(.84)), (outside - .016, t(1)), (inside, t(1))]
        self.turn(title + ' bolted land', profile, mat or self.al)
        lo, hi = sorted((t(.49), t(.7)))
        self.ring(title + ' dark keyway', outside - .011, outside + .003, lo, hi, self.dark)
        for a in K.angles(holes, pi / holes):
            r = inside + w * .475
            self.pin(title + ' seat fastener', self.at(a, r, t(.03)), self.at(a, r, t(.222)),
                     min(.023, w * .144), self.steel, 6)

    def mark(self, a, r, t, width, code, limit=.15):
        # Die-cut segmented serial. A closed solid for each dash keeps the
        # smallest labels independent of fonts and text tessellation settings.
        h = min(self.h * limit, self.r * width * .405)
        pitch = min(h * .688, width * self.r * .725 / len(code))
        self.panel('Dataplate ' + code, a, r, t, width, width * .057,
                   h / self.h, self.dark, bevel=width * .014)
        self.panel('Index flash', a, r + width * .031, t, width * .055, width * .014,
                   .701 * h / self.h, self.amber, dx=-width * .397, bevel=0)
        side, out, up = K.tangent(a), Vector(K.point(a, 1, 0)), Vector((0, 0, 1))
        origin = self.at(a, r + width * .033, t)
        segments = {'a': (-1, 2, 1, 2), 'b': (1, 2, 1, 0), 'c': (1, 0, 1, -2),
                    'd': (-1, -2, 1, -2), 'e': (-1, 0, -1, -2), 'f': (-1, 0, -1, 2),
                    'g': (-1, 0, 1, 0), 'h': (-1, 2, 0, 0), 'i': (1, 2, 0, 0),
                    'j': (0, 2, 0, -2), 'k': (0, 0, 1, -2), 'l': (0, 0, -1, -2),
                    'm': (-1, 0, 1, 2), 'n': (-1, 0, 1, -2)}
        glyphs = dict(zip('0123456789', ('abcdef', 'bc', 'abdeg', 'abcdg', 'bcfg',
                                          'acdfg', 'acdefg', 'abc', 'abcdefg', 'abcdfg')))
        glyphs.update(A='abcefg', B='cdefg', C='adef', D='bcdeg', E='adefg', F='aefg',
                      H='bcefg', I='adj', J='bcde', K='efmn', L='def', M='bcefhi', P='abefg',
                      Q='abcdefk', R='abefgk', S='acdfg', T='aj', U='bcdef', X='hikl')
        verts, faces = [], []
        for i, letter in enumerate(code):
            center = origin + side * ((i - (len(code) - 1) / 2) * pitch + width * self.r * .047)
            for stroke in glyphs[letter]:
                x1, y1, x2, y2 = segments[stroke]
                dx = (side * (x2 - x1) + up * (y2 - y1)) * (.068 * pitch)
                dy = out.cross(dx).normalized() * (.034 * pitch)
                dz = out * (width * self.r * .009)
                pos = center + (side * (x2 + x1) + up * (y2 + y1)) * (.091 * pitch)
                k = len(verts)
                verts.extend(pos + sx * dx + sy * dy + sz * dz for sz in (-1, 1)
                             for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)))
                faces.extend(((k + 3, k + 2, k + 1, k), (k + 4, k + 5, k + 6, k + 7)))
                for j in range(4):
                    b = k + (j + 1) % 4
                    faces.append((k + j, b, b + 4, k + j + 4))
        K.mesh_obj('Embossed ' + code, verts, faces, self.al)

    def jack(self, a, r, scale=1.):
        # A visible captive pusher inside the clear bore between interface lands.
        for t in (.202, .798):
            self.panel('Pusher foot', a, r + .047, t, .129 * scale, .195,
                       .097, self.dark, bevel=.008)
        self.pin('Guide spindle', self.at(a, r, .2), self.at(a, r, .803), .019 * scale, self.steel, 12)
        self.pin('Return bushing', self.at(a, r, .225), self.at(a, r, .332), .053 * scale, self.amber, 12)
        self.pin('Catch sleeve', self.at(a, r, .646), self.at(a, r, .786), .049 * scale, self.al, 12)
        self.spring(self.at(a, r, .319), self.at(a, r, .66), .038 * scale, .008 * scale, 3, self.steel)


def _separator(g, pid):
    fracture = pid in _FRANGIBLE
    if fracture:
        code, shoes = _FRANGIBLE[pid]
        jacks, releases = (4 if shoes == 12 else 6), 2
    else:
        code, shoes, jacks, releases = _CLAMP[pid]
    large = code.startswith('CB')
    bore = .773 if not large else .823
    for top in (False, True):
        g.flange(top, bore, .992, .133, shoes * 2)
        def t(v):
            return 1. - v if top else v
        g.turn('Recessed interface web', [(bore + .026, t(.113)), (.925, t(.113)),
               (.894, t(.227)), (.894, t(.375)), (.921, t(.413)), (.921, t(.483)),
               (bore + .012, t(.483)), (bore + .012, t(.346))], g.dark)
        for i, a in enumerate(K.angles(shoes, pi / shoes)):
            r = .923 if not large else .941
            g.sector('Scalloped load tab', a, .59 * pi / shoes, [(.87, t(.115)), (r, t(.115)),
                     (r, t(.171)), (.91, t(.354)), (.878, t(.412)), (.86, t(.412))],
                     g.al if i % 2 else g.steel, 2)
    g.ring('Separation shadow', bore, .883, .472, .528, g.black)
    for i, a in enumerate(K.angles(shoes, pi / shoes)):
        if fracture:
            g.sector('Waisted joint segment', a, 1.785 * pi / shoes,
                     [(.877, .296), (.93, .296), (.943, .387), (.921, .478),
                      (.921, .522), (.943, .613), (.93, .704), (.877, .704)], g.al, 5)
            for t in (.369, .631):
                g.pin('Bridge rivet', g.at(a, .928, t), g.at(a, .957, t), .021, g.dark, 8)
            if i % 3 == 0:
                g.panel('Witness tab', a, .954, .499, .064, .026, .143, g.amber)
        else:
            span = (1.80 if large else 1.704) * pi / shoes
            g.sector('Individual V shoe', a, span,
                     [(.883, .353), (.928, .331), (.956, .41), (.956, .59),
                      (.928, .669), (.883, .647), (.912, .521), (.912, .479)],
                     g.steel if large else g.al, 5)
            if i % 2 == 0:
                g.panel('Band keeper', a, .955, .514, .074, .042, .268, g.dark)
                g.panel('Keeper flag', a, .975, .59, .061, .019, .064, g.amber)
            else:
                g.pin('Shoe lock', g.at(a, .935, .598), g.at(a, .971, .598), .02, g.dark, 6)
    if fracture:
        g.ring('Fine parting seam', .903, .932, .486, .514, g.black)
        for t in (.422, .558):
            g.ring('Harness overwrap', .923, .952, t, t + .021, g.bronze, n=80)
    else:
        for a in K.angles(releases, pi / releases):
            g.sector('Split tension ribbon', a, 2 * pi / releases - .176,
                     [(.941, .454), (.968, .454), (.968, .546), (.941, .546)],
                     g.amber, max(12, 88 // releases))
    for a in K.angles(releases):
        g.panel('Electrical junction' if fracture else 'Release cassette', a, .915, .5,
                .341, .108, .614, g.dark, bevel=.019)
        g.mark(a, .967, .5, .306, code, .308)
        for t in (.284, .716):
            p = g.at(a, .94, t)
            tangent = K.tangent(a) * g.r
            g.pin('Retaining axle', p - .238 * tangent, p + .238 * tangent,
                  .022 if large else .029, g.steel, 12)
            for sign in (-1, 1):
                g.pin('Axle lock', p + sign * .151 * tangent, p + sign * .204 * tangent,
                      .039, g.red if sign < 0 else g.al, 6)
    for a in K.angles(jacks):
        g.jack(a, bore - .021, .78 if large else 1.)
    for a in K.angles(3, .41):
        g.pin('Alignment post', g.at(a, bore + .018, .091), g.at(a, bore + .018, .908),
              .027, g.steel, 12)
        g.pin('Alignment collar', g.at(a, bore + .018, .571), g.at(a, bore + .018, .763),
              .046, g.dark, 12)
    return {'family': 'SEP', 'variant': code, 'state': 'latched', 'separation_z_m': 0,
            'joint_type': 'frangible' if fracture else 'split band',
            'segments': shoes, 'release_cassettes': releases, 'spring_pistons': jacks}


def _service_port(g, a, r, t, rad, slope=0.):
    """A stepped, recessed socket normal to a straight or sloped skin."""
    axis = Vector(K.point(a, 1, -slope)).normalized()
    p = g.at(a, r, t)
    step = g.r * rad
    g.sleeve('Port bezel', p - axis * (.166 * step), axis, rad * .632, rad, .309 * rad, g.steel)
    g.pin('Recessed plug', p - axis * (.19 * step), p + axis * (.061 * step), rad * .682, g.black, 16)
    g.pin('Socket dust cap', p + axis * (.03 * step), p + axis * (.109 * step), rad * .347, g.amber, 8)
    tx = K.tangent(a)
    for az in K.angles(4, pi/4):
        q = p + (tx * cos(az) + axis.cross(tx) * sin(az)) * (.825 * step)
        g.pin('Port lock', q + axis * (.131 * step), q + axis * (.188 * step), rad * .089, g.dark, 6)


def _six_point(g):
    g.flange(False, .743, .992, .209, 30)
    g.turn('Shear deck', [(.334, .207), (.734, .146), (.863, .157), (.869, .314),
           (.656, .419), (.357, .45)], g.dark)
    g.ring('Cable well', .297, .374, .17, .494, g.steel)
    g.ring('Well edge trim', .291, .383, .452, .5, g.black)
    for a in K.angles(6, pi / 6):
        xy = (.735 * sin(a), -.735 * cos(a))
        g.turn('Conical shear pedestal', [(.073, .319), (.194, .319), (.196, .412),
               (.151, .66), (.138, .748), (.088, .761)], g.al, 32, xy)
        g.ring('Stud catcher', .053, .136, .698, .907, g.dark, 28, xy)
        g.ring('Six-point payload land', .062, .165, .871, 1, g.steel, 32, xy)
        g.ring('Isolator inset', .149, .17, .915, .951, g.black, 32, xy)
        g.ring('Captive stud', 0, .065, .381, .981, g.amber, 12, xy)
        for sign in (-1, 1):
            g.beam('Shear gusset', g.at(a + sign * .146, .343, .337),
                   g.at(a + sign * .105, .671, .63), .039, .061, g.steel)
        for az in K.angles(4, pi/4):
            center = g.at(a, .735, .98) + Vector(K.point(az, .116 * g.r, 0))
            g.pin('Node retainer', center, center + Vector((0, 0, .019 * g.h)), .016, g.dark, 6)
        b = a + pi / 6
        g.pin('Spring stem', g.at(b, .732, .317), g.at(b, .732, .804), .021, g.steel, 12)
        g.pin('Spring can', g.at(b, .732, .322), g.at(b, .732, .46), .079, g.dark, 16)
        g.spring(g.at(b, .732, .459), g.at(b, .732, .771), .052, .011, 3, g.bronze)
        g.pin('Spring button', g.at(b, .732, .755), g.at(b, .732, .812), .071, g.steel, 16)
    g.mark(0, .866, .265, .273, 'SP25')
    return {'family': 'PAY', 'variant': 'SP25', 'payload_nodes': 6, 'pusher_count': 6,
            'features': ['stepped carrier deck', 'shear cones', 'stud catchers', 'central conduit']}


def _taper(g, pid, payload):
    large = pid in ('cfp-000035', 'cfp-000036')
    if payload:
        code = 'PAF6' if large else 'PAF5'
        low, high = .992, .625 if large else .5
        bays = 20 if large else 16
    else:
        code = 'BT6' if large else 'BT5'
        low, high = .818 if large else .782, .992
        bays = 16 if large else 12
    g.flange(False, low - .118, low, .109, bays * 2)
    g.flange(True, high - .118, high, .109, bays * 2)
    slope = (high - low) / .811
    def r(t):
        return low - .061 + slope * (t - .095)
    def shell(t0, t1, extra, gauge):
        return [(r(t0) + extra - gauge, t0), (r(t0) + extra, t0),
                (r(t1) + extra, t1), (r(t1) + extra - gauge, t1)]
    pitch = 2 * pi / bays
    # The two PAFs have continuous composite sleeves. The tail shields leave
    # true open bays beside their lower lip; no hidden tube closes the windows.
    if payload:
        g.turn('Composite cone', shell(.089, .911, -.012, .038), g.black, 80)
        g.ring('Upper retaining band', high - .073, high - .013, .856, .898, g.amber, 64)
    openings = set() if payload else ({2, 6, 10, 14} if large else {2, 10})
    for i, a in enumerate(K.angles(bays)):
        start = .545 if i in openings else .092
        if not payload or i % 4 in (0, 1):
            g.sector('Thermal guard' if not payload else 'Service bay lid', a, pitch - .025,
                     shell(start, .91, .008, .038), g.white if not payload else g.dark, 7)
        if not payload:
            g.sector('Tail heat lining', a, pitch - .019, shell(start, .906, -.025, .019),
                     g.ablator, 7)
        g.sector('Load-path longeron', a + pitch / 2, .035,
                 shell(.087, .915, .025, .093), g.al if payload else g.steel, 2)
        if i in openings:
            g.sector('Window sill', a, pitch, shell(.524, .563, .027, .098), g.bronze, 7)
        for t in ((.228, .781) if i not in openings else (.78,)):
            g.pin('Frame stud', g.at(a + pitch/2, r(t) + .011, t),
                  g.at(a + pitch/2, r(t) + .035, t), .013, g.dark, 8)
        if i % 4 == 1 and not payload:
            for row in range(4):
                t = .392 + row * .066
                g.sector('Hot-air louvre', a, pitch * .65, [(r(t) - .006, t), (r(t) + .042, t),
                         (r(t + .04) + .016, t + .04), (r(t + .04) - .008, t + .04)], g.dark, 5)
    for t in ((.285, .664) if payload else (.587, .78)):
        g.turn('Inside circumferential frame', shell(t, t + .035, -.031, .045), g.steel, 72)
    for a in (pi / 2, 3 * pi / 2):
        _service_port(g, a, r(.701), .701, .081, slope * g.r / g.h)
    if payload:
        for a in K.angles(6 if large else 4):
            g.pin('Payload plunger', g.at(a, high - .128, .693),
                  g.at(a, high - .128, .975), .029, g.steel, 12)
            g.pin('Ejector case', g.at(a, high - .128, .69),
                  g.at(a, high - .128, .846), .047, g.dark, 16)
            g.panel('Ejector saddle', a, high - .08, .79, .089, .17, .081, g.al)
    else:
        for a in K.angles(4, pi/4):
            g.sector('Lip drain', a, .145, [(low - .024, .038), (low + .011, .038),
                     (low + .011, .069), (low - .024, .069)], g.black, 4)
    g.mark(0, r(.41) + .013, .41, .261, code)
    return {'family': 'PAY' if payload else 'STR', 'variant': code, 'longerons': bays,
            'open_bays': len(openings), 'nominal_lower_m': round((1. if payload else low + .003) * 2 * g.r, 5),
            'nominal_upper_m': round((high if payload else 1.) * 2 * g.r, 5),
            'features': ['composite sleeve', 'plungers'] if payload else ['lined tail panels', 'louvres']}


def _interstage(g, large):
    count = 16 if large else 12
    pitch = 2 * pi / count
    code = 'IS6' if large else 'IS5'
    openings = {2, 6, 10, 14} if large else {2, 8}
    for top in (False, True):
        g.flange(top, .821, .992, .092, count * 2)
    g.turn('Annular thrust deck', [(.266, .667), (.31, .647), (.927, .713),
           (.927, .763), (.312, .726), (.27, .74)], g.al)
    g.ring('Inner mounting boss', .241, .327, .619, .787, g.dark)
    g.ring('Centre bolt land', .238, .333, .751, .79, g.steel)
    for t in (.268, .708):
        g.ring('Bulkhead stringer', .858, .942, t, t + .038, g.dark)
    for i, a in enumerate(K.angles(count)):
        b = a + pitch / 2
        g.sector('Full-depth longeron', b, .044, [(.838, .076), (.968, .076),
                 (.968, .921), (.838, .921)], g.dark, 2)
        g.beam('Radial deck rib', g.at(b, .281, .743), g.at(b, .904, .791), .041, .079, g.steel)
        g.pin('Crown stud', g.at(b, .285, .782), g.at(b, .285, .803), .017, g.amber, 6)
        if i in openings:
            for sign in (-1, 1):
                g.pin('Open-bay cross brace', g.at(a - sign * pitch * .48, .907, .09),
                      g.at(a + sign * pitch * .48, .907, .71), .022, g.steel, 10)
            g.sector('Access header', a, pitch - .022, [(.889, .76), (.942, .76),
                     (.942, .919), (.889, .919)], g.amber)
        else:
            hatch = i in (0, count // 2)
            g.sector('Inspection door' if hatch else 'Interstage skin', a, pitch - .029,
                     [(.904, .087), (.947, .087), (.947, .918), (.904, .918)],
                     g.al if hatch else g.white, 7)
            if hatch:
                g.panel('Hatch surround', a, .935, .505, .294, .052, .411, g.dark, bevel=.019)
                g.panel('Access cover', a, .961, .505, .26, .021, .358, g.al)
                g.mark(a, .972, .513, .227, code)
                for side in (-1, 1):
                    for t in (.375, .639):
                        g.panel('Door fastener', a, .973, t, .026, .018, .027,
                                g.steel, dx=side * .098, bevel=.003)
            elif i % 4 == 1:
                _service_port(g, a, .945, .376, .087)
            else:
                g.sector('Index strip', a, pitch - .03, [(.939, .765), (.953, .765),
                         (.953, .877), (.939, .877)], g.dark, 6)
        if i % 2 == 0:
            g.pin('Piston guide', g.at(b, .82, .041), g.at(b, .82, .365), .036, g.steel, 12)
            g.pin('Push sleeve', g.at(b, .82, .144), g.at(b, .82, .29), .056, g.bronze, 14)
    return {'family': 'STR', 'variant': code, 'longerons': count, 'open_bays': len(openings),
            'features': ['thrust deck', 'inspection doors', 'push sleeves', 'cross braces']}


def _strut(g):
    # The catalogue rod is only 100 mm across. Keep a true slender tube and
    # concentrate the detail on the opposing end sockets and wrench lands.
    g.ring('Main tie tube', .318, .44, .132, .867, g.al, 36)
    g.ring('Telescoping outer', .402, .519, .274, .691, g.dark, 36)
    for upper in (False, True):
        def t(v):
            return 1. - v if upper else v
        g.turn('Conical socket', [(.352, t(0)), (.554, t(0)), (.574, t(.02)),
               (.829, t(.02)), (.849, t(0)), (.946, t(0)), (1., t(.005)), (1., t(.024)),
               (.867, t(.033)), (.799, t(.062)), (.513, t(.089)), (.489, t(.164)),
               (.312, t(.164)), (.312, t(.045))], g.steel, n=40)
        for i, (lo, hi, rad, mat) in enumerate(((.023, .032, .955, g.black),
                (.081, .109, .623, g.dark), (.141, .157, .594, g.amber), (.169, .188, .483, g.steel))):
            g.ring('End land %d' % i, .387, rad, *sorted((t(lo), t(hi))), mat, 32)
        g.ring('Thread end', 0, .373, *sorted((t(.011), t(.08))), g.black, 24)
        for a in K.angles(8, pi/8):
            g.pin('Socket stud', g.at(a, .702, t(.014)), g.at(a, .702, t(.041)), .079, g.dark, 6)
            g.pin('End taper rib', g.at(a, .797, t(.047)),
                  g.at(a, .502, t(.11)), .053, g.al, 8)
    for i, t in enumerate((.242, .29, .676, .718)):
        g.ring('Six-flat adjuster', .408, .674, t, t + .033, g.steel if i % 2 else g.bronze, 6)
    for t in (.34, .621, .638):
        g.ring('Torque witness', .51, .531, t, t + .01, g.amber, 36)
    for a in K.angles(6):
        g.sector('Axial relief', a, .276, [(.496, .371), (.543, .371),
                 (.543, .596), (.496, .596)], g.al, 3)
    return {'family': 'STR', 'variant': 'STD', 'features': ['dual sockets', 'six-flat adjusters', 'sliding tie']}


def _equipment(g):
    for top in (False, True):
        g.flange(top, .759, .992, .132, 32)
    g.ring('Rack inner liner', .782, .824, .12, .88, g.dark)
    for t in (.21, .724):
        g.ring('Power distribution trunk', .746, .811, t, t + .039, g.bronze)
    for i, a in enumerate(K.angles(12)):
        g.panel('Frame spine', a + pi / 12, .889, .5, .046, .177, .763, g.steel)
        if i % 3 == 0:
            g.panel('Avionics tray', a, .865, .512, .348, .176, .552, g.al, bevel=.024)
            g.panel('Cartridge gasket', a, .955, .522, .316, .021, .404, g.black)
            g.mark(a, .964, .541, .273, 'EQ25', .228)
            for sign in (-1, 1):
                g.panel('Rack latch', a, .945, .274, .055, .059, .121, g.amber,
                        dx=sign * .119, bevel=.009)
                g.panel('Logic telltale', a, .964, .736, .068, .019, .046,
                        g.red if sign < 0 else g.amber, dx=sign * .084)
        elif i % 3 == 1:
            g.panel('Thermal shoe', a, .851, .497, .369, .094, .601, g.dark)
            for j in range(7):
                g.panel('Dissipator fin', a, .914, .497, .019, .109, .528,
                        g.steel, dx=(j - 3) * .049, bevel=.002)
        else:
            g.panel('Connector backplane', a, .852, .502, .341, .103, .568, g.al)
            for t in (.356, .655):
                _service_port(g, a, .903, t, .071)
            g.sweep('Plug jumper', K.catmull([g.at(a, .91, .356), g.at(a + .127, .946, .404),
                    g.at(a + .127, .946, .621), g.at(a, .91, .655)], samples=4), .012, g.bronze)
    return {'family': 'AVN', 'variant': 'EQ25', 'tray_count': 4,
            'features': ['connector pairs', 'dissipator fins', 'dual power trunk', 'rack latches']}


def _shield(g, pid):
    code, sectors = _SHIELDS[pid]
    courses = 2 if sectors == 8 else 3 if sectors < 14 else 4
    g.flange(True, .67, .886, .145, sectors * 2)
    # The convex, tiled hot face looks down (-Z). Behind each staggered joint
    # is an unbroken darker substrate; the back plate is deliberately recessed.
    def curve(r):
        return .472 * r ** 2.18
    underlay = [(r, curve(r) + .023) for r in (0, .13, .25, .37, .48, .58, .68, .78, .864, .938)]
    g.turn('Continuous black backing', underlay + [(.972, .505), (.974, .624),
           (.914, .698), (.684, .733), (.317, .648), (0, .629)], g.black, 80)
    g.turn('Central wear button', [(0, 0), (.078, 0), (.129, curve(.129)),
           (.137, .035), (.124, .08), (0, .078)], g.ablator, 48)
    tiles = 0
    for row in range(courses):
        outer = .138 + (row + 1) * .797 / courses - .003
        inner = .138 + row * .797 / courses + .003
        mid = (outer + inner) / 2
        shape = [(r, curve(r)) for r in (inner, mid, outer)]
        shape += [(r, curve(r) + .052) for r in (outer, mid, inner)]
        count = sectors + 4 * row
        for a in K.angles(count, pi / count if row % 2 else 0):
            g.sector('Ablator tile row %d' % (row + 1), a, (2 * pi / count) - .011,
                     shape, g.ablator, max(4, 80 // count))
        tiles += count
    g.turn('Sacrificial rolled shoulder', [(.922, .411), (.945, .419), (.975, .486),
           (.996, .574), (.996, .631), (.968, .684), (.924, .699), (.896, .626)], g.ablator, 80)
    g.turn('Cold face shear pan', [(0, .578), (.674, .674), (.927, .634), (.944, .723),
           (.942, .816), (.881, .897), (.703, .89), (.641, .812),
           (.289, .713), (0, .692)], g.al, 80)
    g.ring('Ceramic isolator rim', .899, .958, .692, .733, g.white, 80)
    g.ring('Rolled shoulder trim', .925, .951, .802, .83, g.dark, 80)
    g.ring('Backplate socket', .191, .281, .653, .841, g.dark)
    g.ring('Cold centre lid', 0, .218, .731, .791, g.bronze, 48)
    for i, a in enumerate(K.angles(sectors, pi / sectors)):
        g.sector('Radial shear web', a, .059, [(.249, .688), (.672, .762), (.723, .86),
                 (.618, .892), (.257, .817)], g.steel, 2)
        g.pin('Cold face captive bolt', g.at(a, .523, .817), g.at(a, .523, .907), .023, g.dark, 6)
        g.pin('Shoulder closure', g.at(a, .921, .768), g.at(a, .963, .768), .02, g.dark, 8)
        if i % 2 == 0:
            g.panel('Lift tab', a, .932, .84, .097, .041, .089, g.amber)
        if i % 4 == 0:
            g.pin('Sensor boss', g.at(a + .16, .37, .716),
                  g.at(a + .16, .37, .841), .049, g.dark, 16)
            g.pin('Sensor cap', g.at(a + .16, .37, .83),
                  g.at(a + .16, .37, .853), .033, g.bronze, 8)
    g.mark(0, .945, .772, .246, code, .09)
    return {'family': 'THR', 'variant': code, 'hot_face': '-Z', 'tile_count': tiles,
            'tile_courses': courses, 'features': ['blunt ablator', 'wear button', 'reinforced cold pan']}


def _gore(g, name, a, span, stations, inner, outer, mat, cols, puff=0.):
    """Closed, convex fabric patch or tape with quad returns at each edge."""
    verts, faces = [], []
    row = 2 * (cols + 1)
    for i, (t, radius) in enumerate(stations):
        for j in range(cols + 1):
            angle = a + span * (j / cols - .5)
            bulge = puff * sin(pi * j / cols) * sin(pi * i / (len(stations) - 1))
            k = len(verts)
            verts.extend((g.at(angle, radius + inner, t), g.at(angle, radius + outer + bulge, t)))
            if i and j:
                faces.append((k - row - 2, k - 2, k, k - row))
                faces.append((k - row - 1, k - row + 1, k + 1, k - 1))
            if i and j in (0, cols):
                faces.append((k - row, k - row + 1, k + 1, k))
            if j and i in (0, len(stations) - 1):
                faces.append((k - 2, k, k + 1, k - 1))
    return K.mesh_obj(name, verts, faces, mat, smooth=True, sharp=.72)


def _pack(g, pid):
    code, tapes, doors, shoulder, crown = _PACKS[pid]
    drogue = pid == 'parachute_drogue'
    g.flange(False, .64, .992, .123, max(12, 2 * tapes))
    g.turn('Stowed canopy cradle', [(0, .041), (.684, .041), (.952, .104), (.952, .201),
           (.923, .235), (.756, .249), (0, .19)], g.al)
    g.ring('Cradle webbing groove', .904, .961, .184, .211, g.dark)
    g.ring('Cradle bottom seal', .913, .964, .108, .126, g.black)
    g.mark(0, .952, .154, .258, code, .075)
    end = .918
    stations = [(.215, .851), (.249, .884), (.305, .891), (shoulder - .028, .887),
                (shoulder, .875), (shoulder + .24 * (end - shoulder), .85 * .88 + .15 * crown),
                (shoulder + .565 * (end - shoulder), .51 * .875 + .49 * crown),
                (shoulder + .84 * (end - shoulder), .189 * .875 + .811 * crown), (end, crown)]
    g.turn('Dark textile liner', [(0, .183)] + [(r - .014, t) for t, r in stations] + [(0, end)],
           g.black, n=72)
    pitch = 2 * pi / tapes
    belt = min(.11, pitch * .167)
    for i, a in enumerate(K.angles(tapes)):
        alternate = doors > 2 and i % 3 == 1
        color = g.amber if drogue else (g.al if alternate else g.white)
        _gore(g, 'Folded pack bay', a, pitch - .019, stations, -.045, .007, color,
              max(5, 72 // tapes), .024 if doors < 3 else .039)
        b = a + pitch * .5
        _gore(g, 'Captive harness', b, belt, stations, -.012, .031, g.dark, 3)
        _gore(g, 'Harness centre tape', b, belt * .342, stations, .025, .039,
              g.red if drogue else g.amber, 2)
        g.panel('Stow buckle', b, .923, .304, .139, .059, .114, g.steel)
        g.panel('Buckle recess', b, .953, .304, .099, .016, .087, g.black)
        g.panel('Buckle tongue', b, .962, .305, .124, .014, .024, g.amber, bevel=.002)
        if doors >= 3 and i % 3 == 0:
            g.panel('Reserve pull tab', b, .929, .494, .091, .053, .133, g.red)
            g.panel('Tab guide', b, .953, .512, .11, .015, .038, g.steel)
    # Curved containment belt follows the packed fairlead rather than floating
    # at a constant radius across the tapered pilot bag.
    for t in ((.421, .589) if doors >= 4 else (.411,)):
        def at_radius(u):
            for (lo, ra), (hi, rb) in zip(stations, stations[1:]):
                if u <= hi:
                    return ra + (rb - ra) * (u - lo) / (hi - lo)
            return crown
        lo, hi = t - .018, t + .018
        x, y = at_radius(lo), at_radius(hi)
        g.turn('Containment belt', [(x - .012, lo), (x + .049, lo),
               (y + .049, hi), (y - .012, hi)], g.dark, 72)
        g.turn('Belt stitching', [(x + .045, lo), (x + .054, lo),
               (x + .054, lo + .009), (x + .045, lo + .009)], g.steel, 72)
    g.ring('Crown capture', 0, crown + .054, .899, .954, g.dark, 64)
    g.ring('Crown seat', .231 * crown, crown + .013, .946, .967, g.al, 64)
    g.ring('Pilot line well', 0, crown * .261, .942, .974, g.black, 32)
    for a in K.angles(tapes, pitch / 2):
        g.pin('Crown stud', g.at(a, crown * .906, .953), g.at(a, crown * .906, .978),
              .019 if doors < 3 else .022, g.steel, 8)
    for a in K.angles(doors, pi / doors):
        offset = 0 if doors == 1 else crown * .515
        xy = (offset * sin(a), -offset * cos(a))
        rad = crown * (.594 if doors == 1 else .312 if doors <= 4 else .222)
        g.ring('Packed canopy lid', 0, rad, .95, .991, g.steel, 32, xy)
        g.ring('Ripcord escutcheon', .523 * rad, .883 * rad, .988, 1, g.red, 28, xy)
        g.ring('Ripcord boss', 0, .433 * rad, .987, .997, g.dark, 12, xy)
        if doors > 1:
            q = g.at(a, offset, .984)
            g.pin('Release latch', q - K.tangent(a) * (.333 * rad * g.r),
                  q + K.tangent(a) * (.333 * rad * g.r), .014, g.amber, 8)
    return {'family': 'REC', 'variant': code, 'state': 'packed', 'restraint_tapes': tapes,
            'crown_lids': doors, 'features': ['textile bays', 'retention buckles', 'pilot line well']}


def _hinge(g, x, t, half_width, radius):
    """Pinned cross-axis with two shoulders and wrench access from either side."""
    g.pin('Transverse pivot', g.p(x, -half_width, t), g.p(x, half_width, t),
          radius, g.steel, 28, .008)
    for sign in (-1, 1):
        def point(dy):
            return g.p(x, sign * (half_width + dy), t)
        g.pin('Retaining washer', point(-.035), point(.024), radius * 1.193, g.dark, 24, .007)
        g.pin('Hex axle nut', point(.017), point(.077), radius * .832, g.amber, 6)
        g.pin('Pin end', point(.071), point(.09), radius * .46, g.steel, 14)


def _damper(g, top, foot, radius, stages, coil=False):
    """Visible nested sleeves, service seals and a lower sliding rod."""
    def barrel(name, p, q, r, mat, n=20):
        g.pin(name, top.lerp(foot, p), top.lerp(foot, q), r * radius, mat, n, .008)
    barrel('Exposed piston', .017, .992, .489, g.steel, 24)
    stop = .49 if stages > 1 else .611
    barrel('Oil strut', .027, stop, .984, g.white, 28)
    barrel('Upper eye', .01, .091, 1.089, g.dark)
    barrel('Thrust key', .114, .131, 1.02, g.amber)
    barrel('Gland', stop - .064, stop + .017, 1.112, g.dark)
    barrel('Outer wiper', stop + .011, stop + .037, 1.009, g.amber)
    if stages > 1:
        barrel('Middle sleeve', stop + .016, .742, .747, g.al, 24)
        barrel('Inner gland', .712, .761, .838, g.dark)
        barrel('Inner wiper', .758, .776, .781, g.amber)
    if coil:
        barrel('Spring shoulder', .201, .23, 1.398, g.steel)
        barrel('Spring retainer', stop - .081, stop - .051, 1.398, g.steel)
        g.spring(top.lerp(foot, .225), top.lerp(foot, stop - .075),
                 1.215 * radius, .113 * radius, 6, g.dark)
    barrel('Rod dust seal', .865, .881, .647, g.black)
    barrel('Lower eye', .878, .981, .767, g.dark)
    barrel('Rod key', .937, .953, .811, g.amber)


def _leg(g, grade):
    code = 'LT' + str(grade)
    # The backplate is tangent to -X. Author the planted state only: runtime
    # owns all stroke displacement, so the sole, not a fastener, reaches Zmin.
    g.block('Vehicle mounting shoe', -.907, 0, .849, .186, 1.819, .302, g.al, .037)
    g.block('Backplate insert', -.823, 0, .81, .076, 1.491, .216, g.dark)
    g.mark(pi/2, -.813, .963, 1.052, code, .06)
    for s in (-1, 1):
        g.cheek('Double shear shoulder', [(-.904, .716), (-.454, .747), (-.166, .805),
                (-.166, .861), (-.437, .918), (-.908, .937)], s * .61, .158, g.dark)
        for t in (.741, .893, .96):
            g.pin('Mount washer', g.p(-.848, s * .795, t),
                  g.p(-.774, s * .795, t), .091, g.steel, 16)
            g.pin('Mount hex', g.p(-.787, s * .795, t),
                  g.p(-.698, s * .795, t), .073, g.dark, 6)
    _hinge(g, -.373, .835, .725, .168)
    unit = g.r / g.h
    ankle, toe = .718 * unit, .25 if grade == 3 else .295
    if grade == 3:
        # A wide, clipped rectangular burden shoe and two independent rams.
        sole = K.rounded_rect_prism('Crawler sole', 1.5 * g.r, 2 * g.dy, .152 * g.r,
                                    .18 * g.r, g.black, corner_seg=4, bevel=.012 * g.r, bevel_seg=1)
        sole.location = g.p(toe, 0, .076 * unit)
        g.block('Reinforced deck', toe, 0, .209 * unit, 1.428, 1.877, .171 * unit, g.al, .05)
        for y in (-.803, 0, .803):
            g.block('Deck girder', toe, y, .311 * unit, 1.179, .098, .134 * unit, g.dark)
    else:
        # The lighter variants spread the foot laterally around a rocking hub.
        for name, mat, profile in (
                ('Elliptical sole', g.black, [(0, 0), (.674, 0), (.705, .052),
                 (.705, .122), (.644, .186), (0, .186)]),
                ('Spun deck', g.al, [(0, .152), (.666, .152), (.672, .228),
                 (.499, .286), (.228, .398), (0, .398)])):
            obj = g.turn(name, [(r, t * unit) for r, t in profile], mat, 48, (toe, 0))
            obj.scale.y = 1 / .705
    for a in K.angles(8 if grade < 3 else 12, pi / 8):
        p = g.p(toe + .523 * sin(a), -.732 * cos(a), .208 * unit)
        g.pin('Sole retainer', p, p + Vector((0, 0, .119 * g.r)), .047, g.steel, 6)
    for s in (-1, 1):
        g.cheek('Shoe rocker ear', [(toe + dx, t * unit) for dx, t in
                ((-.422, .208), (.415, .208), (.196, .758), (.116, .882),
                 (-.132, .882), (-.226, .704))], s * .549, .154, g.dark)
    _hinge(g, toe, ankle, .689, .146)
    offsets = (-.289, .289) if grade == 3 else (0.,)
    for y in offsets:
        _damper(g, g.p(-.373, y, .835), g.p(toe, y, ankle),
                (.199, .236, .161)[grade - 1], 1 if grade == 1 else 2, grade > 1)
    knee = g.p(-.373, 0, .835).lerp(g.p(toe, 0, ankle), .467)
    kx, kt = knee.x / g.r, .5 + knee.z / g.h
    _hinge(g, kx, kt, .541, .119)
    for s in (-1, 1):
        a, b = g.p(-.826, s * .604, .722), g.p(kx, s * .481, kt)
        g.pin('Upper scissor link', a, b, .062, g.dark, 12)
        g.pin('Scissor link boss', a.lerp(b, .092), a.lerp(b, .18), .088, g.amber, 12)
        if grade > 1:
            g.pin('Lower scissor link', b, g.p(toe, s * .493, ankle), .043, g.steel, 12)
        for t in (.596, .656):
            f = (.722 - t) / (.722 - kt)
            point = a.lerp(b, f)
            g.pin('Reservoir tie', point, g.p(-.382, s * .623, t), .043, g.steel)
        g.pin('Gas accumulator', g.p(-.389, s * .616, .554),
              g.p(-.389, s * .616, .696), .105, g.dark, 18, .026)
        for t in (.584, .662):
            g.pin('Bottle strap', g.p(-.389, s * .616, t),
                  g.p(-.389, s * .616, t + .014), .116, g.steel, 16)
        g.sweep('Flexible return', K.catmull([g.p(-.389, s * .616, .574),
                g.p(-.242, s * .676, .526), g.p(.024, s * .626, kt + .011),
                g.p(kx, s * .441, kt)], 5), .029, g.bronze)
    return {'family': 'REC', 'variant': code, 'state': 'deployed', 'mount_face': '-X',
            'sole_z_m': -g.h / 2, 'rams': len(offsets), 'sleeves': 1 if grade == 1 else 2,
            'features': ['rocking shoe', 'scissor links', 'oil dampers', 'accumulators']}


def _radial(g):
    # Vehicle and released side remain two visually separate structures, with
    # two sprung throw pads and a central latch bridging the service gap.
    g.block('Vehicle saddle', -.908, 0, .5, .184, 2., 1., g.al, .052)
    g.block('Saddle insulator', -.812, 0, .5, .079, 1.619, .883, g.black)
    g.block('Release rail', .743, 0, .5, .286, 1.526, .878, g.dark, .041)
    g.block('Index track', .894, 0, .5, .052, .438, .783, g.amber)
    for s in (-1, 1):
        g.block('Saddle side channel', -.742, .783 * s, .5, .157, .133, .962, g.dark)
        g.block('Mating key', .864, s * .654, .5, .151, .123, .825, g.steel)
        for t in (.084, .317, .682, .916):
            g.pin('Saddle bolt', g.p(-.694, .78 * s, t), g.p(-.582, .78 * s, t), .061, g.steel, 6)
        g.cheek('Shear link', [(-.782, .327), (-.544, .319), (.684, .459),
                (.684, .531), (.52, .542), (-.778, .406)], .649 * s, .126, g.al)
        g.pin('Upper diagonals', g.p(-.735, s * .655, .699),
              g.p(.598, s * .649, .503), .062, g.steel, 12)
    for t in (.211, .789):
        g.block('External separation pad', .936, 0, t, .128, 1.684, .199, g.al, .038)
        for s in (-1, 1):
            g.block('Load key', .976, s * .686, t, .048, .095, .187, g.dark)
            p0, p1 = g.p(-.827, s * .347, t), g.p(.718, s * .347, t)
            g.pin('Throw rod', p0, p1, .081, g.steel, 16)
            g.pin('Stem casing', p0, p0.lerp(p1, .234), .223, g.dark, 24, .017)
            g.pin('Stop ring', p0.lerp(p1, .19), p0.lerp(p1, .284), .225, g.amber, 20, .011)
            g.pin('Capture cup', p0.lerp(p1, .75), p1, .191, g.steel, 24, .019)
            g.spring(p0.lerp(p1, .259), p0.lerp(p1, .774), .15, .032, 5, g.bronze)
    _hinge(g, .607, .495, .748, .121)
    _hinge(g, -.643, .364, .748, .114)
    g.block('Lock cassette', -.426, 0, .538, .849, 1.05, .214, g.dark, .051)
    g.block('Release witness', .013, 0, .529, .127, .836, .103, g.red)
    g.pin('Central latch', g.p(.011, 0, .512), g.p(.703, 0, .512), .135, g.steel, 20, .021)
    g.mark(pi/2, .929, .503, 1.13, 'RD1')
    for s in (-1, 1):
        g.sweep('Captive pull cable', K.catmull([g.p(-.648, s * .406, .581),
                g.p(-.513, s * .827, .574), g.p(.134, s * .855, .552),
                g.p(.604, s * .781, .51)], 6), .031, g.bronze)
    return {'family': 'SEP', 'variant': 'STD', 'mount_face': '-X', 'state': 'latched',
            'features': ['two thrust pads', 'central latch', 'four spring cassettes', 'shear links']}


def _clamp(g):
    # One asymmetric pad-side clamp: hooked nose at -X, open hydraulic frame
    # behind it. Full-height in the locked pose, with the sole at the pad.
    g.block('Pad sole plate', .071, 0, .0435, 1.858, 2., .087, g.al, .039)
    g.block('Anchor foundation', -.083, 0, .117, 1.483, 1.67, .092, g.dark, .033)
    for x in (-.686, .16, .833):
        for s in (-1, 1):
            g.pin('Foundation washer', g.p(x, s * .831, .084), g.p(x, s * .831, .102),
                  .087, g.steel, 18)
            g.pin('Anchor nut', g.p(x, s * .831, .097), g.p(x, s * .831, .133), .066, g.dark, 6)
    for s in (-1, 1):
        y = s * .615
        g.cheek('Stationary cheek', [(-.777, .128), (.557, .128), (.366, .282),
                (-.186, .69), (-.212, .82), (-.524, .815), (-.673, .618)], y, .144, g.dark)
        g.cheek('Rising jaw', [(-1., .776), (-.813, .776), (-.746, .857),
                (-.422, .856), (-.226, .701), (.229, .662), (.335, .722),
                (.033, .829), (-.197, .955), (-.913, .982), (-1., .934)],
                s * .369, .187, g.amber)
        g.cheek('Boxed reinforcement', [(-.642, .186), (.311, .186), (-.281, .651),
                (-.466, .654)], s * .706, .061, g.al)
        for i in range(4):
            t = .216 + .077 * i
            g.cheek('Contrasting clearance marker', [(-.598 + .055 * i, t),
                    (-.126 + .001 * i, t + .046), (-.181, t + .083),
                    (-.568 + .052 * i, t + .042)], s * .745, .035,
                    g.amber if i % 2 == 0 else g.black)
        p0, p1 = g.p(.729, s * .362, .13), g.p(.222, s * .362, .724)
        _damper(g, p0, p1, .119, 1)
        g.sweep('Ram supply', K.catmull([g.p(.629, s * .37, .174),
                g.p(.798, s * .594, .18), g.p(.739, s * .611, .384),
                g.p(.461, s * .448, .464)], 5), .023, g.bronze, 10)
    g.block('Vehicle stop', -.758, 0, .687, .484, 1.39, .096, g.steel, .021)
    g.block('Grip liner', -.927, 0, .753, .146, 1.26, .061, g.black, .011)
    g.block('Tie over grip', -.46, 0, .965, .914, 1.175, .07, g.amber, .032)
    g.block('Upper strike', -.92, 0, .888, .16, 1.14, .118, g.steel)
    _hinge(g, -.352, .783, .768, .123)
    _hinge(g, .222, .717, .537, .091)
    _hinge(g, .72, .135, .587, .088)
    for s in (-1, 1):
        g.block('Cylinder yoke', .727, .496 * s, .124, .263, .117, .098, g.al)
    g.block('Limit switch housing', -.118, 0, .431, .425, 1.061, .194, g.dark, .042)
    g.block('Switch lid', .085, 0, .431, .091, 1.105, .169, g.al)
    g.mark(pi / 2, .128, .436, .624, 'LC25')
    for s in (-1, 1):
        g.pin('Position indicator', g.p(.11, s * .423, .433),
              g.p(.188, s * .423, .433), .058, g.red if s > 0 else g.amber, 16, .008)
    return {'family': 'GND', 'variant': 'LC25', 'mount_face': '-X', 'state': 'latched',
            'features': ['anchored sole', 'twin cheek jaws', 'hydraulic rams', 'limit switches']}


def _umbilical(g):
    g.block('Vehicle plate', -.864, 0, .5, .272, 2., 1., g.al, .065)
    g.block('Perimeter gasket', -.702, 0, .5, .129, 1.878, .939, g.black, .049)
    g.block('Connector tray', -.574, 0, .5, .254, 1.764, .871, g.dark, .078)
    g.block('Identification rail', -.409, 0, .498, .156, 1.63, .116, g.steel)
    g.mark(pi / 2, -.324, .499, 1.22, 'UM25', .1)
    axis = Vector((1, 0, 0))
    for sign in (-1, 1):
        y = sign * .435
        for number, (t, rad, contacts) in enumerate(((.724, .553, 0), (.276, .434, 5 if sign > 0 else 7))):
            color = g.red if sign < 0 else g.amber
            def p(x):
                return g.p(x, y, t)
            g.pin('Mounting boss', p(-.491), p(-.141), rad * 1.153, g.al, 32, .021)
            g.sleeve('Service barrel', p(-.207), axis, rad * .687, rad * .887, 1.114, g.steel, 32)
            g.sleeve('Keyed locking collar', p(.253), axis, rad * .842, rad, .262, g.dark, 24)
            g.sleeve('Interface ring', p(.813), axis, rad * .661, rad * 1.019, .187, g.al, 36)
            g.sleeve('Terminal colour key', p(.712), axis, rad * .879, rad * .993, .109, color, 32)
            g.pin('Socket insulator', p(-.165), p(.486 if contacts else .219), rad * .714, g.black, 28)
            for a in K.angles(8, pi / 8):
                offset = Vector((0, cos(a), sin(a))) * (rad * g.r)
                g.pin('Port stud', p(-.169) + offset, p(-.03) + offset, .041, g.dark, 6)
                g.pin('Collar grip', p(.251) + offset, p(.514) + offset, .036, g.steel, 8)
            if contacts:
                for a in K.angles(contacts):
                    offset = Vector((0, cos(a), sin(a))) * (.413 * rad * g.r)
                    g.pin('Electrical terminal', p(.453) + offset,
                          p(.879) + offset, rad * .092, g.bronze, 12, .011)
                    g.pin('Pin root', p(.47) + offset, p(.599) + offset,
                          rad * .136, color, 12)
            else:
                g.sleeve('Recessed poppet seat', p(.192), axis, rad * .471, rad * .65, .444, g.dark, 28)
                g.pin('Fill-port poppet', p(.21), p(.563), rad * .355, g.bronze, 24, .027)
                g.pin('Poppet core', p(.532), p(.601), rad * .168, g.steel, 8)
        g.block('Edge clamp rail', -.431, sign * .914, .501, .491, .114, .864, g.al, .041)
        for t in (.136, .499, .864):
            g.pin('Rail fastener', g.p(-.238, sign * .914, t), g.p(-.102, sign * .914, t),
                  .071, g.steel, 6)
        g.sweep('Bonding loop', K.catmull([g.p(-.228, sign * .916, .171),
                g.p(.231, sign * .913, .196), g.p(.292, sign * .814, .34),
                g.p(-.023, sign * .59, .39), g.p(-.234, sign * .476, .356)], 5),
                .036, g.bronze, 10)
    return {'family': 'GND', 'variant': 'UM25', 'mount_face': '-X',
            'features': ['sealed backplane', 'two fill sockets', 'five and seven pin plugs', 'bonding loops']}


def build(pid, size):
    """Create the editable part in K.group and return JSON-safe descriptions."""
    g = _Hardware(size)
    if pid in _FRANGIBLE or pid in _CLAMP:
        return _separator(g, pid)
    if pid == 'cfp-000003':
        return _six_point(g)
    if pid in ('cfp-000022', 'cfp-000036'):
        return _taper(g, pid, True)
    if pid in ('cfp-000021', 'cfp-000035'):
        return _taper(g, pid, False)
    if pid in ('cfp-000020', 'cfp-000034'):
        return _interstage(g, pid == 'cfp-000034')
    if pid == 'strut':
        return _strut(g)
    if pid == 'cfp-000010':
        return _equipment(g)
    if pid in _SHIELDS:
        return _shield(g, pid)
    if pid in _PACKS:
        return _pack(g, pid)
    if pid in _LEGS:
        return _leg(g, _LEGS[pid])
    if pid == 'radial_decoupler':
        return _radial(g)
    if pid == 'cfp-000008':
        return _clamp(g)
    if pid == 'cfp-000009':
        return _umbilical(g)
    raise ValueError('Unknown recovery hardware: ' + pid)
