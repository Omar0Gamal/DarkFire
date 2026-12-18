# Graphics progress

Measured numbers for the graphics work: temporal stability, drift and GPU time on the Sponza scene. Every
phase records its numbers here, and `Scripts\Gate.bat` holds the flicker limits, which only go down.

Machine: RTX 3050 Ti Laptop GPU, 1920×1080, Release build, `Templates/GraphicsTest3D` Sponza scene, default camera.

## How to measure

```
Player --project Templates\GraphicsTest3D\Project.dfproj --scene Scenes/SponzaAtrium.scene ^
       [--debug-view N] --sequence-dir <dir> --sequence-start 240 --sequence-count 16 [--profile-out <json>]
python Scripts\temporal_metrics.py <dir> [--region x,y,w,h] [--heatmap stddev.png]
```

- **flicker:** mean absolute luma change between consecutive frames (0–255), averaged over the image.
- **stddev p99:** 99th percentile of each pixel's standard deviation over the sequence (local shimmer).
- **drift:** relative change of a region's mean luma from the first to the last captured frame.
- **GPU ms:** D3D11 timestamp queries per top-level pass (`--profile-out`), averaged after 120 warm-up frames.

## Phase 0 baseline (before any fixes)

### Temporal stability (16 frames from frame 240, fixed camera)

| View | flicker | stddev mean | stddev p99 | Gate limit |
|:--|--:|--:|--:|--:|
| Lit (TAA on) | 0.162 | 0.158 | 1.14 | 0.17 |
| 2: raw SSAO | 2.493 | 1.792 | 28.81 | 2.62 |
| 3: DDGI irradiance | 1.318 | 0.930 | 10.14 | 1.39 |

### Archway drift

| Capture | Region | First → last | Drift |
|:--|:--|:--|--:|
| Fixed camera, lit, frames 120–3600 | back arch recess (870,620,180,160) | 26.56 → 27.05 | +1.9% |
| Fixed camera, lit, frames 120–3600 | upper-left arch soffit (260,170,280,150) | 27.41 → 29.08 | +6.1% |
| Fixed camera, view 3, frames 120–3600 | back arch recess | 3.52 → 3.71 | +5.4% |
| Demo, same pose on loops 1–3 (frames 600/2340/4080, auto-exposure on) | whole image | 50.96 → 50.92 | −0.1% |
| Demo, same pose on loops 1–3, view 3 | whole image | 27.52 → 27.39 | −0.5% |

The Player shows no long-term darkening: the fixed-camera regions settle within a few hundred frames, and the
same demo pose matches across loops to within 0.7/255 in every 120-pixel block. The darkening reported in the
Editor is not reproduced here yet.

### GPU time (1080p, average of 135 frames after 120 warm-up)

| Pass | ms |
|:--|--:|
| ForwardOpaquePass | 10.63 |
| DDGIPass | 5.64 |
| SSAOPass | 1.99 |
| ShadowPass | 0.60 |
| SSRPass | 0.61 |
| TAAPass | 0.47 |
| PostProcessPass | 0.37 |
| DepthPrepass | 0.29 |
| BloomPass | 0.19 |
| Other passes | < 0.05 each |
| **Frame** | **20.83** |

The 16.6 ms (60 fps) budget is already exceeded before any quality work, so the later phases also have to
recover time, mainly in DDGIPass and ForwardOpaquePass.
