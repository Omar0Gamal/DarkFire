# DarkFire Engine: Bug Hunt Report

**Method.** The engine was mapped into 14 subsystems and each one was swept in parallel by its own agent: RHI, renderer core, render passes, shaders, assets, physics, ECS/scene, audio, input/platform, runtime/scripting, memory, threading, network, editor/UI. Each candidate finding was then handed to an independent skeptic agent whose job was to disprove it against the source. Only findings that survived are listed here. Findings with the same root cause reported by more than one area were merged into one entry. Spot-checked file:line references for the Critical and High entries were confirmed against the current tree (`main` @ c482829).

Severity guide:
- **Critical**: memory corruption or use-after-free reachable from ordinary use.
- **High**: crashes, data loss, security holes, or major visible or simulation errors on common paths.
- **Medium**: real defects with narrower triggers, frame-rate dependence, or significant hot-path cost.
- **Low**: edge cases, latent UB, cosmetic issues, minor perf.

## Fix status (Critical and High)

All 31 Critical and High entries are fixed in the working tree. Medium and Low entries are unchanged.

| # | Status | Fix | Regression test |
|---|---|---|---|
| 1 | Fixed | `Scene` defers destroys during script/physics dispatch (`ScriptDispatchScope`, `forEachScript`) | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 2 | Fixed | Command history cleared on every active-scene swap (`EditorLayer::onActiveSceneReplaced`) | not practical (needs editor + D3D11 device) |
| 3 | Fixed | Selection cleared on every active-scene swap | not practical (editor) |
| 4 | Fixed | `loadScene` deferred while a frame callback or dispatch is active; applied at the next frame start | not practical (needs a runtime layer + scene files); covered by the #1 deferral tests |
| 5 | Fixed | `Scene::releaseScriptInstances` runs before the game module unloads (edit and play scenes) | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 6 | Fixed | Simulate only from Edit; Play while paused resumes without a scene swap | not practical (editor) |
| 7 | Fixed | Reflection serializer signatures typed `ordered_json`; overrides parsed as `ordered_json` | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 8 | Fixed | `controlPoints` no longer reflected as a Vec3 field; size `static_assert`s on field types | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 9 | Fixed | `FrameArena::do_allocate` falls back to the heap; physics step rewinds with `ScopedMark` | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 10 | Fixed | Packaging worker is a joined `std::thread` with atomics, a mutex-guarded status and a job copy | not practical (UI thread) |
| 11 | Fixed | `packORM` loads each map independently, converts, resizes to a common size and packs by row pitch | not practical (needs texture fixtures) |
| 12 | Fixed | `serializeToFile` checks the stream and every filesystem step, keeps the old file on failure | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 13 | Fixed | Shape validation before the scene is cleared; malformed components are skipped | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 14 | Fixed | Non-throwing `std::filesystem` in the content browser and project manager; rename validated | not practical (ImGui panels) |
| 15 | Fixed | Prefab instancing remaps UUIDs and records template→instance UUIDs; duplicate UUIDs regenerated | `Tests/Source/Core/BugRegressionCoreTests.cpp` |
| 16 | Fixed | Hot reload releases instances before unload and rebinds with onCreate/fields/onStart in Play | not practical (DLL rebuild) |
| 17 | Fixed | Runtime applies `serializedFieldsJson` between onCreate and onStart | not practical (needs a game module) |
| 18 | Fixed | `Window::translateKeyMessage` maps generic modifiers to left/right KeyCodes | `Tests/Source/Runtime/BugRegressionRuntimeTests.cpp` |
| 19 | Fixed | Oversized colliders AABB-tested against all others; non-finite colliders excluded | `Tests/Source/Runtime/BugRegressionRuntimeTests.cpp` |
| 20 | Fixed | Mesh contacts use the primitive's support point (or the AABB overlap centre for mesh-mesh) | not practical (needs a cooked mesh collider); behaviour covered by the existing collision-mesh tests |
| 21 | Fixed | Controller sweeps the whole capsule (sphere chain along its height) | `Tests/Source/Runtime/BugRegressionRuntimeTests.cpp` |
| 22 | Fixed | miniaudio listeners set to left-handed after `ma_engine_init` | `Tests/Source/Runtime/BugRegressionRuntimeTests.cpp` |
| 23 | Fixed | Paraboloid shadow constants moved to their own slot (`DF_SLOT_CB_PARABOLOID_SHADOW`) | not practical (GPU); checked by the graphics gate |
| 24 | Fixed | `ShadowParaboloidVS` reads the instance buffer for instanced batches | not practical (GPU); checked by the graphics gate |
| 25 | Fixed | Deferred decals use a blend state that keeps the G-buffer alpha | not practical (GPU); checked by the graphics gate |
| 26 | Fixed | Cluster AABBs rebuilt when any projection term changes | not practical (GPU renderer) |
| 27 | Fixed | Per-view render target/history slots (`RenderView::viewSlot`) | not practical (GPU renderer) |
| 28 | Fixed | Topology hash separated from transforms; transform-only refits throttled, keep probe history | `Tests/Source/Runtime/BugRegressionRuntimeTests.cpp` |
| 29 | Fixed | `TRACY_ON_DEMAND` defined in every configuration (premake) | n/a (build configuration) |
| 30 | Fixed | Ephemeral X25519 exchange + HKDF-SHA256 over the transcript (Windows CNG) | `Tests/Source/Network/HandshakeSecurityTests.cpp`, `Tests/Source/Network/TransportTests.cpp` |
| 31 | Fixed | Entity count bounded by the remaining payload before `reserve()` | `Tests/Source/Network/HandshakeSecurityTests.cpp` |

## Summary

| # | Severity | Title | Location | Area |
|---|---|---|---|---|
| 1 | Critical | Destroying an entity from a script or physics callback frees the running script | `Engine/Core/Scene/Scene.cpp:68` | ECS / Runtime / Physics |
| 2 | Critical | Undo history keeps raw `Scene*` across scene swaps | `Editor/EditorLayerSceneOps.cpp:376` | Editor |
| 3 | Critical | SelectionContext keeps entities of a freed Scene after Stop/New/Open | `Editor/SelectionContext.h:150` | Editor |
| 4 | High | `loadScene()` from onStart or physics callbacks frees the Scene mid-iteration | `Engine/Runtime/SceneRuntimeLayer.cpp:80` | Runtime / Physics |
| 5 | High | Script instances outlive the game DLL unload | `Editor/EditorLayerSceneOps.cpp:95` | Editor / Scripting |
| 6 | High | Simulate during Play destroys the authored scene | `Editor/PlaySession.cpp:120` | Editor |
| 7 | High | `applyOverrides` passes `nlohmann::json` where `ordered_json` is expected (heap corruption) | `Engine/Core/Scene/NestedPrefabSystem.cpp:240` | ECS |
| 8 | High | `SplineComponent::controlPoints` reflected as Vec3: inspector overwrites vector internals | `Engine/Core/Reflection/ReflectionComponents.cpp:366` | ECS |
| 9 | High | FrameArena returns nullptr to pmr containers when exhausted | `Engine/Core/Memory/FrameArena.cpp:103` | Memory / ECS |
| 10 | High | PackagingModal detached worker races the UI and captures `this` | `Editor/Panels/PackagingModal.cpp:63` | Editor / Threading |
| 11 | High | `PBRTextureImporter::packORM` dereferences null images and over-reads | `Engine/Renderer/PBRTextureImporter.cpp:190` | Assets |
| 12 | High | Scene save reports success after failing and deletes the new data | `Engine/Core/Serialization/SceneSerializer.cpp:103` | Assets |
| 13 | High | Unchecked JSON access in scene/entity/script deserialization | `Engine/Core/Serialization/SceneSerializer.cpp:158` | Assets / ECS |
| 14 | High | Throwing `std::filesystem` calls in editor panels terminate the editor | `Editor/Panels/ContentBrowserPanel.cpp:422` | Editor |
| 15 | High | Prefab instancing never remaps UUIDs | `Engine/Core/Scene/NestedPrefabSystem.cpp:160` | ECS / Assets |
| 16 | High | F7 hot reload during Play: onUpdate without onStart; edit-scene instances dangle | `Editor/EditorLayerBuildOps.cpp:31` | Editor / Scripting |
| 17 | High | Standalone Player never applies authored script properties | `Engine/Runtime/SceneRuntimeLayer.cpp:182` | Runtime |
| 18 | High | Left/right modifier KeyCodes are never set (Ctrl/Shift/Alt dead) | `Engine/Platform/Window.cpp:208` | Input |
| 19 | High | Broadphase clamps colliders to 8 cells: bodies fall through large ground | `Engine/Physics/PhysicsWorldBroadphase.cpp:59` | Physics |
| 20 | High | Mesh-collider contact point is the mesh origin | `Engine/Physics/PhysicsWorldInternal.h:142` | Physics |
| 21 | High | Character controller sweeps a sphere and ignores `height` | `Engine/Physics/CharacterController.cpp:132` | Physics |
| 22 | High | Stereo panning mirrored (LH engine vs RH miniaudio listener) | `Engine/Audio/AudioSpatializer.cpp:43` | Audio |
| 23 | High | Point-light shadow pass rebinds VS b0 (CBPerFrame): water/grass freeze | `Engine/Renderer/Passes/ShadowPass.cpp:431` | Render passes / Shaders |
| 24 | High | Instanced shadow batches use ShadowParaboloidVS without instance buffer | `Engine/Renderer/Passes/ShadowPass.cpp:436` | Render passes |
| 25 | High | Deferred decals overwrite G-buffer metallic with decal alpha | `Engine/Renderer/Passes/DecalPass.cpp:57` | Shaders |
| 26 | High | Cluster AABBs not rebuilt on FOV/aspect/projection change | `Engine/Renderer/SceneRenderer.cpp:304` | Renderer core / Shaders |
| 27 | High | Two editor viewports share one SceneRenderer: full target reallocation and mixed history | `Engine/Renderer/SceneRenderer.cpp:21` | Renderer core / Editor |
| 28 | High | DDGI BVH hash includes world matrices: per-frame rebuild for any moving mesh | `Engine/Renderer/Passes/DDGIPass.cpp:122` | Render passes |
| 29 | High | Tracy enabled without `TRACY_ON_DEMAND`: unbounded memory growth | `premake5.lua:152` | Threading / Profiling |
| 30 | High | Network session key derived only from public handshake data | `Engine/Network/NetworkSessionGuard.cpp:93` | Network |
| 31 | High | Untrusted snapshot entity count passed to `reserve()` | `Engine/Network/SnapshotDeltaCompressor.cpp:187` | Network |
| 32 | Medium | Device removal detected but never handled | `Engine/RHI/D3D11/D3D11SwapChain.cpp:188` | RHI |
| 33 | Medium | Main loop busy-spins while minimized/occluded | `Engine/Runtime/Application.cpp:284` | Runtime / RHI / Platform |
| 34 | Medium | Fixed-step loop has no substep cap (15 steps after every hitch) | `Engine/Runtime/Application.cpp:302` | Runtime |
| 35 | Medium | Shader time and auto-exposure use a hard-coded 1/60 s dt | `Engine/Renderer/SceneRenderer.cpp:85` | Renderer / Shaders |
| 36 | Medium | Extraction never resets RenderEnvironment/camera | `Engine/Renderer/SceneExtraction.cpp:369` | Renderer core |
| 37 | Medium | Interpolated children combined with non-interpolated parent | `Engine/Renderer/SceneExtraction.cpp:127` | Renderer core |
| 38 | Medium | Local-space particles drawn at world origin | `Engine/Renderer/SceneExtractionWorld.cpp:25` | Renderer core |
| 39 | Medium | Scene extraction heap-copies strings and terrain heights every frame | `Engine/Renderer/SceneExtractionWorld.cpp:29` | Renderer core |
| 40 | Medium | Point-light shadows need a directional/spot caster to render | `Engine/Renderer/Passes/ShadowPass.cpp:242` | Render passes |
| 41 | Medium | Transparent pass has SSAO/cluster/IBL/DDGI inputs unbound | `Engine/Renderer/Passes/SkyAndTransparentPass.cpp:141` | Render passes |
| 42 | Medium | Translucent/Additive meshes drawn opaque and then blended | `Engine/Renderer/Passes/ForwardOpaquePass.cpp:54` | Render passes |
| 43 | Medium | Procedural sky IBL updates never reach shading | `Engine/Renderer/Passes/IBLProbePass.cpp:224` | Render passes |
| 44 | Medium | Foliage instance buffers never invalidated or freed | `Engine/Renderer/Passes/NatureTerrainPass.cpp:270` | Render passes |
| 45 | Medium | Terrain mesh cache key ignores most inputs and leaks | `Engine/Renderer/Passes/NatureTerrainPass.cpp:15` | Render passes |
| 46 | Medium | Terrain/grass/water read a stale per-material CB (b3) | `Engine/Shaders/GrassPS.hlsl:46` | Shaders |
| 47 | Medium | Velocity buffer has no object motion | `Engine/Shaders/StandardVS.hlsl:60` | Shaders |
| 48 | Medium | Physics ignores the entity hierarchy | `Engine/Physics/Narrowphase/BoxCollision.cpp:212` | Physics |
| 49 | Medium | Mesh tests use average scale and wrong normal transform | `Engine/Physics/Narrowphase/MeshNarrowphaseBVH.cpp:26` | Physics |
| 50 | Medium | Degenerate triangles give NaN and full-radius phantom contact | `Engine/Physics/Narrowphase/TriangleCollision.cpp:65` | Physics |
| 51 | Medium | `closestPtSegmentSegment` wrong for parallel segments | `Engine/Physics/Narrowphase/PrimitiveCollision.cpp:182` | Physics |
| 52 | Medium | Character controller treats triggers as solid | `Engine/Physics/CharacterController.cpp:191` | Physics |
| 53 | Medium | Kinematic bodies have zero velocity in the solver | `Engine/Physics/PhysicsWorldSolver.cpp:396` | Physics |
| 54 | Medium | CCD sweep freezes touching bodies and ignores layer matrix | `Engine/Physics/PhysicsWorld.cpp:198` | Physics |
| 55 | Medium | Shape sweeps step-test every collider with no culling | `Engine/Physics/PhysicsWorldSweeps.cpp:60` | Physics |
| 56 | Medium | Heap allocations in every mesh/convex narrowphase call | `Engine/Physics/Narrowphase/MeshNarrowphaseBVH.cpp:29` | Physics |
| 57 | Medium | Convex SAT lacks edge-edge axes; O(F²) normal dedup | `Engine/Physics/Narrowphase/ConvexSATCollision.cpp:177` | Physics |
| 58 | Medium | Jointed bodies can never sleep | `Engine/Physics/PhysicsWorldJoints.cpp:72` | Physics |
| 59 | Medium | Physics contact/trigger/joint state not reset on scene change | `Engine/Runtime/SceneRuntimeLayer.cpp:71` | Runtime |
| 60 | Medium | `Scene::reparent(keepWorld)` runs a full transform pass per entity | `Engine/Core/Scene/Scene.cpp:128` | Memory / ECS |
| 61 | Medium | Global operator new/delete takes one process-wide mutex | `Engine/Core/Memory/GlobalNewDelete.cpp:35` | Memory |
| 62 | Medium | NaN floats saved as JSON null make the scene unloadable | `Engine/Core/Reflection/ReflectionJsonHelpers.h:22` | ECS |
| 63 | Medium | Reparent under a zero-scale parent writes NaN transforms | `Engine/Core/Scene/Scene.cpp:134` | ECS |
| 64 | Medium | PostProcessingComponent serialization drops fields | `Engine/Core/Reflection/ReflectionSerializationWorld.cpp:193` | ECS |
| 65 | Medium | PrefabComponent not registered: prefab link lost on save/Play | `Engine/Core/Scene/NestedPrefabSystem.h:64` | ECS |
| 66 | Medium | `readMetaFile` leaves a random GUID and uninitialized AssetType | `Engine/Core/Assets/AssetManager.cpp:182` | Assets |
| 67 | Medium | Pak reader trusts entry offset/size (4 GiB allocations) | `Engine/Core/VFS/VirtualFileSystem.cpp:285` | Assets |
| 68 | Medium | Binary mesh loader resizes from untrusted counts | `Engine/Renderer/BinaryMeshSerializer.cpp:224` | Assets |
| 69 | Medium | `.dfmesh` cache never invalidated; caches fallback cubes | `Engine/Renderer/MeshPrimitives.cpp:395` | Assets |
| 70 | Medium | OBJ loader indexes attrib arrays with unvalidated indices | `Engine/Renderer/ObjMeshLoader.cpp:59` | Assets |
| 71 | Medium | Missing textures re-resolved every frame (no negative cache) | `Engine/Renderer/SceneRendererTextureLoader.cpp:237` | Assets |
| 72 | Medium | Mipped non-RGBA8 DDS fails to upload | `Engine/Renderer/SceneRendererTextureLoader.cpp:301` | Assets |
| 73 | Medium | Camera-fallback listener updated twice per frame (fake 300 m/s) | `Engine/Audio/AudioSpatializer.cpp:59` | Audio |
| 74 | Medium | Authored source volume/pitch overwritten by unserialized targets | `Engine/Audio/AudioSpatializer.cpp:160` | Audio |
| 75 | Medium | Audio voices keyed by entt handle survive scene swaps | `Engine/Audio/AudioSystem.cpp:140` | Audio / Runtime |
| 76 | Medium | `~AudioSystemImpl` never shuts down miniaudio | `Engine/Audio/AudioSystemInternal.h:108` | Audio |
| 77 | Medium | Unclamped `dopplerFactor` zeroes the Doppler denominator | `Engine/Audio/AudioSpatializer.cpp:136` | Audio |
| 78 | Medium | Re-parenting a bus never re-attaches the node graph | `Engine/Audio/AudioBusManager.cpp:97` | Audio |
| 79 | Medium | Focus loss leaves keys/buttons stuck down | `Engine/Platform/Window.cpp:202` | Input |
| 80 | Medium | Crash handler is not crash-safe | `Engine/Platform/CrashHandler.cpp:86` | Platform / Threading |
| 81 | Medium | Press+release within one poll is lost | `Engine/Platform/Input.cpp:362` | Input |
| 82 | Medium | WM_SYSKEY* swallowed: Alt+F4 broken | `Engine/Platform/Window.cpp:206` | Input |
| 83 | Medium | XInputGetState polled on empty slots every frame | `Engine/Platform/Input.cpp:42` | Input |
| 84 | Medium | Console copies 1000 log messages per frame under the Log mutex | `Editor/Panels/ConsolePanel.cpp:139` | Editor / Threading |
| 85 | Medium | Hidden viewports still render; game view rebuilds RenderScene each frame | `Editor/EditorLayer.cpp:166` | Editor |
| 86 | Medium | Content Browser hits the disk every frame | `Editor/Panels/ContentBrowserPanel.cpp:169` | Editor |
| 87 | Medium | Inspector reset buttons record undo with stale initial transform | `Editor/Inspector/FieldDrawers.cpp:57` | Editor |
| 88 | Medium | Gizmo drag state survives selection loss | `Editor/Viewport/SceneViewportPanel.cpp:197` | Editor |
| 89 | Medium | GroupEntitiesCommand undo misaligns arrays and destroys children | `Editor/Commands/EntityCommands.cpp:352` | Editor |
| 90 | Medium | Dropping a parent on its descendant asserts and corrupts the transform | `Editor/Panels/HierarchyContextMenu.cpp:329` | Editor |
| 91 | Medium | Gizmo and selection box treat local transform as world | `Editor/Viewport/SceneViewportPanel.cpp:208` | Editor |
| 92 | Medium | UIBatcher uses UpdateSubresource on DYNAMIC buffers; no scissor | `Engine/UI/UIBatcher.cpp:282` | UI |
| 93 | Medium | Null RHI over-reads initial data for BC/R8 textures | `Engine/RHI/Null/NullRHI.cpp:70` | RHI |
| 94 | Medium | Handshake cookies reuse one Poly1305 key; fixed default secret | `Engine/Network/NetworkSessionGuard.cpp:72` | Network |
| 95 | Medium | Re-simulation loop is unbounded and uses stale ring slots | `Engine/Network/ClientPredictionEngine.cpp:112` | Network |
| 96 | Low | UploadRing allocated-bytes telemetry is cumulative | `Engine/RHI/UploadRing.cpp:106` | RHI |
| 97 | Low | Interpolation lerps from origin before first fixed step | `Engine/Renderer/SceneExtraction.cpp:118` | Renderer core |
| 98 | Low | Animation events refire at clip end / while paused / in reverse | `Engine/Renderer/Animation/AnimationClip.cpp:116` | Renderer core |
| 99 | Low | `generateRibbonStrip` never shrinks outputs | `Engine/Renderer/GpuParticleSimulator.cpp:62` | Renderer core |
| 100 | Low | Opaque depth clear ignores the SSAO view override | `Engine/Renderer/Passes/ForwardOpaquePass.cpp:32` | Render passes |
| 101 | Low | Per-frame CPU churn in DDGI packing | `Engine/Renderer/Passes/DDGIPrimitivePacking.cpp:127` | Render passes |
| 102 | Low | DDGI gather dispatch not clamped to atlas capacity / 65535 | `Engine/Renderer/Passes/DDGIPass.cpp:272` | Render passes / Shaders |
| 103 | Low | TAA history never invalidated | `Engine/Renderer/Passes/PostProcessPass.cpp:43` | Render passes / Shaders |
| 104 | Low | Non-shadowing directional lights sample the atlas via the spot matrix | `Engine/Renderer/Passes/ShadowPass.cpp:199` | Render passes |
| 105 | Low | Empty opaque pass leaves RTVs/DSV bound into Hi-Z | `Engine/Renderer/Passes/ForwardOpaquePass.cpp:15` | Render passes |
| 106 | Low | Volumetric fog history never invalidated | `Engine/Renderer/Passes/AdvancedRenderingPasses.cpp:181` | Render passes / Shaders |
| 107 | Low | Height fog overflows to Inf/NaN at low world heights | `Engine/Shaders/Atmosphere.hlsli:35` | Shaders |
| 108 | Low | DDGI gather traces trapped probes before discarding | `Engine/Shaders/DDGIRadianceGatherCS.hlsl:204` | Shaders |
| 109 | Low | Luminance histogram cutoffs use total pixel count | `Engine/Shaders/LuminanceAverageCS.hlsl:21` | Shaders |
| 110 | Low | Forward SSAO blur uses last frame's normals | `Engine/Renderer/Passes/PostProcessBloom.cpp:87` | Shaders |
| 111 | Low | CSM PCF/PCSS taps not clamped to cascade quadrant | `Engine/Shaders/Shadows.hlsli:144` | Shaders |
| 112 | Low | Water PS evaluates the same sun shadow twice | `Engine/Shaders/WaterPS.hlsl:162` | Shaders |
| 113 | Low | Hi-Z built every frame but never read | `Engine/Renderer/Passes/AdvancedRenderingPasses.cpp:27` | Shaders |
| 114 | Low | Paste/duplicate offsets children twice | `Engine/Core/Serialization/SceneSerializer.cpp:370` | Assets |
| 115 | Low | Texture/ORM disk caches are write-only | `Engine/Renderer/SceneRendererTextureLoader.cpp:294` | Assets |
| 116 | Low | Duplicate GUIDs from copied .meta corrupt AssetManager maps | `Engine/Core/Assets/AssetManager.cpp:209` | Assets |
| 117 | Low | `isActive` lost by entity (de)serialization paths | `Engine/Core/Serialization/SceneSerializer.cpp:220` | Assets |
| 118 | Low | OBJ with partial normals gives zero normals (NaN in shader) | `Engine/Renderer/ObjMeshLoader.cpp:262` | Assets |
| 119 | Low | FBX texture locator can throw and leak the ufbx scene | `Engine/Renderer/FbxMeshLoader.cpp:142` | Assets |
| 120 | Low | FBX unit heuristic shrinks large metric scenes 100x | `Engine/Renderer/FbxMeshLoader.cpp:418` | Assets |
| 121 | Low | FBX animation sample count float→uint32 UB | `Engine/Renderer/FbxAnimationLoader.cpp:128` | Assets |
| 122 | Low | Epsilon sort comparators break strict weak ordering | `Engine/Physics/PhysicsWorldRaycasts.cpp:254` | Physics |
| 123 | Low | Fixed/hinge joints have no angular position correction | `Engine/Physics/PhysicsJointSolvers.cpp:212` | Physics |
| 124 | Low | Terrain contact samples normal before penetration test | `Engine/Physics/PhysicsWorldSolver.cpp:313` | Physics |
| 125 | Low | Terrain push along slope normal makes bodies creep | `Engine/Physics/PhysicsWorldSolver.cpp:323` | Physics |
| 126 | Low | Sleeping bodies get pushed without waking and sink | `Engine/Physics/PhysicsWorldSolver.cpp:409` | Physics |
| 127 | Low | Exit events dropped when an entity is destroyed | `Engine/Physics/PhysicsWorldReplay.cpp:27` | Physics |
| 128 | Low | Query layer filter UB for layer ≥ 32; 16..31 invisible | `Engine/Physics/PhysicsWorldRaycasts.cpp:122` | Physics |
| 129 | Low | Contact manifolds built every iteration but never read | `Engine/Physics/PhysicsWorldSolver.cpp:414` | Physics |
| 130 | Low | `destroyEntity` holds a component ref across swap-and-pop | `Engine/Core/Scene/Scene.cpp:46` | ECS |
| 131 | Low | WaterComponent loses four fields on save | `Engine/Core/Reflection/ReflectionSerializationEnvironment.cpp:134` | ECS |
| 132 | Low | uint64 reflected fields drawn as 32-bit int (GUID truncation) | `Engine/Core/Reflection/Reflection.h:116` | ECS |
| 133 | Low | Revert/Apply prefab overrides are no-ops | `Engine/Core/Scene/NestedPrefabSystem.cpp:273` | ECS |
| 134 | Low | Rotation override leaves `eulerDegrees` stale | `Engine/Core/Scene/NestedPrefabSystem.cpp:220` | ECS |
| 135 | Low | Sector streamer ignores distance priority and hysteresis | `Engine/Core/Scene/WorldSectorStreamer.cpp:180` | ECS |
| 136 | Low | Non-looping particle emitters emit forever; accumulator UB | `Engine/Core/Scene/Systems/ParticleSystem.cpp:76` | ECS |
| 137 | Low | Signed overflow in `TerrainHeightfield::hash21` | `Engine/Core/Scene/TerrainHeightfield.cpp:11` | ECS |
| 138 | Low | `Scene::copy` uses hash-map order (non-deterministic iteration) | `Engine/Core/Scene/Scene.cpp:262` | ECS |
| 139 | Low | `init()` resets default bus parents to Master | `Engine/Audio/AudioSystem.cpp:51` | Audio |
| 140 | Low | Clips loaded synchronously on the game thread | `Engine/Audio/AudioVoiceManager.cpp:138` | Audio |
| 141 | Low | Per-frame heap allocations in `AudioSystem::update` | `Engine/Audio/AudioSystem.cpp:130` | Audio |
| 142 | Low | Failed voice setup leaks ma_noise and retries every frame | `Engine/Audio/AudioVoiceManager.cpp:146` | Audio |
| 143 | Low | NaN bus/master volume not rejected | `Engine/Audio/AudioBusManager.cpp:143` | Audio |
| 144 | Low | `minDistance <= 0` makes sources silent | `Engine/Audio/AudioSpatializer.cpp:142` | Audio |
| 145 | Low | Listener switch not treated as teleport; stale master volume | `Engine/Audio/AudioSpatializer.cpp:23` | Audio |
| 146 | Low | InputActionMap JSON drops composite axes | `Engine/Platform/InputActionMap.cpp:340` | Input |
| 147 | Low | Mouse delta accumulates during loading screen | `Engine/Platform/Input.cpp:394` | Input |
| 148 | Low | Gamepad sampled a frame late | `Engine/Platform/Input.cpp:42` | Input |
| 149 | Low | Stick deadzone applied twice | `Engine/Platform/InputActionMap.cpp:196` | Input |
| 150 | Low | `InputActionMap::deserializeJson` throws on bad types | `Engine/Platform/InputActionMap.cpp:352` | Input |
| 151 | Low | X1/X2 buttons ignored; no mouse capture | `Engine/Platform/Window.cpp:219` | Input |
| 152 | Low | `setHorizontalVelocity`/`addForce` frame-rate dependent | `Engine/Core/Scene/ScriptableEntityBase.h:347` | Scripting |
| 153 | Low | `rotateY` wrap loops forever on Inf | `Engine/Core/Scene/ScriptableEntityBase.h:303` | Scripting |
| 154 | Low | Layer stack iterated while layers push/pop | `Engine/Runtime/Application.cpp:304` | Runtime |
| 155 | Low | Re-attaching SceneRuntimeLayer calls onCreate twice | `Engine/Runtime/SceneRuntimeLayer.cpp:60` | Runtime |
| 156 | Low | Disabled scripts marked started without onStart | `Engine/Runtime/SceneRuntimeLayer.cpp:192` | Runtime |
| 157 | Low | Debug hotkeys live in shipping Player | `Engine/Runtime/SceneRuntimeDebugUI.cpp:84` | Runtime |
| 158 | Low | Player overrides ortho projection with hard-coded 10 units | `Engine/Runtime/SceneRuntimeLayer.cpp:314` | Runtime |
| 159 | Low | `startPendingScripts` rescans everything every tick | `Engine/Runtime/SceneRuntimeLayer.cpp:209` | Runtime |
| 160 | Low | Heap statistics drift across modules | `Engine/Core/Memory/GlobalNewDelete.cpp:90` | Memory |
| 161 | Low | VirtualAlloc commit failures ignored | `Engine/Core/Memory/FrameArena.cpp:18` | Memory |
| 162 | Low | ScopedZone allocates a Tracy srcloc per scope entry | `Engine/Core/Profiling/Profiler.cpp:171` | Profiling |
| 163 | Low | Clock-sync IQR filter widens to ±2 s on tight samples | `Engine/Network/NetworkClockSync.cpp:65` | Network |
| 164 | Low | NaN timestamps in clock sync break `std::sort` | `Engine/Network/NetworkClockSync.cpp:12` | Network |
| 165 | Low | Interpolator stores samples in arrival order | `Engine/Network/RemoteEntityInterpolator.cpp:43` | Network |
| 166 | Low | Late duplicate fragments recreate completed assemblies | `Engine/Network/NetworkFragmentation.cpp:169` | Network |
| 167 | Low | InterestManager age map grows without bound | `Engine/Network/InterestManager.cpp:30` | Network |
| 168 | Low | InterestManager NaN scores make `std::sort` UB | `Engine/Network/InterestManager.cpp:28` | Network |
| 169 | Low | Snapshot baseline lookup is O(N·M) | `Engine/Network/SnapshotDeltaCompressor.cpp:161` | Network |
| 170 | Low | Misprediction check is O(N·M) | `Engine/Network/ClientPredictionEngine.cpp:76` | Network |
| 171 | Low | Prediction ring reallocates snapshot vectors per tick | `Engine/Network/ClientPredictionEngine.cpp:16` | Network |
| 172 | Low | Correction replaces the visual error offset (pop) | `Engine/Network/ClientPredictionEngine.cpp:105` | Network |
| 173 | Low | `writeQuantizedFloat` NaN/64-bit UB | `Engine/Network/NetworkBitStream.cpp:77` | Network |
| 174 | Low | Bitstream is bit-at-a-time | `Engine/Network/NetworkBitStream.cpp:27` | Network |
| 175 | Low | Auth requests replayable within cookie lifetime | `Engine/Network/NetworkSessionGuard.cpp:172` | Network |
| 176 | Low | Rate limiter: t=0 sentinel and backwards clock | `Engine/Network/NetworkSessionGuard.cpp:269` | Network |
| 177 | Low | Hierarchy panel allocates per node per frame | `Editor/Panels/HierarchyPanel.cpp:165` | Editor |
| 178 | Low | New Scene during Play is discarded on Stop | `Editor/EditorLayerSceneOps.cpp:188` | Editor |
| 179 | Low | CreateEntityCommand redo restores stale snapshot | `Editor/Commands/EntityCommands.cpp:47` | Editor |
| 180 | Low | Script wizard overwrites existing files, accepts path names | `Editor/Scripting/ScriptWizardModal.cpp:135` | Editor |
| 181 | Low | `UICanvas::getCanvasScale` NaN for zero-size screen | `Engine/UI/UICanvas.cpp:90` | UI |
| 182 | Low | CLI project+scene opens project twice, drops scene | `Editor/EditorMain.cpp:82` | Editor |

---

## Critical

### 1. Destroying an entity from a script or physics callback frees the running script
**Location** `Engine/Core/Scene/Scene.cpp:68` (also `Engine/Runtime/SceneRuntimeLayer.cpp:250-271`, `Editor/PlaySession.cpp:101-110`, `Engine/Physics/PhysicsWorldReplay.cpp:37`)
**Area** ECS / Runtime / Physics (merged ecs-1, runtime-scripting-2, physics-2)
**Category** lifetime / use-after-free
**Problem** `Scene::destroyEntity` calls `m_registry.destroy` immediately, and nothing defers destruction. The script loops hold `auto& sc = view.get<ScriptsComponent>(e)` and range-iterate `sc.scripts` while calling `onUpdate`/`onFixedUpdate`/`onLateUpdate`. Physics `invokeScripts` does the same for `onCollisionEnter`/`onTriggerEnter`. EnTT removes by swap-and-pop, so destroying self frees the vector being iterated and the `shared_ptr` that owns `this` while the callback is still running. Destroying another scripted entity moves the component under `sc`. `addScript` during the loop reallocates the vector. Destroyed scripts never get `onDestroy`. `invokeScripts(entity2, …)` also runs after entity1's callback may already have destroyed entity2.
**How to trigger** A projectile script calls `getEntity().destroy()` from `onUpdate` or `onCollisionEnter`.
**Proposed fix** Add `Scene::requestDestroy` with a pending queue whenever a script or physics dispatch is active, and route `Entity::destroy` through it. Flush after the fixed/update/late loops and after `dispatchEvents`, calling `onDestroy` first. Re-validate both entities before each physics callback.

### 2. Undo history keeps raw `Scene*` across scene swaps
**Location** `Editor/EditorLayerSceneOps.cpp:376` (onStop callback; also `newScene` :188, `openScene` :284)
**Area** Editor + UI
**Category** lifetime / use-after-free
**Problem** Every entity command stores a raw `df::Scene*` (`EntityCommands.h:28,46,65,83,124`). In Play mode, commands point at the play copy. Stop drops the last reference to that copy. `m_commandHistory` is never cleared anywhere, so undo/redo dereferences the freed Scene. Edit-mode commands undone during Play modify the hidden edit scene.
**How to trigger** F5, move/create/delete an entity, Shift+F5, Ctrl+Z. Or create an entity, Ctrl+N, Ctrl+Z.
**Proposed fix** Clear (or swap to a separate play-mode) history wherever `m_activeScene` is replaced: onPlay, onSimulate, onStop, newScene, openScene, openProject. Longer term, resolve scenes through a generation-checked handle.

### 3. SelectionContext keeps entities of a freed Scene after Stop/New/Open
**Location** `Editor/SelectionContext.h:150`
**Area** Editor + UI
**Category** lifetime / use-after-free
**Problem** Selection stores `df::Entity` (handle + raw `Scene*`). `HierarchyPanel::setContext` does not clear it, and neither does any scene-swap path. Every frame `removeInvalidEntities()` calls `Entity::isValid()`, which dereferences `m_scene->getRegistry()` on the freed scene. The gizmo, wireframes and inspector do the same. Selections made before Play keep editing the hidden authored scene during Play.
**How to trigger** Play, select an entity, Shift+F5. Or select, then Ctrl+N / open another scene.
**Proposed fix** Clear or UUID-remap the selection in the scene-changed callbacks and in newScene/openScene before releasing the old scene. Better: store UUIDs and resolve them against the current scene.

---

## High

### 4. `loadScene()` from onStart or physics callbacks frees the Scene mid-iteration
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:80` (physics step at :212)
**Area** Runtime / Physics (merged runtime-scripting-1, physics-3)
**Category** lifetime
**Problem** `loadScene` defers only while `m_isUpdatingScripts` is true. That flag is not set around `startPendingScripts` (onCreate/onStart), around `PhysicsWorld::step` and its `dispatchEvents`, or around `onImGuiRender`. From any of these, `setScene` runs `m_scene = std::move(scene)`, freeing the registry being iterated and the calling script. From ImGui it also nests a loading-screen frame inside an open ImGui frame.
**How to trigger** A level-exit trigger whose `onTriggerEnter` calls `SceneRuntimeLayer::loadScene("Next.scene")`.
**Proposed fix** Always queue to `m_pendingScenePath` while the frame loop runs and apply it at the top of onUpdate. Keep a separate `loadSceneNow()` for startup. Hold `auto keep = m_scene;` during onFixedUpdate/onUpdate as a safety net.

### 5. Script instances outlive the game DLL unload
**Location** `Editor/EditorLayerSceneOps.cpp:95` (also `Editor/EditorLayer.cpp:75`)
**Area** Editor / Scripting (merged input-platform-3, runtime-scripting-3, runtime-scripting-4, editor-ui-4)
**Category** lifetime / use-after-free
**Problem** Script instances are `std::make_shared<T>()` inside the game DLL (`ScriptRegistry.h:24`), so the vtables and control block live in the DLL. `unloadGameModule` resets only `isStarted` instances, but the Inspector creates unstarted instances in Edit mode (`InspectorScripts.cpp:75`). `EditorLayer::onDetach` unloads with no cleanup at all, and the scenes are destroyed later in `~EditorLayer`. PlaySession's `m_editScene` is never cleaned. Releasing those instances after FreeLibrary executes unmapped code.
**How to trigger** Select a scripted entity in the Inspector, then close the editor or open another project.
**Proposed fix** Add a `releaseAllScriptInstances(Scene&)` helper (onDestroy if started, then reset every instance, clear `isStarted`). Call it on the active scene and PlaySession's edit scene before every `unload()`, including onDetach. Consider not instantiating scripts in the Edit-mode inspector.

### 6. Simulate during Play destroys the authored scene
**Location** `Editor/PlaySession.cpp:120`
**Area** Editor + UI
**Category** lifetime / data loss
**Problem** `onSimulate` returns early only when already in Simulate. In Play it sets `m_editScene = activeScene` (the play copy), which frees the authored scene. Stop then restores the runtime-mutated copy as the edit scene. F8 is bound both to onSimulate and to PIE eject, so both fire on the same keypress.
**How to trigger** F5, let it run, F8, Shift+F5: the authored scene is gone (unless saved).
**Proposed fix** Return (or call onStop first) when mode != Edit, apply the same guard to onPlay in Simulate, and remove the F8 double binding.

### 7. `applyOverrides` passes `nlohmann::json` where `ordered_json` is expected (heap corruption)
**Location** `Engine/Core/Scene/NestedPrefabSystem.cpp:240`
**Area** ECS / scene / reflection
**Category** crash/UB
**Problem** For non-Transform overrides the code passes `&node` (a `nlohmann::json`) through `void*` to serializers that cast it to `ordered_json*`. The two types have different `object_t` layouts, so an `ordered_map` gets indexed and freed as a `std::map`, corrupting the heap.
**How to trigger** Instantiate a prefab with an override on e.g. `LightComponent.intensity`, or use "Apply to Base Prefab".
**Proposed fix** Use `nlohmann::ordered_json` and `ordered_json::parse`. Make the serializer signature typed (`ordered_json&`) so the compiler catches mismatches.

### 8. `SplineComponent::controlPoints` reflected as Vec3: inspector overwrites vector internals
**Location** `Engine/Core/Reflection/ReflectionComponents.cpp:366` (trait at :9-13)
**Area** ECS / scene / reflection
**Category** crash/UB
**Problem** `FieldTypeTraits<std::vector<Vector3>>` is specialised as `FieldType::Vec3`. The Vec3 drawer does `static_cast<Vector3*>` on the `std::vector` object and writes floats over its begin/end/capacity pointers.
**How to trigger** Select an entity with a SplineComponent and drag Control Points X or click its reset button. A crash or wild free follows.
**Proposed fix** Remove the specialisation and mark the field `hideInInspector` (it already has a custom serializer), or add a real array field type. Add a `static_assert` that the member size matches the FieldType size.

### 9. FrameArena returns nullptr to pmr containers when exhausted
**Location** `Engine/Core/Memory/FrameArena.cpp:103` (consumers: `Engine/Core/Scene/Scene.cpp:184`, `PhysicsWorld.cpp:356`, `PhysicsWorldBroadphase.cpp:41-75`)
**Area** Memory / ECS (merged memory-1, ecs-5)
**Category** crash/UB
**Problem** On overflow (and for bytes==0) `allocate` returns nullptr. DF_ASSERT is a no-op in Release. `std::pmr` requires a throw, so containers write through null. The 16 MB arena is reset once per frame, but users run many times per frame: `updateTransforms` reserves `entityCount×68` bytes per call (called from every `reparent(keepWorld=true)` and every `deserializeEntities`), physics steps up to 15×/frame, and client-prediction resim runs step+updateTransforms+captureState per rewound tick.
**How to trigger** Release build, 20k-entity scene, group about 20 entities (20 reparents use about 27 MB), or a 30-tick rollback in a 10k-entity scene.
**Proposed fix** Never return null: fall back to `new_delete_resource()` (log the high-water mark once) and return non-null for 0 bytes. Add a `ScopedArenaMark` for physics substeps, resim ticks and updateTransforms. Keep the updateTransforms worklist in a member vector.

### 10. PackagingModal detached worker races the UI and captures `this`
**Location** `Editor/Panels/PackagingModal.cpp:63`
**Area** Editor / Threading (merged threading-1, editor-ui-5)
**Category** race
**Problem** A detached `std::thread([this…])` writes `m_statusMessage` (std::string), `m_progress` and several bools with no synchronization while `draw()` reads `m_statusMessage.c_str()` every frame. That is a data race and can read a freed buffer. The modal can be closed and reopened mid-job, and `open()` resets `m_isPackaging`, so a second packager can start on the same staging directory. Nothing joins the thread on exit.
**How to trigger** Package Game. Or close the modal with X during cook, reopen it and press Package again.
**Proposed fix** Use a `std::jthread` member joined in the destructor. Make the flags atomic, guard the status string with a mutex, capture path and flags by value, and block open()/close while packaging.

### 11. `PBRTextureImporter::packORM` dereferences null images and over-reads
**Location** `Engine/Renderer/PBRTextureImporter.cpp:190`
**Area** Assets
**Category** crash/UB
**Problem** The sources are loaded in an if/else-if chain, so once roughness loads, AO and metal stay empty while `hasAO`/`hasMetal` stay true. `Convert(*imgAO.GetImage(0,0,0), …)` then dereferences nullptr. Even when all maps load, the output size comes from the first image only, so smaller maps are read out of bounds.
**How to trigger** Inspector → Import PBR folder on a set with `X_Roughness.png` and `X_AO.png` and no packed ORM.
**Proposed fix** Load each map independently (`hasX = hasX && SUCCEEDED(load)`), check Convert HRESULTs, and resample or reject mismatched sizes.

### 12. Scene save reports success after failing and deletes the new data
**Location** `Engine/Core/Serialization/SceneSerializer.cpp:103`
**Area** Assets
**Category** data loss
**Problem** If rename and the `copy_file` fallback both fail, `remove(tempPath, ec)` succeeds and clears `ec`. The function then returns true with the temp file deleted and the old content still in place. The stream state after the write is never checked, so a truncated temp file can replace the scene on a full disk. `create_directories` uses the throwing overload.
**How to trigger** Save over a read-only `.scene` (VCS lock): "success" is reported and the edits are lost.
**Proposed fix** Check `if (!out)` after flush, use a separate `error_code` for temp removal and return false if the copy failed (as `CookMeshes.cpp:30-37` does), and use the non-throwing `create_directories`.

### 13. Unchecked JSON access in scene/entity/script deserialization
**Location** `Engine/Core/Serialization/SceneSerializer.cpp:158` (also :125/129/286/290/318/333/341, `Engine/Core/Reflection/ReflectionSerialization.cpp:217,229`)
**Area** Assets / ECS (merged assets-3, ecs-12)
**Category** crash/UB
**Problem** Parsing is non-throwing, but the code then calls `get<uint32_t>()`, `get<uint64_t>()`, `value()` and const `operator[]` on unvalidated nodes. A wrong type throws `type_error`. A missing key on const `operator[]` is UB (assert in debug). No caller catches anything. The clipboard passes any OS text containing `"entities"` into `deserializeEntities`.
**How to trigger** Copy `{"entities":[1]}` and press Ctrl+V in the editor, or load a scene with `"schemaVersion":"2"`, a missing uuid, or `"scripts":[{"enabled":true}]`.
**Proposed fix** Validate the shape up front (object/array/is_number_unsigned/is_string). Wrap deserialization and per-component `deserializeFromJson` in `try/catch(json::exception)`, log the error and skip or fail. Parse into a temp scene before clearing the current one.

### 14. Throwing `std::filesystem` calls in editor panels terminate the editor
**Location** `Editor/Panels/ContentBrowserPanel.cpp:422` (also :50, :181, :211, :300, :394, :451; `ProjectManagerPanel.cpp:19,344`)
**Area** Editor + UI
**Category** crash/UB
**Problem** `rename`, `remove_all`, `directory_iterator`, `create_directory` and `recursive_directory_iterator` use the throwing overloads, and there is no try/catch anywhere up the frame. Any `filesystem_error` reaches `std::terminate`.
**How to trigger** Content Browser → rename a folder to `a:b` or to an existing non-empty sibling.
**Proposed fix** Use the `std::error_code` overloads everywhere (including iterator increment), log the failures, and validate names first.

### 15. Prefab instancing never remaps UUIDs
**Location** `Engine/Core/Scene/NestedPrefabSystem.cpp:160` (guard only at `Engine/Core/Scene/Scene.cpp:27`)
**Area** ECS / Assets (merged ecs-4, assets-4)
**Category** lifetime / data loss
**Problem** `deserializeEntities(json, false)` reuses the template UUIDs on every instantiation. UUID uniqueness is checked only by `DF_ASSERT` (compiled out in Release), so `m_entityMap[uuid]` is silently overwritten. The first instance is orphaned: not saved, not copied to Play, not findable. Destroying either instance unmaps the other, and parent links resolve to the wrong instance. Scene files with duplicate UUIDs hit the same path.
**How to trigger** Call `instantiatePrefab(scene, guid)` twice in Release, then save.
**Proposed fix** Use `remapUuids=true` and expose the old-to-new map so override keys can be translated. Make `createEntityWithUUID` handle collisions at runtime (regenerate and log).

### 16. F7 hot reload during Play: onUpdate without onStart; edit-scene instances dangle
**Location** `Editor/EditorLayerBuildOps.cpp:31`
**Area** Editor / Scripting (merged runtime-scripting-5, editor-ui-17)
**Category** lifetime
**Problem** Reload resets the instances in `m_activeScene` but leaves `isStarted=true`. The rebind calls only onCreate and deserialize, so Play drives `onUpdate`/`onFixedUpdate` on objects whose `onStart` never ran. During Play, PlaySession's edit scene keeps old-DLL instances, which crash after Stop. A failed build returns after the old module is already unloaded.
**How to trigger** Play with a script that initializes in onStart (e.g. BenchmarkController), press F7, then Stop.
**Proposed fix** Clear `isStarted` on teardown. Call onStart for enabled scripts after rebinding in Play. Also release the edit scene's instances. Build before unloading.

### 17. Standalone Player never applies authored script properties
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:182`
**Area** Runtime + scripting
**Category** logic / data loss
**Problem** Deserialization stores exposed fields in `serializedFieldsJson`. The editor applies them after onCreate, but `startPendingScripts` never calls `deserializeExposedFields`, so every exposed property reverts to its C++ default in shipped builds.
**How to trigger** Set an exposed float in the inspector, save, and run Player.exe: the default value is used.
**Proposed fix** After `onCreate()` and before `onStart`, call `deserializeExposedFields(serializedFieldsJson)` when it is non-empty.

### 18. Left/right modifier KeyCodes are never set (Ctrl/Shift/Alt dead)
**Location** `Engine/Platform/Window.cpp:208`
**Area** Input / platform
**Category** logic/input
**Problem** `wParam` is cast straight to `KeyCode`. Win32 key messages report generic `VK_SHIFT/VK_CONTROL/VK_MENU` (0x10-0x12), never 0xA0-0xA5, yet KeyCodes defines only the L/R codes. `isKeyPressed(LeftControl…)` is therefore always false. This breaks editor Ctrl+S/Z/N/O, EditorCamera Alt-orbit and Shift-boost, sprint, and every action binding with modifiers. Tests call `Input::onKeyDown` directly, so they miss it.
**How to trigger** Press Ctrl+S or Ctrl+Z in the editor: nothing happens.
**Proposed fix** Translate `VK_SHIFT` with `MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX)` and `VK_CONTROL`/`VK_MENU` with the extended-key bit. Add a test that goes through `handleMessage`.

### 19. Broadphase clamps colliders to 8 cells: bodies fall through large ground
**Location** `Engine/Physics/PhysicsWorldBroadphase.cpp:59`
**Area** Physics
**Category** simulation error
**Problem** `maxX = min(maxX, minX + kMaxSpan - 1)` (span 8 × 4 m cells) inserts only the first 32 m of each AABB. Nothing else tests large statics, so contacts beyond that are never generated. The Playground template's 50×50 ground exists only for x,z < 4 m.
**How to trigger** Playground3D: move a dynamic body to x>4 or z>4 over the ground. It falls through.
**Proposed fix** Remove the clamp. Keep an "oversized" list tested against all bodies, or switch to SAP or a dynamic AABB tree.

### 20. Mesh-collider contact point is the mesh origin
**Location** `Engine/Physics/PhysicsWorldInternal.h:142`
**Area** Physics
**Category** simulation error
**Problem** `getSurfacePoint` handles only sphere/box/capsule. For TriangleMesh/ConvexMesh it returns `pivot + dir*0.5`. The lever arm `rA` can be tens of metres, so impulses inject huge torque and the linear response is weakened.
**How to trigger** A static level mesh with its pivot at the origin and a box dropped at (20,2,15): the box spins and jitters.
**Proposed fix** Have the mesh narrowphase output the real contact point (closest point on the best triangle). Fall back to the dynamic body's support point.

### 21. Character controller sweeps a sphere and ignores `height`
**Location** `Engine/Physics/CharacterController.cpp:132` (also :24, :63-76, :191)
**Area** Physics
**Category** simulation error
**Problem** Every query is `sphereCast(currentPos, params.radius)`. `CharacterControllerParams::height` (1.8 m) is never read, so most of the body is never collision-checked and ground snapping and steps are measured from the wrong point.
**How to trigger** Pivot at the feet: walk under a 1.2 m beam and the character passes through.
**Proposed fix** Implement `capsuleCast` and use it for all controller sweeps, with a documented pivot offset.

### 22. Stereo panning mirrored (LH engine vs RH miniaudio listener)
**Location** `Engine/Audio/AudioSpatializer.cpp:43`
**Area** Audio
**Category** correctness
**Problem** The engine is left-handed (+Z forward, +X right). miniaudio listeners default to `ma_handedness_right`, and nothing changes that. `cross(forward, up)` gives −X as the right ear, so every spatialized sound is mirrored left/right.
**How to trigger** Identity listener at the origin and a source at (5,0,0) (screen right): the sound plays from the left.
**Proposed fix** Set the listener handedness to `ma_handedness_left` after `ma_engine_init` (or negate Z everywhere). Add a channel-gain test.

### 23. Point-light shadow pass rebinds VS b0 (CBPerFrame): water/grass freeze
**Location** `Engine/Renderer/Passes/ShadowPass.cpp:431`
**Area** Render passes / Shaders (merged render-passes-1, shaders-1)
**Category** GPU state
**Problem** `setConstantBufferVS(0, paraboloidShadow)` overwrites `DF_SLOT_CB_PER_FRAME`, which is bound only once per frame before the shadow pass and never restored. GrassVS/WaterVS then read `g_Frame.time` = `lightView._11` = 1.0, so wind and waves freeze.
**How to trigger** A shadowing directional/spot light plus a shadow-casting point light with water or foliage in view.
**Proposed fix** Move `CBParaboloidShadow` to a free slot (e.g. b4/b7) in both C++ and `ShadowParaboloidVS.hlsl`, or rebind the frame CB after `renderPointLightShadow`.

### 24. Instanced shadow batches use ShadowParaboloidVS without instance buffer
**Location** `Engine/Renderer/Passes/ShadowPass.cpp:436`
**Area** Render passes
**Category** GPU state
**Problem** Shadow batching issues one `drawIndexedInstanced` with the per-instance worlds in t0, but `ShadowParaboloidVS` uses only `g_Object.worldMatrix` and has no `SV_InstanceID`. All instances rasterize at the first instance's transform.
**How to trigger** Two or more instances of the same mesh/material near a shadow-casting point light: only one casts a shadow, N times over.
**Proposed fix** Add the instance-buffer path to `ShadowParaboloidVS`, or force per-instance draws while it is bound.

### 25. Deferred decals overwrite G-buffer metallic with decal alpha
**Location** `Engine/Renderer/Passes/DecalPass.cpp:57`
**Area** Shaders / passes
**Category** GPU state
**Problem** Deferred decals draw into `albedoMetallicTexture` (alpha = metallic) with `bsAlphaBlend` (srcBlendAlpha=One, destBlendAlpha=Zero), so the decal coverage replaces metallic. Decaled dielectrics turn metallic: no diffuse, dark or mirror-like.
**How to trigger** Deferred pipeline (renderPipeline=1) with an opaque decal on a dielectric surface.
**Proposed fix** Use a decal blend state with `renderTargetWriteMask = RGB`, or alpha factors Zero/One.

### 26. Cluster AABBs not rebuilt on FOV/aspect/projection change
**Location** `Engine/Renderer/SceneRenderer.cpp:304`
**Area** Renderer core / Shaders (merged render-core-1, shaders-5)
**Category** GPU state
**Problem** `needBuild` compares only width, height, near and far, but the AABBs come from `projMatrix.Invert()`. A FOV change, an ortho toggle, or different scene/game camera FOVs at the same size leave stale clusters, so lights are dropped or misassigned near the screen edges.
**How to trigger** Change camera FOV (zoom, sprint FOV, editor slider) without resizing.
**Proposed fix** Cache the projection terms (or the full matrix) used for the last build and compare them, or rebuild every frame (the dispatch is small).

### 27. Two editor viewports share one SceneRenderer: full target reallocation and mixed history
**Location** `Engine/Renderer/SceneRenderer.cpp:21` (callers `Editor/EditorLayer.cpp:256,287`)
**Area** Renderer core / Editor (merged render-core-2, editor-ui-7)
**Category** perf / GPU state
**Problem** The scene and game viewports call `render()` on the same renderer at different sizes. Each size change runs `resize()`, which recreates about 35 full-res targets and resets TAA/SSAO history and clusters. `m_temporal` (prev matrices, jitter, history) is shared, so each view reprojects against the other camera.
**How to trigger** Game view docked at a different size from the Scene view, then press Play: two full reallocations every frame (every other frame in Edit mode).
**Proposed fix** Use one SceneRenderer (or per-view target/temporal cache) per viewport. At minimum, allocate at the max size and render into a sub-rect.

### 28. DDGI BVH hash includes world matrices: per-frame rebuild for any moving mesh
**Location** `Engine/Renderer/Passes/DDGIPass.cpp:122` (hash at `DDGIBVHBuilder.cpp:345`)
**Area** Render passes
**Category** perf
**Problem** Every imported mesh is a BVH source and its world matrix is hashed. Any motion triggers a CPU SAH rebuild, a re-upload, `historyValid=false`, CPU probe relocation (2048 probes × rays) and hysteresis 0. GI never accumulates and a log line is written every frame.
**How to trigger** DDGI on plus any moving FBX/OBJ instance (door, physics prop).
**Proposed fix** Use the triangle BVH only for static instances and proxy primitives (or TLAS refit) for dynamic ones. Do not reset history or relocate probes on transform-only changes.

### 29. Tracy enabled without `TRACY_ON_DEMAND`: unbounded memory growth
**Location** `premake5.lua:152` (also :140, :145)
**Area** Threading / profiling
**Category** leak
**Problem** `TRACY_ENABLE` is set in Debug, Debug-ASan and Release without `TRACY_ON_DEMAND`. Tracy therefore queues every zone, frame mark, log message and allocated srcloc in memory until a server connects, which is on the order of MB/s.
**How to trigger** Run Editor or Player in Release for 30+ minutes with no profiler attached and watch private bytes.
**Proposed fix** Add `TRACY_ON_DEMAND`, or restrict Tracy to a dedicated Profile configuration.

### 30. Network session key derived only from public handshake data
**Location** `Engine/Network/NetworkSessionGuard.cpp:93`
**Area** Network
**Category** security
**Problem** The KDF key comes from the cookie and the MAC input is nonces, cookie and identity, all sent in clear. Any observer of one handshake can compute the session key, decrypt traffic and forge packets. (The module is currently used only by tests and benchmarks.)
**How to trigger** Capture a ClientAuthRequest and call `deriveClientSessionKey` with its fields.
**Proposed fix** Add an ephemeral X25519 exchange and derive with HKDF over the shared secret and the transcript hash.

### 31. Untrusted snapshot entity count passed to `reserve()`
**Location** `Engine/Network/SnapshotDeltaCompressor.cpp:187`
**Area** Network
**Category** crash/UB
**Problem** `count` read from the packet goes straight to `reserve(count)`. 0xFFFFFFFF × 56 bytes throws `length_error`/`bad_alloc` with no catch, so the process terminates on one packet.
**How to trigger** `decompressWorldSnapshot` on payload `FF FF FF FF`.
**Proposed fix** Reject `count > remainingBits/72` or above a protocol maximum before reserving.

---

## Medium

### 32. Device removal detected but never handled
**Location** `Engine/RHI/D3D11/D3D11SwapChain.cpp:188`
**Area** RHI
**Category** crash/UB
**Problem** `m_deviceRemoved` is set but `isDeviceRemoved()` is never read outside tests. The loop keeps running unthrottled. Every failed Map logs an error (`UploadRing.cpp:95`), and `allocate` still returns a "valid" allocation that callers bind.
**How to trigger** TDR or driver reset while running: the log floods and the app never recovers.
**Proposed fix** Check after present, log `GetDeviceRemovedReason` once, then exit cleanly or recreate the device. Latch the UploadRing error and return an invalid allocation on failure.

### 33. Main loop busy-spins while minimized/occluded
**Location** `Engine/Runtime/Application.cpp:284` (`D3D11SwapChain.cpp:188-191`, `Window.cpp:190`)
**Area** Runtime / RHI / Platform (merged rhi-3, runtime-scripting-10, input-platform-15)
**Category** perf
**Problem** `waitForNextFrame` returns false immediately when occluded, skipping both the waitable and fence waits. `run()` ignores the result and never checks `isMinimized()`, so simulation, rendering and Present run uncapped. A zero-height client area stores width/height 0 and gets aspect 1.0.
**How to trigger** Minimize the Editor or Player: one core goes to 100% and GPU work is still submitted.
**Proposed fix** While minimized/occluded, skip render/present, sleep 10-16 ms while pumping messages, and probe with `DXGI_PRESENT_TEST`. Keep the last valid size.

### 34. Fixed-step loop has no substep cap (15 steps after every hitch)
**Location** `Engine/Runtime/Application.cpp:302`
**Area** Runtime (merged runtime-scripting-9, threading-9)
**Category** timestep
**Problem** frameTime is clamped to 0.25 s but there is no step cap or timer reset after blocking loads. The first frame after every synchronous scene load runs 15 fixed steps and passes dt=0.25 to onUpdate. Heavy physics settles into a bounded spiral, and a tiny configured FixedTimeStep gives hundreds of steps. The accumulator is a float.
**How to trigger** F1 in GraphicsTest3D (loads Sponza): 15 steps on the first frame. Or set `FixedTimeStep=0.001`.
**Proposed fix** Cap at 4-5 substeps and drop the remainder. Reset lastTime and the accumulator after loads. Clamp fixedTimeStep to [1/1000, 1/10]. Use a double accumulator.

### 35. Shader time and auto-exposure use a hard-coded 1/60 s dt
**Location** `Engine/Renderer/SceneRenderer.cpp:85` (also `Engine/Renderer/Passes/PostProcessPass.cpp:323`)
**Area** Renderer core / passes / shaders (merged render-core-4, render-passes-8, shaders-2, shaders-6)
**Category** timestep
**Problem** `totalTime += 0.016666f` per `render()` call, and eye adaptation uses `dt=0.01666f`. Water, grass wind, clouds, caustics and adaptation all scale with frame rate, and editor time advances twice per frame. `totalTime` is a float and loses precision over long sessions.
**How to trigger** Compare 144 fps with 30 fps: animation and adaptation speeds differ by about 4.8×.
**Proposed fix** Pass the real clamped frame dt from Application. Advance time once per engine frame, accumulate in double, and upload a wrapped value.

### 36. Extraction never resets RenderEnvironment/camera
**Location** `Engine/Renderer/SceneExtraction.cpp:369`
**Area** Renderer core
**Category** lifetime
**Problem** `RenderScene::clear()` clears only the vectors, and the environment fields are written only when a component exists. Deleted, deactivated or absent DDGI, probe, post-process and fog settings persist across frames and scene loads.
**How to trigger** Deactivate the DDGI volume entity: `enableDDGI` stays on. Load a scene without post-processing after one that had it: the old settings remain.
**Proposed fix** Reset `environment` and `camera` to defaults at the start of extraction.

### 37. Interpolated children combined with non-interpolated parent
**Location** `Engine/Renderer/SceneExtraction.cpp:127`
**Area** Renderer core
**Category** timestep
**Problem** Interpolating children use `localInterp * parentWT->worldMatrix` (the parent's current pose), and non-interpolating children of interpolated parents use the current pose. Parent and child render up to one tick apart. The camera path has the same issue.
**How to trigger** A moving Rigidbody with a child mesh at a low tick rate and high FPS: the child leads or jitters.
**Proposed fix** Compute interpolated world matrices hierarchically and use the parent's interpolated world for all children.

### 38. Local-space particles drawn at world origin
**Location** `Engine/Renderer/SceneExtractionWorld.cpp:25`
**Area** Renderer core
**Category** correctness
**Problem** Local-space particles are simulated around (0,0,0), but extraction copies `p.position` without applying the emitter's WorldTransform. Camera distance is wrong too.
**How to trigger** `simulationSpace=Local` on an emitter at (20,5,20): the particles render at the origin.
**Proposed fix** Transform by the emitter's world matrix when Local, and compute distance from the transformed position.

### 39. Scene extraction heap-copies strings and terrain heights every frame
**Location** `Engine/Renderer/SceneExtractionWorld.cpp:29` (also :53, `SceneExtraction.cpp:97-113,146-147`)
**Area** Renderer core
**Category** perf
**Problem** Extraction copies a `std::string` texture path per live particle, the whole `TerrainComponent` including `customHeights` per terrain (about 1 MB), and mesh/material path strings per mesh. It also computes an unused `prevWorld`. In the editor this happens twice per frame, and the game view uses a fresh RenderScene.
**How to trigger** Several 1000-particle emitters plus a sculpted terrain: thousands of allocations and MBs copied per frame.
**Proposed fix** Batch particles per emitter, reference heights by handle plus generation, use mesh/material handles, drop `prevWorld`, and make the game-view RenderScene persistent.

### 40. Point-light shadows need a directional/spot caster to render
**Location** `Engine/Renderer/Passes/ShadowPass.cpp:242`
**Area** Render passes
**Category** correctness
**Problem** When `findShadowCaster` finds no directional/spot caster, `passShadows` returns before `renderShadowAtlas`, so point lights never get atlas slots.
**How to trigger** An indoor scene whose only shadow casters are point lights: no shadows.
**Proposed fix** Skip only the CSM/primary path and still run the atlas when any spot/point light casts shadows.

### 41. Transparent pass has SSAO/cluster/IBL/DDGI inputs unbound
**Location** `Engine/Renderer/Passes/SkyAndTransparentPass.cpp:141`
**Area** Render passes
**Category** GPU state
**Problem** Opaque teardown nulls SSAO, the cluster grid, IBL, DDGI and fog. `bindTransparentPipeline` rebinds only sky, BRDF, default textures, lights and shadow, yet uses `psStandard`. Transparents get ao=0, no point/spot lights and no IBL or DDGI.
**How to trigger** Any Translucent/Additive material in either pipeline.
**Proposed fix** Reuse `bindOpaqueLightingResources`/`bindOpaqueEnvironmentResources` (with white SSAO as fallback) and unbind afterwards.

### 42. Translucent/Additive meshes drawn opaque and then blended
**Location** `Engine/Renderer/Passes/ForwardOpaquePass.cpp:54` (layer set at `SceneExtraction.cpp:148`)
**Area** Render passes
**Category** correctness
**Problem** Extraction sets `layer=Opaque` for every mesh. Opaque, prepass, G-buffer and shadow collectors filter on layer only, so translucent meshes are drawn opaque (writing depth), blended again over themselves, and cast full shadows.
**How to trigger** Assign a Translucent material to a mesh: it looks opaque.
**Proposed fix** Set the layer from the resolved material blend mode during extraction.

### 43. Procedural sky IBL updates never reach shading
**Location** `Engine/Renderer/Passes/IBLProbePass.cpp:224`
**Area** Render passes
**Category** GPU state
**Problem** After the first generation, `specularIBLTexture`/`irradianceIBLTexture` are reassigned only if null, so they keep the first sky. Switching from Skybox back to procedural keeps the HDRI. An animated sun regenerates on the CPU and allocates a new GPU texture every frame for nothing.
**How to trigger** Change the sun direction or sky colours at runtime: reflections and ambient stay unchanged.
**Proposed fix** Track ownership of the IBL pointers, always reassign on regeneration, reset on mode change, rate-limit regeneration, and update the texture in place.

### 44. Foliage instance buffers never invalidated or freed
**Location** `Engine/Renderer/Passes/NatureTerrainPass.cpp:270`
**Area** Render passes
**Category** leak / stale cache
**Problem** Buffers are cached by entityId with world-baked blades and never erased. Edits, moves and terrain changes are ignored, reused IDs show another patch, deleted entities leak, and a failed upload rebuilds 32k blades every frame.
**How to trigger** Change bladeCount or move a foliage entity in the editor: the grass is unchanged.
**Proposed fix** Store a hash of transform, component and terrain parameters per entry and rebuild on change. Evict entries not seen this frame or on scene change.

### 45. Terrain mesh cache key ignores most inputs and leaks
**Location** `Engine/Renderer/Passes/NatureTerrainPass.cpp:15`
**Area** Render passes
**Category** stale cache / leak
**Problem** The key covers only seed, resolution, worldSize, maxHeight and isIsland, combined with overlapping XOR shifts. Noise parameters and `customHeights` changes never regenerate the render mesh, while physics and grass follow the new heightfield. Entries are never evicted.
**How to trigger** Edit octaves or frequency in the inspector: the rendered terrain does not change.
**Proposed fix** Hash-combine every field that `sampleHeight` uses plus a `customHeights` version, and evict the entity's previous entry.

### 46. Terrain/grass/water read a stale per-material CB (b3)
**Location** `Engine/Shaders/GrassPS.hlsl:46` (also `TerrainPS.hlsl:117`, `WaterPS.hlsl:82,148,162`)
**Area** Shaders
**Category** GPU state
**Problem** These shaders call lighting/shadow helpers with default overrides that read `g_Material`. The nature passes never bind a material CB, so the last opaque material's cloth, clear-coat, transmission or two-sided flags apply, depending on draw order.
**How to trigger** Make the last opaque draw before terrain a cloth or clear-coat material: terrain gets sheen.
**Proposed fix** Pass explicit `matFlagsOverride=0u`, `sheenOverride=0`, or bind a neutral CBPerMaterial in the nature passes.

### 47. Velocity buffer has no object motion
**Location** `Engine/Shaders/StandardVS.hlsl:60` (also `StandardDS.hlsl:48`)
**Area** Shaders
**Category** GPU state
**Problem** `prevPositionCS` uses the current world matrix and there is no previous world matrix in the CB or instance data. Velocity is camera-only, so TAA ghosts moving objects and motion blur ignores them.
**How to trigger** Still camera, TAA on, a physics body moving across the view: it leaves a ghost trail.
**Proposed fix** Add `prevWorldMatrix` to the per-object and instance data and use it for `prevPositionCS`.

### 48. Physics ignores the entity hierarchy
**Location** `Engine/Physics/Narrowphase/BoxCollision.cpp:212`
**Area** Physics
**Category** correctness
**Problem** All physics paths use local `TransformComponent` values as world space and write integration back into the local fields. Parented colliders simulate at their local offset.
**How to trigger** A box collider as a child of a parent at (100,0,0): raycasts hit it near the origin.
**Proposed fix** Use the decomposed WorldTransform and convert results back to local, or reject or warn on parented physics.

### 49. Mesh tests use average scale and wrong normal transform
**Location** `Engine/Physics/Narrowphase/MeshNarrowphaseBVH.cpp:26` (normals at :55, :128, :186)
**Area** Physics
**Category** NaN/precision
**Problem** Radius and penetration are scaled by `(sx+sy+sz)/3`, and normals use `TransformNormal(worldMesh)` rather than the inverse-transpose. Non-uniformly scaled meshes sink bodies and tilt normals.
**How to trigger** A TriangleMesh floor scaled (50,1,50): a 0.5 m sphere sinks about 0.48 m.
**Proposed fix** Use the inverse-transpose for normals and test in world space, or reject non-uniform scale.

### 50. Degenerate triangles give NaN and full-radius phantom contact
**Location** `Engine/Physics/Narrowphase/TriangleCollision.cpp:65`
**Area** Physics
**Category** NaN/precision
**Problem** BVH build keeps zero-area triangles. `closestPointOnTriangle` computes 0/0, the NaN passes the distance checks, and the result is penetration = radius along +Y, which wins the max-penetration selection.
**How to trigger** A mesh with a triangle that has two coincident vertices, touched by a sphere or capsule.
**Proposed fix** Drop degenerate triangles at build time and guard the denominators with a segment fallback.

### 51. `closestPtSegmentSegment` wrong for parallel segments
**Location** `Engine/Physics/Narrowphase/PrimitiveCollision.cpp:182`
**Area** Physics
**Category** NaN/precision
**Problem** The parallel branch never recomputes `s` from the clamped `t`, and the epsilon is absolute. Offset upright capsules report 1.118 m apart when the real distance is 0.5 m, so overlaps are missed.
**How to trigger** Two upright capsules 0.5 m apart with r=0.3, one raised 1 m.
**Proposed fix** Recompute `s = clamp((b*t-d)/a)` per Ericson and use a relative epsilon.

### 52. Character controller treats triggers as solid
**Location** `Engine/Physics/CharacterController.cpp:191`
**Area** Physics
**Category** correctness
**Problem** Controller sweeps use the default `QueryTriggerInteraction::Collide`, so trigger volumes block movement and get stood on.
**How to trigger** Walk into the Playground trigger box: the character is blocked.
**Proposed fix** Pass `QueryTriggerInteraction::Ignore` in every controller sweep.

### 53. Kinematic bodies have zero velocity in the solver
**Location** `Engine/Physics/PhysicsWorldSolver.cpp:396`
**Area** Physics
**Category** timestep
**Problem** Kinematic velocity is never derived from transform motion, and non-dynamic bodies are treated as zero-velocity. Sleeping bodies are not woken, and the pair is then skipped entirely, so platforms and doors pass through crates and never carry bodies.
**How to trigger** Let a crate sleep, then move a kinematic door into it via its transform: the door passes through.
**Proposed fix** Derive kinematic linear and angular velocity from the transform delta each step and use it in waking and impulses. Always wake on kinematic overlap.

### 54. CCD sweep freezes touching bodies and ignores layer matrix
**Location** `Engine/Physics/PhysicsWorld.cpp:198`
**Area** Physics
**Category** timestep
**Problem** `sweepForObstacle` never calls `canCollide`, and a body already overlapping at t=0 gets `safeDist=0`, which cancels all motion including separation.
**How to trigger** A CCD body on a layer that should ignore the wall's layer still stops at the wall.
**Proposed fix** Filter with `canCollide`, ignore initial overlaps (or stop only when moving deeper), and pre-filter with a swept AABB.

### 55. Shape sweeps step-test every collider with no culling
**Location** `Engine/Physics/PhysicsWorldSweeps.cpp:60`
**Area** Physics
**Category** perf
**Problem** `stepAndBisect` runs a full narrowphase per step of max(0.05, r/4) for every collider. A 100 m cast is about 2000 tests per collider. CCD does the same per fast body.
**How to trigger** A few hundred statics plus long sphereCasts or fast small bodies.
**Proposed fix** Reject colliders by swept AABB or broadphase first, and use analytic or conservative-advancement sweeps.

### 56. Heap allocations in every mesh/convex narrowphase call
**Location** `Engine/Physics/Narrowphase/MeshNarrowphaseBVH.cpp:29` (also :101, :160; `ConvexSATCollision.cpp:144-160`)
**Area** Physics
**Category** perf
**Problem** Each call builds a new `candidateTris` vector. Convex SAT copies the whole hull and allocates five vectors. This runs 8 solver iterations × pairs, plus inside sweeps.
**How to trigger** Bodies resting on meshes or several ConvexMesh bodies: malloc dominates the step profile.
**Proposed fix** Use thread-local or arena scratch buffers, and cache world-space hull data per step.

### 57. Convex SAT lacks edge-edge axes; O(F²) normal dedup
**Location** `Engine/Physics/Narrowphase/ConvexSATCollision.cpp:177`
**Area** Physics
**Category** correctness / perf
**Problem** No edge×edge axes are tested, so edge-separated hulls are reported as overlapping. Face-normal dedup is a linear scan per triangle on every test.
**How to trigger** Two rotated wedges approaching edge to edge push apart before they touch.
**Proposed fix** Precompute unique normals and edges per mesh and add edge axes, or use GJK/EPA.

### 58. Jointed bodies can never sleep
**Location** `Engine/Physics/PhysicsWorldJoints.cpp:72`
**Area** Physics
**Category** perf
**Problem** Every sleeping jointed body is woken unconditionally each iteration, so ragdolls and chains are simulated forever.
**How to trigger** Many settled ragdolls: the active body count never drops.
**Proposed fix** Wake only when the partner is awake or the joint error or velocity exceeds a threshold. Sleep by island.

### 59. Physics contact/trigger/joint state not reset on scene change
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:71`
**Area** Runtime + scripting
**Category** lifetime
**Problem** `setScene` does not reset the PhysicsWorld. Active collisions and triggers (keyed by UUID), manifolds, joints and the tick index persist. Reloading the same scene skips Enter events for pairs that already overlap.
**How to trigger** Reload the level while the player stands in a trigger: no `onTriggerEnter`.
**Proposed fix** Add `IPhysicsWorld::reset()` (contacts, triggers, manifolds, joints, tick) and call it from setScene.

### 60. `Scene::reparent(keepWorld)` runs a full transform pass per entity
**Location** `Engine/Core/Scene/Scene.cpp:128`
**Area** Memory / ECS
**Category** perf
**Problem** Each reparent calls the full `updateTransforms()` (all roots, with an entityCount reserve from the arena). Group/reparent loops are O(K·N) and feed #9.
**How to trigger** Group many entities in a large scene: a hitch, possibly an arena overflow.
**Proposed fix** Compute the two world matrices by walking the parent chains, mark the subtree dirty, and add a batched reparent.

### 61. Global operator new/delete takes one process-wide mutex
**Location** `Engine/Core/Memory/GlobalNewDelete.cpp:35`
**Area** Memory
**Category** perf
**Problem** Every new and delete in DarkFire.dll calls `_msize` and locks `m_statsMutex`, which serializes all allocating threads. The renderer also takes the lock every frame via `getTotalStats`.
**How to trigger** Parallel terrain build or async loads alongside main-thread churn: Tracy shows waits on the mutex.
**Proposed fix** Use relaxed atomics or thread-local counters, use the sized-delete size, and compile tracking out of Dist.

### 62. NaN floats saved as JSON null make the scene unloadable
**Location** `Engine/Core/Reflection/ReflectionJsonHelpers.h:22`
**Area** ECS
**Category** NaN/precision
**Problem** nlohmann writes non-finite floats as `null`, and loaders call `get<float>()` on them, which throws `type_error` uncaught. One NaN transform makes the scene permanently unopenable.
**How to trigger** Get a NaN transform (see #63), save, reopen.
**Proposed fix** Sanitize on save, use number-checked readers on load, and catch exceptions per component.

### 63. Reparent under a zero-scale parent writes NaN transforms
**Location** `Engine/Core/Scene/Scene.cpp:134`
**Area** ECS
**Category** NaN/precision
**Problem** `affineInverse` discards the determinant and `decomposeTRS` failure is ignored, so a singular parent gives a NaN local TRS that propagates to physics and to saved files.
**How to trigger** Parent scale (1,0,1), then `setParent` (drag in the hierarchy).
**Proposed fix** If |det| < eps, keep the current local TRS and warn. Honor the decompose result.

### 64. PostProcessingComponent serialization drops fields
**Location** `Engine/Core/Reflection/ReflectionSerializationWorld.cpp:193`
**Area** ECS
**Category** serialization
**Problem** enableTAA, clustered lighting, GPU culling, motion blur (three fields) and autoExposureSpeedUp/Down are never written. The single `exposureSpeed` is loaded into all three speed fields. Play mode and saved builds therefore differ.
**How to trigger** Disable TAA, save, reload: TAA is back on.
**Proposed fix** Serialize every field with its own key, and apply the legacy key only when the new keys are absent.

### 65. PrefabComponent not registered: prefab link lost on save/Play
**Location** `Engine/Core/Scene/NestedPrefabSystem.h:64`
**Area** ECS
**Category** serialization
**Problem** PrefabComponent is never registered with reflection, so SceneSerializer and Scene::copy drop the prefab GUID and all overrides.
**How to trigger** Instantiate a prefab, add an override, then save/reopen or press Play.
**Proposed fix** Register it with a serializer for the GUID and overrides (combined with #15's UUID remap).

### 66. `readMetaFile` leaves a random GUID and uninitialized AssetType
**Location** `Engine/Core/Assets/AssetManager.cpp:182`
**Area** Assets
**Category** crash/UB
**Problem** The `AssetGuid` default constructor generates a random GUID and `AssetType` is left uninitialized. A meta file without `guid` registers under a new random GUID each launch without being rewritten. A missing `type` reads an indeterminate value.
**How to trigger** A `.meta` containing `{"version":1}`.
**Proposed fix** Initialize to `Empty`/`Unknown` and reset outputs before parsing so invalid metas regenerate.

### 67. Pak reader trusts entry offset/size (4 GiB allocations)
**Location** `Engine/Core/VFS/VirtualFileSystem.cpp:285`
**Area** Assets
**Category** crash/UB
**Problem** Offsets and sizes are never checked against the file length (the only limit is 4 GiB). Reads and zstd decode allocate up to 4 GiB before failing, and `bad_alloc` escapes.
**How to trigger** A corrupt pak entry with size about 0xF0000000.
**Proposed fix** Validate offset and size against the file size at mount, check `ZSTD_getFrameContentSize`, and catch `bad_alloc`.

### 68. Binary mesh loader resizes from untrusted counts
**Location** `Engine/Renderer/BinaryMeshSerializer.cpp:224` (also :234, :244, :254, :263)
**Area** Assets
**Category** crash/UB
**Problem** Counts are passed to `resize()` before checking remaining bytes. Submesh, LOD and index ranges are never validated.
**How to trigger** A corrupt or stale `.dfmesh`: `bad_alloc` or out-of-range draws.
**Proposed fix** Require `count <= remaining/sizeof(T)` and validate all ranges and indices after parsing.

### 69. `.dfmesh` cache never invalidated; caches fallback cubes
**Location** `Engine/Renderer/MeshPrimitives.cpp:395`
**Area** Assets
**Category** stale cache
**Problem** The cache is used with no mtime, hash or version check, and it is written even when the loader returned a placeholder cube. Broken imports stay cubes forever and edited sources never refresh.
**How to trigger** Open a scene while an FBX is half-written, then fix the file: it stays a cube.
**Proposed fix** Store source size, mtime and loader version in the header. Have loaders report failure instead of returning a cube, and skip saving on failure.

### 70. OBJ loader indexes attrib arrays with unvalidated indices
**Location** `Engine/Renderer/ObjMeshLoader.cpp:59`
**Area** Assets
**Category** crash/UB
**Problem** tinyobjloader only warns on out-of-range indices, and the loader indexes vertices, normals and texcoords unchecked, which over-reads the heap.
**How to trigger** An OBJ with `v 0 0 0` and `f 1 2 3`.
**Proposed fix** Bounds-check each index and treat the out-of-bounds warning as an error.

### 71. Missing textures re-resolved every frame (no negative cache)
**Location** `Engine/Renderer/SceneRendererTextureLoader.cpp:237`
**Area** Assets
**Category** perf
**Problem** Failures are not cached. Decal, particle and sky passes call per item per frame, each doing about 80 filesystem stats, a read and a log line.
**How to trigger** A decal with a misspelled texture path.
**Proposed fix** Add a negative cache (cleared on hot-reload) and cache handles in the components.

### 72. Mipped non-RGBA8 DDS fails to upload
**Location** `Engine/Renderer/SceneRendererTextureLoader.cpp:301`
**Area** Assets
**Category** GPU state
**Problem** Only mip 0 is converted but the source mip count is kept, so subresources 1..N are null and `CreateTexture2D` fails. Array/cube DDS files are flattened to one slice.
**How to trigger** A material using a mipped B8G8R8A8 DDS: "Failed to create GPU texture".
**Proposed fix** Convert the whole chain, or set mipLevels=1 and regenerate. Take metadata from the final image.

### 73. Camera-fallback listener updated twice per frame (fake 300 m/s)
**Location** `Engine/Audio/AudioSpatializer.cpp:59`
**Area** Audio
**Category** NaN/precision
**Problem** With no listener component, both the first camera and the primary camera run the finite-difference update. `(P−A)/dt` is clamped to 300 m/s every frame, so every source gets a Doppler pitch shift.
**How to trigger** No AudioListener, and a secondary camera created after the primary.
**Proposed fix** Pick one camera, update once, and reset history when the chosen entity changes.

### 74. Authored source volume/pitch overwritten by unserialized targets
**Location** `Engine/Audio/AudioSpatializer.cpp:160` (also :171)
**Area** Audio
**Category** timestep / logic
**Problem** The smoothed value is written back into `comp.volume/pitch` while slewing toward the unserialized `targetVolume/targetPitch` (0.8/1.0). Authored values decay within about 0.3 s, and inspector edits are undone.
**How to trigger** Author volume 0.2 and pitch 1.5, then play.
**Proposed fix** Keep the smoothed state separate and initialize the targets from the authored values (or serialize the targets).

### 75. Audio voices keyed by entt handle survive scene swaps
**Location** `Engine/Audio/AudioSystem.cpp:140`
**Area** Audio / Runtime (merged audio-4, runtime-scripting-8)
**Category** lifetime
**Problem** `activeSounds` is keyed by the raw entity id and never cleared on `setScene`. A new scene with the same id, clip and bus continues the old voice (one-shots never replay) and gets a one-frame Doppler spike. The listener history persists too.
**How to trigger** `loadScene(B)` where id 0 in both scenes plays the same clip.
**Proposed fix** Track a scene generation and clear voices and listener history on change (or add `onSceneChanged()`).

### 76. `~AudioSystemImpl` never shuts down miniaudio
**Location** `Engine/Audio/AudioSystemInternal.h:108`
**Area** Audio
**Category** lifetime
**Problem** The defaulted destructor skips `ma_engine_uninit`. In a Dist (static) build the singleton is destroyed while the WASAPI thread is still mixing, which is a use-after-free on exit. DLL builds leak.
**How to trigger** Dist GraphicsTest3D benchmark run (inits the singleton, never shuts it down), then exit.
**Proposed fix** Call `shutdown()` from the destructor and shut down explicitly on editor and benchmark exit.

### 77. Unclamped `dopplerFactor` zeroes the Doppler denominator
**Location** `Engine/Audio/AudioSpatializer.cpp:136`
**Area** Audio
**Category** NaN/precision
**Problem** The 300 m/s cap is subsonic only for factor ≤ 1.14. Above that the denominator can be about 0, giving an Inf ratio and a float→uint UB in the resampler. NaN velocities also pass the clamp.
**How to trigger** Set `dopplerFactor=1.5` on a source approaching at ≥229 m/s.
**Proposed fix** Clamp the factor to [0,1] (or scale the cap) and reject non-finite velocities.

### 78. Re-parenting a bus never re-attaches the node graph
**Location** `Engine/Audio/AudioBusManager.cpp:97`
**Area** Audio
**Category** lifetime
**Problem** `registerBus` on an existing bus updates only `parentName`. The graph keeps the old parent, while mute and solo follow the new one.
**How to trigger** Move Footsteps from SFX to Ambient, then mute SFX: Footsteps go silent.
**Proposed fix** Call `ma_node_attach_output_bus` to the new parent, then `updateEffectiveBusGains`.

### 79. Focus loss leaves keys/buttons stuck down
**Location** `Engine/Platform/Window.cpp:202`
**Area** Input
**Category** logic/input
**Problem** `WM_KILLFOCUS` only sets a flag. Key-up messages go to the other window, so held keys stay down.
**How to trigger** Hold W+RMB in the fly-cam and Alt-Tab: the camera keeps moving on return.
**Proposed fix** Add `Input::onFocusLost()` to clear keys/buttons and vibration, and call it on `WM_KILLFOCUS`/`WM_ACTIVATEAPP(FALSE)`.

### 80. Crash handler is not crash-safe
**Location** `Engine/Platform/CrashHandler.cpp:86`
**Area** Platform / Threading (merged input-platform-4, threading-7)
**Category** deadlock / crash
**Problem** The filter runs on the faulting thread, locks the non-recursive Log mutex, allocates through the tracked operator new, and runs MiniDumpWriteDump and DbgHelp in-thread. A crash inside Log hangs. Heap corruption or stack overflow double-faults with no dump. Concurrent crashes race on DbgHelp.
**How to trigger** Infinite recursion, or a fault inside `Log::write`.
**Proposed fix** Use a first-crasher atomic and a pre-spawned reporter thread that writes the dump. Read the log with `try_lock`, use preallocated buffers, and set `SetThreadStackGuarantee`.

### 81. Press+release within one poll is lost
**Location** `Engine/Platform/Input.cpp:362`
**Area** Input
**Category** logic/input
**Problem** Only levels are stored. Down and up drained in the same `pollEvents` leave no trace.
**How to trigger** Quick taps at 20-30 fps or during a hitch.
**Proposed fix** Latch pressed/released edge bitsets per frame, cleared in `newFrame`.

### 82. WM_SYSKEY* swallowed: Alt+F4 broken
**Location** `Engine/Platform/Window.cpp:206`
**Area** Input
**Category** logic/input
**Problem** `WM_SYSKEYDOWN/UP` return 0 without `DefWindowProcW`, so Alt+F4 and Alt+Space never happen.
**How to trigger** Alt+F4 in Player or Editor: nothing happens.
**Proposed fix** Update Input, then break to `DefWindowProcW`.

### 83. XInputGetState polled on empty slots every frame
**Location** `Engine/Platform/Input.cpp:42`
**Area** Input
**Category** perf
**Problem** All four slots are polled every frame. Disconnected-slot calls are documented to be expensive (device re-enumeration).
**How to trigger** No controller connected: profile `Input::newFrame`.
**Proposed fix** Poll empty slots every 1-2 s or on `WM_DEVICECHANGE`.

### 84. Console copies 1000 log messages per frame under the Log mutex
**Location** `Editor/Panels/ConsolePanel.cpp:139`
**Area** Editor / Threading (merged threading-8, editor-ui-9)
**Category** perf
**Problem** `getRecentMessages(1000)` deep-copies about 3000 strings per frame while holding the Log mutex. Rows build label and lowercase strings, and there is no ListClipper.
**How to trigger** Console visible with a full log ring and a filter typed.
**Proposed fix** Add a sequence-numbered `getMessagesSince`, keep a cached panel deque with precomputed labels, and use ImGuiListClipper.

### 85. Hidden viewports still render; game view rebuilds RenderScene each frame
**Location** `Editor/EditorLayer.cpp:166` (local RenderScene at :272)
**Area** Editor + UI
**Category** perf
**Problem** The scene viewport renders regardless of `m_showSceneViewport` or the workspace. The game view creates a local RenderScene every call, so its vectors regrow each frame.
**How to trigger** Close the Scene viewport: the full pipeline still runs.
**Proposed fix** Gate on visibility and make `gameRenderScene` a member.

### 86. Content Browser hits the disk every frame
**Location** `Editor/Panels/ContentBrowserPanel.cpp:169`
**Area** Editor + UI
**Category** perf
**Problem** Every drawn tree node calls `exists` and iterates its directory (twice when expanded), and the file grid iterates every frame.
**How to trigger** Expand a large tree or browse a network share.
**Proposed fix** Cache listings and refresh on file operations, a timer, or `ReadDirectoryChangesW`.

### 87. Inspector reset buttons record undo with stale initial transform
**Location** `Editor/Inspector/FieldDrawers.cpp:57` (consumer `InspectorPanel.cpp:276-287`)
**Area** Editor + UI
**Category** logic
**Problem** The reset and X/Y/Z buttons signal deactivation without activation, so the undo command's "old" transform is a default or another entity's last drag.
**How to trigger** Click the red X next to Position, then Ctrl+Z: the entity jumps elsewhere.
**Proposed fix** Snapshot the transform at section start, or set activated together with deactivated.

### 88. Gizmo drag state survives selection loss
**Location** `Editor/Viewport/SceneViewportPanel.cpp:197`
**Area** Editor + UI
**Category** logic
**Problem** The early return leaves `m_gizmoWasUsing` set, so the next drag on another entity records the old entity's initial transform.
**How to trigger** Ctrl+Z mid-drag, release, then drag another entity, then undo.
**Proposed fix** Track the dragged UUID and commit or discard and reset on early return or UUID change. Block undo while `ImGuizmo::IsUsing()`.

### 89. GroupEntitiesCommand undo misaligns arrays and destroys children
**Location** `Editor/Commands/EntityCommands.cpp:352`
**Area** Editor + UI
**Category** lifetime
**Problem** The command stores raw handles in parallel arrays filled only for valid entities but indexed by position. Stale children stay under the group and the recursive `destroy()` deletes them. The new group is never selected (`getGroupEntity()` is read before execute).
**How to trigger** Group A+B, delete A, Ctrl+Z, Ctrl+Z: A is destroyed with the group.
**Proposed fix** Store per-entity records by UUID, move all children out before destroying, and read the group after execute.

### 90. Dropping a parent on its descendant asserts and corrupts the transform
**Location** `Editor/Panels/HierarchyContextMenu.cpp:329`
**Area** Editor + UI
**Category** crash/UB
**Problem** Only self-drops are rejected. `Scene::reparent` hits `DF_ASSERT(false)` (debug break), and in Release the command still writes a transform computed for the descendant.
**How to trigger** Drag a parent onto its child in the Hierarchy.
**Proposed fix** Reject ancestor drops, verify the reparent actually happened before writing, and downgrade the assert to a warning.

### 91. Gizmo and selection box treat local transform as world
**Location** `Editor/Viewport/SceneViewportPanel.cpp:208` (also `ViewportOverlays.cpp:388`)
**Area** Editor + UI
**Category** correctness
**Problem** The gizmo manipulates `getLocalMatrix()` and writes the result back as local, and the wireframe uses local position and scale. Children are drawn and edited in the wrong space. `eulerDegrees` is not updated, so the next inspector edit discards the gizmo rotation.
**How to trigger** Select a child of a rotated or translated parent.
**Proposed fix** Manipulate the world matrix, convert back via the parent inverse, recompute euler angles, and draw from the world matrix.

### 92. UIBatcher uses UpdateSubresource on DYNAMIC buffers; no scissor
**Location** `Engine/UI/UIBatcher.cpp:282`
**Area** UI
**Category** GPU state
**Problem** D3D11 forbids `UpdateSubresource` on DYNAMIC resources, so uploads fail. Clip rects are never applied, untextured batches sample a stale SRV, and overflow is silently truncated.
**How to trigger** Any UIBatcher use on D3D11 with the debug layer on.
**Proposed fix** Map with WRITE_DISCARD, enable per-batch scissor, bind a white fallback texture, and grow the buffers.

### 93. Null RHI over-reads initial data for BC/R8 textures
**Location** `Engine/RHI/Null/NullRHI.cpp:70`
**Area** RHI
**Category** crash/UB
**Problem** The copy size is w·h·bpp, with BC1/BC4 reported as 1 B/px (true size 0.5) and R8 defaulting to 4. Only mip 0 is passed, so the memcpy reads past the ScratchImage.
**How to trigger** Null backend, load a BC1 DDS through `uploadCompressedTexture`.
**Proposed fix** Use block-size math, add the missing formats, and override `createTextureSubresources` to use `slicePitch`.

### 94. Handshake cookies reuse one Poly1305 key; fixed default secret
**Location** `Engine/Network/NetworkSessionGuard.cpp:72`
**Area** Network
**Category** security
**Problem** Poly1305 is one-time, but every cookie uses the same key with attacker-chosen inputs, so r and s can be recovered and cookies forged. The default constructor's secret is a constant in the source.
**How to trigger** Collect cookies for chosen nonces, solve for r and s, forge for another endpoint.
**Proposed fix** Use HMAC-SHA256 or SipHash, take the secret from `BCryptGenRandom`, and remove the default constructor.

### 95. Re-simulation loop is unbounded and uses stale ring slots
**Location** `Engine/Network/ClientPredictionEngine.cpp:112`
**Area** Network
**Category** timestep
**Problem** The loop has no cap at the ring size and no `valid`/`tickIndex` check per slot, and it sets `valid` without updating `tickIndex`. A tick jump causes thousands of physics steps in one call.
**How to trigger** Record ticks 0-100, `setCurrentPredictedTick(100000)`, reconcile tick 50.
**Proposed fix** Bound the loop to the ring size, require `valid && tickIndex==t`, and set `tickIndex` on rewrite.

---

## Low

### 96. UploadRing allocated-bytes telemetry is cumulative
**Location** `Engine/RHI/UploadRing.cpp:106` · **Area** RHI · **Category** perf/telemetry
**Problem** `reset()` never clears `m_allocatedBytes`, yet the profiler and Tracy plot show it as current usage. **How to trigger** Watch RHI.UploadRingKB climb without bound. **Proposed fix** Add a per-frame counter for the UI and keep the cumulative one for the test.

### 97. Interpolation lerps from origin before first fixed step
**Location** `Engine/Renderer/SceneExtraction.cpp:118` · **Area** Renderer core · **Category** timestep
**Problem** `prevPosition` defaults to (0,0,0) and is not synced on load or spawn, so the first frames lerp from the origin. **How to trigger** Load a scene with a Rigidbody away from the origin. **Proposed fix** Call `syncPreviousTransform()` in the deserializer and on construct.

### 98. Animation events refire at clip end / while paused / in reverse
**Location** `Engine/Renderer/Animation/AnimationClip.cpp:116` · **Area** Renderer core · **Category** timestep
**Problem** The inclusive `[prev,cur]` test fires every frame when prev==cur, and reverse playback is treated as a wrap. **How to trigger** A non-looping clip with an event at 1.0. **Proposed fix** Use a half-open interval, skip prev==cur, and detect wrap from speed sign plus the looping flag.

### 99. `generateRibbonStrip` never shrinks outputs
**Location** `Engine/Renderer/GpuParticleSimulator.cpp:62` · **Area** Renderer core · **Category** stale data
**Problem** Output buffers only grow, so stale tail vertices and indices remain. **How to trigger** Call with 64 points, then with 8. **Proposed fix** Resize both outputs to the exact counts.

### 100. Opaque depth clear ignores the SSAO view override
**Location** `Engine/Renderer/Passes/ForwardOpaquePass.cpp:32` · **Area** Render passes · **Category** GPU state
**Problem** The prepass honours `overrides.enableSSAO` but `beginOpaqueTargets` does not, so neither pass clears depth (latent: no code sets the override). **How to trigger** Override SSAO off on an SSAO scene. **Proposed fix** Compute the effective flag once per frame and use it everywhere.

### 101. Per-frame CPU churn in DDGI packing
**Location** `Engine/Renderer/Passes/DDGIPrimitivePacking.cpp:127` · **Area** Render passes · **Category** perf
**Problem** New vectors, string copies and lowercasing, byte-wise FNV hashing, double mesh lookups and a fixed 160 KB upload every frame. **How to trigger** DDGI with many instances. **Proposed fix** Reuse members, store pointers, upload only `gpuPrimCount` entries, and use dirty flags.

### 102. DDGI gather dispatch not clamped to atlas capacity / 65535
**Location** `Engine/Renderer/Passes/DDGIPass.cpp:272` · **Area** Render passes / Shaders (merged render-passes-13, shaders-10) · **Category** GPU state
**Problem** The dispatch Z is the unclamped probe count. Probes past 2048 trace and write out of bounds, and Z>65535 is an invalid dispatch. **How to trigger** Set probe counts to 64×32×32. **Proposed fix** Dispatch `min(total, kMaxDDGIProbes)` and clamp the counts in the editor and CB.

### 103. TAA history never invalidated
**Location** `Engine/Renderer/Passes/PostProcessPass.cpp:43` · **Area** Render passes / Shaders (merged render-passes-14, shaders-14) · **Category** NaN/precision
**Problem** Resize, re-enable and camera cuts blend undefined or stale history at 0.94. **How to trigger** Resize with a still camera: the image fades in from black. **Proposed fix** Add a `taaHistoryValid` flag in CBTAA and force blend 0 on invalidation.

### 104. Non-shadowing directional lights sample the atlas via the spot matrix
**Location** `Engine/Renderer/Passes/ShadowPass.cpp:199` · **Area** Render passes · **Category** GPU state
**Problem** With a spot light as primary caster, `shadowExtra.z=1` makes every directional light project through the spot matrix onto atlas tiles. **How to trigger** A non-shadowing sun plus a shadowing spot light. **Proposed fix** Set `shadowExtra.z=0` when the primary caster is not directional.

### 105. Empty opaque pass leaves RTVs/DSV bound into Hi-Z
**Location** `Engine/Renderer/Passes/ForwardOpaquePass.cpp:15` · **Area** Render passes · **Category** GPU state
**Problem** The early return leaves depth bound as DSV, so Hi-Z's SRV is nulled by D3D11. **How to trigger** A terrain-only scene or all meshes culled. **Proposed fix** Unbind the render targets before returning.

### 106. Volumetric fog history never invalidated
**Location** `Engine/Renderer/Passes/AdvancedRenderingPasses.cpp:181` · **Area** Render passes / Shaders (merged render-passes-18, shaders-15) · **Category** NaN/precision
**Problem** Re-enabling fog, or the first frame, blends a stale or uninitialized volume at 0.88. **How to trigger** Disable fog, move far, re-enable. **Proposed fix** Track `fogHistoryValid` and set `fogDepths.z=0` when invalid.

### 107. Height fog overflows to Inf/NaN at low world heights
**Location** `Engine/Shaders/Atmosphere.hlsli:35` · **Area** Shaders · **Category** NaN/precision
**Problem** `exp(-b·y)` with absolute heights gives Inf−Inf=NaN, and the volumetric density can reach Inf, leaving persistent NaNs in history. **How to trigger** Falloff 1.0 with the camera below y=−89. **Proposed fix** Factor and clamp the exponents, and clamp density.

### 108. DDGI gather traces trapped probes before discarding
**Location** `Engine/Shaders/DDGIRadianceGatherCS.hlsl:204` · **Area** Shaders · **Category** perf
**Problem** The trapped check comes after the full trace (DepthGather :100 too). **How to trigger** An interior volume with many deactivated probes. **Proposed fix** Early-out right after reading `offsetData` (the condition is group-uniform).

### 109. Luminance histogram cutoffs use total pixel count
**Location** `Engine/Shaders/LuminanceAverageCS.hlsl:21` · **Area** Shaders · **Category** NaN/precision
**Problem** Dark pixels are skipped but the percentiles use w·h, so near-black frames push exposure darker. **How to trigger** A fade to black with auto exposure on. **Proposed fix** Derive the cutoffs from the histogram sum.

### 110. Forward SSAO blur uses last frame's normals
**Location** `Engine/Renderer/Passes/PostProcessBloom.cpp:87` · **Area** Shaders · **Category** GPU state
**Problem** The blur binds normals unconditionally, but in forward mode they are written after SSAO. **How to trigger** Fast motion with SSAO in forward mode. **Proposed fix** Bind normals only for the deferred pipeline.

### 111. CSM PCF/PCSS taps not clamped to cascade quadrant
**Location** `Engine/Shaders/Shadows.hlsli:144` · **Area** Shaders · **Category** GPU state
**Problem** Edge taps sample the neighbouring cascade or atlas tile, producing seams. **How to trigger** Receivers near cascade edges. **Proposed fix** Clamp tap UVs to the quadrant and widen the rejection margin.

### 112. Water PS evaluates the same sun shadow twice
**Location** `Engine/Shaders/WaterPS.hlsl:162` · **Area** Shaders · **Category** perf
**Problem** Identical calls at :148 and :162. **How to trigger** A large water plane under shadowed sun. **Proposed fix** Evaluate once and reuse.

### 113. Hi-Z built every frame but never read
**Location** `Engine/Renderer/Passes/AdvancedRenderingPasses.cpp:27` · **Area** Shaders · **Category** perf
**Problem** The consumer is never dispatched, the texture has a single mip, and the CB layout is mismatched. **How to trigger** Every frame. **Proposed fix** Remove or gate the pass, and fix the layout when it is reintroduced.

### 114. Paste/duplicate offsets children twice
**Location** `Engine/Core/Serialization/SceneSerializer.cpp:370` · **Area** Assets · **Category** logic
**Problem** The offset is added to every entity's local position, including children of pasted parents. **How to trigger** Duplicate a parent together with its selected child. **Proposed fix** Offset only the roots of the pasted set.

### 115. Texture/ORM disk caches are write-only
**Location** `Engine/Renderer/SceneRendererTextureLoader.cpp:294` · **Area** Assets · **Category** perf
**Problem** About 21 MB DDS files are written synchronously and never read back. **How to trigger** Load Sponza twice. **Proposed fix** Add validated lookup or remove the writes (or write off-thread).

### 116. Duplicate GUIDs from copied .meta corrupt AssetManager maps
**Location** `Engine/Core/Assets/AssetManager.cpp:209` · **Area** Assets · **Category** lifetime
**Problem** No collision check, and `deleteAsset` erases the GUID for the surviving original. **How to trigger** Copy an asset with its meta, delete the copy. **Proposed fix** Re-GUID newcomers on collision and erase only on path match.

### 117. `isActive` lost by entity (de)serialization paths
**Location** `Engine/Core/Serialization/SceneSerializer.cpp:220` · **Area** Assets · **Category** serialization
**Problem** The single-entity path does not write or read `isActive` (used by undo, clipboard and prefabs). **How to trigger** Delete a disabled entity, then undo. **Proposed fix** Write and read `isActive`.

### 118. OBJ with partial normals gives zero normals (NaN in shader)
**Location** `Engine/Renderer/ObjMeshLoader.cpp:262` · **Area** Assets · **Category** NaN/precision
**Problem** Smooth normals are generated only when the file has none, so mixed files keep zero normals. **How to trigger** Mix `f a//n` and `f a` faces. **Proposed fix** Generate normals for zero-length entries and guard the tangent code.

### 119. FBX texture locator can throw and leak the ufbx scene
**Location** `Engine/Renderer/FbxMeshLoader.cpp:142` · **Area** Assets · **Category** leak
**Problem** Throwing iterator increment, unbounded recursive walk, and a raw scene pointer. **How to trigger** An ACL-protected subfolder next to the FBX. **Proposed fix** Use `increment(ec)` with `skip_permission_denied`, cap depth, and hold the scene in a RAII wrapper.

### 120. FBX unit heuristic shrinks large metric scenes 100x
**Location** `Engine/Renderer/FbxMeshLoader.cpp:418` · **Area** Assets · **Category** NaN/precision
**Problem** After ufbx converts to metres, a diagonal over 400 is still scaled by 0.01 and cached. **How to trigger** Import a 500 m terrain FBX. **Proposed fix** Use ufbx unit metadata or an explicit import option.

### 121. FBX animation sample count float→uint32 UB
**Location** `Engine/Renderer/FbxAnimationLoader.cpp:128` · **Area** Assets · **Category** crash/UB
**Problem** NaN/Inf/huge durations are not rejected, leading to UB or memory exhaustion. **How to trigger** A corrupt anim stack `time_end`. **Proposed fix** Reject non-finite durations and clamp to a sane maximum.

### 122. Epsilon sort comparators break strict weak ordering
**Location** `Engine/Physics/PhysicsWorldRaycasts.cpp:254` (also `PhysicsWorldOverlaps.cpp:67`) · **Area** Physics · **Category** crash/UB
**Problem** The 1e-5 equivalence is non-transitive, which is formally UB and gives a non-deterministic order. **How to trigger** Three or more hits chained within 1e-5. **Proposed fix** Compare exact or quantized `(distance, uuid)`.

### 123. Fixed/hinge joints have no angular position correction
**Location** `Engine/Physics/PhysicsJointSolvers.cpp:212` · **Area** Physics · **Category** drift
**Problem** Only relative angular velocity is cancelled, so orientation drifts. The hinge correction is not dt-scaled. **How to trigger** A cantilevered fixed-joint pair. **Proposed fix** Store the reference rotation and apply Baumgarte angular correction.

### 124. Terrain contact samples normal before penetration test
**Location** `Engine/Physics/PhysicsWorldSolver.cpp:313` · **Area** Physics · **Category** perf
**Problem** Five fBm samples per body per iteration even when airborne, and no footprint check. **How to trigger** Hundreds of airborne bodies over a procedural terrain. **Proposed fix** Sample the normal only after penetration, and skip bodies outside the footprint or above max height.

### 125. Terrain push along slope normal makes bodies creep
**Location** `Engine/Physics/PhysicsWorldSolver.cpp:323` · **Area** Physics · **Category** timestep
**Problem** A vertical penetration is applied along the tilted normal, so bodies slide downhill regardless of friction. **How to trigger** A canSleep=false box on a 30° slope. **Proposed fix** Resolve vertically, or use `penetration·normal.y`.

### 126. Sleeping bodies get pushed without waking and sink
**Location** `Engine/Physics/PhysicsWorldSolver.cpp:409` · **Area** Physics · **Category** timestep
**Problem** Corrections move a sleeping body while its ground contact is skipped. **How to trigger** A 1/120 step and a box placed gently on a sleeping box. **Proposed fix** Wake on any correction or impulse, or treat sleepers as infinite mass.

### 127. Exit events dropped when an entity is destroyed
**Location** `Engine/Physics/PhysicsWorldReplay.cpp:27` · **Area** Physics · **Category** lifetime
**Problem** The pair dispatch returns if either entity is gone, so the survivor never gets Exit. **How to trigger** Destroy a trigger zone while the player is inside it. **Proposed fix** Dispatch Exit to the valid side, or emit it from `destroyEntity`.

### 128. Query layer filter UB for layer ≥ 32; 16..31 invisible
**Location** `Engine/Physics/PhysicsWorldRaycasts.cpp:122` · **Area** Physics · **Category** crash/UB
**Problem** `1 << layer` on an unclamped uint8. Layers 16-31 collide in the simulation but are invisible to queries. **How to trigger** Set a collider's layer to 20. **Proposed fix** Clamp to 0..15 on load and edit, and guard the shift.

### 129. Contact manifolds built every iteration but never read
**Location** `Engine/Physics/PhysicsWorldSolver.cpp:414` · **Area** Physics · **Category** perf
**Problem** A `std::map` is updated per pair per iteration with no warm starting. **How to trigger** A large box pile. **Proposed fix** Remove it, or update once per step in a flat container.

### 130. `destroyEntity` holds a component ref across swap-and-pop
**Location** `Engine/Core/Scene/Scene.cpp:46` · **Area** ECS · **Category** latent UB
**Problem** `auto& h` can refer to a moved-from, destroyed component after child destruction. **How to trigger** No observable effect today; it surfaces under a checked allocator. **Proposed fix** Copy parent and children into locals first.

### 131. WaterComponent loses four fields on save
**Location** `Engine/Core/Reflection/ReflectionSerializationEnvironment.cpp:134` · **Area** ECS · **Category** serialization
**Problem** sssIntensity, jacobianThreshold, sssColor and windAngle are not persisted. **How to trigger** Edit Sss Intensity and reload. **Proposed fix** Add them to both lambdas.

### 132. uint64 reflected fields drawn as 32-bit int (GUID truncation)
**Location** `Engine/Core/Reflection/Reflection.h:116` · **Area** ECS · **Category** data loss
**Problem** `prefabGuid` is truncated by the int drawer. The UUID→String trait is a latent type confusion. **How to trigger** Nudge the Prefab Guid field. **Proposed fix** Make it read-only or add a UInt64 type, and drop the UUID trait.

### 133. Revert/Apply prefab overrides are no-ops
**Location** `Engine/Core/Scene/NestedPrefabSystem.cpp:273` · **Area** ECS · **Category** logic
**Problem** Revert clears the bookkeeping but keeps the values, and Apply never touches the template. **How to trigger** Revert All after moving an instance. **Proposed fix** Re-apply template values on revert, and write the template on apply.

### 134. Rotation override leaves `eulerDegrees` stale
**Location** `Engine/Core/Scene/NestedPrefabSystem.cpp:220` · **Area** ECS · **Category** logic
**Problem** The next inspector rotation edit snaps back to the template euler angles. **How to trigger** Instantiate with a rotation override, then edit rotation. **Proposed fix** Recompute euler angles and sync the previous transform.

### 135. Sector streamer ignores distance priority and hysteresis
**Location** `Engine/Core/Scene/WorldSectorStreamer.cpp:180` · **Area** ECS · **Category** perf
**Problem** Budgeted loads go in vector order, and PendingUnload is never cancelled. **How to trigger** Teleport to the far corner of a large grid. **Proposed fix** Sort pending sectors by distance and revert PendingUnload inside the band.

### 136. Non-looping particle emitters emit forever; accumulator UB
**Location** `Engine/Core/Scene/Systems/ParticleSystem.cpp:76` · **Area** ECS · **Category** timestep
**Problem** `looping || playOnStart` means one-shots never stop, and huge or Inf rates overflow the int cast. **How to trigger** looping=false with playOnStart=true. **Proposed fix** Add duration and played state, and clamp the accumulator.

### 137. Signed overflow in `TerrainHeightfield::hash21`
**Location** `Engine/Core/Scene/TerrainHeightfield.cpp:11` · **Area** ECS · **Category** latent UB
**Problem** int32 multiplication overflows for |ix| ≥ 6. **How to trigger** Any terrain sample (UBSan). **Proposed fix** Compute in uint32.

### 138. `Scene::copy` uses hash-map order (non-deterministic iteration)
**Location** `Engine/Core/Scene/Scene.cpp:262` · **Area** ECS · **Category** determinism
**Problem** Play-in-editor pool order differs from edit mode and from the Player's UUID-sorted load. **How to trigger** Order-dependent scripts behave differently in PIE and in the Player. **Proposed fix** Copy in sorted UUID or source pool order.

### 139. `init()` resets default bus parents to Master
**Location** `Engine/Audio/AudioSystem.cpp:51` · **Area** Audio · **Category** lifetime
**Problem** The default buses are re-registered on every init (every Play). **How to trigger** Parent SFX under a custom bus, then press Play. **Proposed fix** Remove the duplicate registration.

### 140. Clips loaded synchronously on the game thread
**Location** `Engine/Audio/AudioVoiceManager.cpp:138` · **Area** Audio · **Category** perf
**Problem** No STREAM or ASYNC flags, despite the "streams" comment. **How to trigger** Spawn a multi-minute WAV source. **Proposed fix** Use `MA_SOUND_FLAG_STREAM`/`ASYNC` and cache resolved paths.

### 141. Per-frame heap allocations in `AudioSystem::update`
**Location** `Engine/Audio/AudioSystem.cpp:130` · **Area** Audio · **Category** perf
**Problem** A new `unordered_set` and a bus string per source per frame. **How to trigger** Hundreds of sources. **Proposed fix** Use a last-seen-frame stamp and `string_view` comparisons.

### 142. Failed voice setup leaks ma_noise and retries every frame
**Location** `Engine/Audio/AudioVoiceManager.cpp:146` · **Area** Audio · **Category** leak
**Problem** The noise is not cleaned up when sound init fails, and setup is retried each frame. **How to trigger** `ma_sound_init_from_data_source` failure. **Proposed fix** Clean up on all failure paths and remember failures.

### 143. NaN bus/master volume not rejected
**Location** `Engine/Audio/AudioBusManager.cpp:143` · **Area** Audio · **Category** NaN/precision
**Problem** `std::clamp(NaN)` returns NaN, and master volume is unvalidated. **How to trigger** `setBusVolume("SFX", NaN)`. **Proposed fix** Reject non-finite values.

### 144. `minDistance <= 0` makes sources silent
**Location** `Engine/Audio/AudioSpatializer.cpp:142` · **Area** Audio · **Category** NaN/precision
**Problem** Inverse attenuation gives gain 0 for minDistance 0. Values from serialization and code are unchecked. **How to trigger** Load a scene with minDistance 0. **Proposed fix** Sanitize the min and max distances.

### 145. Listener switch not treated as teleport; stale master volume
**Location** `Engine/Audio/AudioSpatializer.cpp:23` · **Area** Audio · **Category** timestep
**Problem** Shared listener history across entities gives a Doppler blip, and camera fallback keeps the old master volume. **How to trigger** Switch listener entities, or deactivate a listener with masterVolume 0. **Proposed fix** Reset history on entity change and set volume 1 on fallback.

### 146. InputActionMap JSON drops composite axes
**Location** `Engine/Platform/InputActionMap.cpp:340` · **Area** Input · **Category** data loss
**Problem** Composites are neither serialized nor parsed. **How to trigger** A round trip containing "Move2D". **Proposed fix** Add a composites section.

### 147. Mouse delta accumulates during loading screen
**Location** `Engine/Platform/Input.cpp:394` · **Area** Input · **Category** timestep
**Problem** The loading screen pumps messages without `newFrame`. **How to trigger** Hold RMB and move during loading. **Proposed fix** Reset the deltas when loading ends.

### 148. Gamepad sampled a frame late
**Location** `Engine/Platform/Input.cpp:42` · **Area** Input · **Category** latency
**Problem** XInput is polled after Present, not at frame start. **How to trigger** Compare gamepad and keyboard latency at 30 fps. **Proposed fix** Poll right after `pollEvents`.

### 149. Stick deadzone applied twice
**Location** `Engine/Platform/InputActionMap.cpp:196` · **Area** Input · **Category** precision
**Problem** A radial 0.15 in Input plus a per-axis 0.15 gives an effective deadzone of about 28%, cross-shaped. **How to trigger** 25% deflection reads 0. **Proposed fix** Apply the deadzone in one place only.

### 150. `InputActionMap::deserializeJson` throws on bad types
**Location** `Engine/Platform/InputActionMap.cpp:352` · **Area** Input · **Category** crash/UB
**Problem** `value()` throws on non-object items or wrong field types. **How to trigger** `{"actions":{"Jump":[5]}}`. **Proposed fix** Type-check the fields or catch and return false.

### 151. X1/X2 buttons ignored; no mouse capture
**Location** `Engine/Platform/Window.cpp:219` · **Area** Input · **Category** logic/input
**Problem** No `WM_XBUTTON*` handling and no `SetCapture`, so a release outside the window sticks when ImGui is off. **How to trigger** Bind Button4. **Proposed fix** Handle XBUTTON messages and capture/release the mouse.

### 152. `setHorizontalVelocity`/`addForce` frame-rate dependent
**Location** `Engine/Core/Scene/ScriptableEntityBase.h:347` (also :321-325) · **Area** Scripting · **Category** timestep
**Problem** Before the first physics step the velocity is added straight to position, and `addForce` defaults to dt=1/60. **How to trigger** Hold W at Playground start. **Proposed fix** Store the velocity for the physics step and drop the default dt.

### 153. `rotateY` wrap loops forever on Inf
**Location** `Engine/Core/Scene/ScriptableEntityBase.h:303` · **Area** Scripting · **Category** NaN/precision
**Problem** `while (y >= 360) y -= 360` never terminates for Inf or huge values. **How to trigger** `rotateY(x/0)`. **Proposed fix** Use an isfinite guard plus `fmod`.

### 154. Layer stack iterated while layers push/pop
**Location** `Engine/Runtime/Application.cpp:304` (also :178, :315, :327) · **Area** Runtime · **Category** crash/UB
**Problem** Range-for over a vector that public push/pop can mutate. **How to trigger** `pushOverlay` from onUpdate. **Proposed fix** Iterate a snapshot or queue the mutations.

### 155. Re-attaching SceneRuntimeLayer calls onCreate twice
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:60` · **Area** Runtime · **Category** lifetime
**Problem** The instance is kept after onDestroy, so onCreate runs again and exposed properties are duplicated. **How to trigger** pop and push the layer. **Proposed fix** Reset the instance or track a created flag.

### 156. Disabled scripts marked started without onStart
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:192` · **Area** Runtime · **Category** lifetime
**Problem** Enabling later runs onUpdate without onStart, and onEnable/onDisable are never called. **How to trigger** Enable a script saved as disabled. **Proposed fix** Run onStart lazily on first enable and fire the enable/disable hooks.

### 157. Debug hotkeys live in shipping Player
**Location** `Engine/Runtime/SceneRuntimeDebugUI.cpp:84` · **Area** Runtime · **Category** shipping
**Problem** R teleports the camera to Sponza coordinates, F1-F6 swap in test scenes, and G/Tab and F12 are bound. **How to trigger** Press R in the Player. **Proposed fix** Gate behind `!DF_DIST` or a dev flag.

### 158. Player overrides ortho projection with hard-coded 10 units
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:314` · **Area** Runtime · **Category** correctness
**Problem** The ortho size from CameraComponent is ignored. **How to trigger** An ortho camera with width 30. **Proposed fix** Drop the override and keep the extracted projection.

### 159. `startPendingScripts` rescans everything every tick
**Location** `Engine/Runtime/SceneRuntimeLayer.cpp:209` · **Area** Runtime · **Category** perf
**Problem** O(N) walk plus string hashing for unregistered scripts on every step. **How to trigger** Many scripts or missing script names. **Proposed fix** Use a construct observer and mark failures.

### 160. Heap statistics drift across modules
**Location** `Engine/Core/Memory/GlobalNewDelete.cpp:90` · **Area** Memory · **Category** diagnostics
**Problem** The replacement new/delete covers only DarkFire.dll, so cross-module frees skew activeBytes. **How to trigger** Watch Memory.ActiveHeapKB climb in the Editor. **Proposed fix** Link the hooks into every module or document the limitation, and use signed counters.

### 161. VirtualAlloc commit failures ignored
**Location** `Engine/Core/Memory/FrameArena.cpp:18` (also `PoolAllocator.cpp:85`) · **Area** Memory · **Category** crash/UB
**Problem** Reserved, uncommitted memory is handed out after a failed commit. **How to trigger** Start with commit charge exhausted. **Proposed fix** Check commit and fall into the exhaustion path.

### 162. ScopedZone allocates a Tracy srcloc per scope entry
**Location** `Engine/Core/Profiling/Profiler.cpp:171` · **Area** Profiling · **Category** perf
**Problem** `___tracy_alloc_srcloc_name` runs per zone instance, which feeds #29. **How to trigger** Any profiled frame. **Proposed fix** Use a static srcloc at the macro call site.

### 163. Clock-sync IQR filter widens to ±2 s on tight samples
**Location** `Engine/Network/NetworkClockSync.cpp:65` · **Area** Network · **Category** precision
**Problem** `iqr<1e-4 → 1.0` disables outlier rejection. **How to trigger** 15 equal samples plus one 1.5 s outlier. **Proposed fix** Use a small IQR floor or median/MAD.

### 164. NaN timestamps in clock sync break `std::sort`
**Location** `Engine/Network/NetworkClockSync.cpp:12` · **Area** Network · **Category** crash/UB
**Problem** No finite check, so NaN poisons the estimate for 16 samples. **How to trigger** `t2 = NaN`. **Proposed fix** Reject non-finite inputs.

### 165. Interpolator stores samples in arrival order
**Location** `Engine/Network/RemoteEntityInterpolator.cpp:43` · **Area** Network · **Category** timestep
**Problem** Reordered packets break the bracketing assumptions. **How to trigger** Timestamps 100, 150, 133. **Proposed fix** Drop old samples or insert in order.

### 166. Late duplicate fragments recreate completed assemblies
**Location** `Engine/Network/NetworkFragmentation.cpp:169` · **Area** Network · **Category** leak
**Problem** Single-fragment messages are re-delivered, zombies exhaust the quota, and purge is never called. **How to trigger** Resend one fragment of each of 16 completed messages. **Proposed fix** Keep a recent-completed ring and purge in reassemble.

### 167. InterestManager age map grows without bound
**Location** `Engine/Network/InterestManager.cpp:30` · **Area** Network · **Category** leak
**Problem** `std::map` operator[] inserts per pair and nothing is ever removed. **How to trigger** Many short-lived projectiles. **Proposed fix** Add removeEntity/removeClient and use find in the read path.

### 168. InterestManager NaN scores make `std::sort` UB
**Location** `Engine/Network/InterestManager.cpp:28` · **Area** Network · **Category** NaN/precision
**Problem** maxRadius 0 gives 0/0. **How to trigger** maxRadius=0 with an entity at the observer position. **Proposed fix** Guard the radius and sanitize scores.

### 169. Snapshot baseline lookup is O(N·M)
**Location** `Engine/Network/SnapshotDeltaCompressor.cpp:161` · **Area** Network · **Category** perf
**Problem** Linear baseline scan per entity. **How to trigger** 1000 entities × 32 clients. **Proposed fix** Use a uuid map or a sorted merge.

### 170. Misprediction check is O(N·M)
**Location** `Engine/Network/ClientPredictionEngine.cpp:76` · **Area** Network · **Category** perf
**Problem** Nested body scan per reconcile. **How to trigger** 500-body snapshots. **Proposed fix** Use a sorted merge or hash.

### 171. Prediction ring reallocates snapshot vectors per tick
**Location** `Engine/Network/ClientPredictionEngine.cpp:16` (also :125) · **Area** Network · **Category** perf
**Problem** A temporary record is copy-constructed and move-assigned, freeing slot capacity. **How to trigger** Prediction at 60 Hz. **Proposed fix** Assign in place and add an out-param `captureState`.

### 172. Correction replaces the visual error offset (pop)
**Location** `Engine/Network/ClientPredictionEngine.cpp:105` · **Area** Network · **Category** timestep
**Problem** The residual offset is overwritten instead of accumulated. **How to trigger** Two corrections 50 ms apart. **Proposed fix** Add `(oldPos − newPos)` after resim.

### 173. `writeQuantizedFloat` NaN/64-bit UB
**Location** `Engine/Network/NetworkBitStream.cpp:77` · **Area** Network · **Category** NaN/precision
**Problem** NaN→uint64 cast, 2^64 overflow, and `clamp` with min>max are UB. **How to trigger** Quantize a NaN position. **Proposed fix** Sanitize input, clamp in double, and assert the range.

### 174. Bitstream is bit-at-a-time
**Location** `Engine/Network/NetworkBitStream.cpp:27` · **Area** Network · **Category** perf
**Problem** A per-bit loop and a per-byte Result on the packet hot path. **How to trigger** Full-MTU snapshots to many clients. **Proposed fix** Use a 64-bit accumulator with memcpy fast paths.

### 175. Auth requests replayable within cookie lifetime
**Location** `Engine/Network/NetworkSessionGuard.cpp:172` · **Area** Network · **Category** security
**Problem** No consumed-cookie record, so every replay creates a session. **How to trigger** Resend one request 1000× within 10 s. **Proposed fix** Track consumed `(endpoint, serverNonce)` pairs.

### 176. Rate limiter: t=0 sentinel and backwards clock
**Location** `Engine/Network/NetworkSessionGuard.cpp:269` · **Area** Network · **Category** timestep
**Problem** `<= 0` is used as "uninitialised", and backwards time starves refill. **How to trigger** Call at t=0 repeatedly. **Proposed fix** Use a bool init flag and resync on negative elapsed.

### 177. Hierarchy panel allocates per node per frame
**Location** `Editor/Panels/HierarchyPanel.cpp:165` · **Area** Editor · **Category** perf
**Problem** A `getChildren()` vector per node, a full root scan, and filter lowercasing. **How to trigger** A large scene with a filter typed. **Proposed fix** Iterate children by reference and cache roots and the filter.

### 178. New Scene during Play is discarded on Stop
**Location** `Editor/EditorLayerSceneOps.cpp:188` · **Area** Editor · **Category** lifetime / data loss
**Problem** `newScene` does not stop the session (unlike openScene) and has no dirty prompt. **How to trigger** Play, Ctrl+N, edit, Stop. **Proposed fix** Call onStop first and prompt when dirty.

### 179. CreateEntityCommand redo restores stale snapshot
**Location** `Editor/Commands/EntityCommands.cpp:47` · **Area** Editor · **Category** data loss
**Problem** The snapshot is taken only at construction, so non-command edits are lost on undo then redo. **How to trigger** Create, rename, undo, redo. **Proposed fix** Re-serialize in undo before destroying.

### 180. Script wizard overwrites existing files, accepts path names
**Location** `Editor/Scripting/ScriptWizardModal.cpp:135` · **Area** Editor · **Category** data loss
**Problem** ofstream truncates, with no identifier validation. **How to trigger** Create a script named like an existing one. **Proposed fix** Check for existence and validate the identifier.

### 181. `UICanvas::getCanvasScale` NaN for zero-size screen
**Location** `Engine/UI/UICanvas.cpp:90` · **Area** UI · **Category** NaN/precision
**Problem** `0·(−inf)` gives NaN when matchFactor is 0 or 1. **How to trigger** Minimized window. **Proposed fix** Return 1 (or the last valid value) for a zero size.

### 182. CLI project+scene opens project twice, drops scene
**Location** `Editor/EditorMain.cpp:82` · **Area** Editor · **Category** lifetime
**Problem** `onAttach` re-opens the project, which reloads the DLL and replaces the CLI scene. **How to trigger** `Editor.exe Project.dfproj Scenes/Level2.scene`. **Proposed fix** Skip the re-open when already loaded, or defer the CLI opens until after pushLayer.

---

## Coverage

Raw per-area counts from the sweep and skeptic phases, before cross-area dedup. 208 confirmed findings became 182 entries after merging 26 duplicates.

| Area | Candidates | Confirmed | Refuted | Uncertain |
|---|---|---|---|---|
| RHI | 18 | 4 | 12 | 2 |
| Renderer core | 17 | 10 | 7 | 0 |
| Render passes | 19 | 17 | 2 | 0 |
| Shaders | 19 | 17 | 1 | 1 |
| Assets | 21 | 19 | 2 | 0 |
| Physics | 25 | 24 | 1 | 0 |
| ECS / scene | 19 | 19 | 0 | 0 |
| Audio | 14 | 14 | 0 | 0 |
| Input / platform | 15 | 14 | 0 | 1 |
| Runtime / scripting | 20 | 18 | 2 | 0 |
| Memory | 11 | 5 | 6 | 0 |
| Threading | 11 | 6 | 5 | 0 |
| Network | 20 | 18 | 2 | 0 |
| Editor / UI | 23 | 23 | 0 | 0 |
| **Total** | **252** | **208** | **40** | **4** |

Entries per severity after dedup: Critical 3, High 28, Medium 64, Low 87.

Notes:
- The Network module and parts of the animation and UI code are currently used only by tests, benchmarks and templates. Their severities reflect that.
- Uncertain findings (4) were left out.
