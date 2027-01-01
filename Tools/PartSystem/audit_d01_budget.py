"""Inspect stock D01 balance and optionally decompose two successful LaunchPair logs.

Read-only, standard library. Assumes stock seed fields, no mod overrides and
no cargo. Each log's upper-stage dry mass is derived from its own ignition
line so runs before and after an engine swap can be compared side by side.
Sensitivities hold the upper-stage ideal delta-v requirement fixed.
"""
import argparse
from collections import Counter
from dataclasses import dataclass
import json
from math import exp, log, pi
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
G0 = 9.80665


@dataclass(frozen=True)
class Part:
    dry: float
    diameter: float
    height: float
    fuel: float
    thrust: float
    isp: float
    jet: float


def catalog():
    source = (ROOT / "Plugins/CosmVessel/Source/CosmVessel/Private/CosmVesselPartCatalog.cpp").read_text("utf-8")
    pattern = (r'\{\s*TEXT\("([^"]+)"\),\s*TEXT\("[^"]+"\),\s*EPartCategory::\w+,'
               r'\s*ECosmPartShape::\w+,\s*([\d.]+),\s*FVector\(([^)]+)\)([^{}]*)\}')
    result = {}
    for key, dry, dims, tail in re.findall(pattern, source):
        fields = [s.strip() for s in tail.strip().strip(",").split(",")]
        def number(i, default=0.0):
            return float(fields[i]) if i < len(fields) and fields[i] else default
        x, _, z = map(float, dims.split(","))
        result[key] = Part(float(dry), x, z, number(0), number(1), number(2, 300), number(8))
    isp = re.search(r'else if \(PartId == TEXT\("cfp-000049"\)\)\s*\{[^}]*?RcsIspSec\s*=\s*([\d.]+)', source)
    if not isp:
        raise ValueError("Cannot identify quad RCS Isp in catalog")
    return result, float(isp[1])


def checkpoints(path):
    text = path.read_text("utf-8", errors="replace")
    start = text.index("Test Started. Name={LaunchPair}")
    end = text.index("Test Completed.", start)
    if "Result={Success}" not in text[end:].splitlines()[0]:
        raise ValueError(f"LaunchPair did not pass in {path}")
    section = text[start:end]
    orbit = float(re.search(r'D01 launch 2 .*?fuel=([\d.]+)', section)[1])
    mass, fuel = map(float, re.search(r'CosmBurnDiag: ignition .*?mass=([\d.]+) stage=1 fuel=([\d.]+)', section).groups())
    dry = mass - fuel
    def sample(phase, step):
        return tuple(map(float, re.search(
            rf'D01 route t=([\d.]+) phase={phase} step={step} range=([\d.]+).*?fuel=([\d.]+)', section).groups()))
    t0, distance, approach = sample(3, 0)
    t1, _, near = sample(3, 1)
    _, _, locked = sample(5, 2)
    if not (orbit >= approach >= near >= locked >= 0 and t1 > t0):
        raise ValueError("Unexpected checkpoint order or refuelling")
    print(f"{path.name}: upper dry={dry:.1f} orbit={orbit:.2f} approach={approach:.2f} at {distance:.2f} m "
          f"near={near:.2f} lock={locked:.2f} kg, outer approach={t1-t0:.2f} s")
    return orbit, approach, near, locked, dry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="*", type=Path, help="older and newer UE logs")
    args = parser.parse_args()
    if len(args.logs) not in (0, 2):
        parser.error("Supply both logs or neither")
    parts, rcs_isp = catalog()
    craft = json.loads((ROOT / "Content/StockCrafts/d01_dock.json").read_text("utf-8"))
    groups = [Counter(m["part_id"] for m in craft["parts"] if m["stage"] == i) for i in (0, 1)]
    if sum(map(Counter.total, groups)) != len(craft["parts"]):
        raise ValueError("Expected two stock stages")
    for key in ("tank_s_short", "tank_s_long", "tank_m", "tank_l", "tank_jumbo"):
        tank = parts[key]
        volume = pi * (tank.diameter / 2) ** 2 * tank.height
        print(f"{key}: {tank.fuel/volume:.2f} kg/m3, dry/fuel={tank.dry/tank.fuel:.2%}")
    payload = 0.0
    for i in (1, 0):
        group = groups[i]
        dry = sum(parts[k].dry * n for k, n in group.items())
        fuel = sum(parts[k].fuel * n for k, n in group.items())
        engine, = [parts[k] for k in group.elements() if parts[k].thrust]
        wet = payload + dry + fuel
        print(f"stage {i}: dry={dry:.0f}, propellant={fuel:.0f}, stack={wet:.0f} kg, "
              f"ideal dv={G0*engine.isp*log(wet/(wet-fuel)):.1f} m/s, initial a={engine.thrust/wet:.2f} m/s2")
        if i == 1:
            upper, capacity, installed = dry, fuel, engine
        payload = wet
    jet_flow = parts["cfp-000049"].jet / (rcs_isp * G0)
    print(f"RCS per jet={jet_flow:.3f} kg/s at {rcs_isp:g} s")
    if not args.logs:
        return
    old, new = [checkpoints(path) for path in args.logs]
    gap = [a-b for a,b in zip(old[:4], new[:4])]
    print("Reserve difference old minus new (kg):", dict(zip(
        ["ascent", "orbital burns", "outer approach", "terminal"],
        [round(v, 2) for v in [gap[0], *(b-a for a,b in zip(gap, gap[1:]))]])))
    orbit, approach, _, locked, new_dry = new
    print(f"At lock: ideal RCS dv={G0*rcs_isp*log(1+locked/new_dry):.2f} m/s before nozzle losses")
    for key in ("engine_forge", "engine_vac_m", "engine_kestrel", "engine_aether"):
        e = parts[key]
        dry = upper - installed.dry + e.dry
        wet = dry + capacity
        estimates = []
        for remaining in (orbit, approach):
            demand = installed.isp * G0 * log((upper+capacity)/(upper+remaining))
            estimates.append(wet * exp(-demand/(e.isp*G0)) - dry)
        print(f"{key}: {e.diameter:g} m, {e.dry:g} kg, {e.thrust/1000:g} kN, {e.isp:g} s, "
              f"a={e.thrust/wet:.2f} m/s2, fixed-dv fuel at orbit/approach={estimates[0]:.1f}/{estimates[1]:.1f} kg")


if __name__ == "__main__":
    main()
