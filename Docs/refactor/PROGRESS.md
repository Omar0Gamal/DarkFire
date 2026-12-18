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
| Functions > 120 lines | 78 (heuristic); 100 by clang-tidy at the start of step 9 | 0 (clang-tidy `readability-function-size`, CI-enforced) |
| Functions > 60 lines (heuristic) | 218 | 254 (the 120-line cap is the enforced rule) |
| `SceneRenderer` `m_` fields | 226 | 29 (shared state grouped into 15 structs) |
| Header function names PascalCase / camelCase (heuristic, includes constructors) | 535 / 2061 | 212 / 2506 (clang-tidy naming check: 0 violations) |
| Top-level namespaces | Core, Editor, Physics, Runtime, Platform, dfcook, Audio | `df` (+ game templates) |
| `try` / `throw` / `catch(...)` | 28 / 5 / 22 | 17 / 3 / 0 (throws: `std::bad_alloc` in the global `operator new`) |
| Upward includes from `Engine/Core` | 9 in 7 files | 0 (all modules: 0 layering violations, CI-checked) |
| `Engine/Runtime` files including ImGui | 4 | 4 |
| `EngineContext` users / `void*` in `EngineContext.h` | 29 / 6 | 31 / 5 |
| `::get()` singletons (Log, Application, EngineContext, MemorySystem) | 114, 41, 21, 20 | 111, 41, 22, 20 (policy in `Docs/conventions.md`) |
| `reinterpret_cast` / `const_cast` | 113 / 23 | 112 / 21 |
| `shared_ptr<Scene>` | 39 | 41 (kept: shared editor ownership, see step 11) |
| Lines > 120 columns | 1352 | 0 |
| Files clang-format would change | 361 / 364 | 0 / 370 |
| Test cases / assertions | 177 / 287,466 | 203 / 287,683 |

## Steps

| # | Step | Status | Merge |
| :-: | :--- | :--- | :--- |
| 0 | Housekeeping: reset dirty submodules, delete stale local branches, move private notes out of the repo | done | (no commit) |
| 1 | Safety net: baselines, `Gate.bat`, `image_diff.py`, `audit_metrics.py`, this file | done | see log |
| 2 | Fast test loop: on-disk cache for runtime-compiled shaders | done | test run without cooked shaders: 15 min → 61 s cold, 9 s warm |
| 3 | Formatting: fix `.clang-format`, format once, enforce in CI | done | 0 files need formatting; CI checks it |
| 4 | Naming: `.clang-tidy` identifier naming, camelCase functions | done | 0 naming violations (clang-tidy); CI checks changed files |
| 5 | Namespaces: everything under `df::` | done | one root, `df` |
| 6 | Errors: no `catch(...)` / `throw` in first-party code | done | 0 `catch (...)`, enforced in CI |
| 7 | Layering: `Engine/Core` depends on nothing above it | done | `check_layers.py` in CI |
| 8 | `SceneRenderer` passes moved onto `RenderGraph` | partly | state grouped (29 fields); graph routing not done |
| 9 | Long functions: none over 120 lines | done | 100 → 0 over 120 lines (clang-tidy); CI blocks new ones |
| 10 | `EngineContext` and singletons | partly | `EditorContext` typed; singleton policy written down; no injection rewrite |
| 11 | Ownership (`shared_ptr<Scene>`) and `const_cast` audit | done | audited; 1 `const_cast` removed, the rest are API boundaries; `shared_ptr<Scene>` kept (shared editor ownership) |
| 12 | Tests organised by module | done | 43 files moved into 12 module folders; same 180 cases |
| 13 | Test gaps: VFS, ThreadPool, dfcook, Audio, RenderGraph | done | 20 new test cases (180 → 200); audio bus routing was already covered |
| 14 | Feature: work-stealing ThreadPool | done | per-worker deques + injection queue; fork tree 3.4x faster, nested parallelFor ~15% faster |
| 15 | Feature: zstd-compressed PAKs (`DFPK` v2) | done | Engine.pak 3.15 MB → 0.66 MB, Sponza Game.pak 198.4 MB → 144.6 MB; `sponza/view2` re-baselined (see log) |
| 16 | Docs: README, conventions, roadmap | done | test counts, thread pool and PAK claims match the code; function-size rule documented |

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

### Step 2: shader bytecode cache
- `ShaderLibrary::compileSource` now caches bytecode in `%TEMP%\DarkFire\ShaderCache\<hash>.dxbc`. The key is an
  FNV-1a hash of the fully preprocessed source (so any included file counts), entry point, profile, compile flags,
  `D3D_COMPILER_VERSION` and a cache version string. Files are written to a temp name and renamed, so concurrent
  processes never read a partial file. Any cache failure falls back to a normal compile.
- `Tests.exe` (Release) with `Build/Engine/Cooked/Shaders` hidden, i.e. a fresh clone: **15 min 3 s before**,
  **61 s** with an empty cache, **9 s** with a warm cache. 51 entries, 1.2 MB.
- Gate: Debug + Release build, 177/177 tests, 15/15 images exact.
- **Open item (renderer bug, pre-existing):** the first validation run after the gate's earlier work differed in
  tests 1–3 (white furnace, PBR matrix, Macbeth; up to 248 levels) and failed test 3. Three later runs with an empty
  shader cache and one with a warm cache were all bit-exact, and nothing else is cached on disk. Likely cause: those
  tests read a GPU resource that is never cleared, so they see whatever the previous process left in VRAM.
  To investigate in step 8 (each pass will own and clear its targets). If the gate fails only in tests 1–3, re-run it.

### Step 3: formatting
- Root cause of the noise: `.clang-format` said `NamespaceIndentation: None` and expanded one-line accessors,
  while the code does neither. The config now follows the code (indented namespaces, one-line in-class functions,
  one-line if/else and loops, aligned macros, no namespace end comments, CRLF); the sweep is in the commit message.
- Formatting pushed 8 files over the repository audit's 500-line limit (the test was kept as is). Each was split
  first in its own behaviour-neutral commit: shared reflection JSON helpers (removing a duplicated copy) and
  environment serializers, `BoxCollision.cpp`, `TexturePtr`/`BufferPtr` aliases in `SceneRenderer.h`,
  `CookTypes.h` + `MeshOptimization.cpp`, `D3D11Resources.h`, and two test files.
- Then one formatting-only commit (`d598156`, listed in `.git-blame-ignore-revs`).
- CI installs clang-format 21.1.8 from PyPI and runs `Scripts/check_format.py`; CI no longer triggers on the deleted
  `v2-engine` branch.
- Gate: 177/177 tests, 15/15 images exact.

### Step 4: naming
- `.clang-tidy` encodes the conventions (types PascalCase, functions/methods camelCase, private/protected members
  `m_`). Before: 420 declarations violated them (282 functions, 153 methods, 11 type aliases, 1 struct, counted
  across all TUs). After: **0** (`python Scripts/check_naming.py`, all 244 sources).
- Renames keep acronyms (`computeDDGIBVHSceneHash`, `aabbOverlap`) instead of clang-tidy's own fix
  (`computeDdgibvhSceneHash`), using the reference locations clang-tidy exports. Macro bodies and code in inactive
  `#if` branches were fixed from build errors in all four configurations (Debug, Release, Debug-ASan, Dist).
- The memory/profiler/benchmark classes and `Result` had PascalCase aliases next to camelCase functions; the aliases
  are gone (`Result::Ok/Err` → `ok/error`).
- Kept by design (documented in `conventions.md`): exported `DF_*` entry points and `PFN_DF_*` typedefs, ImGui backend
  functions, HLSL mirror types in `Bindings.h`.
- `Scripts/gen_compile_commands.py` builds `compile_commands.json` from the generated `.vcxproj` files (also gives
  clangd working include paths).
- Gate: 177/177 tests, 15/15 images exact; Debug-ASan tests 177/177.

### Step 5: namespaces
- Mapping: `Core` → `df`; `Core::Renderer/RHI/Network/UI/Math` → `df::renderer/rhi/net/ui/math`; top-level
  `Physics/Runtime/Platform/Audio/Editor` → `df::physics/runtime/platform/audio/editor`; `dfcook` → `df::cook`.
- Deviation from the plan text (`df::core`): core types sit directly in `df` (`df::Scene`, `df::Result`). With
  `df::core` as a sibling of `df::renderer`, every unqualified core name used inside the modules would have stopped
  resolving; directly in `df` they resolve exactly as they did inside `Core`.
- Done by a one-off transform over namespace declarations and qualified-name chains (stopping at the first segment
  that is not a namespace, so `MemoryTag::Renderer` and `ImGui::` are untouched). All four configurations built with
  no fixes needed.
- Gate: 177/177 tests, 15/15 images exact; Debug-ASan 177/177; cook + headless smoke test pass.

### Step 6: errors
- `std::stoi`/`std::stof` inside try blocks became `df::parseInt`/`df::parseFloat` (`Engine/Core/StringParse.h`),
  which return `std::nullopt` exactly where the standard functions throw; a test checks this on 34 inputs.
- Whole-document JSON parses use nlohmann's non-throwing `parse(..., nullptr, false)` + `is_discarded()` and log.
- Field-level JSON access keeps a try block but catches only `nlohmann::json::exception`, and logs a warning naming
  the file or property (previously silent). Filesystem calls in those blocks use `std::error_code` overloads.
- `PackagingModal` threw to report cook failures; `cookAndStage()` now returns `df::Result<void, std::string>`.
- Player's top-level `catch (...)` was removed, so a non-`std::exception` reaches the crash handler and writes a
  minidump instead of being swallowed. The `std::exception` catch stays.
- `Scripts/check_exceptions.py` runs in CI; the allow-list is `std::bad_alloc` in `GlobalNewDelete.cpp`.
- Gate: first run failed only `test2_pbr_matrix` (max 121, 0.52% pixels), the known first-run flake in validation
  scenes 1-3; the re-run passed with 179/179 tests and 15/15 images exact. Debug-ASan 179/179.

### Step 7: layering
- Layers (bottom to top): Core; Platform, RHI, Audio, Physics, Shaders; Renderer, Network; UI; Scripting; Runtime;
  then Editor, Player, Tools, Templates, Tests. `Scripts/check_layers.py` enforces this through includes and keeps
  ImGui out of everything below Runtime.
- Moves: `EngineContext` to Core (it only holds Core services); `FramePacingTelemetry.h` to Runtime (aliases of
  Runtime types); `CharacterControllerParams`/`FoliageInstance` into Core's authoring components (Physics and
  Renderer keep using-declarations); terrain height/normal sampling to `df::TerrainHeightfield` in Core (physics
  needed it from the renderer); scene extraction to `Engine/Renderer/SceneExtraction` as
  `df::renderer::extractRenderScene`. Fixing Core also removed Physics' includes of Renderer and Runtime.
- `ScriptableEntity` called `platform::Input` from Core. Split into `df::ScriptableEntityBase` (Core: components,
  lifecycle, exposed properties) and `df::ScriptableEntity` (new `Engine/Scripting`: adds the input helpers);
  `ScriptRegistry` moved with it. Game scripts are unchanged.
  - Rejected: a load-time registration hook. Dist builds the engine as a static library, where an object file
    nobody references is dropped, so the scripts serializer would silently disappear in Dist.
- Deviations from the plan text:
  - The physics/renderer authoring components stay in Core; only their two data structs moved, because Core's
    reflection registers those components.
  - ImGui debug UI was not compiled out of Dist. ImGui also draws the shipped loading screen, so removing it from
    Dist is a behaviour change, not a refactor.
- Gate: first run failed only `test2_pbr_matrix` (max 151, 0.53% pixels); the re-run passed with 179/179 tests
  and 15/15 images exact. Debug-ASan 179/179; cook + headless smoke pass; all four configurations build clean.
- The flake shows up on the first gate run after a rebuild and never on a warm re-run (three times now). It is
  not async loading (validation renders a fixed frame count with fixed `dt`, and nothing in the renderer adapts
  to measured time). Next suspect for step 8: renderer state carried from test 1 into tests 2-3 within the run.

### Step 8: renderer (partly done)
- Measured first: 172 of `SceneRenderer`'s 226 fields are used by more than one pass file, and only about 45 belong
  to a single pass. The passes share state rather than own it, so moving "each pass's" fields into pass classes
  would mostly mean passing the same shared state around.
- Done: the shared state is grouped into 15 purpose-named structs in `SceneRendererState.h` (`FrameTargets`,
  `ConstantBuffers`, `PipelineStates`, `RendererShaders`, `DDGIState`, ...). Every use was renamed by a script and
  checked by the compiler (`m_cbView` -> `m_cb.view`). `SceneRenderer` has 29 fields (target: < 30).
- Done: `RenderGraph::compile()` used a FIFO topological sort that ran ready independent passes ahead of a
  dependency chain declared before them. Passes also depend on each other through buffers and bound state the
  graph does not track, so that was unsafe for driving the renderer. It now keeps declaration order (all edges
  point forward), and `execute()` no longer allocates per frame. A test covers the order.
- Not done: running the pipelines through `RenderGraph` and per-pass classes. Each pass binds its textures in
  several places (often through local arrays), so correct per-pass read/write declarations need every pass read
  closely, and wrong declarations would not show in the gate, since with all passes marked as side effects they
  change neither order nor pixels. Executing through the graph without declarations would only be ceremony.
  Suggested approach when picked up: record actual binds per pass for one frame of each validation scene, generate
  the declarations from that, then review them.
- Gate: first run passed (180/180 tests, 15/15 images exact); Debug-ASan 180/180; Dist builds.

### Step 9: long functions
- Measured with clang-tidy `readability-function-size` (120-line threshold) instead of the heuristic: 100 functions
  over 120 lines at the start of the step (15 of them doctest cases), 91 after.
- Split (longest first, statements moved unchanged): `extractRenderScene` (457 lines, now one helper per component
  group, world objects in `SceneExtractionWorld.cpp`), `initializeConstantBuffersAndStates` (437, now two buffer
  tables plus state helpers), `passOpaque` (434), `SceneRuntimeLayer::onImGuiRender` (425, one function per panel),
  `loadFbxMesh` (415), Player `main` (405, project loading in `PlayerProject.cpp`), `solveJointConstraints` (387, per-joint
  solvers in `PhysicsJointSolvers.cpp`), `passShadows` (378), `InspectorPanel::drawComponents` (377, scripts UI in
  `InspectorScripts.cpp`), `passDDGI` (358, primitive packing in `DDGIPrimitivePacking.cpp`).
- New files were needed because the repository audit test caps source files at 500 lines.
- Ratchet: `Scripts/check_function_size.py` runs clang-tidy on the sources a change touches (CI step "Check Naming
  and Function Size"). `Scripts/function_size_baseline.txt` lists the remaining offenders per file; a file may not
  gain one, and its count must be lowered when one is split, so the list only shrinks.
- Second pass (branch `refactor/17-function-size-2`): the remaining 76 non-test functions and 15 test cases, so
  `function_size_baseline.txt` is now empty and any new function over 120 lines fails CI. Covered: physics solver and
  step, the G-buffer and foliage passes, reflection registration, texture loaders, D3D11 device and texture creation,
  audio, networking, `Application::run`, every editor panel, dfcook, the GraphicsTest3D benchmark and the tests.
- Code the gate never runs was checked against the old build directly:
  - dfcook: the old and new cooker, run on GraphicsTest3D with the same flags (`--no-cache --lighting --textures
    --meshes --bake-quality fast`), wrote 107 byte-identical files. A temporary test dumped `simplifyMeshQEM` output
    for 60 seeded meshes and ratios; old and new are identical.
  - Network: the RFC 8439 Poly1305 vectors still pass after the `poly1305` split.
  - Tests: same 203 cases and the same 287,683 assertions before and after the test splits.
- Fixes found on the way, committed separately:
  - `fix(renderer)`: `batchDrawItems` merged draw items on 16-bit material and mesh ids taken from pointer bits, so
    two materials whose addresses shared those bits were drawn as one batch. That was the intermittent PBR matrix
    validation failure (a few spheres with a neighbour's metallic/roughness). Batches now also require the same
    resolved material and mesh.
  - `fix(physics)`: every `boxCast` printed "point 3" to stdout.
  - `fix(editor)`: the New C++ Script templates still used the removed `Core::` names and failed `/W4 /WX` game
    builds with an unused trigger parameter.
- `Scripts/audit_metrics.py` uses a brace-counting heuristic and still reports 21 "functions" over 120 lines; they
  are parse errors (`static_assert`, `std::move`, a 7-line function after a long lambda table). clang-tidy is the
  measure CI uses.
- Finding: `sponza/lit` differs from its baseline by at most 2 levels in about 0.03% of pixels on every run, at the
  step-8 merge commit as well, and two runs of the same build differ by at most 1. Step 8's exact match was luck; the
  gate's thresholds already allow it.

### Step 10: EngineContext and singletons (partly done)
- The `void*` fields were all in `EditorContext` (the ImGui state handed to game modules). `imGuiContext` is now an
  `ImGuiContext*`, and the allocator callbacks have named types; the `void*` left are ImGui's allocator API itself.
- Measured the singletons by caller: inside `Engine/`, the lower layers use `EngineContext::get()` only for the frame
  arena (physics, scene transforms), the VFS (asset path resolution, shader fallbacks) and the thread pool (terrain
  chunks), i.e. the app-level services `EngineContext` exists to share, including with game modules across the DLL
  boundary. `MemorySystem::get()` is required by the global `operator new` hooks; `ComponentRegistry`/`ScriptRegistry`
  take static self-registration; `Application::get()` is used only by Runtime, Editor and one template.
- Decision: keep these, and write the rule down instead (`Docs/conventions.md`, "Global State"): the listed
  process-wide services keep `get()`, new code takes dependencies as parameters. Replacing them with constructor
  injection would touch about 40 construction sites (PhysicsWorld alone has 38) and the module ABI for no behaviour
  change; it is left out of this refactor.
- Gate: first run failed only `validation/test2_pbr_matrix` (the known first-run flake; the change touches no
  renderer code), second run passed (180/180, 15/15).

### Step 11: ownership and casts
- `shared_ptr<Scene>` (42 occurrences in 13 files) is only in the editor and the runtime layer: the open scene is
  shared by the hierarchy, inspector, viewport and world-settings panels, the play session (edit scene and its
  runtime copy) and `SceneRuntimeLayer`. The convention bans `shared_ptr` for entities and gameplay assets; a scene is
  neither, and replacing it with raw pointers would let a panel keep a dangling scene after a scene switch, in code the
  gate does not exercise. Kept.
- `const_cast` (22 before, 21 after):
  - Removed: `attachSerializer` cast away the `const` of a descriptor it found through a mutable registry; the
    registry now has a non-const `findByName`.
  - Kept, API boundaries: 18 in `NullRHI.h`, where `const` getters must return the `void*` native handles the RHI
    interface declares (the null backend returns its own storage); `Math.h` calls DirectXTK's `Matrix::Decompose`,
    which is not marked `const` but does not modify the matrix.
  - Kept, noted: `Scene::findEntityByUUID` / `findEntityByName` are `const` but return a mutable `Entity`. Fixing that
    needs a read-only entity handle type; left for later.

### Step 12: tests by module
- `Tests/Source/` now has one folder per module (Core, Repository, RHI, Renderer, Physics, Audio, Network, UI,
  Runtime, Tools, Editor, Templates); files are named after what they test (`TestMilestone3PhysicsCore.cpp` became
  `Physics/PhysicsCoreTests.cpp`). Only `Main.cpp` stays at the top.
- Moves only: no test case, suite name or assertion changed (two header comments name the moved sibling file).
  The premake glob `Tests/Source/**.cpp` was already recursive, so `premake5.lua` needed no change.
- Gate: PASS, 180/180, 15/15 images.

### Step 13: test gaps
- 20 new test cases, 180 → 200; all pass in Release and Debug-ASan.
- `Core/ThreadPoolTests.cpp` (5): every index visited exactly once for counts around the worker count and chunk size,
  a single-worker pool, `parallelFor` from inside a task and from inside another `parallelFor`, enqueueing from four
  threads at once, and destruction running the tasks already queued. These pin the behaviour step 14 must keep.
- `Core/VirtualFileSystemTests.cpp` (8): path hashing, longest-prefix mounts, unmount, a PAK entry shadowing a loose
  file, empty entries, `createPakArchive` round-trip, damaged archives (missing, bad magic, unknown version,
  truncated table, header only) rejected at mount, and an entry pointing past the end failing to read. The v1
  archives are written byte by byte from the documented layout, so step 15 can prove v1 stays readable.
- `Tools/CookPakTests.cpp` (3): a PAK written by dfcook (a separate writer from the engine's) mounts and reads back
  in the engine VFS with matching manifest hashes; vertex-cache optimisation keeps every triangle and its winding;
  QEM simplification returns fewer triangles over existing vertices.
- `Renderer/RenderGraphAliasingTests.cpp` (4): textures alive at the same time never share memory, textures with
  different descriptions never alias, rebuilding the graph after `reset()` reuses the pooled textures, and
  `execute()` runs the compiled order and skips culled passes. Dependency cycles are not tested: edges always run
  from an earlier pass to a later one, so `compile()` cannot see a cycle.
- Audio: bus routing on the null device was already covered by five cases in `Audio/AudioTests.cpp` (routing,
  cyclic-route rejection, solo/mute, JSON persistence, stress); the audit's file count undercounted it.
- Gate: PASS, 200/200, 15/15 images.

### Step 14: work-stealing ThreadPool
- `Engine/Core/Jobs/ThreadPool.{h,cpp}`, same public API (`enqueue`, `parallelFor`, `getThreadCount`).
  - Each worker owns a deque. Tasks submitted from a worker go to the back of its deque, and it pops newest first.
  - Tasks from other threads go to a shared injection queue.
  - An idle worker takes from its own deque, then the injection queue, then steals the oldest task from the others.
  - Each deque has its own mutex.
- Deviation from the plan: the deques are mutex-protected, not lock-free Chase–Lev deques. The owner/thief split and
  LIFO/FIFO order are the same; the lock-free version is much harder to get right, and the measurements below did not
  show lock contention as the limit. The docs describe it as it is.
- `parallelFor` keeps its state on the heap, so helper tasks that start after all indices are claimed only touch that
  block. The caller waits only for chunks already being run, so a nested `parallelFor` now runs in parallel; the old
  pool ran it serially on worker threads.
- Benchmark (`Tests/Source/Core/ThreadPoolBenchmarkTests.cpp`, skipped by default; run with
  `Tests.exe -tc="ThreadPool benchmark" --no-skip`). Release, 8 workers, median of 7 repetitions, two runs each,
  same machine:

  | Scenario | Old pool | Work-stealing |
  |:--|--:|--:|
  | Fork tree, 65,535 tasks spawned by workers | 35.2–39.6 ms | 10.7–11.1 ms |
  | Nested `parallelFor`, 64 × 4,096 items | 14.2–14.5 ms | 11.9–12.1 ms |
  | `parallelFor`, 20 × 100k items | 98.8–107.9 ms | 95.7–96.6 ms |
  | 100k small tasks from one external thread | 191–232 ms | 222–241 ms |

  Only one engine pass uses the pool today (terrain chunk culling), so this does not change frame times. The external
  submission case runs through one shared queue in both designs and stays in the same noisy range.
- Checks: the step-13 pool tests ran 300 times in Release and 30 times under ASan (with a timeout to catch deadlocks),
  with no failures; full suite 200/200 in Release and Debug-ASan.
- Gate: first run failed only `Test 2` (PBR matrix, the known first-run flake); the next two runs passed (200/200,
  6/6, 15/15).

### Step 15: zstd-compressed PAKs (DFPK v2)
- zstd v1.5.7 is a pinned submodule (`ThirdParty/zstd`), built as a static C library by `ThirdParty/Build/zstd.lua`
  (assembly off for MSVC) and linked into the engine, dfcook and the tests. License in `Docs/Licenses/`.
- `Engine/Core/VFS/PakFormat.h` holds the on-disk layout and the codec, shared by the engine's reader and writer and
  by both dfcook writers. Before this, the engine and dfcook each had their own copy of the structs.
- Version 2 records add the codec and the original size. Writers compress each payload at zstd level 9 and keep it
  only when that saves at least 1/16; BC-compressed textures and tiny files stay raw. Readers accept v1 and v2,
  reject unknown codecs, paths over 4 KiB and entries over 4 GiB at mount, and return an error when a payload does
  not decode to its recorded size.
- Tests (200 → 202): v2 round-trip with a compressible, an incompressible and a tiny entry (checking which codec each
  got), a corrupted compressed payload failing to read, an unknown codec rejected at mount. The step-13 tests that
  build v1 archives byte by byte still pass, so v1 stays readable; the dfcook round-trip now also checks the PAK
  is smaller than its payload.
- Sizes, same contents (the v1 size is computed from the v2 table and matches the old v1 `Engine.pak` byte for byte):

  | Archive | v1 | v2 | Ratio |
  |:--|--:|--:|--:|
  | Engine.pak (76 entries, 70 compressed) | 3,148,778 B | 659,944 B | 0.21 |
  | Playground3D Game.pak (16 entries, 9 compressed) | 19,031 B | 4,913 B | 0.26 |
  | GraphicsTest3D (Sponza) Game.pak (203 entries, 88 compressed) | 198,414,752 B | 144,575,339 B | 0.73 |

- Runtime check: packaged Playground3D and GraphicsTest3D builds, copied without their loose `Scenes` folders, mount
  the v2 PAKs, load their start scenes (Sponza included) and run with no errors. The CI smoke test
  (`Player --project ... --headless`) passes too, but it does not read PAKs: a dev-tree Player only mounts PAKs found
  next to the exe or in the working directory. That predates this step.
- Gate: tests 202/202 (Release and Debug-ASan), validation 6/6, Dist builds, 14 of 15 baseline images exact.
  `sponza/view2` differs by max 23 in 0.089% of pixels on every run. Cause: measuring PAK sizes ran dfcook with
  `--force`, which re-baked the shared engine content in `Build/Engine/Cooked` (BRDF LUT, colour LUT, default IBL).
  The old files came from an older dfcook; the new ones are deterministic (two forced bakes give identical bytes)
  and are what a fresh clone bakes. Step 14's merge commit, rebuilt and run on the new data, fails `view2` the same
  way, so the step-15 code is not the cause. The old files are gone; with the user's go-ahead `view2` was re-captured
  (`test(baselines)` commit). The differing pixels are isolated texels of the raw SSAO view.

### Step 16: docs
- README: test count (202 cases, 287,672 assertions), the thread pool described as work-stealing with what that means,
  the VFS and dfcook lines mention zstd-compressed `DFPK` with the measured Sponza package size, and the roadmap item
  says what is left of the renderer work (routing passes through the `RenderGraph`).
- `Docs/conventions.md`: the 120-line function rule and its ratchet.
- `Docs/roadmap.md`: one line pointing at this record.
