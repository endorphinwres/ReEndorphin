# ReEndorphin

**ReEndo** is a drop-in 32-bit native **Vulkan viewport renderer** and **in-memory performance patch** (`opengl32.dll`) for **NaturalMotion Endorphin Learning Edition 2.7.1 (build 7332)** on modern Windows.

It leaves `endorphin.exe` completely untouched on disk — installing or uninstalling is as simple as copying or deleting a single `opengl32.dll` in Endorphin's `bin\` directory.

AI was used to make this as it would not be possible otherwise

---

## How to Download & Install

> [!IMPORTANT]
> **Do NOT click the green `<> Code` -> `Download ZIP` button!** That only downloads the raw source code and will not work. Use the download link below instead.

### 1. Download
- **Direct download (recommended):** [**Download ReEndorphin-Release.zip (Latest)**](https://github.com/endorphinwres/ReEndorphin/releases/latest/download/ReEndorphin-Release.zip)
- **Or via Releases:** Go to the [**Releases page**](https://github.com/endorphinwres/ReEndorphin/releases/latest), scroll down to **Assets**, and click **`ReEndorphin-Release.zip`**.

### 2. Extract the ZIP
- Right-click `ReEndorphin-Release.zip` and choose **Extract All...** (do **not** drag files straight from inside the unopened zip if you're unsure — extract it first).

### 3. Open your Endorphin `bin` folder
Find the folder that contains **`endorphin.exe`**:
- **Easiest way:** Right-click your Endorphin desktop or Start Menu shortcut and click **Open file location**.
- **Default location:**
  ```text
  C:\Program Files (x86)\NaturalMotion\endorphin Learning Edition 2.7.1\bin\
  ```

### 4. Copy the files into `bin`
Copy **all 4 extracted files** directly into the **`bin`** folder, right next to **`endorphin.exe`** (not the outer folder):
- `opengl32.dll`
- `ReEndo_GettingStarted.html`
- `ReEndo_Logo.png`
- `ReEndo.ico`

### 5. Launch Endorphin
- Open Endorphin normally — you're done! Future updates will automatically notify and update themselves when you open Endorphin.
- **To uninstall:** Simply delete those 4 files from your `bin` folder. `endorphin.exe` is never modified on disk.

---

## What ReEndo Fixes

### 1. Native Vulkan 1.1+ Viewport Renderer (`vk_backend.cpp`, `gl_frontend.cpp`)
Replaces legacy fixed-function OpenGL 1.1 viewport rendering with a native 32-bit Vulkan backend loaded dynamically from `vulkan-1.dll`:
- **GPU-resident display-list baking**: Static geometry display lists are baked directly into `DEVICE_LOCAL` VRAM slabs (`32 × 1,048,576` vertices) with a free-list allocator and deferred frame-safe reclamation — keeping 32-bit process virtual address space free on huge scenes.
- **Batched per-frame VRAM uploads**: Display-list compilations during scene load and simulation start accumulate into per-frame persistently-mapped 16 MB staging buffers and submit in a single batch before draw commands (eliminating per-list `vkQueueWaitIdle` hitches).
- **Mid-frame render-pass flushing**: Automatically preserves color and `D32_SFLOAT` depth attachments across dynamic vertex/UBO flushes so massive scenes never drop objects.
- **Full Endorphin feature parity**:
  - `GL_ARB_imaging` (`glBlendColor`) for **Fluid Objects** rendering without missing body parts or depth clipping.
  - Exact CPU `GL_SELECT` picking (with 12-triangle AABB fast path for >20k-vertex meshes).
  - Cached GDI bitmap font atlas for `wglUseFontBitmapsA/W` viewport HUD overlays.
  - Non-blocking presentation (`VK_PRESENT_MODE_IMMEDIATE_KHR` / `MAILBOX_KHR`) and zero-stall `glFinish()`.
  - Disables broken third-party implicit Vulkan layers (`VK_LOADER_LAYERS_DISABLE=~implicit~`) for fast initialization.

### 2. In-Memory Endorphin 2.7.1.7332 Runtime Optimizations (`runtime_opts.h`)
Strictly gated by PE signature + prologue verification so hooks only activate on Endorphin `2.7.1.7332` (never touches licensing or registration checks):
- **Eliminates ~20-second startup freeze**: Skips the dead 2007 synchronous port-80 HTTP update check (`FUN_00461c70`) that blocks the UI thread until socket timeout.
- **Eliminates 60–100+ second freezes on scene load and add/remove objects**: Replaces $O(N^2)$ Win32 `CTreeCtrl` sibling scans (`FUN_0045bd30`) and nested `GetItemText()` pruning (`FUN_0045c3e0`) with $O(1)$ / $O(N)$ hash-table lookups & pruning wrapped in `WM_SETREDRAW(FALSE/TRUE)` during tree refreshes (`FUN_00446710`, `FUN_0045d240`).
- **Prevents simulation thread priority starvation**: Stops `SetThreadPriority` from demoting foreground simulation ticker threads to `BELOW_NORMAL (-1)` and background simulation threads to `LOWEST (-2)`.
- **Low-Fragmentation Heap (LFH)**: Enables Windows LFH on process heaps.

### 3. Quality-of-Life: Multi-Level Undo/Redo & Clean Rolling Backups (`qol_hooks.h`)
Fixes Endorphin's notoriously limited single-step undo and broken crash-time `.els_backup.ens` saves:
- **True Multi-Level Undo / Redo (`Ctrl+Z` / `Ctrl+Y`, default 30 steps)**:
  - Fixes Endorphin's built-in `UndoManager` coalesce-stuck-at-2 bug (`FUN_00666210`) that silently overwrote the top undo slot.
  - Stops pure timeline scrubbing/seeking (`FUN_004f4810`–`004f4ab0`) from wiping the undo stack.
  - Adds a transparent hybrid snapshot stack (`%TEMP%\ReEndo_Undo_<pid>\`) whenever scene-mutating edits (adding/deleting objects, viewport gizmo drags, poses, constraints) wipe Endorphin's native undo history — preserving your scene path, dirty flag, and full `Ctrl+Z` / `Ctrl+Y` menu & toolbar state.
- **Clean Rolling Backups (`ReEndo_Backups\`)**:
  - Endorphin only writes a backup *after* crashing (serializing corrupted mid-simulation state into `*.els_backup.ens`).
  - ReEndo automatically saves **clean, hash-deduplicated `.els` backups** into `ReEndo_Backups\` next to your scene (or `%LOCALAPPDATA%\ReEndo\Backups\` for untitled scenes):
    - **Pre-simulation** right before clicking Simulate (while the scene is still 100% clean)
    - **Pre-save** before overwriting an existing `.els` file on disk
    - **Periodic autosave** every 3 minutes while idle with unsaved changes
  - Automatically prunes old backups beyond `ENDORPHIN_MAX_BACKUPS` (default 10 per scene).
  - Patches Endorphin's built-in crash-save extension from `_backup.ens` to `_crash.els` and logs fatal crash addresses/stacks to `endorphin_crash.log`.

### 4. Automatic Karma Physics Collision & Fast Large-Model Imports (`mesh_collision.h`, `mesh_fast_opt.h`)
Gives imported `.obj` 3D models (`NMData::GraphicData` / `Geometry::MeshType`) fast loading, smooth viewport display, and real triangle-accurate static collision inside Endorphin's MathEngine Karma physics engine:
- **Fast zero-allocation Wavefront `.obj` importer (`mesh_fast_opt.h`)**: Hooks `OBJIO::loadGeometryFromFile` (`0x005746E0`) and `OBJIO::parseObjStream` (`0x00573EB0`) to read `.obj` files in a single sequential pass with a locale-independent ASCII parser and exact-size single allocations (parsing a 28.2 MB / 575k-triangle `.obj` in ~235 ms instead of multi-second `std::stringstream` parsing).
- **Direct-to-VRAM mesh display-list baking**: Hooks `Primitives::Mesh::draw` (`0x0053E2E0`) to stream triangles straight from `Geometry::MeshType` into GPU `DEVICE_LOCAL` VRAM in 12.5 MB chunks — bypassing millions of immediate-mode OpenGL calls and avoiding 32-bit VA spikes.
- **Zero-copy Karma `McdTriangleList` integration**: Hooks `World::incarnate` (`0x00596f00`) and `MainPhysicsAdapter::shutdown` (`0x006488a0`) to inject a Karma `McdTriangleList` static collider for every imported `.obj` mesh in the scene (skipping meshes inside dynamic rigged `MetaBodyData` limbs).
- **Compact cached BVH & branch-and-bound queries**: Uses a 52-byte `ColTriangle` layout, caches built BVHs across repeated simulations (0 ms rebuild when the mesh hasn't moved), performs near-child-first branch-and-bound sphere queries, applies quantized vertex welding & outward-normal/concave-edge conditioning, and adapts narrowphase triangle caps for ultra-dense meshes (`>50k` triangles).
- **Materials & opt-out**: Automatically uses Endorphin's scene `"default"` friction material (matching native ground/boxes). Prefix a mesh name with `mat_<MaterialName>_` (e.g. `mat_Wood_Table`) to bind any scene material, or `nocol_` (e.g. `nocol_Crowd`) to skip collision on decorative background meshes.

### 5. AVX2+FMA3 Multi-Core Karma Physics Solver Acceleration (`karma_solver_opt.h`, `karma_solver_avx2.cpp`)
Speeds up heavy multi-body collision islands (where characters + props merge into one huge constraint matrix):
- **Vtable hooks on `keaMatrix_pcSparse_SSE`** (`factorize` at `0x00801C70`, `solveUnit` at `0x00801840`): Replaces 2002 SSE1 / x87 single-threaded sparse Cholesky factorization and multi-RHS triangular solves with zero-spill 256-bit **AVX2+FMA3** Structure-of-Arrays (SoA) kernels (with automatic SSE2 fallback on older CPUs).
- **Multi-core giant-island parallelization**: Splits large single-island factorize panels and `solveUnit` RHS strips across up to 6 CPU cores via a lock-free warm-spinning thread pool (`KarmaThreadPool`), keeping exact FP32 physics accuracy (`maxDiff = 0.0`).

---

## Building

### Requirements
- Windows 10/11 with a Vulkan 1.1+ capable GPU driver (`vulkan-1.dll`).
- Visual Studio (2019 / 2022 / 2026) with **Desktop development with C++** (32-bit x86 MSVC tools).
- No external Vulkan SDK download required — minimal Khronos Apache-2.0 Vulkan headers are bundled under `third_party/vulkan/include` (and `%VULKAN_SDK%\Include` is automatically used if present).

### Build & Test
```bat
:: Build opengl32.dll into build\opengl32.dll
build.bat

:: Build opengl32.dll and run all verification & benchmark suites
build.bat test
```

---

## Environment Variables

| Variable | Effect |
|---|---|
| `ENDORPHIN_NO_OPTS=1` | Disables performance hooks (Vulkan viewport + QoL still active). |
| `ENDORPHIN_NO_QOL=1` | Disables multi-level Undo/Redo, rolling backups, and crash logger. |
| `ENDORPHIN_NO_MESH_COLLISION=1` | Disables automatic Karma `McdTriangleList` collision on imported `.obj` models. |
| `ENDORPHIN_NO_FAST_MESH=1` | Disables fast `.obj` parsing and direct-to-VRAM `Primitives::Mesh::draw` baking. |
| `ENDORPHIN_NO_MESH_SCALE_PROP=1` | Disables exposing `Scale` / `Scale X` / `Scale Y` / `Scale Z` in the Property Editor for imported `.obj` models. |
| `ENDORPHIN_NO_MOVIE_RES=1` | Disables H.264 `.mp4` export, the resolution selector, and offscreen high-res rendering in Export Movie. |
| `ENDORPHIN_NO_KARMA_OPT=1` | Disables AVX2+FMA3 / SoA Karma physics sparse Cholesky solver acceleration (`factorize` + `solveUnit`). |
| `ENDORPHIN_NO_KARMA_MT=1` | Keeps AVX2+FMA3 Karma solver enabled but disables multi-core giant-island thread-pool splitting. |
| `ENDORPHIN_NO_CUSTOM_SPLASH=1` | Disables the custom ReEndorphin Getting Started dialog override. |
| `ENDORPHIN_NO_DISCORD=1` | Disables Discord Rich Presence ("Playing Endorphin" + ReEndorphin logo). |
| `ENDORPHIN_NO_AUTO_UPDATE=1` | Disables automatic GitHub Releases update check on startup. |
| `ENDORPHIN_NO_DOCK_FIX=1` | Disables the DWM layered-overlay fix for MFC80 docking-pane drag artifacts on multi-monitor setups. |
| `ENDORPHIN_UNDO_LEVELS` | Max snapshot Undo levels (default `30`, range `1`–`200`). |
| `ENDORPHIN_AUTOSAVE_SEC` | Clean idle autosave interval in seconds (default `180`, `0` disables). |
| `ENDORPHIN_MAX_BACKUPS` | Rolling clean `.els` backups kept per scene (default `10`, `0` disables). |
| `ENDORPHIN_PROFILE=1` | Enables the read-only sampling profiler (`endorphin_profile.log` next to `opengl32.dll`). |
| `VK_LOADER_LAYERS_DISABLE` | Defaults to `~implicit~` if unset to avoid slow/broken overlay layers. |

Diagnostic counters are written next to `opengl32.dll` as `endorphin_vk_diag.log`, `endorphin_opts_diag.log`, and (if a fatal crash occurs) `endorphin_crash.log`.

---

## Repository Layout

```text
├── assets/
│   ├── ReEndo_GettingStarted.html # Custom runtime Getting Started dialog HTML
│   ├── ReEndo_Logo.png            # ReEndorphin logo asset
│   └── ReEndo.ico                 # Multi-resolution 32-bit RGBA window/taskbar icon
├── build.bat                 # MSVC x86 build & test script
├── shaders/
│   ├── viewport.vert         # GLSL 450 vertex shader
│   └── viewport.frag         # GLSL 450 fragment shader
├── src/
│   ├── gl_frontend.cpp       # OpenGL 1.1 + GL_ARB_imaging + WGL frontend & display-list baker
│   ├── vk_backend.h/.cpp     # Native Vulkan 1.1+ backend (VRAM slabs, batched uploads, mid-frame flush)
│   ├── runtime_opts.h        # Endorphin 2.7.1.7332 in-memory performance hooks
│   ├── qol_hooks.h           # Multi-level Undo/Redo, clean rolling backups & crash logger
│   ├── mesh_collision.h      # BVH-backed Karma McdTriangleList collision for imported 3D models
│   ├── mesh_fast_opt.h       # Fast Wavefront .obj importer & direct-to-VRAM Mesh::draw hook
│   ├── mesh_scale_prop.h     # Exposes Scale X/Y/Z in Property Editor for imported .obj models
│   ├── movie_res_hook.h      # Export Movie resolution selector & native H.264 MP4 export hook
│   ├── mp4_writer.h          # Windows Media Foundation H.264 MP4 encoder
│   ├── karma_solver_opt.h    # Karma keaMatrix_pcSparse_SSE vtable hooks, thread pool & SSE2 fallback
│   ├── karma_solver_avx2.cpp # Zero-spill 256-bit AVX2+FMA3 sparse Cholesky & SoA triangular solver
│   ├── getting_started_hook.h # Runtime Getting Started dialog HTML/logo/link override
│   ├── discord_rpc.h         # Dependency-free Discord Rich Presence over local IPC pipe
│   ├── auto_updater.h        # Background GitHub Releases update checker & one-click updater
│   ├── dock_drag_fix.h       # Multi-monitor DWM layered-overlay fix for MFC80 docking drag artifacts
│   ├── profiler.h            # Opt-in read-only sampling profiler
│   ├── opengl32.def          # 123 Win32 OpenGL/WGL exports
│   └── viewport_*_spv.h      # Precompiled SPIR-V shader bytecode headers
├── tests/
│   ├── test_endorphin_vk.c   # Core GL/WGL, GL_ARB_imaging, depth/blend, fonts, GL_SELECT
│   ├── test_fixes.c          # Nested display lists & 3,000-draw UBO deduplication
│   ├── test_large_scene.c    # 600k-vert VRAM baking, mid-frame flush, VRAM reuse, AABB picking
│   ├── test_tree_opts.cpp    # Win32 SysTreeView32 O(1)/O(N) lookup & prune verification
│   ├── test_qol.cpp          # Multi-level Undo/Redo, rolling backups & pruning verification
│   ├── test_mesh_collision.cpp # 20k-triangle BVH exactness, ABI & speed benchmark
│   ├── test_fast_obj.cpp       # Fast Wavefront .obj parser correctness & throughput benchmark
│   ├── test_mp4_export.cpp     # Windows Media Foundation H.264 MP4 encode/decode round-trip test
│   ├── test_karma_solver.cpp   # Karma sparse Cholesky accuracy, AVX2/SSE2 & multi-thread verification
│   └── bench_vram_dl.c       # 700k verts/frame VRAM display-list benchmark
└── third_party/vulkan/       # Khronos Vulkan C headers (Apache-2.0)
```

---

## License

ReEndo source code is released under the [MIT License](LICENSE). Bundled Khronos Vulkan headers under `third_party/vulkan/` are licensed under Apache-2.0. This repository contains **no** NaturalMotion / Endorphin proprietary binaries or assets.
