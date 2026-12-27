"""Blender 5.2 background generator. X thickness, Y span, Z chord, in metres."""
from pathlib import Path
import sys
from mathutils import Vector
import bpy

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cf25r_kit as K

# Part ID: envelope, planform m², root chord, stencil, tip bands
PARTS = {
    'fin_basic': (.16, 2.2, 2.6, 2.5, 1.86, 'BF  22', 1),
    'fin_avionics': (.18, 2.8, 3.2, 3., 1.72, 'AV  28', 2),
    'winglet': (.12, 1.6, 1.8, 1.5, 1.30, 'WL  16', 1),
    'fin_large': (.25, 3.2, 4., 8., 3.52, 'HF  32', 3),
}


def build(pid):
    w, span, h, area, root, code, stripes = PARTS[pid]
    out = HERE.parents[1] / 'Art' / 'CF25R' / pid
    out.mkdir(exist_ok=True)
    scene = K.init_scene(code, exposure=-.95)
    K.init_materials()
    K.start_group(pid)
    m = K.materials
    alloy, white, titanium, black, amber, steel, dark = [
        m['MB.' + key] for key in ('AlLithium2195', 'CeramicWhite', 'Titanium6Al4V',
                                   'Carbon', 'AmberAnodized', 'Steel17-7', 'AlAnodized7075')]
    # Root shoe and fasteners stay inside the catalogue envelope.
    def box(name, x, y, z, dx, dy, dz, mat, bevel=.003):
        obj = K.box_centered(name, dx, dy, dz, mat, bevel=bevel)
        obj.location = (x, y, z)
        return obj

    y0 = -span/2
    rail = .048 * span
    length = span - rail
    tip = 2 * area / length - root
    assert 0 < tip < root < h
    z0 = (h-root)/2
    box('Forged root shoe', 0, y0+rail*.5, z0, w, rail, root*.99, alloy, .008)
    box('Insulating gasket', 0, y0+rail*.11, z0, w*.99, rail*.13, root*.998, black)
    box('Spar socket', 0, y0+rail, z0, w*.83, rail*.52, root*.92, dark, .006)

    # Finite trailing edge and rounded nose. q runs from the leading edge aft.
    profile = [(0,.09), (.009,.38), (.032,.66), (.065,.81), (.15,.96),
               (.26,1), (.48,.92), (.73,.61), (.738,.60), (.94,.24), (1,.09)]
    sections = [0,.04,.044,.18,.36,.363,.57,.573,.76,.763,.84,.965,.984,1.]
    bands = [(.898-i*.04, .92-i*.04) for i in range(stripes)]
    sections = sorted(set(sections + [s for pair in bands for s in pair]))
    def point(s, q, t, side):
        chord = root*(1-s) + tip*s
        le = h*.5 - (h-tip)*s
        return (side*w*.334*(1-.62*s)*t, y0+rail+s*length, le-q*chord)

    ring = [(q,t,1) for q,t in profile] + [(q,t,-1) for q,t in reversed(profile)]
    n = len(ring)
    verts = [point(s,*item) for s in sections for item in ring]
    faces, paints = [], []
    for i, (s, end) in enumerate(zip(sections, sections[1:])):
        for j in range(n):
            k = (j+1)%n
            a, b = i*n+j, i*n+k
            faces.append((a,b,b+n,a+n))
            q = (ring[j][0]+ring[k][0])/2
            paint = alloy if pid == 'fin_large' and .15 < q < .26 else white
            if q < .065: paint = titanium
            if q < .009 or q > .94 or .73 < q < .738: paint = dark
            if s < .04 or s >= .965: paint = black
            if s >= .984: paint = titanium
            if end-s < .005: paint = dark
            if any(lo <= s < hi for lo,hi in bands): paint = amber
            if pid == 'winglet' and s >= .92: paint = m['MB.SafetyRed']
            paints.append(paint)
    faces.extend([tuple(range(n)), tuple(range(len(verts)-n,len(verts)))])
    paints.extend([dark,titanium])
    skin = K.mesh_obj('Tapered symmetric airfoil', verts, faces, white, smooth=True, sharp=.42)
    slots = [white, alloy, dark, titanium, black, amber]
    if pid == 'winglet': slots.append(m['MB.SafetyRed'])
    for mat in slots[1:]:
        skin.data.materials.append(mat)
    for poly, paint in zip(skin.data.polygons, paints):
        poly.material_index = slots.index(paint)

    for side in (-1,1):
        def bolt(y,z,x,r):
            K.rod('Captive washer',(side*x,y,z),(side*(x+w*.024),y,z),r,dark,n=12)
            K.rod('Hex lock',(side*(x+w*.018),y,z),(side*(x+w*.05),y,z),r*.69,steel,n=6)
        for i in range(10):
            bolt(y0+rail*1.07, z0+root*(i/10-.45), w*.41, w*.088)
        # Recessed identification plate and forward witness mark.
        y = y0 + rail + .102*length
        z = h/2 - .102*(h-tip) - root*.31
        box('Service hatch',side*w*.303,y,z,w*.17,length*.125,root*.29,dark,.006)
        box('Serial plate',side*w*.39,y,z,w*.015,length*.102,root*.238,black,.001)
        box('Index',side*w*.40,y,z+root*.093,w*.012,length*.085,root*.012,amber,.0006)
        frame = K.frame_at(Vector((side*w*.405,y,z)), Vector((0,0,-1)),Vector((0,side,0)),Vector((side,0,0)))
        K.local_text(code,frame,0,0,0,min(length*.037,root*.055),white)
        for a in (-1,1):
            for b in (-1,1):
                bolt(y+a*length*.053,z+b*root*.125,w*.383,w*.047)
        if pid == 'fin_avionics':
            for i in range(6):
                box('Avionics cooling rib', side*w*.302,y0+rail*(1.28+i*.135),z0-root*.28,
                    w*.246,rail*.074,root*.17,titanium)
        if pid == 'fin_large':
            for i in range(3):
                box('Spar doubler',side*w*.30,y0+rail*1.88,z0-root*(.06+i*.105),
                    w*.181,rail*1.85,root*.044,alloy,.007)
    bpy.context.view_layer.update()
    mesh, verts, stats, bounds = K.bake_group(pid,w,span,h)
    for axis, size in enumerate((w,span,h)):
        assert abs(max(v[axis] for v in verts)-size/2)<.0001
        assert abs(min(v[axis] for v in verts)+size/2)<.0001
    assert stats['slots'][0] == 'MB.AlLithium2195'
    mesh['planform_m2'] = area
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.quads_convert_to_tris(quad_method='BEAUTY', ngon_method='BEAUTY')
    bpy.ops.object.mode_set(mode='OBJECT')
    K.export_glb(mesh,out/(pid+'.glb'))
    # Legacy UE FBX import flips Y. Rotate only staging data around Z so the
    # full-thickness mounting shoe ends up at UE -Y without inverting normals.
    turn = K.Matrix.Diagonal((-1.,-1.,1.,1.))
    mesh.data.transform(turn)
    K.export_fbx_unit(mesh,out/('SM_'+pid+'.fbx'),w,span,h)
    mesh.data.transform(turn)
    K.write_json(out/'mechanisms.json',dict(part_id=pid,size_m=[w,span,h],area_m2=area,
                 root_m=root,tip_m=tip,exposed_span_m=length,statistics=stats))
    st = K.Studio(floor_z=-h*.5-.02,lights_scale=1.22)
    scene.cycles.samples = 8
    st.render(out,pid,(h*1.75,-h*.80,h*.48),(0,0,0),55,1000,1000,floor=False)
    K.save_blend(out,pid)


for part in sys.argv[sys.argv.index('--')+1:] or PARTS:
    build(part)
