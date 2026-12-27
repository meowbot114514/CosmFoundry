"""Original MB propulsion art for the Part Studio fleet builder, Blender 5.2.

The caller owns the scene, materials, edit collection and export. The sketches
below use radius fractions in X/Y and stations from exhaust (0) to mount (1).
These are visual archetypes for the game, not engineering or performance data.
"""
from math import cos, pi, sin

from mathutils import Vector

import cf25r_kit as K


# Art envelopes only: these parts have no active gameplay dimensions yet.
RESERVED_SIZE = {
    'cfp-000013': (5.0, 5.0, 5.6),    # SL5
    'cfp-000014': (5.0, 5.0, 6.5),    # VAC5
    'cfp-000027': (6.0, 6.0, 6.4),    # SL6
    'cfp-000028': (6.0, 6.0, 7.6),    # VAC6
    'cfp-000039': (2.5, 2.5, 2.9),    # Kiln
    'cfp-000040': (3.75, 3.75, 4.7),  # Aurora
    'cfp-000041': (3.75, 3.75, 11.6), # Monolith
}


def _radius(stations, t):
    """Interpolate on the actual revolved surface, including between facets."""
    for (a, ra), (b, rb) in zip(stations, stations[1:]):
        if t <= b:
            return ra + (rb - ra) * (t - a) / (b - a)
    return stations[-1][1]


class _Art:
    def __init__(self, size):
        w, d, self.h = size
        if min(size) <= 0 or abs(w - d) > 1.e-5:
            raise ValueError('Propulsion models need a positive circular envelope')
        self.r = w / 2
        (self.al, self.blue, self.steel, self.amber, self.copper, self.alloy,
         self.carbon, self.insulation) = [K.materials['MB.' + key] for key in (
             'AlLithium2195', 'AlAnodized7075', 'Steel17-7', 'AmberAnodized',
             'CopperAlloy', 'Inconel718', 'CarbonCarbon', 'CryoInsulation')]

    def z(self, t):
        return (t - .5) * self.h

    def p(self, x, y, t):
        return Vector((x * self.r, y * self.r, self.z(t)))

    def polar(self, a, r, t, xy=(0, 0)):
        return self.p(xy[0] + r * sin(a), xy[1] - r * cos(a), t)

    def turn(self, name, profile, mat, xy=(0, 0), n=48):
        return K.lathe(name, [(r * self.r, self.z(t)) for r, t in profile], mat,
                       n=n, loc=(xy[0] * self.r, xy[1] * self.r, 0))

    def ring(self, name, inside, outside, low, high, mat, xy=(0, 0), n=48, bevel=0):
        if bevel:
            profile = K.ring_profile(inside * self.r, outside * self.r, self.z(low),
                                     self.z(high), bevel * self.r)
            return K.lathe(name, profile, mat, n=n, loc=(xy[0] * self.r, xy[1] * self.r, 0))
        return self.turn(name, [(inside, low), (outside, low), (outside, high),
                                (inside, high)], mat, xy, n)

    def block(self, name, point, width, depth, height, mat, a=0., bevel=.009):
        obj = K.box_centered(name, width * self.r, depth * self.r, height * self.r,
                             mat, bevel=bevel * self.r, segments=1)
        obj.location = point
        obj.rotation_euler.z = a
        return obj

    def pin(self, name, start, end, radius, mat, n=10, machined=False):
        if machined:
            return K.rod(name, start, end, radius * self.r, mat, n=n, chamfer=.007 * self.r)
        axis = end - start
        r = radius * self.r
        return K.lathe(name, [(0, 0), (r, 0), (r, axis.length), (0, axis.length)],
                       mat, n=n, loc=start, rot=axis.to_track_quat('Z', 'Y').to_euler(),
                       smooth=n >= 10, sharp=.8)

    def tube(self, name, points, radius, mat, cuffs=(), n=10):
        # Parallel-transport a circular section around the bend. Shared cap
        # vertices keep every hose a closed editable mesh after GLB splitting.
        path = K.catmull(points, samples=4)
        verts, faces, axes = [], [], []
        for i, p in enumerate(path):
            tangent = (path[min(i + 1, len(path) - 1)] - path[max(0, i - 1)]).normalized()
            if i == 0:
                x = tangent.orthogonal().normalized()
            else:
                x = axes[-1].rotation_difference(tangent) @ x
            axes.append(tangent)
            y = tangent.cross(x)
            verts.extend(p + (x * cos(a) + y * sin(a)) * (radius * self.r) for a in K.angles(n))
            if i:
                k = (i - 1) * n
                for j in range(n):
                    b = k + (j + 1) % n
                    faces.append((k + j, b, b + n, k + j + n))
        faces.extend((tuple(reversed(range(n))), tuple(range(len(verts) - n, len(verts)))))
        K.mesh_obj(name, verts, faces, mat, smooth=True, sharp=.9)
        for fraction in cuffs:
            j = round(fraction * (len(path) - 1))
            d = axes[j] * (.21 * radius * self.r)
            self.pin(name + ' ferrule', path[j] - d, path[j] + d,
                     radius * 1.24, self.steel, n=n + 2)

    def shell(self, name, stations, gauge, mat, xy=(0, 0), n=64):
        # Single continuous thick shell, never a capped cone or two coincident
        # surfaces. Split the hot interior into its own material, not geometry.
        profile = [(r, t) for t, r in stations]
        profile += [(r - gauge, t) for t, r in reversed(stations)]
        obj = self.turn(name, profile, mat, xy, n)
        if mat != self.carbon:
            obj.data.materials.append(self.carbon)
            for face in obj.data.polygons:
                if len(stations) <= face.index // n < len(profile) - 1:
                    face.material_index = 1
        return obj

    def band(self, name, stations, t, width, rise, mat, xy=(0, 0), n=48):
        lo, hi = t - width / 2, t + width / 2
        a, b = _radius(stations, lo), _radius(stations, hi)
        self.turn(name, [(a - .006, lo), (a + rise, lo), (b + rise, hi), (b - .006, hi)],
                  mat, xy, n)

    def rails(self, name, stations, count, half_angle, rise, mat, xy=(0, 0), phase=0.):
        # Use short quads along each curved meridian rather than triangulating
        # a long, almost collinear profile cap on either side of the seam.
        for a in K.angles(count, phase):
            verts, faces = [], [(3, 2, 1, 0)]
            for i, (t, r) in enumerate(stations):
                verts.extend(self.polar(a + delta, r + offset, t, xy)
                             for offset, delta in ((-.005, -half_angle), (rise, -half_angle),
                                                   (rise, half_angle), (-.005, half_angle)))
                if i:
                    k = (i - 1) * 4
                    for j in range(4):
                        b = k + (j + 1) % 4
                        faces.append((k + j, b, b + 4, k + 4 + j))
            faces.append(tuple(range(len(verts) - 4, len(verts))))
            K.mesh_obj(name, verts, faces, mat)

    def badge(self, a, r, t, width, code):
        """Raised twin-chevron foundry mark and two-digit seven-segment lot code."""
        origin = self.polar(a, r, t)
        out = Vector(K.point(a, 1, 0))
        side, up = K.tangent(a), Vector((0, 0, 1))
        unit = self.r * width
        self.block('Lot plate', origin, width, width * .08, width * .40, self.blue, a)
        def tile(name, x, y, w, h, mat):
            pos = origin + (side * x + up * y + out * .048) * unit
            self.block(name, pos, w * width, .022 * width, h * width, mat, a, 0)
        for x in (-.385, -.272):
            # Stamped arrowheads remain legible in the small VAB previews.
            poly = [(x, -.13), (x + .09, 0), (x, .13), (x + .064, .13),
                    (x + .154, 0), (x + .064, -.13)]
            v = [origin + (side * sx + up * sy + out * depth) * unit
                 for depth in (.038, .062) for sx, sy in poly]
            f = [tuple(reversed(range(6))), tuple(range(6, 12))]
            f.extend((j, (j + 1) % 6, (j + 1) % 6 + 6, j + 6) for j in range(6))
            K.mesh_obj('MB foundry flash', v, f, self.amber)
        tile('ID separator', -.045, 0, .018, .26, self.steel)
        for cx, digit in zip((.106, .309), str(code)):
            on = ('abcdef', 'bc', 'abdeg', 'abcdg', 'bcfg', 'acdfg', 'acdefg',
                  'abc', 'abcdefg', 'abcdfg')[int(digit)]
            for key, x, y in (('a', 0, 2), ('b', 1, 1), ('c', 1, -1), ('d', 0, -2),
                              ('e', -1, -1), ('f', -1, 1), ('g', 0, 0)):
                if key in on:
                    w, h = (.028, .084) if x else (.117, .028)
                    tile('Lot stamp', cx + x * .064, y * .06, w, h, self.al)

    def mount(self, radius, legs=6, studs=16):
        r = radius
        self.ring('Al-Li upper hardpoint', r * .59, r, .963, 1, self.al, n=64, bevel=.008)
        self.ring('Dark datum track', r * .985, r + .004, .971, .981, self.blue, n=64)
        self.ring('Recessed seat', 0, r * .65, .951, .985, self.blue)
        self.ring('Centre socket', .092, .199, .98, .996, self.steel, n=32)
        for a in K.angles(studs):
            self.pin('Seat lock', self.polar(a, r * .875, .954), self.polar(a, r * .875, .965),
                     .023, self.steel, n=6)
        self.turn('Gimbal ball race', [(0, .856), (.154, .856), (.218, .874),
                  (.256, .91), (.239, .94), (.176, .959), (0, .959)], self.steel, n=40)
        self.ring('Gimbal retainer', .22, .282, .887, .911, self.alloy, n=40, bevel=.008)
        for a in K.angles(legs, pi / legs):
            self.pin('Thrust cone spoke', self.polar(a, r * .8, .972), self.polar(a, .23, .891),
                     .039, self.al, n=10)

    def servo(self, a, start, end, size=1.):
        d = end - start
        self.pin('TVC polished ram', start, end, .033 * size, self.steel, n=12)
        for name, t0, t1, radius, mat in (
                ('TVC actuator', .08, .65, .062, self.blue),
                ('TVC cylinder base', .09, .18, .073, self.al),
                ('TVC service band', .45, .51, .064, self.amber),
                ('TVC gland', .59, .68, .071, self.steel)):
            self.pin(name, start + d * t0, start + d * t1, radius * size, mat, n=12)
        for p in (start, end):
            axis = K.tangent(a) * (self.r * size)
            self.pin('TVC trunnion', p - axis * .083, p + axis * .083, .062 * size,
                     self.al, n=12, machined=True)
            self.pin('TVC axle', p - axis * .099, p + axis * .099, .029 * size, self.alloy, n=8)

    def pump(self, name, center, radius, axis=(0, -1, 0), n=24, studs=6):
        # Two scrolls on one spindle; exposed end cover carries a raised boss.
        direction = Vector(axis).normalized()
        rot = direction.to_track_quat('Z', 'Y')
        rr = radius * self.r
        profile = [(0, -1.04), (.53, -1.04), (.84, -.86), (.91, -.53),
                   (.73, -.27), (.59, -.22), (.59, -.03), (.92, .07), (1, .35),
                   (.98, .63), (.78, .81), (0, .81)]
        K.lathe(name, [(r * rr, z * rr) for r, z in profile], self.al, n=n,
                loc=center, rot=rot.to_euler(), sharp=.84)
        def disk(label, s, t, w, mat):
            self.pin(label, center + direction * (s * rr), center + direction * (t * rr),
                     radius * w, mat, n=n)
        disk('Pump shaft casing', -.29, .015, .777, self.blue)
        disk('Pump cover', .76, .91, .862, self.steel)
        disk('Recessed hub', .88, .94, .565, self.blue)
        disk('Locking cap', .91, 1.09, .309, self.copper)
        for a in K.angles(studs):
            p = center + rot @ Vector(K.point(a, rr * .696, rr * .90))
            self.pin('Cover hex', p, p + direction * (rr * .09), radius * .085, self.alloy, n=6)


def _staged(g, heavy):
    """C2: open truss and a single transverse pump over a forked manifold."""
    # The narrow Mainsail head nests inside the existing 0.90 m tail shroud.
    # Keep the wide bearing bridge below it, not at the mating face.
    g.mount(.944 if heavy else .637, legs=8 if heavy else 6)
    count = 3 if heavy else 2
    pitch, lip = (.542, .442) if heavy else (.505, .483)
    axes = K.angles(count, pi if heavy else pi / 2)
    g.ring('Open thrust bridge', .898, .988, .548, .588, g.al, n=64, bevel=.009)
    g.ring('Bridge insert', .975, .993, .553, .565, g.blue, n=64)
    for a in K.angles(count * 2, pi / (count * 2)):
        g.pin('Cantilever knee', g.polar(a, .94, .57), g.polar(a, .262, .9), .04, g.steel)
        g.pin('Bridge tie', g.polar(a, .942, .569), g.polar(a + .45, .38, .565), .036, g.blue)
        g.block('Welded outrigger', g.polar(a, .928, .586), .128, .115, .071, g.steel, a)
    g.ring('Shared hot-gas plenum', 0, .398, .544, .613, g.alloy, n=36, bevel=.018)
    g.ring('Plenum lock', .364, .415, .584, .6, g.copper, n=36)
    g.pump('Common turbine and twin scrolls', g.p(0, -.224, .777), .233, n=28, studs=8)
    g.turn('Preburner / insulated riser', [(0, .59), (.15, .59), (.194, .636), (.194, .785),
            (.155, .844), (.118, .869), (0, .869)], g.alloy, (0, .177), 32)
    for t in (.645, .772, .796):
        g.ring('Preburner jacket band', .164, .213, t, t + .013, g.steel, (0, .177), 32)
    g.pin('Pump to burner transition', g.p(0, -.06, .767), g.p(0, .126, .767), .148, g.copper, 20)
    for s in (-1, 1):
        g.tube('Main inlet', [g.p(s * .32, -.075, .974), g.p(s * .357, -.149, .9),
               g.p(s * .341, -.236, .8), g.p(s * .14, -.232, .78)],
               .078 if s > 0 else .065, g.steel, (.16, .73), 12)
        g.block('Main shutoff' if s > 0 else 'Preburner valve', g.p(s * .354, -.216, .837),
                .21, .201, .199, g.blue)
        g.pin('Valve stem', g.p(s * .354, -.312, .837), g.p(s * .354, -.37, .837), .062, g.amber, 8)
    g.pin('Heat exchanger', g.p(-.412, -.412, .652), g.p(.412, -.412, .652), .083, g.copper, 16)
    for i in range(9):
        x = (i - 4) * .091
        g.pin('Heat exchanger fin', g.p(x - .012, -.412, .652), g.p(x + .012, -.412, .652),
              .096, g.steel, 12)
    g.tube('Bleed return', [g.p(-.403, -.412, .652), g.p(-.482, -.38, .69),
           g.p(-.405, -.184, .751), g.p(-.354, -.22, .84)], .027, g.copper, (.25, .74))
    for index, a in enumerate(axes):
        xy = sin(a) * pitch, -cos(a) * pitch
        bell = [(t, r * lip) for t, r in ((.006, .973), (.04, .959), (.104, .896),
                (.18, .776), (.25, .632), (.305, .473), (.348, .349), (.372, .319),
                (.392, .337), (.426, .45))]
        g.shell('Chamber %d / spun bell' % (index + 1), bell, .018, g.alloy, xy, n=40)
        g.ring('Rolled nozzle lip', lip * .927, lip, 0, .018, g.steel, xy, 40, .004)
        g.rails('Longitudinal seam', bell[1:7], 8, .014, .006, g.copper, xy, pi / 8)
        for t in (.066, .196, .304):
            g.band('Spun nozzle hoop', bell, t, .012, .015, g.steel, xy, 40)
        g.ring('Thrust chamber jacket', 0, lip * .456, .417, .56, g.copper, xy, 32, .01)
        g.ring('Injector block', 0, lip * .58, .519, .606, g.blue, xy, 32, .019)
        for t in (.421, .467, .508, .563):
            g.ring('Chamber clamp', lip * .397, lip * (.615 if t > .55 else .501),
                   t, t + .013, g.steel, xy, 32)
        g.pin('Bridge web', g.polar(a, .72, .573), g.polar(a, .938, .573), .063, g.al, 10)
        g.tube('Insulated fork to injector', [g.p(0, .22, .697),
               g.polar(a, .32, .724, (0, .244)), g.polar(a, .599, .693, (0, .263)),
               g.polar(a, pitch + .075, .636, (0, .16)), g.polar(a, pitch, .588)],
               .091, g.insulation, (.17, .49, .82), 12)
        g.tube('Ignition lead', [g.polar(a, pitch, .545), g.polar(a + .43, pitch + .09, .51),
               g.polar(a + .41, pitch, .428), g.polar(a, pitch, .437)], .021, g.amber, (.3, .7), 8)
    for s in (-1, 1):
        az = s * (.59 if not heavy else .68)
        start = g.polar(az, .924, .554)
        end = g.p(s * (.466 if heavy else .505), -.432 if heavy else -.207, .466)
        g.servo(az, start, end)
    g.badge(0, .959, .606, .365, 23 if heavy else 22)
    return {'engine_class': 'C2', 'variant': 'Anvil' if heavy else 'Mainsail',
            'chambers': count, 'shared_turbopump': True, 'tvc_actuators': 2,
            'features': ['open thrust bridge', 'common preburner', 'insulated fork',
                         'heat exchanger', 'jacketed bells'],
            'bell_centers_m': [[round(pitch * g.r * sin(a), 5), round(-pitch * g.r * cos(a), 5)]
                               for a in axes]}


def _fixed_bell(g, height, lip, throat, hoops, welds, finish, seams, n=64):
    """Fixed bell with rolled exit and a rounded transition into the jacket."""
    stations = [(t * height, throat + (lip * .971 - throat) * blend)
                for t, blend in ((.018, 1.), (.082, .986), (.233, .914), (.397, .796),
                                 (.57, .603), (.718, .362), (.816, .144), (.871, .032),
                                 (.909, 0.), (.946, .024), (1., .169))]
    g.shell('Spun nozzle and hot wall', stations, .023, finish, n=n)
    g.ring('Exit roll', lip * .933, lip, 0, .034 * height, g.steel, n=n, bevel=.006)
    g.band('Exit seal', stations, .052 * height, .017 * height, .012, g.blue, n=n)
    if welds:
        g.rails('Regenerative jacket seam', stations[1:8], welds, .01, .007, seams, phase=pi/welds)
    for u in hoops:
        g.band('Reinforcing hoop', stations, u * height, .024 * height, .024, g.steel, n=n)
    g.band('Throat collector', stations, .91 * height, .041 * height, .034, g.copper, n=n)
    return stations[-1][1]


def _compact(g, pid):
    # Each engine has one spindle, a short open dump pipe and only the two
    # mounting forks. The Spark reverses the service side for its longer bell.
    variant, code, height, lip, throat, side, seams, hoops = {
        'engine_mite': ('Mite', 11, .382, .643, .216, 1, 6, (.23, .68)),
        'engine_spark': ('Spark', 12, .54, .723, .197, -1, 8, (.175, .48, .735)),
        'engine_reliant': ('Reliant', 13, .461, .815, .266, 1, 12, (.146, .356, .532, .779)),
    }[pid]
    large = pid == 'engine_reliant'
    g.mount(.983, legs=4 if not large else 6, studs=16 if large else 12)
    shoulder = _fixed_bell(g, height, lip, throat, hoops, seams, g.alloy, g.copper, 56)
    chamber = shoulder + .034
    g.turn('Copper regen chamber', [(0, height - .009), (shoulder, height - .009),
           (chamber, height + .041), (chamber, .724), (chamber - .032, .765),
           (0, .765)], g.copper, n=40)
    for i in range(4 if large else 3):
        t = height + .046 + i * (.661 - height) / (3 if large else 2)
        g.ring('Jacket ribbon', chamber - .019, chamber + .021, t, t + .012, g.alloy, n=40)
    hub = chamber + .06
    g.ring('Injector head', 0, hub, .699, .87, g.blue, n=40, bevel=.026)
    for t in (.709, .84):
        g.ring('Injector flange', chamber, hub + .029, t, t + .021, g.steel, n=40, bevel=.007)
    g.badge(0, hub + .004, .781, .351, code)
    g.pump('Single shaft fuel / oxidizer unit', g.p(side * .528, -.184, .764),
           .221 if large else .203, n=24)
    g.tube('Pump feed neck', [g.p(side * .622, -.164, .97), g.p(side * .682, -.131, .905),
           g.p(side * .63, -.182, .818), g.p(side * .457, -.178, .773)], .071, g.steel, (.23, .68))
    g.block('Compact main valve', g.p(side * .474, .014, .829), .212, .193, .164, g.al)
    g.pin('Valve stem', g.p(side * .523, .046, .821), g.p(side * .731, .046, .821),
          .056, g.amber, n=8)
    g.tube('Fuel return elbow', [g.p(side * .535, -.187, .728),
           g.p(side * .56, -.302, .634), g.p(side * .323, -.393, height + .065),
           g.p(side * .122, -.243, height + .036)], .047, g.copper, (.17, .68), 10)
    # Separate gas-generator pod, curved take-off and a visibly hollow outlet.
    gg = side * .548, .219
    g.ring('Gas generator', 0, .141, .586, .802, g.blue, gg, 24, .023)
    for t in (.601, .759):
        g.ring('Generator band', .134, .154, t, t + .018, g.steel, gg, 24)
    g.tube('Generator take-off', [g.p(*gg, .651), g.p(side * .662, .25, .589),
           g.p(side * .778, .256, .558), g.p(side * .795, .254, .486)], .067, g.alloy, (.4, .81))
    dump = side * .795, .254
    base = .306 if large else .354
    g.shell('Short generator exhaust', [(base, .103), (base + .041, .079),
            (.488, .076), (.515, .087)], .016, g.alloy, dump, n=24)
    g.ring('Exhaust lip', .089, .111, base, base + .014, g.steel, dump, 24)
    g.tube('Generator supply', [g.p(side * .46, -.117, .763), g.p(side * .519, .083, .755),
           g.p(*gg, .767)], .043, g.steel, (.51,))
    # The bottle is supported by two bands with short standoffs, not a second
    # decorative pump. Put the igniter lead on the accessible side.
    bottle = -side * .579, -.13
    g.turn('Start bottle', [(0, .536), (.076, .542), (.129, .567), (.15, .611),
           (.15, .791), (.127, .832), (.071, .856), (0, .861)], g.steel, bottle, 28)
    for t in (.622, .748):
        g.ring('Bottle strap', .145, .162, t, t + .022, g.blue, bottle, 24)
        g.pin('Bottle standoff', g.p(*bottle, t), g.p(-side * .234, -.12, t), .053, g.al)
    g.pin('Start valve', g.p(*bottle, .844), g.p(*bottle, .897), .057, g.amber, 8)
    g.tube('Start line', [g.p(*bottle, .888), g.p(-side * .52, -.309, .89),
           g.p(-side * .36, -.318, .8), g.p(-side * .187, -.184, .745)], .024, g.steel, (.35, .68), 8)
    g.tube('Igniter lead', [g.p(*bottle, .594), g.p(-side * .567, -.32, .553),
           g.p(-side * .42, -.383, height + .093), g.p(-side * .159, -.248, height + .056)],
           .023, g.amber, (.33, .7), 8)
    g.pin('Igniter boss', g.p(-side * .164, -.17, height + .056),
          g.p(-side * .164, -.321, height + .056), .068, g.blue, n=12)
    for a in (pi * .714, pi * 1.286):
        root = g.polar(a, .78, .932)
        axis = K.tangent(a) * g.r
        for s in (-1, 1):
            g.block('TVC fork', root + axis * (.086 * s), .056, .179, .194, g.blue, a)
        g.pin('Empty TVC pin', root - .148 * axis, root + .148 * axis, .043, g.steel, 10)
        g.pin('Rear saddle brace', g.polar(a, .736, .963), g.polar(a, chamber, .726),
              .041, g.al, n=10)
    return {'engine_class': 'C1', 'variant': variant, 'chambers': 1, 'tvc_mounts': 2,
            'features': ['single spindle', 'gas generator and dump', 'starter bottle',
                         'igniter', 'ribbed cooling jacket'], 'hoops': len(hoops)}


def _vacuum(g, pid):
    # The skirt is a separate moving group. No head, retaining clamp, upper
    # guide or strut should acquire the 'Extension ' prefix by accident.
    variant, code, joint, joint_r, throat, neck, legs, panels, bands = {
        'engine_terrier': ('Terrier', 51, .268, .756, .212, .634, 3, 8, 1),
        'engine_kestrel': ('Kestrel', 52, .338, .703, .197, .692, 4, 12, 1),
        'engine_vac_m': ('Vesta', 53, .392, .662, .183, .704, 6, 12, 2),
        'engine_vac_xl': ('Void', 54, .435, .629, .171, .717, 6, 18, 3),
        'cfp-000014': ('VAC5', 55, .471, .598, .154, .731, 8, 16, 3),
        'cfp-000028': ('VAC6', 56, .51, .569, .138, .758, 8, 24, 4),
    }[pid]
    g.mount(.702 if legs < 6 else .778, legs=legs * 2 if legs < 5 else legs, studs=legs * 3)
    # Encapsulated scroll and small accumulator leave room for the retraction
    # hardware. The chamber and the polished fixed cone stay on the top node.
    mid = neck + (.856 - neck) * .54
    g.turn('Vacuum injector housing', [(0, neck - .004), (throat * 1.32, neck - .004),
           (.272, mid), (.343, mid + .011), (.343, .847), (.263, .874), (0, .874)],
           g.copper, n=40)
    g.ring('Head flange', .219, .401, .819, .846, g.al, n=48, bevel=.01)
    g.ring('Feed collar', .205, .319, mid - .017, mid + .004, g.blue, n=40)
    g.pump('Expander power pack', g.p(-.396, -.111, .834), .159, n=20, studs=5)
    g.turn('Accumulator', [(0, .763), (.077, .77), (.116, .789), (.116, .878),
           (.079, .903), (0, .913)], g.steel, (.406, .014), 24)
    g.ring('Bottle isolator', .1, .133, .815, .842, g.blue, (.406, .014), 24)
    g.tube('Inlet drop', [g.p(-.463, -.05, .971), g.p(-.54, -.13, .925),
           g.p(-.512, -.171, .86), g.p(-.402, -.152, .831)], .058, g.steel, (.28, .72))
    g.tube('Warm return', [g.p(.41, .027, .803), g.p(.411, -.196, .762),
           g.p(.263, -.245, mid), g.p(.148, -.186, mid)], .038, g.copper, (.31, .64))
    g.tube('Upper supply', [g.p(.32, .209, .963), g.p(.415, .159, .931),
           g.p(.412, .013, .867)], .046, g.alloy, (.42,))
    g.badge(0, .389, .831, .343, code)
    def fixed(u):
        return joint + (neck - joint) * u
    fixed_profile = [(fixed(u), throat + (joint_r - throat) * v)
                     for u, v in ((.006, 1.), (.151, .868), (.331, .694), (.539, .453),
                                  (.674, .262), (.795, .081), (.866, .008),
                                  (.91, 0.), (.954, .039), (1., .112))]
    g.shell('Metallic fixed expansion bell', fixed_profile, .021, g.alloy)
    g.band('Throat cuff', fixed_profile, fixed(.88), .012, .033, g.copper, n=64)
    for u in (.276, .612):
        g.band('Fixed bell stringer', fixed_profile, fixed(u), .011, .019, g.steel, n=64)
    g.ring('Stationary clamp track', joint_r - .043, joint_r + .057,
           joint + .003, joint + .026, g.al, n=64, bevel=.006)
    g.ring('Shadow line in slip joint', joint_r - .02, joint_r + .023,
           joint - .011, joint + .011, g.carbon, n=64)
    for i, a in enumerate(K.angles(legs, pi / legs)):
        top = g.polar(a, .355, .835)
        foot = g.polar(a, joint_r + .04, joint + .021)
        g.pin('Nozzle tension tie', top, foot, .021, g.al, n=10)
        g.pin('Nozzle diagonal', g.polar(a + pi / legs * .72, .324, .83),
              foot, .016, g.blue, n=8)
        g.block('Guide shoe', foot, .103, .097, .076, g.steel, a)
        g.pin('Latch roller', foot - K.tangent(a) * (.068 * g.r),
              foot + K.tangent(a) * (.068 * g.r), .029, g.amber, n=8)
        if i % 2 == 0:
            g.pin('Upper sleeve', top.lerp(foot, .126), top.lerp(foot, .576), .043, g.blue, n=12)
            g.pin('Guide ferrule', top.lerp(foot, .541), top.lerp(foot, .604), .051, g.copper, n=12)
    # One closed composite wall with a visibly different material, an actual
    # inner return, lock hardware, overlapping reinforced courses and a toe.
    skirt = [(joint * t, joint_r + (.96 - joint_r) * blend)
             for t, blend in ((.014, 1.), (.15, .919), (.35, .762), (.561, .552),
                              (.754, .337), (.903, .142), (1., 0.))]
    g.shell('Extension carbon flare', skirt, .019, g.carbon, n=80)
    g.ring('Extension rolled foot', .928, .988, 0, .017, g.alloy, n=80, bevel=.005)
    g.band('Extension toe stripe', skirt, .026, .011, .012, g.steel, n=80)
    g.rails('Extension gore overlap', skirt, panels, .012, .009, g.blue, phase=pi / panels)
    for i in range(bands):
        t = joint * ((i + 1) / (bands + 1))
        g.band('Extension hoop', skirt, t, .012, .017, g.alloy if i % 2 else g.blue, n=80)
    g.band('Extension sliding shoulder', skirt, joint - .021, .023, .053, g.steel, n=80)
    g.band('Extension lock index', skirt, joint - .042, .009, .018, g.amber, n=80)
    for a in K.angles(legs, pi / legs):
        g.block('Extension guide lug', g.polar(a, joint_r + .052, joint - .021),
                .119, .094, .069, g.blue, a)
        g.pin('Extension pin', g.polar(a, joint_r + .086, joint - .021),
              g.polar(a, joint_r + .119, joint - .021), .024, g.al, n=8)
    return {'engine_class': 'C5', 'variant': variant, 'chambers': 1,
            'extension_node_prefix': 'Extension ', 'extension_length_m': round(joint * g.h, 5),
            'extension_joint_z_m': round(g.z(joint), 5), 'guide_count': legs,
            'features': ['short expander head', 'triangulated stays', 'slip joint',
                         'carbon-carbon extension', 'reinforced toe']}


def _solid(g, pid):
    variant, code, segments, skirt, mouth, ribs = {
        'srb_hammer': ('Hammer', 61, 3, .129, .531, 8),
        'srb_kickback': ('Kickback', 62, 4, .153, .598, 10),
        'cfp-000041': ('Monolith', 63, 5, .177, .661, 12),
    }[pid]
    # A pressure case and two domed closures sit inside separate, genuinely
    # open skirts. All axial features of the tail share the skirt station.
    low, high = skirt + .073, .919
    g.ring('Al-Li case spine', .839, .892, low - .021, high + .02, g.al, n=64)
    g.turn('Forward domed closure', [(0, .921), (.862, .921), (.882, .936),
           (.747, .946), (.586, .954), (.393, .961), (.205, .965), (0, .966)], g.blue, n=64)
    g.turn('Aft domed closure', [(0, skirt * .897), (.32, skirt * .917), (.51, skirt),
           (.737, skirt + .02), (.865, skirt + .046), (.875, low), (0, low)], g.blue, n=64)
    step = (high - low) / segments
    for i in range(segments):
        a, b = low + i * step, low + (i + 1) * step
        g.turn('Composite course %02d' % (i + 1), [(.877, a), (.911, a), (.924, a + .005),
               (.924, b - .005), (.911, b), (.877, b)], g.insulation, n=64)
        if i:
            g.ring('Segment joint', .906, .947, a - .011, a + .011, g.blue, n=64, bevel=.006)
            g.ring('Hoop overwrap', .94, .953, a - .004, a + .004, g.steel, n=64)
            for az in K.angles(4, pi / 4):
                g.block('Joint splice', g.polar(az, .948, a), .115, .048, .191, g.al, az)
                for offset in (-.062, .062):
                    point = g.polar(az, .969, a) + Vector((0, 0, offset * g.r))
                    g.pin('Splice rivet', point, point + Vector(K.point(az, .013 * g.r, 0)),
                          .019, g.alloy, n=6)
        # Winding termination and a row of narrow stepped shields identify
        # individual case sections even when the painted side faces away.
        t = a + .024
        g.ring('Wrap termination', .918, .929, t - .0016, t + .0016, g.al, n=64)
    for a in (pi * .42, pi * 1.38):
        g.block('Protected harness', g.polar(a, .934, .563), .078, .042,
                .792 * g.h / g.r, g.blue, a)
        g.block('Harness lid', g.polar(a, .956, .563), .039, .016,
                .783 * g.h / g.r, g.al, a)
        for i in range(segments + 1):
            g.block('Harness clip', g.polar(a, .956, low + i * step), .123, .048, .077, g.steel, a)
    # Color blocks are three-dimensional arc panels, not decals. Keep the
    # front clear for the vehicle code and retain the black indexing stripe.
    for i, az in enumerate(K.angles(ribs, pi / ribs)):
        if i % 2 == 0:
            arc = .85 * pi / ribs
            K.arc_solid('Segment index', [(.917 * g.r, g.z(.871)), (.931 * g.r, g.z(.871)),
                        (.931 * g.r, g.z(.912)), (.917 * g.r, g.z(.912))],
                        az - arc, az + arc, 6, g.blue)
    g.badge(0, .934, high - .54 * step, .441, code)
    for i in range(segments - 1):
        t = high - .54 * step - (.142 + i * .046) * g.r / g.h
        g.block('Case stripe', g.polar(0, .929, t), .329 - i * .052, .016, .024, g.amber, bevel=0)
    for start, stop, title in ((high - .01, 1., 'Forward'), (skirt, low + .014, 'Aft')):
        g.ring(title + ' skirt', .861, .946, start, stop, g.al, n=64, bevel=.009)
        for t in (start + .008, stop - .008):
            g.ring(title + ' skirt band', .917, .986, t - .007, t + .007, g.blue, n=48)
        for a in K.angles(ribs):
            g.block(title + ' skirt longeron', g.polar(a, .954, (start + stop) / 2),
                    .063, .045, (stop - start - .028) * g.h / g.r, g.steel, a)
    for a in K.angles(ribs * 2, pi / ribs):
        g.pin('Forward seat lock', g.polar(a, .897, .991), g.polar(a, .897, .9998),
              .023, g.alloy, n=6)
    g.ring('Igniter boss', 0, .264, .957, .979, g.steel, n=36, bevel=.012)
    g.ring('Igniter gasket', .101, .212, .976, .99, g.carbon, n=32)
    g.ring('Igniter safety cover', 0, .149, .979, .996, g.amber, n=24, bevel=.012)
    for a in K.angles(6):
        g.pin('Igniter nut', g.polar(a, .234, .978), g.polar(a, .234, .986), .017, g.alloy, n=6)
    # Paired recessed lift sockets, with a bonding tab and embossed surround.
    for a in (pi / 2, 3 * pi / 2):
        for t in (.832, low + .051):
            g.block('Strap-on hardpoint', g.polar(a, .931, t), .264, .064, .342, g.blue, a, .023)
            g.pin('Lift socket rim', g.polar(a, .955, t), g.polar(a, .983, t), .103, g.steel, 20)
            g.pin('Recess shadow', g.polar(a, .979, t), g.polar(a, .985, t), .068, g.carbon, 20)
            tab = g.polar(a, .963, t) + Vector((0, 0, -.135 * g.r))
            g.block('Bonding tab', tab, .142, .021, .051, g.copper, a)
    nozzle = [(skirt * u, r) for u, r in ((.023, mouth - .024), (.154, mouth * .907),
              (.354, mouth * .765), (.546, mouth * .584), (.684, .223), (.758, .203),
              (.816, .22), (.888, .284), (.96, .356))]
    g.shell('Gimballed solid nozzle', nozzle, .033, g.alloy, n=56)
    g.ring('Ablative exit liner', mouth - .069, mouth, 0, skirt * .071, g.carbon, n=56, bevel=.007)
    g.band('Gimbal reaction ring', nozzle, skirt * .37, skirt * .07, .042, g.steel, n=56)
    g.band('Throat liner', nozzle, skirt * .762, skirt * .094, .023, g.carbon, n=48)
    g.ring('Floating seal carrier', .241, .443, skirt * .844, skirt * 1.024,
           g.blue, n=48, bevel=.018)
    for i in range(4):
        t = skirt * (.855 + i * .046)
        g.ring('Flexible bearing convolution', .404, .472 - i * .008,
               t, t + skirt * .028, g.carbon, n=48)
    for a in K.angles(ribs // 2, pi / 4):
        g.pin('Aft carrier brace', g.polar(a, .406, skirt * .937),
              g.polar(a, .91, skirt + .029), .039, g.al, n=10)
    for a in (-pi / 4, pi / 4):
        top = g.polar(a, .889, skirt * .996)
        g.block('Aft clevis', top, .183, .162, .164, g.blue, a)
        g.servo(a, top, g.polar(a, _radius(nozzle, skirt * .37) + .031, skirt * .37))
    return {'engine_class': 'C6', 'variant': variant, 'case_segments': segments,
            'tvc_actuators': 2, 'features': ['domed closures', 'igniter cap', 'skirt sockets',
                                          'joint splices', 'flex bearing', 'lined nozzle']}


def _hydrolox(g, upper):
    # In contrast with C5 these engines have a single ribbed nozzle. Two
    # offset cryogenic circuits frame the high- and low-pressure scrolls.
    height = .555 if upper else .443
    g.mount(.983, legs=6 if upper else 8, studs=14 if upper else 18)
    shoulder = _fixed_bell(g, height, .951 if upper else .859, .218 if upper else .261,
                           (.181, .52, .736) if upper else (.15, .378, .59, .788),
                           14 if upper else 20, g.steel, g.alloy)
    g.turn('Regen jacket', [(0, height - .004), (shoulder, height - .004),
           (.37, height + .045), (.372, .658), (.334, .712), (0, .712)], g.copper, n=48)
    for i in range(3 if upper else 5):
        t = height + .034 + (.616 - height) * i / (2 if upper else 4)
        g.ring('Regenerative header', .311, .396, t, t + .013, g.steel, n=40, bevel=.005)
    g.turn('Insulated hot-gas bowl', [(0, .671), (.361, .671), (.414, .704),
           (.403, .781), (.291, .866), (0, .866)], g.blue, n=40)
    for t, r in ((.674, .417), (.757, .444), (.81, .367)):
        g.ring('Injector head flange', r - .079, r, t, t + .017, g.al, n=40)
    g.badge(0, .411, .725, .353, 41 if upper else 42)
    for s in (-1, 1):
        line = 'Fuel' if s > 0 else 'Oxidizer'
        thick = (.102 if s > 0 else .081) * (.929 if upper else 1.)
        rho = .763 if upper else .794
        hp = .728 if upper else .668
        # Turn the two boost-pump end caps outward and the HP scrolls toward
        # the inspection side; all four housings remain readable in silhouette.
        g.pump(line + ' boost pump', g.p(s * .517, .087, .873), .152 if upper else .176,
               (s, 0, 0), n=18, studs=5)
        g.pump(line + ' main turbine', g.p(s * .527, -.253, hp), .179 if upper else .216,
               (s * .126, -1, 0), n=24)
        g.tube(line + ' inlet boot', [g.p(s * .587, .247, .967),
               g.p(s * .569, .221, .911), g.p(s * .501, .099, .861)], thick, g.insulation, (.36,), 12)
        # A straight wrapped section between curved elbows keeps the bellows
        # and their end flanges concentric even on the shorter Aether variant.
        g.tube(line + ' cold elbow', [g.p(s * .56, .083, .868), g.p(s * rho, .102, .848),
               g.p(s * rho, .102, .805)], thick, g.insulation, (.27,), 12)
        lower = hp + .011
        g.pin(line + ' cryostat', g.p(s * rho, .102, .813), g.p(s * rho, .102, lower - .013),
              thick, g.insulation, 16)
        for i in range(6 if upper else 8):
            t = lower + (.809 - lower) * (i + .5) / (6 if upper else 8)
            g.pin(line + ' flexible bellows', g.p(s * rho, .102, t - .003),
                  g.p(s * rho, .102, t + .003), 1.175 * thick, g.steel, 16)
        g.tube(line + ' return boot', [g.p(s * rho, .102, lower), g.p(s * rho, -.083, hp - .009),
               g.p(s * .688, -.239, hp), g.p(s * .534, -.234, hp)], thick, g.insulation,
               (.18, .709), 14)
        g.tube(line + ' main bypass', [g.p(s * .513, -.228, hp),
               g.p(s * .502, -.278, height + .084), g.p(s * .266, -.336, height + .06),
               g.p(s * .231, -.218, height + .068)], .053, g.copper, (.28, .65))
        xy = s * .162, .341
        g.ring(line + ' preburner', 0, .13, .643, .846, g.alloy, xy, 24, .037)
        for t in (.673, .806):
            g.ring('Preburner closure', .107, .145, t, t + .019, g.steel, xy, 24)
        g.tube(line + ' hot return', [g.p(s * .461, -.101, hp), g.p(s * .489, .202, .714),
               g.p(s * .304, .328, .802), g.p(*xy, .81)], .077, g.alloy, (.21, .74), 12)
        g.pin('Probe neck', g.p(s * .51, -.298, hp + .039),
              g.p(s * .51, -.298, hp + .094), .041, g.steel, 10)
        g.block('Temperature probe', g.p(s * .51, -.298, hp + .093), .123, .129, .127, g.blue)
        g.pin('Probe cover', g.p(s * .51, -.339, hp + .093), g.p(s * .51, -.394, hp + .093),
              .058, g.amber, 8)
        az = s * pi * .75
        g.servo(az, g.polar(az, .792, .956), g.polar(az, .378, height + .053))
    return {'engine_class': 'C4', 'variant': 'Aether' if upper else 'Aurora',
            'chambers': 1, 'boost_pumps': 2, 'main_pumps': 2, 'tvc_actuators': 2,
            'features': ['cryostat bellows', 'paired preburners', 'hot-gas bowl',
                         'orthogonal rams', 'fixed regenerative bell']}


def _integrated(g, pid):
    # C3: tall, sculpted castings instead of C2's skeletal bridge. The scrolls
    # merge into the bell shoulder; only the two top supply elbows are exposed.
    variant, code, height, lip, throat, webs, petals = {
        'cfp-000039': ('Kiln', 33, .482, .797, .224, 4, 8),
        'cfp-000013': ('SL5', 35, .535, .882, .259, 6, 12),
        'cfp-000027': ('SL6', 36, .57, .933, .279, 8, 16),
    }[pid]
    g.mount(.984, legs=webs, studs=webs * 3)
    shoulder = _fixed_bell(g, height, lip, throat,
                           (.193, .61) if webs == 4 else (.141, .471, .723),
                           petals, g.alloy, g.blue)
    lip_t = height + .034
    g.turn('Cast double inlet manifold', [(0, height - .006), (shoulder, height - .006),
           (.396, lip_t), (.458, .645), (.505, .677), (.541, .73), (.537, .789),
           (.46, .832), (.274, .872), (0, .872)], g.al, n=64)
    g.ring('Single cooling collector', .306, .428, lip_t - .009, lip_t + .015,
           g.copper, n=56, bevel=.007)
    g.ring('Head expansion break', .41, .472, .638, .652, g.blue, n=56)
    # Short lancet-shaped shoulders and cast-in thrust webs change pitch with
    # each size, breaking up the silhouette without a forest of loose tubing.
    for i, a in enumerate(K.angles(petals, pi / petals)):
        spread = pi / petals * .86
        profile = [(.371, lip_t + .009), (.411, lip_t + .009), (.473, .631),
                   (.451, .639), (.398, .634)]
        K.arc_solid('Ceramic shoulder panel', [(r * g.r, g.z(t)) for r, t in profile],
                    a - spread, a + spread, 5, g.insulation if i % 2 else g.steel)
    for a in K.angles(webs, pi / webs):
        spread = pi / webs * .369
        profile = [(.39, .786), (.525, .78), (.833, .947), (.876, .97),
                   (.629, .97), (.336, .835)]
        K.arc_solid('Cast thrust web', [(r * g.r, g.z(t)) for r, t in profile],
                    a - spread, a + spread, 6, g.blue)
        inset = [(.59, .82), (.609, .82), (.809, .931), (.781, .931)]
        K.arc_solid('Web face insert', [(r * g.r, g.z(t)) for r, t in inset],
                    a - .56 * spread, a + .56 * spread, 4, g.steel)
    for side in (-1, 1):
        x = side * (.428 + webs * .006)
        offset = .014 * side
        g.pump('Integrated oxygen scroll' if side < 0 else 'Integrated methane scroll',
               g.p(x, -.139, .755 + offset), .2 if side < 0 else .226,
               (side * .353, -1, 0), n=28, studs=4 if webs == 4 else 6)
        g.pin('Cast-in short return', g.p(x, -.022, .76 + offset),
              g.p(side * .213, .012, .714), .153, g.alloy, 20, True)
        g.tube('Supply elbow', [g.p(side * .675, -.076, .973),
               g.p(side * .71, -.144, .89), g.p(side * .639, -.132, .816 + offset),
               g.p(x, -.142, .76 + offset)], .102 if side > 0 else .088, g.steel, (.24,), 16)
        g.block('Recessed sensor pack', g.p(side * .238, -.458, .733),
                .205, .143, .224, g.blue, bevel=.034)
        g.block('Sensor key', g.p(side * .238, -.527, .733),
                .143, .031, .066, g.amber, bevel=.006)
        az = side * pi * .75
        g.servo(az, g.polar(az, .819, .951), g.polar(az, .42, lip_t + .008))
    g.badge(0, .54, .742, .357, code)
    return {'engine_class': 'C3', 'variant': variant, 'chambers': 1, 'integrated_scrolls': 2,
            'tvc_actuators': 2, 'web_count': webs, 'features': ['cast double inlet manifold',
                'closed returns', 'inset sensors', 'regenerative collector', 'shoulder panels']}


def build(pid, size):
    """Add one propulsion model to K.group; return JSON-safe visual metadata."""
    g = _Art(size)
    if pid in ('engine_mite', 'engine_spark', 'engine_reliant'):
        return _compact(g, pid)
    if pid in ('engine_mainsail', 'engine_heavy'):
        return _staged(g, pid == 'engine_heavy')
    if pid in ('cfp-000039', 'cfp-000013', 'cfp-000027'):
        return _integrated(g, pid)
    if pid in ('engine_aether', 'cfp-000040'):
        return _hydrolox(g, pid == 'engine_aether')
    if pid in ('engine_terrier', 'engine_kestrel', 'engine_vac_m', 'engine_vac_xl',
               'cfp-000014', 'cfp-000028'):
        return _vacuum(g, pid)
    if pid in ('srb_hammer', 'srb_kickback', 'cfp-000041'):
        return _solid(g, pid)
    raise ValueError('Not an MB fleet propulsion ID: ' + pid)
