# Refactor progress

Goal: bring the codebase in line with [`Docs/conventions.md`](../conventions.md) without changing behaviour or pixels.
Every step lands on its own `refactor/<nn>-<name>` branch and is merged into `main` only after `Scripts\Gate.bat` passes.

## How a step is checked

`Scripts\Gate.bat` runs:
1. Debug and Release builds (warnings are errors).
2. `Scripts\Test.bat Release`.
3. The graphics validation suite (`Player.exe --validate-gfx all`), which must pass 6/6.
4. Sponza captures (lit, raw SSAO view, DDGI irradiance view).
5. `Scripts\image_diff.py`: all 15 captures against `Tests\Baselines` (max per-channel difference 2, mean 0.01).

Captures are bit-identical from run to run on the reference machine (checked 2026-12-17 on an RTX 3050 Ti Laptop GPU,
driver 621.47: two runs of every capture differed by 0). Baselines are machine- and driver-specific; after a driver update,
rerun `Scripts\Gate.bat --rebaseline` on a known-good commit and commit the new baselines on their own.

`python Scripts\audit_metrics.py --format` produces the metrics below.

## Metrics

| Metric | Before (2026-12-17, `fc27f1c`) | Now |
| :--- | ---: | ---: |
| Functions > 120 lines (heuristic) | 78 | 78 |
| Functions > 60 lines (heuristic) | 218 | 218 |
| `SceneRenderer` `m_` fields | 226 | 226 |
| Header function names PascalCase / camelCase (heuristic, includes constructors) | 535 / 2061 | 535 / 2061 |
| Top-level namespaces | Core, Editor, Physics, Runtime, Platform, dfcook, Audio | same |
| `try` / `throw` / `catch(...)` | 28 / 5 / 22 | 28 / 5 / 22 |
| Upward includes from `Engine/Core` | 9 in 7 files | 9 in 7 files |
| `Engine/Runtime` files including ImGui | 4 | 4 |
| `EngineContext` users / `void*` in `EngineContext.h` | 29 / 6 | 29 / 6 |
| `::Get()` singletons (Log, Application, EngineContext, MemorySystem) | 114, 41, 21, 20 | same |
| `reinterpret_cast` / `const_cast` | 113 / 23 | 113 / 23 |
| `shared_ptr<Scene>` | 39 | 39 |
| Lines > 120 columns | 1352 | 1352 |
| Files clang-format would change | 361 / 364 | 361 / 364 |
| Test cases / assertions | 177 / 287,466 | 177 / 287,466 |

## Steps

| # | Step | Status | Merge |
| :-: | :--- | :--- | :--- |
| 0 | Housekeeping: reset dirty submodules, delete stale local branches, move private notes out of the repo | done | (no commit) |
| 1 | Safety net: baselines, `Gate.bat`, `image_diff.py`, `audit_metrics.py`, this file | done | see log |
| 2 | Fast test loop: on-disk cache for runtime-compiled shaders | | |
| 3 | Formatting: fix `.clang-format`, format once, enforce in CI | | |
| 4 | Naming: `.clang-tidy` identifier naming, camelCase functions | | |
| 5 | Namespaces: everything under `df::` | | |
| 6 | Errors: no `catch(...)` / `throw` in first-party code | | |
| 7 | Layering: `Engine/Core` depends on nothing above it | | |
| 8 | `SceneRenderer` passes moved onto `RenderGraph` | | |
| 9 | Long functions: none over 120 lines | | |
| 10 | `EngineContext` and singletons | | |
| 11 | Ownership (`shared_ptr<Scene>`) and `const_cast` audit | | |
| 12 | Tests organised by module | | |
| 13 | Test gaps: VFS, ThreadPool, dfcook, Audio, RenderGraph | | |
| 14 | Feature: work-stealing ThreadPool | | |
| 15 | Feature: zstd-compressed PAKs (`DFPK` v2) | | |
| 16 | Docs: README, conventions, roadmap | | |

## Log

### Step 1: safety net
- Baselines: `Tests/Baselines/` (15 images, 9.9 MB, LFS), captured from `main` @ `fc27f1c`.
- Gate negative test: brightening a 20×20 patch of the Sponza capture by 8 levels fails the gate (max diff 8 > 2).
- Full gate on `main` @ `f115e00`: Debug + Release build, 177/177 tests, validation 6/6, 15/15 images.
- **Open item:** after a laptop reboot, with no code or driver change, `sponza/view2.png` (raw SSAO debug view)
  changed by max 23 levels on 0.089% of pixels, then stayed bit-stable across runs. The lit image and every
  other capture stayed exact. Suspected cause: the 1920×1080 window is larger than the 1536×864 (125% DPI) desktop.
  It was re-baselined. **Rule:** if the gate shows a diff, run it on the base commit too; a diff there is
  environment drift (re-baseline), not a regression.

### Fix outside the plan: red CI on `main` (`3de8947`)
- CI's Debug-ASan test run failed with an AddressSanitizer container-overflow in `Scene::~Scene`. Cause: the
  GraphicsTest3D module test hard-coded `bin/Debug-…` whenever `DF_DEBUG` was set (also set in Debug-ASan), so the
  ASan test binary loaded the non-ASan module. The test now loads the module next to `Tests.exe`.
  Local Debug-ASan run: 177/177 pass, no ASan reports.
- Noted for step 9/10: `Editor/PlaySession.cpp`, `Editor/Panels/PackagingModal.cpp` and `Tools/dfcook/dfcookMain.cpp`
  also hard-code `bin/Debug-…`/`bin/Release-…` paths.
