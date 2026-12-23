"""Measure consecutive SurfaceAudit captures in 8-bit luma. Requires Pillow and NumPy."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image


def measure(folder, body):
    previous = None
    means, changes, fractions = [], [], []
    for index in range(12):
        with Image.open(folder / f"G4_{body}_{index:02}.png") as image:
            frame = np.asarray(image.convert("L"), dtype=np.float32)
        means.append(float(frame.mean(dtype=np.float64)))
        if previous is not None:
            diff = np.abs(frame - previous)
            changes.append(float(diff.mean()))
            fractions.append(float((diff > 8).mean()))
        previous = frame
    print(f"{body} mean={np.mean(means):.4f} max_mean_step={np.max(np.abs(np.diff(means))):.5f} "
          f"max_frame_mae={max(changes):.5f} max_fraction_above_8={max(fractions):.6%}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[2] / "Saved/Screenshots/WindowsEditor")
    args = parser.parse_args()
    for name in ("Foundry-1", "Dustmoon"):
        measure(args.folder, name)
