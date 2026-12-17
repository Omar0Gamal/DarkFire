"""Compare rendered captures against committed baselines.

Usage: python Scripts/image_diff.py <baseline_dir> <capture_dir> [--max-diff N] [--max-mean F]

Every image under <baseline_dir> (recursively) must exist at the same relative path under
<capture_dir> and match it within the tolerances. On this engine captures are bit-identical
from run to run on one machine, so the defaults only allow last-bit float noise.
Requires Pillow and numpy (pip install pillow numpy).
"""

import argparse
import pathlib
import sys

import numpy as np
from PIL import Image

IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg"}


def load_rgb(path: pathlib.Path) -> np.ndarray:
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.int16)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline_dir", type=pathlib.Path)
    parser.add_argument("capture_dir", type=pathlib.Path)
    parser.add_argument("--max-diff", type=int, default=2, help="largest allowed per-channel difference (0-255)")
    parser.add_argument("--max-mean", type=float, default=0.01, help="largest allowed mean per-channel difference")
    args = parser.parse_args()

    baselines = sorted(p for p in args.baseline_dir.rglob("*") if p.suffix.lower() in IMAGE_SUFFIXES)
    if not baselines:
        print(f"[image_diff] No baseline images found in {args.baseline_dir}")
        return 1

    failures = 0
    for baseline in baselines:
        rel = baseline.relative_to(args.baseline_dir)
        capture = args.capture_dir / rel
        if not capture.exists():
            print(f"[FAIL] {rel}: capture missing ({capture})")
            failures += 1
            continue

        a = load_rgb(baseline)
        b = load_rgb(capture)
        if a.shape != b.shape:
            print(f"[FAIL] {rel}: size {b.shape[1]}x{b.shape[0]} != baseline {a.shape[1]}x{a.shape[0]}")
            failures += 1
            continue

        diff = np.abs(a - b)
        max_diff = int(diff.max())
        mean_diff = float(diff.mean())
        changed = float((diff.max(axis=2) > 0).mean() * 100.0)
        ok = max_diff <= args.max_diff and mean_diff <= args.max_mean
        status = "PASS" if ok else "FAIL"
        print(f"[{status}] {rel}: max {max_diff}, mean {mean_diff:.4f}, changed px {changed:.3f}%")
        if not ok:
            failures += 1

    print(f"[image_diff] {len(baselines) - failures}/{len(baselines)} images match")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
