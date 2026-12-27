"""CF25R adapters, metres, same orthographic scale."""
import sys
from pathlib import Path
import bpy

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import cf25r_kit as K

root = here.parents[1] / 'Art' / 'CF25R'
scene = K.init_scene('CF25R adapter series', exposure=-.8)
st = K.Studio(floor_z=-.002,lights_scale=1.13)
scene.cycles.samples = 10
st.cam.data.type = 'ORTHO'
st.cam.data.ortho_scale = 9.6
for name,x in [('adapter_s',-3.56),('adapter',-1.28),('adapter_l',2.27)]:
    with bpy.data.libraries.load(str(root/name/(name+'.blend'))) as (_, dst):
        dst.objects = [name]
    obj = dst.objects[0]
    scene.collection.objects.link(obj)
    bpy.context.view_layer.update()
    obj.location = (x,0,obj.dimensions.z/2)
    obj.rotation_euler.z = {'adapter_s':-1.02,'adapter':-.68,'adapter_l':-.51}[name]
st.render(root, 'CF25R_Adapters', (0,-14,6.8),(0,0,.68),50,1800,630)
