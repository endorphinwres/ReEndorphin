#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace EndorphinShatter {

// Verified Endorphin 2.7.1.7332 addresses (Ghidra)
static constexpr uintptr_t kAddrGetWorld        = 0x00594000; // __cdecl void*() -> World*
static constexpr uintptr_t kAddrGetNodeDispName = 0x00584A10; // __thiscall const msvc8_str*(void* node)
static constexpr uintptr_t kAddrGeomSetParam0   = 0x005B1BE0; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kAddrGeomSetParam1   = 0x005B1CA0; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kAddrGeomSetParam2   = 0x005B1D60; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kPtrFrameTimeGlobal  = 0x00B40640; // DAT_00b40640 passed to Spatial::vtable[3]
static constexpr uintptr_t kIatMsvc8StrCStr     = 0x00924FF0; // msvcp80!std::string::c_str()
static constexpr uintptr_t kIatMsvc8StrAssign   = 0x00924FDC; // msvcp80!std::string::operator=(const char*)

static constexpr UINT      kCmdCreateBoxMassObj = 0x015D;     // Environment -> Create Box Mass Object
static constexpr int       kGeomTypeCuboid      = 2;

typedef void*       (__cdecl    *FnGetWorld)();
typedef const void* (__fastcall *FnGetDispName)(void* node, void* edx);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void*       (__fastcall *FnMsvc8Assign)(void* str, void* edx, const char* s);
typedef float*      (__fastcall *FnSpatialGetTM)(void* spatial, void* edx, uint32_t frameArg);
typedef void        (__fastcall *FnGeomSetParam)(void* geom, void* edx, float val);

struct BoxTargetInfo {
    void*       metaBody = nullptr;
    std::string name;
    float       w = 1.0f, h = 1.0f, d = 1.0f;
    float       density = 100.0f;
};

static std::vector<BoxTargetInfo> g_targets;

static inline bool isTreeNil(const uint8_t* node, const uint8_t* head) {
    return !node || node == head || node[0x2D] != 0;
}

static inline const uint8_t* treeNext(const uint8_t* node, const uint8_t* head) {
    const uint8_t* right = *reinterpret_cast<const uint8_t* const*>(node + 0x08);
    if (!isTreeNil(right, head)) {
        const uint8_t* cur = right;
        for (int g = 0; g < 65536; ++g) {
            const uint8_t* left = *reinterpret_cast<const uint8_t* const*>(cur + 0x00);
            if (isTreeNil(left, head)) break;
            cur = left;
        }
        return cur;
    }
    const uint8_t* cur = node;
    const uint8_t* par = *reinterpret_cast<const uint8_t* const*>(cur + 0x04);
    for (int g = 0; g < 65536 && !isTreeNil(par, head); ++g) {
        const uint8_t* parRight = *reinterpret_cast<const uint8_t* const*>(par + 0x08);
        if (cur != parRight) break;
        cur = par;
        par = *reinterpret_cast<const uint8_t* const*>(cur + 0x04);
    }
    return par;
}

static const char* sehGetNodeName(void* node) {
    if (!node) return nullptr;
    __try {
        auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        if (!fnCStr) return nullptr;
        const void* nameStr = reinterpret_cast<FnGetDispName>(kAddrGetNodeDispName)(node, nullptr);
        if (!nameStr) return nullptr;
        return fnCStr(nameStr, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* sehGetActiveEnvChar() {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return nullptr;
        void* envHolder = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!envHolder) return nullptr;
        return *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(envHolder) + 0x24);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void collectEnvMetaBodies(void* envChar, std::vector<void*>& out) {
    out.clear();
    if (!envChar) return;
    __try {
        const uint8_t* base = reinterpret_cast<const uint8_t*>(envChar);
        const uint8_t* head = *reinterpret_cast<const uint8_t* const*>(base + 0x598 + 0x04);
        if (!head) return;
        const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(head + 0x00);
        for (int guard = 0; guard < 16384 && !isTreeNil(cur, head); ++guard) {
            void* mb = *reinterpret_cast<void* const*>(cur + 0x28);
            if (mb) out.push_back(mb);
            cur = treeNext(cur, head);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool sehReadMetaBodyTM(void* metaBody, float outTM[16]) {
    if (!metaBody || !outTM) return false;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(metaBody);
        void* spatial = base + 4;
        void** spVtbl = *reinterpret_cast<void***>(spatial);
        if (!spVtbl) return false;
        uint32_t frameArg = *reinterpret_cast<const uint32_t*>(kPtrFrameTimeGlobal);
        float* tm = spVtbl[2] ? reinterpret_cast<FnSpatialGetTM>(spVtbl[2])(spatial, nullptr, frameArg) : nullptr;
        if (!tm && spVtbl[3]) tm = reinterpret_cast<FnSpatialGetTM>(spVtbl[3])(spatial, nullptr, frameArg);
        if (!tm) return false;
        memcpy(outTM, tm, 64);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehWriteMetaBodyTM(void* metaBody, const float inTM[16]) {
    if (!metaBody || !inTM) return false;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(metaBody);
        void* spatial = base + 4;
        void** spVtbl = *reinterpret_cast<void***>(spatial);
        if (!spVtbl || !spVtbl[3]) return false;
        uint32_t frameArg = *reinterpret_cast<const uint32_t*>(kPtrFrameTimeGlobal);
        float* tm = reinterpret_cast<FnSpatialGetTM>(spVtbl[3])(spatial, nullptr, frameArg);
        if (!tm) return false;
        memcpy(tm, inTM, 64);
        *reinterpret_cast<uint32_t*>(base + 0xEC) = 2;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void sehApplyBoxDimsToMetaBody(void* metaBody, float w, float h, float d, float density, const char* matName) {
    if (!metaBody) return;
    __try {
        auto fnSet0 = reinterpret_cast<FnGeomSetParam>(kAddrGeomSetParam0);
        auto fnSet1 = reinterpret_cast<FnGeomSetParam>(kAddrGeomSetParam1);
        auto fnSet2 = reinterpret_cast<FnGeomSetParam>(kAddrGeomSetParam2);

        uint8_t* mb = reinterpret_cast<uint8_t*>(metaBody);
        uint8_t* inertial = *reinterpret_cast<uint8_t**>(mb + 0x158);
        if (inertial) {
            void* geom = inertial + 0x24;
            if (*reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(geom) + 0x08) == kGeomTypeCuboid) {
                fnSet0(geom, nullptr, w);
                fnSet1(geom, nullptr, h);
                fnSet2(geom, nullptr, d);
            }
            if (density > 0.0f) {
                *reinterpret_cast<float*>(inertial + 0x70) = density;
            }
        }

        const uint8_t* colHead = *reinterpret_cast<const uint8_t* const*>(mb + 0x15C + 0x04);
        if (colHead) {
            auto fnAssign = *reinterpret_cast<FnMsvc8Assign const*>(kIatMsvc8StrAssign);
            const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(colHead + 0x00);
            for (int g = 0; g < 128 && !isTreeNil(cur, colHead); ++g) {
                uint8_t* cm = *reinterpret_cast<uint8_t* const*>(cur + 0x28);
                if (cm) {
                    uint8_t* cmGeom = *reinterpret_cast<uint8_t**>(cm + 0x15C);
                    if (cmGeom && *reinterpret_cast<int*>(cmGeom + 0x08) == kGeomTypeCuboid) {
                        fnSet0(cmGeom, nullptr, w);
                        fnSet1(cmGeom, nullptr, h);
                        fnSet2(cmGeom, nullptr, d);
                    }
                    if (matName && matName[0] && fnAssign) {
                        fnAssign(cm + 0x17C, nullptr, matName);
                    }
                }
                cur = treeNext(cur, colHead);
            }
        }

        const uint8_t* gfxHead = *reinterpret_cast<const uint8_t* const*>(mb + 0x174 + 0x04);
        if (gfxHead) {
            const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(gfxHead + 0x00);
            for (int g = 0; g < 128 && !isTreeNil(cur, gfxHead); ++g) {
                uint8_t* gd = *reinterpret_cast<uint8_t* const*>(cur + 0x28);
                if (gd) {
                    uint8_t* gdGeom = *reinterpret_cast<uint8_t**>(gd + 0x15C);
                    if (gdGeom && *reinterpret_cast<int*>(gdGeom + 0x08) == kGeomTypeCuboid) {
                        fnSet0(gdGeom, nullptr, w);
                        fnSet1(gdGeom, nullptr, h);
                        fnSet2(gdGeom, nullptr, d);
                    }
                }
                cur = treeNext(cur, gfxHead);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void sehReadFirstColMaterial(void* metaBody, char* outBuf, size_t cap) {
    if (outBuf && cap > 0) outBuf[0] = '\0';
    if (!metaBody || !outBuf || cap == 0) return;
    __try {
        auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        if (!fnCStr) return;
        uint8_t* mb = reinterpret_cast<uint8_t*>(metaBody);
        const uint8_t* colHead = *reinterpret_cast<const uint8_t* const*>(mb + 0x15C + 0x04);
        if (!colHead) return;
        const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(colHead + 0x00);
        if (!isTreeNil(cur, colHead)) {
            uint8_t* cm = *reinterpret_cast<uint8_t* const*>(cur + 0x28);
            if (cm) {
                const char* s = fnCStr(cm + 0x17C, nullptr);
                if (s && s[0]) strncpy_s(outBuf, cap, s, _TRUNCATE);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void sehHideOriginalMetaBody(void* metaBody) {
    if (!metaBody) return;
    __try {
        float tm[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-50.0f,0,1 };
        if (sehReadMetaBodyTM(metaBody, tm)) tm[13] = -50.0f;
        sehWriteMetaBodyTM(metaBody, tm);

        uint8_t* mb = reinterpret_cast<uint8_t*>(metaBody);
        uint8_t* inertial = *reinterpret_cast<uint8_t**>(mb + 0x158);
        if (inertial) *reinterpret_cast<uint8_t*>(inertial + 0x24 + 0x44) = 0;

        const uint8_t* colHead = *reinterpret_cast<const uint8_t* const*>(mb + 0x15C + 0x04);
        if (colHead) {
            const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(colHead + 0x00);
            for (int g = 0; g < 64 && !isTreeNil(cur, colHead); ++g) {
                uint8_t* cm = *reinterpret_cast<uint8_t* const*>(cur + 0x28);
                if (cm) {
                    uint8_t* cmGeom = *reinterpret_cast<uint8_t**>(cm + 0x15C);
                    if (cmGeom) *reinterpret_cast<uint8_t*>(cmGeom + 0x44) = 0;
                }
                cur = treeNext(cur, colHead);
            }
        }
        const uint8_t* gfxHead = *reinterpret_cast<const uint8_t* const*>(mb + 0x174 + 0x04);
        if (gfxHead) {
            const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(gfxHead + 0x00);
            for (int g = 0; g < 64 && !isTreeNil(cur, gfxHead); ++g) {
                uint8_t* gd = *reinterpret_cast<uint8_t* const*>(cur + 0x28);
                if (gd) {
                    uint8_t* gdGeom = *reinterpret_cast<uint8_t**>(gd + 0x15C);
                    if (gdGeom) *reinterpret_cast<uint8_t*>(gdGeom + 0x44) = 0;
                }
                cur = treeNext(cur, gfxHead);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool sehReadBoxDims(void* mb, float& w, float& h, float& d, float& density) {
    if (!mb) return false;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(mb);
        uint8_t* inertial = *reinterpret_cast<uint8_t**>(base + 0x158);
        if (!inertial) return false;
        uint8_t* geom = inertial + 0x24;
        if (*reinterpret_cast<int*>(geom + 0x08) != kGeomTypeCuboid) return false;
        if (*reinterpret_cast<uint8_t*>(geom + 0x44) == 0) return false;
        w       = *reinterpret_cast<float*>(geom + 0x10);
        h       = *reinterpret_cast<float*>(geom + 0x14);
        d       = *reinterpret_cast<float*>(geom + 0x18);
        density = *reinterpret_cast<float*>(inertial + 0x70);
        return (w > 0.001f && h > 0.001f && d > 0.001f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void refreshBoxTargets() {
    g_targets.clear();
    void* envChar = sehGetActiveEnvChar();
    if (!envChar) return;
    std::vector<void*> mbs;
    collectEnvMetaBodies(envChar, mbs);

    for (void* mb : mbs) {
        const char* nm = sehGetNodeName(mb);
        if (!nm || !nm[0] || _stricmp(nm, "background") == 0) continue;
        float w = 0.0f, h = 0.0f, d = 0.0f, density = 100.0f;
        if (sehReadBoxDims(mb, w, h, d, density)) {
            g_targets.push_back({ mb, nm, w, h, d, density });
        }
    }
}

static bool performSplitBox(HWND ownerHwnd, const BoxTargetInfo& target,
                            int nx, int ny, int nz, std::string& outStatus) {
    if (!ownerHwnd || !target.metaBody) {
        outStatus = "No Box Mass Object selected.";
        return false;
    }
    nx = std::max(1, std::min(8, nx));
    ny = std::max(1, std::min(6, ny));
    nz = std::max(1, std::min(8, nz));
    int total = nx * ny * nz;
    if (total < 2 || total > 48) {
        outStatus = "Piece count must be between 2 and 48.";
        return false;
    }

    void* envChar = sehGetActiveEnvChar();
    if (!envChar) {
        outStatus = "No active Environment found.";
        return false;
    }

    float srcTM[16] = {};
    if (!sehReadMetaBodyTM(target.metaBody, srcTM)) {
        outStatus = "Failed to read target transform.";
        return false;
    }

    char matBuf[128] = {};
    sehReadFirstColMaterial(target.metaBody, matBuf, sizeof(matBuf));

    const float gap = 0.002f;
    const float sx = target.w / static_cast<float>(nx);
    const float sy = target.h / static_cast<float>(ny);
    const float sz = target.d / static_cast<float>(nz);
    const float pw = std::max(0.01f, sx - gap);
    const float ph = std::max(0.01f, sy - gap);
    const float pd = std::max(0.01f, sz - gap);

    const float Xx = srcTM[0], Xy = srcTM[1], Xz = srcTM[2];
    const float Yx = srcTM[4], Yy = srcTM[5], Yz = srcTM[6];
    const float Zx = srcTM[8], Zy = srcTM[9], Zz = srcTM[10];
    const float Px = srcTM[12], Py = srcTM[13], Pz = srcTM[14];

    std::vector<void*> beforeMbs, afterMbs;
    int created = 0;

    for (int ix = 0; ix < nx; ++ix) {
        float cx = -target.w * 0.5f + (static_cast<float>(ix) + 0.5f) * sx;
        for (int iy = 0; iy < ny; ++iy) {
            float cy = -target.h * 0.5f + (static_cast<float>(iy) + 0.5f) * sy;
            for (int iz = 0; iz < nz; ++iz) {
                float cz = -target.d * 0.5f + (static_cast<float>(iz) + 0.5f) * sz;

                collectEnvMetaBodies(envChar, beforeMbs);
                std::unordered_set<void*> seen(beforeMbs.begin(), beforeMbs.end());

                SendMessageA(ownerHwnd, WM_COMMAND, kCmdCreateBoxMassObj, 0);

                collectEnvMetaBodies(envChar, afterMbs);
                void* newMb = nullptr;
                for (void* mb : afterMbs) {
                    if (seen.find(mb) == seen.end()) {
                        newMb = mb;
                        break;
                    }
                }
                if (!newMb) goto done;

                float pieceTM[16];
                memcpy(pieceTM, srcTM, sizeof(pieceTM));
                pieceTM[12] = Px + cx * Xx + cy * Yx + cz * Zx;
                pieceTM[13] = Py + cx * Xy + cy * Yy + cz * Zy;
                pieceTM[14] = Pz + cx * Xz + cy * Yz + cz * Zz;

                sehWriteMetaBodyTM(newMb, pieceTM);
                sehApplyBoxDimsToMetaBody(newMb, pw, ph, pd, target.density, matBuf);
                ++created;
            }
        }
    }

done:
    if (created == 0) {
        outStatus = "Could not create Box Mass Objects.";
        return false;
    }

    sehHideOriginalMetaBody(target.metaBody);

    char msg[160];
    snprintf(msg, sizeof(msg), "Split %s into %d Mass Objects.", target.name.c_str(), created);
    outStatus = msg;
    return true;
}

// ============================================================================
// Compact Property Editor-Themed Split Box Mass Object Panel (1:1 #626675)
// ============================================================================
static constexpr COLORREF kColOuterBdr   = RGB(105, 105, 105);
static constexpr COLORREF kColBevelWhite = RGB(255, 255, 255);
static constexpr COLORREF kColTitleLeft  = RGB(48, 50, 56);
static constexpr COLORREF kColTitleRight = RGB(98, 102, 117);
static constexpr COLORREF kColSectBg     = RGB(77, 79, 86);
static constexpr COLORREF kColRowBg      = RGB(98, 102, 117);
static constexpr COLORREF kColBtnBg      = RGB(86, 90, 104);
static constexpr COLORREF kColBtnPress   = RGB(68, 72, 84);
static constexpr COLORREF kColAccentBg   = RGB(71, 106, 150);
static constexpr COLORREF kColTextMain   = RGB(242, 244, 248);

static constexpr int kCtlComboTarget = 301;
static constexpr int kCtlBtnRefresh  = 302;
static constexpr int kCtlComboNx     = 303;
static constexpr int kCtlComboNy     = 304;
static constexpr int kCtlComboNz     = 305;
static constexpr int kCtlLblCount    = 306;
static constexpr int kCtlBtnSplit    = 307;
static constexpr int kCtlLblStatus   = 308;

static constexpr int kWinW = 360;
static constexpr int kWinH = 196;

static HWND   g_hwnd        = nullptr;
static HWND   g_ownerHwnd   = nullptr;
static HFONT  g_font        = nullptr;
static HFONT  g_fontBold    = nullptr;
static HBRUSH g_brRowBg     = nullptr;
static bool   g_winClassReg = false;

static void updatePieceCountLabel() {
    if (!g_hwnd) return;
    int nx = static_cast<int>(SendDlgItemMessageA(g_hwnd, kCtlComboNx, CB_GETCURSEL, 0, 0)) + 1;
    int ny = static_cast<int>(SendDlgItemMessageA(g_hwnd, kCtlComboNy, CB_GETCURSEL, 0, 0)) + 1;
    int nz = static_cast<int>(SendDlgItemMessageA(g_hwnd, kCtlComboNz, CB_GETCURSEL, 0, 0)) + 1;
    int tot = nx * ny * nz;
    char buf[64];
    if (tot > 48) snprintf(buf, sizeof(buf), "Total: %d pcs (max 48!)", tot);
    else          snprintf(buf, sizeof(buf), "Total: %d pieces", tot);
    SetDlgItemTextA(g_hwnd, kCtlLblCount, buf);
}

static void syncTargetCombo() {
    if (!g_hwnd) return;
    refreshBoxTargets();
    HWND hCb = GetDlgItem(g_hwnd, kCtlComboTarget);
    SendMessageA(hCb, CB_RESETCONTENT, 0, 0);
    if (g_targets.empty()) {
        SendMessageA(hCb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("(No Box Mass Objects in Environment)"));
        SendMessageA(hCb, CB_SETCURSEL, 0, 0);
        return;
    }
    for (const auto& t : g_targets) {
        char line[128];
        snprintf(line, sizeof(line), "%s  (%.2f x %.2f x %.2fm)", t.name.c_str(), t.w, t.h, t.d);
        SendMessageA(hCb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line));
    }
    SendMessageA(hCb, CB_SETCURSEL, 0, 0);
}

static void drawOwnerButton(DRAWITEMSTRUCT* dis) {
    HDC hdc = dis->hDC;
    RECT r = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool isPrimary = (dis->CtlID == kCtlBtnSplit);
    COLORREF bg = pressed ? kColBtnPress : (isPrimary ? kColAccentBg : kColBtnBg);
    HBRUSH br = CreateSolidBrush(bg);
    FillRect(hdc, &r, br);
    DeleteObject(br);
    HPEN pen = CreatePen(PS_SOLID, 1, kColSectBg);
    HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, pen));
    HBRUSH oldBr = static_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
    Rectangle(hdc, r.left, r.top, r.right, r.bottom);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
    char txt[64] = {};
    GetWindowTextA(dis->hwndItem, txt, sizeof(txt));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColTextMain);
    HFONT oldF = static_cast<HFONT>(SelectObject(hdc, isPrimary ? g_fontBold : g_font));
    DrawTextA(hdc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);
}

static void paintThemedWindow(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);

    HBRUSH bgBr = CreateSolidBrush(kColRowBg);
    FillRect(hdc, &rc, bgBr);
    DeleteObject(bgBr);

    RECT tr = { 2, 2, rc.right - 2, 22 };
    int tw = tr.right - tr.left;
    for (int x = 0; x < tw; ++x) {
        float t = (tw > 1) ? static_cast<float>(x) / static_cast<float>(tw - 1) : 0.0f;
        int cr = static_cast<int>(GetRValue(kColTitleLeft) + t * (GetRValue(kColTitleRight) - GetRValue(kColTitleLeft)));
        int cg = static_cast<int>(GetGValue(kColTitleLeft) + t * (GetGValue(kColTitleRight) - GetGValue(kColTitleLeft)));
        int cb = static_cast<int>(GetBValue(kColTitleLeft) + t * (GetBValue(kColTitleRight) - GetBValue(kColTitleLeft)));
        RECT col = { tr.left + x, tr.top, tr.left + x + 1, tr.bottom };
        HBRUSH sb = CreateSolidBrush(RGB(cr, cg, cb));
        FillRect(hdc, &col, sb);
        DeleteObject(sb);
    }

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColTextMain);
    HFONT oldF = static_cast<HFONT>(SelectObject(hdc, g_font));
    RECT titleTxt = { 8, 2, rc.right - 26, 22 };
    DrawTextA(hdc, "Split Box Mass Object", -1, &titleTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT closeTxt = { rc.right - 22, 2, rc.right - 4, 22 };
    DrawTextA(hdc, "x", -1, &closeTxt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    auto drawSection = [&](int y, const char* label) {
        RECT sr = { 6, y, rc.right - 6, y + 18 };
        HBRUSH sb = CreateSolidBrush(kColSectBg);
        FillRect(hdc, &sr, sb);
        DeleteObject(sb);
        RECT st = { 10, y, rc.right - 10, y + 18 };
        SelectObject(hdc, g_fontBold);
        DrawTextA(hdc, label, -1, &st, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    };
    drawSection(28, "Target Box Mass Object");
    drawSection(82, "Split Grid");

    SelectObject(hdc, oldF);

    auto drawRectOutline = [&](int inset, COLORREF c) {
        HPEN p = CreatePen(PS_SOLID, 1, c);
        HPEN op = static_cast<HPEN>(SelectObject(hdc, p));
        HBRUSH ob = static_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
        Rectangle(hdc, inset, inset, rc.right - inset, rc.bottom - inset);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(p);
    };
    drawRectOutline(0, kColOuterBdr);
    drawRectOutline(1, kColBevelWhite);

    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK splitBoxWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        paintThemedWindow(hwnd);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        SetTextColor(hdc, kColTextMain);
        SetBkColor(hdc, kColRowBg);
        return reinterpret_cast<LRESULT>(g_brRowBg);
    }
    case WM_DRAWITEM:
        if (lp) {
            drawOwnerButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp));
            return TRUE;
        }
        break;
    case WM_NCHITTEST: {
        POINT pt = { static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
        ScreenToClient(hwnd, &pt);
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (pt.y >= 0 && pt.y <= 22 && pt.x < rc.right - 24) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_LBUTTONUP: {
        int x = static_cast<short>(LOWORD(lp));
        int y = static_cast<short>(HIWORD(lp));
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (y >= 0 && y <= 22 && x >= rc.right - 24) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if ((id == kCtlComboNx || id == kCtlComboNy || id == kCtlComboNz) && code == CBN_SELCHANGE) {
            updatePieceCountLabel();
            return 0;
        }
        if (id == kCtlBtnRefresh && code == BN_CLICKED) {
            syncTargetCombo();
            SetDlgItemTextA(hwnd, kCtlLblStatus, "Refreshed Environment Box Mass Objects.");
            return 0;
        }
        if (id == kCtlBtnSplit && code == BN_CLICKED) {
            int sel = static_cast<int>(SendDlgItemMessageA(hwnd, kCtlComboTarget, CB_GETCURSEL, 0, 0));
            if (sel < 0 || sel >= static_cast<int>(g_targets.size())) {
                SetDlgItemTextA(hwnd, kCtlLblStatus, "Select a Box Mass Object first (click Refresh).");
                return 0;
            }
            int nx = static_cast<int>(SendDlgItemMessageA(hwnd, kCtlComboNx, CB_GETCURSEL, 0, 0)) + 1;
            int ny = static_cast<int>(SendDlgItemMessageA(hwnd, kCtlComboNy, CB_GETCURSEL, 0, 0)) + 1;
            int nz = static_cast<int>(SendDlgItemMessageA(hwnd, kCtlComboNz, CB_GETCURSEL, 0, 0)) + 1;

            std::string status;
            performSplitBox(g_ownerHwnd, g_targets[static_cast<size_t>(sel)], nx, ny, nz, status);
            SetDlgItemTextA(hwnd, kCtlLblStatus, status.c_str());
            syncTargetCombo();
            if (g_ownerHwnd) InvalidateRect(g_ownerHwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void showPanel(HWND ownerHwnd) {
    g_ownerHwnd = ownerHwnd;
    if (!g_font) {
        g_font = CreateFontA(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
        g_fontBold = CreateFontA(-11, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
        g_brRowBg = CreateSolidBrush(kColRowBg);
    }
    if (!g_winClassReg) {
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = splitBoxWndProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.lpszClassName = "ReEndoSplitBoxPanel";
        RegisterClassA(&wc);
        g_winClassReg = true;
    }
    if (!g_hwnd) {
        RECT orRc = { 200, 140, 1000, 700 };
        if (ownerHwnd) GetWindowRect(ownerHwnd, &orRc);
        g_hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, "ReEndoSplitBoxPanel", "Split Box Mass Object",
                                 WS_POPUP | WS_VISIBLE, orRc.left + 80, orRc.top + 80, kWinW, kWinH,
                                 ownerHwnd, nullptr, GetModuleHandleA(nullptr), nullptr);

        auto addCtl = [&](const char* cls, const char* txt, DWORD style, int cx, int cy, int cw, int ch, int id) -> HWND {
            HWND h = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                     cx, cy, cw, ch, g_hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     GetModuleHandleA(nullptr), nullptr);
            SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
            return h;
        };

        addCtl("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 10, 52, 268, 160, kCtlComboTarget);
        addCtl("BUTTON", "Refresh", BS_OWNERDRAW, 284, 52, 64, 22, kCtlBtnRefresh);

        addCtl("STATIC", "X:", 0, 12, 110, 16, 16, 0);
        HWND hNx = addCtl("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 28, 106, 44, 160, kCtlComboNx);
        addCtl("STATIC", "Y:", 0, 80, 110, 16, 16, 0);
        HWND hNy = addCtl("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 96, 106, 44, 160, kCtlComboNy);
        addCtl("STATIC", "Z:", 0, 148, 110, 16, 16, 0);
        HWND hNz = addCtl("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 164, 106, 44, 160, kCtlComboNz);
        addCtl("STATIC", "Total: 12 pieces", 0, 218, 110, 132, 16, kCtlLblCount);

        for (int i = 1; i <= 8; ++i) {
            char b[8]; snprintf(b, sizeof(b), "%d", i);
            SendMessageA(hNx, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(b));
            SendMessageA(hNz, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(b));
            if (i <= 6) SendMessageA(hNy, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(b));
        }
        SendMessageA(hNx, CB_SETCURSEL, 3, 0); // 4
        SendMessageA(hNy, CB_SETCURSEL, 0, 0); // 1
        SendMessageA(hNz, CB_SETCURSEL, 2, 0); // 3

        addCtl("BUTTON", "Split Box", BS_OWNERDRAW, 10, 138, 338, 26, kCtlBtnSplit);
        addCtl("STATIC", "Pick a Box Mass Object & click Split Box.", 0, 10, 170, 338, 16, kCtlLblStatus);
    }

    syncTargetCombo();
    updatePieceCountLabel();
    ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
}

} // namespace EndorphinShatter
