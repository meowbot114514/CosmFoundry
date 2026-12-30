"""Automated model <-> physics consistency evidence.

Reads the actual CF25R GLB triangle meshes and computes:
  * orthographic silhouette areas from the union of projected triangles
    (rasterised at RES pixels along the largest extent),
  * the convex hull volume / centroid / inertia,
  * 2-band convex decomposition data for parts whose single analytic proxy
    overestimates the model hull by >25%.

Outputs:
  Art/CF25R/model_consistency_evidence.json
  Plugins/CosmVessel/Source/CosmVessel/Private/CosmModelAeroAreas.inl
  Plugins/CosmVessel/Source/CosmVessel/Private/CosmPartMultiHulls.inl

Run: python Tools/PartStudio/model_consistency.py
"""
import json, math, re, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw
from scipy.spatial import ConvexHull

ROOT = Path(__file__).resolve().parents[2]
ART = ROOT / 'Art/CF25R'
VESSEL = ROOT / 'Plugins/CosmVessel/Source/CosmVessel/Private'
sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_model_consistency as audit

RES = 1024
LEG_PARTS = {'landing_leg', 'landing_leg_m', 'landing_leg_xl', 'cfp-000048'}
MULTIHULL_RATIO = 1.25


def glb_triangles(path: Path):
    raw = path.read_bytes()
    size = struct.unpack_from('<I', raw, 12)[0]
    doc = json.loads(raw[20:20 + size])
    blen = struct.unpack_from('<I', raw, 20 + size)[0]
    blob = memoryview(raw)[28 + size:28 + size + blen]

    def read_acc(idx):
        acc = doc['accessors'][idx]
        view = doc['bufferViews'][acc['bufferView']]
        start = view.get('byteOffset', 0) + acc.get('byteOffset', 0)
        comp = acc['componentType']
        ncomp = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[acc['type']]
        fmt = {5126: 'f', 5125: 'I', 5123: 'H', 5121: 'B'}[comp]
        dt = np.dtype('<' + fmt).itemsize
        stride = view.get('byteStride', dt * ncomp)
        out = np.zeros((acc['count'], ncomp), dtype=np.float64)
        for i in range(acc['count']):
            out[i] = struct.unpack_from('<' + str(ncomp) + fmt, blob, start + i * stride)
        return out

    tris = []
    for mesh in doc['meshes']:
        for prim in mesh['primitives']:
            pos = read_acc(prim['attributes']['POSITION']).reshape(-1, 3)
            p = np.column_stack([pos[:, 0], -pos[:, 2], pos[:, 1]])
            idx = (read_acc(prim['indices']).astype(np.int64).reshape(-1)
                   if 'indices' in prim else np.arange(len(p)))
            idx = idx[:len(idx) // 3 * 3].reshape(-1, 3)
            tris.append(p[idx])
    return np.concatenate(tris, axis=0)


def silhouette_area(tris, axes, res=RES):
    uv = tris[:, :, axes]
    lo = uv.reshape(-1, 2).min(axis=0)
    hi = uv.reshape(-1, 2).max(axis=0)
    span = hi - lo
    if span[0] <= 1e-9 or span[1] <= 1e-9:
        return 0.0
    scale = res / max(span)
    W = max(2, int(math.ceil(span[0] * scale)) + 1)
    H = max(2, int(math.ceil(span[1] * scale)) + 1)
    img = Image.new('1', (W, H), 0)
    dr = ImageDraw.Draw(img)
    for t in uv:
        pts = [((p[0] - lo[0]) * scale, (p[1] - lo[1]) * scale) for p in t]
        x0, y0 = pts[0]; x1, y1 = pts[1]; x2, y2 = pts[2]
        if abs((x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)) < 1e-6:
            continue
        dr.polygon(pts, fill=1)
    return float(np.asarray(img, dtype=np.uint8).sum()) / (scale * scale)


def hull_integrate(verts):
    """Volume, centroid and inertia per unit density about centroid (3x3)."""
    tris = ConvexHull(verts).simplices
    ref = verts[tris].mean(axis=(0, 1))
    V = 0.0
    C = np.zeros(3)
    oriented = []
    for s in tris:
        a, b, c = verts[s[0]], verts[s[1]], verts[s[2]]
        v = np.dot(a - ref, np.cross(b - ref, c - ref)) / 6.0
        if v < 0:
            b, c = c, b
            v = -v
        if v <= 1e-15:
            continue
        oriented.append((a, b, c, v))
        V += v
        C += v * (ref + a + b + c) / 4.0
    C /= V
    I = np.zeros((3, 3))
    for a, b, c, _ in oriented:
        ps = [a - C, b - C, c - C, ref - C]
        v = abs(np.dot(ps[1] - ps[0], np.cross(ps[2] - ps[0], ps[3] - ps[0]))) / 6.0
        S = sum(ps)
        S2 = sum(np.outer(p, p) for p in ps)
        M = (np.outer(S, S) + S2) / 20.0 * v
        I += np.trace(M) * np.eye(3) - M
    return float(V), C, I


def slab_points(tris, lo, hi):
    pts = []
    if tris[:, :, 2].max() < lo or tris[:, :, 2].min() > hi:
        return np.zeros((0, 3))
    for t in tris:
        if t[:, 2].max() < lo or t[:, 2].min() > hi:
            continue
        poly = [t[0], t[1], t[2]]

        def clip(poly, val, above):
            out = []
            for i in range(len(poly)):
                a = poly[i]; b = poly[(i + 1) % len(poly)]
                ina = a[2] >= val if above else a[2] <= val
                inb = b[2] >= val if above else b[2] <= val
                if ina:
                    out.append(a)
                if ina != inb:
                    tt = (val - a[2]) / (b[2] - a[2])
                    out.append(a + (b - a) * tt)
            return out

        poly = clip(poly, lo, True)
        if len(poly) < 3:
            continue
        poly = clip(poly, hi, False)
        if len(poly) < 3:
            continue
        pts.extend(poly)
    return np.array(pts) if pts else np.zeros((0, 3))


def build_band_hulls(tris, bands=2):
    z = tris[:, :, 2]
    edges = np.linspace(z.min(), z.max(), bands + 1)
    out = []
    for i in range(bands):
        pts = slab_points(tris, edges[i], edges[i + 1])
        if len(pts) < 4:
            continue
        pts = np.unique(np.round(pts, 5), axis=0)
        try:
            h = ConvexHull(pts)
        except Exception:
            continue
        hv = pts[h.vertices]
        V, C, I = hull_integrate(hv)
        out.append(dict(vertices=hv, volume=float(V), centroid=C, inertia=I))
    return out


def combine_hulls(hulls):
    M = sum(h['volume'] for h in hulls)
    C = sum(h['volume'] * h['centroid'] for h in hulls) / M
    I = np.zeros((3, 3))
    for h in hulls:
        d = h['centroid'] - C
        I += h['inertia'] + h['volume'] * ((np.dot(d, d) * np.eye(3)) - np.outer(d, d))
    return M, C, np.diag(I) / M


def parse_list(text, name):
    block = text.split(name + '[] = {', 1)[1].split('};', 1)[0]
    out = {}
    for m in re.finditer(r'TEXT\("([^"]+)"\),\s*([0-9.]+),\s*([0-9.]+),\s*([0-9.]+)', block):
        out[m.group(1)] = tuple(float(m.group(i)) for i in (2, 3, 4))
    return out


def parse_cone_list(text):
    block = text.split('GCosmModelConeHulls[] = {', 1)[1].split('};', 1)[0]
    return {m.group(1): float(m.group(2)) for m in re.finditer(r'TEXT\("([^"]+)"\),\s*([0-9.]+)', block)}


def main():
    catalog_text = (VESSEL / 'CosmVesselPartCatalog.cpp').read_text(encoding='utf-8-sig')
    seeds = {s['id']: s for s in audit.parse_seeds()}
    frustum = audit.frustum_parts()
    cones = parse_cone_list(catalog_text)
    evidence = {}
    areas = {}
    multihulls = []
    for pid, s in seeds.items():
        glb = ART / pid / (pid + '.glb')
        if not glb.exists() or pid in ('fairing_m', 'f35a'):
            continue
        tris = glb_triangles(glb)
        if len(tris) == 0:
            continue
        pts = np.unique(np.round(tris.reshape(-1, 3), 5), axis=0)
        hv, hc, hi = hull_integrate(pts)
        a_ax = silhouette_area(tris, (0, 1))
        a_sx = silhouette_area(tris, (1, 2))
        a_sy = silhouette_area(tris, (0, 2))
        evidence[pid] = dict(
            tri_sil_axial=round(a_ax, 5), tri_sil_sideX=round(a_sx, 5), tri_sil_sideY=round(a_sy, 5),
            hull_volume=round(hv, 5), hull_centroid=[round(float(x), 5) for x in hc],
            hull_inertia_per_kg=[round(float(x), 5) for x in np.diag(hi)],
        )
        if pid not in frustum:
            # The three adapter frusta intentionally keep the analytic frustum
            # shoulder formula in CosmVesselAero (AeroUsesFrustum()).
            areas[pid] = (round(a_ax, 5), round(a_sx, 5), round(a_sy, 5))
        # Current single analytic proxy volume (mirrors the catalogue rules).
        Dx, Dy, Dz = s['dims']
        shape = s['shape']
        if pid in frustum:
            B = Dx / 2; T = frustum[pid] / 2
            poly = 0.5 * 32 * math.sin(2 * math.pi / 32)
            pv = poly * (B * B + B * T + T * T) * Dz / 3
        elif shape == 'Sphere':
            pv = 4 / 3 * math.pi * Dx * Dy * Dz / 8
        elif shape == 'Wing':
            pv = hv
        elif shape == 'Cylinder' and abs(Dx - Dy) <= 1e-3 * Dx:
            td = cones.get(pid)
            if td is not None:
                B = Dx / 2; T = td / 2
                poly = 0.5 * 32 * math.sin(2 * math.pi / 32)
                pv = poly * (B * B + B * T + T * T) * Dz / 3
            else:
                pv = math.pi / 4 * Dx * Dy * Dz
        elif shape == 'Cone' and pid in cones:
            B = Dx / 2; T = cones[pid] / 2
            poly = 0.5 * 32 * math.sin(2 * math.pi / 32)
            pv = poly * (B * B + B * T + T * T) * Dz / 3
        else:
            pv = Dx * Dy * Dz
        evidence[pid]['single_proxy_volume'] = round(pv, 5)
        if hv > 1e-9 and pv / hv > MULTIHULL_RATIO and pid not in LEG_PARTS:
            hulls = build_band_hulls(tris, 2)
            if len(hulls) >= 2:
                M, C, Ikg = combine_hulls(hulls)
                multihulls.append(dict(id=pid, hulls=hulls, volume=M, centroid=C, inertia_per_kg=Ikg))
    # ---- write evidence --------------------------------------------------
    (ART / 'model_consistency_evidence.json').write_text(json.dumps(evidence, indent=1), encoding='utf-8')
    # ---- C++ aero area table --------------------------------------------
    out = []
    out.append('// Generated by Tools/PartStudio/model_consistency.py from actual GLB triangle silhouettes.')
    out.append('// Do not edit by hand: rerun the tool, then rebuild/tests.')
    out.append('\t// Reference areas measured from the CF25R GLB triangle projection union:')
    out.append('\t// axial (XY), side X (YZ) and side Y (XZ), in m^2.')
    out.append('\tstruct FCosmModelAeroArea { const TCHAR* Id; double Axial; double SideX; double SideY; };')
    out.append('\tconst FCosmModelAeroArea GCosmModelAeroAreas[] = {')
    for pid in seed_order if False else []:
        pass
    order = [s['id'] for s in audit.parse_seeds() if s['id'] in areas]
    for pid in order:
        ax, sx, sy = areas[pid]
        out.append(f'\t\t{{ TEXT("{pid}"), {ax:.5f}, {sx:.5f}, {sy:.5f} }},')
    out.append('\t};')
    (VESSEL / 'CosmModelAeroAreas.inl').write_text('\n'.join(out) + '\n', encoding='utf-8')
    # ---- C++ multi-hull table -------------------------------------------
    out = []
    out.append('// Generated by Tools/PartStudio/model_consistency.py from actual GLB triangles.')
    out.append('// Two-band convex decomposition + integrated COM/inertia for parts whose')
    out.append('// single analytic proxy overestimated the GLB convex hull by >25%.')
    out.append('namespace CosmPartMultiHulls')
    out.append('{')
    out.append('\tstruct FHullRange { int32 First; int32 Count; double VolumeM3; };')
    out.append('\tstruct FPartRange { const TCHAR* Id; int32 FirstHull; int32 HullCount; double ComX, ComY, ComZ; double IxxPerKg, IyyPerKg, IzzPerKg; };')
    out.append('\tstatic const double GPoints[][3] = {')
    hull_ranges = []
    part_ranges = []
    point_cursor = 0
    for mh in multihulls:
        first_hull = len(hull_ranges)
        for h in mh['hulls']:
            hv = h['vertices']
            hull_ranges.append((point_cursor, len(hv), h['volume']))
            for p in hv:
                out.append(f'\t\t{{ {p[0]:.5f}, {p[1]:.5f}, {p[2]:.5f} }},')
            point_cursor += len(hv)
        C = mh['centroid']; I = mh['inertia_per_kg']
        part_ranges.append((mh['id'], first_hull, len(mh['hulls']), C, I))
    out.append('\t};')
    out.append('\tstatic const FHullRange GHulls[] = {')
    for first, count, vol in hull_ranges:
        out.append(f'\t\t{{ {first}, {count}, {vol:.6f} }},')
    out.append('\t};')
    out.append('\tstatic const FPartRange GParts[] = {')
    for pid, first, count, C, I in part_ranges:
        out.append(f'\t\t{{ TEXT("{pid}"), {first}, {count}, {C[0]:.6f}, {C[1]:.6f}, {C[2]:.6f}, {I[0]:.6f}, {I[1]:.6f}, {I[2]:.6f} }},')
    out.append('\t};')
    out.append('}')
    (VESSEL / 'CosmPartMultiHulls.inl').write_text('\n'.join(out) + '\n', encoding='utf-8')
    print(f'evidence={len(evidence)} parts, aero_areas={len(areas)}, multihulls={len(multihulls)} parts')
    for mh in multihulls:
        pid = mh['id']
        ev = evidence[pid]
        print(f"  {pid:16s} hulls={len(mh['hulls'])} vol={mh['volume']:.4f} full_hull={ev['hull_volume']:.4f} ratio={mh['volume']/ev['hull_volume']:.2f} old={ev['single_proxy_volume']/ev['hull_volume']:.2f}")


if __name__ == '__main__':
    main()
