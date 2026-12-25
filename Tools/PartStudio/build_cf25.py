"""Build the first 2.5 m hardware set using Blender 4.3 (metres, +Z up).
Run in a fresh background process. Writes only to the directory passed after --.
"""
import bpy as b
import json, sys, math
from pathlib import Path
from math import pi, sin, cos, radians, sqrt
from mathutils import Vector, Matrix

out = Path(sys.argv[sys.argv.index('--')+1]).resolve()
out.mkdir(exist_ok=True, parents=True)
b.ops.wm.read_factory_settings(use_empty=True)
scene=b.context.scene
scene.unit_settings.system='METRIC'
scene.render.engine='CYCLES'
scene.cycles.samples=12
scene.cycles.use_denoising=True
scene.cycles.max_bounces=5
scene.view_settings.view_transform='AgX'
scene.view_settings.look='AgX - Medium High Contrast'
scene.world=b.data.worlds.new('Softbox')
scene.world.use_nodes=True
scene.world.node_tree.nodes['Background'].inputs[0].default_value=(.24,.29,.38,1)
materials={}
def material(name,rgb,metal,rough):
    m=b.data.materials.new(name)
    m.use_nodes=True
    bs=m.node_tree.nodes.get('Principled BSDF')
    bs.inputs['Base Color'].default_value=(*rgb,1)
    bs.inputs['Metallic'].default_value=metal
    bs.inputs['Roughness'].default_value=rough
    m.diffuse_color=(*rgb,1)
    materials[name]=m
    return m
white=material('Hull.CeramicWhite',(.694,.665,.591),.17,.31)
silver=material('Hull.Silver',(.392,.434,.468),.77,.31)
steel=material('Hull.SteelBlue',(.10,.127,.158),.58,.39)
dark=material('Metal.Gunmetal',(.027,.031,.04),.67,.29)
bronze=material('Metal.ScorchedBronze',(.145,.102,.06),.75,.31)
carbon=material('Shield.Carbon',(.018,.015,.013),.16,.72)
glass=material('Optics.Sapphire',(.009,.055,.115),.47,.105)
amber=material('Accent.Amber',(.745,.36,.021),.35,.34)
gold=material('Foil.Gold',(.584,.362,.076),.74,.30)
def point(a,r,z): return (r*sin(a),-r*cos(a),z)
def angles(n,start=0): return [start+2*pi*i/n for i in range(n)]
def add(name,data,mat,loc=(0,0,0),rot=None):
    o=b.data.objects.new(name,data)
    group.objects.link(o)
    o.location=loc
    if rot is not None: o.rotation_euler=rot
    data.materials.append(mat)
    return o
def mesh(name,v,f,mat,**kw):
    data=b.data.meshes.new(name)
    data.from_pydata(v,[],f)
    data.update()
    return add(name,data,mat,**kw)
def lathe(name,profile,mat,n=64,loc=(0,0,0),rot=None):
    # Trace the meridian counterclockwise from the bottom outer edge.
    v=[];f=[];rings=[]
    for r,z in profile:
        rings.append(list(range(len(v),len(v)+(n if r else 1))))
        v.extend(point(a,r,z) for a in angles(n if r else 1))
    for lo,hi in zip(rings,rings[1:]+rings[:1]):
        if len(lo)==len(hi)==1: continue
        for j in range(n):
            k=(j+1)%n
            face=[lo[j%len(lo)],lo[k%len(lo)],hi[k%len(hi)],hi[j%len(hi)]]
            f.append(tuple(dict.fromkeys(face)))
    o=mesh(name,v,f,mat,loc=loc,rot=rot)
    import bmesh
    bm=bmesh.new();bm.from_mesh(o.data)
    for face in bm.faces: face.smooth=True
    for e in bm.edges: e.smooth=e.calc_face_angle(0)<.56
    bm.to_mesh(o.data);bm.free()
    return o
def band(name,z,r,h,m,inner=0,n=64,loc=(0,0,0),rot=None):
    d=min(.014,h*.18,(r-inner)*.2)
    a=z-h*.5;c=z+h*.5
    return lathe(name,[(r-d,a),(r,a+d),(r,c-d),(r-d,c),(inner,c),(inner,a)],m,n,loc,rot)
def box(name,a,r,z,w,depth,h,m,bevel=.01):
    v=[(x*w/2,y*depth/2,t*h/2) for t in (-1,1) for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]]
    f=[(3,2,1,0),(4,5,6,7)]+[(i,(i+1)%4,4+(i+1)%4,4+i) for i in range(4)]
    o=mesh(name,v,f,m,loc=point(a,r,z),rot=(0,0,a))
    if bevel:
        md=o.modifiers.new('Machined edges','BEVEL')
        md.width=min(bevel,w*.4,depth*.4,h*.4);md.segments=2
    return o
def pipe(name,pts,r,m):
    data=b.data.curves.new(name,'CURVE')
    data.dimensions='3D';data.bevel_depth=r;data.bevel_resolution=1;data.use_fill_caps=True
    s=data.splines.new('POLY');s.points.add(len(pts)-1)
    for p,v in zip(s.points,pts):p.co=(*v,1)
    return add(name,data,m)
def flange(z,r=1.25):
    band('Interface rim',z,r,.09,silver,r-.145)
    for a in angles(24):
        band('Captive hex',0,.024,.019,dark,0,6,point(a,r-.082,z+(.053 if z<0 else -.053)))
def text(label,a,r,z,size,m):
    data=b.data.curves.new('Stencil','FONT')
    data.body=label;data.size=size;data.align_x='CENTER';data.align_y='CENTER'
    data.extrude=.0007;data.resolution_u=3
    return add('ID '+label,data,m,point(a,r,z),(pi/2,0,a))
def plate(a,r,z,w,h,label):
    box('Serial plate',a,r-.021,z,w,.065,h,dark,.006)
    text(label,a,r+.013,z,min(h*.75,w/3.8),white)
def pod():
    flange(-1.255)
    band('Seal',-1.16,1.21,.104,dark)
    lathe('Pressure vessel',[(0,-1.12),(1.16,-1.12),(1.21,-1.04),(1.21,-.66),(1.16,-.58),(.84,.96),(.78,1.06),(0,1.06)],white)
    band('Service belt',-.9,1.216,.236,steel,1.18)
    for z in [-1.05,-.74]:band('Sill',z,1.225,.045,silver,1.19)
    for a in angles(16,pi/16):
        box('Belt panel',a,1.212,-.9,.314,.032,.19,white)
    for a in angles(12,pi/12):
        pipe('Panel joint',[point(a,1.16,-.58),point(a,.84,.96)],.006,steel)
    for a in [0,pi/3,-pi/3,pi]:
        for shift,w,d,h,m in [(-.04,.665,.174,.532,dark),(.045,.605,.052,.468,silver),(.074,.541,.035,.398,glass)]:
            o=box('Flight viewport',a,.967+shift,.331,w,d,h,m,.045)
            o.rotation_euler.x=-.205
    for a in [pi/2,-pi/2]:
        for r,rad,m in [(1.058,.372,dark),(1.095,.333,silver),(1.122,.295,white),(1.153,.164,dark),(1.166,.136,glass)]:
            band('Hatch',0,rad,.05,m,0,40,point(a,r,-.095),(pi/2-.205,0,a))
        box('Latch',a,1.169,-.32,.16,.08,.048,amber)
    band('Top shoulder',1.065,.79,.097,steel)
    band('Dock seat',1.162,.66,.12,dark)
    band('Dock face',1.26,.64,.08,silver,.46)
    band('Dock cap',1.226,.455,.035,carbon)
    for a in angles(12):box('Dock index',a,.653,1.174,.097,.046,.075,amber if abs(a)<.01 else silver)
def tank():
    for sign in [-1,1]:
        flange(sign*2.955)
        band('Weld neck',sign*2.795,1.146,.245,steel,1.055)
        band('Skirt collar',sign*2.651,1.238,.105,dark,1.10)
        band('Insulation break',sign*2.548,1.217,.09,silver,1.185)
        for a in angles(36):box('Skirt stringer',a,1.17,sign*2.803,.067,.115,.205,silver)
    lathe('Insulated shell',[(0,-2.76),(1.095,-2.76),(1.19,-2.6),(1.19,2.6),(1.095,2.76),(0,2.76)],white)
    for z in [-1.94,-.63,.64,1.96]:band('Circumferential weld',z,1.196,.024,silver,1.174)
    for a in angles(8,pi/8):
        pipe('Seam',[point(a,1.189,-2.5),point(a,1.189,2.5)],.006,silver)
    for a in [pi/2,-pi/2]:
        box('Feed raceway',a,1.199,0,.148,.078,5.09,steel)
        for z in [-2.4,-1.31,0,1.31,2.4]:
            box('Strap',a,1.218,z,.19,.05,.062,silver)
    for a in [0,pi]:
        plate(a,1.196,1.32,.584,.29,'M-06')
        box('Datum',a,1.174,.98,.58,.057,.058,amber)
        for i in range(10):box('Gauge',a,1.192,.39-i*.16,.134 if i%3==0 else .07,.022,.022,dark,0)
        for i in range(3):
            band('Fill union',0,.097-i*.024,.022,[dark,silver,bronze][i],0,24,point(a,1.191+i*.021,-1.54),(pi/2,0,a))
def ring():
    for sign in [-1,1]:
        flange(sign*.355)
        band('Carrier',sign*.239,1.202,.15,steel,1.056)
        band('Witness stripe',sign*.138,1.222,.06,amber,1.066)
    band('Split seam',0,1.152,.226,dark,1.071)
    for a in angles(24,pi/24):
        box('Lock bridge',a,1.165,0,.138,.121,.503,silver,.013)
        box('Release shoe',a,1.22,0,.17,.042,.144,amber)
        for z in [-.191,.191]:
            band('Lock bolt',0,.034,.025,dark,0,6,point(a,1.231,z),(pi/2,0,a))
    for a in angles(4):plate(a,1.19,0,.156,.132,'25')
def engine():
    flange(1.555)
    band('Load plate',1.456,1.2,.13,dark)
    band('Manifold',1.32,.83,.18,silver,.415)
    band('Injector',1.154,.515,.184,bronze)
    band('Pressure jacket',.783,.431,.61,steel)
    for a in angles(36):
        pipe('Coolant return',[point(a,.43,.506),point(a,.43,1.072)],.017,bronze)
    for z in [.48,.6,.94,1.064]:band('Chamber clamp',z,.467,.052,silver,.428)
    for a in angles(8,pi/8):
        pipe('Thrust strut',[point(a,1.077,1.409),point(a,.453,.481)],.055,steel)
        for r,z in [(1.075,1.36),(.46,.534)]:
            box('Clevis',a,r,z,.154,.174,.153,silver,.024)
    for a in angles(2,1.32):
        for z,r,h,m in [(1.11,.208,.52,dark),(.772,.243,.204,silver),(.62,.17,.148,bronze)]:
            band('Pump',z,r,h,m,0,32,point(a,.807,0))
        for z in [.71,.86,1.2]:band('Pump seam',z,.26,.044,steel,0,32,point(a,.807,0))
        pipe('Feed line',[point(a,.81,.64),point(a,.81,.37),point(a,.737,.27),point(a,.49,.19)],.084,silver)
        pipe('Bypass',[point(a+.13,.82,.795),point(a+.39,.96,.795),point(a+.49,.96,.984),point(a+.49,.96,1.38)],.048,bronze)
    for a in angles(3,.06):
        pipe('Actuator',[point(a,.94,1.38),point(a,.73,-.49)],.039,silver)
        pipe('Hydraulic sleeve',[point(a,.92,1.27),point(a,.816,.361)],.075,dark)
        for z,r in [(1.26,.92),(.39,.825),(-.48,.73)]:
            box('Actuator lug',a,r,z,.178,.16,.123,steel)
    # Open nozzle with continuous throat, internal refractory liner and rolled lip.
    outer=[(1.066,-1.6),(1.066,-1.54),(1.005,-1.30),(.91,-1.02),(.802,-.77),(.677,-.52),(.53,-.29),(.382,-.1),(.32,.03),(.309,.119),(.338,.206),(.432,.42),(.432,.49)]
    nozzle=lathe('Bell',outer+[(r-.041,z) for r,z in reversed(outer)],bronze,96)
    nozzle.data.materials.append(carbon)
    for f in nozzle.data.polygons:
        if 13*96<=f.index<25*96:f.material_index=1
    band('Injector face',.448,.397,.025,carbon)
    for i in [0,2,4,6,8,10]:
        r,z=outer[i]
        band('Cooling ring',z+.026,r+.018,.052,steel,r-.028,80)
    for a in angles(32):
        pipe('Channel',[point(a,r+.002,z) for r,z in outer[1:9]],.009,dark)
    for a in angles(2,pi/2):
        pipe('Regen loop',[point(a,r+.053,z) for r,z in outer[1:8]]+[point(a,.48,.22),point(a,.53,.38),point(a,.75,.38)],.038,silver)
    band('Throat',.31,.432,.072,gold,.364)
    plate(0,1.192,1.455,.43,.113,'FORGE')
parts=[('pod_mk2',2.6,pod),('decoupler_m',.8,ring),('tank_m',6.,tank),('engine_forge',3.2,engine)]
def coll(name):
    c=b.data.collections.new(name);scene.collection.children.link(c)
    return c
sources=[]; assembled=[]; info=[]
# Evaluate bevels, pipes and lettering without destroying the editable originals.
for pid,H,build in parts:
    group=coll('EDIT  '+pid)
    build()
    b.context.view_layer.update()
    dep=b.context.evaluated_depsgraph_get()
    copy=[]
    for obj in list(group.objects):
        me=b.data.meshes.new_from_object(obj.evaluated_get(dep),depsgraph=dep)
        o=b.data.objects.new('Bake',me)
        scene.collection.objects.link(o)
        me.transform(obj.matrix_world)
        copy.append(o)
    b.ops.object.select_all(action='DESELECT')
    for o in copy:o.select_set(True)
    b.context.view_layer.objects.active=copy[0]
    b.ops.object.join()
    o=copy[0];o.name=pid;o.data.name=pid
    # One mesh per component, UV0 for texture authoring.
    b.ops.object.mode_set(mode='EDIT')
    b.ops.mesh.select_all(action='SELECT')
    b.ops.uv.smart_project(angle_limit=radians(55),island_margin=.002,scale_to_bounds=True)
    b.ops.object.mode_set(mode='OBJECT')
    b.context.view_layer.update()
    xy=max(math.hypot(*v.co[:2]) for v in o.data.vertices)
    zs=[v.co.z for v in o.data.vertices]
    assert abs(min(zs)+H/2)<.0001 and abs(max(zs)-H/2)<.0001 and xy<=1.2501,(pid,xy,min(zs),max(zs))
    o['part_id']=pid
    o['height_m']=H
    o['diameter_m']=2.5
    o.data.calc_loop_triangles()
    entry=dict(id=pid,height_m=H,diameter_m=2.5,triangles=len(o.data.loop_triangles),material_slots=[m.name for m in o.data.materials],
               top_m=[0,0,H/2],bottom_m=[0,0,-H/2])
    if pid=='engine_forge':entry['thrust_axis']=[0,0,1]
    info.append(entry)
    group.hide_render=True;group.hide_viewport=True
    sources.append(group)
    assembled.append(o)
    print('PART',entry,flush=True)
    def export(path):
        b.ops.export_scene.gltf(filepath=str(path),export_format='GLB',use_selection=True,
          export_yup=True,export_extras=True,export_animations=False,export_tangents=True)
    export(out/(pid+'.glb'))
    # Existing instance transforms already encode full width, depth and height.
    scale=Matrix.Diagonal((2.5,2.5,H,1))
    del o['height_m'], o['diameter_m']
    o.data.transform(scale.inverted())
    b.context.view_layer.update()
    b.ops.export_scene.fbx(filepath=str(out/('SM_'+pid+'.fbx')),use_selection=True,object_types={'MESH'},
       apply_unit_scale=True,apply_scale_options='FBX_SCALE_UNITS',axis_forward='-Y',axis_up='Z',mesh_smooth_type='FACE',bake_anim=False)
    o.data.transform(scale)
    o['height_m']=H;o['diameter_m']=2.5
z=-sum(H for _,H,_ in parts)*.5
for o,entry in zip(reversed(assembled),reversed(info)):
    o.location.z=z+entry['height_m']/2
    entry['stack_z_m']=round(o.location.z,6)
    z+=entry['height_m']
    o.select_set(True)
b.context.view_layer.update()
export(out/'CF25_stack.glb')
(out/'parts.json').write_text(json.dumps(info,indent=2),encoding='utf8')
b.ops.object.select_all(action='DESELECT')
group=coll('Studio')
def light(name,xyz,power,size,color,target=(0,0,0)):
    data=b.data.lights.new(name,'AREA');data.energy=power;data.shape='DISK';data.size=size;data.color=color
    o=b.data.objects.new(name,data);group.objects.link(o);o.location=xyz
    o.rotation_euler=(Vector(target)-o.location).to_track_quat('-Z','Y').to_euler()
light('Warm key',(-4,-6,7),1700,5,(1,.89,.76))
light('Blue rim',(3,3,5),2100,4,(.64,.79,1))
light('Strip',(7,-3,1),900,4,(.82,.9,1))
light('Nozzle bounce',(-3,-3,-5),550,3,(.93,.72,.57))
cam=b.data.objects.new('Studio camera',b.data.cameras.new('Studio lens'));group.objects.link(cam)
scene.camera=cam;cam.data.type='ORTHO'
scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG'
scene.render.film_transparent=True
def pose(xyz,target,scale,w,h):
    cam.location=xyz;cam.rotation_euler=(Vector(target)-cam.location).to_track_quat('-Z','Y').to_euler()
    cam.data.ortho_scale=scale;scene.render.resolution_x=w;scene.render.resolution_y=h
def render(name):
    scene.render.filepath=str(out/(name+'.png'));b.ops.render.render(write_still=True)
pose((6,-19,4),(0,0,0),14,680,1540)
scene.render.use_file_extension=True
b.context.preferences.filepaths.save_version=0
(out/'materials.json').write_text(json.dumps({name:dict(rgb=list(m.diffuse_color[:3]),
    metal=m.node_tree.nodes['Principled BSDF'].inputs['Metallic'].default_value,
    rough=m.node_tree.nodes['Principled BSDF'].inputs['Roughness'].default_value)
    for name,m in materials.items()},indent=2),encoding='utf8')
b.ops.wm.save_as_mainfile(filepath=str(out/'CF25.blend'),compress=True)
render('stack')
for o in assembled:o.hide_render=True
for o,entry in zip(assembled,info):
    o.hide_render=False;o.location.z=0
    engine_view=o.name=='engine_forge'
    scale=max(3.4,entry['height_m']*1.22)
    pose((4,-10,-4.9 if engine_view else 4.6),(0,0,0),scale if not engine_view else 4.65,900,900)
    render(o.name)
    o.hide_render=True
