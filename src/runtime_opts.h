#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include "qol_hooks.h"
#include "mesh_collision.h"
#include "mesh_fast_opt.h"
#include "object_color_hook.h"
#include "mesh_scale_prop.h"
#include "movie_res_hook.h"
#include "karma_solver_opt.h"
#include "getting_started_hook.h"
#include "discord_rpc.h"
#include "auto_updater.h"
#include "dock_drag_fix.h"
#include "env_graphics_hook.h"
#include "merge_character_hook.h"
#include "default_folders_hook.h"
#include "char_clipboard_hook.h"
#include "save_character_hook.h"
#include "batch_render_queue.h"
#include "shatter_tool.h"
#include "camera_keyframes.h"

namespace EndorphinOpts {

struct OptStats {
    bool active = false;
    bool updateHooked = false;
    bool treeHooksActive = false;
    bool prioHooked = false;
    bool fps60Hooked = false;
    uint32_t lfhHeapsEnabled = 0;
    uint32_t appConfigsRepaired = 0;
    volatile LONG updateCheckSkipped = 0;
    volatile LONG simPrioBoosted = 0;
    volatile LONG treeRefreshes = 0;
    volatile LONG treePrunesFast = 0;
    volatile LONG treePrunedItems = 0;
    volatile LONG treeLookupsCached = 0;
    volatile LONG treeLookupsDirect = 0;
    volatile LONG treeCachePopulates = 0;
    volatile LONG treeInsertsTracked = 0;
};

static OptStats g_stats;
static HMODULE  g_selfDll = nullptr;

// ---- Endorphin 2.7.1.7332 (PE TimeDateStamp 0x475FEDD8) verified addresses ----
static constexpr uintptr_t kExeExpectedBase   = 0x00400000;
static constexpr uint32_t  kExeTimeDateStamp  = 0x475FEDD8u;
static constexpr uint32_t  kExeSizeOfImage    = 0x009DC000u;
static constexpr uint32_t  kExeEntryPoint     = 0x002A7240u;

static constexpr uintptr_t kAddrUpdateCheck      = 0x00461C70; // __thiscall void (void*, uint32_t) [RET 4]
static constexpr uintptr_t kAddrTreeFindChild    = 0x0045BD30; // __thiscall HTREEITEM (CTreeCtrl*, HTREEITEM, const msvc8_str*) [RET 8]
static constexpr uintptr_t kAddrTreePrune        = 0x0045C3E0; // __thiscall void (CTreeCtrl*, HTREEITEM, void* objNode) [RET 8]
static constexpr uintptr_t kAddrTreeFindOrInsert = 0x0045C8C0; // __thiscall HTREEITEM (CTreeCtrl*, void*, int, int, HTREEITEM, HTREEITEM) [RET 0x14]
static constexpr uintptr_t kAddrTreeRefreshAll   = 0x00446710; // __thiscall void (void* viewObj) [RET]
static constexpr uintptr_t kAddrTreeRefreshSub   = 0x0045D240; // __thiscall void (CTreeCtrl*, void* objNode, HTREEITEM parent) [RET 8]

static constexpr uintptr_t kAddrSubPruneRoot     = 0x004447A0; // __thiscall void (void* viewObj)
static constexpr uintptr_t kAddrSubEnsureWorld   = 0x00444490; // __thiscall void (void* viewObj)
static constexpr uintptr_t kAddrSubAddCameras    = 0x00445D80; // __thiscall void (void* viewObj)
static constexpr uintptr_t kAddrSubAddChars      = 0x00445EA0; // __thiscall void (void* viewObj)
static constexpr uintptr_t kAddrSubPostPass      = 0x004444B0; // __thiscall void (void* viewObj)
static constexpr uintptr_t kAddrSubExpandSelect  = 0x004447E0; // __thiscall void (void* viewObj)

static constexpr uintptr_t kAddrGetNodeDispName  = 0x00584A10; // __thiscall const msvc8_str* (void* objNode)
static constexpr uintptr_t kIatMsvc8StringCStr   = 0x00924FF0; // msvcp80!std::string::c_str() (__thiscall)
static constexpr uintptr_t kIatSetThreadPriority = 0x00924288; // kernel32!SetThreadPriority

// Viewport & RuntimeEngine 60 FPS hooks (default Endorphin caps viewport at 30fps / 33ms)
static constexpr uintptr_t kAddrVpStartRenderTimer = 0x00537380; // __thiscall void (Viewport*, uint32_t periodMs) [RET 4]
static constexpr uintptr_t kAddrRtStartPlayback    = 0x00472650; // __thiscall void (RuntimeEngine*, uint32_t a, uint32_t b) [RET 8]
static constexpr uintptr_t kAddrRtStartSim         = 0x00474300; // __thiscall void (RuntimeEngine*, uint32_t a) [RET 4]

// ---- Trampoline allocator ----
static uint8_t* g_trampPage = nullptr;
static size_t   g_trampUsed = 0;

static uint8_t* allocTrampoline(size_t bytes) {
    if (!g_trampPage) {
        g_trampPage = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        g_trampUsed = 0;
    }
    if (!g_trampPage || g_trampUsed + bytes > 4096) return nullptr;
    uint8_t* p = g_trampPage + g_trampUsed;
    g_trampUsed = (g_trampUsed + bytes + 15) & ~size_t(15);
    return p;
}

static bool matchBytes(uintptr_t addr, const uint8_t* expected, size_t len) {
    return memcmp(reinterpret_cast<const void*>(addr), expected, len) == 0;
}

static bool writeJumpDetour(uintptr_t targetAddr, void* hookFn, size_t patchLen, void** outTrampoline) {
    if (patchLen < 5) return false;
    if (outTrampoline) {
        uint8_t* tramp = allocTrampoline(patchLen + 5);
        if (!tramp) return false;
        memcpy(tramp, reinterpret_cast<const void*>(targetAddr), patchLen);
        tramp[patchLen] = 0xE9; // JMP rel32
        int32_t backRel = static_cast<int32_t>((targetAddr + patchLen) - (reinterpret_cast<uintptr_t>(tramp) + patchLen + 5));
        memcpy(tramp + patchLen + 1, &backRel, 4);
        FlushInstructionCache(GetCurrentProcess(), tramp, patchLen + 5);
        *outTrampoline = tramp;
    }

    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(targetAddr), patchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    uint8_t* dst = reinterpret_cast<uint8_t*>(targetAddr);
    dst[0] = 0xE9; // JMP rel32
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(hookFn) - (targetAddr + 5));
    memcpy(dst + 1, &rel, 4);
    for (size_t i = 5; i < patchLen; ++i) dst[i] = 0x90; // NOP padding
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(targetAddr), patchLen, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), dst, patchLen);
    return true;
}

// ---- Helper calls into Endorphin's own ABI (zero std::string layout assumptions) ----
typedef const void* (__fastcall *FnGetNodeDispName)(void* node, void* edx);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* strObj, void* edx);
typedef void (__fastcall *FnViewStep)(void* viewObj, void* edx);
typedef HTREEITEM (__fastcall *FnTreeFindOrInsert)(void* treeCtrl, void* edx, void* node, int img, int selImg, HTREEITEM parent, HTREEITEM insertAfter);
typedef void (__fastcall *FnTreeRefreshSub)(void* treeCtrl, void* edx, void* node, HTREEITEM parent);
typedef BOOL (WINAPI *FnSetThreadPriority)(HANDLE hThread, int nPriority);
typedef void (__fastcall *FnVpStartRenderTimer)(void* self, void* edx, uint32_t periodMs);
typedef void (__fastcall *FnRtStartPlayback)(void* self, void* edx, uint32_t a, uint32_t b);
typedef void (__fastcall *FnRtStartSim)(void* self, void* edx, uint32_t a);

static FnTreeFindOrInsert   g_origTreeFindOrInsert   = nullptr;
static FnTreeRefreshSub     g_origTreeRefreshSub     = nullptr;
static FnSetThreadPriority  g_origSetThreadPriority  = nullptr;
static FnVpStartRenderTimer g_origVpStartRenderTimer = nullptr;
static FnRtStartPlayback    g_origRtStartPlayback    = nullptr;
static FnRtStartSim         g_origRtStartSim         = nullptr;

static inline const char* callMsvc8CStr(const void* strObj) {
    if (!strObj) return "";
    auto fn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StringCStr);
    if (!fn) return "";
    const char* s = fn(strObj, nullptr);
    return s ? s : "";
}

static inline const char* getObjectNodeName(void* objNode) {
    if (!objNode) return "";
    auto getDisp = reinterpret_cast<FnGetNodeDispName>(kAddrGetNodeDispName);
    const void* strObj = getDisp(objNode, nullptr);
    return callMsvc8CStr(strObj);
}

static inline const char* getTreeItemTextFast(HWND hwnd, HTREEITEM item, char* stackBuf, size_t stackCap, std::string& heapBuf) {
    stackBuf[0] = '\0';
    TVITEMA tvi = {};
    tvi.mask = TVIF_TEXT;
    tvi.hItem = item;
    tvi.pszText = stackBuf;
    tvi.cchTextMax = static_cast<int>(stackCap);
    if (!SendMessageA(hwnd, TVM_GETITEMA, 0, reinterpret_cast<LPARAM>(&tvi))) {
        return "";
    }
    size_t len = strlen(stackBuf);
    if (len + 1 < stackCap) {
        return stackBuf;
    }
    // Very long name fallback (>511 chars)
    heapBuf.resize(4096);
    heapBuf[0] = '\0';
    tvi.pszText = &heapBuf[0];
    tvi.cchTextMax = static_cast<int>(heapBuf.size());
    if (!SendMessageA(hwnd, TVM_GETITEMA, 0, reinterpret_cast<LPARAM>(&tvi))) {
        return "";
    }
    return heapBuf.c_str();
}

// ---- Scoped Tree Refresh Cache (main UI thread only) ----
static int  g_treeRefreshDepth = 0;
static HWND g_treeCacheHwnd = nullptr;
static bool g_treeCacheActive = false;
static bool g_treeRedrawSuppressed = false;
static std::unordered_map<HTREEITEM, std::unordered_map<std::string, HTREEITEM>> g_treeChildCache;

struct ScopedTreeRefresh {
    HWND hwnd;
    bool owner;

    explicit ScopedTreeRefresh(HWND h) : hwnd(h), owner(false) {
        if (g_treeRefreshDepth == 0 && hwnd && IsWindow(hwnd)) {
            owner = true;
            g_treeCacheHwnd = hwnd;
            g_treeChildCache.clear();
            g_treeCacheActive = true;
            g_treeRedrawSuppressed = true;
            SendMessageA(hwnd, WM_SETREDRAW, FALSE, 0);
            InterlockedIncrement(&g_stats.treeRefreshes);
        }
        g_treeRefreshDepth++;
    }

    ~ScopedTreeRefresh() {
        g_treeRefreshDepth--;
        if (owner) {
            g_treeCacheActive = false;
            g_treeChildCache.clear();
            g_treeCacheHwnd = nullptr;
            if (g_treeRedrawSuppressed && hwnd && IsWindow(hwnd)) {
                g_treeRedrawSuppressed = false;
                SendMessageA(hwnd, WM_SETREDRAW, TRUE, 0);
                RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
            }
        }
    }
};

// ---- Fix #1: Skip dead 2007 port-80 update check (~20s startup freeze) ----
static void __fastcall hook_UpdateCheck(void* /*self*/, void* /*edx*/, uint32_t /*arg1*/) {
    InterlockedIncrement(&g_stats.updateCheckSkipped);
}

// ---- Fix #3b: Unlock 60 FPS viewport & playback while keeping native 30Hz simulation speed ----
// Endorphin defaults both [Viewport + 0x370] (33ms) and [RuntimeEngine + 0x288] (30Hz) to 30 FPS.
// During playback & idle camera movement we run 60 FPS (16ms viewport + 60Hz RuntimeEngine playback).
// During live simulation we keep BOTH [Viewport + 0x370] = 33ms AND [RuntimeEngine + 0x288] = native (30Hz)
// so Karma physics simulation runs at 100% full speed with zero extra redraw overhead.
static void*   g_viewportObjPtr      = nullptr;
static void*   g_runtimeEngineObjPtr = nullptr;
static int32_t g_origSimDisplayFps   = 30;

static inline void syncViewportFpsMode() {
    if (!g_viewportObjPtr) return;
    bool isSim = g_runtimeEngineObjPtr &&
        (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(g_runtimeEngineObjPtr) + 0x291) != 0);
    auto* pInterval = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(g_viewportObjPtr) + 0x370);
    *pInterval = isSim ? 33u : 16u;
}

static void __fastcall hook_VpStartRenderTimer(void* self, void* edx, uint32_t periodMs) {
    if (self) g_viewportObjPtr = self;
    if (periodMs == 0 || periodMs > 16) periodMs = 16;
    if (self) {
        auto* pInterval = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(self) + 0x370);
        if (*pInterval == 0 || *pInterval > 16) *pInterval = 16;
    }
    if (g_origVpStartRenderTimer) g_origVpStartRenderTimer(self, edx, periodMs);
}

static void __fastcall hook_RtStartPlayback(void* self, void* edx, uint32_t a, uint32_t b) {
    if (self) {
        g_runtimeEngineObjPtr = self;
        auto* pFps = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(self) + 0x288);
        if (*pFps > 0 && *pFps < 60) g_origSimDisplayFps = *pFps;
        if (*pFps < 60) *pFps = 60;
    }
    if (g_viewportObjPtr) {
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(g_viewportObjPtr) + 0x370) = 16u;
    }
    if (g_origRtStartPlayback) g_origRtStartPlayback(self, edx, a, b);
}

static void __fastcall hook_RtStartSim(void* self, void* edx, uint32_t a) {
    if (self) {
        g_runtimeEngineObjPtr = self;
        auto* pFps = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(self) + 0x288);
        if (*pFps == 60 && g_origSimDisplayFps > 0 && g_origSimDisplayFps < 60) {
            *pFps = g_origSimDisplayFps;
        }
    }
    if (g_viewportObjPtr) {
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(g_viewportObjPtr) + 0x370) = 33u;
    }
    if (g_origRtStartSim) g_origRtStartSim(self, edx, a);
}

// ---- Fix #2A: O(1) CTreeCtrl child lookup by name (replaces O(N^2) FUN_0045bd30) ----
static HTREEITEM __fastcall hook_TreeFindChild(void* self, void* /*edx*/, HTREEITEM parent, const void* msvc8Str) {
    if (!self) return nullptr;
    HWND hwnd = *reinterpret_cast<HWND*>(reinterpret_cast<uint8_t*>(self) + 0x20);
    if (!hwnd) return nullptr;
    const char* target = callMsvc8CStr(msvc8Str);

    if (g_treeCacheActive && hwnd == g_treeCacheHwnd) {
        auto pit = g_treeChildCache.find(parent);
        if (pit == g_treeChildCache.end()) {
            auto& sibMap = g_treeChildCache[parent];
            InterlockedIncrement(&g_stats.treeCachePopulates);
            char stackBuf[512];
            std::string heapBuf;
            HTREEITEM child = reinterpret_cast<HTREEITEM>(
                SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
            while (child) {
                const char* txt = getTreeItemTextFast(hwnd, child, stackBuf, sizeof(stackBuf), heapBuf);
                sibMap.emplace(txt, child); // First match wins, matching linear scan
                child = reinterpret_cast<HTREEITEM>(
                    SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(child)));
            }
            pit = g_treeChildCache.find(parent);
        }
        InterlockedIncrement(&g_stats.treeLookupsCached);
        auto it = pit->second.find(target);
        return (it != pit->second.end()) ? it->second : nullptr;
    }

    // Direct stack-buffer scan outside bulk refresh (always 100% live, zero MFC CString allocs)
    InterlockedIncrement(&g_stats.treeLookupsDirect);
    char stackBuf[512];
    std::string heapBuf;
    HTREEITEM child = reinterpret_cast<HTREEITEM>(
        SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
    while (child) {
        const char* txt = getTreeItemTextFast(hwnd, child, stackBuf, sizeof(stackBuf), heapBuf);
        if (strcmp(txt, target) == 0) {
            return child;
        }
        child = reinterpret_cast<HTREEITEM>(
            SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(child)));
    }
    return nullptr;
}

// ---- Fix #2B: O(N) CTreeCtrl prune (replaces O(N^2) FUN_0045c3e0) ----
static void __fastcall hook_TreePrune(void* self, void* /*edx*/, HTREEITEM parent, void* objectNode) {
    if (!self || !parent || !objectNode) return;
    HWND hwnd = *reinterpret_cast<HWND*>(reinterpret_cast<uint8_t*>(self) + 0x20);
    if (!hwnd) return;

    HTREEITEM item = reinterpret_cast<HTREEITEM>(
        SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_CHILD, reinterpret_cast<LPARAM>(parent)));
    if (!item) return;

    InterlockedIncrement(&g_stats.treePrunesFast);

    // Read std::vector<ObjectNode*> at [objectNode + 0x80 .. 0x84]
    void** begin = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(objectNode) + 0x80);
    void** end   = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(objectNode) + 0x84);

    std::unordered_map<std::string, void*> childMap;
    if (begin && end && begin < end) {
        size_t count = static_cast<size_t>(end - begin);
        childMap.reserve(count);
        for (void** it = begin; it < end; ++it) {
            void* childObj = *it;
            if (!childObj) continue;
            const char* cname = getObjectNodeName(childObj);
            childMap.emplace(cname, childObj); // First match wins
        }
    }

    char stackBuf[512];
    std::string heapBuf;
    bool deletedAny = false;
    while (item) {
        HTREEITEM nextItem = reinterpret_cast<HTREEITEM>(
            SendMessageA(hwnd, TVM_GETNEXTITEM, TVGN_NEXT, reinterpret_cast<LPARAM>(item)));
        const char* txt = getTreeItemTextFast(hwnd, item, stackBuf, sizeof(stackBuf), heapBuf);
        auto it = childMap.find(txt);
        if (it != childMap.end()) {
            hook_TreePrune(self, nullptr, item, it->second);
        } else {
            SendMessageA(hwnd, TVM_DELETEITEM, 0, reinterpret_cast<LPARAM>(item));
            InterlockedIncrement(&g_stats.treePrunedItems);
            deletedAny = true;
        }
        item = nextItem;
    }

    if (deletedAny && g_treeCacheActive && hwnd == g_treeCacheHwnd) {
        g_treeChildCache.erase(parent);
    }
}

// ---- Fix #2C: Keep active child cache coherent when FUN_0045c8c0 inserts new items ----
static HTREEITEM __fastcall hook_TreeFindOrInsert(void* self, void* /*edx*/, void* node,
                                                  int img, int selImg, HTREEITEM parent, HTREEITEM insertAfter) {
    HTREEITEM res = g_origTreeFindOrInsert(self, nullptr, node, img, selImg, parent, insertAfter);
    if (res && g_treeCacheActive && self && node) {
        HWND hwnd = *reinterpret_cast<HWND*>(reinterpret_cast<uint8_t*>(self) + 0x20);
        if (hwnd == g_treeCacheHwnd) {
            auto pit = g_treeChildCache.find(parent);
            if (pit != g_treeChildCache.end()) {
                const char* cname = getObjectNodeName(node);
                pit->second.emplace(cname, res);
                InterlockedIncrement(&g_stats.treeInsertsTracked);
            }
        }
    }
    return res;
}

// ---- Fix #2D: Scoped WM_SETREDRAW + cache around top-level & subtree refreshes ----
static void __fastcall hook_TreeRefreshAll(void* viewObj, void* /*edx*/) {
    HWND treeHwnd = viewObj ? *reinterpret_cast<HWND*>(reinterpret_cast<uint8_t*>(viewObj) + 0x17C) : nullptr;
    ScopedTreeRefresh guard(treeHwnd);
    reinterpret_cast<FnViewStep>(kAddrSubPruneRoot)(viewObj, nullptr);
    reinterpret_cast<FnViewStep>(kAddrSubEnsureWorld)(viewObj, nullptr);
    reinterpret_cast<FnViewStep>(kAddrSubAddCameras)(viewObj, nullptr);
    reinterpret_cast<FnViewStep>(kAddrSubAddChars)(viewObj, nullptr);
    reinterpret_cast<FnViewStep>(kAddrSubPostPass)(viewObj, nullptr);
    reinterpret_cast<FnViewStep>(kAddrSubExpandSelect)(viewObj, nullptr);
}

static void __fastcall hook_TreeRefreshSub(void* treeCtrl, void* /*edx*/, void* node, HTREEITEM parent) {
    HWND treeHwnd = treeCtrl ? *reinterpret_cast<HWND*>(reinterpret_cast<uint8_t*>(treeCtrl) + 0x20) : nullptr;
    ScopedTreeRefresh guard(treeHwnd);
    g_origTreeRefreshSub(treeCtrl, nullptr, node, parent);
}

// ---- Fix #3: Stop Endorphin from demoting simulation & ticker threads below NORMAL ----
static BOOL WINAPI hook_SetThreadPriority(HANDLE hThread, int nPriority) {
    if (nPriority < THREAD_PRIORITY_NORMAL) {
        nPriority = THREAD_PRIORITY_NORMAL;
        InterlockedIncrement(&g_stats.simPrioBoosted);
    }
    return g_origSetThreadPriority ? g_origSetThreadPriority(hThread, nPriority) : SetThreadPriority(hThread, nPriority);
}

// ---- Fix #4: Enable Low-Fragmentation Heap (LFH) on all process heaps ----
static void enableProcessLfh() {
    DWORD count = GetProcessHeaps(0, nullptr);
    if (count == 0 || count > 256) return;
    std::vector<HANDLE> heaps(count);
    count = GetProcessHeaps(count, heaps.data());
    ULONG lfh = 2; // HeapEnableLFH
    for (DWORD i = 0; i < count; ++i) {
        if (heaps[i] && HeapSetInformation(heaps[i], HeapCompatibilityInformation, &lfh, sizeof(lfh))) {
            g_stats.lfhHeapsEnabled++;
        }
    }
}

static bool verifyEndorphin271Binary() {
    HMODULE exeMod = GetModuleHandleA(nullptr);
    if (!exeMod || reinterpret_cast<uintptr_t>(exeMod) != kExeExpectedBase) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exeMod);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
        reinterpret_cast<const uint8_t*>(exeMod) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt->FileHeader.TimeDateStamp != kExeTimeDateStamp) return false;
    if (nt->OptionalHeader.SizeOfImage != kExeSizeOfImage) return false;
    if (nt->OptionalHeader.AddressOfEntryPoint != kExeEntryPoint) return false;
    return true;
}

// Auto-repair 0-byte / truncated config files in <Endorphin>\Application\ before
// VMCSEngine::ctor (FUN_0046b1f0) runs. Endorphin's file loader (FUN_0065c830)
// throws "Could not create VMCSEngine: file too short" whenever a required config
// file is < 20 bytes (0x14), which happens if a previous crash truncated settings
// on exit. Pure kernel32 calls — 100% safe inside DllMain(DLL_PROCESS_ATTACH).
static bool isFileMissingOrTooShortW(const WCHAR* path) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return true;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | static_cast<uint64_t>(fad.nFileSizeLow);
    return sz < 20ULL;
}

static bool isValidBackupFileW(const WCHAR* path) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | static_cast<uint64_t>(fad.nFileSizeLow);
    return sz >= 20ULL;
}

static void repairCorruptedAppConfigs() {
    WCHAR root[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(nullptr, root, MAX_PATH * 2);
    if (len == 0 || len >= MAX_PATH * 2 - 64) return;

    // Strip "\endorphin.exe" -> "...\bin", then strip "\bin" -> "<EndorphinRoot>"
    WCHAR* slash1 = nullptr;
    for (WCHAR* p = root; *p; ++p) {
        if (*p == L'\\' || *p == L'/') slash1 = p;
    }
    if (!slash1) return;
    *slash1 = L'\0';

    WCHAR* slash2 = nullptr;
    for (WCHAR* p = root; *p; ++p) {
        if (*p == L'\\' || *p == L'/') slash2 = p;
    }
    if (!slash2) return;
    *slash2 = L'\0';

    WCHAR appDir[MAX_PATH * 2] = {};
    WCHAR origDir[MAX_PATH * 2] = {};
    WCHAR searchPat[MAX_PATH * 2] = {};
    _snwprintf_s(appDir, _TRUNCATE, L"%s\\Application", root);
    _snwprintf_s(origDir, _TRUNCATE, L"%s\\Original", appDir);
    _snwprintf_s(searchPat, _TRUNCATE, L"%s\\*", origDir);

    // 1. Restore any missing or < 20-byte config file from Application\Original\*
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileW(searchPat, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (fd.cFileName[0] == L'.') continue;
            WCHAR srcPath[MAX_PATH * 2] = {};
            WCHAR dstPath[MAX_PATH * 2] = {};
            _snwprintf_s(srcPath, _TRUNCATE, L"%s\\%s", origDir, fd.cFileName);
            _snwprintf_s(dstPath, _TRUNCATE, L"%s\\%s", appDir, fd.cFileName);
            if (isFileMissingOrTooShortW(dstPath) && isValidBackupFileW(srcPath)) {
                if (CopyFileW(srcPath, dstPath, FALSE)) {
                    g_stats.appConfigsRepaired++;
                }
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    // 2. Restore World.nmw from DefaultWorld.nmw if missing or < 20 bytes
    WCHAR worldPath[MAX_PATH * 2] = {};
    WCHAR defWorldPath[MAX_PATH * 2] = {};
    _snwprintf_s(worldPath, _TRUNCATE, L"%s\\World.nmw", appDir);
    _snwprintf_s(defWorldPath, _TRUNCATE, L"%s\\DefaultWorld.nmw", appDir);
    if (isFileMissingOrTooShortW(worldPath) && isValidBackupFileW(defWorldPath)) {
        if (CopyFileW(defWorldPath, worldPath, FALSE)) {
            g_stats.appConfigsRepaired++;
        }
    }
}

static void install() {
    enableProcessLfh();

    if (!verifyEndorphin271Binary()) {
        return;
    }

    repairCorruptedAppConfigs();

    if (GetEnvironmentVariableA("ENDORPHIN_NO_OPTS", nullptr, 0) == 0) {
        g_stats.active = true;

        // 1. Skip dead 2007 port-80 update check (FUN_00461c70: 6A FF 68 6B 07 88 00)
        static const uint8_t kSigUpdate[7] = { 0x6A, 0xFF, 0x68, 0x6B, 0x07, 0x88, 0x00 };
        if (matchBytes(kAddrUpdateCheck, kSigUpdate, sizeof(kSigUpdate))) {
            g_stats.updateHooked = writeJumpDetour(kAddrUpdateCheck, reinterpret_cast<void*>(&hook_UpdateCheck), 7, nullptr);
        }

        // 2. TreeCtrl O(N^2) -> O(N) & WM_SETREDRAW hooks (install all 5 atomically only if all signatures match)
        static const uint8_t kSigFindChild[7]    = { 0x6A, 0xFF, 0x68, 0xEA, 0xF7, 0x87, 0x00 };
        static const uint8_t kSigPrune[7]        = { 0x6A, 0xFF, 0x68, 0x1A, 0xF8, 0x87, 0x00 };
        static const uint8_t kSigFindOrInsert[7] = { 0x6A, 0xFF, 0x68, 0xF9, 0x56, 0x8B, 0x00 };
        static const uint8_t kSigRefreshAll[8]   = { 0x56, 0x8B, 0xF1, 0xE8, 0x88, 0xE0, 0xFF, 0xFF };
        static const uint8_t kSigRefreshSub[5]   = { 0x8B, 0x44, 0x24, 0x08, 0x56 };

        if (matchBytes(kAddrTreeFindChild, kSigFindChild, sizeof(kSigFindChild)) &&
            matchBytes(kAddrTreePrune, kSigPrune, sizeof(kSigPrune)) &&
            matchBytes(kAddrTreeFindOrInsert, kSigFindOrInsert, sizeof(kSigFindOrInsert)) &&
            matchBytes(kAddrTreeRefreshAll, kSigRefreshAll, sizeof(kSigRefreshAll)) &&
            matchBytes(kAddrTreeRefreshSub, kSigRefreshSub, sizeof(kSigRefreshSub))) {
            void* trampInsert = nullptr;
            void* trampSub    = nullptr;
            bool ok1 = writeJumpDetour(kAddrTreeFindOrInsert, reinterpret_cast<void*>(&hook_TreeFindOrInsert), 7, &trampInsert);
            bool ok2 = writeJumpDetour(kAddrTreeRefreshSub, reinterpret_cast<void*>(&hook_TreeRefreshSub), 5, &trampSub);
            g_origTreeFindOrInsert = reinterpret_cast<FnTreeFindOrInsert>(trampInsert);
            g_origTreeRefreshSub   = reinterpret_cast<FnTreeRefreshSub>(trampSub);
            if (ok1 && ok2) {
                bool ok3 = writeJumpDetour(kAddrTreeFindChild, reinterpret_cast<void*>(&hook_TreeFindChild), 7, nullptr);
                bool ok4 = writeJumpDetour(kAddrTreePrune, reinterpret_cast<void*>(&hook_TreePrune), 7, nullptr);
                bool ok5 = writeJumpDetour(kAddrTreeRefreshAll, reinterpret_cast<void*>(&hook_TreeRefreshAll), 8, nullptr);
                g_stats.treeHooksActive = (ok3 && ok4 && ok5);
            }
        }

        // 3. IAT hook on kernel32!SetThreadPriority (0x00924288) to stop prio -1/-2 demotion of sim threads
        HMODULE k32 = GetModuleHandleA("kernel32.dll");
        FARPROC realSetPrio = k32 ? GetProcAddress(k32, "SetThreadPriority") : nullptr;
        if (realSetPrio) {
            auto* iatSlot = reinterpret_cast<void**>(kIatSetThreadPriority);
            if (*iatSlot == reinterpret_cast<void*>(realSetPrio)) {
                DWORD oldProt = 0;
                if (VirtualProtect(iatSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
                    g_origSetThreadPriority = reinterpret_cast<FnSetThreadPriority>(*iatSlot);
                    *iatSlot = reinterpret_cast<void*>(&hook_SetThreadPriority);
                    DWORD dummy = 0;
                    VirtualProtect(iatSlot, sizeof(void*), oldProt, &dummy);
                    g_stats.prioHooked = true;
                }
            }
        }
        // 3b. Unlock 60 FPS viewport redraw + 60 FPS playback/sim display rate
        // Endorphin defaults <FrameRate> in UserCameraSettings.xml to 30 (33ms redraw timer &
        // dirty-redraw gate at [Viewport+0x370]) and RuntimeEngine::displayFrameRate (+0x288) to 30.
        static const uint8_t kSigVpStartTimer[5] = { 0x56, 0x8B, 0xF1, 0x8B, 0x06 };
        static const uint8_t kSigRtStartPlay[7]  = { 0x83, 0xEC, 0x08, 0x56, 0x57, 0x8B, 0xF1 };
        static const uint8_t kSigRtStartSim[7]   = { 0x83, 0xEC, 0x0C, 0x53, 0x56, 0x8B, 0xF1 };
        bool okVp = false, okPlay = false, okSim = false;
        if (matchBytes(kAddrVpStartRenderTimer, kSigVpStartTimer, sizeof(kSigVpStartTimer))) {
            void* tramp = nullptr;
            okVp = writeJumpDetour(kAddrVpStartRenderTimer, reinterpret_cast<void*>(&hook_VpStartRenderTimer), 5, &tramp);
            g_origVpStartRenderTimer = reinterpret_cast<FnVpStartRenderTimer>(tramp);
        }
        if (matchBytes(kAddrRtStartPlayback, kSigRtStartPlay, sizeof(kSigRtStartPlay))) {
            void* tramp = nullptr;
            okPlay = writeJumpDetour(kAddrRtStartPlayback, reinterpret_cast<void*>(&hook_RtStartPlayback), 7, &tramp);
            g_origRtStartPlayback = reinterpret_cast<FnRtStartPlayback>(tramp);
        }
        if (matchBytes(kAddrRtStartSim, kSigRtStartSim, sizeof(kSigRtStartSim))) {
            void* tramp = nullptr;
            okSim = writeJumpDetour(kAddrRtStartSim, reinterpret_cast<void*>(&hook_RtStartSim), 7, &tramp);
            g_origRtStartSim = reinterpret_cast<FnRtStartSim>(tramp);
        }
        g_stats.fps60Hooked = (okVp && okPlay && okSim);
    }

    // 4. Quality-of-Life hooks: multi-level Undo/Redo, clean rolling backups, crash diagnostics
    EndorphinQoL::install(g_selfDll, matchBytes, writeJumpDetour);
    EndorphinQoL::setBeforeCrashDialogCallback(&EndorphinFileDialog::installStdDialogThemerForCurrentThread);

    // 5. Karma McdTriangleList static collision for imported 3D models (GraphicData MeshType)
    EndorphinMeshCol::install(matchBytes, writeJumpDetour);

    // 6. Fast native OBJ importer + direct Vulkan Mesh::draw VRAM baker (50-100x faster on 500k+ tri models)
    EndorphinMeshFast::install(matchBytes, writeJumpDetour);

    // 6b. Expose Scale X/Y/Z in the Property Editor for imported 3D models (MeshType)
    EndorphinMeshScaleProp::install(matchBytes, writeJumpDetour);

    // 6c. Export Movie resolution selector + native Vulkan offscreen high-res rendering
    EndorphinMovieRes::install(matchBytes, writeJumpDetour);

    // 6d. AVX2+FMA3 / SoA Karma sparse Cholesky solver acceleration (factorize + solveUnit)
    EndorphinKarmaOpt::install();

    // 7. Custom ReEndorphin Getting Started dialog (runtime HTML + external default-browser links)
    EndorphinSplash::install(g_selfDll);

    // 8. Discord Rich Presence ("Playing Endorphin" + ReEndorphin logo over local IPC pipe)
    EndorphinDiscord::install(g_selfDll);

    // 9. Non-blocking GitHub Releases auto-updater (checks on startup, downloads & applies on exit)
    EndorphinUpdater::install(g_selfDll);

    // 10. Multi-monitor DWM fix for MFC80 docking pane drag-rect ghosting/artifacts
    EndorphinDockFix::install();

    // 11. Save Character (.elc) directly from Scene mode (Character -> Save Character... & File -> Save Character...)
    EndorphinCharSave::install();
    EndorphinCharClipboard::install();

    // 12. In-Endorphin Camera Keyframing (Catmull-Rom spline / Slerp / Cut + Movie Export)
    EndorphinCamKeys::install();

    // 13. Preserve background GraphicData (3D .obj models) & FluidObjectData when loading Environments
    EndorphinEnvGraphics::install();

    // 14. Custom Default Folders for Characters / Poses / Environments / Scenes file dialogs
    EndorphinDefaultFolders::install();

    // 15. Per-Object Colour & Opacity (saves in .els/.elc via #RRGGBBAA renderMaterial)
    EndorphinObjColor::install();

    // Wire cross-module heavy-scene & 32-bit VA cache eviction callbacks
    EndorphinMeshFast::setHeavyObjCallback(&EndorphinQoL::notifyHeavySceneHint);
    EndorphinQoL::setSceneResetCallback(&EndorphinMeshCol::clearBvhCache);
    EndorphinQoL::setBeforeHeavySaveCallback(&EndorphinMeshCol::clearBvhCache);
    EndorphinKarmaOpt::setOomEvictCallback(&EndorphinMeshCol::clearBvhCache);
    EndorphinQoL::setSceneLoadedPathCallback(&EndorphinCamKeys::onSceneLoadedOrNew);
    EndorphinQoL::setSceneSavedPathCallback(&EndorphinCamKeys::onSceneSaved);
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "optsActive=%d updateHook=%d treeHooks=%d prioHook=%d fps60Hook=%d lfh=%u appRepaired=%u "
             "updateSkipped=%ld prioBoosted=%ld treeRefreshes=%ld treePrunes=%ld "
             "treeDeleted=%ld treeCached=%ld treeDirect=%ld treePopulates=%ld treeInserts=%ld",
             g_stats.active ? 1 : 0,
             g_stats.updateHooked ? 1 : 0,
             g_stats.treeHooksActive ? 1 : 0,
             g_stats.prioHooked ? 1 : 0,
             g_stats.fps60Hooked ? 1 : 0,
             g_stats.lfhHeapsEnabled,
             g_stats.appConfigsRepaired,
             g_stats.updateCheckSkipped,
             g_stats.simPrioBoosted,
             g_stats.treeRefreshes,
             g_stats.treePrunesFast,
             g_stats.treePrunedItems,
             g_stats.treeLookupsCached,
             g_stats.treeLookupsDirect,
             g_stats.treeCachePopulates,
             g_stats.treeInsertsTracked);
}

static WCHAR g_diagPath[MAX_PATH * 2] = {};

static void initDiagPath(HMODULE selfDll) {
    g_selfDll = selfDll;
    WCHAR path[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(selfDll, path, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2 - 40) {
        WCHAR* slash = path;
        for (WCHAR* p = path; *p; ++p) if (*p == L'\\' || *p == L'/') slash = p;
        wcscpy_s(slash + 1, 40, L"endorphin_opts_diag.log");
        wcscpy_s(g_diagPath, path);
    }
}

static void shutdown(bool processTerminating) {
    EndorphinDockFix::shutdown(processTerminating);
    EndorphinUpdater::shutdown(processTerminating);
    EndorphinDiscord::shutdown(processTerminating);
    EndorphinKarmaOpt::shutdown(processTerminating);
    EndorphinSplash::shutdown(processTerminating);
    EndorphinMeshCol::shutdown(processTerminating);
    EndorphinQoL::shutdown(processTerminating);
}

static void flushDiagLog() {
    if ((!g_stats.active && !EndorphinQoL::g_stats.active && !EndorphinMeshCol::g_stats.active) || !g_diagPath[0]) return;
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, g_diagPath, L"w") != 0 || !fp) return;
    char buf[512];
    formatDiagSummary(buf, sizeof(buf));
    fprintf(fp, "%s\n", buf);
    char qolBuf[512];
    EndorphinQoL::formatDiagSummary(qolBuf, sizeof(qolBuf));
    fprintf(fp, "%s\n", qolBuf);
    char meshBuf[512];
    EndorphinMeshCol::formatDiagSummary(meshBuf, sizeof(meshBuf));
    fprintf(fp, "%s\n", meshBuf);
    char fastBuf[512];
    EndorphinMeshFast::formatDiagSummary(fastBuf, sizeof(fastBuf));
    fprintf(fp, "%s\n", fastBuf);
    char scalePropBuf[256];
    EndorphinMeshScaleProp::formatDiagSummary(scalePropBuf, sizeof(scalePropBuf));
    fprintf(fp, "%s\n", scalePropBuf);
    char movieResBuf[256];
    EndorphinMovieRes::formatDiagSummary(movieResBuf, sizeof(movieResBuf));
    fprintf(fp, "%s\n", movieResBuf);
    char karmaBuf[256];
    EndorphinKarmaOpt::formatDiagSummary(karmaBuf, sizeof(karmaBuf));
    fprintf(fp, "%s\n", karmaBuf);
    char splashBuf[256];
    EndorphinSplash::formatDiagSummary(splashBuf, sizeof(splashBuf));
    fprintf(fp, "%s\n", splashBuf);
    char discordBuf[256];
    EndorphinDiscord::formatDiagSummary(discordBuf, sizeof(discordBuf));
    fprintf(fp, "%s\n", discordBuf);
    char updaterBuf[256];
    EndorphinUpdater::formatDiagSummary(updaterBuf, sizeof(updaterBuf));
    fprintf(fp, "%s\n", updaterBuf);
    char dockBuf[256];
    EndorphinDockFix::formatDiagSummary(dockBuf, sizeof(dockBuf));
    fprintf(fp, "%s\n", dockBuf);
    char charSaveBuf[256];
    EndorphinCharSave::formatDiagSummary(charSaveBuf, sizeof(charSaveBuf));
    fprintf(fp, "%s\n", charSaveBuf);
    char charClipBuf[256];
    EndorphinCharClipboard::formatDiagSummary(charClipBuf, sizeof(charClipBuf));
    fprintf(fp, "%s\n", charClipBuf);
    char camKeyBuf[256];
    EndorphinCamKeys::formatDiagSummary(camKeyBuf, sizeof(camKeyBuf));
    fprintf(fp, "%s\n", camKeyBuf);
    char envGfxBuf[256];
    EndorphinEnvGraphics::formatDiagSummary(envGfxBuf, sizeof(envGfxBuf));
    fprintf(fp, "%s\n", envGfxBuf);
    char defFldBuf[256];
    EndorphinDefaultFolders::formatDiagSummary(defFldBuf, sizeof(defFldBuf));
    fprintf(fp, "%s\n", defFldBuf);
    char objColBuf[256];
    EndorphinObjColor::formatDiagSummary(objColBuf, sizeof(objColBuf));
    fprintf(fp, "%s\n", objColBuf);
    fclose(fp);
}

} // namespace EndorphinOpts
