"""Emit the distributed F/A-18D airframe component table (CosmFA18DAirframe.inl).

The table combines the NASA TM 107601 F/A-18 dimensional data (400 ft2 wing,
11.523 ft MAC, 48.4 ft2 LEF, 61.9 ft2 TEF, 24.4 ft2 ailerons, 56 ft2 LEX,
88.1 ft2 stabilators, 52 ft2 fin + 7.72 ft2 rudder per side, 13.9 ft2 speed
brake, 20 deg fin cant) with component centres and projected shapes measured
from the supplied FA18D motion-study mesh.  Total lifting area is exactly
37.16 m2 and the transonic wave-drag shares sum to 1.12 m2.

Run: python Tools/PartStudio/generate_fa18d_airframe_table.py
"""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'Plugins/CosmVessel/Source/CosmVessel/Private/CosmFA18DAirframe.inl'
GEOM_JSON = ROOT / 'Art/CF25R/fa18d/fa18d_aero_components.json'

# Lifting kinds whose local flow is resolved in the component's real swept
# surface frame (normal / span / chord) by AircraftComponentForce.
ORIENTED_LOCAL_KINDS = {'Wing', 'Flap', 'Aileron', 'Slat', 'Stabilator'}
# Kinds whose force application point stays at the calibrated aero centre
# (the real OBB centre/size/orientation is still used for geometry, display,
# recorder and CFD); body/virtual components use their real geometry centre.
CALIBRATED_AERO_CENTRE_KINDS = ORIENTED_LOCAL_KINDS | {'LERX', 'VerticalTail', 'Rudder'}

# name, kind, center(x,y,z), size(x,y,z), area, side, dragArea, waveArea, vortex, controlEff, flags
COMPS = [
 ('FuselageNose', 'Fuselage', (-0.55, 0.0, 7.00), (1.05, 1.35, 3.05), 0.0, 2.0, 0.050, 0.030, 0.0, 0.0, ''),
 ('FuselageCockpit', 'Fuselage', (-0.05, 0.0, 3.30), (1.95, 2.20, 4.25), 0.0, 5.0, 0.070, 0.060, 0.0, 0.0, ''),
 ('FuselageCenter', 'Fuselage', (-0.30, 0.0, -0.70), (1.85, 3.60, 4.25), 0.0, 7.0, 0.145, 0.140, 0.0, 0.0, ''),
 ('FuselageAft', 'Fuselage', (-0.30, 0.0, -4.80), (1.70, 3.15, 4.00), 0.0, 6.0, 0.100, 0.090, 0.0, 0.0, ''),
 ('NozzleL', 'Nozzle', (-0.416, -0.515, -7.25), (1.05, 1.05, 2.20), 0.0, 1.0, 0.030, 0.030, 0.0, 0.0, ''),
 ('NozzleR', 'Nozzle', (-0.416, 0.515, -7.25), (1.05, 1.05, 2.20), 0.0, 1.0, 0.030, 0.030, 0.0, 0.0, ''),
 ('IntakeL', 'Intake', (-0.30, -0.82, 0.35), (0.90, 0.70, 2.70), 0.0, 1.0, 0.040, 0.020, 0.0, 0.0, ''),
 ('IntakeR', 'Intake', (-0.30, 0.82, 0.35), (0.90, 0.70, 2.70), 0.0, 1.0, 0.040, 0.020, 0.0, 0.0, ''),
 ('LEXL', 'LERX', (0.0, -0.86, 2.05), (0.35, 0.90, 4.60), 2.601, 0.0, 0.012, 0.020, 8.0, 0.0, ''),
 ('LEXR', 'LERX', (0.0, 0.86, 2.05), (0.35, 0.90, 4.60), 2.601, 0.0, 0.012, 0.020, 8.0, 0.0, ''),
 ('WingInnerL', 'Wing', (-0.10, -2.35, -1.07), (0.34, 2.60, 3.60), 8.50, 0.0, 0.040, 0.120, 0.0, 0.0, ''),
 ('WingInnerR', 'Wing', (-0.10, 2.35, -1.07), (0.34, 2.60, 3.60), 8.50, 0.0, 0.040, 0.120, 0.0, 0.0, ''),
 ('WingOuterL', 'Wing', (-0.18, -4.64, -1.67), (0.24, 1.85, 2.70), 3.82, 0.0, 0.030, 0.078, 0.0, 0.0, 'fold'),
 ('WingOuterR', 'Wing', (-0.18, 4.64, -1.67), (0.24, 1.85, 2.70), 3.82, 0.0, 0.030, 0.078, 0.0, 0.0, 'fold'),
 ('FlapL', 'Flap', (-0.35, -2.52, -3.52), (0.30, 2.50, 0.75), 2.875, 0.0, 0.015, 0.008, 0.0, 0.85, ''),
 ('FlapR', 'Flap', (-0.35, 2.52, -3.52), (0.30, 2.50, 0.75), 2.875, 0.0, 0.015, 0.008, 0.0, 0.85, ''),
 ('AileronL', 'Aileron', (-0.32, -4.68, -3.72), (0.22, 1.75, 0.60), 1.135, 0.0, 0.008, 0.006, 0.0, 0.55, 'fold'),
 ('AileronR', 'Aileron', (-0.32, 4.68, -3.72), (0.22, 1.75, 0.60), 1.135, 0.0, 0.008, 0.006, 0.0, 0.55, 'fold'),
 ('SlatInnerL', 'Slat', (-0.18, -2.50, -1.10), (0.25, 2.35, 1.50), 1.15, 0.0, 0.010, 0.004, 0.0, 0.42, ''),
 ('SlatInnerR', 'Slat', (-0.18, 2.50, -1.10), (0.25, 2.35, 1.50), 1.15, 0.0, 0.010, 0.004, 0.0, 0.42, ''),
 ('SlatOuterL', 'Slat', (-0.27, -4.66, -2.05), (0.20, 1.75, 1.15), 1.10, 0.0, 0.010, 0.004, 0.0, 0.42, 'fold'),
 ('SlatOuterR', 'Slat', (-0.27, 4.66, -2.05), (0.20, 1.75, 1.15), 1.10, 0.0, 0.010, 0.004, 0.0, 0.42, 'fold'),
 ('StabilatorL', 'Stabilator', (-0.61, -2.03, -6.78), (0.18, 2.25, 2.25), 4.09, 0.0, 0.0, 0.050, 0.0, 0.0, ''),
 ('StabilatorR', 'Stabilator', (-0.61, 2.03, -6.78), (0.18, 2.25, 2.25), 4.09, 0.0, 0.0, 0.050, 0.0, 0.0, ''),
 ('VerticalTailL', 'VerticalTail', (0.75, -1.36, -4.95), (2.20, 0.18, 2.60), 4.114, 0.0, 0.007, 0.040, 0.0, 0.0, ''),
 ('VerticalTailR', 'VerticalTail', (0.75, 1.36, -4.95), (2.20, 0.18, 2.60), 4.114, 0.0, 0.007, 0.040, 0.0, 0.0, ''),
 ('RudderL', 'Rudder', (0.85, -1.50, -5.40), (2.10, 0.15, 2.20), 0.717, 0.0, 0.003, 0.010, 0.0, 1.60, ''),
 ('RudderR', 'Rudder', (0.85, 1.50, -5.40), (2.10, 0.15, 2.20), 0.717, 0.0, 0.003, 0.010, 0.0, 1.60, ''),
 ('PylonCenter', 'Other', (-1.148, 0.0, -1.276), (0.25, 0.30, 2.20), 0.0, 0.0, 0.012, 0.004, 0.0, 0.0, ''),
 ('PylonInboardL', 'Other', (-0.385, -2.135, -1.97), (0.25, 0.30, 2.00), 0.0, 0.0, 0.014, 0.003, 0.0, 0.0, ''),
 ('PylonInboardR', 'Other', (-0.385, 2.135, -1.97), (0.25, 0.30, 2.00), 0.0, 0.0, 0.014, 0.003, 0.0, 0.0, ''),
 ('PylonOutboardL', 'Other', (-0.431, -3.229, -2.219), (0.25, 0.30, 1.90), 0.0, 0.0, 0.012, 0.003, 0.0, 0.0, ''),
 ('PylonOutboardR', 'Other', (-0.431, 3.229, -2.219), (0.25, 0.30, 1.90), 0.0, 0.0, 0.012, 0.003, 0.0, 0.0, ''),
 ('PylonTipL', 'Other', (-0.26, -5.647, -2.785), (0.14, 0.15, 2.95), 0.0, 0.0, 0.008, 0.002, 0.0, 0.0, 'fold'),
 ('PylonTipR', 'Other', (-0.26, 5.647, -2.785), (0.14, 0.15, 2.95), 0.0, 0.0, 0.008, 0.002, 0.0, 0.0, 'fold'),
 ('SpeedBrake', 'SpeedBrake', (0.50, 0.0, -3.60), (0.20, 0.96, 1.97), 1.291, 0.0, 0.0, 0.0, 0.0, 0.0, ''),
 ('LandingGear', 'Other', (-1.50, 0.0, 0.0), (1.20, 3.10, 6.20), 0.0, 0.0, 0.200, 0.0, 0.0, 0.0, 'gear'),
 ('ArrestingHook', 'Other', (-0.80, 0.0, -6.00), (0.30, 0.20, 2.40), 0.0, 0.0, 0.030, 0.0, 0.0, 0.0, 'hook'),
]


def f(x):
    s = ('%.4f' % x).rstrip('0').rstrip('.')
    return s if s not in ('', '-0') else '0'


def v3(v):
    return '{ ' + ', '.join(f(x) for x in v) + ' }'


def q4(q):
    return '{ ' + ', '.join(f(x) for x in q) + ' }'


def main():
    lifting = [c for c in COMPS if c[1] in ('Wing', 'Flap', 'Aileron', 'Slat')]
    total_area = sum(c[4] for c in lifting)
    total_drag = sum(c[6] for c in COMPS if not (set(c[10].split(',')) & {'gear', 'hook'}))
    total_wave = sum(c[7] for c in COMPS)
    assert abs(total_area - 37.16) < 1e-9, total_area
    assert abs(total_drag - 0.855) < 1e-9, total_drag
    assert abs(total_wave - 1.12) < 1e-9, total_wave

    geom_doc = json.loads(GEOM_JSON.read_text(encoding='utf-8'))
    geom = {g['name']: g for g in geom_doc['components']}
    assert len(geom) == len(COMPS) == 38, (len(geom), len(COMPS))
    lines = []
    lines.append('// Generated by Tools/PartStudio/generate_fa18d_airframe_table.py. Do not edit by hand.')
    lines.append('// Distributed F/A-18D airframe: S=37.16 m2, MAC=3.512 m, AR=3.515, Cd0*S=0.855 m2,')
    lines.append('// wave-drag shares=1.12 m2, stabilator area=8.18 m2, fin+rudder=9.662 m2.')
    lines.append('// Geometry (CenterM/SizeM/Orientation) comes from real source-mesh components')
    lines.append('// (Art/CF25R/fa18d/fa18d_aero_components.json); AeroCenterM is the force')
    lines.append('// application point and bOrientedAero enables local swept-surface flow.')
    lines.append('namespace CosmFA18DAirframe')
    lines.append('{')
    lines.append('\tstruct FCompSeed')
    lines.append('\t{')
    lines.append('\t\tconst TCHAR* Name; ECosmAirframeComponent Kind;')
    lines.append('\t\tFVector CenterM; FVector AeroCenterM; FVector SizeM; FQuat Orientation;')
    lines.append('\t\tdouble AreaM2; double SideAreaM2; double DragAreaM2; double WaveDragAreaM2;')
    lines.append('\t\tdouble VortexLiftCoeff; double ControlEffectiveness;')
    lines.append('\t\tbool bFoldDependent; bool bGearDependent; bool bHookDependent; bool bOrientedAero;')
    lines.append('\t};')
    lines.append('\tstatic const FCompSeed GComponents[] = {')
    kind_map = {'Fuselage': 'Fuselage', 'Nozzle': 'Nozzle', 'Intake': 'Intake', 'LERX': 'LERX', 'Wing': 'Wing',
                'Flap': 'Flap', 'Aileron': 'Aileron', 'Slat': 'Slat', 'Stabilator': 'Stabilator',
                'VerticalTail': 'VerticalTail', 'Rudder': 'Rudder', 'Other': 'Other', 'SpeedBrake': 'SpeedBrake'}
    for (name, kind, ctr, size, area, side, drag, wave, vortex, ce, flags) in COMPS:
        g = geom[name]
        fl = set(flags.split(',')) if flags else set()
        ctr_real = g['geometry_center']
        aero_ctr = g['aero_center_calibrated'] if kind in CALIBRATED_AERO_CENTRE_KINDS else g['center']
        size_real = g['size']
        quat = g['orientation']
        oriented = kind in ORIENTED_LOCAL_KINDS
        fields = [
            'TEXT("%s")' % name, 'ECosmAirframeComponent::' + kind_map[kind],
            v3(ctr_real), v3(aero_ctr), v3(size_real), q4(quat),
            f(area), f(side), f(drag), f(wave), f(vortex), f(ce),
            'true' if 'fold' in fl else 'false', 'true' if 'gear' in fl else 'false',
            'true' if 'hook' in fl else 'false', 'true' if oriented else 'false',
        ]
        lines.append('\t\t{ ' + ', '.join(fields) + ' },')
    lines.append('\t};')
    lines.append('\tstatic const int32 GComponentCount = %d;' % len(COMPS))
    lines.append('}')
    OUT.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    print('wrote', OUT, 'components', len(COMPS), 'lifting area', total_area,
          'drag', total_drag, 'wave', total_wave,
          'oriented', sum(1 for c in COMPS if c[1] in ORIENTED_LOCAL_KINDS))


if __name__ == '__main__':
    main()
