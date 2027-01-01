"""Export the rest-pose F/A-18D source mesh for offline collision-hull fitting.

  blender --background --python Tools/PartStudio/export_fa18d_mesh.py -- \
      --blend Art/CF25R/fa18d/FA18D_source.blend \
      --out Art/CF25R/fa18d/work/fa18d_detailed

Writes <out>.npz (world-space art-frame vertices/triangles) and <out>.json
(per-object triangle ranges, collections, parents, channels).  Art frame:
X = right span, Y = aft, Z = up; nose points -Y.
"""
import argparse
import json
import sys
from pathlib import Path

import bpy
import numpy as np


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--blend', required=True)
    ap.add_argument('--out', required=True)
    args = ap.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
    bpy.ops.wm.open_mainfile(filepath=str(Path(args.blend).resolve()))
    scene = bpy.context.scene
    scene.frame_set(1)
    bpy.context.view_layer.update()
    deps = bpy.context.evaluated_depsgraph_get()
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)

    verts_all, tris_all, objects = [], [], []
    v0, t0 = 0, 0
    for o in sorted(bpy.data.objects, key=lambda x: x.name):
        if o.type != 'MESH':
            continue
        ev = o.evaluated_get(deps)
        me = ev.to_mesh()
        nv, nt = len(me.vertices), len(me.loop_triangles)
        if nv == 0 or nt == 0:
            ev.to_mesh_clear()
            continue
        me.calc_loop_triangles()
        nt = len(me.loop_triangles)
        co = np.empty(nv * 3, np.float32)
        me.vertices.foreach_get('co', co)
        co = co.reshape(nv, 3)
        M = np.array(o.matrix_world, dtype=np.float64)
        w = co.astype(np.float64) @ M[:3, :3].T + M[:3, 3]
        tv = np.empty(nt * 3, np.int32)
        me.loop_triangles.foreach_get('vertices', tv)
        T = tv.reshape(nt, 3)
        lo, hi = w.min(0), w.max(0)
        wl = M[:3, 3]
        cols = [c.name for c in o.users_collection]
        objects.append({
            'name': o.name, 'collection': cols[0] if cols else '', 'collections': cols,
            'parent': o.parent.name if o.parent else None,
            'channel': o.get('channel'),
            'custom': {k: str(o[k]) for k in o.keys() if k != '_RNA_UI'},
            'verts': nv, 'tris': nt, 'v0': v0, 't0': t0,
            'bbox_min': lo.round(5).tolist(), 'bbox_max': hi.round(5).tolist(),
            'pivot': [round(float(x), 5) for x in wl],
            'materials': [m.name if m else '' for m in me.materials],
        })
        verts_all.append(w.astype(np.float32))
        tris_all.append((T + v0).astype(np.int32))
        v0 += nv
        t0 += nt
        ev.to_mesh_clear()
    V = np.concatenate(verts_all, axis=0)
    T = np.concatenate(tris_all, axis=0)
    np.savez_compressed(str(out) + '.npz', verts=V, tris=T)
    json.dump({'objects': objects, 'total_verts': int(len(V)), 'total_tris': int(len(T))},
              open(str(out) + '.json', 'w'), indent=1)
    print('FA18D DETAIL EXPORT', len(objects), 'objects', len(V), 'verts', len(T), 'tris')


if __name__ == '__main__':
    main()
