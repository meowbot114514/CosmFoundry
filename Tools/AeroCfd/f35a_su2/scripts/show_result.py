import json, sys

for p in sys.argv[1:]:
    d = json.load(open(p))
    print("==", p)
    h = d.get("history", {})
    if h:
        print("  iters", h["rows"], "tail CL/CD/CMy/CMz:",
              h.get("CL_avg_tail"), h.get("CD_avg_tail"), h.get("CMy_avg_tail"), h.get("CMz_avg_tail"))
        print("  last:", {k: round(h["last"].get(k, 0), 5) for k in ("rms[Rho]", "rms[RhoE]", "CL", "CD", "CMy", "CMz")})
    f = d.get("forces", {})
    if f.get("markers"):
        for n, m in f["markers"].items():
            print(f"  {n:14s} CL={m.get('CL', 0):8.4f} CD={m.get('CD', 0):8.4f} CMy={m.get('CMy', 0):9.4f} "
                  f"CMz={m.get('CMz', 0):9.4f} CFy={m.get('CFy', 0):8.4f} CFz={m.get('CFz', 0):8.4f}")
    print("  elapsed", d.get("elapsed_s"))
