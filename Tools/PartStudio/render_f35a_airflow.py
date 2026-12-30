"""Verification renders of the opened F-35A intake / engine airflow path.

  blender --background Art/CF25R/f35a/F35A.blend \
      --python Tools/PartStudio/render_f35a_airflow.py -- --out Art/CF25R/f35a/verification

Produces Workbench material-colour views (fast, no lights): intake mouth,
nozzle interior, and Y=0 cutaway overviews. Colour code in cutaway:
orange = new S-duct + inlet plenum, light blue = fan/compressor/turbine rows,
red = flame holders + fuel spray ring, blue-grey = engine case/core, grey = nz.*
nozzle, green = DSI/Mantle, dark grey = original airframe.
"""
import argparse
import os
import sys

import bmesh
import bpy
from mathutils import Vector


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    args = ap.parse_args(argv)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    scene = bpy.context.scene
    for c in bpy.data.collections:
        if c.name.startswith('90'):
            for o in c.objects:
                o.hide_render = True
    for o in bpy.data.objects:
        if o.type != 'MESH':
            continue
        n = o.name
        if n.startswith('Airflow.'):
            o.color = (1.0, 0.55, 0.08, 1)
        elif n.startswith(('Engine.Fan', 'Engine.Compressor', 'Engine.Turbine')):
            o.color = (0.2, 0.75, 0.95, 1)
        elif n.startswith(('Engine.FlameHolders', 'Engine.FuelSpray')):
            o.color = (0.95, 0.25, 0.2, 1)
        elif n.startswith('Engine.'):
            o.color = (0.55, 0.6, 0.75, 1)
        elif n.startswith('nz.'):
            o.color = (0.75, 0.75, 0.75, 1)
        elif n.startswith('DSI.'):
            o.color = (0.35, 0.5, 0.4, 1)
        else:
            o.color = (0.28, 0.3, 0.34, 1)
    scene.render.engine = 'BLENDER_WORKBENCH'
    sh = scene.display.shading
    sh.light = 'STUDIO'
    sh.color_type = 'OBJECT'
    sh.show_shadows = False
    sh.show_cavity = True
    sh.cavity_type = 'BOTH'
    sh.cavity_ridge_factor = 1.0
    sh.cavity_valley_factor = 1.5
    scene.world.color = (0.12, 0.12, 0.13)
    scene.render.image_settings.file_format = 'PNG'
    cam_data = bpy.data.cameras.new('VerifyCam')
    cam = bpy.data.objects.new('VerifyCam', cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    def shot(name, loc, target, lens=50, ortho=None, res=(1100, 720)):
        cam.location = Vector(loc)
        cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
        cam_data.type = 'ORTHO' if ortho else 'PERSP'
        cam_data.lens = lens
        if ortho:
            cam_data.ortho_scale = ortho
        cam_data.clip_start = 0.01
        cam_data.clip_end = 200
        scene.render.resolution_x, scene.render.resolution_y = res
        scene.render.filepath = os.path.join(out, name + '.png')
        bpy.ops.render.render(write_still=True)
        print('F35A VERIFY SHOT', name, flush=True)

    shot('f35a_intake_mouth', (-6.2, -2.4, 0.75), (-3.1, -0.95, 0.02), 70)
    shot('f35a_nozzle_interior', (8.9, 0.0, 0.0), (6.0, 0.0, 0.0), 90)
    shot('f35a_nozzle_rear34', (7.9, 1.7, 0.75), (6.0, 0.0, 0.0), 75, res=(1100, 720))

    # Cutaway: remove the +Y half so the left-hand duct and engine are visible.
    for o in list(bpy.data.objects):
        if o.type != 'MESH':
            continue
        mw = o.matrix_world
        ys = [(mw @ Vector(c)).y for c in o.bound_box]
        if min(ys) >= -1e-4:
            o.hide_render = True
            continue
        if max(ys) <= 1e-4:
            continue
        bm = bmesh.new()
        bm.from_mesh(o.data)
        bm.verts.ensure_lookup_table()
        bm.edges.ensure_lookup_table()
        bm.faces.ensure_lookup_table()
        inv = mw.inverted()
        co = inv @ Vector((0, 0, 0))
        no = (inv.to_3x3().transposed() @ Vector((0, 1, 0))).normalized()
        bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], dist=1e-5,
                               plane_co=co, plane_no=no, clear_outer=True, clear_inner=False)
        bm.to_mesh(o.data)
        bm.free()
        o.data.update()
    shot('f35a_cutaway_full', (-0.05, 30, 0.35), (-0.05, 0, 0.35), ortho=15.8, res=(1700, 620))
    shot('f35a_cutaway_mid', (0.2, 30, 0.0), (0.2, 0, 0.0), ortho=9.0, res=(1500, 760))
    shot('f35a_cutaway_intake', (-2.4, 30, 0.0), (-2.4, 0, 0.0), ortho=4.6, res=(1300, 850))
    shot('f35a_cutaway_nozzle', (5.45, 30, 0.0), (5.45, 0, 0.0), ortho=4.2, res=(1300, 850))


if __name__ == '__main__':
    main()
