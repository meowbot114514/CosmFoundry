"""Editable fleet hardware for PartStudio. Metres; +Z forward; polar zero at -Y.

The caller owns the scene, K.start_group(), baking and export. Keep the first
piece of each assembly Al-Li: VAB and flight override material slot zero.
"""
from math import acos, cos, isfinite, pi, radians, sin, sqrt
from types import SimpleNamespace

from mathutils import Matrix, Vector

import cf25r_kit as K


# Proposed *art* envelopes only, not physics definitions or a change of status.
# The strake and grids are shown installed: X thickness, Y span, Z chord.
RESERVED_SIZE = {
    'cfp-000007': (.18, .84, 3.10),
    'cfp-000011': (5., 5., 12.),
    'cfp-000012': (5., 5., 18.),
    'cfp-000017': (5., 5., 7.5),
    'cfp-000018': (5., 5., 8.),
    'cfp-000019': (.46, 2.85, 1.80),
    'cfp-000025': (6., 6., 14.4),
    'cfp-000026': (6., 6., 21.6),
    'cfp-000031': (6., 6., 9.6),
    'cfp-000032': (6., 6., 10.2),
    'cfp-000033': (.55, 3.36, 2.22),
}


def _palette():
    # init_scene resets Blender's datablocks between builds. Never cache an RNA
    # object at module level, including a material used as a default argument.
    names = dict(al='AlLithium2195', steel='Steel17-7', ti='Titanium6Al4V',
                 dark='AlAnodized7075', amber='AmberAnodized', white='CeramicWhite',
                 glass='SapphireGlass', shield='Ablator', gold='GoldMLI',
                 carbon='Carbon', hot='HeatTintedInconel', foam='CryoInsulation', brass='Brass')
    return SimpleNamespace(**{k: K.materials['MB.' + v] for k, v in names.items()})


def _box(name, xyz, dims, mat, bevel=0., segments=1):
    obj = K.box_centered(name, *dims, mat, bevel=bevel, segments=segments)
    obj.location = xyz
    return obj


def _ring(name, inner, outer, lo, hi, mat, n=64, bevel=0.):
    profile = (K.ring_profile(inner, outer, lo, hi, bevel) if bevel else
               [(inner, lo), (outer, lo), (outer, hi), (inner, hi)])
    return K.lathe(name, profile, mat, n=n)


def _band(name, r, z, depth, height, mat, n=64):
    return _ring(name, r-depth, r, z-height/2, z+height/2, mat, n)


def _axial_studs(name, count, radius, base, sign, head, mat, phase=0.):
    for a in K.angles(count, phase):
        K.axial_hex(name, a, radius, base + sign*head*.34, head, head*.72, mat)


def _frame(a, r, z, slope=0.):
    """Panel coordinates: right tangent, up the meridian, outward normal."""
    x = K.tangent(a)
    out = Vector(K.point(a, 1., -slope)).normalized()
    return K.frame_at(Vector(K.point(a, r, z)), x, out.cross(x), out)


def _xy(frame, x, y, z):
    return frame @ Vector((x, y, z))


def _panel(name, frame, x, y, offset, w, h, depth, mat, corner=.13):
    obj = K.rounded_rect_prism(name, w, h, depth, min(w, h)*corner, mat, corner_seg=3)
    return K.place(obj, frame, x, y, offset)


def _pin(name, frame, x, y, face, radius, mat, depth=None):
    depth = depth if depth is not None else radius*.55
    prof = [(0, 0), (radius, 0), (radius, depth), (0, depth)]
    return K.lathe_at(name, prof, mat, frame @ Matrix.Translation((x, y, face)), n=6)


def _corners(name, frame, w, h, z, radius, mat):
    for x in (-w/2, w/2):
        for y in (-h/2, h/2):
            _pin(name, frame, x, y, z, radius, mat)


def _badge(m, frame, code, w, h):
    """Short die-cut stencil on its own carrier, not coplanar with the skin."""
    _panel('Etched ID carrier', frame, 0, 0, -.012*w, w, h, .056*w, m.dark)
    flag = K.box_centered('Index flash', .037*w, .72*h, .006*w, m.amber, bevel=0)
    K.place(flag, frame, -.425*w, 0, .018*w)
    size = min(h*.85, 1.14*w/len(code))
    K.local_text(code, frame, .026*w, 0, .017*w, size, m.white, extrude=.0018*w)
    _pin('ID rivet', frame, .44*w, 0., .015*w, .013*w, m.steel)


def _port(m, frame, r, cap, name='Fill'):
    """Stepped flanged socket with a contrasting insert and a hex closure."""
    K.lathe_at(name + ' mounting boss', [(.52*r, -.20*r), (r, -.20*r), (r, .08*r),
                                         (.93*r, .16*r), (.52*r, .16*r)], m.al, frame, n=20)
    K.lathe_at(name + ' socket', [(0, -.16*r), (.59*r, -.16*r), (.59*r, .18*r),
                                  (.45*r, .18*r), (.45*r, .06*r), (0, .06*r)], m.dark, frame, n=16)
    _pin(name + ' cap', frame, 0, 0, .05*r, .36*r, cap, .18*r)
    for a in K.angles(4, pi/4):
        _pin(name + ' dog', frame, .76*r*cos(a), .76*r*sin(a), .15*r, .092*r, m.steel)


def _window(m, frame, w, h):
    # Nested lands keep a visible return around the sapphire and its pressure seal.
    s = min(w, h)
    _panel('Pressure pane doubler', frame, 0, 0, -.034*s, w, h, .15*s, m.ti, .27)
    _panel('Blackout seal', frame, 0, 0, .045*s, w-.13*s, h-.13*s, .04*s, m.dark, .24)
    _panel('Sapphire outer pane', frame, 0, 0, .067*s, w-.23*s, h-.23*s, .022*s, m.glass, .22)
    for x in (-1, 1):
        for y in (-1, 1):
            _pin('Frame screw', frame, x*(w*.5-.068*s), y*h*.24, .038*s, .022*s, m.steel)


def _hatch(m, frame, w, h):
    _panel('Hatch load frame', frame, 0, 0, -.038*w, w, h, .132*w, m.ti, .23)
    _panel('Pressure gasket', frame, 0, 0, .03*w, .92*w, h-.08*w, .027*w, m.dark, .21)
    _panel('Plug door', frame, 0, 0, .045*w, .84*w, h-.17*w, .035*w, m.white, .21)
    _window(m, frame @ Matrix.Translation((0, .155*h, .063*w)), .51*w, .33*h)
    for y in (-.26*h, .26*h):
        _panel('Hatch hinge leaf', frame, -.403*w, y, .061*w, .18*w, .115*h, .064*w, m.al)
        K.rod('Hatch hinge axle', _xy(frame, -.478*w, y-.095*h, .063*w),
              _xy(frame, -.478*w, y+.095*h, .063*w), .029*w, m.steel, n=12)
    _panel('Egress lever well', frame, .04*w, -.235*h, .066*w, .44*w, .141*h, .025*w, m.dark)
    for x in (-.105*w, .185*w):
        _pin('Lever stand', frame, x, -.235*h, .077*w, .042*w, m.steel, .05*w)
    K.rod('Amber release lever', _xy(frame, -.13*w, -.235*h, .128*w),
          _xy(frame, .21*w, -.235*h, .128*w), .025*w, m.amber, n=10)
    _corners('Hatch frame stud', frame, .72*w, h-.122*w, .027*w, .022*w, m.steel)


def _docking_crown(m, r, h, z, dogs):
    """A short collar with a recessed pressure lid and discrete capture guides."""
    d = h/2-z
    _ring('Tunnel ring', .70*r, r, z, z+.60*d, m.al, bevel=.028*r)
    _ring('Insulated capture track', .69*r, 1.015*r, z+.32*d, z+.47*d, m.dark)
    _ring('Mating seal', .66*r, .81*r, z+.57*d, z+.76*d, m.ti)
    K.lathe('Pressure lid', [(0, z), (.71*r, z), (.71*r, z+.38*d),
                             (.61*r, z+.50*d), (0, z+.50*d)], m.white, n=48)
    K.axial_disc('Lid dog wheel', 0, 0, z+.56*d, .23*r, .14*d, m.dark, n=24)
    K.axial_hex('Lid drive', 0, 0, z+.67*d, .11*r, .12*d, m.amber)
    _axial_studs('Tunnel fastener', 6*dogs, .899*r, z+.60*d, 1, .032*r, m.steel)
    for a in K.angles(dogs, pi/dogs):
        K.arc_solid('Capture guide', [(.69*r, z+.72*d), (.80*r, z+.72*d),
                    (.80*r, z+.84*d), (.77*r, h/2), (.72*r, h/2)], a-.28, a+.28, 6, m.al)
        K.arc_solid('Guide index', [(.788*r, z+.76*d), (.808*r, z+.76*d),
                    (.808*r, z+.83*d), (.788*r, z+.83*d)], a-.17, a+.17, 4, m.amber)


def _capsule(m, pid, r, h):
    large = pid == 'pod_mk3'
    crew, code = (4, 'MK 3') if large else (1, 'MK 1')
    z = lambda t: h*(t-.5)
    shoulder, fore = (.935, .502) if large else (.938, .552)
    rise = .49*h
    slope = (fore-shoulder)*r/rise
    radius = lambda t: shoulder*r+slope*(t-.23)*h
    collar = (.345 if large else .427)*r
    # One broad, load-carrying separation flange defines the diameter. The
    # char shield is a distinct dished casting and has its own sensor inserts.
    _ring('Backshell separation flange', .81*r, r, z(.11), z(.172), m.al, bevel=.009*r)
    K.lathe('Ablative forebody', [(0, z(0)), (.23*r, z(.004)), (.52*r, z(.021)),
            (.74*r, z(.045)), (.90*r, z(.073)), (.983*r, z(.113)), (.975*r, z(.13)),
            (0, z(.13))], m.shield, n=80)
    for a in K.angles(12 if large else 6):
        K.axial_disc('Heat flux plug', a, .74*r, z(.044), .023*r, .011*h, m.ti, n=10)
    _band('Shoulder joint seal', .966*r, z(.182), .045*r, .025*h, m.dark)
    _axial_studs('Separation stud', 32 if large else 20, .982*r, z(.172), 1, .011*r, m.steel)
    profile = [(.958*r, z(.158)), (.961*r, z(.198)), (shoulder*r, z(.23)),
               (fore*r, z(.72)), (fore*r-.023*r, z(.752)), (collar+.03*r, z(.795)),
               (collar, z(.819)), (collar, z(.907))]
    K.lathe('Ceramic pressure backshell', [(0, z(.158))] + profile + [(0, z(.907))], m.white, n=80)
    for a in K.angles(16 if large else 10, pi/(16 if large else 10)):
        skin = profile[1:-1]
        seam = [(x+.002*r, y) for x, y in skin] + [(x-.006*r, y) for x, y in reversed(skin)]
        K.arc_solid('Tile expansion seam', seam, a-.0035, a+.0035, 1, m.ti)
    for t in (.24, .702):
        K.lathe('Backshell hoop', [(radius(t)-.006*r, z(t)), (radius(t)+.005*r, z(t)),
                (radius(t+.009)+.005*r, z(t+.009)), (radius(t+.009)-.006*r, z(t+.009))], m.al, n=80)
    for a in K.angles(8):
        K.box_at('Shoulder release cleat', a, .961*r, z(.198), .085*r, .036*r, .062*h,
                 m.ti, bevel=.005*r, segments=1)
        K.radial_hex('Cleat anchor', a, .977*r, z(.198), .014*r, .009*r, m.steel)
    # Window, door and flight-access fittings sit in the tangent frame of the
    # inclined wall, rather than sticking radially out of a stock cylinder.
    windows = [-142, -40, -14, 14, 40, 142] if large else [-29, 29]
    s = min(h, r*1.6)
    for a in windows:
        _window(m, _frame(radians(a), radius(.526), z(.526), slope),
                (.244 if large else .302)*r, .226*s)
    door_angles = [90, 270] if large else [95]
    for a in door_angles:
        _hatch(m, _frame(radians(a), radius(.468), z(.468), slope),
               (.34 if large else .465)*r, (.41 if large else .385)*s)
    for a in ([-64, 64, 180] if large else [-95, 180]):
        _port(m, _frame(radians(a), radius(.46), z(.46), slope), .056*r, m.amber, 'Umbilical')
    _badge(m, _frame(0, radius(.325), z(.325), slope), code, .34*r, .09*s)
    _band('Forward compartment band', 1.034*collar, z(.84), .06*collar, .032*h, m.dark)
    _docking_crown(m, collar*1.083, h, z(.879), 4 if large else 3)
    return dict(archetype='low-profile crew return capsule' if large else 'single-seat re-entry pod',
                crew=crew, window_azimuth_deg=windows, hatch_azimuth_deg=door_angles,
                hatch_state='latched', ablator_apex_z_m=-h/2, separation_z_m=z(.172),
                forward_guide_count=4 if large else 3, integrated_rcs=False)


def _lander(m, r, h):
    # Eight planar equipment faces below the observation crown. The forward
    # three faces carry low-sill landing glass, not a re-entry heat shield.
    _ring('Descent stage shoe', .62*r, r, -h/2, -.432*h, m.al, bevel=.012*r)
    _axial_studs('Aft attachment lug', 24, .93*r, -.432*h, 1, .018*r, m.steel)
    faceted = [(0, -.48*h), (.905*r, -.48*h), (.936*r, -.25*h), (.936*r, .245*h),
               (.65*r, .376*h), (.473*r, .39*h), (0, .39*h)]
    K.lathe('Octagonal cabin', faceted, m.white, n=8, smooth=False, rot=(0, 0, pi/8))
    apothem = .936*r*cos(pi/8)
    _band('Window sill beam', .968*r, -.245*h, .139*r, .043*h, m.dark)
    _band('Roof tension hoop', .957*r, .245*h, .118*r, .04*h, m.al)
    for i, a in enumerate(K.angles(8)):
        K.box_at('Kapton service blanket', a, .863*r, -.347*h, .665*r, .064*r, .157*h,
                 m.gold, bevel=.016*r, segments=2)
        for y in (-.401*h, -.288*h):
            K.box_at('Blanket retainer', a, .897*r, y, .68*r, .014*r, .027*r, m.ti, bevel=0)
        b = a+pi/8
        K.rod('Cabin corner longeron', K.point(b, .934*r, -.43*h), K.point(b, .934*r, .25*h),
              .032*r, m.al, n=10)
        K.rod('Roof rib', K.point(b, .928*r, .25*h), K.point(b, .46*r, .409*h), .022*r, m.ti, n=10)
        if i in (1, 7):
            _window(m, _frame(a, apothem, -.037*h), .486*r, .333*h)
        elif i == 0:
            for x in (-.164*r, .164*r):
                _window(m, _frame(a, apothem, .026*h) @ Matrix.Translation((x, 0, 0)), .297*r, .30*h)
            _badge(m, _frame(a, apothem, -.17*h), 'LC 2', .32*r, .077*h)
        elif i == 2:
            _hatch(m, _frame(a, apothem, 0), .561*r, .404*h)
            for y in (-.28*h, -.34*h, -.40*h):
                for dx in (-.17*r, .17*r):
                    K.rod('Step clevis', K.radial_pos(a, .879*r, y, dx), K.radial_pos(a, .947*r, y, dx),
                          .014*r, m.steel, n=8)
                K.rod('Boarding step', K.radial_pos(a, .946*r, y, -.194*r),
                      K.radial_pos(a, .946*r, y, .194*r), .017*r, m.amber, n=10)
        elif i == 4:
            f = _frame(a, apothem, 0)
            for x in (-.16*r, .16*r):
                _port(m, f @ Matrix.Translation((x, .09*h, 0)), .094*r, m.amber, 'Life support')
                K.pipe_smooth('Oxygen bridge', [_xy(f, x, .09*h, .013*r), _xy(f, x, .09*h, .062*r),
                    _xy(f, x, -.12*h, .06*r), _xy(f, x, -.13*h, 0)], .015*r, m.steel, res=1, samples=4)
                _panel('Pipe support', f, x, 0., .03*r, .052*r, .029*r, .10*r, m.ti)
        else:
            _panel('Avionics radiator tray', _frame(a, apothem, 0), 0, 0, .01*r, .555*r, .334*h, .032*r, m.dark)
            for j in range(8):
                K.box_at('Radiator louvre', a, apothem+.041*r, (.037*j-.13)*h,
                         .47*r, .036*r, .018*h, m.al, bevel=.003*r, segments=1)
    _docking_crown(m, .482*r, h, .373*h, 3)
    return dict(archetype='octagonal descent cabin', crew=2, cabin_flats=8, landing_panes=4,
                hatch_azimuth_deg=90, boarding_steps=3, docking_guides=3, integrated_rcs=False)


def _probe(m, pid, r, h):
    octo = pid == 'probe_octo'
    facets, code = (8, 'OCTO') if octo else (4, 'MICRO')
    # The Octo dimensions are across flats, not across opposite corners. Both
    # decks meet the actual square X/Y envelope without distorting the optics.
    def deck(name, scale, z, depth, mat):
        if octo:
            K.lathe(name, K.disc_profile(scale*r/cos(pi/8), depth, .012*r), mat, n=8,
                    loc=(0, 0, z), rot=(0, 0, pi/8), smooth=False)
        else:
            K.rounded_rect_prism(name, 2*scale*r, 2*scale*r, depth, .36*r, mat,
                                 corner_seg=5, bevel=.013*r, bevel_seg=1).location.z = z

    for sign in (-1, 1):
        deck('Bus end plate', 1., sign*.376*h, .106*h, m.al)
        deck('Deck isolator', .944, sign*.307*h, .05*h, m.dark)
        _band('Payload bolt circle', .545*r, sign*.463*h, .161*r, .074*h, m.al, 48)
        _band('Sealed connector rim', .28*r, sign*.448*h, .048*r, .044*h, m.dark, 40)
        K.axial_disc('Recessed data bus', 0, 0, sign*.441*h, .205*r, .025*h, m.gold, n=20)
        for a in K.angles(8):
            K.axial_hex('Data pin', a, .142*r, sign*.46*h, .021*r, .022*h, m.steel)
        _axial_studs('Deck bolt', 16 if octo else 12, .654*r, sign*.428*h, sign, .036*r, m.steel)
        for a in K.angles(facets, pi/facets):
            K.axial_disc('Wheel isolator', a, .828*r, sign*.44*h, .107*r, .033*h, m.dark, n=12)
            K.axial_hex('Wheel retainer', a, .828*r, sign*.465*h, .066*r, .034*h, m.amber)
    deck('Shielded processor vault', .804, 0, .585*h, m.dark)
    bay = .685*r if octo else 1.43*r
    for i, a in enumerate(K.angles(facets)):
        K.box_at('Instrument backplane', a, .818*r, 0, bay, .084*r, .559*h, m.gold, bevel=.02*r, segments=2)
        for x in (-.48*bay, .48*bay):
            K.box_at('Card guide', a, .863*r, 0, .043*r, .127*r, .598*h, m.al,
                     bevel=.006*r, segments=1, dx=x)
            for z in (-.21*h, .21*h):
                K.radial_hex('Guide screw', a, .923*r, z, .019*r, .017*r, m.steel, dx=x)
        if i == 0:
            _badge(m, _frame(a, .866*r, .076*h), code, .85*bay, .205*h)
            for j in range(3 if octo else 5):
                K.radial_disc('Bus status lamp', a, .852*r, -.132*h, .042*r, .054*r,
                              m.amber if j == 0 else m.glass, n=10, dx=(j-(1 if octo else 2))*.16*r)
        elif i in ((1, 5) if octo else (1,)):
            for x in ([0] if octo else [-.304*r, .304*r]):
                K.radial_disc('Tracker bezel', a, .842*r, 0, .194*r, .079*r, m.ti, n=20, dx=x)
                K.radial_disc('Lens baffle', a, .918*r, 0, .162*r, .048*r, m.dark, n=20, dx=x)
                K.radial_disc('Star tracker lens', a, .964*r, 0, .119*r, .019*r, m.glass, n=24, dx=x)
        elif i == facets//2:
            f = _frame(a, .86*r, 0)
            _panel('Umbilical receptacle', f, 0, 0, .034*r, .84*bay, .304*h, .083*r, m.dark)
            for x in range(-2, 3):
                for y in (-1, 1):
                    _pin('Gold feedthrough', f, x*.104*bay, y*.06*h, .07*r, .019*r, m.gold, .05*r)
            _corners('Receptacle screw', f, .68*bay, .193*h, .075*r, .023*r, m.steel)
        else:
            K.box_at('Radiator heat spreader', a, .864*r, 0, .742*bay, .046*r, .464*h, m.dark)
            for j in range(7):
                K.box_at('Radiator blade', a, .92*r, (j-3)*.063*h, .699*bay, .096*r,
                         .024*h, m.white, bevel=.002*r, segments=1)
    return dict(archetype='octagonal instrument bus' if octo else 'square micro bus',
                equipment_bays=facets, tracker_optics=2, payload_contact_radius_m=.545*r,
                radiator_banks=4 if octo else 1, data_contacts=10)


# Tank stencil, studs per flange, stringer pitches, welded courses per half,
# main downcomers and the common bulkhead's station as a fraction of height.
_TANKS = {
    'tank_tiny':    ('T100',   12, 10, 1, 1, -.030),
    'tank_s_short': ('T200',   16, 12, 1, 1, -.045),
    'tank_s_long':  ('T800',   16, 16, 3, 1, -.055),
    'tank_m_short': ('M 3',    24, 18, 1, 1, -.030),
    'tank_m_long':  ('M 9',    24, 20, 3, 2, -.055),
    'tank_l_short': ('L 4',    28, 20, 1, 2, -.034),
    'tank_l':       ('L 9',    28, 24, 2, 2, -.050),
    'tank_jumbo':   ('J 15',   32, 24, 4, 2, -.065),
    'cfp-000011':   ('CORE 5', 32, 28, 2, 2, -.048),
    'cfp-000012':   ('LONG 5', 32, 28, 4, 2, -.065),
    'cfp-000025':   ('CORE 6', 36, 32, 2, 3, -.050),
    'cfp-000026':   ('LONG 6', 36, 32, 4, 3, -.065),
}


def _tank_ends(m, r, h, studs):
    """Machined end rings with a proud inner land and recessed bolt track."""
    end = h/2
    seat = end-.184*r
    end_profile = [(.663*r, seat), (.967*r, seat), (.985*r, seat+.018*r),
                   (.985*r, end-.061*r), (r, end-.047*r), (r, end-.026*r),
                   (.989*r, end-.016*r), (.752*r, end-.016*r), (.744*r, end),
                   (.681*r, end), (.663*r, end-.012*r)]
    for sign in (-1, 1):
        K.lathe('Mating land', end_profile if sign > 0 else K.mirror_z(end_profile), m.al, n=64)
        _band('Clamp groove', .988*r, sign*(seat+.062*r), .011*r, .029*r, m.dark)
        _axial_studs('Flange head', studs, .871*r, sign*(end-.016*r), sign, .016*r, m.steel)
        for a in K.angles(4, pi/4):
            K.box_at('Alignment lug', a, .984*r, sign*(seat+.070*r), .115*r, .022*r, .090*r,
                     m.amber, bevel=.005*r, segments=1)
    return seat


def _feed(m, a, r, lo, hi, station_count, insulated):
    """Two radiused elbows turn through the shell bosses. Each clamp has a foot."""
    elbow = [(.927*r+.048*r*sin(t*pi/8), .048*r*(1-cos(t*pi/8))) for t in range(5)]
    path = [K.point(a, x, lo+dz) for x, dz in elbow]
    path.extend(K.point(a, x, hi-dz) for x, dz in reversed(elbow))
    K.pipe('Propellant downcomer' if insulated else 'Vent riser', path,
           (.015 if insulated else .010)*r, m.steel, res=1)
    for z in (lo, hi):
        K.radial_disc('Wall penetration', a, .921*r, z, .053*r, .034*r, m.ti, n=12)
        K.radial_disc('Pipe union', a, .952*r, z, .031*r, .013*r, m.amber, n=8)
    for i in range(station_count):
        z = lo+(hi-lo)*(i+.5)/station_count
        if insulated:
            dz = .391*(hi-lo)/station_count
            K.rod('Foamed feed sleeve', K.point(a, .975*r, z-dz), K.point(a, .975*r, z+dz),
                  .020*r, m.foam, n=10)
        K.box_at('Pipe saddle', a, .957*r, z, .069*r, .078*r, .031*r, m.dark,
                 bevel=.005*r, segments=1)


def _raceway(m, r, a, lo, hi, clips):
    K.box_at('Cable tray', a, .948*r, (lo+hi)/2, .093*r, .049*r, hi-lo, m.dark,
             bevel=.009*r, segments=1)
    K.box_at('Tray lid', a, .974*r, (lo+hi)/2, .071*r, .009*r, hi-lo, m.al, bevel=0)
    for i in range(clips):
        z = lo+(hi-lo)*(i+.5)/clips
        K.box_at('Harness strap', a, .956*r, z, .124*r, .066*r, .024*r, m.ti, bevel=0)
    for z in (lo, hi):
        K.box_at('Breakout box', a, .954*r, z, .162*r, .066*r, .146*r, m.dark,
                 bevel=.012*r, segments=2)
        K.radial_hex('Connector keeper', a, .983*r, z, .030*r, .012*r, m.amber)


def _tank(m, pid, r, h):
    code, studs, ribs, courses, feeds, bulk_fraction = _TANKS[pid]
    bulk = h*bulk_fraction
    seat = _tank_ends(m, r, h, studs)
    # Keep the end caps shallow and recessed. A full spherical head above the
    # stage would visibly overlap the next part when two tanks are stacked.
    head = [(.934*r, seat+.009*r), (.665*r, seat+.022*r),
            (.397*r, seat+.046*r), (.197*r, seat+.056*r), (0, seat+.059*r)]
    K.lathe('Welded Al-Li vessel', K.mirror_z(head)+head, m.al, n=64)
    for sign in (-1, 1):
        K.axial_disc('Centre service pad', 0, 0, sign*(seat+.067*r), .203*r, .038*r, m.ti, n=32)
        K.axial_disc('Drain closure' if sign < 0 else 'Inspection lid', 0, 0,
                     sign*(seat+.097*r), .145*r, .029*r, m.dark, n=24)
        _axial_studs('Lid dog', 8, .171*r, sign*(seat+.086*r), sign, .012*r, m.steel)
        outlets = feeds if sign < 0 else (2 if studs >= 24 else 1)
        for a in K.angles(outlets, radians(35)):
            K.axial_disc('Header seat', a, .438*r, sign*(seat+.052*r), .084*r, .043*r, m.al, n=16)
            K.axial_hex('Purge valve', a, .438*r, sign*(seat+.092*r), .052*r, .045*r, m.brass)
    _ring('LOX thermal jacket', .926*r, .947*r, bulk+.036*r, seat+.001*r, m.foam)
    _band('Common bulkhead web', .965*r, bulk, .042*r, .101*r, m.ti)
    _band('Field joint seal', .969*r, bulk, .009*r, .021*r, m.dark)
    pipe_angles = K.angles(feeds, radians(35))
    vent, tray = radians(-69), radians(-32)
    def clear(a, angle):
        return all(cos(a-b) < cos(angle) for b in pipe_angles+[vent, tray])

    # Lower stringers stop at the common load ring. The insulated forward
    # jacket has blanket joints instead. Omit ribs crossing the service raceways.
    actual_ribs = 0
    for j, a in enumerate(K.angles(ribs, pi/ribs)):
        if not clear(a, .108):
            continue
        actual_ribs += 1
        K.box_at('Hat section longeron', a, .939*r, (bulk-seat-.046*r)/2,
                 .040*r, .029*r, seat+bulk-.048*r, m.ti, bevel=.006*r, segments=1)
        K.radial_hex('Bulkhead web stud', a, .966*r, bulk, .013*r, .011*r, m.steel)
        if j % 2 == 0:
            K.box_at('Blanket taped seam', a, .946*r, (seat+bulk+.05*r)/2,
                     .012*r, .009*r, seat-bulk-.05*r, m.al, bevel=0)
        if studs >= 28 and j % 3 == 0:
            K.box_at('Thrust pick-up plate', a, .946*r, -seat+.119*r, .113*r, .048*r,
                     .239*r, m.al, bevel=.012*r, segments=1)
            K.radial_hex('Pick-up bolt', a, .968*r, -seat+.171*r, .022*r, .013*r, m.steel)
    for i in range(1, courses):
        t = i/courses
        _band('Barrel weld strap', .956*r, -seat+t*(bulk+seat), .025*r, .033*r, m.steel)
        _band('Foam lap', .950*r, bulk+t*(seat-bulk), .008*r, .021*r, m.al)
    if courses >= 3:
        # Long barrels gain a second, broad transport support in each half.
        for z in (-seat+.180*(bulk+seat), seat-.180*(seat-bulk)):
            _band('Transport saddle track', .958*r, z, .029*r, .081*r, m.dark)
            _band('Track crown', .961*r, z, .008*r, .041*r, m.al)
    for a in pipe_angles:
        _feed(m, a, r, -seat+.111*r, bulk+.217*r, courses+1, True)
    _feed(m, vent, r, bulk+.113*r, seat-.123*r, courses+1, False)
    _raceway(m, r, tray, -seat+.133*r, seat-.14*r, 2+courses)
    for a in (radians(88), radians(239))[:1 + (studs >= 24)]:
        _port(m, _frame(a, .948*r, bulk+.42*(seat-bulk)), .117*r, m.brass, 'LOX fill')
    _port(m, _frame(radians(-108), .949*r, -seat+.36*(seat+bulk)), .115*r, m.amber, 'Fuel fill')
    # Roll reference blocks live on the jacket, clear of access fittings.
    for a in K.angles(4):
        if not clear(a, .18):
            continue
        for i in range(1 if courses == 1 else 2):
            top = seat-(.055+i*.084)*r
            K.arc_solid('Roll datum', [(.94*r, top-.059*r), (.953*r, top-.059*r),
                        (.953*r, top), (.94*r, top)], a-.13, a+.13, 5, m.dark if not i else m.amber)
    _badge(m, _frame(0., .949*r, bulk+.589*(seat-bulk)), code, .465*r, .157*r)
    _badge(m, _frame(pi, .949*r, bulk+.311*(seat-bulk)), 'LOX', .301*r, .112*r)
    return dict(archetype='common-bulkhead cylindrical stage', barrel_code=code,
                common_bulkhead_z_m=bulk, end_ring_inset_m=h/2-seat,
                flange_studs_each=studs, welded_courses_each=courses, aft_stringers=actual_ribs,
                insulated_feed_azimuth_deg=[35+i*360/feeds for i in range(feeds)],
                vent_azimuth_deg=-69, cable_tray_azimuth_deg=-32)


def _service_tank(m, pid, r, h):
    cluster = pid == 'rcs_tank'
    seat = _tank_ends(m, r, h, 16)
    for sign in (-1, 1):
        K.axial_disc('Manifold bulkhead', 0, 0, sign*seat, .925*r, .044*r, m.al, n=48)
        K.axial_disc('Equaliser cover', 0, 0, sign*(seat+.045*r), .339*r, .058*r, m.dark, n=32)
        K.axial_hex('Fill and drain', 0, 0, sign*(seat+.106*r), .119*r, .083*r, m.amber)
        _axial_studs('Manifold stud', 8, .273*r, sign*(seat+.074*r), sign, .027*r, m.steel)
        for a in K.angles(4, pi/4):
            K.axial_disc('Supply trunk', a, .500*r, sign*(seat+.055*r), .079*r, .085*r, m.ti, n=12)
            K.axial_hex('Isolation valve', a, .500*r, sign*(seat+.105*r), .057*r, .036*r, m.steel)
    stations = 4 if cluster else 8
    for i, a in enumerate(K.angles(stations, pi/stations)):
        K.box_at('Service cage rail', a, .875*r, 0, .094*r, .123*r, 2*seat,
                 m.ti, bevel=.014*r, segments=1)
        for sign in (-1, 1):
            K.box_at('Rail socket', a, .883*r, sign*(seat-.071*r), .166*r, .151*r, .134*r,
                     m.dark, bevel=.012*r, segments=1)
            K.radial_hex('Socket pin', a, .953*r, sign*(seat-.071*r), .039*r, .022*r, m.steel)
        if not cluster:
            # Tangency to the outside of the vessel leaves a clear inspection gap.
            z = .925*seat*(-1 if i % 2 else 1)
            K.rod('Diagonal tie', K.point(a, .906*r, z), K.point(a+pi/4, .906*r, -z),
                  .022*r, m.steel, n=10)
    count = 4 if cluster else 1
    offset, br = (.519*r, .335*r) if cluster else (0., .751*r)
    cap = .853*seat
    if cluster:
        K.rod('Central distribution header', (0, 0, -seat), (0, 0, seat), .146*r, m.ti, n=16)
    for a in K.angles(count):
        x, y, _ = K.point(a, offset, 0)
        dome = [(br, cap-.579*br), (.971*br, cap-.44*br), (.876*br, cap-.311*br),
                (.693*br, cap-.165*br), (.410*br, cap-.052*br), (.183*br, cap), (0, cap)]
        K.lathe('Wrapped pressure bottle', K.mirror_z(dome)+dome,
                m.carbon if cluster else m.gold, n=28 if cluster else 48, loc=(x, y, 0))
        for sign in (-1, 1):
            neck = sign*(seat+cap)*.5
            K.axial_disc('Bottle neck', a, offset, neck, .205*br, seat-cap+.042*r, m.steel, n=12)
            K.axial_hex('Valve nut', a, offset, sign*cap, .31*br, .116*br, m.amber)
            K.lathe('Bottle strap', K.ring_profile(.994*br, 1.043*br, -.053*br, .053*br),
                    m.al, n=28 if cluster else 48, loc=(x, y, sign*.408*seat))
            if cluster:
                K.rod('Feed branch', (0, 0, neck), (x, y, neck), .031*r, m.steel, n=10)
                K.rod('Bottle restraint', (0, 0, sign*.408*seat), (x, y, sign*.408*seat),
                      .062*r, m.dark, n=8)
        if not cluster:
            K.lathe('Pressure vessel belly belt', K.ring_profile(.988*br, 1.041*br, -.135*seat, .135*seat),
                    m.al, n=48)
            for b in K.angles(4):
                _port(m, _frame(b, .782*r, 0), .103*r, m.amber, 'Service')
        else:
            K.radial_disc('Pressure sender', a, .835*r, -.13*seat, .074*r, .065*r, m.gold, n=12)
    # A circumferential hoop bears the front service panel and transfers the
    # loads to the vertical rails instead of suspending it between the bottles.
    _band('Cage cross tie', .927*r, .231*seat, .046*r, .071*r, m.ti)
    _badge(m, _frame(0., .926*r, .231*seat), 'RCS 4' if cluster else 'SERV', .512*r, .162*r)
    return dict(archetype='four-bottle service rack' if cluster else 'insulated service reservoir',
                bottle_count=count, bottle_diameter_m=2*br, bottle_axis_offset_m=offset,
                support_rails=stations, flange_studs_each=16)


# Label, straight fraction after the aft shoe, Haack-series shape coefficient,
# panel pitches, split petals (zero = fixed nose), access doors, inner hoops.
_SHELLS = {
    'nose_cone_s': ('NC 06', .025, 0.,  6, 0, 1, 2),
    'nose_cone':   ('NC 12', .062, 0.,  8, 0, 1, 3),
    'nose_cone_xl':('NC 37', .102, 0., 12, 0, 2, 3),
    'cfp-000018':  ('N 5',   .145, 0., 12, 0, 3, 4),
    'cfp-000032':  ('N 6',   .095, 1/3, 16, 0, 4, 4),
    'cfp-000017':  ('F 5',   .546, 0.,  8, 2, 2, 3),
    'cfp-000031':  ('F 6',   .615, 1/3, 12, 4, 4, 4),
}


def _inspection(m, frame, s):
    _panel('Door flange', frame, 0, 0, -.012*s, .327*s, .361*s, .049*s, m.al)
    _panel('Access gasket', frame, 0, 0, .015*s, .284*s, .306*s, .013*s, m.dark)
    _panel('Removable panel', frame, 0, 0, .021*s, .267*s, .29*s, .013*s, m.white)
    _corners('Quarter turn stud', frame, .292*s, .318*s, .011*s, .010*s, m.steel)
    _panel('Pressure vent', frame, 0, .035*s, .029*s, .181*s, .106*s, .008*s, m.dark)
    for i in range(3):
        louvre = K.box_centered('Vent lip', .156*s, .013*s, .014*s, m.ti, bevel=0)
        K.place(louvre, frame, 0, (.013+i*.029)*s, .037*s)
    _panel('Latch witness', frame, 0, -.086*s, .03*s, .089*s, .021*s, .012*s, m.amber)


def _hinges(m, r, base, petal, angle):
    for a in (angle-.203, angle+.203):
        K.box_at(f'Petal {petal} hinge foot', a, .949*r, base+.175*r,
                 .123*r, .056*r, .164*r, m.ti, bevel=.011*r, segments=2)
        for side in (-1, 1):
            K.box_at('Fork lug', a, .956*r, base+.183*r, .029*r, .063*r, .096*r, m.al,
                     bevel=.009*r, segments=1, dx=side*.049*r)
        K.rod('Hinge axle', K.radial_pos(a, .964*r, base+.179*r, -.079*r),
              K.radial_pos(a, .964*r, base+.179*r, .079*r), .019*r, m.steel, n=12)
        K.radial_hex('Hinge retainer', a, .973*r, base+.233*r, .017*r, .011*r, m.amber)
    for a in (angle-.406, angle+.406):
        K.box_at('Ejector seat', a, .951*r, base+.141*r, .071*r, .064*r, .065*r, m.al,
                 bevel=.008*r, segments=1)
        K.rod('Push-off cylinder', K.point(a, .964*r, base+.147*r),
              K.point(a, .964*r, base+.261*r), .023*r, m.dark, n=12)
        K.rod('Push-off piston', K.point(a, .964*r, base+.254*r),
              K.point(a, .956*r, base+.310*r), .013*r, m.steel, n=10)
        K.box_at('Piston clevis', a, .948*r, base+.309*r, .069*r, .046*r, .043*r,
                 m.amber, bevel=.006*r, segments=1)


def _shell(m, pid, r, h):
    code, straight, shape, panels, petals, doors, hoops = _SHELLS[pid]
    sectors = petals or 1
    gap = .004 if petals else 0.
    n = 64 if r < 2 else 80
    base, tip = -h/2, h/2
    shoe = base+.177*r
    shoulder = shoe+(tip-shoe)*straight
    barrel = .937*r
    wall = min(.034*r, .060)
    cap_base = shoulder+(tip-shoulder)*(.930 if r < .5 else .955)
    # A finite bearing land carries the axial load; leave a genuine open bore.
    K.lathe('Machined aft shoe', [(.849*r, base), (.881*r, base), (.89*r, base+.012*r),
            (.985*r, base+.012*r), (r, base+.026*r), (r, base+.049*r),
            (.97*r, base+.063*r), (.97*r, base+.122*r), (.951*r, shoe),
            (.866*r, shoe), (.849*r, shoe-.016*r)], m.al, n=n)
    _band('Shear key channel', .974*r, base+.093*r, .010*r, .019*r, m.dark, n)
    _axial_studs('Face bolt', 2*panels, .931*r, base+.012*r, -1, .013*r, m.steel)
    for a in K.angles(2*panels, pi/(2*panels)):
        K.radial_hex('Skirt fastener', a, .971*r, base+.092*r, .014*r, .011*r, m.steel)

    def radius(z):
        if z <= shoulder:
            return barrel
        theta = acos(min(1., 2*(z-shoulder)/(tip-shoulder)-1))
        return barrel*sqrt(max(0., (theta-sin(theta)*cos(theta)+shape*sin(theta)**3)/pi))

    def surface(a, z):
        dz = .001*r
        slope = (radius(z+dz)-radius(z-dz))/(2*dz)
        return _frame(a, radius(z), z, slope)

    def shroud(name, profile, mat):
        if not petals:
            return [K.lathe(name, profile, mat, n=n)]
        return [K.arc_solid(f'Petal {i+1} {name}', profile, a+gap/2, a+2*pi/petals-gap/2,
                            n//petals, mat) for i, a in enumerate(K.angles(petals))]

    # Sample more closely at the tip. Each closed petal has inner and outer
    # skins, a basal return and longitudinal end walls, not a paper-thin cone.
    steps = 15 if r < .5 else 20
    arc = acos(1-2*(cap_base-shoulder)/(tip-shoulder))
    stations = [shoe-.012*r] + [shoulder+(tip-shoulder)*.5*(1-cos(arc*i/steps))
                                  for i in range(steps+1)]
    outer = [(radius(z), z) for z in stations]
    section = outer+[(x-wall, z) for x, z in reversed(outer)]
    for obj in shroud('Sandwich shell', section, m.white):
        obj.data.materials.append(m.gold if petals else m.dark)
        for face in obj.data.polygons:
            if face.normal.xy.dot(face.center.xy) < -.0001:
                face.material_index = 1
    cap = [(radius(cap_base), cap_base)]
    for t in (.16, .34, .52, .69, .82, .93, .98):
        z = cap_base+(tip-cap_base)*t
        cap.append((radius(z), z))
    K.lathe('Removable titanium tip', [(0, cap_base-.003*r), (cap[0][0]*.98, cap_base-.003*r)]
            + cap + [(.015*r, tip), (0, tip)], m.ti, n=40)
    for i in range(hoops):
        z = shoe+(.044+.112*i)*(tip-shoe)
        x = radius(z)-wall
        shroud('Inner load hoop', [(x-.052*r, z-.014*r), (x+.021*r, z-.014*r),
                (x+.021*r, z+.013*r), (x-.022*r, z+.013*r),
                (x-.022*r, z-.003*r), (x-.052*r, z-.003*r)], m.al)
    # Reinforce the small end of the bore with tapered meridional gussets.
    for a in K.angles(panels, pi/panels):
        end = shoe+.215*r
        x = radius(end)-wall
        K.arc_solid('Aft gusset', [(.862*r, shoe-.003*r), (barrel-wall+.009*r, shoe-.003*r),
                    (x+.005*r, end), (x-.014*r, end)], a-.012, a+.012, 1, m.ti)
    # Vertical seams, lightning diverters and raised frangible-joint covers
    # follow the same mould line, including the turn from barrel to ogive.
    for i, a in enumerate(K.angles(panels)):
        split = petals and i % (panels//petals) == 0
        width, lift = (.021, .009) if split else (.0043, .0027)
        edge = [(x+lift*r, z) for x, z in outer] + [(x-.006*r, z) for x, z in reversed(outer)]
        K.arc_solid('Separation cover' if split else 'Bonded conductor' if i % 2 else 'Shell joint',
                    edge, a-width, a+width, 1, m.ti if split else m.brass if i % 2 else m.al)
        if split:
            for t in (.12, .39, .66, .92):
                z = shoe+t*(shoulder-shoe)
                K.radial_hex('Captive joint screw', a, barrel+.008*r, z, .013*r, .010*r, m.steel)
    for z in (shoulder, shoulder+.40*(tip-shoulder), cap_base-.022*r):
        lo, hi = z-.006*r, z+.006*r
        shroud('Skin scarf', [(radius(lo)-.014*r, lo), (radius(lo)+.003*r, lo),
                (radius(hi)+.003*r, hi), (radius(hi)-.014*r, hi)], m.ti)
    if petals:
        for i, a in enumerate(K.angles(petals, pi/petals)):
            _hinges(m, r, base, i+1, a)
            K.arc_solid('Blanket keeper', [(barrel-wall-.027*r, shoe), (barrel-wall+.004*r, shoe),
                        (barrel-wall+.004*r, shoulder), (barrel-wall-.027*r, shoulder)],
                        a-.022, a+.022, 2, m.ti)
    else:
        for a in K.angles(4, pi/4):
            K.box_at('Lifting ear', a, .952*r, base+.166*r, .107*r, .052*r, .126*r,
                     m.ti, bevel=.008*r, segments=1)
            K.rod('Handling pin', K.radial_pos(a, .967*r, base+.193*r, -.069*r),
                  K.radial_pos(a, .967*r, base+.193*r, .069*r), .016*r, m.steel, n=10)
        if r >= 2:
            _raceway(m, r, -.44, shoe+.112*r, shoulder+.10*(tip-shoulder), 3)
    for a in K.angles(doors, pi/doors if doors > 1 else radians(72)):
        z = shoe+(.30 if petals else .148)*(tip-shoe)
        _inspection(m, surface(a, z), r)
        _port(m, surface(a+.326, z-.062*r), .063*r, m.brass, 'Purge')
    for a in K.angles(4 if r >= 1. else 2, pi/6):
        _port(m, surface(a, shoulder+.529*(tip-shoulder)), .032*r, m.ti, 'Static tap')
    label_angle = pi/8 if petals else -.075
    _badge(m, surface(label_angle, shoe+(.157 if petals else .230)*(tip-shoe)), code, .412*r, .143*r)
    return dict(archetype='split payload shroud' if petals else 'hollow aerodynamic nose',
                pose='closed' if petals else 'fixed', petals=petals, hinge_pairs=petals,
                retaining_ring_height_m=shoe-base, wall_thickness_m=wall, inner_hoops=hoops,
                shoulder_z_m=shoulder, haack_coefficient=shape, access_doors=doors,
                seam_gap_rad=gap, outer_profile_r_z_m=[(round(x, 6), round(z, 6)) for x, z in outer+cap[1:]]
                + [(.015*r, tip)])


def _surface_frame(side, x, y, z):
    return K.frame_at(Vector((side*x, y, z)), Vector((0, 0, -1)),
                      Vector((0, side, 0)), Vector((side, 0, 0)))


def _strake(m, w, d, h):
    # A full-length shoe, swept chine and short clipped tip distinguish this
    # fixed strake from the existing four trapezoidal control surfaces.
    root = -d/2
    _box('Strake body shoe', (0, root+.043*d, 0), (w, .058*d, .916*h), m.al, .037*w, 2)
    for side in (-1, 1):
        _box('Fuselage contact runner', (side*.426*w, root+.010*d, 0),
             (.123*w, .020*d, .886*h), m.ti, .009*w)
        for i in range(8):
            x, z = side*.233*w, (i-3.5)*.117*h
            K.rod('Anchor boss', (x, root+.016*d, z), (x, root+.008*d, z),
                  .099*w, m.dark, n=12, chamfer=.005*w)
            K.rod('Recessed anchor', (x, root+.009*d, z), (x, root+.002*d, z),
                  .065*w, m.steel, n=6, chamfer=.004*w)
    _box('Bond line isolator', (0, root+.068*d, 0), (.944*w, .019*d, .932*h), m.carbon, .009*w)
    _box('Spar socket', (0, root+.096*d, 0), (.823*w, .062*d, .951*h), m.ti, .034*w, 2)
    # Closed bi-convex sections with a small finite trailing edge. The painted
    # boundaries and wear caps are face assignments, not overlapping decals.
    section = [(0,.076), (.006,.295), (.018,.516), (.042,.694), (.10,.855), (.221,.991),
               (.306,1.), (.525,.857), (.671,.66), (.679,.645), (.908,.227), (1.,.058)]
    loop = [(q,t,1) for q,t in section]+[(q,t,-1) for q,t in reversed(section)]
    stations = [0.,.017,.032,.068,.131,.135,.22,.31,.398,.402,.49,.56,.61,.674,.678,
                .74,.78,.83,.834,.86,.886,.90,.926,.952,.98,1.]
    verts, faces, paint = [], [], []
    slots = [m.white, m.dark, m.amber, m.ti, m.carbon, m.hot]
    for s in stations:
        leading = h*(.5-1.14*s+.336*s*s)
        trailing = h*(-.5+.041*s)
        y = root+d*(.101+.899*s)
        for q, t, side in loop:
            verts.append((side*w*.362*t*(1-.712*s), y, leading-q*(leading-trailing)))
    n = len(loop)
    for i, (s, end) in enumerate(zip(stations, stations[1:])):
        for j in range(n):
            a = i*n+j
            b = i*n+(j+1)%n
            faces.append((a, b, b+n, a+n))
            q = (loop[j][0]+loop[(j+1)%n][0])*.5
            tone = m.white
            if q < .042 or q > .908:
                tone = m.ti
            if q < .006:
                tone = m.hot
            if .671 < q < .679 or end-s < .006:
                tone = m.dark
            if s < .032 or s >= .952:
                tone = m.carbon
            if (.86 <= s < .886 or .90 <= s < .926) and .018 <= q <= .908:
                tone = m.amber
            if s >= .98:
                tone = m.ti
            paint.append(slots.index(tone))
    faces.extend([tuple(range(n)), tuple(range(len(verts)-n, len(verts)))])
    body = K.mesh_obj('Double swept strake skin', verts, faces, slots[0], smooth=True, sharp=.46)
    for mat in slots[1:]:
        body.data.materials.append(mat)
    for poly, material in zip(body.data.polygons, paint+[1, 3]):
        poly.material_index = material
    for side in (-1, 1):
        for i in range(14):
            z = h*(i/13-.5)*.88
            y = root+.099*d
            K.rod('Countersunk seat', (side*.401*w, y, z), (side*.425*w, y, z),
                  .088*w, m.dark, n=12, chamfer=.004*w)
            K.rod('Shoe tie bolt', (side*.422*w, y, z), (side*.461*w, y, z),
                  .057*w, m.steel, n=6, chamfer=.005*w)
        for z in (-.32*h, -.16*h, .32*h):
            _box('Shear strap', (side*.298*w, root+.155*d, z),
                 (.138*w, .107*d, .04*h), m.al, .017*w, 2)
            for dz in (-.011*h, .011*h):
                K.rod('Strap rivet', (side*.359*w, root+.18*d, z+dz),
                      (side*.391*w, root+.18*d, z+dz), .043*w, m.steel, n=8)
        frame = _surface_frame(side, .359*w, root+.211*d, .077*h)
        _panel('Spar inspection doubler', frame, 0, 0, -.06*w, .218*h, .158*d, .188*w, m.ti)
        _corners('Inspection stud', frame, .197*h, .125*d, .032*w, .046*w, m.steel)
        _badge(m, frame @ Matrix.Translation((0, 0, .039*w)), 'ST 25', .154*h, .106*d)
    return dict(archetype='fixed double-swept strake', root_axis='-Y', span_axis='+Y',
                thickness_axis='X', root_chord_m=h, tip_chord_m=.155*h,
                exposed_span_m=.899*d, shoe_tie_bolts=28, recessed_anchors=16)


def _grid(m, pid, w, d, h):
    heavy = pid == 'cfp-000033'
    columns, rows, code = (9, 7, 'GF 6') if heavy else (7, 6, 'GF 5')
    root, tip = -d/2, d/2
    y0, y1 = root+.188*d, tip-.034*d
    z0, z1 = -.449*h, .438*h
    pitch_y, pitch_z = (y1-y0)/columns, (z1-z0)/rows
    _box('Forged anchor', (0, root+.025*d, 0), (w, .05*d, .77*h), m.al, .043*w, 2)
    _box('Anchor stiffener', (0, root+.054*d, 0), (.56*w, .022*d, .71*h), m.ti, .024*w, 2)
    for side in (-1, 1):
        for i in range(4):
            x, z = side*.39*w, (i-1.5)*.212*h
            K.rod('Hard point washer', (x, root+.049*d, z), (x, root+.055*d, z),
                  .069*w, m.dark, n=12)
            K.rod('Anchor fastener', (x, root+.054*d, z), (x, root+.062*d, z),
                  .044*w, m.steel, n=6)
    # The free flow area is genuinely open in X, including the corner bays.
    # A heat-treated leading guard and a thinner aft rail close the perimeter.
    ym = (root+.159*d+tip)/2
    _box('Leading spar', (0, ym, .460*h), (.567*w, .841*d, .05*h), m.ti, .034*w, 2)
    _box('Thermal leading edge', (0, ym, .4915*h), (.574*w, .841*d, .017*h), m.hot, .02*w, 2)
    _box('Trailing spar', (0, ym, -.474*h), (.51*w, .841*d, .052*h), m.ti, .026*w, 2)
    _box('Root beam', (0, root+.173*d, -.006*h), (.567*w, .032*d, .894*h), m.ti, .028*w, 2)
    _box('Tip beam', (0, tip-.0175*d, -.006*h), (.497*w, .035*d, .894*h), m.ti, .036*w, 2)
    rib = .046*w
    for i in range(1, columns):
        y = y0+pitch_y*i
        _box('Chordwise vane', (0, y, (z0+z1)/2), (.408*w, rib, z1-z0), m.ti, rib*.20)
        for s in (-1, 1):
            _box('Hot wall fillet', (0, y, (z1-.035*h if s > 0 else z0+.035*h)),
                 (.419*w, rib*1.46, .075*h), m.hot, rib*.18)
    for i in range(1, rows):
        z = z0+pitch_z*i
        _box('Spanwise vane', (0, (y0+y1)/2, z), (.403*w, y1-y0, rib), m.ti, rib*.20)
    for z, direction in ((z0, 1), (z1, -1)):
        for i in range(2 if heavy else 1):
            K.rod('Corner shear tie', (0, y0+i*pitch_y, z+direction*pitch_z),
                  (0, y0+(i+1)*pitch_y, z), .039*w, m.ti, n=10)
        for y in (y0, y1):
            _box('Frame corner gusset', (0, y, z), (.599*w, .062*d, .083*h), m.al, .048*w, 2)
    for side in (-1, 1):
        for i in range(columns):
            y = y0+pitch_y*(i+.5)
            for z, x in ((.46*h, .282*w), (-.473*h, .253*w)):
                K.rod('Rail lock', (side*x, y, z), (side*(x+.021*w), y, z),
                      .032*w, m.steel, n=6, chamfer=.003*w)
        for i in range(2 if heavy else 1):
            _box('Tip band', (side*.248*w, tip-.0175*d, (.266-.080*i)*h),
                 (.008*w, .030*d, .046*h), m.amber, .002*w)
    # Root bearings carry the shaft; a separate pair of yokes joins it to the
    # moving panel. The accessible servo sits beside (not on) the hinge axis.
    hx, hy = .055*w, root+.113*d
    K.rod('Hinge shaft', (hx, hy, -.366*h), (hx, hy, .366*h), .076*w, m.steel, n=20)
    for side in (-1, 1):
        z = side*.255*h
        _box('Bearing pedestal', (hx, root+.081*d, z), (.36*w, .101*d, .084*h), m.dark, .029*w, 2)
        K.rod('Bearing sleeve', (hx, hy, z-.059*h), (hx, hy, z+.059*h), .148*w, m.al, n=20)
        _box('Driven yoke', (hx, root+.140*d, side*.155*h),
             (.236*w, .078*d, .073*h), m.ti, .026*w, 2)
        K.rod('Hinge journal', (hx, hy, side*.123*h), (hx, hy, side*.19*h), .137*w, m.dark, n=16)
        K.rod('Locknut', (hx, hy, side*.35*h), (hx, hy, side*.378*h), .106*w, m.amber, n=6)
        K.rod('Hinge safety pin', (hx-.143*w, hy, side*.366*h), (hx+.126*w, hy, side*.366*h),
              .021*w, m.steel, n=10)
        eye = Matrix.Translation((hx+.14*w, hy+.047*w, side*.366*h)) @ Matrix.Rotation(pi/2, 4, 'Y')
        K.lathe_at('Safety pin pull eye', K.ring_profile(.038*w, .062*w, -.021*w, .021*w),
                   m.amber, eye, n=16)
        for z_cap in (z-.058*h, z+.058*h):
            K.rod('Journal dirt seal', (hx, hy, z_cap-.005*h), (hx, hy, z_cap+.005*h),
                  .152*w, m.dark, n=16)
    ax, ay = -.267*w, root+.089*d
    K.rod('Servo motor', (ax, ay, -.167*h), (ax, ay, .216*h), .123*w, m.dark, n=24)
    for k in range(5):
        z = (.048*k-.053)*h
        K.rod('Servo fin', (ax, ay, z), (ax, ay, z+.011*h), .141*w, m.ti, n=16)
    for z in (-.109*h, .186*h):
        _box('Servo cradle', (ax, root+.066*d, z), (.304*w, .059*d, .04*h), m.al, .012*w)
    _box('Reduction gear', (ax, ay, -.221*h), (.285*w, .055*d, .120*h), m.dark, .043*w, 2)
    gear_face = _surface_frame(-1, .408*w, ay, -.221*h)
    _port(m, gear_face, .126*w, m.amber, 'Gear inspection')
    K.rod('Gear output', (ax, ay, -.248*h), (ax, ay, -.335*h), .119*w, m.steel, n=16)
    # Both rod end pins lie in the same crank plane; all four ends seat in a lug.
    z = -.334*h
    crank = (ax-.056*w, ay+.036*d, z)
    lever = (hx+.021*w, root+.148*d, z)
    K.rod('Servo crank', (ax, ay, z), crank, .057*w, m.ti, n=12)
    K.rod('Control horn', (hx, hy, z), lever, .057*w, m.ti, n=12)
    K.rod('Pushrod', crank, lever, .029*w, m.steel, n=12)
    for x, y, z in (crank, lever):
        K.rod('Rod end', (x, y, z-.019*h), (x, y, z+.019*h), .062*w, m.amber, n=12)
        K.rod('Link pin', (x, y, z-.023*h), (x, y, z+.023*h), .027*w, m.steel, n=10)
    _box('Harness receptacle', (ax, root+.063*d, .316*h), (.224*w, .037*d, .080*h), m.dark, .019*w)
    K.pipe_smooth('Servo harness', [(ax, ay, .202*h), (ax, ay, .239*h),
                  (ax-.098*w, ay, .268*h), (ax, root+.076*d, .315*h)], .023*w, m.steel, res=1, samples=4)
    plate = _surface_frame(1, .295*w, root+.173*d, 0)
    _panel('Grid identification boss', plate, 0, 0, -.008*w, .272*h, .060*d, .069*w, m.al)
    _badge(m, plate @ Matrix.Translation((0, 0, .027*w)), code, .243*h, .046*d)
    return dict(archetype='articulated lattice fin', pose='deployed', root_axis='-Y',
                span_axis='+Y', thickness_axis='X', lattice_cells=[columns, rows], rib_thickness_m=rib,
                hinge_axis='Z', hinge_center_m=[hx, hy, 0.], hinge_bearings=2,
                servo_axis_m=[ax, ay, 0.], link_pins_m=[crank, lever], mounting_studs=8)


def build(pid, size):
    """Populate the current EDIT collection and return static mechanism data."""
    w, d, h = map(float, size)
    if not all(isfinite(v) and v > 0 for v in (w, d, h)):
        raise ValueError(f'{pid}: expected positive finite dimensions, got {size}')
    m = _palette()
    if pid == 'cfp-000007':
        return _strake(m, w, d, h)
    if pid in ('cfp-000019', 'cfp-000033'):
        return _grid(m, pid, w, d, h)
    if abs(w-d) > 1e-6:
        raise ValueError(f'{pid}: expected equal X/Y extents, got {size}')
    r = w/2
    if pid in ('pod_mk1', 'pod_mk3'):
        return _capsule(m, pid, r, h)
    if pid == 'lander_can':
        return _lander(m, r, h)
    if pid in ('probe_octo', 'probe_mini'):
        return _probe(m, pid, r, h)
    if pid in _TANKS:
        return _tank(m, pid, r, h)
    if pid in ('tank_mono', 'rcs_tank'):
        return _service_tank(m, pid, r, h)
    if pid in _SHELLS:
        return _shell(m, pid, r, h)
    raise KeyError(f'Unsupported hull: {pid}')
