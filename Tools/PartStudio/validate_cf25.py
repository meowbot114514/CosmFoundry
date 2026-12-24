"""Validate GLB file structure and metre dimensions without Blender or UE."""
import json
import math
from pathlib import Path
import struct

folder = Path(__file__).resolve().parents[2] / 'Art/CF25'
parts = json.loads((folder / 'parts.json').read_text())


def load(file):
    raw = file.read_bytes()
    magic, version, length, size, kind = struct.unpack_from('<4sIII4s', raw)
    assert (magic, version, length, kind) == (b'glTF', 2, len(raw), b'JSON')
    doc = json.loads(raw[20:20 + size])
    blob = memoryview(raw)[28 + size:]
    assert len(blob) >= doc['buffers'][0]['byteLength']
    return doc, blob


def values(doc, blob, index):
    a = doc['accessors'][index]
    view = doc['bufferViews'][a['bufferView']]
    fmt = '<' + {'SCALAR':'', 'VEC2':'2', 'VEC3':'3', 'VEC4':'4'}[a['type']] + {5123:'H',5125:'I',5126:'f'}[a['componentType']]
    stride = view.get('byteStride', struct.calcsize(fmt))
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    return [struct.unpack_from(fmt, blob, start + i*stride) for i in range(a['count'])]


stack, _ = load(folder / 'CF25_stack.glb')
assert len(stack['nodes']) == 4
cursor = 6.3
for part in parts:
    name = part['id']
    doc, binary = load(folder / (name + '.glb'))
    assert len(doc['meshes']) == 1
    assert doc['nodes'][0].get('translation',[0,0,0]) == [0,0,0]
    points = []
    triangles = 0
    for primitive in doc['meshes'][0]['primitives']:
        channels = primitive['attributes']
        pos = values(doc, binary, channels['POSITION'])
        points.extend(pos)
        for key in ('POSITION','NORMAL','TANGENT','TEXCOORD_0'):
            rows = values(doc, binary, channels[key])
            assert len(rows) == len(pos)
            assert all(math.isfinite(x) for row in rows for x in row)
        idx = values(doc, binary, primitive['indices'])
        assert max(idx)[0] < len(pos) and len(idx) % 3 == 0
        triangles += len(idx)//3
    # glTF is Y-up. The source and catalog are Z-up.
    height = part['height_m']
    assert triangles == part['triangles']
    for i, span in enumerate([2.5, height, 2.5]):
        coord = [v[i] for v in points]
        assert abs(min(coord)+span/2)<1e-4 and abs(max(coord)-span/2)<1e-4
    node = next(n for n in stack['nodes'] if n['name'] == name)
    x,y,z = node['translation']
    assert x == z == 0 and abs(y+height/2-cursor)<1e-5
    cursor = y-height/2
    print(name, triangles, 'triangles, bounds and joint OK')
assert abs(cursor + 6.3)<1e-5
print('CF25 12.6 m stack PASS')
