"""Measure consecutive SurfaceAudit captures in 8-bit luma. Requires Pillow and NumPy."""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image


def measure_ground(path):
    """Look for long, straight jumps in the fixed 2 m view, in either direction."""
    with Image.open(path) as image:
        frame = np.asarray(image.convert("L"), dtype=np.float32)
    # A single steep step can be smeared over three pixels by temporal AA.
    # Vote over possible slopes in a shear transform to distinguish a seam
    # from the high-contrast, but spatially uncorrelated, grain of the soil.
    max_coverage = 0.0
    for view in (frame, frame.T):
        gradient = view[3:] - view[:-3]
        y, x = np.nonzero(np.abs(gradient) > 12)
        # A seam steps in the same direction along its length. Opposing
        # transitions in a mottled but continuous grass patch cancel out.
        votes = np.sign(gradient[y, x])
        width = view.shape[1]
        if not x.size:
            continue
        for i in range(-width, width + 1, 2):
            rows = y - np.rint(x * (i / width)).astype(int) + width
            max_coverage = max(max_coverage, np.abs(np.bincount(rows, votes)).max() / width)
    print(f"{path.stem} luma_std={frame.std():.3f} max_straight_edge={max_coverage:.2%}")
    return max_coverage


def measure(folder, body, prefix="G4", suffix=""):
    paths = [folder / f"{prefix}_{body}_{suffix}{index:02}.png" for index in range(12)]
    if not all(path.exists() for path in paths):
        return None
    previous = None
    means, changes, fractions = [], [], []
    for path in paths:
        with Image.open(path) as image:
            frame = np.asarray(image.convert("L"), dtype=np.float32)
        means.append(float(frame.mean(dtype=np.float64)))
        if previous is not None:
            diff = np.abs(frame - previous)
            changes.append(float(diff.mean()))
            fractions.append(float((diff > 8).mean()))
        previous = frame
    label = f"{prefix}:{body}" if prefix != "G4" else body
    print(f"{label} mean={np.mean(means):.4f} max_mean_step={np.max(np.abs(np.diff(means))):.5f} "
          f"max_frame_mae={max(changes):.5f} max_fraction_above_8={max(fractions):.6%}")
    return max(changes), max(fractions)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[2] / "Saved/Screenshots/WindowsEditor")
    args = parser.parse_args()
    for name in ("Foundry-1", "Dustmoon"):
        measure(args.folder, name)
        measure(args.folder, name, prefix="PqsGround")
    ground = args.folder / "G4_Foundry-1_2m.png"
    if ground.exists() and measure_ground(ground) > 0.5:
        raise SystemExit("Inspect the 2 m shot: a straight intensity jump spans over half the view")
