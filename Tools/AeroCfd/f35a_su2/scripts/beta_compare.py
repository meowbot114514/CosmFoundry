import json, os, sys, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model_ref as mr
from atmo_ref import sample_air

BASE = os.environ.get("SU2_F35_CASES", r"C:\Users\meowb\AppData\Local\Temp\opencode\su2_f35\cases") + r"\full"
MAC = 4.17

def totals(tag):
    d = json.load(open(os.path.join(BASE, tag, "result.json")))
    return d["forces"]["total"]

for mach, tagp, tagm in [(0.8, "fine_m08_b5", "fine_m08_bm5"), (0.3, "fine_m03_b5", "fine_m03_bm5")]:
    p = totals(tagp)  # AoS +5 -> game beta = -5
    m = totals(tagm)  # AoS -5 -> game beta = +5
    # convert to game-sign quantities: game beta = -AoS
    # CSF_game(beta=-5) = p['CSF']; CMz_game(beta=-5)=p['CMz']
    # central derivative wrt game beta (rad), at beta=0:
    dbeta = 10.0 * mr.D2R
    dCSF = (m["CSF"] - p["CSF"]) / dbeta   # beta=+5 value (m) minus beta=-5 value (p)
    dCMz = (m["CMz"] - p["CMz"]) / dbeta
    # model at beta=+-5
    rho = sample_air(1201 + (11000 if mach == 0.8 else 0))
    rho, a = rho["density"], rho["sound"]
    mp = mr.solve_condition(mach, 0.0, -5.0, rho, a)
    mm = mr.solve_condition(mach, 0.0, +5.0, rho, a)
    QS = mp["Q"] * mr.REF_AREA
    m_csf_p = mp["F"][1] / QS; m_cmz_p = mp["M"][0] / (QS * MAC)
    m_csf_m = mm["F"][1] / QS; m_cmz_m = mm["M"][0] / (QS * MAC)
    print(f"M{mach}:")
    print(f"  SU2 game beta=-5: CFy={p['CSF']:+.4f} CMz={p['CMz']:+.4f} CL={p['CL']:+.4f} CD={p['CD']:.4f}")
    print(f"  SU2 game beta=+5: CFy={m['CSF']:+.4f} CMz={m['CMz']:+.4f} CL={m['CL']:+.4f} CD={m['CD']:.4f}")
    print(f"  SU2 central dCFy/dbeta={dCSF:+.3f}/rad dCMz/dbeta={dCMz:+.3f}/rad  yaw stiffness -dCMz/dCFy={-dCMz/dCSF:+.3f}")
    print(f"  model beta=-5: CFy={m_csf_p:+.4f} CMz={m_cmz_p:+.4f} | beta=+5: CFy={m_csf_m:+.4f} CMz={m_cmz_m:+.4f}")
    print(f"  model yaw stiffness ratio (-dCMz/dCFy) = {-(m_cmz_m-m_cmz_p)/(m_csf_m-m_csf_p):+.3f}")
