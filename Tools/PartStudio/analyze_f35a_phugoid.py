#!/usr/bin/env python3
"""F-35A free-flight phugoid diagnostic from a flight-aero-*.csv log.

Usage: python Tools/PartStudio/analyze_f35a_phugoid.py <flight-aero.csv> [t0 t1]

Reports altitude extrema, matching periods, pitch (gamma + AoA), and per-cycle
thrust/drag work to distinguish a phugoid/energy-height oscillation from
short-period pitch instability. Pure standard library.
"""
import csv
import math
import statistics
import sys

G0 = 9.81


def load(path, t0, t1):
    rows = []
    with open(path, encoding="utf-8", newline="") as f:
        reader = csv.reader(f)
        header = next(reader)
        idx = {name: i for i, name in enumerate(header)}
        need = ["universe_s", "alt_m", "speed_mps", "vertical_mps", "aoa_deg", "throttle",
                "thrust_n", "drag_n", "lift_n", "q_pa", "mass_kg", "fuel_kg", "mach", "air_density_kg_m3"]
        for raw in reader:
            try:
                d = {c: float(raw[idx[c]]) for c in need}
            except (ValueError, IndexError):
                continue
            if t0 <= d["universe_s"] <= t1:
                rows.append(d)
    return rows


def resample(rows, dt=1.0):
    out, cur, bucket = [], [], None
    for d in rows:
        b = int((d["universe_s"] - rows[0]["universe_s"]) // dt)
        if bucket is None:
            bucket = b
        if b != bucket and cur:
            m = {k: sum(x[k] for x in cur) / len(cur) for k in cur[0]}
            m["t"] = m["universe_s"]
            out.append(m)
            cur = []
            bucket = b
        cur.append(d)
    if cur:
        m = {k: sum(x[k] for x in cur) / len(cur) for k in cur[0]}
        m["t"] = m["universe_s"]
        out.append(m)
    return out


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    t0 = float(sys.argv[2]) if len(sys.argv) > 2 else 282.0
    t1 = float(sys.argv[3]) if len(sys.argv) > 3 else 1345.0
    raw = load(path, t0, t1)
    if len(raw) < 20:
        print("not enough rows")
        return 1
    rs = resample(raw, 1.0)
    for d in rs:
        d["gamma_deg"] = math.degrees(math.asin(max(-1.0, min(1.0, d["vertical_mps"] / max(d["speed_mps"], 1e-6)))))
        d["pitch_deg"] = d["gamma_deg"] + d["aoa_deg"]
        d["energy_kj_kg"] = (0.5 * d["speed_mps"] ** 2 + G0 * d["alt_m"]) / 1000.0

    # Local altitude extrema with an 8 s window, de-duplicated within 15 s.
    ext = []
    for i in range(8, len(rs) - 8):
        win = [rs[j]["alt_m"] for j in range(i - 8, i + 9)]
        v = rs[i]["alt_m"]
        kind = None
        if v == max(win):
            kind = "max"
        elif v == min(win):
            kind = "min"
        if kind is None:
            continue
        e = (rs[i]["t"], v, kind)
        if ext and abs(e[0] - ext[-1][0]) < 15.0:
            if (kind == "max" and v > ext[-1][1]) or (kind == "min" and v < ext[-1][1]):
                ext[-1] = e
        else:
            ext.append(e)

    def at(t):
        return min(rs, key=lambda d: abs(d["t"] - t))

    print(f"file={path}  t={rs[0]['t']:.1f}..{rs[-1]['t']:.1f}s  rows={len(raw)}")
    print("\nAltitude extrema (t, alt km, type, speed, pitch, AoA, T/D, L/W):")
    for t, alt, kind in ext:
        d = at(t)
        w = d["mass_kg"] * G0
        print(f"  t={t:7.1f}s alt={alt/1000:6.2f}km {kind} v={d['speed_mps']:6.1f} M={d['mach']:.2f} "
              f"pitch={d['pitch_deg']:+6.1f} aoa={d['aoa_deg']:5.2f} T={d['thrust_n']/1000:5.1f}kN "
              f"D={d['drag_n']/1000:5.1f}kN T/D={d['thrust_n']/max(d['drag_n'],1.0):5.2f} "
              f"L/W={d['lift_n']/w:.2f} E={d['energy_kj_kg']:6.1f}kJ/kg")
    print("\nSame-type period (s):")
    for kind in ("max", "min"):
        pts = [e[0] for e in ext if e[2] == kind]
        print(f"  {kind}: {[round(pts[i+1]-pts[i], 1) for i in range(len(pts)-1)]}")
    print("\nClassical phugoid period 2*pi*V/(g*sqrt(2)):")
    for i in range(len(ext) - 1):
        a, b = ext[i], ext[i + 1]
        seg = [d for d in rs if a[0] <= d["t"] <= b[0]]
        if seg:
            vm = statistics.mean(d["speed_mps"] for d in seg)
            print(f"  {a[2]}->{b[2]} dt={b[0]-a[0]:6.1f}s  meanV={vm:6.1f}  T_classical={2*math.pi*vm/(G0*math.sqrt(2)):6.1f}s")
    print("\nPer-cycle work (kJ/kg, mass-normalised) and energy change:")
    for i in range(len(ext) - 1):
        a, b = ext[i], ext[i + 1]
        seg = [d for d in rs if a[0] <= d["t"] < b[0]]
        if not seg:
            continue
        wt = sum((d["thrust_n"] / d["mass_kg"]) * d["speed_mps"] for d in seg) / 1000.0
        wd = sum((d["drag_n"] / d["mass_kg"]) * d["speed_mps"] for d in seg) / 1000.0
        de = at(b[0])["energy_kj_kg"] - at(a[0])["energy_kj_kg"]
        print(f"  {a[2]}->{b[2]} t={a[0]:.0f}-{b[0]:.0f}s dt={b[0]-a[0]:.0f}s  Wthrust={wt:7.1f}  Wdrag={wd:7.1f}  "
              f"Wnet={wt-wd:+7.1f}  dE={de:+7.1f}  fuel {at(a[0])['fuel_kg']:.0f}->{at(b[0])['fuel_kg']:.0f}kg")
    aoa = [d["aoa_deg"] for d in rs if d["speed_mps"] > 80.0]
    print(f"\nAoA over flight (v>80 m/s): min={min(aoa):.2f} max={max(aoa):.2f} mean={statistics.mean(aoa):.2f} deg")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
