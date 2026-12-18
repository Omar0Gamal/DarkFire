# DarkFire Engine — Code Style & Conventions

## 1. Toolchain & Platform
* **Platform:** Windows 10/11 x64 only.
* **Dialect:** C++20.
* **Compiler:** Visual Studio 2026 (`vs2026`, toolset `v145`) or Visual Studio 2022 (`vs2022`, toolset `v143`).
* **Warnings as Errors:** `/W4 /WX` on all first-party code. Third-party code compiles with `/W0`.

## 2. Formatting & Layout
* **Braces:** Allman style (opening brace on its own newline).
* **Indentation:** Tabs (width 4).
* **Pointer Alignment:** Left aligned (`T* p`, not `T *p` or `T*p`).
* **Line Length:** 120-column maximum.
* **Enforcement:** `.clang-format` (clang-format 21), run by `python Scripts/check_format.py` (`--fix` to apply) and in CI.
* **Function Size:** 120 lines at most, checked by clang-tidy (`readability-function-size`) through `python Scripts/check_function_size.py` in CI. Functions longer than that today are listed in `Scripts/function_size_baseline.txt`; a file may not gain one, and the list only shrinks.
* **Line Endings:** CRLF.
* **Encoding:** UTF-8 without BOM.

## 3. Naming Conventions
* **Member Variables:** Prefixed with `m_` (e.g. `m_name`, `m_capacity`).
* **Classes & Structs:** PascalCase (e.g. `FrameArena`, `VirtualFileSystem`).
* **Functions & Methods:** camelCase (e.g. `getElapsedSeconds()`, `isOk()`).
* **Constants & Enums:** UPPER_SNAKE_CASE or PascalCase for strongly-typed enum values.
* **Namespaces:** Everything lives under `df`. Core types (`df::Scene`, `df::Result`, `df::Log`) sit directly in `df`; each module has a lowercase namespace inside it: `df::rhi`, `df::renderer`, `df::physics`, `df::audio`, `df::net`, `df::platform`, `df::runtime`, `df::ui`, `df::editor`, `df::cook` (the asset cooker). Game templates use their own namespace.
* **Enforcement:** `.clang-tidy` (`readability-identifier-naming`), run by `python Scripts/check_naming.py` and in CI on changed files. Exceptions: the exported C entry points `DF_*` and their `PFN_DF_*` typedefs (looked up by name), ImGui backend functions, and the HLSL mirror types in `Engine/Shaders/Shared/Bindings.h`. Acronyms keep their capitals (`getHDRTexture`, `aabbOverlap`).
* **Types:** Row vectors, row-major matrices, left-handed coordinate system (+Y up, +Z forward, +X right).

## 4. Architecture & Error Handling
* **No C++ Exceptions:** Use `df::Result<T, E>` for fallible operations.
* **Assertions:**
  * `DF_ASSERT(expr, msg)` for invariant checking in Debug builds.
  * `DF_VERIFY(expr, msg)` for recoverable checks (logs error in Release, breaks in Debug).
* **Memory & Ownership:**
  * Default ownership is `std::unique_ptr` or value types.
  * No owning raw pointers.
  * No `std::shared_ptr` for entities or gameplay assets.
  * Per-frame scratch memory uses `df::FrameArena` (16 MB monotonic buffer).
* **Global State:** Process-wide `get()` singletons are limited to services there is one of per process:
  * `df::Log`.
  * `df::MemorySystem`: the global `operator new` / `operator delete` hooks record into it.
  * `df::ComponentRegistry` and `df::ScriptRegistry`: component and script types register themselves during static initialisation.
  * `df::AssetManager`: the asset database of the open project.
  * `df::EngineContext`: the core services (VFS, thread pool, frame arenas, memory system) shared with game modules across the DLL boundary.
  * `df::runtime::Application` and the editor's `DockLayout`.

  New code takes its dependencies as constructor or function parameters instead of adding another `get()`.
* **Strings & Paths:**
  * UTF-8 `std::string` and `std::string_view` everywhere internally.
  * `std::filesystem::path` for filesystem operations. Convert to `std::wstring` only at the immediate Win32 / DirectX API boundary.
