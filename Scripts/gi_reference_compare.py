"""Compare DDGI irradiance with the path-traced reference written by Player --gi-reference.

Both maps hold E/pi (average incoming radiance, linear) at the same grid of visible points. Reports the
luminance-weighted relative error overall and per screen region, and writes false-colour images:
reference / DDGI (same exposure) and log2(DDGI / reference).

Usage: python Scripts/gi_reference_compare.py <dir> [--region name:x,y,w,h ...] [--out <png prefix>]
Regions are in reference-grid texels (screen pixels / stride).
"""
import argparse
import sys

import numpy as np


def read_pfm(path):
    with open(path, "rb") as f:
        if f.readline().strip() != b"PF":
            raise ValueError(f"{path}: not an RGB PFM")
        width, height = map(int, f.readline().split())
        scale = float(f.readline())
        data = np.frombuffer(f.read(), dtype="<f4" if scale < 0 else ">f4")
    return np.flipud(data.reshape(height, width, 3)).astype(np.float64)


def luminance(rgb):
    return rgb @ np.array([0.2126, 0.7152, 0.0722])


def stats(ref, ddgi, mask):
    r, d = luminance(ref)[mask], luminance(ddgi)[mask]
    if r.size == 0:
        return None
    ratio = np.log2(np.maximum(d, 1e-6) / np.maximum(r, 1e-6))
    return {
        "points": int(r.size),
        "ref_mean": r.mean(),
        "ddgi_mean": d.mean(),
        "bias": d.sum() / max(r.sum(), 1e-9) - 1.0,  # energy error: + means DDGI too bright
        "rel_l1": np.abs(d - r).sum() / max(r.sum(), 1e-9),  # luminance-weighted mean relative error
        "log2_median": float(np.median(ratio)),
        "log2_p10": float(np.percentile(ratio, 10)),
        "log2_p90": float(np.percentile(ratio, 90)),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--region", action="append", default=[], help="name:x,y,w,h in grid texels")
    ap.add_argument("--out", help="write <out>_ref_ddgi.png and <out>_log2ratio.png")
    args = ap.parse_args()

    ref = read_pfm(f"{args.dir}/reference.pfm")
    ddgi = read_pfm(f"{args.dir}/ddgi.pfm")
    valid = luminance(ref) > 0.0  # sky texels are never written
    rows = [("all", valid)]
    for spec in args.region:
        name, box = spec.split(":")
        x, y, w, h = map(int, box.split(","))
        m = np.zeros_like(valid)
        m[y : y + h, x : x + w] = True
        rows.append((name, m & valid))

    print(f"grid {ref.shape[1]}x{ref.shape[0]}, {int(valid.sum())} surface points")
    print(f"{'region':<12}{'points':>8}{'ref':>9}{'ddgi':>9}{'bias':>9}{'relL1':>8}{'log2 p10/med/p90':>22}")
    for name, m in rows:
        s = stats(ref, ddgi, m)
        if not s:
            continue
        print(
            f"{name:<12}{s['points']:>8}{s['ref_mean']:>9.4f}{s['ddgi_mean']:>9.4f}{s['bias']:>+9.1%}"
            f"{s['rel_l1']:>8.1%}   {s['log2_p10']:+.2f} / {s['log2_median']:+.2f} / {s['log2_p90']:+.2f}"
        )

    if args.out:
        from PIL import Image

        exposure = 0.5 / max(np.percentile(luminance(ref)[valid], 90), 1e-6)

        def tonemap(x):
            return (np.clip((x * exposure) ** (1 / 2.2), 0, 1) * 255).astype(np.uint8)

        Image.fromarray(np.concatenate([tonemap(ref), tonemap(ddgi)], 1)).save(f"{args.out}_ref_ddgi.png")
        ratio = np.log2(np.maximum(luminance(ddgi), 1e-6) / np.maximum(luminance(ref), 1e-6))
        t = np.clip(ratio / 2.0, -1, 1)  # +-2 stops full scale: red = DDGI too bright, blue = too dark
        img = np.stack([np.clip(t, 0, 1), np.zeros_like(t), np.clip(-t, 0, 1)], -1)
        img = 0.25 + 0.75 * img
        img[~valid] = 0
        Image.fromarray((img * 255).astype(np.uint8)).save(f"{args.out}_log2ratio.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
