"""One file list for Blender, UE import and offline verification. No bpy/unreal dependency."""
import ast
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ART = ROOT / 'Art/CF25R'
CONTENT = ROOT / 'Content/CF25'
VESSEL = ROOT / 'Plugins/CosmVessel/Source/CosmVessel/Private'
REGISTRY = ROOT / 'Data/PartSystem/part_identity_registry.json'
ORIGINAL = frozenset('''pod_mk2 tank_m engine_forge decoupler_m nose_cone_l
    cfp-000002 cfp-000004 cfp-000005 cfp-000006 cfp-000048 cfp-000049
    fin_basic fin_avionics winglet fin_large adapter_s adapter adapter_l'''.split())
PRIORITY = ('engine_mainsail', 'solar_s', 'docking_m')
FAMILIES = {
    'propulsion': ('ENG', 'SRB'),
    'hulls': ('CMD', 'TNK', 'AER', 'FAI'),
    'equipment': ('PWR', 'RCS', 'DOCK', 'COM', 'SCI', 'CREW'),
    'recovery': ('SEP', 'PAY', 'STR', 'THR', 'REC', 'AVN', 'GND'),
}
# Direct definitions are not new catalog IDs. Port/starboard airfoils are handed.
EXTRAS = {
    'fuselage': (7.0, 1.4, 1.4), 'cockpit': (1.2, 1., .9),
    'wing_left': (2.5, 6., .22), 'wing_right': (2.5, 6., .22),
    'tail_fin': (1.5, .2, 2.), 'stabilizer': (1.2, 3., .16),
    'jet_left': (2., .8, .8), 'jet_right': (2., .8, .8), 'payload': (1.6, 1.6, 1.8),
}


def read_json(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def catalog_sizes():
    pattern = (r'\{\s*TEXT\("([a-z0-9_-]+)"\),\s*TEXT\("[^"]+"\),\s*EPartCategory::\w+,\s*'
               r'ECosmPartShape::\w+,\s*[.0-9]+,\s*FVector\(([^)]+)\)')
    text = (VESSEL / 'CosmVesselPartCatalog.cpp').read_text(encoding='utf-8-sig')
    return {pid: tuple(map(float, dims.split(','))) for pid, dims in re.findall(pattern, text)}


def envelopes():
    # Read the four literal dictionaries even when Blender is not installed.
    output = {}
    for family in FAMILIES:
        tree = ast.parse((HERE / ('fleet_' + family + '.py')).read_text(encoding='utf-8'))
        size_map, = [ast.literal_eval(item.value) for item in tree.body if isinstance(item, ast.Assign)
                     and getattr(item.targets[0], 'id', None) == 'RESERVED_SIZE']
        if output.keys() & size_map.keys():
            raise ValueError('Duplicate provisional hardware ID')
        output.update(size_map)
    return output


def collect(include_extra=True):
    rows = read_json(REGISTRY)['parts']
    known = {p['part_id']: p for p in rows}
    active = {pid for pid, p in known.items() if p['status'] == 'active'}
    reserved = {pid for pid, p in known.items() if p['status'] == 'reserved'}
    dims, proposed = catalog_sizes(), envelopes()
    if len(rows) != len(known) or active != dims.keys() or reserved != proposed.keys():
        raise ValueError('Stock identity, catalog or reserved size set has drifted')
    if not ORIGINAL <= active or (set(known) & EXTRAS.keys()):
        raise ValueError('Existing or non-stock ID conflict')
    dims.update(proposed)
    index = {}
    for pid, part in known.items():
        kind = part['part_type']
        if pid in ORIGINAL or (pid in active and kind == 'FAI'):
            continue
        family, = [key for key, types in FAMILIES.items() if kind in types]
        batch = 'P4' if pid in reserved else 'P1' if pid in PRIORITY else (
            'P2' if kind in {'CMD', 'TNK', 'ENG', 'SRB', 'PWR', 'COM'} else 'P3')
        index[pid] = dict(part_id=pid, designation=part['designation'], status=part['status'],
                          size_m=dims[pid], part_type=kind, generator=family, batch=batch)
    if include_extra:
        for pid, size in EXTRAS.items():
            index[pid] = dict(part_id=pid, status='auxiliary', size_m=size, part_type='AUX',
                              generator='auxiliary', batch='aux')
    for aircraft in ('f35a', 'fa18d'):
        if aircraft in index:
            # Single-piece aircraft: built by their own PartStudio builders and
            # validated by the shared catalogue artefact contract.
            index[aircraft]['generator'] = 'aircraft'
            index[aircraft]['batch'] = 'P3'
    return index


def select(index, targets):
    selected = []
    for name in targets or ('P1', 'P2', 'P3', 'P4', 'aux'):
        ids = [name] if name in index else [key for key, v in index.items() if v['batch'] == name]
        if not ids:
            raise ValueError('Not a fleet batch or ID: ' + name)
        selected.extend(ids)
    return list(dict.fromkeys(selected))
