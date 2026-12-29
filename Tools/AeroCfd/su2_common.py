"""Shared helpers for the SU2 smoke/benchmark scripts in Tools/AeroCfd.

Pure standard library; Windows-aware process memory polling with graceful
fallback on other platforms.
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import glob
import json
import math
import os
import subprocess
import threading
import time
from pathlib import Path
from shutil import which

DEFAULT_PRESSURE_PA = 101325.0
DEFAULT_TEMPERATURE_K = 288.15


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [
        ("cb", wt.DWORD),
        ("PageFaultCount", wt.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
    ]


def process_memory_mb(pid: int):
    """Return (working_set_mb, peak_working_set_mb, private_mb) for one PID."""
    try:
        handle = ctypes.windll.kernel32.OpenProcess(0x0400 | 0x0010, False, int(pid))
        if not handle:
            return (0.0, 0.0, 0.0)
        try:
            pmc = PROCESS_MEMORY_COUNTERS()
            pmc.cb = ctypes.sizeof(PROCESS_MEMORY_COUNTERS)
            ok = ctypes.windll.psapi.GetProcessMemoryInfo(handle, ctypes.byref(pmc), pmc.cb)
            if not ok:
                return (0.0, 0.0, 0.0)
            mb = 1024.0 * 1024.0
            return (pmc.WorkingSetSize / mb, pmc.PeakWorkingSetSize / mb, pmc.PagefileUsage / mb)
        finally:
            ctypes.windll.kernel32.CloseHandle(handle)
    except Exception:
        return (0.0, 0.0, 0.0)


def sutherland_mu(t_kelvin: float) -> float:
    return 1.716e-5 * (t_kelvin / 273.15) ** 1.5 * (273.15 + 110.4) / (t_kelvin + 110.4)


def freestream_reynolds(mach: float, pressure_pa: float = DEFAULT_PRESSURE_PA,
                        temp_k: float = DEFAULT_TEMPERATURE_K, ref_length_m: float = 1.0) -> float:
    gamma = 1.4
    gas_constant = 287.058
    rho = pressure_pa / (gas_constant * temp_k)
    sound = math.sqrt(gamma * gas_constant * temp_k)
    return rho * mach * sound * ref_length_m / sutherland_mu(temp_k)


def solve_stretch(nrad: int, r_inner: float, r_far: float, first_cell: float) -> float:
    """Find geometric clustering exponent so the first radial layer equals first_cell."""
    uniform = (r_far - r_inner) / nrad
    target = min(first_cell, uniform * 0.99)
    lo, hi = 1.0e-4, 40.0

    def dr0(s: float) -> float:
        return (r_far - r_inner) * math.expm1(s / nrad) / math.expm1(s)

    if dr0(hi) > target:
        return hi
    for _ in range(80):
        mid = 0.5 * (lo + hi)
        if dr0(mid) > target:
            lo = mid
        else:
            hi = mid
    return 0.5 * (lo + hi)


def find_su2(explicit: str | None = None) -> str | None:
    """Locate SU2_CFD via flag, env (SU2_CFD_EXE/SU2_CFD/SU2_HOME), PATH, or local unpack."""
    if explicit:
        p = Path(explicit)
        return str(p) if p.exists() else None
    for env_name in ("SU2_CFD_EXE", "SU2_CFD"):
        env = os.environ.get(env_name)
        if env and Path(env).exists():
            return env
    home = os.environ.get("SU2_HOME")
    if home:
        for name in ("SU2_CFD.exe", "SU2_CFD"):
            p = Path(home) / "bin" / name
            if p.exists():
                return str(p)
    for name in ("SU2_CFD", "SU2_CFD.exe"):
        found = which(name)
        if found:
            return found
    # Local Windows installs unpacked next to a drive root (e.g. D:\\SU2_v8.6.0_win64-omp).
    for pattern in ("C:/SU2*/bin/SU2_CFD.exe", "D:/SU2*/bin/SU2_CFD.exe", "E:/SU2*/bin/SU2_CFD.exe"):
        candidates = sorted(glob.glob(pattern))
        if candidates:
            return candidates[-1]
    return None


def read_history(path: Path):
    """Read SU2 history.csv; return column names, row count and last row dict."""
    if not path.exists():
        return None
    rows = []
    with path.open("r", encoding="utf-8", errors="replace") as fh:
        header = [h.strip().strip('"') for h in fh.readline().strip().split(",")]
        for line in fh:
            if line.strip():
                rows.append(line.strip().split(","))
    if not rows:
        return {"columns": header, "iterations": 0, "last": {}}
    last = {header[i]: rows[-1][i].strip() for i in range(min(len(header), len(rows[-1])))}
    return {"columns": header, "iterations": len(rows), "last": last}


def run_su2(exe: str, cfg_name: str, cwd: Path, threads: int, log_path: Path,
            history_path: Path, stale_files=()):
    """Run SU2_CFD with bounded OpenMP threads, streaming log and polling memory."""
    for stale in stale_files:
        if stale.exists():
            stale.unlink()
    env = os.environ.copy()
    env["OMP_NUM_THREADS"] = str(threads)
    cmd = [exe, "-t", str(threads), cfg_name]
    t0 = time.perf_counter()
    peak_ws = 0.0
    peak_private = 0.0
    tail = []
    with subprocess.Popen(cmd, cwd=str(cwd), env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                          errors="replace", bufsize=1) as proc:
        with log_path.open("w", encoding="utf-8") as log_fh:
            def reader():
                for ln in proc.stdout:
                    log_fh.write(ln)
                    tail.append(ln.rstrip("\n"))
                    if len(tail) > 60:
                        del tail[: len(tail) - 60]
            th = threading.Thread(target=reader, daemon=True)
            th.start()
            while proc.poll() is None:
                ws, pws, priv = process_memory_mb(proc.pid)
                peak_ws = max(peak_ws, ws, pws)
                peak_private = max(peak_private, priv)
                time.sleep(0.05)
            th.join(timeout=3.0)
        rc = proc.returncode
    elapsed = time.perf_counter() - t0
    return {
        "cmd": cmd, "exit_code": rc, "wall_s": elapsed,
        "peak_working_set_mib": peak_ws, "peak_private_mib": peak_private,
        "tail": tail,
    }


def write_json(path: Path, payload) -> None:
    path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
