"""CF25R transition sections, local +Z points to the narrow end."""
from math import pi, sin, cos, atan
from pathlib import Path
import sys
import bpy
from mathutils import Vector

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import cf25r_kit as K

specs = {
    'adapter_s': (1.25, .625, 1.4, 8, 'TR  06'),
    'adapter': (2.5, 1.25, 1.2, 12, 'TR  12'),
    'adapter_l': (3.75, 2.5, 1.6, 16, 'TR  25'),
}


def build(pid):
    d, small, h, count, label = specs[pid]
    out = here.parents[1]/'Art'/'CF25R'/pid
    out.mkdir(exist_ok=True)
    scene = K.init_scene(label, exposure=-1.)
    K.init_materials()
    K.start_group(pid)
    al, dark, carbon, ceramic, amber, steel, titanium = [
        K.materials['MB.'+key] for key in ('AlLithium2195','AlAnodized7075','Carbon',
                                         'CeramicWhite','AmberAnodized','Steel17-7','Titanium6Al4V')]
    rb, rt = d*.5, small*.5
    def radius(u):
        return rb + (rt-rb)*u
    def z(u):
        return (u-.5)*h
    def band(a,b,offset,depth):
        return [(radius(a)-offset-depth,z(a)), (radius(a)-offset,z(a)),
                (radius(b)-offset,z(b)), (radius(b)-offset-depth,z(b))]
    # Continuous inner load path, two mating lands and recessed clamp tracks.
    K.lathe('Spun load sleeve',band(.025,.975,.029,.022),al)
    for end, sign, r in [(0,1,rb),(1,-1,rt)]:
        a,b = sorted([end,end+.075*sign])
        K.lathe('Machined flange',band(a,b,0,.094),titanium)
        a,b = sorted([end+.019*sign,end+.048*sign])
        K.lathe('Lock track',band(a,b,-.002,.009),dark)
        K.bolt_circle_z('Flange stud',count*2,r-.064,z(end)+sign*.075*h,sign,.009,.008)
        a,b = sorted([end+.075*sign,end+.099*sign])
        K.lathe('Thermal isolator',band(a,b,.005,.052),carbon)
    pitch=2*pi/count
    for i in range(count):
        a=i*pitch
        K.arc_solid('Composite shroud',band(.095,.905,.012,.019),a+.014,a+pitch-.014,8,ceramic)
        K.arc_solid('Axial stiffener',band(.093,.907,.004,.035),a-.012,a+.012,2,dark)
        for u in (.14,.5,.86):
            K.rod('Flush rivet',K.point(a,radius(u)-.007,z(u)),K.point(a,radius(u)+.001,z(u)),.009,steel,n=10)
        if i%4 == 0:
            K.arc_solid('Index flash',band(.74,.9,.009,.006),a+.017,a+pitch-.017,8,carbon)
    for i in range(1 + (pid!='adapter_s') + (pid=='adapter_l')):
        a=.655+i*.025
        K.lathe('Diameter code',band(a,a+.014,.002,.015),amber)
    for u in (.25,.55,.82):
        K.lathe('Inner hoop',band(u,u+.022,.048,.035),dark)
    # Two accessible inspection covers, tangent to the sloping outer wall.
    tilt=atan((rb-rt)/h)
    for a in (pitch*1.5,pitch*1.5+pi):
        x=Vector((cos(a),sin(a),0))
        normal=Vector(K.point(a,cos(tilt),sin(tilt)))
        frame=K.frame_at(Vector(K.point(a,radius(.39)-.012,z(.39))),x,normal.cross(x),normal)
        w=min(.46,radius(.39)*pitch*.64)
        for name,width,height,depth,offset,mat in [('Cover',w,.24,.026,0,dark),
                                                    ('ID panel',w*.82,.142,.01,.014,carbon),
                                                    ('Witness',w*.64,.012,.007,.021,amber)]:
            obj=K.box_centered(name,width,depth,height,mat,bevel=.003)
            obj.matrix_world=frame @ K.Matrix.Translation((0,.092 if mat==amber else 0,offset)) @ K.Matrix.Rotation(pi/2,4,'X')
        K.local_text(label,frame,0,0,.021,min(.074,w*.185),ceramic)
        for sx in (-1,1):
            for sy in (-1,1):
                p=frame @ Vector((sx*w*.42,sy*.095,.012))
                K.rod('Lock',p,p+normal*.006,.008,steel,n=8)
    bpy.context.view_layer.update()
    obj,verts,stats,_=K.bake_group(pid,d,d,h)
    assert max(abs(v.x) for v in verts) <= rb+.0001 and stats['slots'][0]=='MB.AlLithium2195'
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.object.mode_set(mode='OBJECT')
    K.export_glb(obj,out/(pid+'.glb'))
    K.export_fbx_unit(obj,out/('SM_'+pid+'.fbx'),d,d,h)
    K.write_json(out/'mechanisms.json',dict(part_id=pid,bottom_m=d,top_m=small,height_m=h,statistics=stats))
    studio=K.Studio(floor_z=-h/2-.01,lights_scale=1.12)
    scene.cycles.samples=8
    s=max(h,d)
    studio.render(out,pid,(1.29*s,-1.52*s,.88*s),(0,0,-.04*h),52,960,900,floor=False)
    K.save_blend(out,pid)


for part in sys.argv[sys.argv.index('--')+1:] or specs:
    build(part)
