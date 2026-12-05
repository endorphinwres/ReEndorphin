#pragma once

// Fixes MFC 8.0 (MFC80.DLL) docking-pane drag artifacts on Windows 10/11 DWM & multi-monitor setups.
//
// Root cause:
//   MFC80's CDockContext::InitLoop / DrawFocusRect locks the desktop window and draws XOR
//   halftone rectangles (PatBlt PATINVERT) directly onto GetDCEx(GetDesktopWindow()).
//   Under Windows 10/11 DWM compositing — especially when a secondary monitor sits at negative
//   virtual coordinates (e.g. left of primary) — desktop-DC coordinates are offset by
//   (SM_XVIRTUALSCREEN, SM_YVIRTUALSCREEN) and DWM does not erase PATINVERT pixels, smearing
//   wireframe/viewport ghost trails across the second monitor.
//
// Fix:
//   Patches MFC80.DLL's IAT entries for LockWindowUpdate, GetDCEx, ReleaseDC, SelectClipRgn,
//   ExtSelectClipRgn, and PatBlt (version-independent, zero hardcoded MFC ordinals).
//   Desktop-DC drag operations are redirected to a 1x1 offscreen memory DC while tracking the
//   exact active drag region via RGN_XOR algebra and rendering it cleanly on a click-through,
//   topmost DWM layered overlay window in true virtual-screen coordinates.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace EndorphinDockFix {

struct DockFixStats {
    bool active = false;
    int  iatPatched = 0;
    volatile LONG dragSessions = 0;
    volatile LONG overlayUpdates = 0;
};
static DockFixStats g_stats;

typedef BOOL (WINAPI *FnLockWindowUpdate)(HWND);
typedef HDC  (WINAPI *FnGetDCEx)(HWND, HRGN, DWORD);
typedef int  (WINAPI *FnReleaseDC)(HWND, HDC);
typedef int  (WINAPI *FnSelectClipRgn)(HDC, HRGN);
typedef int  (WINAPI *FnExtSelectClipRgn)(HDC, HRGN, int);
typedef int  (WINAPI *FnGetClipBox)(HDC, LPRECT);
typedef BOOL (WINAPI *FnPatBlt)(HDC, int, int, int, int, DWORD);

static FnLockWindowUpdate g_origLockWindowUpdate = nullptr;
static FnGetDCEx          g_origGetDCEx          = nullptr;
static FnReleaseDC        g_origReleaseDC        = nullptr;
static FnSelectClipRgn    g_origSelectClipRgn    = nullptr;
static FnExtSelectClipRgn g_origExtSelectClipRgn = nullptr;
static FnGetClipBox       g_origGetClipBox       = nullptr;
static FnPatBlt           g_origPatBlt           = nullptr;

static bool   g_desktopLocked   = false;
static HDC    g_dummyDesktopDC  = nullptr;
static HRGN   g_pendingClipRgn  = nullptr;
static HRGN   g_activeDragRgn   = nullptr;
static HWND   g_overlayHwnd     = nullptr;
static HBRUSH g_overlayBrush    = nullptr;

static LRESULT CALLBACK overlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc = {};
        GetClientRect(hWnd, &rc);
        if (g_overlayBrush) {
            FillRect(hdc, &rc, g_overlayBrush);
        }
        return 1;
    }
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

static void ensureOverlayCreated() {
    if (g_overlayHwnd && IsWindow(g_overlayHwnd)) return;

    static bool s_reg = false;
    if (!s_reg) {
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = &overlayWndProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.lpszClassName = "ReEndoDockDragOverlay";
        RegisterClassA(&wc);
        s_reg = true;
    }

    if (!g_overlayBrush) {
        g_overlayBrush = CreateSolidBrush(RGB(56, 152, 255)); // crisp blue docking preview frame
    }

    g_overlayHwnd = CreateWindowExA(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        "ReEndoDockDragOverlay", "",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);

    if (g_overlayHwnd) {
        SetLayeredWindowAttributes(g_overlayHwnd, 0, 185, LWA_ALPHA);
    }
}

static void hideOverlayAndResetRgn() {
    if (g_activeDragRgn) {
        SetRectRgn(g_activeDragRgn, 0, 0, 0, 0);
    }
    if (g_pendingClipRgn) {
        SetRectRgn(g_pendingClipRgn, 0, 0, 0, 0);
    }
    if (g_overlayHwnd && IsWindow(g_overlayHwnd)) {
        ShowWindow(g_overlayHwnd, SW_HIDE);
    }
}

static void syncOverlayToActiveRgn() {
    if (!g_activeDragRgn) return;
    RECT box = {};
    int rgnType = GetRgnBox(g_activeDragRgn, &box);
    int w = box.right - box.left;
    int h = box.bottom - box.top;
    if (rgnType == NULLREGION || w <= 0 || h <= 0) {
        if (g_overlayHwnd && IsWindow(g_overlayHwnd)) {
            ShowWindow(g_overlayHwnd, SW_HIDE);
        }
        return;
    }

    ensureOverlayCreated();
    if (!g_overlayHwnd) return;

    // Copy active virtual-screen region into overlay-local coordinates and apply to window
    HRGN localRgn = CreateRectRgn(0, 0, 0, 0);
    if (localRgn) {
        CombineRgn(localRgn, g_activeDragRgn, nullptr, RGN_COPY);
        OffsetRgn(localRgn, -box.left, -box.top);
        // SetWindowRgn takes ownership of localRgn on success
        if (!SetWindowRgn(g_overlayHwnd, localRgn, TRUE)) {
            DeleteObject(localRgn);
        }
    }

    SetWindowPos(g_overlayHwnd, HWND_TOPMOST, box.left, box.top, w, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_overlayHwnd, nullptr, TRUE);
    InterlockedIncrement(&g_stats.overlayUpdates);
}

static bool isDesktopHwnd(HWND hwnd) {
    return (hwnd == nullptr || hwnd == GetDesktopWindow());
}

static BOOL WINAPI hook_LockWindowUpdate(HWND hWndLock) {
    if (hWndLock != nullptr && hWndLock == GetDesktopWindow()) {
        g_desktopLocked = true;
        return TRUE;
    }
    if (hWndLock == nullptr && g_desktopLocked) {
        g_desktopLocked = false;
        hideOverlayAndResetRgn();
        return TRUE;
    }
    return g_origLockWindowUpdate ? g_origLockWindowUpdate(hWndLock) : LockWindowUpdate(hWndLock);
}

static HDC WINAPI hook_GetDCEx(HWND hWnd, HRGN hrgnClip, DWORD flags) {
    if (isDesktopHwnd(hWnd) && (g_desktopLocked || (flags & DCX_LOCKWINDOWUPDATE) != 0)) {
        if (!g_dummyDesktopDC) {
            g_dummyDesktopDC = CreateCompatibleDC(nullptr);
        }
        if (!g_activeDragRgn)  g_activeDragRgn  = CreateRectRgn(0, 0, 0, 0);
        if (!g_pendingClipRgn) g_pendingClipRgn = CreateRectRgn(0, 0, 0, 0);
        hideOverlayAndResetRgn();
        InterlockedIncrement(&g_stats.dragSessions);
        return g_dummyDesktopDC;
    }
    return g_origGetDCEx ? g_origGetDCEx(hWnd, hrgnClip, flags) : GetDCEx(hWnd, hrgnClip, flags);
}

static int WINAPI hook_ReleaseDC(HWND hWnd, HDC hDC) {
    if (g_dummyDesktopDC && hDC == g_dummyDesktopDC) {
        hideOverlayAndResetRgn();
        return 1;
    }
    return g_origReleaseDC ? g_origReleaseDC(hWnd, hDC) : ReleaseDC(hWnd, hDC);
}

static int WINAPI hook_SelectClipRgn(HDC hdc, HRGN hrgn) {
    if (g_dummyDesktopDC && hdc == g_dummyDesktopDC) {
        if (!g_pendingClipRgn) g_pendingClipRgn = CreateRectRgn(0, 0, 0, 0);
        if (hrgn) {
            CombineRgn(g_pendingClipRgn, hrgn, nullptr, RGN_COPY);
            return COMPLEXREGION;
        } else {
            SetRectRgn(g_pendingClipRgn, 0, 0, 0, 0);
            return SIMPLEREGION;
        }
    }
    return g_origSelectClipRgn ? g_origSelectClipRgn(hdc, hrgn) : SelectClipRgn(hdc, hrgn);
}

static int WINAPI hook_ExtSelectClipRgn(HDC hdc, HRGN hrgn, int mode) {
    if (g_dummyDesktopDC && hdc == g_dummyDesktopDC) {
        if (!g_pendingClipRgn) g_pendingClipRgn = CreateRectRgn(0, 0, 0, 0);
        if (!hrgn) {
            SetRectRgn(g_pendingClipRgn, 0, 0, 0, 0);
            return SIMPLEREGION;
        }
        if (mode == RGN_COPY) {
            CombineRgn(g_pendingClipRgn, hrgn, nullptr, RGN_COPY);
        } else {
            CombineRgn(g_pendingClipRgn, g_pendingClipRgn, hrgn, mode);
        }
        return COMPLEXREGION;
    }
    return g_origExtSelectClipRgn ? g_origExtSelectClipRgn(hdc, hrgn, mode) : ExtSelectClipRgn(hdc, hrgn, mode);
}

static int WINAPI hook_GetClipBox(HDC hdc, LPRECT lprect) {
    if (g_dummyDesktopDC && hdc == g_dummyDesktopDC) {
        if (!lprect) return ERROR;
        if (!g_pendingClipRgn) {
            SetRectEmpty(lprect);
            return NULLREGION;
        }
        return GetRgnBox(g_pendingClipRgn, lprect);
    }
    return g_origGetClipBox ? g_origGetClipBox(hdc, lprect) : GetClipBox(hdc, lprect);
}

static BOOL WINAPI hook_PatBlt(HDC hdc, int x, int y, int w, int h, DWORD rop) {
    if (g_dummyDesktopDC && hdc == g_dummyDesktopDC) {
        if (rop == PATINVERT) {
            if (!g_activeDragRgn) g_activeDragRgn = CreateRectRgn(0, 0, 0, 0);
            RECT clipBox = {};
            int clipType = g_pendingClipRgn ? GetRgnBox(g_pendingClipRgn, &clipBox) : NULLREGION;
            if (clipType != NULLREGION && (clipBox.right > clipBox.left) && (clipBox.bottom > clipBox.top)) {
                // Exact XOR region tracking: R_new = R_prev XOR (R_new XOR R_prev)
                CombineRgn(g_activeDragRgn, g_activeDragRgn, g_pendingClipRgn, RGN_XOR);
            } else if (w > 0 && h > 0) {
                HRGN rectRgn = CreateRectRgn(x, y, x + w, y + h);
                if (rectRgn) {
                    CombineRgn(g_activeDragRgn, g_activeDragRgn, rectRgn, RGN_XOR);
                    DeleteObject(rectRgn);
                }
            }
            syncOverlayToActiveRgn();
        }
        return TRUE;
    }
    return g_origPatBlt ? g_origPatBlt(hdc, x, y, w, h, rop) : PatBlt(hdc, x, y, w, h, rop);
}

static bool patchModuleIatEntry(HMODULE mod, const char* dllName, const char* fnName,
                                void* hookFn, void** outOrig) {
    if (!mod || !dllName || !fnName || !hookFn) return false;
    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (impDir.VirtualAddress == 0 || impDir.Size == 0) return false;

    auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* curDll = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(curDll, dllName) != 0) continue;

        auto* oft = reinterpret_cast<const IMAGE_THUNK_DATA32*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* ft  = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);

        for (; oft->u1.AddressOfData != 0; ++oft, ++ft) {
            if (IMAGE_SNAP_BY_ORDINAL32(oft->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + oft->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(ibn->Name), fnName) == 0) {
                DWORD oldProt = 0, dummy = 0;
                if (!VirtualProtect(&ft->u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) {
                    return false;
                }
                if (outOrig && !*outOrig) {
                    *outOrig = reinterpret_cast<void*>(static_cast<uintptr_t>(ft->u1.Function));
                }
                ft->u1.Function = static_cast<DWORD>(reinterpret_cast<uintptr_t>(hookFn));
                VirtualProtect(&ft->u1.Function, sizeof(DWORD), oldProt, &dummy);
                return true;
            }
        }
    }
    return false;
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_DOCK_FIX", nullptr, 0) > 0) return;

    HMODULE hMfc = GetModuleHandleA("MFC80.DLL");
    if (!hMfc) hMfc = GetModuleHandleA("mfc80.dll");
    if (!hMfc) return;

    int count = 0;
    if (patchModuleIatEntry(hMfc, "USER32.dll", "LockWindowUpdate",
                            reinterpret_cast<void*>(&hook_LockWindowUpdate),
                            reinterpret_cast<void**>(&g_origLockWindowUpdate))) ++count;
    if (patchModuleIatEntry(hMfc, "USER32.dll", "GetDCEx",
                            reinterpret_cast<void*>(&hook_GetDCEx),
                            reinterpret_cast<void**>(&g_origGetDCEx))) ++count;
    if (patchModuleIatEntry(hMfc, "USER32.dll", "ReleaseDC",
                            reinterpret_cast<void*>(&hook_ReleaseDC),
                            reinterpret_cast<void**>(&g_origReleaseDC))) ++count;
    if (patchModuleIatEntry(hMfc, "GDI32.dll", "SelectClipRgn",
                            reinterpret_cast<void*>(&hook_SelectClipRgn),
                            reinterpret_cast<void**>(&g_origSelectClipRgn))) ++count;
    if (patchModuleIatEntry(hMfc, "GDI32.dll", "ExtSelectClipRgn",
                            reinterpret_cast<void*>(&hook_ExtSelectClipRgn),
                            reinterpret_cast<void**>(&g_origExtSelectClipRgn))) ++count;
    if (patchModuleIatEntry(hMfc, "GDI32.dll", "GetClipBox",
                            reinterpret_cast<void*>(&hook_GetClipBox),
                            reinterpret_cast<void**>(&g_origGetClipBox))) ++count;
    if (patchModuleIatEntry(hMfc, "GDI32.dll", "PatBlt",
                            reinterpret_cast<void*>(&hook_PatBlt),
                            reinterpret_cast<void**>(&g_origPatBlt))) ++count;

    g_stats.iatPatched = count;
    g_stats.active = (count >= 4);
}

static void shutdown(bool processTerminating) {
    if (!processTerminating) {
        if (g_overlayHwnd && IsWindow(g_overlayHwnd)) {
            DestroyWindow(g_overlayHwnd);
        }
        g_overlayHwnd = nullptr;
        if (g_overlayBrush)   { DeleteObject(g_overlayBrush);   g_overlayBrush = nullptr; }
        if (g_pendingClipRgn) { DeleteObject(g_pendingClipRgn); g_pendingClipRgn = nullptr; }
        if (g_activeDragRgn)  { DeleteObject(g_activeDragRgn);  g_activeDragRgn = nullptr; }
        if (g_dummyDesktopDC) { DeleteDC(g_dummyDesktopDC);     g_dummyDesktopDC = nullptr; }
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap, "dockFixActive=%d iatPatched=%d dragSessions=%ld overlayUpdates=%ld",
             g_stats.active ? 1 : 0, g_stats.iatPatched,
             g_stats.dragSessions, g_stats.overlayUpdates);
}

} // namespace EndorphinDockFix
