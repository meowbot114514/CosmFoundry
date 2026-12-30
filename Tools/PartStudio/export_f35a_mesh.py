"""Blender headless export of the detailed F-35A model (F35A.blend) for
compact rigid-body collision hull extraction.

Run:
  blender --background Art/CF25R/f35a/F35A.blend \
    --python Tools/PartStudio/export_f35a_mesh.py -- \
    --out Art/CF25R/f35a/work/f35a_detailed_mesh.npz \
    --meta Art/CF25R/f35a/work/f35a_detailed_mesh.json

Converts every mesh object of the aircraft collections to the part frame used
by the catalog asset (Tools/PartStudio/build_f35a.py):
    part X = up, part Y = span, part Z = nose; bbox centre at the origin.
"""
import bpy, json, os, sys
from mathutils import Vector
import numpy as np

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
import argparse
ap = argparse.ArgumentParser()
ap.add_argument("--out", default=r"Art/CF25R/f35a/work/f35a_detailed_mesh.npz")
ap.add_argument("--meta", default=r"Art/CF25R/f35a/work/f35a_detailed_mesh.json")
args = ap.parse_args(argv)
for p in (args.out, args.meta):
    os.makedirs(os.path.dirname(os.path.abspath(p)), exist_ok=True)

EXCLUDE_COLLECTIONS = {"90 • STUDIO  /  Cycles"}
col_objs = []
for c in bpy.data.collections:
    if c.name in EXCLUDE_COLLECTIONS:
        continue
    for o in c.objects:
        if o.type == 'MESH' and len(o.data.vertices) > 0:
            col_objs.append((c.name, o))
seen = set()
items = []
for cname, o in col_objs:
    if o.name in seen:
        continue
    seen.add(o.name)
    items.append((cname, o))

verts_list, tris_list, meta = [], [], []
voff = 0
for cname, o in items:
    me = o.data
    mw = o.matrix_world
    vs = np.array([mw @ v.co for v in me.vertices], dtype=np.float64)
    part = np.empty_like(vs)
    part[:, 0] = vs[:, 2]    # up
    part[:, 1] = vs[:, 1]    # span
    part[:, 2] = -vs[:, 0]   # nose
    me.calc_loop_triangles()
    tris = np.array([tuple(t.vertices) for t in me.loop_triangles], dtype=np.int32)
    if len(tris) == 0:
        continue
    verts_list.append(part.astype(np.float32))
    tris_list.append(tris + voff)
    meta.append({"name": o.name, "collection": cname, "voff": voff,
                 "nverts": len(part), "ntris": len(tris)})
    voff += len(part)

V = np.vstack(verts_list)
T = np.vstack(tris_list)
lo, hi = V.min(axis=0), V.max(axis=0)
center = 0.5 * (lo + hi)
V = (V - center).astype(np.float32)
np.savez_compressed(args.out, verts=V, tris=T)
json.dump({"center": center.tolist(), "objects": meta}, open(args.meta, "w"))
print("EXPORT verts", len(V), "tris", len(T), "bbox", (lo - center).round(3), (hi - center).round(3))
print("WROTE", args.out, args.meta)
