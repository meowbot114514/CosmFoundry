"""CosmAtmosphere::Sample mirror (Foundry-1 body defaults as in CosmF35AAircraftTest)."""
import math


def sample_air(datum_alt=1201.0, top=100000.0, datum_rho=1.41229, H=8434.43,
               sea=1200.0, T0=288.15):
    gas = 287.05
    T0c = min(max(T0, 80.0), 1500.0)
    H = max(H, 1.0)
    SeaM = min(max(sea, 0.0), min(top, H * 10.0))
    Z = max(0.0, datum_alt - SeaM)
    RefT = 288.15
    RefH = 287.05 * 288.15 / 9.80665
    LapseScale = (T0c / H) * (RefH / RefT)
    TropLapse = 0.0065 * LapseScale
    WarmLapse = 0.0015 * LapseScale
    CoolLapse = 0.0020 * LapseScale
    TropM = min(1.25 * H, T0c * 0.28 / TropLapse)
    ColdTop = 2.2 * H
    WarmTop = 5.5 * H
    T1 = T0c - TropLapse * min(Z, TropM)
    T2 = T1 + WarmLapse * min(max(Z - ColdTop, 0.0), WarmTop - ColdTop)
    ColdDrop = min(3 * H, 0.125 * T0c / CoolLapse)
    T3 = T2 - CoolLapse * min(max(Z - WarmTop, 0.0), ColdDrop)
    ColdEnd = WarmTop + ColdDrop
    Column = (math.log(T0c / T1) / TropLapse
              + min(max(Z - TropM, 0.0), ColdTop - TropM) / T1
              + math.log(T2 / T1) / WarmLapse
              + math.log(T2 / T3) / CoolLapse
              + max(0.0, Z - ColdEnd) / T3)
    fade_arg = min(max((top - datum_alt) / (top * 0.05), 0.0), 1.0)
    Fade = fade_arg * fade_arg * (3 - 2 * fade_arg)
    Pressure = (datum_rho * gas * T0c * Fade
                * math.exp(-(min(max(datum_alt, 0.0), SeaM) + T0c * Column) / H))
    rho = Pressure / (gas * T3)
    a = math.sqrt(1.4 * gas * T3)
    return {"density": rho, "sound": a, "pressure": Pressure, "temperature": T3}


if __name__ == "__main__":
    for h in (0.0, 11000.0):
        s = sample_air(1201.0 + h)
        print(f"alt {h:.0f}: rho {s['density']:.5f}, a {s['sound']:.2f}, T {s['temperature']:.1f}")
    ref = sample_air(1200.0)
    print("sea-level reference rho", ref["density"])
