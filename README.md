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

## What ReEndorphin Adds & Fixes

### Performance & Engine
- **Native Vulkan Viewport:** Replaces Endorphin's old 2007 OpenGL renderer with a native 32-bit Vulkan backend (`vulkan-1.dll`) with GPU VRAM display-list caching and batched draws so bigger scenes run smooth (including swapchain-free support for Intel integrated GPUs).
- **4096×4096 Soft Shadows & Vulkan SSAO:** Optional real-time overhead soft shadows and toggleable 2-pass bilateral-blurred Ambient Occlusion with adjustable strength.
- **Multi-Threaded AVX2 Physics Solver:** Accelerates Endorphin's Karma sparse Cholesky solver across multiple CPU cores using AVX2+FMA3 (with automatic SSE2 fallback).
- **Karma Memory / OOM Crash Guard:** Dynamically spills and guards Karma's fixed memory pools to prevent out-of-memory crashes in heavy scenes with lots of characters and props.
- **Fast Startup & Scene Tree Lag Fix:** Skips the dead 2007 ~20-second startup update check and fixes the scene tree / UI lag when working with lots of props, characters, and events.
- **60 FPS & Thread Priority Boost:** Smoother 60 FPS viewport/playback timing and optimised simulation thread priority on modern Windows.
- **Way Faster `.obj` Loading & Scene Save/Load:** Single-pass `.obj` parser, direct-to-VRAM mesh baking, and fast external/packed mesh saving.

### 3D Props, Characters & Collision
- **Real 3D Mesh Collision for `.obj` Models:** Imported graphical `.obj` models get BVH-accelerated Karma triangle collision so characters and props physically collide with custom 3D objects (with `mat_<Material>_` and `nocol_` naming support).
- **Custom Object Colours & Opacity:** Recolour individual props, meshes, or whole characters and adjust transparency directly in the Property Editor.
- **Mesh Scale & Uniform Scale Controls:** Resize imported `.obj` models directly inside the Property Editor.
- **Copy/Paste Character + Timeline & Save Character (`.elc`):** Duplicate characters along with their timeline events losslessly, save custom characters, and merge scenes into a single character.
- **Environment Tools:** Fixes stock Endorphin bugs where custom graphical models failed to save or reload properly, plus Environment Transform Reset and a Split Box Mass Object tool.

### Camera & High-Res Exporting
- **Camera Keyframe System:** Animate smooth camera movements right inside Endorphin with keyframed positions, rotations, **Camera Roll**, **Ctrl+Scroll FOV**, **WASD Free Cam**, and **Impact Shake**.
- **High-Res MP4 Movie Export:** Export hardware-accelerated H.264 `.mp4` videos (1080p, 1440p, 4K, or custom resolutions) with **Slow-Mo MP4 Ramp** and a **Batch MP4 Render Queue**.

### UI, Stability & Quality of Life
- **Full Dark Slate Theme & Hex Colour Picker:** Dark theme across Endorphin's dialogs, Display Options, Keyboard Options, and Colour Picker — including a live two-way **`Hex:`** (`#RRGGBB`) input box.
- **Custom Endorphin File Picker (Open & Save As):** Themed file browser with instant search filtering, clickable **Name / Size / Date Modified** sorting, and **Default Folders** (Scenes, Characters, Poses, Environments) under `Options`.
- **Multi-Level Undo / Redo (`Ctrl+Z` / `Ctrl+Y`):** Fixes Endorphin's single-step undo limit, stops timeline scrubbing from wiping undo history, and adds a hybrid snapshot undo stack.
- **Reliable Pre-Sim Crash Recovery:** Silently captures a clean pre-simulation snapshot in `%TEMP%` before every simulation (cleaned up automatically on exit) so if Endorphin ever crashes, Crash Recovery can save an uncorrupted `.els` backup wherever you choose without cluttering your scene folders.
- **Windows 10/11 Docking Fix:** Fixes broken window docking overlays and dragging artifacts on modern Windows and multi-monitor setups.

### Extras
- **Built-In Auto-Updater:** Checks GitHub Releases on launch and updates ReEndorphin with one click.
- **Discord Rich Presence:** Shows your ReEndorphin session on Discord.
- **Crash Diagnostics Logger:** Writes module-resolved crash details to `endorphin_crash.log` if a fatal crash occurs.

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
