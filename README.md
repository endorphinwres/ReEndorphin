# ReEndo

**ReEndo** is a drop-in 32-bit native **Vulkan viewport renderer** and **in-memory performance patch** (`opengl32.dll`) for **NaturalMotion Endorphin Learning Edition 2.7.1 (build 7332)** on modern Windows.

It leaves `endorphin.exe` completely untouched on disk — installing or uninstalling is as simple as copying or deleting a single `opengl32.dll` in Endorphin's `bin\` directory.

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

---

## Installation

1. Build `opengl32.dll` (see [Building](#building)) or grab a compiled release.
2. Copy `opengl32.dll` into your Endorphin `bin\` folder (next to `endorphin.exe`).
3. Launch Endorphin normally.

To uninstall, simply delete `opengl32.dll` from the `bin\` folder.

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
| `ENDORPHIN_NO_OPTS=1` | Disables in-memory `endorphin.exe` runtime hooks (Vulkan viewport only). |
| `ENDORPHIN_PROFILE=1` | Enables the read-only sampling profiler (`endorphin_profile.log` next to `opengl32.dll`). |
| `VK_LOADER_LAYERS_DISABLE` | Defaults to `~implicit~` if unset to avoid slow/broken overlay layers. |

Diagnostic counters are written next to `opengl32.dll` as `endorphin_vk_diag.log` and `endorphin_opts_diag.log`.

---

## Repository Layout

```text
├── build.bat                 # MSVC x86 build & test script
├── shaders/
│   ├── viewport.vert         # GLSL 450 vertex shader
│   └── viewport.frag         # GLSL 450 fragment shader
├── src/
│   ├── gl_frontend.cpp       # OpenGL 1.1 + GL_ARB_imaging + WGL frontend & display-list baker
│   ├── vk_backend.h/.cpp     # Native Vulkan 1.1+ backend (VRAM slabs, batched uploads, mid-frame flush)
│   ├── runtime_opts.h        # Endorphin 2.7.1.7332 in-memory performance hooks
│   ├── profiler.h            # Opt-in read-only sampling profiler
│   ├── opengl32.def          # 123 Win32 OpenGL/WGL exports
│   └── viewport_*_spv.h      # Precompiled SPIR-V shader bytecode headers
├── tests/
│   ├── test_endorphin_vk.c   # Core GL/WGL, GL_ARB_imaging, depth/blend, fonts, GL_SELECT
│   ├── test_fixes.c          # Nested display lists & 3,000-draw UBO deduplication
│   ├── test_large_scene.c    # 600k-vert VRAM baking, mid-frame flush, VRAM reuse, AABB picking
│   ├── test_tree_opts.cpp    # Win32 SysTreeView32 O(1)/O(N) lookup & prune verification
│   └── bench_vram_dl.c       # 700k verts/frame VRAM display-list benchmark
└── third_party/vulkan/       # Khronos Vulkan C headers (Apache-2.0)
```

---

## License

ReEndo source code is released under the [MIT License](LICENSE). Bundled Khronos Vulkan headers under `third_party/vulkan/` are licensed under Apache-2.0. This repository contains **no** NaturalMotion / Endorphin proprietary binaries or assets.
