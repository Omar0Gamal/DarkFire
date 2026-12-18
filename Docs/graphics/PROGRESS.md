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

### GPU time (1080p, profile-only run: 600 frames, average after 120 warm-up)

Profile runs must not capture screenshots at the same time: readback stalls let the laptop GPU clock down
and inflated the first measurement (DDGI 5.64 ms, frame 20.83 ms). Profile-only runs repeat within about 1%.

| Pass | ms |
|:--|--:|
| ForwardOpaquePass | 10.62 |
| DDGIPass | 4.81 |
| SSAOPass | 2.09 |
| ShadowPass | 0.63 |
| SSRPass | 0.62 |
| TAAPass | 0.48 |
| PostProcessPass | 0.37 |
| DepthPrepass | 0.27 |
| BloomPass | 0.19 |
| Other passes | < 0.05 each |
| **Frame** | **20.13** |

The 16.6 ms (60 fps) budget is already exceeded before any quality work. ForwardOpaquePass is half the frame,
so the later phases have to recover time there as well as in DDGIPass.

## Phase 1: debug views without the TAA jitter

Debug views now render without the projection jitter (the lit view still uses it for TAA).

| View | flicker before | after | Gate limit |
|:--|--:|--:|--:|
| Lit | 0.162 | 0.162 (unchanged) | 0.17 |
| 2: raw SSAO | 2.493 | 0.0001 | 0.01 |
| 3: DDGI irradiance | 1.318 | 0.049 | 0.055 |
| 8, 9, 10: normals, albedo, metal/rough | n/a | 0.0 | n/a |

## Phase 2: DDGI stability, convergence and cost

- Probe on/off state now comes only from the CPU relocation pass. The GPU no longer re-tests each probe with
  that frame's random rays (which flipped probes near walls and wiped their history).
- Depth moments use fixed rays, so they are gathered once after a reset instead of every frame.
- After a reset the probes average all frames so far (hysteresis 1 - 1/(n+1)) before the steady 0.97 applies.

| Measure | Before | After |
|:--|--:|--:|
| DDGI view flicker | 0.049 | 0.047 (Gate limit 0.05) |
| Arch underside, frames to reach 95% of final brightness after load | ~141 | ~51 |
| Lit archway drift, frames 600 to 3600 (recess / soffit) | -0.38% / +0.18% | -0.39% / +0.18% |
| DDGIPass GPU time | 4.81 ms | 3.28 ms |
| Frame GPU time | 20.13 ms | 18.48 ms |

The lit view's remaining flicker sits on geometric edges, the gold emblems and foliage (TAA residue on fine
detail), not in DDGI. DDGIPass is still above the 2.5 ms target: about 1.1 ms of it is the shadow ray traced
for every probe ray hit.

## Phase 3: temporally accumulated SSAO

The GTAO noise was fixed per pixel, so the 5×5 blur left diagonal banding. The noise now advances every frame
and `SSAOTemporalPS` blends it into a reprojected history (rejected on a >2% view-depth mismatch or off
screen; new pixels average 1/(n+1) until the steady blend of 0.05). The blur runs on the accumulated AO.

| Measure | Before | After |
|:--|--:|--:|
| Raw SSAO view flicker | 0.0001 (frozen, banded noise) | 0.086 (Gate limit 0.09) |
| Lit view flicker | 0.162 | 0.161 |
| SSAOPass GPU time | 2.09 ms | 2.15 ms |
| Lit image mean luma | 53.85 | 53.81 |

Validation test 6 (SSAO crevice, halo and grazing angle) still passes: grazing 0.996, crease 0.337, halo border
1.000.

## Phase 4: prefiltered HDRI sky for lighting

An HDRI sky used to be bound to lighting as-is: specular sampled its box-filtered mips (mip = roughness × 5)
and diffuse sampled mip 5 as if it were irradiance. Each sky texture is now convolved once on the GPU
(`ConvolveIBLCS`): mips 0–5 GGX-prefiltered for roughness 0–1, mip 6 cosine-convolved irradiance, both with
filtered importance sampling and no luminance clamp. The visible skybox and DDGI's escaped rays still use
the source texture.

- Validation 6/6 pass: white furnace 0.9995–1.0000, lookdev 18% grey 0.1795 (target 0.18), PBR matrix
  highlight width strictly increasing with roughness.
- Sponza is unchanged (mean luma 53.81 before and after): its diffuse light comes entirely from DDGI and its
  reflections from the baked reflection probe, so the sky texture barely reaches its surfaces.

## Phase 5: path-traced irradiance reference

`Player --gi-reference <dir> [--gi-reference-stride N]` path-traces irradiance (E/π) at a grid of visible
points through the same scene BVH, materials and lights the DDGI probes use (6 bounces, one path per point
per frame), and records DDGI's value at the same points. `Scripts/gi_reference_compare.py <dir>` reports the
error. The hit shading moved to `DDGIHitLighting.hlsli` so both shaders share it; rendering is unchanged.

Sponza, default camera, 2048 paths per point (480×270 points, stride 4):

| Region | Reference | DDGI | Energy error | Mean relative error |
|:--|--:|--:|--:|--:|
| Whole view | 0.0337 | 0.0340 | +0.8% | 21.2% |
| Left arch underside | 0.0063 | 0.0068 | +7.9% | 18.1% |
| Right arch underside | 0.0102 | 0.0113 | +10.7% | 18.6% |
| Right curtains | 0.0236 | 0.0220 | −7.0% | 14.0% |
| Left wall (shade) | 0.0121 | 0.0103 | −15.3% | 22.0% |
| Floor | 0.0720 | 0.0741 | +2.9% | 14.9% |

DDGI conserves energy: the whole view is within 1% of the reference. The per-point error is detail that
2 m probes cannot resolve (SSAO covers contact detail). Normal bias sweep: 0.10 makes the shaded wall −30%;
0.28 (the clamp limit) gives a mixed, insignificant change (20.8% overall), so 0.25 stays. A 1.5 m spacing
needs 3888 probes, past the 2048-probe limit; the extra probes were silently inactive, so DDGI now logs a
warning when a volume exceeds the limit.

So Sponza's dark look is not a GI error: indirect light is right for the light that enters the scene.

### Light levels and exposure

- The sky HDRI does not double-count the sun: its sun is clipped to a soft glow (peak 8.5 over 0.03 sr; the
  real sun subtends 0.00007 sr) that supplies 11% of the sky's horizontal irradiance.
- Sun : sky horizontal irradiance is 9 × sin 63° ≈ 8.0 : 0.40 × 4 = 1.6, about 5 : 1, as on a clear day
  (~100 klx sun, 15–25 klx sky).
- Exposure stays at 14: the brightest 0.1% of pixels already reach 219/255 on the sunlit walls, so a brighter
  median would wash them out. Sponza lit view: median luma 44, 3.4% near-black (16.5% in December), 0% clipped.

## Frame time

Profiled the forward pass with one feature removed at a time: DDGI lookups cost 5.7 ms of its 10.3 ms;
soft and contact shadows were cheap. Changes:

- The diffuse and reflection-direction DDGI lookups now share one set of probe weights (one extra atlas fetch
  per probe instead of a second full lookup). Forward pass about −1.3 ms.
- The SSAO blur reads AO and linear depth from the temporal pass's output in one fetch per tap. About −0.3 ms.
- Tried and rejected: a sparse 9-tap SSAO blur (−0.26 ms more) doubled flicker in the SSAO view (0.184 against
  the 0.09 limit). The cloth back-side DDGI lookup (0.9 ms) stays: it carries light through the curtains and
  needs probes on the other side.

Interleaved A/B with the previous shaders, same machine state: 20.2 → 18.0 ms (−11%). The laptop's GPU timing
drifts between runs with power state, so compare builds with interleaved runs. Measured directly, the final
shaders ran at 16.57, 16.65 and 16.75 ms in three runs early on and 17.7–18.1 ms later: the frame is at the
16.6 ms (60 fps) budget, not safely inside it.

## Input latency and SSAO against the path-traced reference

- **Input lag:** the frame-latency waitable object did not bound the GPU queue on the hybrid-GPU laptop; 8+
  frames were queued when input was read (~150 ms to screen) and the CPU stalled in the driver for 16 ms per
  frame. The swap chain now fences each present (event query) and waits until the previous frame finished
  before reading input: 1 frame in flight, 0.5 ms of real CPU work, frame time 16.5 → 17.4 ms.
- **Would a path trace be brighter?** Slightly. The GI reference now records the screen-space AO, so it
  compares what is shaded (DDGI × multi-bounce AO) with the path trace. With the 1.2 m SSAO radius the shaded
  indirect light was −5.0% overall and −12.5% on the back wall: SSAO re-applied occlusion that 2 m probes
  already capture. At 0.6 m it is −3.0% overall with the lowest per-point error (19.9%), so Sponza uses 0.6 m.
  The shaded left wall stays about −15% dark; that part is DDGI's own (−15% with SSAO off).
