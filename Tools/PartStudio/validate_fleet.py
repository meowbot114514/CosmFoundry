"""Offline verification of the exported fleet: no Blender, no UE process.

    python Tools/PartStudio/validate_fleet.py           # generated fleet + ORIGINAL 18
    python Tools/PartStudio/validate_fleet.py --ue      # + imported packages

Checks the five declared artefacts per part, the GLB/FBX geometry contract, the
C5 split nodes, the Mainsail boattail clearance and the UE slot-zero binding.
Reserved models must stay out of /Game/CF25.
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fleet_inventory import ART, CONTENT, ORIGINAL, catalog_sizes, collect, select  # noqa: E402

C5 = {'engine_terrier', 'engine_kestrel', 'engine_vac_m', 'engine_vac_xl',
      'cfp-000014', 'cfp-000028'}
PNG_MAGIC = b'\x89PNG\r\n\x1a\n'
ZSTD_MAGIC = b'\x28\xb5\x2f\xfd'


def glb(path: Path):
    raw = path.read_bytes()
    magic, version, length, size, kind = struct.unpack_from('<4sIII4s', raw)
    assert (magic, version, length, kind) == (b'glTF', 2, len(raw), b'JSON'), path
    doc = json.loads(raw[20:20 + size])
    bin_len, bin_type = struct.unpack_from('<I4s', raw, 20 + size)
    assert bin_type == b'BIN\x00', path
    blob = memoryview(raw)[28 + size:28 + size + bin_len]
    out, triangles, materials = [], 0, set()
    for mesh in doc['meshes']:
        points = []
        for prim in mesh['primitives']:
            accessor = doc['accessors'][prim['attributes']['POSITION']]
            view = doc['bufferViews'][accessor['bufferView']]
            start = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
            stride = view.get('byteStride', 12)
            for i in range(accessor['count']):
                points.append(struct.unpack_from('<3f', blob, start + i * stride))
            index = doc['accessors'][prim['indices']]
            triangles += index['count'] // 3
        out.append((mesh.get('name', ''), points))
        materials.update(doc['materials'][m['material']]['name'] for m in mesh['primitives'])
    return doc, out, triangles, materials


def fbx(path: Path):
    buf = path.read_bytes()
    assert buf.startswith(b'Kaydara FBX Binary'), path
    version = struct.unpack_from('<I', buf, 23)[0]
    head = struct.calcsize('<QQQB' if version >= 7500 else '<IIIB')

    def walk(start, stop, where=()):
        found = None
        pos = start
        while pos + head <= stop:
            end, count, prop, name_len = struct.unpack_from('<QQQB' if version >= 7500 else '<IIIB', buf, pos)
            if end == 0:
                break
            assert pos + head + name_len + prop <= end <= stop, (path, pos, end)
            pos += head
            name = buf[pos:pos + name_len].decode('ascii')
            pos += name_len
            if where == ('Objects', 'Geometry') and name == 'Vertices':
                tag = chr(buf[pos])
                n, enc, nbytes = struct.unpack_from('<III', buf, pos + 1)
                payload = buf[pos + 13:pos + 13 + nbytes]
                raw = zlib.decompress(payload) if enc == 1 else payload
                found = struct.unpack('<' + str(n) + 'd', raw)
            elif name in ('Objects', 'Geometry') and pos + prop < end:
                found = found or walk(pos + prop, end, where + (name,))
            pos = end
        return found

    verts = walk(27, len(buf))
    assert verts, path
    assert len(verts) % 3 == 0 and all(math.isfinite(v) for v in verts), path
    return verts, version


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument('--ue', action='store_true')
    parser.add_argument('ids', nargs='*')
    args = parser.parse_args()
    parts = collect()
    if args.ids:
        ids = []
        catalog_ids = catalog_sizes()
        for name in args.ids:
            if name in ORIGINAL or name in catalog_ids:
                ids.append(name)
            else:
                ids.extend(select(parts, [name]))
        ids = list(dict.fromkeys(ids))
    else:
        # Cover the original 18 hand-authored parts as well as the generated fleet,
        # so envelope drift (e.g. legacy art) cannot hide behind the ORIGINAL skip.
        ids = select(parts, ['P1', 'P2', 'P3', 'P4']) + sorted(ORIGINAL)
    total = 0
    for pid in ids:
        folder = ART / pid
        files = {ext: folder / (pid + ext) for ext in ('.blend', '.glb', '.png')}
        if pid in ('f35a', 'fa18d'):
            # The source/motion master keeps the user's model name; the reduced
            # catalogue mesh scene lives in <id>_asset.blend (Windows is case-insensitive).
            files['.blend'] = folder / (pid + '_asset.blend')
        files['fbx'] = folder / ('SM_' + pid + '.fbx')
        files['json'] = folder / 'mechanisms.json'
        for key, path in files.items():
            assert path.is_file() and path.stat().st_size > 200, (pid, key)
        blend = files['.blend'].read_bytes()[:8]
        assert blend[:4] == ZSTD_MAGIC or blend.startswith(b'BLENDER'), (pid, blend)
        assert files['.png'].read_bytes()[:8] == PNG_MAGIC, pid
        data = json.loads(files['json'].read_text(encoding='utf-8'))
        doc, meshes, triangles, materials = glb(files['.glb'])
        verts, _ = fbx(files['fbx'])
        is_original = pid in ORIGINAL
        if 'size_m' in data:
            dims = tuple(float(v) for v in data['size_m'])
        else:
            # The 18 original parts predate the size_m field; use the catalog
            # envelope so their legacy art cannot silently drift from physics.
            assert is_original, (pid, 'missing size_m')
            dims = tuple(float(v) for v in catalog_sizes()[pid])
        if 'triangles' in data.get('statistics', {}):
            assert math.isclose(triangles, data['statistics']['triangles'], rel_tol=1e-9), pid
        if not is_original:
            assert len(materials) == len(data['statistics']['slots']), (pid, materials)
            assert data['statistics']['slots'][0] == 'MB.AlLithium2195', pid
            assert 5 <= len(materials) <= 8 and triangles <= 40000, (pid, len(materials))
        # Blender (x, y, z) -> glTF (x, z, -y): all three extents must match the
        # catalogue envelope in the FBX's unit frame.
        lo = [min(p[i] for _, pts in meshes for p in pts) for i in range(3)]
        hi = [max(p[i] for _, pts in meshes for p in pts) for i in range(3)]
        unit = [min(verts[i::3]) for i in range(3)], [max(verts[i::3]) for i in range(3)]
        # glTF is Y-up: Blender (x, y, z) becomes (x, z, -y).
        order = (0, 2, 1)
        for axis, (a, b) in enumerate(zip(lo, hi)):
            want = dims[order[axis]]
            extent = b - a
            # Authored detail stays inside the catalogue envelope but fills it
            # (>=96%); the FBX is the same geometry divided by that envelope.
            assert 0.96 * want <= extent <= want + 1e-3, (pid, axis, extent, want)
            # Original art predates the 1 mm centring rule (decoupler_m is 4 mm off).
            centre_tol = 0.01 if is_original else 1e-3
            assert abs(a + b) < centre_tol, (pid, 'not centred', axis, a + b)
            assert abs(unit[1][order[axis]] - unit[0][order[axis]] - extent / want) < 1e-3, (pid, axis, 'fbx')
        if not is_original:
            if pid in C5:
                names = sorted(name for name, _ in meshes)
                assert names == [pid + '_extension', pid + '_head'], (pid, names)
                assert data['geometry']['extension_node_prefix'] == 'Extension '
            else:
                assert len(doc['meshes']) == 1, (pid, len(doc['meshes']))
            if pid == 'engine_mainsail':
                # The top 0.9 m must pass through the boattail's 0.92 m bore.
                wide = [p for _, pts in meshes for p in pts if p[1] >= .9]
                assert wide and max(math.hypot(p[0], p[2]) for p in wide) <= .82, pid
            if data.get('status') == 'reserved':
                assert pid not in {p.stem[3:] for p in (CONTENT).glob('SM_*.uasset')}, pid
        total += triangles
    if args.ue:
        for pid in ids:
            status = parts[pid]['status'] if pid in parts else 'original'
            if status not in ('active', 'auxiliary'):
                continue
            asset = CONTENT / ('SM_' + pid + '.uasset')
            assert asset.is_file() and asset.read_bytes()[:4] == b'\xc1\x83\x2a\x9e', pid
            raw = asset.read_bytes()
            for slot in json.loads((ART / pid / 'mechanisms.json').read_text(encoding='utf-8'))['statistics']['slots']:
                name = 'M_' + slot.replace('.', '_')
                assert name.encode() in raw, (pid, name)
    print(f'PASS: {len(ids)} models, {total} triangles'
          + ('; UE packages bound' if args.ue else ''))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
