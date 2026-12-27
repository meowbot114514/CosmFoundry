"""Render the fixed-fin family at a common scale from its editable sources."""
import sys
from pathlib import Path
import bpy
from mathutils import Matrix

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import cf25r_kit as K

root = here.parents[1] / 'Art' / 'CF25R'
scene = K.init_scene('CF25R fixed fins', exposure=-.45)
st = K.Studio(floor_z=-.005, lights_scale=1.1)
scene.cycles.samples = 12
st.cam.data.type = 'ORTHO'
st.cam.data.ortho_scale = 13.9
cursor = -6.0
for name in ['winglet', 'fin_basic', 'fin_avionics', 'fin_large']:
    with bpy.data.libraries.load(str(root/name/(name+'.blend'))) as (_, dst):
        dst.objects = [name]
    obj = dst.objects[0]
    scene.collection.objects.link(obj)
    bpy.context.view_layer.update()
    w, span, chord = obj.dimensions
    # Local -Z to world +Y, local Y to world Z. The rail rests on the floor.
    obj.matrix_world = Matrix(((1,0,0,0),(0,0,-1,cursor+chord/2),(0,1,0,span/2),(0,0,0,1)))
    cursor += chord + .42
st.render(root, 'CF25R_Fins', (14,-4.5,5.2),(0,.1,1.48),50,1920,780)
