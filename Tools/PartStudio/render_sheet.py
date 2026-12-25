"""Render a comparison plate from the editable CF25 scene."""
import bpy as b
from pathlib import Path
import sys
from math import radians
from mathutils import Vector
out=Path(sys.argv[sys.argv.index('--')+1]).resolve()
b.ops.wm.open_mainfile(filepath=str(out/'CF25.blend'))
scene=b.context.scene
scene.render.film_transparent=False
scene.render.resolution_x=1800
scene.render.resolution_y=1040
scene.cycles.samples=24
cam=scene.camera
cam.location=(0,-28,0)
cam.rotation_euler=(radians(90),0,0)
cam.data.ortho_scale=18
def ink(name,rgb):
    m=b.data.materials.new(name);m.use_nodes=True
    nodes=m.node_tree.nodes;node=nodes.new('ShaderNodeEmission')
    node.inputs[0].default_value=(*rgb,1)
    m.node_tree.links.new(node.outputs[0],nodes.get('Material Output').inputs[0])
    return m
paper=ink('Paper',(.012,.022,.037))
grey=ink('Scale',(.066,.098,.132))
line=ink('Rule',(.032,.049,.069))
muted=ink('Muted',(.33,.46,.56))
snow=ink('White',(1.32,1.38,1.4))
gold=ink('Gold',(1,.47,.05))
def obj(data,mat,x,y,z):
    o=b.data.objects.new('Layout',data)
    scene.collection.objects.link(o);o.location=(x,y,z)
    data.materials.append(mat)
    o.visible_shadow=o.visible_diffuse=o.visible_glossy=False
    return o
def rect(x,z,w,h,m,y=3):
    me=b.data.meshes.new('Rule')
    me.from_pydata([(-w/2,0,-h/2),(w/2,0,-h/2),(w/2,0,h/2),(-w/2,0,h/2)],[],[(0,1,2,3)])
    obj(me,m,x,y,z)
def label(x,z,string,size,mat,align='LEFT'):
    d=b.data.curves.new('Legend','FONT');d.body=string;d.size=size;d.align_x=align;d.align_y='CENTER'
    o=obj(d,mat,x,-6,z);o.rotation_euler.x=radians(90)
rect(0,0,19,11,paper,4)
rect(-8.19,4.39,.085,.55,gold)
label(-7.92,4.39,'CF25    /    FLIGHT HARDWARE',.486,snow)
label(8.1,4.4,'COSMFOUNDRY     +     2.50 M SERIES      /      01',.22,muted,'RIGHT')
for z in [3.72,-3.74]:rect(0,z,16.45,.012,grey)
for x in [-4.15,0,4.15]:rect(x,-.04,.012,6.83,line)
for i,(name,title,num,h,tilt) in enumerate([
    ('pod_mk2','COMMAND POD','MK 2',2.6,-17),
    ('decoupler_m','DECOUPLER','TD-25',.8,-28),
    ('tank_m','PROPELLANT TANK','M-06',6,-12),
    ('engine_forge','MAIN ENGINE','FORGE',3.2,23)]):
    x=-6.19+4.13*i
    o=b.data.objects[name];o.location=(x,0,0)
    o.rotation_euler=(radians(-tilt),0,radians(-22 if i!=2 else -14))
    for k in range(-3,4):
        rect(x-1.85,k,.118 if not k else .067,.018,grey)
    label(x-1.77,-4.15,'0'+str(i+1),.205,gold)
    label(x-1.29,-4.15,title,.196,muted)
    label(x-1.77,-4.63,num,.345,snow)
    label(x+1.65,-4.61,f'{h:.2f} m',.21,muted,'RIGHT')
scene.render.filepath=str(out/'CF25.png')
b.ops.render.render(write_still=True)
