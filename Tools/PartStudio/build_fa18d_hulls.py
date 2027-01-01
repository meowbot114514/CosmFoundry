"""Fit compact, mirror-symmetric convex collision hulls to the F/A-18D model.

  python Tools/PartStudio/build_fa18d_hulls.py \
      --mesh Art/CF25R/fa18d/work/fa18d_detailed.npz \
      --meta Art/CF25R/fa18d/work/fa18d_detailed.json \
      --out  Art/CF25R/fa18d/fa18d_collision_hulls.json \
      --plot Art/CF25R/fa18d/verification/fa18d_collision_hulls.png

The 21 hulls cover the airframe by functional regions (fuselage stations,
intakes, LEX, inner/outer wings, stabilators, vertical tails, two nozzle
bodies, and three landing-gear groups).  Pair hulls are built from the union
of the right-side point cloud and the mirrored left-side cloud and are stored
as exact y-mirrors.  Vertices are in the part frame (+X up, +Y right span,
+Z nose, bbox centre at origin), metres.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import sys

import numpy as np
from scipy.spatial import ConvexHull, cKDTree

EPS = 0.01
MAXV = 80
MIRROR = np.array([1.0, -1.0, 1.0])
GEAR_L_PREFIX = ('Door.Main.Aft.L', 'Door.Main.In.L', 'Door.Main.Out.L', 'Door.Main.Shutter.L',
                 'Strut.L', 'Knee.L', 'Oleo.L', 'Scissor.L', 'Truck.L', 'Wheel.L', 'Brakepack.L',
                 'Strut.Cables.L', 'Torque.Pins.L')
GEAR_R_PREFIX = tuple(p[:-1] + 'R' if p.endswith('.L') else p for p in GEAR_L_PREFIX)
GEAR_N_PREFIX = ('Door.N.', 'Strut.N', 'Oleo.N', 'Scissor.N', 'Steer.N', 'Launchbar', 'NoseStay.',
                 'Wheel.N.', 'NoseStay.Lugs')

PAIRS = [('IntakeL', 'IntakeR'), ('LEXL', 'LEXR'), ('WingInnerL', 'WingInnerR'),
         ('WingOuterL', 'WingOuterR'), ('StabilatorL', 'StabilatorR'),
         ('VerticalTailL', 'VerticalTailR'), ('NozzleL', 'NozzleR'), ('GearL', 'GearR')]
PAIR_LEFT = {l for l, _ in PAIRS}
PAIR_RIGHT = {r for _, r in PAIRS}
PAIR_OF = {}
for l, r in PAIRS:
    PAIR_OF[l] = r
    PAIR_OF[r] = l
CENTER = ('FuselageNose', 'FuselageCockpit', 'FuselageCenter', 'FuselageAft', 'GearNose')
ORDER = ['FuselageNose', 'FuselageCockpit', 'FuselageCenter', 'FuselageAft',
         'IntakeL', 'IntakeR', 'LEXL', 'LEXR', 'WingInnerL', 'WingInnerR',
         'WingOuterL', 'WingOuterR', 'StabilatorL', 'StabilatorR',
         'VerticalTailL', 'VerticalTailR', 'NozzleL', 'NozzleR', 'GearNose', 'GearL', 'GearR']


def side_of_name(n):
    tail = n.split('.')[-1]
    return 'L' if tail == 'L' else 'R'


def obj_special_group(name, bmin, bmax):
    """Return (group, split_lex) for an object name; group None => generic bins."""
    if name.startswith(('Strake.L', 'Strake.R')):
        return ('LEX', True)
    if name.startswith(('Wing.Outer', 'Hardware.Wing.Outer', 'Fold.Wing', 'Cove.Outer', 'LE.Outer',
                        'Aileron', 'Tongue.Aileron', 'Hardware.Aileron', 'Bracket.Aileron',
                        'Markings.Wing', 'Pylon.Tip', 'Wingtip.Trim', 'Hardware.LE.Outer')):
        s = side_of_name(name)
        return ('WingOuter' + s, False)
    if name.startswith(('Wing.Inner', 'Hardware.Wing.Inner', 'Fold.Spar', 'Cove.Inner', 'LE.Inner',
                        'Flap', 'Tongue.Flap', 'Hardware.Flap', 'Bracket.Flap', 'Hardware.LE.Inner',
                        'Pylon.Inboard', 'Pylon.Outboard')):
        s = side_of_name(name)
        return ('WingInner' + s, False)
    if name.startswith(('Stabilator', 'Hardware.Stabilator')):
        return ('Stabilator' + side_of_name(name), False)
    if name.startswith(('Fin.', 'Hardware.Fin', 'Rudder', 'Hardware.Rudder', 'Markings.Fin',
                        'Markings.Rudder', 'Fin.Cap', 'Hardware.Fin.Cap', 'Tail.Fairing')):
        return ('VerticalTail' + side_of_name(name), False)
    if name.startswith(('Louvre.Fore', 'Louvre.Aft')):
        return (None, False)  # nose/aft cooling louvres belong to the fuselage stations
    if name.startswith(('Intake.', 'Cowl.', 'Divider.', 'Louvre.', 'Fan.')):
        return ('Intake' + side_of_name(name), False)
    if name.startswith(('Petal.', 'Seal.', 'Collar.', 'Liner.', 'Tailpipe.', 'Turbine.')):
        # engine side: names carry .L/.R before the index (Petal.L.01)
        if '.L' in name:
            s = 'L'
        elif '.R' in name:
            s = 'R'
        else:
            s = 'L' if (bmin[0] + bmax[0]) < 0 else 'R'
        return ('Nozzle' + s, False)
    if name.startswith(GEAR_L_PREFIX):
        return ('GearL', False)
    if name.startswith(GEAR_R_PREFIX):
        return ('GearR', False)
    if name.startswith(GEAR_N_PREFIX):
        return ('GearNose', False)
    return (None, False)


def hull_volume_centroid(pts, hull):
    tris = hull.simplices
    a, b, c = pts[tris[:, 0]], pts[tris[:, 1]], pts[tris[:, 2]]
    r = pts[hull.vertices].mean(axis=0)
    vol6 = np.abs(np.einsum('ij,ij->i', a - r, np.cross(b - r, c - r)))
    vol = vol6.sum() / 6.0
    cent = (((r + a + b + c) / 4.0) * (vol6[:, None] / 6.0)).sum(axis=0) / max(vol, 1e-12)
    area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1).sum()
    return float(vol), cent, float(area)


def greedy_cover(pts, eps=EPS, maxv=MAXV, symmetric=False):
    dirs = []
    for sx in (-1, 0, 1):
        for sy in (-1, 0, 1):
            for sz in (-1, 0, 1):
                if sx == sy == sz == 0:
                    continue
                d = np.array([sx, sy, sz], float)
                dirs.append(d / np.linalg.norm(d))
    sel = {int(np.argmax(pts @ d)) for d in dirs}
    mir = None
    if symmetric:
        tree = cKDTree(pts)
        _, idx = tree.query(pts * MIRROR)
        mir = {i: int(idx[i]) for i in range(len(pts))}
        for i in list(sel):
            sel.add(mir[i])
    while True:
        sv = pts[sorted(sel)]
        if len(sv) < 4:
            sel |= {int(i) for i in ConvexHull(pts).vertices[:4]}
            continue
        sh = ConvexHull(sv)
        viol = pts @ sh.equations[:, :3].T + sh.equations[:, 3]
        mx = viol.max(axis=1)
        worst = int(np.argmax(mx))
        if mx[worst] <= eps or len(sel) >= maxv:
            return sorted(sel), float(mx.max()), sh
        sel.add(worst)
        if symmetric:
            sel.add(mir[worst])


def fmt_float(x):
    return ('%.4f' % x).rstrip('0').rstrip('.')


def write_inl(path, hulls, total_vol, max_out, coverage):
    lines = []
    lines.append('// Generated by Tools/PartStudio/build_fa18d_hulls.py from fa18d_collision_hulls.json.')
    lines.append('// Art/CF25R/fa18d model, %d convex hulls, %d vertices, %.2f m3 total hull volume.' % (
        len(hulls), sum(h['vertex_count'] for h in hulls), total_vol))
    lines.append('// Coordinates: part frame metres (+X up, +Y right span, +Z nose), bbox centre at origin.')
    lines.append('namespace CosmFA18DCollisionHulls')
    lines.append('{')
    lines.append('\tstruct FHullRange { int32 First; int32 Count; double VolumeM3; };')
    pts = []
    ranges = []
    for h in hulls:
        first = len(pts)
        for v in h['vertices']:
            pts.append(v)
        ranges.append((first, len(h['vertices']), h['volume_m3'], h['name']))
    lines.append('\tstatic const double GPoints[][3] = {')
    for i in range(0, len(pts), 3):
        chunk = pts[i:i + 3]
        s = ', '.join('{ %s, %s, %s }' % (fmt_float(v[0]), fmt_float(v[1]), fmt_float(v[2])) for v in chunk)
        lines.append('\t\t' + s + (',' if i + 3 < len(pts) else ''))
    lines.append('\t};')
    lines.append('\tstatic const FHullRange GHulls[] = {')
    for i, (first, count, vol, name) in enumerate(ranges):

        lines.append('\t\t{ %d, %d, %s }%s // %s' % (first, count, fmt_float(vol), ',' if i + 1 < len(ranges) else '', name))
    lines.append('\t};')
    lines.append('\tstatic const int32 GHullCount = %d;' % len(ranges))
    lines.append('\tstatic const double GTotalVolumeM3 = %s;' % fmt_float(total_vol))
    lines.append('\tstatic const double GCoverageMaxOutsideM = %s;' % fmt_float(max_out))
    lines.append('\tstatic const double GCoverageFraction = %s;' % fmt_float(coverage))
    lines.append('}')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--mesh', default='Art/CF25R/fa18d/work/fa18d_detailed.npz')
    ap.add_argument('--meta', default='Art/CF25R/fa18d/work/fa18d_detailed.json')
    ap.add_argument('--out', default='Art/CF25R/fa18d/fa18d_collision_hulls.json')
    ap.add_argument('--inl', default='Plugins/CosmVessel/Source/CosmVessel/Private/CosmFA18DCollisionHulls.inl')
    ap.add_argument('--plot', default='Art/CF25R/fa18d/verification/fa18d_collision_hulls.png')
    args = ap.parse_args()
    d = np.load(args.mesh)
    V_art = d['verts'].astype(np.float64)
    T = d['tris'].astype(np.int64)
    meta = json.load(open(args.meta, encoding='utf-8'))
    src = meta['objects']
    xc = (V_art[:, 0].min() + V_art[:, 0].max()) * 0.5
    yc = (V_art[:, 1].min() + V_art[:, 1].max()) * 0.5
    zc = (V_art[:, 2].min() + V_art[:, 2].max()) * 0.5
    V = np.stack([V_art[:, 2] - zc, V_art[:, 0] - xc, -(V_art[:, 1] - yc)], axis=1)
    assert len(T) == sum(o['tris'] for o in src)
    # map triangles to objects
    obj_of_tri = np.empty(len(T), np.int32)
    for i, o in enumerate(src):
        obj_of_tri[o['t0']:o['t0'] + o['tris']] = i
    cent = V[T].mean(axis=1)
    groups = {g: [] for g in ORDER}
    special = {}
    for i, o in enumerate(src):
        g, split = obj_special_group(o['name'], o['bbox_min'], o['bbox_max'])
        special[i] = (g, split)
    for i in range(len(T)):
        oi = obj_of_tri[i]
        o = src[oi]
        g, split = special[oi]
        c = cent[i]
        if split:  # Strake.L/R: forward part is LEX, wing-root glove goes to center fuselage
            if c[2] > 0.0:  # part Z > 0 is forward (art y < ~0)
                g = 'LEXL' if o['name'].endswith('.L') else 'LEXR'
            else:
                g = 'FuselageCenter'
        elif g is None:
            # generic fuselage bins using triangle centroid part Z (+ forward)
            z = c[2]
            if z > 5.75:
                g = 'FuselageNose'
            elif z > -0.85:
                g = 'FuselageCockpit'
            elif z > -3.05:
                g = 'FuselageCenter'
            else:
                g = 'FuselageAft'
        groups[g].append(i)
    # Build canonical clouds
    clouds = {}
    for g in ORDER:
        tis = np.asarray(groups[g], dtype=np.int64)
        assert len(tis) > 0, ('empty hull group', g)
        pts = V[np.unique(T[tis].reshape(-1))]
        if g in PAIR_LEFT:
            continue
        if g in PAIR_RIGHT:
            # Build the hull from the right-side cloud plus the mirrored left
            # cloud, so both sides share one canonical, strictly mirrored shape.
            lp = PAIR_OF[g]
            lt = np.asarray(groups[lp], dtype=np.int64)
            lpts = V[np.unique(T[lt].reshape(-1))]
            pts = np.vstack([pts, lpts * MIRROR])
        else:
            # Centreline bodies are closed under y -> -y; keep mirrored pairs.
            pts = np.vstack([pts, pts * MIRROR])
        clouds[g] = pts
    hulls = []
    sel_map = {}
    total_vol = 0.0
    for g in ORDER:
        if g in PAIR_LEFT:
            continue
        pts = clouds[g]
        sym = g not in PAIR_RIGHT
        sel_idx, max_out, sh = greedy_cover(pts, symmetric=sym)
        sv = pts[sel_idx]
        names = [(g, sv)] if g not in PAIR_RIGHT else [(g, sv), (PAIR_OF[g], sv * MIRROR)]
        for nm, verts in names:
            hv, hc, ha = hull_volume_centroid(verts, ConvexHull(verts))
            sel_map[nm] = verts
            total_vol += hv
            tis = np.asarray(groups[nm], dtype=np.int64)
            hulls.append({
                'name': nm, 'triangles': int(len(tis)), 'vertex_count': int(len(verts)),
                'vertices': verts.round(4).tolist(), 'volume_m3': round(hv, 4),
                'area_m2': round(ha, 3), 'centroid': hc.round(4).tolist(),
                'max_outside_m': round(float(max_out), 5),
            })
    # order hulls by ORDER
    by_name = {h['name']: h for h in hulls}
    hulls = [by_name[n] for n in ORDER]
    # symmetry assert
    sym_err = 0.0
    for l, r in PAIRS:
        vl, vr = np.array(by_name[l]['vertices']), np.array(by_name[r]['vertices'])
        m = vr * MIRROR
        for p in vl:
            sym_err = max(sym_err, float(np.min(np.linalg.norm(m - p, axis=1))))
    for g in CENTER:
        v = np.array(by_name[g]['vertices'])
        m = v * MIRROR
        for p in v:
            sym_err = max(sym_err, float(np.min(np.linalg.norm(m - p, axis=1))))
    # coverage of all unique vertices
    inside = np.zeros(len(V), dtype=bool)
    minv = np.full(len(V), 1e9)
    for g, sv in sel_map.items():
        sh = ConvexHull(sv)
        mx = (V @ sh.equations[:, :3].T + sh.equations[:, 3]).max(axis=1)
        inside |= (mx <= EPS + 1e-4)
        minv = np.minimum(minv, mx)
    coverage = float(inside.mean())
    out = {
        'schema': 'cosmfoundry.fa18d_collision_hulls', 'schema_version': 1, 'units': 'metres',
        'frame': '+X up, +Y right span, +Z nose; bbox centre at origin (same as FCosmAirframeComponent)',
        'source': 'Art/CF25R/fa18d/FA18D_source.blend via Tools/PartStudio/export_fa18d_mesh.py',
        'hull_eps_m': EPS, 'hull_max_vertices': MAXV, 'hull_count': len(hulls),
        'symmetry_max_error_m': round(sym_err, 6),
        'coverage': {'inside_fraction': coverage, 'max_outside_m': float(minv.max()),
                     'p99_outside_m': float(np.percentile(minv, 99))},
        'total_hull_volume_m3': round(total_vol, 3),
        'single_box_volume_m3': round(4.660 * 11.430 * 17.067, 2),
        'total_hull_vertices': int(sum(h['vertex_count'] for h in hulls)),
        'source_center_art': [float(xc), float(yc), float(zc)],
        'hulls': hulls,
    }
    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    json.dump(out, open(args.out, 'w', encoding='utf-8'), indent=1)
    os.makedirs(os.path.dirname(os.path.abspath(args.inl)), exist_ok=True)
    write_inl(args.inl, hulls, total_vol, float(minv.max()), coverage)
    print('FA18D hulls:', len(hulls), 'vertices', out['total_hull_vertices'], 'volume %.2f m3 (%.1f%% of box %.1f)' % (
        total_vol, 100 * total_vol / out['single_box_volume_m3'], out['single_box_volume_m3']))
    print('coverage %.3f%% inside %.1f mm, max outside %.4f m, symmetry error %.6f m' % (
        100 * coverage, EPS * 1000, float(minv.max()), sym_err))
    for h in hulls:
        print('  %-14s tris=%6d verts=%3d vol=%7.3f centroid=(%.2f, %.2f, %.2f)' % (
            h['name'], h['triangles'], h['vertex_count'], h['volume_m3'], *h['centroid']))
    # plot top/side/front views
    if args.plot:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        from scipy.spatial import ConvexHull as CH
        rng = np.random.default_rng(3)
        Vs = V[rng.choice(len(V), size=min(40000, len(V)), replace=False)]
        colors = plt.cm.tab20(np.linspace(0, 1, len(hulls)))
        fig, axes = plt.subplots(1, 3, figsize=(18, 5.6))
        views = [(1, 2, 'Top: span Y / nose Z'), (2, 0, 'Side: nose Z / up X'), (1, 0, 'Front: span Y / up X')]
        for ax, (a, b, title) in zip(axes, views):
            ax.scatter(Vs[:, a], Vs[:, b], s=0.15, c='#bbbbbb', alpha=0.5, linewidths=0)
            for col, h in zip(colors, hulls):
                sv = np.array(h['vertices'])
                hull = CH(sv)
                edges = set()
                for tri in hull.simplices:
                    for k in range(3):
                        edges.add(tuple(sorted((int(tri[k]), int(tri[(k + 1) % 3])))))
                for i, j in edges:
                    ax.plot([sv[i, a], sv[j, a]], [sv[i, b], sv[j, b]], '-', color=col, lw=0.6, alpha=0.9)
                c = np.array(h['centroid'])
                ax.text(c[a], c[b], h['name'], fontsize=5.5, ha='center', va='center')
            ax.set_title(title, fontsize=9)
            ax.set_aspect('equal')
            ax.grid(True, alpha=0.2, lw=0.3)
        fig.suptitle('F/A-18D detailed mesh (gray) + %d convex collision hulls' % len(hulls), fontsize=10)
        fig.tight_layout()
        os.makedirs(os.path.dirname(os.path.abspath(args.plot)), exist_ok=True)
        fig.savefig(args.plot, dpi=150)
        print('wrote', args.plot)


if __name__ == '__main__':
    main()
