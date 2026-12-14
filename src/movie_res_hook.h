#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "mp4_writer.h"

// Implemented in gl_frontend.cpp to drive VkBackend's reusable offscreen high-res render target
namespace ReEndoMovieBridge {
    bool beginCapture(uint32_t w, uint32_t h);
    void suspendCapture();
    void endCapture();
    void getViewportSize(uint32_t& outW, uint32_t& outH, uint32_t& outMaxDim);
    void setDirectBGRA(bool enabled);
    const uint8_t* getOffscreenBGRA(uint32_t& outW, uint32_t& outH);
    HWND getViewportOwnerWindow();
}

namespace EndorphinMovieRes {

struct MovieResStats {
    bool active = false;
    bool dlgHooksActive = false;
    bool captureHooksActive = false;
    bool saveDlgPatched = false;
    volatile LONG dialogsCustomized = 0;
    volatile LONG mp4Exports = 0;
    volatile LONG aviExports = 0;
    volatile LONG customFrames = 0;
    uint32_t lastExportW = 0;
    uint32_t lastExportH = 0;
    bool lastUsedHwMp4 = false;
};

static MovieResStats g_stats;

// Verified Endorphin 2.7.1.7332 addresses
static constexpr uintptr_t kVtblAVIMovieExporter    = 0x0092945C; // AVIMovieExporter::vftable (set at 0x004032DF)
static constexpr uintptr_t kVtblSlotExportDlgOnInit = 0x0092CFAC; // ExportDialog::vftable OnInitDialog -> 0x00418DE0
static constexpr uintptr_t kAddrOrigExportDlgOnInit = 0x00418DE0; // __thiscall BOOL(ExportDialog*)
static constexpr uintptr_t kVtblSlotExportDlgOnOK   = 0x0092CFB4; // ExportDialog::vftable OnOK -> 0x00418350
static constexpr uintptr_t kAddrOrigExportDlgOnOK   = 0x00418350; // __thiscall void(ExportDialog*)
static constexpr uintptr_t kAddrExportMovie         = 0x00403F30; // __thiscall void(AVIMovieExporter*, const std_str*, int w, int h) [RET 0x0C]
static constexpr uintptr_t kAddrCaptureDIB          = 0x00535D70; // __thiscall void*(ViewportRenderer*, int w, int h) [RET 8]
static constexpr uintptr_t kAddrViewportResize      = 0x00532C90; // __thiscall void(ViewportRenderer*, int w, int h) [RET 8]

// Save File Dialog strings & extension check in OnExportMovie (0x00426130)
static constexpr uintptr_t kAddrMovieFilterLit      = 0x0093A2B8; // "AVI Files (*.avi)|*.avi|" (only xref 0x008D4281 -> 0x00AD7B68 -> OnExportMovie)
static constexpr uintptr_t kAddrMovieDefExtLit      = 0x0092EE28; // "avi" (only xref 0x004262D5 in OnExportMovie)
static constexpr uintptr_t kAddrMovieExtCheckPush   = 0x004263B5; // 68 24 EE 92 00 (push "AVI" in OnExportMovie only)

// Native Endorphin helpers used by AVIMovieExporter::exportMovie (0x00403F30..0x00404130)
static constexpr uintptr_t kAddrGetWorld            = 0x00594000; // __cdecl void*()
static constexpr uintptr_t kAddrSimGetFrameCount    = 0x00661A00; // __thiscall int(void* simObj)
static constexpr uintptr_t kAddrSimGetFps           = 0x00661A30; // __thiscall float(void* simObj)
static constexpr uintptr_t kAddrSimPrepPlay         = 0x00662120; // __thiscall void(void* simObj)
static constexpr uintptr_t kAddrExporterPrep        = 0x00553760; // __thiscall void(void* exporter)
static constexpr uintptr_t kAddrGetAppCtrl          = 0x00468180; // __cdecl void*()
static constexpr uintptr_t kAddrGetTimeline         = 0x00468660; // __thiscall void*(void* appCtrl)
static constexpr uintptr_t kAddrGetViewportMgr      = 0x0046F7F0; // __cdecl void*()
static constexpr uintptr_t kAddrCaptureVpFrame      = 0x0046C2A0; // __thiscall void*(void* vpHost)
static constexpr uintptr_t kIatExeFree              = 0x009251D8; // msvcr80!free
static constexpr uintptr_t kIatMsvc8StrCtorCStr     = 0x00924FE4; // msvcp80!std::string(const char*)
static constexpr uintptr_t kIatMsvc8StrCStr         = 0x00924FF0; // msvcp80!std::string::c_str()
static constexpr uintptr_t kIatMsvc8StrDtor         = 0x00924FF4; // msvcp80!~std::string()

// VMCSEngine display-flag & selection highlight helpers (verified in Endorphin 2.7.1.7332)
// Note: We suppress ONLY the visual selection highlight & tool/gizmo overlay (never clearing
// the selection list) so Camera Lock / Camera Tracking remains 100% locked during export.
static constexpr uintptr_t kAddrGetVmcsEngine          = 0x00465B30; // __cdecl void*()
static constexpr uintptr_t kAddrIsDisplayVisible       = 0x004694E0; // __thiscall uint8_t(void* vmcs, int flagId) [RET 4]
static constexpr uintptr_t kAddrToggleDisplayFlag      = 0x00469410; // __thiscall void(void* vmcs, int flagId) [RET 4]
static constexpr uintptr_t kAddrSelUnhighlightPrimary  = 0x004E77E0; // __thiscall void(void* selSet)  (selMgr + 0x08)
static constexpr uintptr_t kAddrSelUnhighlightDep      = 0x004AFA00; // __thiscall void(void* selMgr)  (clears dependent highlight; zeroes selMgr+4)
static constexpr uintptr_t kAddrSelHighlightPrimary    = 0x004AF860; // __thiscall void(void* selMgr)  (ADD ECX,8; JMP 0x004E78B0)
static constexpr uintptr_t kAddrSelHighlightDep        = 0x004AF8D0; // __thiscall void(void* selMgr)  (restores dependent highlight)
static constexpr uintptr_t kAddrRenderToolOverlay      = 0x00530520; // __thiscall void(void* self, int renderMode, int pass) [RET 8]
static constexpr uintptr_t kAddrRenderViewportHUD      = 0x00534060; // __thiscall void(void* self, void* vpSlot, int renderMode) [RET 8]
static constexpr uintptr_t kAddrHudDrawBgPlate         = 0x005405B0; // __thiscall void(void* vpSlot)
static constexpr uintptr_t kAddrHudDrawWatermark       = 0x00540720; // __thiscall void(void* vpSlot)
static constexpr uintptr_t kIatGlMatrixMode            = 0x009253D8;
static constexpr uintptr_t kIatGlLoadIdentity          = 0x009253D4;
static constexpr uintptr_t kIatGlPushMatrix            = 0x00925414;
static constexpr uintptr_t kIatGlPopMatrix             = 0x00925404;
static constexpr uintptr_t kIatGlOrtho                 = 0x00925410;
static constexpr int       kFlagEvents                 = 9;          // View -> Events (menu ID 0x810F)
static constexpr int       kFlagCharCubes              = 11;         // View -> Character Cubes (menu ID 0x815D)

static const char kExtMp4Upper[] = "MP4";

// Child control IDs injected into Export Options (#289) for Movie Export only
static constexpr int kCtrlIdGroupBox   = 0x7F00;
static constexpr int kCtrlIdPresetCmb  = 0x7F01;
static constexpr int kCtrlIdWidthEdit  = 0x7F02;
static constexpr int kCtrlIdHeightEdit = 0x7F03;
static constexpr int kCtrlIdHintStatic   = 0x7F04;
static constexpr int kCtrlIdFormatCmb    = 0x7F05;
static constexpr int kCtrlIdSlowMoChk    = 0x7F06;
static constexpr int kCtrlIdSlowStartEd  = 0x7F07;
static constexpr int kCtrlIdSlowEndEd    = 0x7F08;
static constexpr int kCtrlIdSlowSpeedCmb = 0x7F09;
static constexpr int kCtrlIdOurLabelBase = 0x7F10;

static constexpr int kFmtMp4H264 = 0;
static constexpr int kFmtAviVfw  = 1;

struct SlowMoPreset {
    const char* label;
    double factor;
};
static constexpr SlowMoPreset kSlowMoPresets[] = {
    { "0.5x",  0.50 },
    { "0.33x", 0.3333333 },
    { "0.25x", 0.25 },
    { "0.15x", 0.15 }
};
static constexpr int kSlowMoPresetCount = static_cast<int>(sizeof(kSlowMoPresets) / sizeof(kSlowMoPresets[0]));

struct ResPreset {
    const char* label;
    uint32_t w;
    uint32_t h;
};

static constexpr ResPreset kPresets[] = {
    { "Viewport Size",            0,    0 },
    { "640 x 480 (SD 4:3)",     640,  480 },
    { "1280 x 720 (720p HD)",  1280,  720 },
    { "1920 x 1080 (1080p HD)",1920, 1080 },
    { "2560 x 1440 (1440p)",   2560, 1440 },
    { "3840 x 2160 (4K UHD)",  3840, 2160 },
    { "1080 x 1080 (Square)",  1080, 1080 },
    { "1080 x 1920 (Vertical)",1080, 1920 },
    { "Custom",                   0,    0 }
};
static constexpr int kPresetCount       = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
static constexpr int kPresetViewportIdx = 0;
static constexpr int kPresetCustomIdx   = kPresetCount - 1;

typedef BOOL        (__fastcall *FnExportDlgOnInit)(void* dlg, void* edx);
typedef void        (__fastcall *FnExportDlgOnOK)(void* dlg, void* edx);
typedef void        (__fastcall *FnExportMovie)(void* exporter, void* edx, const void* filenameStdStr, int width, int height);
typedef void*       (__fastcall *FnCaptureDIB)(void* vpRenderer, void* edx, int width, int height);
typedef void        (__fastcall *FnViewportResize)(void* vpRenderer, void* edx, int width, int height);
typedef void*       (__cdecl    *FnGetPtr0)();
typedef float       (__fastcall *FnSimGetFps)(void* simObj, void* edx);
typedef void        (__fastcall *FnVoidThis)(void* self, void* edx);
typedef void*       (__fastcall *FnPtrThis)(void* self, void* edx);
typedef void        (__fastcall *FnTimelineSetFrame)(void* tl, void* edx, int frame);
typedef int         (__fastcall *FnTimelineGetFrame)(void* tl, void* edx);
typedef void        (__fastcall *FnProgSetRange)(void* prog, void* edx, int lo, int hi);
typedef void        (__fastcall *FnProgStep)(void* prog, void* edx, int delta, const void* msvc8Str);
typedef void        (__cdecl    *FnExeFree)(void* ptr);
typedef void*       (__fastcall *FnMsvc8CtorCStr)(void* str, void* edx, const char* s);
typedef uint8_t     (__fastcall *FnIsDisplayVisible)(void* vmcs, void* edx, int flagId);
typedef void        (__fastcall *FnToggleDisplayFlag)(void* vmcs, void* edx, int flagId);
typedef void        (__fastcall *FnRenderToolOverlay)(void* self, void* edx, int renderMode, int pass);
typedef void        (__fastcall *FnRenderViewportHUD)(void* self, void* edx, void* vpSlot, int renderMode);
typedef void        (__stdcall  *FnGlMatrixMode)(uint32_t mode);
typedef void        (__stdcall  *FnGlVoid0)();
typedef void        (__stdcall  *FnGlOrtho)(double l, double r, double b, double t, double zn, double zf);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void        (__fastcall *FnMsvc8Dtor)(void* str, void* edx);

static FnExportDlgOnInit   g_origOnInit            = nullptr;
static FnExportDlgOnOK     g_origOnOK              = nullptr;
static FnExportMovie       g_origExportMovie       = nullptr;
static FnCaptureDIB        g_origCaptureDIB        = nullptr;
static FnRenderToolOverlay g_origRenderToolOverlay = nullptr;
static FnRenderViewportHUD g_origRenderViewportHUD = nullptr;

// Session-remembered format, resolution & slow-mo ramp selection
static int      g_selectedFormat  = kFmtMp4H264;
static int      g_selectedPreset  = kPresetViewportIdx;
static bool     g_useCustomRes    = false;
static uint32_t g_selectedW       = 1920;
static uint32_t g_selectedH       = 1080;
static bool     g_slowMoEnabled   = false;
static int      g_slowMoStart     = 50;
static int      g_slowMoEnd       = 100;
static int      g_slowMoSpeedIdx  = 2; // 0.25x default when toggled on

// Active export state (scoped to hook_ExportMovie)
static bool          g_inMovieExport      = false;
static volatile bool g_hideExportOverlays = false;
static uint32_t g_targetW        = 0;
static uint32_t g_targetH        = 0;
static int      g_realVpW        = 0;
static int      g_realVpH        = 0;

// Active ExportDialog subclass state (modal dialog, single instance at a time)
static HWND     g_activeDlg         = nullptr;
static WNDPROC  g_origDlgProc       = nullptr;
static uint32_t g_dlgVpW            = 0;
static uint32_t g_dlgVpH            = 0;
static uint32_t g_dlgMaxDim         = 4096;
static bool     g_updatingControls  = false;

static bool isMovieExportDialog(void* dlg) {
    if (!dlg) return false;
    void* exporter = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(dlg) + 0x74);
    if (!exporter) return false;
    return (*reinterpret_cast<const uintptr_t*>(exporter) == kVtblAVIMovieExporter);
}

static uint32_t sanitizeDimension(uint32_t val, uint32_t maxDim, bool align4) {
    if (val < 64u) val = 64u;
    if (val > maxDim) val = maxDim;
    if (align4) {
        // Align width to multiple of 4 so 24-bit BGR stride == width*3 (exact match for AVI & H.264)
        val = (val + 2u) & ~3u;
        if (val < 64u) val = 64u;
        if (val > maxDim) val = maxDim & ~3u;
    } else {
        // Align height to even number for H.264 YUV 4:2:0 & VFW codecs
        val = (val + 1u) & ~1u;
        if (val < 64u) val = 64u;
        if (val > maxDim) val = maxDim & ~1u;
    }
    return val;
}

static std::string replaceMovieExt(const char* rawPath, const char* desiredExt) {
    std::string p = rawPath ? rawPath : "";
    if (p.empty()) return p;
    size_t slash = p.find_last_of("\\/");
    size_t dot   = p.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        std::string ext = p.substr(dot);
        if (_stricmp(ext.c_str(), ".avi") == 0 || _stricmp(ext.c_str(), ".mp4") == 0) {
            p.replace(dot, ext.size(), desiredExt);
            return p;
        }
    }
    p += desiredExt;
    return p;
}

static void setEditUint(HWND hDlg, int ctrlId, uint32_t val) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%u", val);
    SetDlgItemTextA(hDlg, ctrlId, buf);
}

static uint32_t getEditUint(HWND hDlg, int ctrlId, uint32_t fallback) {
    char buf[32] = {};
    if (GetDlgItemTextA(hDlg, ctrlId, buf, static_cast<int>(sizeof(buf))) == 0) return fallback;
    char* endp = nullptr;
    unsigned long v = strtoul(buf, &endp, 10);
    if (endp == buf || v == 0) return fallback;
    return static_cast<uint32_t>(v);
}

static void updateFormatHint(HWND hDlg, int fmtIdx) {
    const char* msg = (fmtIdx == kFmtMp4H264)
        ? "H.264 MP4 (Discord, YouTube, VLC) - Native Vulkan GPU offscreen render."
        : "Legacy AVI (opens VFW codec picker, saves as .avi) - Native Vulkan render.";
    SetDlgItemTextA(hDlg, kCtrlIdHintStatic, msg);
}

static void syncControlsForPreset(HWND hDlg, int idx) {
    if (!hDlg || idx < 0 || idx >= kPresetCount) return;
    g_updatingControls = true;
    HWND hEditW = GetDlgItem(hDlg, kCtrlIdWidthEdit);
    HWND hEditH = GetDlgItem(hDlg, kCtrlIdHeightEdit);
    if (idx == kPresetViewportIdx) {
        if (g_dlgVpW > 0 && g_dlgVpH > 0) {
            setEditUint(hDlg, kCtrlIdWidthEdit, g_dlgVpW);
            setEditUint(hDlg, kCtrlIdHeightEdit, g_dlgVpH);
        }
        if (hEditW) EnableWindow(hEditW, FALSE);
        if (hEditH) EnableWindow(hEditH, FALSE);
    } else {
        if (hEditW) EnableWindow(hEditW, TRUE);
        if (hEditH) EnableWindow(hEditH, TRUE);
        if (idx < kPresetCustomIdx) {
            setEditUint(hDlg, kCtrlIdWidthEdit, kPresets[idx].w);
            setEditUint(hDlg, kCtrlIdHeightEdit, kPresets[idx].h);
        }
    }
    g_updatingControls = false;
}

static void syncSlowMoControls(HWND hDlg) {
    if (!hDlg) return;
    HWND hFmt = GetDlgItem(hDlg, kCtrlIdFormatCmb);
    int fmt = hFmt ? static_cast<int>(SendMessageA(hFmt, CB_GETCURSEL, 0, 0)) : kFmtMp4H264;
    bool isMp4 = (fmt == kFmtMp4H264);
    HWND hChk = GetDlgItem(hDlg, kCtrlIdSlowMoChk);
    bool chkOn = (hChk && SendMessageA(hChk, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (hChk) EnableWindow(hChk, isMp4 ? TRUE : FALSE);
    BOOL subEn = (isMp4 && chkOn) ? TRUE : FALSE;
    HWND hS = GetDlgItem(hDlg, kCtrlIdSlowStartEd);
    HWND hE = GetDlgItem(hDlg, kCtrlIdSlowEndEd);
    HWND hSp = GetDlgItem(hDlg, kCtrlIdSlowSpeedCmb);
    if (hS) EnableWindow(hS, subEn);
    if (hE) EnableWindow(hE, subEn);
    if (hSp) EnableWindow(hSp, subEn);
}

// ---- Exact 1:1 Endorphin 2.7 Property Editor Theme for Export Options ----
static constexpr COLORREF kExpColHdrLeft  = RGB(48, 50, 56);   // #303238
static constexpr COLORREF kExpColHdrRight = RGB(98, 102, 117); // #626675
static constexpr COLORREF kExpColBg       = RGB(98, 102, 117); // #626675
static constexpr COLORREF kExpColEditBg   = RGB(77, 79, 86);   // #4D4F56
static constexpr COLORREF kExpColBtnBg    = RGB(86, 90, 104);
static constexpr COLORREF kExpColBtnPress = RGB(68, 72, 84);
static constexpr COLORREF kExpColAccent   = RGB(71, 106, 150);
static constexpr COLORREF kExpColText     = RGB(242, 244, 248);
static constexpr COLORREF kExpColMuted    = RGB(175, 180, 192);
static constexpr COLORREF kExpColBevelWht = RGB(255, 255, 255);
static constexpr COLORREF kExpColBevelMid = RGB(160, 160, 160);
static constexpr COLORREF kExpColBevelDrk = RGB(105, 105, 105);
static constexpr int      kExpHdrH        = 22;

static HBRUSH g_expBrBg     = nullptr;
static HBRUSH g_expBrEditBg = nullptr;
static HFONT  g_expFont     = nullptr;

static void ensureExportTheme() {
    if (!g_expBrBg)     g_expBrBg     = CreateSolidBrush(kExpColBg);
    if (!g_expBrEditBg) g_expBrEditBg = CreateSolidBrush(kExpColEditBg);
    if (!g_expFont) {
        g_expFont = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
}

static void drawExportFrameAndTitle(HDC hdc, int w, int h, const char* title) {
    ensureExportTheme();
    int r0 = GetRValue(kExpColHdrLeft),  g0 = GetGValue(kExpColHdrLeft),  b0 = GetBValue(kExpColHdrLeft);
    int r1 = GetRValue(kExpColHdrRight), g1 = GetGValue(kExpColHdrRight), b1 = GetBValue(kExpColHdrRight);
    int tw = (w > 4) ? (w - 4) : 1;
    int denom = (tw > 1) ? (tw - 1) : 1;
    for (int i = 0; i < tw; ++i) {
        RECT strip = { 2 + i, 2, 3 + i, kExpHdrH - 1 };
        HBRUSH br = CreateSolidBrush(RGB(r0 + (r1 - r0) * i / denom,
                                         g0 + (g1 - g0) * i / denom,
                                         b0 + (b1 - b0) * i / denom));
        FillRect(hdc, &strip, br);
        DeleteObject(br);
    }

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kExpColText);
    HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_expFont));
    RECT trc = { 8, 2, w - 26, kExpHdrH - 1 };
    DrawTextA(hdc, title, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);

    HPEN penX = CreatePen(PS_SOLID, 1, kExpColText);
    HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penX));
    int cx = w - 12, cy = kExpHdrH / 2;
    MoveToEx(hdc, cx - 3, cy - 3, nullptr); LineTo(hdc, cx + 4, cy + 4);
    MoveToEx(hdc, cx + 3, cy - 3, nullptr); LineTo(hdc, cx - 4, cy + 4);
    SelectObject(hdc, oldPen);
    DeleteObject(penX);

    HPEN pMid = CreatePen(PS_SOLID, 1, kExpColBevelMid);
    HPEN pDrk = CreatePen(PS_SOLID, 1, kExpColBevelDrk);
    HPEN pWht = CreatePen(PS_SOLID, 1, kExpColBevelWht);

    oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, pMid));
    MoveToEx(hdc, 2, kExpHdrH - 1, nullptr); LineTo(hdc, w - 2, kExpHdrH - 1);
    MoveToEx(hdc, 0, h - 1, nullptr); LineTo(hdc, 0, 0); LineTo(hdc, w, 0);

    SelectObject(hdc, pDrk);
    MoveToEx(hdc, 2, kExpHdrH, nullptr); LineTo(hdc, w - 2, kExpHdrH);
    MoveToEx(hdc, w - 1, 0, nullptr); LineTo(hdc, w - 1, h - 1); LineTo(hdc, -1, h - 1);

    SelectObject(hdc, pWht);
    MoveToEx(hdc, 1, h - 2, nullptr); LineTo(hdc, 1, 1); LineTo(hdc, w - 1, 1);
    MoveToEx(hdc, w - 2, 1, nullptr); LineTo(hdc, w - 2, h - 2); LineTo(hdc, 0, h - 2);

    SelectObject(hdc, oldPen);
    DeleteObject(pMid); DeleteObject(pDrk); DeleteObject(pWht);
}

static LRESULT CALLBACK movieResDlgProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prevProc = g_origDlgProc;
    if (msg == WM_ERASEBKGND) {
        ensureExportTheme();
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc = {};
        GetClientRect(hWnd, &rc);
        FillRect(hdc, &rc, g_expBrBg);
        drawExportFrameAndTitle(hdc, rc.right, rc.bottom, "Export Options");
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        ensureExportTheme();
        RECT rc = {};
        GetClientRect(hWnd, &rc);
        FillRect(hdc, &rc, g_expBrBg);
        drawExportFrameAndTitle(hdc, rc.right, rc.bottom, "Export Options");
        EndPaint(hWnd, &ps);
        return 0;
    }
    if (msg == WM_NCHITTEST) {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        ScreenToClient(hWnd, &pt);
        RECT rc = {};
        GetClientRect(hWnd, &rc);
        if (pt.y >= 0 && pt.y < kExpHdrH) {
            return (pt.x >= rc.right - 24) ? HTCLIENT : HTCAPTION;
        }
        return HTCLIENT;
    }
    if (msg == WM_LBUTTONUP) {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        RECT rc = {};
        GetClientRect(hWnd, &rc);
        if (pt.y >= 0 && pt.y < kExpHdrH && pt.x >= rc.right - 24) {
            SendMessageA(hWnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
            return 0;
        }
    }
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
        ensureExportTheme();
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND ctl = reinterpret_cast<HWND>(lParam);
        bool disabled = (ctl && !IsWindowEnabled(ctl));
        if (ctl) {
            char cls[32] = {};
            GetClassNameA(ctl, cls, static_cast<int>(sizeof(cls)));
            if (_stricmp(cls, "Edit") == 0 || _stricmp(cls, "ComboBox") == 0) {
                if (disabled) {
                    // Disabled Win32 edits/combos force COLOR_GRAYTEXT (109,109,109) — use light slate so text stays crisp!
                    static HBRUSH s_brDisEdit = CreateSolidBrush(RGB(206, 210, 218));
                    SetBkColor(hdc, RGB(206, 210, 218));
                    return reinterpret_cast<INT_PTR>(s_brDisEdit);
                }
                // Read-only Edit (honors SetTextColor cleanly on dark slate!)
                SetTextColor(hdc, kExpColMuted);
                SetBkColor(hdc, kExpColEditBg);
                return reinterpret_cast<INT_PTR>(g_expBrEditBg);
            }
        }
        SetTextColor(hdc, disabled ? kExpColMuted : kExpColText);
        SetBkColor(hdc, kExpColBg);
        return reinterpret_cast<INT_PTR>(g_expBrBg);
    }
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
        ensureExportTheme();
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND ctl = reinterpret_cast<HWND>(lParam);
        bool disabled = (ctl && !IsWindowEnabled(ctl));
        SetTextColor(hdc, disabled ? kExpColMuted : kExpColText);
        SetBkColor(hdc, kExpColEditBg);
        return reinterpret_cast<INT_PTR>(g_expBrEditBg);
    }
    if (msg == WM_DRAWITEM) {
        auto* dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
        if (dis && dis->CtlType == ODT_BUTTON && (dis->CtlID == IDOK || dis->CtlID == IDCANCEL)) {
            ensureExportTheme();
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            COLORREF bg = pressed ? kExpColBtnPress : ((dis->CtlID == IDOK) ? kExpColAccent : kExpColBtnBg);
            HBRUSH br = CreateSolidBrush(bg);
            FillRect(dis->hDC, &dis->rcItem, br);
            DeleteObject(br);
            HBRUSH brB = CreateSolidBrush(kExpColBevelDrk);
            FrameRect(dis->hDC, &dis->rcItem, brB);
            DeleteObject(brB);
            char txt[64] = {};
            GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, kExpColText);
            HFONT oldF = reinterpret_cast<HFONT>(SelectObject(dis->hDC, g_expFont));
            DrawTextA(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, oldF);
            return TRUE;
        }
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);
        if (id == kCtrlIdFormatCmb && code == CBN_SELCHANGE && !g_updatingControls) {
            HWND hFmt = GetDlgItem(hWnd, kCtrlIdFormatCmb);
            int fmt = hFmt ? static_cast<int>(SendMessageA(hFmt, CB_GETCURSEL, 0, 0)) : kFmtMp4H264;
            updateFormatHint(hWnd, fmt);
            syncSlowMoControls(hWnd);
            return 0;
        }
        if (id == kCtrlIdSlowMoChk && code == BN_CLICKED && !g_updatingControls) {
            syncSlowMoControls(hWnd);
            return 0;
        }
        if (id == kCtrlIdPresetCmb && code == CBN_SELCHANGE && !g_updatingControls) {
            HWND hCmb = GetDlgItem(hWnd, kCtrlIdPresetCmb);
            int sel = hCmb ? static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0)) : kPresetViewportIdx;
            syncControlsForPreset(hWnd, sel);
            if (sel == kPresetCustomIdx) {
                HWND hEditW = GetDlgItem(hWnd, kCtrlIdWidthEdit);
                if (hEditW) {
                    SetFocus(hEditW);
                    SendMessageA(hEditW, EM_SETSEL, 0, -1);
                }
            }
            return 0;
        }
        if ((id == kCtrlIdWidthEdit || id == kCtrlIdHeightEdit) && code == EN_CHANGE && !g_updatingControls) {
            uint32_t w = getEditUint(hWnd, kCtrlIdWidthEdit, 0);
            uint32_t h = getEditUint(hWnd, kCtrlIdHeightEdit, 0);
            int matched = kPresetCustomIdx;
            for (int i = 1; i < kPresetCustomIdx; ++i) {
                if (kPresets[i].w == w && kPresets[i].h == h) {
                    matched = i;
                    break;
                }
            }
            HWND hCmb = GetDlgItem(hWnd, kCtrlIdPresetCmb);
            if (hCmb) {
                g_updatingControls = true;
                SendMessageA(hCmb, CB_SETCURSEL, static_cast<WPARAM>(matched), 0);
                g_updatingControls = false;
            }
            return 0;
        }
    } else if (msg == WM_NCDESTROY) {
        if (hWnd == g_activeDlg && prevProc) {
            SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prevProc));
            g_activeDlg = nullptr;
            g_origDlgProc = nullptr;
        }
    }
    return prevProc ? CallWindowProcA(prevProc, hWnd, msg, wParam, lParam)
                    : DefWindowProcA(hWnd, msg, wParam, lParam);
}

static RECT dluToPx(HWND hDlg, int x, int y, int w, int h) {
    RECT r = { x, y, x + w, y + h };
    MapDialogRect(hDlg, &r);
    return r;
}

static void injectMovieResControls(HWND hDlg) {
    if (!hDlg || GetDlgItem(hDlg, kCtrlIdPresetCmb) != nullptr) return;

    ReEndoMovieBridge::getViewportSize(g_dlgVpW, g_dlgVpH, g_dlgMaxDim);
    if (g_dlgMaxDim < 1920u) g_dlgMaxDim = 4096u;

    HFONT hFont = reinterpret_cast<HFONT>(SendMessageA(hDlg, WM_GETFONT, 0, 0));
    HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrA(hDlg, GWLP_HINSTANCE));

    // Grow dialog height by 88 DLU and shift OK / Cancel down cleanly
    constexpr int kExtraDlu = 88;
    RECT delta = dluToPx(hDlg, 0, 0, 0, kExtraDlu);
    int extraPx = delta.bottom;

    RECT dlgRect = {};
    GetWindowRect(hDlg, &dlgRect);
    int newY = dlgRect.top - extraPx / 2;
    if (newY < 0) newY = 0;
    SetWindowPos(hDlg, nullptr, dlgRect.left, newY,
                 dlgRect.right - dlgRect.left,
                 (dlgRect.bottom - dlgRect.top) + extraPx,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    const int shiftIds[2] = { IDOK, IDCANCEL };
    for (int i = 0; i < 2; ++i) {
        HWND hBtn = GetDlgItem(hDlg, shiftIds[i]);
        if (!hBtn) continue;
        RECT br = {};
        GetWindowRect(hBtn, &br);
        POINT pt = { br.left, br.top };
        ScreenToClient(hDlg, &pt);
        SetWindowPos(hBtn, nullptr, pt.x, pt.y + extraPx, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    auto makeCtrl = [&](DWORD exStyle, const char* cls, const char* text, DWORD style,
                        int dx, int dy, int dw, int dh, int id) -> HWND {
        RECT r = dluToPx(hDlg, dx, dy, dw, dh);
        HWND h = CreateWindowExA(exStyle, cls, text, style,
                                 r.left, r.top, r.right - r.left, r.bottom - r.top,
                                 hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (h && hFont) {
            SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
        }
        return h;
    };

    // Groupbox sits cleanly below Password (y=257) & Create File From Template (y=257)
    makeCtrl(0, "BUTTON", "Movie Output",
             WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
             7, 260, 306, 84, kCtrlIdGroupBox);

    // Row 1: Format selector
    makeCtrl(0, "STATIC", "Format:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             15, 275, 28, 10, kCtrlIdOurLabelBase + 0);

    HWND hFmt = makeCtrl(0, "COMBOBOX", "",
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                         44, 273, 130, 80, kCtrlIdFormatCmb);

    // Row 2: Resolution preset + Width + Height
    makeCtrl(0, "STATIC", "Size:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             15, 294, 25, 10, kCtrlIdOurLabelBase + 1);

    HWND hCmb = makeCtrl(0, "COMBOBOX", "",
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                         44, 292, 118, 140, kCtrlIdPresetCmb);

    makeCtrl(0, "STATIC", "Width:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             169, 294, 24, 10, kCtrlIdOurLabelBase + 2);

    makeCtrl(WS_EX_CLIENTEDGE, "EDIT", "",
             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
             194, 292, 39, 13, kCtrlIdWidthEdit);

    makeCtrl(0, "STATIC", "Height:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             239, 294, 26, 10, kCtrlIdOurLabelBase + 3);

    makeCtrl(WS_EX_CLIENTEDGE, "EDIT", "",
             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
             266, 292, 39, 13, kCtrlIdHeightEdit);

    // Row 3: Slow-Motion / Speed-Ramp controls (MP4)
    HWND hSlowChk = makeCtrl(0, "BUTTON", "Slow-Mo Ramp:",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                             15, 311, 64, 12, kCtrlIdSlowMoChk);

    makeCtrl(0, "STATIC", "Frames:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             82, 312, 26, 10, kCtrlIdOurLabelBase + 4);

    makeCtrl(WS_EX_CLIENTEDGE, "EDIT", "",
             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
             110, 310, 34, 13, kCtrlIdSlowStartEd);

    makeCtrl(0, "STATIC", "to",
             WS_CHILD | WS_VISIBLE | SS_CENTER,
             146, 312, 10, 10, kCtrlIdOurLabelBase + 5);

    makeCtrl(WS_EX_CLIENTEDGE, "EDIT", "",
             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
             158, 310, 34, 13, kCtrlIdSlowEndEd);

    makeCtrl(0, "STATIC", "Speed:",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             198, 312, 24, 10, kCtrlIdOurLabelBase + 6);

    HWND hSlowSpd = makeCtrl(0, "COMBOBOX", "",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                             224, 310, 46, 90, kCtrlIdSlowSpeedCmb);

    // Row 4: Compact status hint
    makeCtrl(0, "STATIC", "",
             WS_CHILD | WS_VISIBLE | SS_LEFT,
             15, 329, 292, 10, kCtrlIdHintStatic);

    if (hSlowChk) {
        SendMessageA(hSlowChk, BM_SETCHECK, g_slowMoEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    setEditUint(hDlg, kCtrlIdSlowStartEd, static_cast<uint32_t>(g_slowMoStart >= 0 ? g_slowMoStart : 0));
    setEditUint(hDlg, kCtrlIdSlowEndEd,   static_cast<uint32_t>(g_slowMoEnd >= 0 ? g_slowMoEnd : 100));
    if (hSlowSpd) {
        for (int i = 0; i < kSlowMoPresetCount; ++i) {
            SendMessageA(hSlowSpd, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kSlowMoPresets[i].label));
        }
        int spIdx = (g_slowMoSpeedIdx >= 0 && g_slowMoSpeedIdx < kSlowMoPresetCount) ? g_slowMoSpeedIdx : 2;
        SendMessageA(hSlowSpd, CB_SETCURSEL, static_cast<WPARAM>(spIdx), 0);
    }

    if (hFmt) {
        SendMessageA(hFmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("MP4 (H.264 - Recommended)"));
        SendMessageA(hFmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("AVI (Legacy VFW)"));
        int initFmt = (g_selectedFormat == kFmtAviVfw) ? kFmtAviVfw : kFmtMp4H264;
        SendMessageA(hFmt, CB_SETCURSEL, static_cast<WPARAM>(initFmt), 0);
        updateFormatHint(hDlg, initFmt);
    }

    if (hCmb) {
        for (int i = 0; i < kPresetCount; ++i) {
            if (i == kPresetViewportIdx && g_dlgVpW > 0 && g_dlgVpH > 0) {
                char vpLabel[64];
                snprintf(vpLabel, sizeof(vpLabel), "Viewport Size (%u x %u)", g_dlgVpW, g_dlgVpH);
                SendMessageA(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(vpLabel));
            } else {
                SendMessageA(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kPresets[i].label));
            }
        }
        int initSel = g_selectedPreset;
        if (initSel < 0 || initSel >= kPresetCount) initSel = kPresetViewportIdx;
        g_updatingControls = true;
        SendMessageA(hCmb, CB_SETCURSEL, static_cast<WPARAM>(initSel), 0);
        if (initSel == kPresetCustomIdx) {
            setEditUint(hDlg, kCtrlIdWidthEdit, g_selectedW);
            setEditUint(hDlg, kCtrlIdHeightEdit, g_selectedH);
        }
        g_updatingControls = false;
        syncControlsForPreset(hDlg, initSel);
    }
    syncSlowMoControls(hDlg);

    // Apply 1:1 Property Editor chrome + compact Movie-only layout (hide unused FBX/BVH sections)
    ensureExportTheme();
    RECT clRc = {};
    GetClientRect(hDlg, &clRc);
    RECT winRc = {};
    GetWindowRect(hDlg, &winRc);

    // Locate the Animation groupbox & Movie Output groupbox in client coordinates before stripping frame
    auto getChildClientRect = [&](HWND c) -> RECT {
        RECT r = {};
        GetWindowRect(c, &r);
        POINT tl = { r.left, r.top }, br = { r.right, r.bottom };
        ScreenToClient(hDlg, &tl);
        ScreenToClient(hDlg, &br);
        return { tl.x, tl.y, br.x, br.y };
    };

    HWND hAnimBox = nullptr;
    RECT animRc = {};
    for (HWND c = GetWindow(hDlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        char txt[64] = {};
        GetWindowTextA(c, txt, static_cast<int>(sizeof(txt)));
        if (_stricmp(txt, "Animation") == 0) {
            hAnimBox = c;
            animRc = getChildClientRect(c);
            break;
        }
    }
    HWND hMovieBox = GetDlgItem(hDlg, kCtrlIdGroupBox);
    RECT movieRc = hMovieBox ? getChildClientRect(hMovieBox) : RECT{ 10, 360, 460, 490 };

    DWORD st = static_cast<DWORD>(GetWindowLongPtrA(hDlg, GWL_STYLE));
    st &= ~(WS_CAPTION | WS_DLGFRAME | WS_THICKFRAME | WS_BORDER | WS_SYSMENU | WS_CLIPCHILDREN);
    st |= WS_POPUP;
    SetWindowLongPtrA(hDlg, GWL_STYLE, static_cast<LONG_PTR>(st));
    DWORD exSt = static_cast<DWORD>(GetWindowLongPtrA(hDlg, GWL_EXSTYLE));
    exSt &= ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE);
    SetWindowLongPtrA(hDlg, GWL_EXSTYLE, static_cast<LONG_PTR>(exSt));

    const int headerShift = kExpHdrH + 3;
    const int boxLeft  = movieRc.left + 2;
    const int boxWidth = movieRc.right - movieRc.left;
    const int animH    = hAnimBox ? (animRc.bottom - animRc.top) : 0;
    const int movieH   = movieRc.bottom - movieRc.top;

    // Compact vertical layout: [Title 25px] -> [Export: file.mp4] -> [Animation] -> [Movie Output] -> [OK / Cancel]
    const int animTargetY  = headerShift + (hAnimBox ? animRc.top : 24);
    const int movieTargetY = hAnimBox ? (animTargetY + animH + 8) : (headerShift + movieRc.top);
    const int okTargetY    = movieTargetY + movieH + 10;

    typedef HRESULT (WINAPI *FnSetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
    HMODULE hUx = GetModuleHandleA("uxtheme.dll");
    auto fnSetTheme = hUx ? reinterpret_cast<FnSetWindowTheme>(GetProcAddress(hUx, "SetWindowTheme")) : nullptr;

    int okBtnH = 24;
    for (HWND child = GetWindow(hDlg, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT cr = getChildClientRect(child);
        int cid = GetDlgCtrlID(child);
        bool isOurs = (cid >= kCtrlIdGroupBox && cid <= kCtrlIdOurLabelBase + 15);
        bool isOkCancel = (cid == IDOK || cid == IDCANCEL);
        bool isHeaderLbl = (!isOurs && !isOkCancel && hAnimBox && cr.bottom <= animRc.top + 4);
        int cx = (cr.left + cr.right) / 2;
        int cy = (cr.top + cr.bottom) / 2;
        bool isInAnim = (hAnimBox && (child == hAnimBox ||
                         (cx >= animRc.left && cx <= animRc.right && cy >= animRc.top && cy <= animRc.bottom)));

        if (isOurs) {
            int dy = movieTargetY - movieRc.top;
            SetWindowPos(child, nullptr, cr.left + 2, cr.top + dy, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else if (isInAnim) {
            if (child == hAnimBox) {
                SetWindowPos(child, nullptr, boxLeft, animTargetY, boxWidth, animH,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                int dx = boxLeft - animRc.left;
                int dy = animTargetY - animRc.top;
                SetWindowPos(child, nullptr, cr.left + dx, cr.top + dy, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                // Default Frame Rate combobox to 60.0 instead of 30.0
                char cls[32] = {};
                GetClassNameA(child, cls, static_cast<int>(sizeof(cls)));
                if (_stricmp(cls, "ComboBox") == 0) {
                    LRESULT idx60 = SendMessageA(child, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>("60.0"));
                    if (idx60 == CB_ERR) idx60 = SendMessageA(child, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>("60"));
                    if (idx60 != CB_ERR) {
                        SendMessageA(child, CB_SETCURSEL, static_cast<WPARAM>(idx60), 0);
                    } else {
                        SetWindowTextA(child, "60.0");
                    }
                }
            }
        } else if (isHeaderLbl) {
            SetWindowPos(child, nullptr, cr.left + 2, cr.top + headerShift, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else if (isOkCancel) {
            okBtnH = cr.bottom - cr.top;
            int btnW = cr.right - cr.left;
            int btnX = (cid == IDCANCEL) ? (boxLeft + boxWidth - btnW) : (boxLeft + boxWidth - btnW * 2 - 8);
            SetWindowPos(child, nullptr, btnX, okTargetY, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            DWORD bs = static_cast<DWORD>(GetWindowLongPtrA(child, GWL_STYLE));
            bs = (bs & ~0x0Fu) | BS_OWNERDRAW;
            SetWindowLongPtrA(child, GWL_STYLE, static_cast<LONG_PTR>(bs));
        } else {
            // Hide all unused FBX/BVH export controls (kept alive so MFC OnOK DDX works cleanly)
            ShowWindow(child, SW_HIDE);
            continue;
        }

        if (fnSetTheme && !isOkCancel) {
            char cls[32] = {};
            GetClassNameA(child, cls, static_cast<int>(sizeof(cls)));
            if (_stricmp(cls, "Button") == 0) {
                DWORD bs = static_cast<DWORD>(GetWindowLongPtrA(child, GWL_STYLE)) & 0x0Fu;
                if (bs == BS_GROUPBOX || ((bs == BS_CHECKBOX || bs == BS_AUTOCHECKBOX) && IsWindowEnabled(child))) {
                    fnSetTheme(child, L"", L"");
                }
            }
        }
    }

    int newW = clRc.right + 4;
    int newH = okTargetY + okBtnH + 14;
    SetWindowPos(hDlg, nullptr, winRc.left, winRc.top, newW, newH,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    g_activeDlg = hDlg;
    g_origDlgProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(hDlg, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&movieResDlgProc)));

    RedrawWindow(hDlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    InterlockedIncrement(&g_stats.dialogsCustomized);
}

// ---- Hook 1: ExportDialog::OnInitDialog (vtable slot 0x0092CFAC) ----
static BOOL __fastcall hook_ExportDlgOnInit(void* dlg, void* /*edx*/) {
    BOOL ret = g_origOnInit ? g_origOnInit(dlg, nullptr) : TRUE;
    if (isMovieExportDialog(dlg)) {
        HWND hDlg = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(dlg) + 0x20);
        if (hDlg && IsWindow(hDlg)) {
            injectMovieResControls(hDlg);
        }
    }
    return ret;
}

// ---- Hook 2: ExportDialog::OnOK (vtable slot 0x0092CFB4) ----
static void __fastcall hook_ExportDlgOnOK(void* dlg, void* /*edx*/) {
    if (isMovieExportDialog(dlg)) {
        HWND hDlg = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(dlg) + 0x20);
        HWND hCmb = (hDlg && IsWindow(hDlg)) ? GetDlgItem(hDlg, kCtrlIdPresetCmb) : nullptr;
        HWND hFmt = (hDlg && IsWindow(hDlg)) ? GetDlgItem(hDlg, kCtrlIdFormatCmb) : nullptr;
        if (hFmt) {
            int fmt = static_cast<int>(SendMessageA(hFmt, CB_GETCURSEL, 0, 0));
            g_selectedFormat = (fmt == kFmtAviVfw) ? kFmtAviVfw : kFmtMp4H264;
        }
        if (hCmb) {
            int sel = static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= kPresetCount) sel = kPresetViewportIdx;
            g_selectedPreset = sel;
            if (sel == kPresetViewportIdx) {
                g_useCustomRes = false;
            } else {
                uint32_t rawW = (sel < kPresetCustomIdx) ? kPresets[sel].w : getEditUint(hDlg, kCtrlIdWidthEdit, g_selectedW);
                uint32_t rawH = (sel < kPresetCustomIdx) ? kPresets[sel].h : getEditUint(hDlg, kCtrlIdHeightEdit, g_selectedH);
                g_selectedW = sanitizeDimension(rawW, g_dlgMaxDim, true);
                g_selectedH = sanitizeDimension(rawH, g_dlgMaxDim, false);
                g_useCustomRes = true;
            }
        }
        HWND hSlowChk = (hDlg && IsWindow(hDlg)) ? GetDlgItem(hDlg, kCtrlIdSlowMoChk) : nullptr;
        HWND hSlowSpd = (hDlg && IsWindow(hDlg)) ? GetDlgItem(hDlg, kCtrlIdSlowSpeedCmb) : nullptr;
        g_slowMoEnabled = (hSlowChk && SendMessageA(hSlowChk, BM_GETCHECK, 0, 0) == BST_CHECKED);
        if (hDlg && IsWindow(hDlg)) {
            char sb[32] = {}, eb[32] = {};
            if (GetDlgItemTextA(hDlg, kCtrlIdSlowStartEd, sb, static_cast<int>(sizeof(sb))) > 0) {
                g_slowMoStart = atoi(sb);
            }
            if (GetDlgItemTextA(hDlg, kCtrlIdSlowEndEd, eb, static_cast<int>(sizeof(eb))) > 0) {
                g_slowMoEnd = atoi(eb);
            }
            if (g_slowMoStart < 0) g_slowMoStart = 0;
            if (g_slowMoEnd < g_slowMoStart) g_slowMoEnd = g_slowMoStart;
        }
        if (hSlowSpd) {
            int spIdx = static_cast<int>(SendMessageA(hSlowSpd, CB_GETCURSEL, 0, 0));
            if (spIdx >= 0 && spIdx < kSlowMoPresetCount) g_slowMoSpeedIdx = spIdx;
        }
    }
    if (g_origOnOK) {
        g_origOnOK(dlg, nullptr);
    }
}

// ============================================================================
// Responsive Win32 Movie Export Progress Window (Progress Bar + FPS + ETA + Cancel)
// ============================================================================
class ExportProgressWindow {
public:
    static constexpr int kIdTitleLbl = 101;
    static constexpr int kIdBar      = 102;
    static constexpr int kIdStatsLbl = 103;
    static constexpr int kIdCancel   = IDCANCEL;

    ExportProgressWindow() = default;
    ~ExportProgressWindow() { close(); }

    void open(HWND owner, const char* fmtLabel, uint32_t w, uint32_t h, int totalFrames) {
        close();
        m_totalFrames = (totalFrames > 0) ? totalFrames : 1;
        m_cancelled = false;
        QueryPerformanceFrequency(&m_qpcFreq);
        QueryPerformanceCounter(&m_startQpc);

        static bool s_reg = false;
        if (!s_reg) {
            WNDCLASSA wc = {};
            wc.lpfnWndProc = &wndProc;
            wc.hInstance = GetModuleHandleA(nullptr);
            wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = "ReEndoMovieExportProgress";
            RegisterClassA(&wc);
            s_reg = true;
        }

        const int winW = 430;
        const int winH = 148;
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
        if (owner && IsWindow(owner)) {
            RECT rc = {};
            GetWindowRect(owner, &rc);
            x = rc.left + ((rc.right - rc.left) - winW) / 2;
            y = rc.bottom - winH - 48; // Sit near bottom of Endorphin so the live viewport preview stays unobstructed!
            if (y < rc.top + 40) y = rc.top + ((rc.bottom - rc.top) - winH) / 2;
            if (x < 0) x = 40;
            if (y < 0) y = 40;
        }

        char title[128];
        snprintf(title, sizeof(title), "ReEndo - Exporting %s (%u x %u)", fmtLabel, w, h);

        m_hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
                                 "ReEndoMovieExportProgress", title,
                                 WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                 x, y, winW, winH, owner, nullptr, GetModuleHandleA(nullptr), this);
        if (!m_hwnd) return;

        m_font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
        HFONT useFont = m_font ? m_font : reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        auto mk = [&](const char* cls, const char* txt, DWORD style, int cx, int cy, int cw, int ch, int id) -> HWND {
            HWND h = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                     cx, cy, cw, ch, m_hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     GetModuleHandleA(nullptr), nullptr);
            if (h) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(useFont), TRUE);
            return h;
        };

        m_lblFrame = mk("STATIC", "Initializing H.264 encoder...", SS_LEFT | SS_NOPREFIX, 16, 14, 392, 18, kIdTitleLbl);
        m_bar      = mk("msctls_progress32", "", 0x0001 /*PBS_SMOOTH*/, 16, 38, 392, 20, kIdBar);
        m_lblStats = mk("STATIC", "Preparing frames...", SS_LEFT | SS_NOPREFIX, 16, 66, 296, 34, kIdStatsLbl);
        m_btnCancel = mk("BUTTON", "Cancel", BS_PUSHBUTTON | WS_TABSTOP, 326, 72, 82, 26, kIdCancel);

        if (m_bar) {
            SendMessageA(m_bar, 0x0406 /*PBM_SETRANGE32*/, 0, static_cast<LPARAM>(m_totalFrames));
            SendMessageA(m_bar, 0x0402 /*PBM_SETPOS*/, 0, 0);
        }

        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
        pump();
    }

    void setEncoderMode(bool hw) {
        m_hwEnc = hw;
        QueryPerformanceCounter(&m_startQpc);
    }

    void setFinalizing() {
        if (!m_hwnd) return;
        if (m_lblFrame) SetWindowTextA(m_lblFrame, "Finalizing MP4 file...");
        if (m_bar) SendMessageA(m_bar, 0x0402 /*PBM_SETPOS*/, static_cast<WPARAM>(m_totalFrames), 0);
        if (m_btnCancel) EnableWindow(m_btnCancel, FALSE);
        pump();
    }

    void update(int doneFrames) {
        if (!m_hwnd) return;
        if (doneFrames < 0) doneFrames = 0;
        if (doneFrames > m_totalFrames) doneFrames = m_totalFrames;

        LARGE_INTEGER now = {};
        QueryPerformanceCounter(&now);
        double elapsed = (m_qpcFreq.QuadPart > 0)
            ? static_cast<double>(now.QuadPart - m_startQpc.QuadPart) / static_cast<double>(m_qpcFreq.QuadPart)
            : 0.0;
        double fps = (elapsed > 0.05 && doneFrames > 0) ? (static_cast<double>(doneFrames) / elapsed) : 0.0;
        int pct = (m_totalFrames > 0) ? (doneFrames * 100 / m_totalFrames) : 100;

        char line1[128];
        snprintf(line1, sizeof(line1), "Frame %d / %d  (%d%%)", doneFrames, m_totalFrames, pct);
        if (m_lblFrame) SetWindowTextA(m_lblFrame, line1);
        if (m_bar) SendMessageA(m_bar, 0x0402 /*PBM_SETPOS*/, static_cast<WPARAM>(doneFrames), 0);

        char line2[160];
        if (fps > 0.1 && doneFrames < m_totalFrames) {
            int eta = static_cast<int>(ceil(static_cast<double>(m_totalFrames - doneFrames) / fps));
            snprintf(line2, sizeof(line2), "Speed: %.1f fps  |  Elapsed: %ds  |  ETA: %ds\nEncoder: %s",
                     fps, static_cast<int>(elapsed), eta, m_hwEnc ? "Hardware H.264 (GPU)" : "Software H.264 (CPU)");
        } else {
            snprintf(line2, sizeof(line2), "Elapsed: %ds\nEncoder: %s",
                     static_cast<int>(elapsed), m_hwEnc ? "Hardware H.264 (GPU)" : "Software H.264 (CPU)");
        }
        if (m_lblStats) SetWindowTextA(m_lblStats, line2);
        pump();
    }

    void pump() {
        if (!m_hwnd) return;
        MSG msg = {};
        // Pump all messages for our progress window (Cancel clicks, dragging, Esc, painting)
        while (PeekMessageA(&msg, m_hwnd, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                m_cancelled = true;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        // Also pump WM_PAINT across Endorphin's main UI so it never looks hung / "Not Responding"
        while (PeekMessageA(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE)) {
            DispatchMessageA(&msg);
        }
    }

    bool cancelled() const { return m_cancelled; }

    void close() {
        if (m_hwnd) {
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
        m_lblFrame = nullptr;
        m_bar = nullptr;
        m_lblStats = nullptr;
        m_btnCancel = nullptr;
        if (m_font) {
            DeleteObject(m_font);
            m_font = nullptr;
        }
    }

private:
    static LRESULT CALLBACK wndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<const CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<ExportProgressWindow*>(GetWindowLongPtrA(hWnd, GWLP_USERDATA));
        if (msg == WM_COMMAND && LOWORD(wParam) == kIdCancel) {
            if (self) self->m_cancelled = true;
            return 0;
        }
        if (msg == WM_CLOSE) {
            if (self) self->m_cancelled = true;
            return 0;
        }
        return DefWindowProcA(hWnd, msg, wParam, lParam);
    }

    HWND  m_hwnd      = nullptr;
    HWND  m_lblFrame  = nullptr;
    HWND  m_bar       = nullptr;
    HWND  m_lblStats  = nullptr;
    HWND  m_btnCancel = nullptr;
    HFONT m_font      = nullptr;
    int   m_totalFrames = 1;
    bool  m_cancelled = false;
    bool  m_hwEnc     = false;
    LARGE_INTEGER m_qpcFreq  = {};
    LARGE_INTEGER m_startQpc = {};
};

// ---- Native MP4 (H.264) export loop driving Endorphin's timeline, live viewport preview & progress bar ----
static bool runMp4ExportCore(void* exporter, const char* rawPath,
                             int startFrame, int endFrame, float outFps, void* progress,
                             uint32_t targetW, uint32_t targetH, bool allowSlowMo,
                             bool* outCancelled) {
    if (outCancelled) *outCancelled = false;
    if (!(outFps > 0.5f && outFps <= 240.0f)) outFps = 30.0f;
    std::string mp4Path = replaceMovieExt(rawPath, ".mp4");

    // Match Endorphin's native frame-step calculation (0x00403FA9..0x00403FF5)
    void* world = reinterpret_cast<FnGetPtr0>(kAddrGetWorld)();
    if (!world) return false;
    void* simObj = reinterpret_cast<uint8_t*>(world) + 0x168;
    if (exporter) {
        *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(exporter) + 0x420) = simObj;
    }
    float simFps = reinterpret_cast<FnSimGetFps>(kAddrSimGetFps)(simObj, nullptr);
    int frameStep = static_cast<int>(floor(static_cast<double>(simFps) / static_cast<double>(outFps) + 0.5));
    if (frameStep < 1) frameStep = 1;

    // Build output timeline schedule (supports optional Slow-Motion / Speed-Ramp!)
    const bool useSlowMo = allowSlowMo && g_slowMoEnabled && (g_slowMoEnd > g_slowMoStart);
    const double slowFactor = (g_slowMoSpeedIdx >= 0 && g_slowMoSpeedIdx < kSlowMoPresetCount)
        ? kSlowMoPresets[g_slowMoSpeedIdx].factor : 0.25;
    const double baseStep = static_cast<double>(frameStep);

    auto evalSpeedAt = [&](double simF) -> double {
        if (!useSlowMo) return 1.0;
        double s0 = static_cast<double>(g_slowMoStart);
        double s1 = static_cast<double>(g_slowMoEnd);
        if (simF <= s0 || simF >= s1) return 1.0;
        double span = s1 - s0;
        double ramp = span * 0.20;
        if (ramp < 4.0)  ramp = 4.0;
        if (ramp > 15.0) ramp = 15.0;
        if (ramp * 2.0 > span) ramp = span * 0.5;
        double w = 1.0; // 1 = full slow-mo, 0 = normal speed
        if (simF < s0 + ramp) {
            double t = (simF - s0) / ramp;
            w = t * t * (3.0 - 2.0 * t);
        } else if (simF > s1 - ramp) {
            double t = (s1 - simF) / ramp;
            w = t * t * (3.0 - 2.0 * t);
        }
        return 1.0 + (slowFactor - 1.0) * w;
    };

    std::vector<double> schedule;
    schedule.reserve(static_cast<size_t>((endFrame > startFrame ? (endFrame - startFrame) : 1) * 4));
    if (!useSlowMo) {
        for (int f = startFrame; f < endFrame; f += frameStep) {
            schedule.push_back(static_cast<double>(f));
        }
    } else {
        double cur = static_cast<double>(startFrame);
        const double endD = static_cast<double>(endFrame);
        while (cur < endD && schedule.size() < 200000u) {
            schedule.push_back(cur);
            double spd = evalSpeedAt(cur);
            double step = baseStep * spd;
            if (step < 0.05) step = 0.05;
            cur += step;
        }
    }
    if (schedule.empty()) schedule.push_back(static_cast<double>(startFrame));
    int totalSteps = static_cast<int>(schedule.size());

    // Show live progress window immediately so user sees instant feedback during encoder init
    ExportProgressWindow progWin;
    progWin.open(ReEndoMovieBridge::getViewportOwnerWindow(),
                 useSlowMo ? "MP4 (Slow-Mo)" : "MP4", targetW, targetH, totalSteps);

    EndorphinMp4::Mp4Writer writer;
    if (!writer.open(mp4Path.c_str(), targetW, targetH, outFps)) {
        progWin.close();
        char errMsg[256];
        snprintf(errMsg, sizeof(errMsg),
                 "Could not initialize H.264 MP4 encoder for:\n%s\n(step=%d, hr=0x%08lX)\n\n"
                 "You can switch Format to 'AVI (Legacy VFW)' in Export Options.",
                 mp4Path.c_str(), writer.lastStep(), static_cast<unsigned long>(writer.lastHr()));
        MessageBoxA(nullptr, errMsg, "Export Movie (MP4)", MB_OK | MB_ICONERROR);
        return false;
    }
    progWin.setEncoderMode(writer.usedHardware());

    reinterpret_cast<FnVoidThis>(kAddrSimPrepPlay)(simObj, nullptr);
    if (exporter) {
        reinterpret_cast<FnVoidThis>(kAddrExporterPrep)(exporter, nullptr);
    }

    auto getTimeline = []() -> void* {
        void* appCtrl = reinterpret_cast<FnGetPtr0>(kAddrGetAppCtrl)();
        return appCtrl ? reinterpret_cast<FnPtrThis>(kAddrGetTimeline)(appCtrl, nullptr) : nullptr;
    };

    void* tl = getTimeline();
    if (!tl) {
        writer.finalize();
        progWin.close();
        return false;
    }
    void** tlVtbl = *reinterpret_cast<void***>(tl);
    auto tlSetFrame = reinterpret_cast<FnTimelineSetFrame>(tlVtbl[0x58 / 4]);
    auto tlGetFrame = reinterpret_cast<FnTimelineGetFrame>(tlVtbl[0x9C / 4]);

    tlSetFrame(tl, nullptr, startFrame);
    if (progress) {
        void** pv = *reinterpret_cast<void***>(progress);
        if (pv && pv[0x08 / 4]) {
            reinterpret_cast<FnProgSetRange>(pv[0x08 / 4])(progress, nullptr, 0, endFrame - startFrame);
        }
    }

    auto fnExeFree    = *reinterpret_cast<FnExeFree const*>(kIatExeFree);
    auto fnStrCtor    = *reinterpret_cast<FnMsvc8CtorCStr const*>(kIatMsvc8StrCtorCStr);
    auto fnStrDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    auto fnGetVpMgr   = reinterpret_cast<FnGetPtr0>(kAddrGetViewportMgr);
    auto fnCapVpFrame = reinterpret_cast<FnPtrThis>(kAddrCaptureVpFrame);

    // Enable zero-conversion direct top-down BGRA32 capture (skips BGR24 swizzle + double vertical flip!)
    ReEndoMovieBridge::setDirectBGRA(true);

    const size_t frameBytes = static_cast<size_t>(targetW) * static_cast<size_t>(targetH) * 4u;
    std::vector<uint8_t> cacheBuf[2];
    int cacheFrameIdx[2] = { -1, -1 };
    int cacheNextSlot = 0;
    std::vector<uint8_t> blendBuf;
    if (useSlowMo) {
        cacheBuf[0].resize(frameBytes);
        cacheBuf[1].resize(frameBytes);
        blendBuf.resize(frameBytes);
    }

    int lastTimelineMaxFrame = -1;
    bool hitTimelineEnd = false;

    auto captureSimFrameToBgra = [&](int simFrame, uint8_t* outBuf) -> bool {
        tl = getTimeline();
        if (!tl) return false;
        tlSetFrame(tl, nullptr, simFrame);
        int actualFrame = tlGetFrame(tl, nullptr);
        if (lastTimelineMaxFrame >= 0 && simFrame > lastTimelineMaxFrame && actualFrame <= lastTimelineMaxFrame) {
            hitTimelineEnd = true;
            return false;
        }
        if (actualFrame > lastTimelineMaxFrame) lastTimelineMaxFrame = actualFrame;

        void* vpMgr = fnGetVpMgr();
        void* dib = vpMgr ? fnCapVpFrame(reinterpret_cast<uint8_t*>(vpMgr) + 0x180, nullptr) : nullptr;

        bool ok = false;
        uint32_t bgraW = 0, bgraH = 0;
        const uint8_t* directBgra = ReEndoMovieBridge::getOffscreenBGRA(bgraW, bgraH);
        if (directBgra && bgraW == targetW && bgraH == targetH) {
            if (outBuf) {
                memcpy(outBuf, directBgra, frameBytes);
            } else {
                writer.writeFrameFromTopDownBGRA(directBgra, bgraW * 4u);
            }
            ok = true;
        } else if (dib) {
            if (!outBuf) {
                writer.writeFrameFromDib(dib);
                ok = true;
            }
        }
        if (dib && fnExeFree) {
            fnExeFree(dib);
        }
        return ok;
    };

    auto getCachedFrame = [&](int simFrame) -> const uint8_t* {
        if (cacheFrameIdx[0] == simFrame) return cacheBuf[0].data();
        if (cacheFrameIdx[1] == simFrame) return cacheBuf[1].data();
        int slot = cacheNextSlot;
        cacheNextSlot ^= 1;
        if (!captureSimFrameToBgra(simFrame, cacheBuf[slot].data())) {
            cacheFrameIdx[slot] = -1;
            return nullptr;
        }
        cacheFrameIdx[slot] = simFrame;
        return cacheBuf[slot].data();
    };

    int framesDone = 0;
    for (size_t i = 0; i < schedule.size() && !progWin.cancelled(); ++i) {
        double simPos = schedule[i];
        if (!useSlowMo) {
            int targetFrame = static_cast<int>(simPos + 0.5);
            if (!captureSimFrameToBgra(targetFrame, nullptr)) {
                if (hitTimelineEnd) break;
            }
        } else {
            int f0 = static_cast<int>(floor(simPos));
            int f1 = (f0 + 1 < endFrame) ? (f0 + 1) : f0;
            double frac = simPos - static_cast<double>(f0);
            const uint8_t* buf0 = getCachedFrame(f0);
            if (!buf0) {
                if (hitTimelineEnd) break;
                continue;
            }
            if (frac < 0.02 || f1 == f0) {
                writer.writeFrameFromTopDownBGRA(buf0, targetW * 4u);
            } else {
                const uint8_t* buf1 = getCachedFrame(f1);
                if (!buf1) {
                    writer.writeFrameFromTopDownBGRA(buf0, targetW * 4u);
                } else {
                    uint32_t w1 = static_cast<uint32_t>(frac * 256.0 + 0.5);
                    if (w1 > 256u) w1 = 256u;
                    uint32_t w0 = 256u - w1;
                    uint8_t* dst = blendBuf.data();
                    for (size_t b = 0; b < frameBytes; ++b) {
                        dst[b] = static_cast<uint8_t>((buf0[b] * w0 + buf1[b] * w1 + 128u) >> 8);
                    }
                    writer.writeFrameFromTopDownBGRA(dst, targetW * 4u);
                }
            }
        }

        ++framesDone;
        if (progress && fnStrCtor && fnStrDtor) {
            void** pv = *reinterpret_cast<void***>(progress);
            if (pv && pv[0x10 / 4]) {
                alignas(8) uint8_t labelStr[64];
                memset(labelStr, 0, sizeof(labelStr));
                fnStrCtor(labelStr, nullptr, "Exporting MP4...");
                reinterpret_cast<FnProgStep>(pv[0x10 / 4])(progress, nullptr, 1, labelStr);
                fnStrDtor(labelStr, nullptr);
            }
        }
        progWin.update(framesDone);
    }

    ReEndoMovieBridge::setDirectBGRA(false);

    bool wasCancelled = progWin.cancelled();
    if (outCancelled) *outCancelled = wasCancelled;
    if (!wasCancelled) {
        progWin.setFinalizing();
        writer.finalize();
        g_stats.lastUsedHwMp4 = writer.usedHardware();
        InterlockedIncrement(&g_stats.mp4Exports);
    } else {
        writer.abort();
        DeleteFileA(mp4Path.c_str());
    }
    progWin.close();
    return !wasCancelled;
}

static void runMp4Export(void* exporter, const char* rawPath, uint32_t targetW, uint32_t targetH) {
    uint8_t* exp = reinterpret_cast<uint8_t*>(exporter);
    int   startFrame = *reinterpret_cast<const int*>(exp + 0x16C);
    int   endFrame   = *reinterpret_cast<const int*>(exp + 0x170);
    float outFps     = *reinterpret_cast<const float*>(exp + 0x174);
    void* progress   = *reinterpret_cast<void* const*>(exp + 0x424);
    runMp4ExportCore(exporter, rawPath, startFrame, endFrame, outFps, progress, targetW, targetH, true, nullptr);
}

static void runAviExportWithPath(void* exporter, const char* rawPath, int w, int h) {
    auto fnStrCtor = *reinterpret_cast<FnMsvc8CtorCStr const*>(kIatMsvc8StrCtorCStr);
    auto fnStrDtor = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    std::string aviPath = replaceMovieExt(rawPath, ".avi");
    alignas(8) uint8_t strObj[64];
    memset(strObj, 0, sizeof(strObj));
    fnStrCtor(strObj, nullptr, aviPath.c_str());
    g_origExportMovie(exporter, nullptr, strObj, w, h);
    fnStrDtor(strObj, nullptr);
}

// ---- Clean Viewport During Movie Export ----
// Temporarily hides Character Cubes, Events, visual selection highlight, and tool/gizmo
// overlays while exporting a movie — WITHOUT clearing the selection list so Camera Lock
// (Camera Tracking) stays 100% locked — then restores the exact prior state in __finally.
struct MovieCleanViewportState {
    bool  hidCharCubes;
    bool  hidEvents;
    bool  hidHighlight;
    void* savedDepObj;
};

static void* getSelectionMgrFromVmcs(void* vmcs) {
    if (!vmcs) return nullptr;
    void* selWrapper = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(vmcs) + 0x2C);
    if (!selWrapper) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(selWrapper) + 0x04);
}

static void beginCleanViewportForExport(MovieCleanViewportState* st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    g_hideExportOverlays = true;

    __try {
        void* vmcs = reinterpret_cast<FnGetPtr0>(kAddrGetVmcsEngine)();
        if (!vmcs) return;

        auto fnIsVis  = reinterpret_cast<FnIsDisplayVisible>(kAddrIsDisplayVisible);
        auto fnToggle = reinterpret_cast<FnToggleDisplayFlag>(kAddrToggleDisplayFlag);

        if (fnIsVis(vmcs, nullptr, kFlagCharCubes)) {
            fnToggle(vmcs, nullptr, kFlagCharCubes);
            st->hidCharCubes = true;
        }
        if (fnIsVis(vmcs, nullptr, kFlagEvents)) {
            fnToggle(vmcs, nullptr, kFlagEvents);
            st->hidEvents = true;
        }

        // Turn off selection highlight visuals directly on selected objects & their dependents
        // without touching the selection list or firing selection-changed events (preserves Camera Lock!).
        void* selMgr = getSelectionMgrFromVmcs(vmcs);
        if (selMgr) {
            st->savedDepObj = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(selMgr) + 0x04);
            reinterpret_cast<FnVoidThis>(kAddrSelUnhighlightDep)(selMgr, nullptr);
            reinterpret_cast<FnVoidThis>(kAddrSelUnhighlightPrimary)(reinterpret_cast<uint8_t*>(selMgr) + 0x08, nullptr);
            st->hidHighlight = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Never allow clean-viewport prep to abort movie export
    }
}

static void endCleanViewportForExport(MovieCleanViewportState* st) {
    g_hideExportOverlays = false;
    if (!st) return;

    __try {
        void* vmcs = reinterpret_cast<FnGetPtr0>(kAddrGetVmcsEngine)();
        if (vmcs) {
            auto fnToggle = reinterpret_cast<FnToggleDisplayFlag>(kAddrToggleDisplayFlag);

            if (st->hidHighlight) {
                void* selMgr = getSelectionMgrFromVmcs(vmcs);
                if (selMgr) {
                    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(selMgr) + 0x04) = st->savedDepObj;
                    reinterpret_cast<FnVoidThis>(kAddrSelHighlightPrimary)(selMgr, nullptr);
                    reinterpret_cast<FnVoidThis>(kAddrSelHighlightDep)(selMgr, nullptr);
                }
            }
            if (st->hidEvents) {
                fnToggle(vmcs, nullptr, kFlagEvents);
            }
            if (st->hidCharCubes) {
                fnToggle(vmcs, nullptr, kFlagCharCubes);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    st->savedDepObj  = nullptr;
    st->hidCharCubes = false;
    st->hidEvents    = false;
    st->hidHighlight = false;
}

// ---- Hook 5: Tool / Manipulator Gizmo & Selection Marquee Overlay (0x00530520) ----
static void __fastcall hook_RenderToolOverlay(void* self, void* /*edx*/, int renderMode, int pass) {
    if (g_hideExportOverlays) {
        return;
    }
    g_origRenderToolOverlay(self, nullptr, renderMode, pass);
}

// ---- Hook 6: Viewport HUD (0x00534060) — hides XYZ axis gizmo & "Perspective View" label during export ----
static void __fastcall hook_RenderViewportHUD(void* self, void* /*edx*/, void* vpSlot, int renderMode) {
    if (!g_hideExportOverlays) {
        g_origRenderViewportHUD(self, nullptr, vpSlot, renderMode);
        return;
    }
    if (renderMode == 0x1C02 || !self || !vpSlot) {
        return;
    }

    auto fnMatrixMode   = *reinterpret_cast<FnGlMatrixMode const*>(kIatGlMatrixMode);
    auto fnPushMatrix   = *reinterpret_cast<FnGlVoid0 const*>(kIatGlPushMatrix);
    auto fnPopMatrix    = *reinterpret_cast<FnGlVoid0 const*>(kIatGlPopMatrix);
    auto fnLoadIdentity = *reinterpret_cast<FnGlVoid0 const*>(kIatGlLoadIdentity);
    auto fnOrtho        = *reinterpret_cast<FnGlOrtho const*>(kIatGlOrtho);
    if (!fnMatrixMode || !fnPushMatrix || !fnPopMatrix || !fnLoadIdentity || !fnOrtho) {
        g_origRenderViewportHUD(self, nullptr, vpSlot, renderMode);
        return;
    }

    void* cam = *reinterpret_cast<void* const*>(vpSlot);
    double aspect = cam ? *reinterpret_cast<const double*>(reinterpret_cast<const uint8_t*>(cam) + 0xC0) : (16.0 / 9.0);
    if (!(aspect > 0.05 && aspect < 20.0)) aspect = 16.0 / 9.0;

    fnMatrixMode(0x1701); // GL_PROJECTION
    fnPushMatrix();
    fnLoadIdentity();
    fnOrtho(0.0, aspect, 0.0, 1.0, -2.0, 2.0);
    fnMatrixMode(0x1700); // GL_MODELVIEW
    fnLoadIdentity();

    // Preserve camera background plate / film gate (0x005405B0)
    reinterpret_cast<FnVoidThis>(kAddrHudDrawBgPlate)(vpSlot, nullptr);

    // Skip XYZ axis gizmo (0x00540E40) and "Perspective View" / HUD text labels during export

    // Preserve Learning Edition watermark when enabled (0x00540720)
    if (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(self) + 0x490) != 0) {
        reinterpret_cast<FnVoidThis>(kAddrHudDrawWatermark)(vpSlot, nullptr);
    }

    fnMatrixMode(0x1701); // GL_PROJECTION
    fnPopMatrix();
    fnMatrixMode(0x1700); // GL_MODELVIEW
}

// ---- Hook 3: AVIMovieExporter::exportMovie (0x00403F30) ----
static void __fastcall hook_ExportMovie(void* exporter, void* /*edx*/,
                                        const void* filenameStdStr, int width, int height) {
    auto fnStrCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    const char* rawPath = (filenameStdStr && fnStrCStr) ? fnStrCStr(filenameStdStr, nullptr) : nullptr;

    uint32_t maxDim = 4096u;
    uint32_t curW = 0, curH = 0;
    ReEndoMovieBridge::getViewportSize(curW, curH, maxDim);
    if (maxDim < 1920u) maxDim = 4096u;

    MovieCleanViewportState cleanVp;
    memset(&cleanVp, 0, sizeof(cleanVp));

    if (g_selectedFormat == kFmtMp4H264 && rawPath && rawPath[0]) {
        uint32_t outW = g_useCustomRes ? g_selectedW : sanitizeDimension(static_cast<uint32_t>(width > 0 ? width : 1280), maxDim, true);
        uint32_t outH = g_useCustomRes ? g_selectedH : sanitizeDimension(static_cast<uint32_t>(height > 0 ? height : 720), maxDim, false);

        g_realVpW = width;
        g_realVpH = height;
        g_targetW = outW;
        g_targetH = outH;
        g_inMovieExport = true;
        g_stats.lastExportW = outW;
        g_stats.lastExportH = outH;

        beginCleanViewportForExport(&cleanVp);
        __try {
            runMp4Export(exporter, rawPath, outW, outH);
        } __finally {
            g_inMovieExport = false;
            g_targetW = 0;
            g_targetH = 0;
            ReEndoMovieBridge::endCapture();
            endCleanViewportForExport(&cleanVp);
        }
        return;
    }

    // Legacy AVI path (supports both Viewport Size and custom offscreen resolutions!)
    InterlockedIncrement(&g_stats.aviExports);
    int aviW = g_useCustomRes ? static_cast<int>(g_selectedW) : width;
    int aviH = g_useCustomRes ? static_cast<int>(g_selectedH) : height;
    g_stats.lastExportW = static_cast<uint32_t>(aviW > 0 ? aviW : 0);
    g_stats.lastExportH = static_cast<uint32_t>(aviH > 0 ? aviH : 0);

    if (g_useCustomRes && g_selectedW >= 64u && g_selectedH >= 64u) {
        g_realVpW = width;
        g_realVpH = height;
        g_targetW = g_selectedW;
        g_targetH = g_selectedH;
        g_inMovieExport = true;
    }

    beginCleanViewportForExport(&cleanVp);
    __try {
        if (rawPath && rawPath[0]) {
            runAviExportWithPath(exporter, rawPath, aviW, aviH);
        } else {
            g_origExportMovie(exporter, nullptr, filenameStdStr, aviW, aviH);
        }
    } __finally {
        if (g_inMovieExport) {
            g_inMovieExport = false;
            g_targetW = 0;
            g_targetH = 0;
            ReEndoMovieBridge::endCapture();
        }
        endCleanViewportForExport(&cleanVp);
    }
}

// ---- Hook 4: ViewportRenderer::captureDIB (0x00535D70) ----
static void* __fastcall hook_CaptureDIB(void* vpRenderer, void* /*edx*/, int width, int height) {
    if (!g_inMovieExport || g_targetW < 64u || g_targetH < 64u) {
        return g_origCaptureDIB(vpRenderer, nullptr, width, height);
    }

    if (!ReEndoMovieBridge::beginCapture(g_targetW, g_targetH)) {
        return g_origCaptureDIB(vpRenderer, nullptr, width, height);
    }

    void* dib = nullptr;
    __try {
        dib = g_origCaptureDIB(vpRenderer, nullptr,
                               static_cast<int>(g_targetW), static_cast<int>(g_targetH));
        if (dib) {
            InterlockedIncrement(&g_stats.customFrames);
        }
    } __finally {
        ReEndoMovieBridge::suspendCapture();
        if (vpRenderer && g_realVpW > 0 && g_realVpH > 0) {
            reinterpret_cast<FnViewportResize>(kAddrViewportResize)(vpRenderer, nullptr, g_realVpW, g_realVpH);
        }
    }
    return dib;
}

static bool patchMemoryBytes(uintptr_t addr, const void* src, size_t len) {
    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    memcpy(reinterpret_cast<void*>(addr), src, len);
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &dummy);
    return true;
}

template <typename MatchFn, typename DetourFn>
static void install(MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_MOVIE_RES", nullptr, 0) > 0) {
        return;
    }

    // 1. Vtable hooks on ExportDialog::OnInitDialog & OnOK
    auto* slotInit = reinterpret_cast<uintptr_t*>(kVtblSlotExportDlgOnInit);
    auto* slotOK   = reinterpret_cast<uintptr_t*>(kVtblSlotExportDlgOnOK);
    if (*slotInit == kAddrOrigExportDlgOnInit && *slotOK == kAddrOrigExportDlgOnOK) {
        DWORD old1 = 0, old2 = 0, dummy = 0;
        if (VirtualProtect(slotInit, sizeof(uintptr_t), PAGE_READWRITE, &old1)) {
            if (VirtualProtect(slotOK, sizeof(uintptr_t), PAGE_READWRITE, &old2)) {
                g_origOnInit = reinterpret_cast<FnExportDlgOnInit>(*slotInit);
                g_origOnOK   = reinterpret_cast<FnExportDlgOnOK>(*slotOK);
                *slotInit = reinterpret_cast<uintptr_t>(&hook_ExportDlgOnInit);
                *slotOK   = reinterpret_cast<uintptr_t>(&hook_ExportDlgOnOK);
                VirtualProtect(slotOK, sizeof(uintptr_t), old2, &dummy);
                g_stats.dlgHooksActive = true;
            }
            VirtualProtect(slotInit, sizeof(uintptr_t), old1, &dummy);
        }
    }

    // 2. Detour AVIMovieExporter::exportMovie (0x00403F30) and ViewportRenderer::captureDIB (0x00535D70)
    static const uint8_t kSigExportMovie[7] = { 0x6A, 0xFF, 0x68, 0xF9, 0x56, 0x8B, 0x00 };
    static const uint8_t kSigCaptureDIB[7]  = { 0x6A, 0xFF, 0x68, 0xC8, 0x33, 0x8A, 0x00 };
    if (g_stats.dlgHooksActive &&
        matchBytes(kAddrExportMovie, kSigExportMovie, sizeof(kSigExportMovie)) &&
        matchBytes(kAddrCaptureDIB, kSigCaptureDIB, sizeof(kSigCaptureDIB))) {
        void* trExport = nullptr;
        void* trCap    = nullptr;
        bool ok1 = writeJumpDetour(kAddrExportMovie, reinterpret_cast<void*>(&hook_ExportMovie), 7, &trExport);
        bool ok2 = writeJumpDetour(kAddrCaptureDIB,  reinterpret_cast<void*>(&hook_CaptureDIB),  7, &trCap);
        g_origExportMovie = reinterpret_cast<FnExportMovie>(trExport);
        g_origCaptureDIB  = reinterpret_cast<FnCaptureDIB>(trCap);
        g_stats.captureHooksActive = (ok1 && ok2);
    }

    // 2b. Detour Tool/Gizmo overlay render (0x00530520) so gizmos hide during movie export
    static const uint8_t kSigToolOverlay[6] = { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C };
    if (g_stats.captureHooksActive &&
        matchBytes(kAddrRenderToolOverlay, kSigToolOverlay, sizeof(kSigToolOverlay))) {
        void* trOverlay = nullptr;
        if (writeJumpDetour(kAddrRenderToolOverlay, reinterpret_cast<void*>(&hook_RenderToolOverlay), 6, &trOverlay)) {
            g_origRenderToolOverlay = reinterpret_cast<FnRenderToolOverlay>(trOverlay);
        }
    }

    // 2c. Detour Viewport HUD render (0x00534060) so XYZ axis gizmo & "Perspective View" label hide during movie export
    static const uint8_t kSigViewportHud[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xC0 };
    if (g_stats.captureHooksActive &&
        matchBytes(kAddrRenderViewportHUD, kSigViewportHud, sizeof(kSigViewportHud))) {
        void* trHud = nullptr;
        if (writeJumpDetour(kAddrRenderViewportHUD, reinterpret_cast<void*>(&hook_RenderViewportHUD), 6, &trHud)) {
            g_origRenderViewportHUD = reinterpret_cast<FnRenderViewportHUD>(trHud);
        }
    }

    // 3. Patch Export Movie Save dialog to default to "MP4 Video (*.mp4)" (in-memory only!)
    static const char kOldFilter[] = "AVI Files (*.avi)|*.avi|";
    static const char kNewFilter[] = "MP4 Video (*.mp4)|*.mp4|";
    static const char kOldDefExt[] = "avi";
    static const char kNewDefExt[] = "mp4";
    static const uint8_t kSigPushAvi[5] = { 0x68, 0x24, 0xEE, 0x92, 0x00 };
    if (g_stats.captureHooksActive &&
        matchBytes(kAddrMovieFilterLit, reinterpret_cast<const uint8_t*>(kOldFilter), sizeof(kOldFilter)) &&
        matchBytes(kAddrMovieDefExtLit, reinterpret_cast<const uint8_t*>(kOldDefExt), sizeof(kOldDefExt)) &&
        matchBytes(kAddrMovieExtCheckPush, kSigPushAvi, sizeof(kSigPushAvi))) {
        uintptr_t mp4Ptr = reinterpret_cast<uintptr_t>(kExtMp4Upper);
        bool p1 = patchMemoryBytes(kAddrMovieFilterLit, kNewFilter, sizeof(kNewFilter));
        bool p2 = patchMemoryBytes(kAddrMovieDefExtLit, kNewDefExt, sizeof(kNewDefExt));
        bool p3 = patchMemoryBytes(kAddrMovieExtCheckPush + 1, &mp4Ptr, sizeof(mp4Ptr));
        if (p3) {
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(kAddrMovieExtCheckPush), 5);
        }
        g_stats.saveDlgPatched = (p1 && p2 && p3);
    }

    g_stats.active = (g_stats.dlgHooksActive && g_stats.captureHooksActive);
}

static int sehGetSimFrameCount() {
    __try {
        void* world = reinterpret_cast<FnGetPtr0>(kAddrGetWorld)();
        if (!world) return 0;
        void* simObj = reinterpret_cast<uint8_t*>(world) + 0x168;
        return reinterpret_cast<FnTimelineGetFrame>(kAddrSimGetFrameCount)(simObj, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool exportCurrentSceneToMp4(const char* mp4Path, int startFrame, int endFrame,
                                    float outFps, uint32_t reqW, uint32_t reqH,
                                    bool* outCancelled) {
    if (outCancelled) *outCancelled = false;
    if (!mp4Path || !mp4Path[0]) return false;

    uint32_t curW = 1280u, curH = 720u, maxDim = 4096u;
    ReEndoMovieBridge::getViewportSize(curW, curH, maxDim);
    if (maxDim < 1920u) maxDim = 4096u;
    if (curW < 64u) curW = 1280u;
    if (curH < 64u) curH = 720u;

    uint32_t outW = (reqW >= 64u) ? sanitizeDimension(reqW, maxDim, true)  : sanitizeDimension(curW, maxDim, true);
    uint32_t outH = (reqH >= 64u) ? sanitizeDimension(reqH, maxDim, false) : sanitizeDimension(curH, maxDim, false);

    if (endFrame <= startFrame) {
        int totalF = sehGetSimFrameCount();
        if (totalF <= 1) totalF = 120;
        startFrame = 0;
        endFrame = totalF;
    }

    MovieCleanViewportState cleanVp;
    memset(&cleanVp, 0, sizeof(cleanVp));

    g_realVpW = static_cast<int>(curW);
    g_realVpH = static_cast<int>(curH);
    g_targetW = outW;
    g_targetH = outH;
    g_inMovieExport = true;
    g_stats.lastExportW = outW;
    g_stats.lastExportH = outH;

    bool ok = false;
    beginCleanViewportForExport(&cleanVp);
    __try {
        ok = runMp4ExportCore(nullptr, mp4Path, startFrame, endFrame, outFps, nullptr,
                              outW, outH, false, outCancelled);
    } __finally {
        g_inMovieExport = false;
        g_targetW = 0;
        g_targetH = 0;
        ReEndoMovieBridge::endCapture();
        endCleanViewportForExport(&cleanVp);
    }
    return ok;
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "movieResActive=%d dlgHooks=%d capHooks=%d saveDlgMp4=%d dialogs=%ld mp4Exports=%ld "
             "aviExports=%ld frames=%ld lastW=%u lastH=%u hwMp4=%d",
             g_stats.active ? 1 : 0,
             g_stats.dlgHooksActive ? 1 : 0,
             g_stats.captureHooksActive ? 1 : 0,
             g_stats.saveDlgPatched ? 1 : 0,
             g_stats.dialogsCustomized,
             g_stats.mp4Exports,
             g_stats.aviExports,
             g_stats.customFrames,
             g_stats.lastExportW,
             g_stats.lastExportH,
             g_stats.lastUsedHwMp4 ? 1 : 0);
}

} // namespace EndorphinMovieRes
