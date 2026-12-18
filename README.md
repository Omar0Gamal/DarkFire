# DarkFire

![Crytek Sponza rendered in DarkFire](Docs/images/darkfire_sponza.jpg)

_Crytek Sponza rendered in DarkFire (1920×1080): PBR materials with cloth sheen on the curtains, cascaded sun shadows, DDGI and GTAO indirect lighting, TAA and AgX tonemapping with local exposure._

**A C++20 / Direct3D 11 game engine and editor, built from scratch.**
EnTT ECS · clustered Forward+ / Deferred PBR · IBL · cascaded shadow maps · DDGI · GTAO · TAA · AgX · ImGui editor · `dfcook` asset cooker

---

## Build in 3 commands

Requirements: Windows 10/11 x64, Visual Studio 2022 or 2026 with *Desktop development with C++*, the Windows 10/11 SDK (installed with that workload), Git with [Git LFS](https://git-lfs.com/).

```cmd
git lfs install
git clone --recursive https://github.com/Omar0Gamal/DarkFire.git && cd DarkFire
Scripts\Setup.bat && Scripts\Build.bat Release
```

`Setup.bat` updates the submodules, compiles the DirectXTK/DirectXTex helper shaders and generates the solution with the bundled Premake.

Then:

```cmd
Scripts\RunDemo.bat                       :: Sponza fly-through (P = pause, right mouse = free camera)
Scripts\Test.bat Release                  :: unit + integration tests (run from the repo root)
bin\Release-windows-x86_64\Editor\Editor.exe --project Templates\GraphicsTest3D\Project.dfproj
```

## Rendering correctness

The renderer ships with a graphics validation suite that renders synthetic scenes, reads the frames back and checks measured values against expected ranges. Run it with:

```cmd
bin\Release-windows-x86_64\Player\Player.exe --validate-gfx all --validate-out artifacts\gfx_validation
```

Latest run (2026-12-18, Release, NVIDIA GeForce RTX 3050 Ti Laptop GPU, 1280×720): **6 / 6 pass**.

| Test | Checks | Measured |
| :--- | :--- | :--- |
| White furnace | all 22 dielectric/conductor spheres stay within [0.98, 1.02] of the environment | min 0.9995, max 1.0000 |
| Metal / roughness matrix | highlight width grows monotonically with roughness; no diffuse at metallic = 1 | RMS width 0.94 → 15.46 px; metal diffuse 0.00000 |
| Macbeth exposure | 18 % grey lands at 0.18 HDR; grey swatches monotonic and unclipped after tonemapping | 0.1795; 0.743 → 0.098 |
| DDGI Cornell box | indirect light reaches the ceiling; red wall bleeds onto the white box; probe borders wrap exactly | ceiling L = 0.34; R/G = 3.54; border error 0 |
| DDGI leak test | sealed room under a 50× sun stays dark | max interior luminance < 0.000001 (limit 0.001) |
| SSAO | no grazing-angle acne, strong crease occlusion, no halos, no effect on direct light | 0.996 / 0.34 / 1.000 / 0.042 % |

| | | |
| :---: | :---: | :---: |
| ![White furnace error heatmap](Docs/images/validation/1_white_furnace_error.jpg) | ![Metal/roughness matrix](Docs/images/validation/2_metal_roughness_matrix.jpg) | ![Macbeth exposure rig](Docs/images/validation/3_macbeth_exposure.jpg) |
| White furnace error heatmap (uniform blue = no error) | Metal / roughness matrix | Macbeth exposure rig |
| ![DDGI Cornell box](Docs/images/validation/4_ddgi_cornell.jpg) | ![DDGI leak test](Docs/images/validation/5_ddgi_leak_test.jpg) | ![Raw SSAO](Docs/images/validation/6_ssao.jpg) |
| DDGI Cornell box | Leak test: probes inside the sealed, unlit room | Raw SSAO: crease occlusion, no halo |

## Tests

`Scripts\Test.bat Release` runs the [doctest](https://github.com/doctest/doctest) suite in `Tests/`: **203 test cases, 287,683 assertions, all passing** (4 skipped, one of them the thread-pool benchmark; 2026-12-18). Most tests run headless through the `NullRHI` backend ([`Engine/RHI/Null/NullRHI.h`](Engine/RHI/Null/NullRHI.h)); a few boot a real D3D11 device.

## Features

**Core**
- ECS on [EnTT](https://github.com/skypjack/entt): [`Engine/Core/Scene/Scene.h`](Engine/Core/Scene/Scene.h)
- Runtime reflection driving JSON scene serialization and the editor inspector: [`Engine/Core/Reflection/Reflection.h`](Engine/Core/Reflection/Reflection.h), [`Engine/Core/Serialization/SceneSerializer.cpp`](Engine/Core/Serialization/SceneSerializer.cpp)
- Per-frame scratch allocator: [`Engine/Core/Memory/FrameArena.h`](Engine/Core/Memory/FrameArena.h)
- Work-stealing thread pool: per-worker deques, a shared queue for outside submitters, nestable `parallelFor`: [`Engine/Core/Jobs/ThreadPool.h`](Engine/Core/Jobs/ThreadPool.h)
- Virtual file system mounting loose folders and `DFPK` archives (per-entry zstd compression; the Sponza package shrinks from 198 MB to 145 MB) with hashed path lookup: [`Engine/Core/VFS/VirtualFileSystem.cpp`](Engine/Core/VFS/VirtualFileSystem.cpp)
- Game code as hot-loadable DLL modules: [`Engine/Runtime/GameModuleLoader.cpp`](Engine/Runtime/GameModuleLoader.cpp)

**Rendering**
- RHI with a Direct3D 11 backend and a headless `NullRHI`: [`Engine/RHI/`](Engine/RHI/)
- Clustered light culling (16×16×24 froxel grid) feeding both Forward+ and Deferred paths: [`Engine/Shaders/ClusterLightAssignCS.hlsl`](Engine/Shaders/ClusterLightAssignCS.hlsl), [`Engine/Renderer/Passes/ForwardOpaquePass.cpp`](Engine/Renderer/Passes/ForwardOpaquePass.cpp), [`Engine/Renderer/Passes/DeferredPass.cpp`](Engine/Renderer/Passes/DeferredPass.cpp)
- PBR: Cook-Torrance GGX / Smith with multi-scatter energy compensation, Charlie sheen for cloth: [`Engine/Shaders/BRDF.hlsli`](Engine/Shaders/BRDF.hlsli), [`Engine/Shaders/Lighting.hlsli`](Engine/Shaders/Lighting.hlsli)
- Image-based lighting with prefiltered environment maps and a split-sum BRDF LUT; HDRI skies are GGX-prefiltered and cosine-convolved on the GPU before they light anything: [`Engine/Renderer/Passes/IBLProbePass.cpp`](Engine/Renderer/Passes/IBLProbePass.cpp), [`Engine/Shaders/ConvolveIBLCS.hlsl`](Engine/Shaders/ConvolveIBLCS.hlsl)
- Cascaded directional shadow maps and a spot-light shadow atlas: [`Engine/Renderer/Passes/ShadowPass.cpp`](Engine/Renderer/Passes/ShadowPass.cpp), [`Engine/Renderer/ShadowAtlasAllocator.cpp`](Engine/Renderer/ShadowAtlasAllocator.cpp)
- DDGI (dynamic diffuse GI) with probe relocation, tracing rays against a triangle BVH built from the scene meshes: [`Engine/Renderer/Passes/DDGIPass.cpp`](Engine/Renderer/Passes/DDGIPass.cpp), [`Engine/Renderer/Passes/DDGIBVHBuilder.cpp`](Engine/Renderer/Passes/DDGIBVHBuilder.cpp). Validated on the Cornell-box and leak tests, and against a path-traced irradiance reference rendered by the engine (`Player --gi-reference`, [`Engine/Shaders/IrradianceReferenceCS.hlsl`](Engine/Shaders/IrradianceReferenceCS.hlsl)): on Sponza, DDGI's total indirect light is within 1% of the reference.
- GTAO ambient occlusion, accumulated over frames with reprojection, then a depth-aware blur: [`Engine/Shaders/SSAOPS.hlsl`](Engine/Shaders/SSAOPS.hlsl), [`Engine/Shaders/SSAOTemporalPS.hlsl`](Engine/Shaders/SSAOTemporalPS.hlsl)
- TAA with history clamping and motion rejection: [`Engine/Shaders/TAAPS.hlsl`](Engine/Shaders/TAAPS.hlsl)
- Post: bloom, screen-space reflections, local exposure, ACES and AgX tonemapping: [`Engine/Renderer/Passes/PostProcessPass.cpp`](Engine/Renderer/Passes/PostProcessPass.cpp), [`Engine/Shaders/TonemapPS.hlsl`](Engine/Shaders/TonemapPS.hlsl)
- Procedural sky / atmosphere and volumetric fog: [`Engine/Shaders/SkyPS.hlsl`](Engine/Shaders/SkyPS.hlsl), [`Engine/Shaders/VolumetricFogCS.hlsl`](Engine/Shaders/VolumetricFogCS.hlsl)
- Graphics validation suite (above): [`Engine/Renderer/Validation/GraphicsValidationSuite.cpp`](Engine/Renderer/Validation/GraphicsValidationSuite.cpp)

**Physics and audio**
- Fixed-step rigid-body physics with BVH broadphase, OBB/sphere/capsule narrowphase, raycasts and sweeps: [`Engine/Physics/PhysicsWorld.h`](Engine/Physics/PhysicsWorld.h)
- 3D audio on [miniaudio](https://miniaud.io/): [`Engine/Audio/AudioSystem.cpp`](Engine/Audio/AudioSystem.cpp)

**Editor** (`Editor.exe`, [`Editor/`](Editor/))
- Dear ImGui docking workspace with scene and game viewports, ImGuizmo transform gizmos
- Hierarchy, reflection-driven inspector, content browser, console, profiler, world and project settings panels: [`Editor/Panels/`](Editor/Panels/)
- Play-in-editor with scene state restore: [`Editor/PlaySession.cpp`](Editor/PlaySession.cpp)

**Tooling**
- `dfcook` asset cooker: shaders to `.cso`, textures to BCn `.dds` via DirectXTex, binary meshes, BRDF LUT / IBL baking, zstd-compressed `DFPK` packing: [`Tools/dfcook/`](Tools/dfcook/)
- `Scripts\Package.bat <project>` builds a standalone, cooked game package

## Networking

v2 has the game-side networking layer in [`Engine/Network/`](Engine/Network/): client-side prediction, remote-entity interpolation, snapshot delta compression and clock sync. It does **not** yet have a socket transport.

The earlier version of the engine on [`archive/v1`](../../tree/archive/v1) has the working client/server multiplayer: a TCP + UDP dual transport on Asio ([`Libs/DarkFireNetworking`](../../tree/archive/v1/Libs/DarkFireNetworking)) with a dedicated server ([`Server/`](../../tree/archive/v1/Server)) replicating ships between clients.

## Roadmap

- **Route `SceneRenderer` passes through the `RenderGraph`** (pass state is already grouped per pass; scheduling and resources still live in `SceneRenderer`).
- **Per-pass tests** that extend the validation suite to individual passes.
- **Hold Sponza under 16.6 ms at 1080p on the reference laptop GPU.** Per-pass GPU timing is built in (`Player --profile-out`); the frame measures about 16.6–18 ms on an RTX 3050 Ti Laptop depending on the laptop's power state (forward shading ~9.2 ms, DDGI ~3.1 ms, SSAO ~1.8 ms). Progress notes: [`Docs/graphics/PROGRESS.md`](Docs/graphics/PROGRESS.md).
- **Port the v1 TCP + UDP transport** onto the v2 networking layer.

Longer-term milestone notes: [`Docs/roadmap.md`](Docs/roadmap.md).

## Project layout

```
Engine/      engine library (DarkFire.dll): Core, RHI, Renderer, Shaders, Physics, Audio, Network, Runtime
Editor/      ImGui editor (Editor.exe)
Player/      standalone runtime (Player.exe), also runs the validation suite
Tools/       dfcook asset cooker, dfnew project generator
Templates/   sample projects; GraphicsTest3D holds the Sponza scene
Tests/       doctest suite (Tests.exe)
Scripts/     Setup / Build / Test / RunDemo / Package
ThirdParty/  pinned submodules and Premake
```

The Amazon Lumberyard Bistro scene in `Templates/GraphicsTest3D/Scenes/BistroExterior.scene` is optional: the asset is a separate ~1.7 GB download (CC-BY 4.0) placed at `Templates/GraphicsTest3D/Assets/Models/Bistro/`. Nothing else needs it.

## License and author

MIT, see [LICENSE](LICENSE). Third-party licenses are in [`Docs/Licenses/`](Docs/Licenses/). The Sponza model is by Frank Meinl at Crytek.

Built by **Omar Gamal** ([@Omar0Gamal](https://github.com/Omar0Gamal)).
