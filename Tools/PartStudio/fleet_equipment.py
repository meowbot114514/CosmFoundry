"""MB electrical, docking and mission hardware for the fleet builder.

Call after K.init_scene(), K.init_materials() and K.start_group(pid). All
coordinates here are metres in the centred part frame; no export side effects.
"""
from math import atan2, cos, hypot, isfinite, pi, sin
from types import SimpleNamespace

from mathutils import Matrix, Vector

import cf25r_kit as K


RESERVED_SIZE = {}


def _palette():
    names = dict(al='AlLithium2195', dark='AlAnodized7075', steel='Steel17-7',
                 ti='Titanium6Al4V', amber='AmberAnodized', white='CeramicWhite',
                 black='Carbon', glass='SapphireGlass', copper='CopperBraid',
                 gold='GoldMLI', hot='HeatTintedInconel', alloy='Inconel718',
                 brass='Brass', red='SafetyRed')
    return SimpleNamespace(**{key: K.materials['MB.'+name] for key, name in names.items()})


def _box(name, pos, dims, mat, bevel=0., seg=1):
    obj = K.box_centered(name, *dims, mat, bevel=bevel, segments=seg)
    obj.location = pos
    return obj


def _ring(name, ri, ro, lo, hi, mat, n=64, bevel=0.):
    profile = (K.ring_profile(ri, ro, lo, hi, bevel) if bevel else
               [(ri, lo), (ro, lo), (ro, hi), (ri, hi)])
    return K.lathe(name, profile, mat, n=n)


def _face(pos, normal, up=(0, 0, 1)):
    z = Vector(normal).normalized()
    x = Vector(up).cross(z).normalized()
    return K.frame_at(Vector(pos), x, z.cross(x), z)


def _pin(name, frame, x, y, z, r, depth, mat, n=6):
    return K.lathe_at(name, [(0, 0), (r, 0), (r, depth), (0, depth)], mat,
                      frame @ Matrix.Translation((x, y, z)), n=n)


def _plate(name, frame, x, y, z, w, h, d, mat, rounding=.12):
    return K.place(K.rounded_rect_prism(name, w, h, d, rounding*min(w, h), mat, corner_seg=3),
                   frame, x, y, z)


def _id(m, frame, code, w, h):
    _plate('Identification plaque', frame, 0, 0, -.044*h, w, h, .19*h, m.dark)
    _plate('Index stripe', frame, -.422*w, 0, .057*h, .045*w, .72*h, .023*h, m.amber)
    K.local_text(code, frame, .022*w, 0, .055*h, min(.87*h, 1.13*w/len(code)), m.white,
                 extrude=.008*h)
    _pin('ID screw', frame, .441*w, 0, .043*h, .044*h, .032*h, m.steel)


def _beam(name, p, q, width, depth, mat):
    p, q = Vector(p), Vector(q)
    v = q-p
    obj = _box(name, (p+q)/2, (width, depth, v.length), mat, min(width, depth)*.15)
    obj.rotation_euler = v.to_track_quat('Z', 'Y').to_euler()
    return obj


# Bank arrangement, individual string matrix, catalogue label.
_SOLAR = {'solar_s': (1, 1, 6, 6, 'OX 1'), 'solar_l': (2, 2, 5, 5, 'OX 4'),
          'solar_xl': (4, 2, 4, 8, 'OX 8')}


def _cell_bank(m, index, x, y, width, length, h, nx, ny):
    """Clip the corners of each covered cell. Group disjoint closed prisms by
    serviceable bank so a large wing doesn't need hundreds of edit objects."""
    dx, dy = width/nx, length/ny
    vx, vy = .469*dx, .463*dy
    clip = .108*min(dx, dy)
    outline = ((-vx+clip, -vy), (vx-clip, -vy), (vx, -vy+clip), (vx, vy-clip),
               (vx-clip, vy), (-vx+clip, vy), (-vx, vy-clip), (-vx, -vy+clip))
    verts, faces = [], []
    for i in range(nx):
        cx = x+dx*(i+.5-nx/2)
        for j in range(ny):
            cy = y+dy*(j+.5-ny/2)
            start = len(verts)
            verts.extend((cx+u, cy+v, z*h) for z in (.265, .388) for u,v in outline)
            faces.extend((tuple(range(start+7, start-1, -1)), tuple(range(start+8, start+16))))
            for k in range(8):
                a, b = start+k, start+(k+1)%8
                faces.append((a, b, b+8, a+8))
        for offset in (-.20, .20):
            _box('Silver current ribbon', (cx+offset*dx, y, .394*h),
                 (.015*dx, length, .014*h), m.steel)
    K.mesh_obj(f'Bank {index} sapphire laminate', verts, faces, m.glass)
    for side in (-1, 1):
        _box('Copper busbar', (x, y+side*length/2, .394*h), (width, .032*dy, .017*h), m.copper)
    for j in range(ny):
        cy = y+dy*(j+.5-ny/2)
        for offset in (-.295, -.105, .105, .295):
            _box('Collector finger', (x, cy+offset*dy, .389*h),
                 (width-.06*dx, .006*dy, .005*h), m.dark)


def _solar(m, pid, w, d, h):
    cols, rows, nx, ny, code = _SOLAR[pid]
    rail = min(.045*w, .036)
    px, py = (w-rail)/cols, (d-rail)/rows
    # Shallow channel sections encircle each bank. The proud rails define the
    # glass protection plane; the installation foot is on the opposite side.
    for j in range(rows+1):
        y = (j-rows/2)*py
        _box('Transverse extrusion', (0, y, .254*h), (w, rail, .364*h), m.al, rail*.10, 2)
        _box('Thermal break', (0, y, .061*h), (.992*w, .72*rail, .077*h), m.black, rail*.035)
    for i in range(cols+1):
        x = (i-cols/2)*px
        for j in range(rows):
            y = (j+.5-rows/2)*py
            _box('Longitudinal extrusion', (x, y, .266*h), (rail, py-rail+.001, .388*h), m.al, rail*.09, 2)
            _box('Edge gasket', (x, y, .061*h), (.72*rail, py, .077*h), m.black, rail*.035)
            for k in range(4):
                K.axial_hex('Rail tie', 0., 0., .476*h, .134*rail, .033*h, m.steel).location.xy = (
                    x, y+(k-1.5)*.213*py)
    for i in range(cols):
        for j in range(rows):
            x, y = (i+.5-cols/2)*px, (j+.5-rows/2)*py
            _box('Bank carrier', (x, y, .157*h), (px-.91*rail, py-.91*rail, .238*h), m.dark, rail*.08)
            _box('Rear thermal foil', (x, y, .015*h), (px-.85*rail, py-.85*rail, .058*h), m.white, rail*.06)
            _cell_bank(m, j*cols+i+1, x, y, px-1.34*rail, py-1.34*rail, h, nx, ny)
            for side in (-1, 1):
                bx, by = .455*px, .455*py
                brace = _box('Backing diagonal', (x, y, -.057*h),
                             (2*hypot(bx, by), .58*rail, .107*h), m.al, rail*.058)
                brace.rotation_euler.z = side*atan2(by, bx)
            _box('Rear junction', (x, y, -.109*h), (.215*px, .156*py, .163*h), m.dark, .16*rail, 2)
            for side in (-1, 1):
                _box('Diode access', (x+side*.050*px, y, -.188*h),
                     (.061*px, .101*py, .032*h), m.amber, .033*rail)
                for v in (-1, 1):
                    K.rod('Diagonal tie', (x+side*.39*px, y+v*.39*py, -.092*h),
                          (x+side*.39*px, y+v*.39*py, -.139*h), .17*rail, m.steel, n=6)
    # Retaining blocks and engagement keys protect all four exposed corners.
    for sx in (-1, 1):
        for sy in (-1, 1):
            x, y = sx*(w/2-.55*rail), sy*(d/2-.55*rail)
            _box('Corner key', (x, y, .216*h), (1.10*rail, 1.10*rail, .568*h), m.dark, .11*rail, 2)
            _box('Polarity flag', (x, y, -.045*h), (.8*rail, .43*rail, .042*h), m.amber)
    _box('Rear torsion box', (0, 0, -.118*h), (.98*w, .62*rail, .211*h), m.al, .09*rail)
    anchors = (0.,) if cols == 1 else (-.246*w, .246*w)
    for cx in anchors:
        fw = min(.391*w, .29)
        fd = min(.31*d, .225)
        _box('Installation shoe', (cx, 0, -.446*h), (fw, fd, .108*h), m.al, .035*h, 2)
        K.rod('Panel hinge axle', (cx-.534*fw, 0, -.296*h), (cx+.534*fw, 0, -.296*h),
              .073*h, m.steel, n=20)
        for side in (-1, 1):
            x = cx+side*.336*fw
            _box('Foot clevis', (x, 0, -.347*h), (.121*fw, .44*fd, .191*h), m.dark, .024*h, 2)
            K.rod('Pivot journal', (x-.094*fw, 0, -.296*h), (x+.094*fw, 0, -.296*h),
                  .116*h, m.amber, n=16)
            _box('Panel hinge leaf', (cx+side*.171*fw, 0, -.221*h),
                 (.096*fw, .244*fd, .228*h), m.dark, .016*h)
            for sy in (-1, 1):
                K.rod('Mount stud', (cx+side*.38*fw, sy*.367*fd, -.406*h),
                      (cx+side*.38*fw, sy*.367*fd, -.359*h), .049*fw, m.steel, n=6)
        # Insulated supply loop between the output rail and the fixed saddle.
        for sy in (-1, 1):
            K.pipe_smooth('Flex lead', [(cx, 0, -.178*h), (cx+.087*fw, sy*.29*fd, -.213*h),
                          (cx+.072*fw, sy*.375*fd, -.327*h), (cx, sy*.32*fd, -.416*h)],
                          .029*h, m.copper, res=1, samples=4)
    # Flush part code on the glass side; plate and text sit in the frame
    # instead of projecting above the protected front datum.
    label = _face((0, -(d-rail)/2, .434*h), (0, 0, 1), (0, 1, 0))
    _id(m, label, code, min(.233*w, .194), .747*rail)
    return dict(archetype='hinged photovoltaic array', face_axis='+Z', mount_axis='-Z',
                bank_layout=[cols, rows], cells_per_bank=[nx, ny], cell_count=cols*rows*nx*ny,
                hinge_axis='X', pivot_centres_m=[[x, 0, -.296*h] for x in anchors], pose='deployed')


# Dock ID: guide jaws, paired hard-capture latches, flange studs, marking.
_DOCK = {'docking_s': (3, 3, 18, 'JR 08'), 'docking_m': (3, 6, 24, 'DP 16'),
         'docking_l': (6, 9, 36, 'SR 25')}


def _dock(m, pid, r, h):
    guides, hooks, studs, code = _DOCK[pid]
    base, face = -h/2, h/2
    # The medium aft register matches the Mk2's 1.38-m collar; the flat centre
    # pad meets its central actuator at the same station as the stack node.
    register = .690 if pid == 'docking_m' else .86*r
    K.lathe('Rear pressure bulkhead', [(0, base), (.175*r, base), (.21*r, -.445*h),
            (.588*r, -.445*h), (.656*r, base), (register, base), (register, -.375*h),
            (.936*r, -.291*h), (.936*r, -.221*h), (0, -.221*h)], m.al, n=72)
    _ring('Rear isolation seal', .71*r, register+.012*r, -.453*h, -.415*h, m.black, 72)
    K.lathe('Main flange', [(.583*r, -.299*h), (.985*r, -.299*h), (r, -.272*h),
            (r, -.228*h), (.977*r, -.228*h), (.977*r, -.182*h), (r, -.182*h),
            (r, -.134*h), (.985*r, -.103*h), (.583*r, -.103*h)], m.al, n=72)
    _ring('Flange shear groove', .972*r, .985*r, -.229*h, -.181*h, m.dark, 72)
    _ring('Tunnel wall', .502*r, .789*r, -.22*h, .131*h, m.dark, 72)
    _ring('Floating capture ring', .536*r, .868*r, .103*h, .273*h, m.ti, 72, .014*r)
    _ring('Roll key track', .79*r, .882*r, .154*h, .194*h, m.black, 72)
    _ring('Pressure gasket', .493*r, .644*r, .226*h, .417*h, m.black, 72)
    _ring('Contact lip', .501*r, .578*r, .391*h, face, m.steel, 72, .006*r)
    _ring('Outer mating land', .62*r, .687*r, .242*h, face, m.al, 72, .009*r)
    _ring('Alignment band', .681*r, .694*r, .361*h, .409*h, m.amber, 72)
    for a in K.angles(studs, pi/studs):
        K.axial_hex('Base fastener', a, .929*r, -.088*h, .018*r, .031*h, m.steel)
        K.axial_hex('Capture ring dog', a, .723*r, .286*h, .014*r, .028*h, m.steel)
    for i, a in enumerate(K.angles(guides)):
        # The rounded guides stay just shy of the true +Z contact annuli.
        jaw = [(.732*r, .265*h), (.852*r, .265*h), (.852*r, .357*h),
               (.80*r, .483*h), (.76*r, .483*h), (.732*r, .38*h)]
        K.arc_solid('Lead-in guide', jaw, a-.196, a+.196, 7, m.al)
        K.arc_solid('Roll index', [(.756*r, .468*h), (.805*r, .468*h), (.799*r, .489*h),
                    (.762*r, .489*h)], a-.091, a+.091, 4, m.amber if i == 0 else m.dark)
        for sign in (-1, 1):
            K.radial_hex('Guide screw', a, .846*r, .326*h, .016*r, .017*r, m.steel, dx=sign*.095*r)
    for a in K.angles(hooks, pi/hooks):
        K.box_at('Latch housing', a, .838*r, -.028*h, .142*r, .181*r, .204*h,
                 m.dark, bevel=.013*r, segments=2)
        for side in (-1, 1):
            K.box_at('Capture fork', a, .889*r, .086*h, .037*r, .081*r, .298*h,
                     m.ti, bevel=.006*r, segments=1, dx=side*.051*r)
        K.rod('Hook pivot', K.radial_pos(a, .903*r, .134*h, -.093*r),
              K.radial_pos(a, .903*r, .134*h, .093*r), .026*r, m.steel, n=12)
        K.arc_solid('Hard capture hook', [(.89*r, .105*h), (.932*r, .105*h), (.932*r, .347*h),
                    (.826*r, .347*h), (.826*r, .305*h), (.89*r, .261*h)], a-.031, a+.031, 2, m.amber)
        K.radial_hex('Release stop', a, .927*r, -.018*h, .029*r, .016*r, m.steel)
    # Centre mechanism: a blind service connector on the junior port, a sealed
    # transfer hatch on the two large diameters. All are shown latched.
    K.axial_disc('Inner pressure lid', 0, 0, -.039*h, .542*r, .384*h, m.white, n=64)
    _ring('Lid seal', .398*r, .44*r, .131*h, .176*h, m.dark, 56)
    if pid == 'docking_s':
        K.axial_disc('Power socket', 0, 0, .188*h, .304*r, .102*h, m.dark, n=40)
        for a in K.angles(8):
            K.axial_disc('Electrical contact', a, .205*r, .244*h, .036*r, .043*h, m.brass, n=10)
        K.axial_hex('Socket key', 0, 0, .25*h, .09*r, .061*h, m.amber)
    else:
        for a in K.angles(6 if pid == 'docking_l' else 3):
            K.box_at('Cam slide', a, .254*r, .192*h, .055*r, .291*r, .069*h,
                     m.ti, bevel=.008*r, segments=1)
            K.axial_hex('Cam lock', a, .36*r, .244*h, .035*r, .055*h, m.steel)
        K.axial_disc('Locking wheel hub', 0, 0, .197*h, .152*r, .144*h, m.dark, n=32)
        K.axial_hex('Drive boss', 0, 0, .283*h, .089*r, .055*h, m.amber)
        for a in K.angles(guides, pi/guides):
            K.box_at('Umbilical socket', a, .782*r, .302*h, .187*r, .069*r, .066*h, m.black,
                     bevel=.006*r, segments=1)
            for j in (-1, 0, 1):
                K.axial_disc('Feedthrough', a+j*.069, .782*r, .341*h, .013*r, .023*h, m.brass, n=10)
    for a in K.angles(3, pi/2):
        K.box_at('Alignment fiducial', a, .966*r, -.208*h, .065*r, .054*r, .088*h, m.amber,
                 bevel=.006*r, segments=1)
    label = _face((0, -.31*r, -.446*h), (0, 0, -1), (0, -1, 0))
    _id(m, label, code, .431*r, .105*r)
    return dict(archetype='blind service port' if pid == 'docking_s' else 'sealed transfer port',
                pose='latched', contact_axis='+Z', contact_plane_z_m=face, rear_register_radius_m=register,
                contact_annuli_radii_m=[[.501*r, .578*r], [.620*r, .687*r]],
                lead_in_guides=guides, hard_capture_hooks=hooks, flange_studs=studs)


def _connector(m, frame, r, insulator, contact, n=4):
    """Recessed circular socket on a panel, normal along the frame's local Z."""
    K.lathe_at('Connector collar', [(.64*r, -.12*r), (r, -.12*r), (r, .14*r),
               (.88*r, .25*r), (.64*r, .25*r)], m.steel, frame, n=16)
    _pin('Socket insulation', frame, 0, 0, -.12*r, .68*r, .234*r, insulator, n=16)
    for a in K.angles(n, pi/n):
        _pin('Bus contact', frame, .389*r*cos(a), .389*r*sin(a), .105*r, .101*r, .164*r, contact)


def _stud_grid(m, frame, w, h, radius):
    for x in (-w/2, w/2):
        for y in (-h/2, h/2):
            _pin('Retaining washer', frame, x, y, -.154*radius, 1.33*radius, .33*radius, m.dark, 12)
            _pin('Captive hex', frame, x, y, .145*radius, radius, .581*radius, m.steel)


# Service access faces +X; all wall-mounted equipment seats against -X.
_BATTERIES = {'battery_s': ('Z 400', 1, 1, 4), 'battery_l': ('Z 2000', 2, 1, 3),
              'battery_xl': ('Z 10000', 3, 2, 3)}


def _battery(m, pid, w, d, h):
    code, cols, rows, cells = _BATTERIES[pid]
    pitch, tier = .88*d/cols, .797*h/rows
    _box('Battery rack backplane', (-.442*w, 0, 0), (.08*w, .964*d, .923*h), m.al, .018*h, 2)
    for side in (-1, 1):
        y = side*.466*d
        _box('Structural side beam', (-.004*w, y, 0), (.916*w, .052*d, .93*h), m.dark, .018*h, 2)
        _box('Mount runner', (-.487*w, side*.387*d, 0), (.026*w, .121*d, .89*h), m.al, .009*h)
        for up in (-1, 1):
            _box('Perimeter rail', (-.01*w, y, up*.454*h), (.955*w, .066*d, .092*h), m.al, .014*h, 2)
        side_frame = _face((0, side*.5*d, 0), (0, side, 0))
        for i in range(10 if rows == 1 else 16):
            x = ((i+.5)/(10 if rows == 1 else 16)-.5)*.745*w
            _plate('Radiator fin', side_frame, x, 0, -.006*d, .021*w, .664*h, .012*d, m.steel)
        _box('Front corner guard', (.464*w, y, 0), (.072*w, .062*d, .879*h), m.al, .014*h, 2)
    _box('Lower catch tray', (-.01*w, 0, -.44*h), (.876*w, .915*d, .074*h), m.al, .018*h)
    for i in range(cols):
        y = (i+.5-cols/2)*pitch
        for j in range(rows):
            z = (j+.5-rows/2)*tier
            # Independent slide-out banks, with cylindrical jackets visible
            # between the two insulated busbars and the top hold-downs.
            _box('Cassette heat sink', (-.042*w, y, z-.163*tier), (.746*w, .965*pitch, .611*tier),
                 m.dark, .028*tier, 2)
            for k in range(cells):
                cy = y+((k+.5)/cells-.5)*.91*pitch
                rad = min(.412*pitch/cells, .202*tier)
                for low, high, mat, name in ((-.371, .295, m.black, 'Insulated cell'),
                                              (-.30, -.254, m.copper, 'Rear collector'),
                                              (.201, .251, m.copper, 'Forward collector')):
                    K.rod(name, (low*w, cy, z+.142*tier), (high*w, cy, z+.142*tier),
                          rad*(1 if mat == m.black else 1.045), mat, n=16)
                _box('Anode strap', (-.022*w, cy, z+.142*tier+rad),
                     (.559*w, .201*rad, .047*rad), m.steel, .01*rad)
            for end in (-1, 1):
                _box('Module restraint', ((end*.187-.02)*w, y, z+.309*tier),
                     (.043*w, .92*pitch, .116*tier), m.al, .012*tier)
                for side in (-1, 1):
                    _box('Cassette shear rail', ((end*.187-.02)*w, y+side*.441*pitch, z+.174*tier),
                         (.042*w, .059*pitch, .332*tier), m.al, .009*tier)
            _box('Service module', (.369*w, y, z), (.147*w, .944*pitch, .891*tier),
                 m.al, .045*tier, 2)
            f = _face((.442*w, y, z), (1, 0, 0))
            _stud_grid(m, f, .824*pitch, .734*tier, .036*min(tier, pitch))
            _plate('Status fascia', f, -.044*pitch, .158*tier, .018*tier, .594*pitch, .258*tier,
                   .049*tier, m.dark)
            for k in range(6):
                _plate('Charge segment', f, (k-3)*.085*pitch, .156*tier, .045*tier,
                       .056*pitch, .152*tier, .023*tier, m.amber if k == 0 else m.glass)
            _connector(m, f @ Matrix.Translation((.218*pitch, -.186*tier, 0)),
                       .128*min(tier, pitch), m.dark, m.copper)
            _id(m, f @ Matrix.Translation((-.134*pitch, -.202*tier, 0)), code, .437*pitch, .17*tier)
    for i in range(1, cols):
        _box('Rack divider', (-.012*w, (i-cols/2)*pitch, 0), (.85*w, .042*pitch, .84*h), m.al, .008*h)
    # The long-duration version has both a mid-deck and an external thermal
    # loop; smaller units reject heat through the lateral fins alone.
    if rows > 1:
        _box('Interdeck support', (-.024*w, 0, -.017*h), (.825*w, .916*d, .046*h), m.al, .008*h)
        for side in (-1, 1):
            y = side*.398*d
            path = [(-.371*w, y, .31*h), (-.371*w, y, .411*h), (-.303*w, y, .435*h),
                    (.22*w, y, .435*h), (.323*w, y, .412*h), (.323*w, y, .31*h)]
            K.pipe_smooth('Thermal bypass', path, .022*h, m.copper, res=1, samples=4)
            for x in (-.174*w, .147*w):
                _box('Coolant saddle', (x, side*.425*d, .428*h), (.033*w, .084*d, .079*h), m.dark, .008*h)
    return dict(archetype='modular battery rack', mount_axis='-X', cassette_grid=[cols, rows],
                cell_sleeves_per_cassette=cells, thermal_loop=rows > 1,
                rated_ec={'battery_s':400, 'battery_l':2000, 'battery_xl':10000}[pid])


def _jet(m, direction, reach, lip, xl):
    # All six game axes are represented. The bell is a returned wall with a
    # dark liner, never a filled cone. Dimensions here are for appearance only.
    axis = Vector(direction)
    frame = _face((0, 0, 0), axis, (0, 1, 0) if axis.z else (0, 0, 1))
    def turn(name, points, mat, n=20):
        return K.lathe_at(name, [(r*lip, z*reach) for r,z in points], mat, frame, n=n)
    turn('Valve flange', [(0,.362), (.78,.362), (.92,.403), (.92,.511), (.7,.552), (0,.552)], m.al)
    turn('Thermal isolator', [(.34,.493), (.799,.493), (.799,.555), (.63,.590), (.34,.590)], m.dark)
    profile = [(.29,.516), (.54,.516), (.595,.579), (.43,.654), (.462,.701),
               (.59,.762), (.755,.836), (.91,.92), (1.,.981), (1.,1.), (.87,1.), (.84,.974),
               (.717,.88), (.478,.778), (.311,.694), (.305,.642)]
    bell = turn('Six-axis exhaust bell', profile, m.hot, n=24)
    bell.data.materials.append(m.black)
    for polygon in bell.data.polygons:
        if polygon.normal.xy.dot(polygon.center.xy) < -.0001:
            polygon.material_index = 1
    turn('Rolled nozzle lip', [(.941,.960), (1.029,.964), (1.029,.989), (.942,.989)], m.steel, n=24)
    for r, z in ((.614,.764), (.845,.87)) if xl else ((.614,.764),):
        turn('Bell stiffening hoop', [(r-.082,z-.016), (r+.046,z-.016),
              (r+.076,z+.017), (r-.04,z+.017)], m.steel, n=20)
    return tuple(direction)


def _rcs(m, pid, w, d, h):
    xl = pid == 'rcs_thruster_l'
    _box('Six-way valve manifold', (0, 0, 0), (.419*w, .419*d, .419*h), m.al, .046*h, 2)
    # Forked mount: keep the -X port clear between the shoes, rather than
    # covering a nozzle with the backing plate of a four-way cluster.
    for sign in (-1, 1):
        y = sign*.315*d
        _box('Inboard shoe', (-.466*w, y, 0), (.068*w, .135*d, .766*h), m.al, .014*h, 2)
        _box('Isolation insert', (-.42*w, y, 0), (.035*w, .106*d, .634*h), m.dark, .009*h)
        for top in (-1, 1):
            _beam('Splayed mounting web', (-.427*w, y, top*.223*h), (-.158*w, sign*.174*d, top*.159*h),
                  .065*d, .077*h, m.al)
            K.rod('Mount stud', (-.45*w, y, top*.298*h), (-.395*w, y, top*.298*h), .033*h, m.steel, n=6)
        # Insulated pilot valve pack and external supply loop on each cheek.
        for top in (-1, 1) if xl else (1,):
            x, z = sign*.157*w, top*.171*h
            _box('Foil valve blanket', (x, 0, z), (.162*w, .419*d, .139*h), m.gold, .019*h, 2)
            K.rod('Pilot solenoid', (x, -.164*d, z*1.426), (x, .164*d, z*1.426), .052*h, m.dark, n=16)
            for side in (-1, 1):
                K.rod('Valve end nut', (x, side*.136*d, z*1.426), (x, side*.18*d, z*1.426),
                      .061*h, m.steel, n=8)
                path = [(x, side*.175*d, z*1.426), (x, side*.217*d, z*1.426),
                        (x*.94, side*.237*d, z*1.11), (x*.72, side*.196*d, z*.758)]
                K.pipe_smooth('Valve return', path, .011*h, m.steel, res=1, samples=3)
    directions = []
    lip = min(.153*w, .153*d, .177*h)
    for axis, reach in enumerate((w/2, d/2, h/2)):
        for sign in (-1, 1):
            direction = [0, 0, 0]
            direction[axis] = sign
            directions.append(_jet(m, direction, reach, lip, xl))
    f = _face((-.393*w, -.313*d, -.026*h), (1, 0, 0), (0, 1, 0))
    _plate('Terminal bracket', f, 0, 0, -.015*w, .387*h, .111*d, .045*w, m.al)
    _id(m, f @ Matrix.Translation((0, 0, .009*w)), 'R6 XL' if xl else 'R6', .339*h, .081*d)
    return dict(archetype='six-way reaction control block', mount_axis='-X', jet_axes=directions,
                port_count=6, pilot_packs=4 if xl else 2, nozzle_exit_radius_m=.87*lip)


def _ladder(m, w, d, h):
    # Two cantilever brackets per rail keep the EVA tread plane clear of the
    # fuselage. The upper hand grips stand farther out than the steps.
    for side in (-1, 1):
        y = side*.395*d
        for sign in (-1, 1):
            z = sign*.346*h
            _box('Wall shoe', (-.454*w, y, z), (.092*w, .21*d, .18*h), m.al, .024*d, 2)
            _beam('Stand-off arm', (-.438*w, y, z), (.212*w, y, z), .112*d, .147*d, m.ti)
            _beam('Triangular brace', (-.429*w, y, z-sign*.07*h), (.214*w, y, z), .064*d, .061*d, m.al)
            for dz in (-.058*h, .058*h):
                K.rod('Wall anchor', (-.419*w, y, z+dz), (-.377*w, y, z+dz), .037*d, m.steel, n=6)
            K.rod('Rail seat', (.207*w, y, z-.032*h), (.207*w, y, z+.032*h), .093*d, m.dark, n=16)
            K.rod('Rail lock pin', (.199*w, y-side*.09*d, z), (.199*w, y+side*.09*d, z), .028*d, m.steel, n=10)
        K.rod('Vertical rail', (.207*w, y, -.487*h), (.207*w, y, .487*h), .064*d, m.al, n=20)
        for sign in (-1, 1):
            K.rod('Rail end cap', (.207*w, y, sign*.475*h), (.207*w, y, sign*.50*h), .078*d, m.dark, n=16)
        for z in (.211*h, .437*h):
            K.rod('Grip return', (.207*w, y, z), (.457*w, y, z), .037*d, m.steel, n=10)
        K.rod('Hand grip', (.457*w, y, .208*h), (.457*w, y, .44*h), .043*w, m.amber, n=16)
    for i in range(5):
        z = (i-2)*.18*h
        _box('EVA tread', (.264*w, 0, z), (.23*w, .812*d, .033*h), m.ti, .014*d, 2)
        _box('Tread edge', (.373*w, 0, z), (.025*w, .687*d, .027*h), m.amber, .007*d)
        for j in range(6):
            _box('Non-slip rib', ((.171+.035*j)*w, 0, z+.017*h), (.017*w, .657*d, .005*h),
                 m.dark, .003*d)
        for side in (-1, 1):
            y = side*.39*d
            K.rod('Rung pivot', (.177*w, y, z), (.396*w, y, z), .059*d, m.steel, n=14)
            K.rod('Rung lock', (.392*w, y, z), (.428*w, y, z), .036*d, m.dark, n=6)
    f = _face((.384*w, 0, 0), (1, 0, 0))
    _plate('Identification boss', f, 0, 0, -.011*w, .554*d, .151*d, .026*w, m.al)
    _id(m, f, 'PEG', .493*d, .133*d)
    return dict(archetype='stand-off EVA ladder', mount_axis='-X', up_axis='+Z',
                tread_count=5, tread_pitch_m=.18*h, upper_grips=2, wall_shoes=4)


def _uhf(m, pid, r, h):
    omni = pid == 'antenna_omni'
    # Both low-gain antennas have a side shoe; the single whip has a rounded
    # feed can, while the quadrifilar model has a square four-output phaser.
    if omni:
        _box('Phasing chassis', (0, 0, -.394*h), (1.68*r, 1.91*r, .192*h), m.al, .096*r, 2)
        _box('Mounting plate', (-.906*r, 0, -.397*h), (.188*r, 2*r, .206*h), m.dark, .049*r, 2)
        _box('RF output tray', (.872*r, 0, -.394*h), (.182*r, 1.639*r, .167*h), m.al, .031*r, 2)
        _stud_grid(m, _face((.963*r, 0, -.395*h), (1,0,0)), 1.37*r, .112*h, .038*r)
        _id(m, _face((0, -.957*r, -.393*h), (0,-1,0)), 'UHF', .93*r, .293*r)
        for side in (-1, 1):
            _box('Feed guard', (.9625*r, side*.759*r, -.395*h), (.075*r, .100*r, .159*h), m.dark, .016*r)
            _connector(m, _face((.963*r, side*.414*r, -.398*h), (1,0,0)), .128*r, m.dark, m.copper)
        K.axial_disc('Phaser lid', 0, 0, -.286*h, .902*r, .051*h, m.white, n=48)
    else:
        K.lathe('Round matching can', [(0, -.5*h), (.93*r, -.5*h), (r, -.479*h), (r, -.454*h),
                (.814*r, -.443*h), (.814*r, -.334*h), (.925*r, -.328*h),
                (.925*r, -.305*h), (.68*r, -.283*h), (0, -.283*h)], m.al, n=48)
        _box('Inboard cleat', (-.879*r, 0, -.367*h), (.208*r, .361*r, .186*h), m.dark, .042*r, 2)
        _ring('Feed can isolator', .735*r, .857*r, -.431*h, -.419*h, m.black, 48)
        _id(m, _face((0, -.816*r, -.382*h), (0,-1,0)), 'C 16', .901*r, .277*r)
        _connector(m, _face((.81*r, 0, -.377*h), (1,0,0)), .255*r, m.dark, m.copper)
        for a in K.angles(8, pi/8):
            K.axial_hex('Base screw', a, .901*r, -.443*h, .053*r, .021*h, m.steel)
    _ring('Launch lock', .233*r, .658*r, -.294*h, -.22*h, m.dark, 40, .015*r)
    _ring('Datum stripe', .616*r, .666*r, -.26*h, -.245*h, m.amber, 40)
    for a in K.angles(8):
        K.axial_hex('Retainer', a, .543*r, -.214*h, .047*r, .015*h, m.steel)
    if not omni:
        # A fine loading helix on an insulating mandrel below three telescopic
        # sections. Both copper ends disappear under their ferrules.
        K.rod('Ceramic coil former', (0, 0, -.29*h), (0, 0, -.012*h), .221*r, m.white, n=32)
        path = [K.point(2*pi*i/14, .242*r, h*(-.194+.139*i/98)) for i in range(99)]
        K.pipe('Loading coil', path, .024*r, m.copper, res=1)
        for z in (-.194*h, -.055*h):
            _ring('Coil ferrule', .204*r, .286*r, z-.009*h, z+.009*h, m.steel, 32, .005*r)
        for i, (lo, hi, rad) in enumerate(((-.04,.165,.126), (.147,.332,.091), (.313,.488,.056))):
            K.rod('Telescopic whip', (0, 0, lo*h), (0, 0, hi*h), rad*r, m.steel, n=20)
            _ring('Whip collet', .86*rad*r, 1.3*rad*r, (hi-.020)*h, hi*h,
                  m.amber if i == 2 else m.dark, 20, .006*r)
        K.rod('Tip button', (0, 0, .48*h), (0, 0, .50*h), .091*r, m.amber, n=20)
        return dict(archetype='three-section whip', mount_axis='-X', radiator_axis='+Z',
                    band='UHF', pose='extended', mast_sections=3, loading_coil_turns=7)
    K.rod('Quadrifilar spine', (0, 0, -.29*h), (0, 0, .461*h), .147*r, m.white, n=24)
    for z in (-.178*h, .131*h, .44*h):
        _ring('Spreader hub', .108*r, .227*r, z-.016*h, z+.016*h, m.dark, 24, .01*r)
    for i, a in enumerate(K.angles(4, pi/4)):
        start = K.point(a, .521*r, -.233*h)
        end = K.point(a+pi, .188*r, .442*h)
        path = [start, K.point(a, .681*r, -.193*h)]
        path += [K.point(a+pi*j/40, .713*r, h*(-.178+.618*j/40)) for j in range(41)]
        path.append(end)
        K.pipe('Helical radiator', path, .036*r, m.copper, res=1)
        for j in (0, 20, 40):
            z = h*(-.178+.618*j/40)
            ang = a+pi*j/40
            K.rod('Insulating spreader', K.point(ang, .156*r, z), K.point(ang, .721*r, z),
                  .036*r, m.white, n=10)
            K.rod('Radiator saddle', K.point(ang, .673*r, z), K.point(ang, .759*r, z),
                  .066*r, m.dark, n=10)
    K.axial_disc('Crown termination', 0, 0, .474*h, .264*r, .052*h, m.al, n=24)
    return dict(archetype='quadrifilar antenna', mount_axis='-X', radiator_axis='+Z', band='UHF',
                radiators=4, spreader_levels=3, terminal_z_m=h/2)


def _pedestal(m, r, h, studs):
    K.lathe('Antenna mounting foot', [(0, -.5*h), (.979*r, -.5*h), (r, -.485*h),
            (r, -.452*h), (.96*r, -.431*h), (.714*r, -.431*h),
            (.651*r, -.359*h), (0, -.359*h)], m.al, n=64)
    _ring('Azimuth race', .483*r, .719*r, -.375*h, -.294*h, m.dark, 56, .012*r)
    _ring('Azimuth index', .698*r, .728*r, -.346*h, -.327*h, m.amber, 56)
    for a in K.angles(studs, pi/studs):
        K.axial_hex('Pedestal anchor', a, .865*r, -.416*h, .039*r, .032*h, m.steel)


def _dish(m, r, h):
    _pedestal(m, .529*r, h, 12)
    # A continuous two-sided reflector, with a separate machined rim. The
    # under-skin frame follows the same stations as the reflecting surface.
    def depth(t):
        return (-.136+.375*t*t)*h
    curve = [(.969*r*i/16, depth(i/16)) for i in range(17)]
    dish = K.lathe('Parabolic reflector', curve+[(x, z-.028*h) for x,z in reversed(curve)], m.white, n=80)
    dish.data.materials.append(m.dark)
    for f in dish.data.polygons:
        if f.normal.z < -.05:
            f.material_index = 1
    _ring('Aperture reinforcement', .944*r, r, .192*h, .257*h, m.al, 80, .009*r)
    _ring('Rim isolation line', .986*r, .998*r, .252*h, .266*h, m.dark, 80)
    K.lathe('Rear feed pedestal', [(0, -.324*h), (.315*r, -.324*h), (.417*r, -.154*h),
            (.409*r, -.102*h), (0, -.134*h)], m.ti, n=48)
    for i, a in enumerate(K.angles(12)):
        rib = [(x, z-.019*h) for x,z in curve[5:]]+[(x, z-.098*h) for x,z in reversed(curve[5:])]
        K.arc_solid('Reflector rib', rib, a-.017, a+.017, 1, m.al)
        K.arc_solid('Reflector seam', [(x,z+.002*h) for x,z in curve[3:]]
                    + [(x,z-.004*h) for x,z in reversed(curve[3:])], a-.003, a+.003, 1, m.ti)
        if i % 3 == 0:
            K.axial_disc('Feed arm shoe', a, .772*r, depth(.797), .061*r, .065*h, m.ti, n=14)
            K.rod('Feed support', K.point(a,.772*r,depth(.797)), K.point(a,.091*r,.402*h),
                  .014*r, m.dark, n=12)
            K.rod('Feed support clamp', K.point(a,.762*r,depth(.797)+.006*h),
                  K.point(a,.687*r,depth(.797)+.042*h), .022*r, m.amber, n=10)
    K.axial_disc('Vertex radome', 0, 0, -.112*h, .20*r, .054*h, m.ti, n=32)
    K.axial_disc('Vertex feedthrough', 0, 0, -.076*h, .097*r, .032*h, m.dark, n=24)
    K.lathe('Corrugated feed horn', [(.035*r, .372*h), (.137*r, .279*h), (.155*r, .279*h),
            (.096*r, .382*h), (.098*r, .439*h), (.079*r, .463*h), (0, .463*h), (0, .372*h)],
            m.gold, n=40)
    for i in range(3):
        z = (.291+i*.025)*h
        x = (.149-.014*i)*r
        _ring('Horn corrugation', x-.016*r, x+.008*r, z, z+.009*h, m.dark, 32)
    K.axial_disc('Receiver cap', 0, 0, .469*h, .118*r, .062*h, m.white, n=32)
    _id(m, _face((0, -.386*r, -.336*h), (0,-1,0)), 'X BAND', .289*r, .062*r)
    return dict(archetype='ribbed high-gain reflector', band='X', boresight_axis='+Z',
                mount_axis='-Z', feed_supports=4, back_ribs=12, aperture_radius_m=.969*r)


def _relay(m, r, h):
    _pedestal(m, r, h, 18)
    # A lattice tower supports six outward-facing sector arrays and a
    # separate pilot beacon. A cable trunk runs up inside the bracing.
    K.axial_disc('Mast baseplate', 0, 0, -.283*h, .679*r, .051*h, m.al, n=48)
    K.axial_disc('Sector support deck', 0, 0, .091*h, .920*r, .058*h, m.dark, n=56)
    K.axial_disc('Upper antenna drum', 0, 0, .263*h, .713*r, .335*h, m.al, n=36)
    K.axial_disc('Top rain shield', 0, 0, .43*h, .906*r, .043*h, m.white, n=64)
    K.rod('Central waveguide', (0, 0, -.302*h), (0, 0, .095*h), .148*r, m.dark, n=24)
    for i, a in enumerate(K.angles(6)):
        p, q = K.point(a, .544*r, -.268*h), K.point(a, .626*r, .079*h)
        K.rod('Mast longeron', p, q, .047*r, m.al, n=12)
        K.rod('Diagonal stay', p, K.point(a+pi/3, .626*r, .079*h), .024*r, m.steel, n=10)
        K.pipe('Sector feeder', [K.point(a,.32*r,-.255*h), K.point(a,.166*r,-.192*h),
               K.point(a,.166*r,.015*h), K.point(a,.561*r,.082*h)], .021*r, m.copper, res=1)
        f = _face(K.point(a, .743*r, .269*h), K.point(a, 1, 0))
        _plate('Sector backplate', f, 0, 0, 0, .788*r, .306*h, .107*r, m.dark)
        _plate('Dielectric panel', f, 0, 0, .059*r, .705*r, .289*h, .045*r, m.white)
        for row in range(3):
            for col in (-1,1):
                _plate('S-band patch', f, col*.163*r, (row-1)*.088*h,
                       .088*r, .245*r, .071*h, .019*r, m.gold)
        for z in (-.138*h, .138*h):
            _pin('Array fastener', f, .341*r, z, .051*r, .021*r, .038*r, m.steel)
        if i % 2 == 0:
            K.box_at('Sector index', a, .903*r, .091*h, .141*r, .046*r, .028*h,
                     m.amber, bevel=.007*r, segments=1)
    K.axial_disc('Beacon collar', 0, 0, .458*h, .231*r, .029*h, m.dark, n=32)
    K.axial_disc('Pilot beacon', 0, 0, .484*h, .119*r, .032*h, m.amber, n=24)
    _id(m, _face((0, -.722*r, -.336*h), (0,-1,0)), 'S RELAY', .546*r, .118*r)
    return dict(archetype='six-sector relay mast', mount_axis='-Z', band='S',
                sector_count=6, patch_matrix=[2,3], mast_legs=6, beacon_axis='+Z')


def _optical(m, r, h):
    _pedestal(m, r, h, 24)
    K.lathe('Optical bench', [(0, -.342*h), (.599*r, -.342*h), (.777*r, -.175*h),
            (.777*r, .131*h), (.731*r, .195*h), (0, .195*h)], m.dark, n=64)
    _ring('Blanket', .726*r, .784*r, -.165*h, .129*h, m.gold, 64)
    _ring('Bench retaining collar', .672*r, .811*r, .065*h, .152*h, m.al, 64, .012*r)
    _ring('Telescope shroud', .497*r, .656*r, .109*h, .493*h, m.white, 72, .014*r)
    _ring('Aperture rim', .485*r, .653*r, .461*h, .5*h, m.dark, 72, .009*r)
    # Positive lens and recessed baffled holder; this aperture is not a second
    # radio dish. The central guide mirror is tensioned on three slender arms.
    K.lathe('Optical primary', [(0, .184*h), (.525*r, .184*h), (.519*r, .247*h),
            (.41*r, .290*h), (.29*r, .318*h), (.151*r, .335*h), (0, .342*h)], m.glass, n=72)
    for i in range(3):
        z = (.286+.063*i)*h
        _ring('Stray-light stop', (.483-.009*i)*r, .506*r, z, z+.017*h, m.black, 64)
    K.axial_disc('Guide mirror holder', 0, 0, .398*h, .126*r, .086*h, m.black, n=32)
    K.axial_disc('Guide mirror mask', 0, 0, .459*h, .092*r, .042*h, m.al, n=24)
    for a in K.angles(3, pi/3):
        K.rod('Secondary support', K.point(a, .097*r, .403*h), K.point(a, .508*r, .427*h),
              .009*r, m.steel, n=10)
    for a in K.angles(12):
        K.box_at('Bench thermal rib', a, .778*r, -.042*h, .077*r, .081*r, .272*h,
                 m.al, bevel=.008*r, segments=1)
        K.axial_hex('Telescope lock', a, .74*r, .166*h, .021*r, .036*h, m.steel)
    for side in (-1, 1):
        x = side*.854*r
        _box('Trunnion yoke', (x, 0, -.087*h), (.116*r, .494*r, .692*h), m.al, .031*r, 2)
        K.rod('Elevation bearing', (side*.703*r, 0, .049*h), (side*.94*r, 0, .049*h),
              .171*r, m.dark, n=32)
        K.rod('Bearing cover', (side*.93*r, 0, .049*h), (side*.969*r, 0, .049*h),
              .136*r, m.amber, n=24)
        _stud_grid(m, _face((side*.969*r,0,.049*h), (side,0,0)), .133*r, .14*r, .018*r)
        # Small independent guide optic, facing +Z alongside the larger barrel.
        y = side*.706*r
        _box('Finder mount', (0, y, .231*h), (.278*r, .212*r, .188*h), m.dark, .024*r)
        K.rod('Finder barrel', (0, y, .246*h), (0, y, .386*h), .098*r, m.al, n=24)
        K.rod('Guide optic', (0, y, .381*h), (0, y, .403*h), .075*r, m.glass, n=24)
    _id(m, _face((.969*r,0,.049*h), (1,0,0)), 'OPT', .147*r, .066*r)
    return dict(archetype='baffled deep-space optical terminal', band='OPT', mount_axis='-Z',
                boresight_axis='+Z', trunnion_axis='X', trunnion_center_m=[0.,0.,.049*h],
                finder_optics=2, secondary_spider_arms=3, stray_light_stops=3)


def _thermometer(m, w, d, h):
    # A vented radiation screen and a physically separate readout make the
    # sensing element easy to identify even on this very small radial part.
    _box('Instrument wall plate', (-.456*w, 0, 0), (.088*w, d, .873*h), m.al, .033*h, 2)
    _box('Logger chassis', (-.112*w, -.237*d, 0), (.638*w, .453*d, .844*h), m.dark, .064*h, 2)
    _box('Logger bezel', (.206*w, -.237*d, 0), (.066*w, .439*d, .796*h), m.al, .029*h, 2)
    face = _face((.239*w, -.237*d, 0), (1,0,0))
    _stud_grid(m, face, .345*d, .628*h, .039*h)
    _plate('Temperature readout', face, 0, .115*h, .016*h, .32*d, .258*h, .047*h, m.glass)
    for i in range(9):
        x = (i-4)*.032*d
        _plate('Scale tick', face, x, .115*h, .048*h, .011*d, (.15 if i % 4 == 0 else .08)*h,
               .029*h, m.amber if i > 6 else m.white)
    _id(m, face @ Matrix.Translation((0,-.184*h,0)), 'TEMP', .28*d, .128*h)
    x, y, r = .192*w, .225*d, .209*d
    for sign in (-1, 1):
        z = sign*.441*h
        _box('Sensor arm', (-.111*w, y, z), (.69*w, .123*d, .118*h), m.al, .023*h, 2)
        K.rod('Screen cap', (x, y, sign*.397*h), (x, y, sign*.50*h), .87*r, m.dark, n=32)
        for side in (-1,1):
            _box('Guard shoulder', (.308*w, y+side*.23*d, sign*.393*h),
                 (.348*w, .038*d, .068*h), m.ti, .012*h)
            _beam('Guard return', (x, y+.161*side*d, z), (.188*w, y+side*.23*d, sign*.393*h),
                  .052*h, .047*h, m.ti)
    for side in (-1,1):
        fy = y+side*.23*d
        K.rod('Sensing head guard', (.472*w, fy, -.409*h), (.472*w, fy, .409*h), .028*w, m.ti, n=16)
    K.rod('Thermal probe', (x, y, -.438*h), (x, y, .438*h), .16*r, m.copper, n=20)
    for i in range(7):
        t = (i-3)*.112*h
        K.lathe('Radiation louvre', [(.234*r, .015*h), (.852*r, -.035*h), (r, -.042*h),
                (r, -.012*h), (.84*r, .017*h), (.234*r, .058*h)], m.white, n=32, loc=(x,y,t))
    for a in K.angles(3):
        px, py, _ = K.point(a, .633*r, 0)
        K.rod('Screen tie', (x+px,y+py,-.434*h), (x+px,y+py,.434*h), .041*r, m.steel, n=10)
    _connector(m, _face((-.193*w, -.463*d, 0), (0,-1,0)), .166*h, m.dark, m.copper)
    for sign in (-1,1):
        K.pipe_smooth('Thermistor lead', [(-.176*w,-.024*d,sign*.146*h), (-.176*w,.035*d,sign*.146*h),
                      (-.076*w,.163*d,sign*.226*h), (x,y,sign*.226*h)], .016*h, m.copper, res=1, samples=4)
    return dict(archetype='shielded thermistor head', mount_axis='-X', instrument_axis='+X',
                louvres=7, sensor_centre_m=[x,y,0.], readout='static graduated scale')


def _goo(m, r):
    # Local Z of the orbital sample vessel points out along the part's +X.
    frame = _face((0,0,0), (1,0,0))
    def turn(name, profile, mat, n=56):
        return K.lathe_at(name, [(a*r, b*r) for a,b in profile], mat, frame, n=n)
    turn('Sample mounting bell', [(0,-1), (.615,-1), (.671,-.944), (.671,-.832),
         (.578,-.818), (.532,-.677), (0,-.677)], m.al)
    turn('Vibration isolation belt', [(.58,-.91), (.693,-.91), (.693,-.874), (.58,-.874)], m.dark)
    # A thick, dark spherical observation vessel, with a radial safety cage
    # and three different sizes of exposed amber sample blisters in each port.
    arc = [(.879*cos(a), .879*sin(a)) for a in [pi*(i/24-.5) for i in range(1,24)]]
    turn('Observation globe', [(0,-.879)]+arc+[(0,.879)], m.glass, n=64)
    turn('Split equatorial collar', [(.825,-.084), (.958,-.084), (1.,-.059),
         (1.,-.030), (.988,-.030), (.988,.030), (1.,.030), (1.,.058),
         (.958,.087), (.825,.087)], m.al, n=64)
    turn('Equator seal', [(.983,-.031), (.998,-.031), (.998,.031), (.983,.031)], m.dark, n=64)
    for a in K.angles(8):
        edge = arc[4:19]
        guard = [(x*r+.054*r,z*r) for x,z in edge]+[(x*r-.027*r,z*r) for x,z in reversed(edge)]
        obj = K.arc_solid('Meridian restraint', guard, a-.047, a+.047, 2, m.ti)
        obj.matrix_world = frame
        for sign in (-1,1):
            _pin('Clamshell anchor', frame, .931*r*cos(a), .931*r*sin(a), sign*.079*r,
                 .032*r, sign*.035*r, m.steel)
    for i, a in enumerate(K.angles(4, pi/8)):
        axis = Vector((.546, .837*cos(a), .837*sin(a))).normalized()
        f = _face(axis*(.87*r), axis, (1,0,0))
        K.lathe_at('Observation bezel', K.ring_profile(.184*r, .229*r, -.034*r, .046*r, .009*r),
                   m.al, f, n=24)
        _pin('Gold sample meniscus', f, 0, 0, -.019*r, .189*r, .059*r, m.gold, 24)
        for dx, dy, size in ((-.061, .014, .087), (.068, .063, .053), (.058,-.081,.036)):
            radius = r*size
            bubble = [(radius*cos(j*pi/12), radius*sin(j*pi/12)) for j in range(6)]
            K.lathe_at('Amber sample blister', [(0,0)]+bubble+[(0,radius)], m.amber,
                       f @ Matrix.Translation((dx*r,dy*r,.036*r)), n=14)
    turn('Lab port flange', [(.273,.714), (.495,.714), (.48,.837), (.351,.902), (.273,.902)], m.al)
    turn('Hatch locking ring', [(.189,.874), (.369,.874), (.369,.955), (.335,.975), (.189,.975)], m.dark)
    turn('Service cap', [(0,.828), (.246,.828), (.246,.971), (.202,1.), (0,1.)], m.white, 32)
    for a in K.angles(8, pi/8):
        _pin('Hatch captive bolt', frame, .291*r*cos(a), .291*r*sin(a), .964*r, .026*r, .027*r, m.steel)
    tag = frame @ Matrix.Rotation(pi/8, 4, 'Z') @ Matrix.Translation((0, -.897*r, .087*r))
    _id(m, tag, 'GOO', .317*r, .079*r)
    return dict(archetype='spherical sample observatory', mount_axis='-X', hatch_axis='+X',
                pressure_globe_radius_m=.879*r, inspection_ports=4, meridian_bands=8, pose='sealed')


def _materials_bay(m, w, d, h):
    # Longitudinally sliding shutters are parked on the two sides, leaving
    # twelve individually keyed sample pucks visible in the inspection pose.
    _box('Experiment backplane', (-.456*w, 0, 0), (.088*w, d, h), m.al, .025*h, 2)
    _box('Vacuum equipment chest', (-.089*w, 0, 0), (.709*w, .911*d, .911*h), m.dark, .049*h, 2)
    _box('Sample drawer', (.264*w, 0, 0), (.141*w, .815*d, .873*h), m.al, .018*h, 2)
    for side in (-1,1):
        _box('Shutter track', (0, 0, side*.458*h), (.918*w, .931*d, .060*h), m.al, .013*h, 2)
        _box('Retracted shutter', (.026*w, side*.474*d, 0), (.793*w, .041*d, .86*h), m.white, .012*h)
        for k in range(8):
            _box('Shutter slat', ((k-3.5)*.092*w, side*.494*d, 0), (.022*w, .012*d, .812*h), m.steel)
        y = side*.435*d
        K.rod('Guide spindle', (.395*w,y,-.417*h), (.395*w,y,.417*h), .035*d, m.steel, n=16)
        for j in (-1,1):
            _box('Shutter stop', (.426*w,y,j*.379*h), (.148*w,.108*d,.102*h), m.dark, .012*h, 2)
            K.rod('Shutter spindle collar', (.395*w,y,j*.295*h), (.395*w,y,j*.343*h),
                  .048*d, m.amber, n=14)
        for i in range(10):
            _box('Heat rejection blade', ((i-4.5)*.067*w, 0, side*.486*h), (.033*w, .74*d, .021*h), m.dark)
    f = _face((.334*w, 0, 0), (1,0,0))
    finishes = (m.gold, m.black, m.steel, m.glass)
    for row in range(3):
        for col in range(4):
            px, py = (col-1.5)*.191*d, (row-1)*.256*h
            cell = f @ Matrix.Translation((px, py, 0))
            _plate('Witness tray', cell, 0, 0, .014*w, .177*d, .223*h, .037*w, m.dark)
            sample = finishes[(col+row)%4]
            if row == 1:
                _pin('Round sample seat', cell, 0, 0, .028*w, .073*d, .048*w, m.white, 24)
                _pin('Exposed sample disc', cell, 0, 0, .073*w, .056*d, .013*w, sample, 24)
            else:
                _plate('Sample carrier', cell, 0, 0, .051*w, .131*d, .152*h, .044*w, m.white)
                _plate('Exposed coupon', cell, 0, 0, .073*w, .108*d, .112*h, .014*w, sample)
            for side in (-1,1):
                _pin('Sample retainer', cell, side*.071*d, side*.087*h, .029*w, .009*d, .012*w, m.steel)
    _id(m, _face((.46*w, 0, -.462*h), (1,0,0)), 'MAT 12', .264*d, .06*h)
    return dict(archetype='exposure sample drawer', mount_axis='-X', exposure_axis='+X',
                sample_matrix=[4,3], round_pucks=4, flat_coupons=8, shutter_pose='parked')


def build(pid, size):
    """Build the specified part, returning plain JSON-compatible mechanism data."""
    w, d, h = map(float, size)
    if not all(isfinite(v) and v > 0 for v in (w, d, h)):
        raise ValueError(f'{pid}: invalid envelope {size}')
    m = _palette()
    if pid in _SOLAR:
        return _solar(m, pid, w, d, h)
    if pid in _DOCK:
        return _dock(m, pid, w/2, h)
    if pid in _BATTERIES:
        return _battery(m, pid, w, d, h)
    if pid in ('rcs_thruster', 'rcs_thruster_l'):
        return _rcs(m, pid, w, d, h)
    if pid == 'ladder':
        return _ladder(m, w, d, h)
    if pid in ('antenna', 'antenna_omni'):
        return _uhf(m, pid, w/2, h)
    if pid == 'antenna_dish':
        return _dish(m, w/2, h)
    if pid == 'antenna_relay':
        return _relay(m, w/2, h)
    if pid == 'antenna_optical':
        return _optical(m, w/2, h)
    if pid == 'thermo':
        return _thermometer(m, w, d, h)
    if pid == 'goo':
        return _goo(m, w/2)
    if pid == 'materials':
        return _materials_bay(m, w, d, h)
    raise KeyError(f'Unsupported equipment: {pid}')
