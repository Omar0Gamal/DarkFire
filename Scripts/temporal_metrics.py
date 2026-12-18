"""Temporal stability and drift metrics for a frame sequence captured with Player --sequence-dir.

Usage:
  python Scripts/temporal_metrics.py <dir> [--region x,y,w,h] [--json out.json] [--heatmap out.png]

All numbers are on 8-bit luma (Rec.709 weights, 0-255) of the captured PNGs:
  flicker      mean absolute luma change between consecutive frames, averaged over all pixels
  stddev_mean  per-pixel standard deviation over the sequence, averaged over all pixels
  stddev_p99   99th percentile of that per-pixel standard deviation (localised shimmer)
  drift        (last - first) / first of the region's mean luma (whole image without --region)
"""

import argparse
import glob
import json
import os
import sys

import numpy as np
from PIL import Image


def load_luma(path):
    rgb = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
    return rgb[..., 0] * 0.2126 + rgb[..., 1] * 0.7152 + rgb[..., 2] * 0.0722


def parse_region(text, shape):
    if not text:
        return 0, 0, shape[1], shape[0]
    x, y, w, h = (int(v) for v in text.split(","))
    return x, y, w, h


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dir")
    parser.add_argument("--region", default="")
    parser.add_argument("--json", default="")
    parser.add_argument("--heatmap", default="")
    parser.add_argument("--max-flicker", type=float, default=None, help="exit 1 when flicker is above this")
    args = parser.parse_args()

    files = sorted(glob.glob(os.path.join(args.dir, "frame_*.png")))
    if len(files) < 2:
        print(f"[temporal] need at least 2 frames in {args.dir}, found {len(files)}")
        return 1

    frames = np.stack([load_luma(f) for f in files])
    x, y, w, h = parse_region(args.region, frames.shape[1:])
    region_means = frames[:, y : y + h, x : x + w].mean(axis=(1, 2))

    diffs = np.abs(np.diff(frames, axis=0))
    stddev = frames.std(axis=0)
    first = float(region_means[0])
    result = {
        "frames": len(files),
        "first": os.path.basename(files[0]),
        "last": os.path.basename(files[-1]),
        "flicker": round(float(diffs.mean()), 4),
        "stddev_mean": round(float(stddev.mean()), 4),
        "stddev_p99": round(float(np.percentile(stddev, 99)), 4),
        "region": [x, y, w, h],
        "region_mean_first": round(first, 3),
        "region_mean_last": round(float(region_means[-1]), 3),
        "drift": round((float(region_means[-1]) - first) / first, 5) if first > 1e-3 else 0.0,
        "region_means": [round(float(v), 3) for v in region_means],
    }

    print(
        f"[temporal] {result['frames']} frames  flicker {result['flicker']}  stddev mean {result['stddev_mean']}"
        f"  p99 {result['stddev_p99']}  drift {result['drift'] * 100:+.2f}% "
        f"({result['region_mean_first']} -> {result['region_mean_last']})"
    )

    if args.json:
        os.makedirs(os.path.dirname(os.path.abspath(args.json)), exist_ok=True)
        with open(args.json, "w", encoding="utf-8") as fh:
            json.dump(result, fh, indent=2)
    if args.heatmap:
        scaled = np.clip(stddev * 16.0, 0, 255).astype(np.uint8)  # stddev 16 -> white
        Image.fromarray(scaled, mode="L").save(args.heatmap)
    if args.max_flicker is not None and result["flicker"] > args.max_flicker:
        print(f"[temporal] FAIL: flicker {result['flicker']} is above the limit {args.max_flicker}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
