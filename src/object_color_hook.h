#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace EndorphinObjColor {

// ============================================================================
// Pure Testable Core Utilities (hex color parsing/formatting)
// ============================================================================
static inline int hexDigitVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static inline bool parseHexByte(const char* p, uint8_t& out) {
    int hi = hexDigitVal(p[0]);
    int lo = hexDigitVal(p[1]);
    if (hi < 0 || lo < 0) return false;
    out = static_cast<uint8_t>((hi << 4) | lo);
    return true;
}

// Parses "#RRGGBB" or "#RRGGBBAA" into 0..255 RGBA bytes.
static inline bool parseHexColorBytes(const char* s, uint8_t outRgba[4]) {
    if (!s || s[0] != '#') return false;
    size_t len = strlen(s);
    if (len != 7 && len != 9) return false;
    uint8_t r = 0, g = 0, b = 0, a = 255;
    if (!parseHexByte(s + 1, r) || !parseHexByte(s + 3, g) || !parseHexByte(s + 5, b)) {
        return false;
    }
    if (len == 9 && !parseHexByte(s + 7, a)) {
        return false;
    }
    outRgba[0] = r;
    outRgba[1] = g;
    outRgba[2] = b;
    outRgba[3] = a;
    return true;
}

static inline bool parseHexColorFloat(const char* s, float outRgba[4]) {
    uint8_t b[4] = {};
    if (!parseHexColorBytes(s, b)) return false;
    outRgba[0] = b[0] / 255.0f;
    outRgba[1] = b[1] / 255.0f;
    outRgba[2] = b[2] / 255.0f;
    outRgba[3] = b[3] / 255.0f;
    return true;
}

static inline void formatHexColorBytes(uint8_t r, uint8_t g, uint8_t b, uint8_t a, char out[10]) {
    snprintf(out, 10, "#%02X%02X%02X%02X",
             static_cast<unsigned>(r), static_cast<unsigned>(g),
             static_cast<unsigned>(b), static_cast<unsigned>(a));
}

static inline uint8_t floatToU8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

static inline void formatHexColorFloat(float r, float g, float b, float a, char out[10]) {
    formatHexColorBytes(floatToU8(r), floatToU8(g), floatToU8(b), floatToU8(a), out);
}

static inline uint32_t packRgbaKey(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(r) << 24) |
           (static_cast<uint32_t>(g) << 16) |
           (static_cast<uint32_t>(b) << 8)  |
            static_cast<uint32_t>(a);
}

struct ColorPreset {
    const char* name;
    uint8_t r, g, b;
};

static constexpr ColorPreset kColorPresets[] = {
    { "Red",    220,  55,  55 },
    { "Orange", 235, 135,  40 },
    { "Yellow", 235, 210,  50 },
    { "Green",   60, 195,  85 },
    { "Cyan",    55, 200, 215 },
    { "Blue",    65, 125, 235 },
    { "Purple", 155,  80, 225 },
    { "Pink",   230,  95, 175 },
    { "White",  240, 240, 240 },
    { "Grey",   135, 135, 140 },
    { "Black",   30,  30,  34 },
};
static constexpr size_t kColorPresetCount = sizeof(kColorPresets) / sizeof(kColorPresets[0]);

#ifndef REENDO_OBJ_COLOR_CORE_ONLY

struct ObjColorStats {
    bool active = false;
    bool findMatHooked = false;
    bool createRoHooked = false;
    bool menuHooked = false;
    volatile LONG customMatsCreated = 0;
    volatile LONG colorEdits = 0;
    volatile LONG colorResets = 0;
    volatile LONG opacityEdits = 0;
    volatile LONG menuOpens = 0;
};

static ObjColorStats g_stats;

// ============================================================================
// Verified Endorphin 2.7.1.7332 Addresses (Ghidra)
// ============================================================================
static constexpr uintptr_t kAddrFindMaterial      = 0x0052AD00; // __thiscall Material*(MatMgr*, const msvc8_str*) [RET 4]
static constexpr uintptr_t kAddrMaterialCtor      = 0x00532870; // __thiscall Material*(Material*, float r, float g, float b, float a, uint8_t editable, const msvc8_str* tex) [RET 0x18]
static constexpr uintptr_t kAddrCreateRenderObj   = 0x00534E60; // __thiscall RenderObj*(Renderer*, Geometry*, void* arg2, void* arg3) [RET 0x0C]
static constexpr uintptr_t kAddrGetRenderColor    = 0x0053A930; // __thiscall const float*(RenderObj*, void* drawModes, uint32_t flags) [RET 8]
static constexpr uintptr_t kAddrWorldRedraw       = 0x00493EE0; // __thiscall void(void* rendererPtrSlot)
static constexpr uintptr_t kAddrGetWorld          = 0x00594000; // __cdecl World*()
static constexpr uintptr_t kAddrExeNew            = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kAddrGetSelList        = 0x00469170; // __thiscall const void*(VMCSEngine*)
static constexpr uintptr_t kAddrIsSelEmpty        = 0x004AEC60; // __thiscall uint8_t(SelectionMgr*)
static constexpr uintptr_t kAddrRtDynamicCast     = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)

static constexpr uintptr_t kPtrVmcsSingleton      = 0x00AD7CD8; // VMCSEngine*
static constexpr uintptr_t kPtrMainFrame          = 0x00ACDB40; // CMainFrame*
static constexpr uintptr_t kVtblMultiSelectProxy  = 0x0094C164; // Properties::MultiSelectProxy::vftable

static constexpr uintptr_t kRttiPropertySource    = 0x00A2E2D8; // RTTI: PropertySource
static constexpr uintptr_t kRttiObjectNode        = 0x00A2E2BC; // RTTI: ObjectNode

static constexpr uintptr_t kVtblMaterial          = 0x009543B4; // Material::vftable (sizeof 0x38)
static constexpr uintptr_t kVtblGeometry          = 0x0095F88C; // Geometry::vftable
static constexpr uintptr_t kVtblCollisionModel    = 0x00965704; // NMData::CollisionModelData::vftable
static constexpr uintptr_t kVtblMetaBody          = 0x00962F64; // NMData::MetaBodyData::vftable
static constexpr uintptr_t kVtblGraphicData       = 0x0095AC64; // NMData::GraphicData::vftable
static constexpr uintptr_t kVtblFluidObject       = 0x0096590C; // NMData::FluidObjectData::vftable

static constexpr uintptr_t kIatMsvc8StrCtorCStr   = 0x00924FE4; // msvcp80!string::string(const char*)
static constexpr uintptr_t kIatMsvc8StrCtorDef    = 0x00924FE8; // msvcp80!string::string()
static constexpr uintptr_t kIatMsvc8StrAssign     = 0x00924FDC; // msvcp80!string::operator=(const string&)
static constexpr uintptr_t kIatMsvc8StrCStr       = 0x00924FF0; // msvcp80!string::c_str()
static constexpr uintptr_t kIatMsvc8StrDtor       = 0x00924FF4; // msvcp80!string::~string()

// Custom context-menu command IDs (unused by Endorphin and other ReEndo hooks)
static constexpr UINT kCmdSetObjectColour   = 0x8F70;
static constexpr UINT kCmdResetObjectColour = 0x8F71;
static constexpr UINT kCmdOpacity100        = 0x8F72;
static constexpr UINT kCmdOpacity75         = 0x8F73;
static constexpr UINT kCmdOpacity50         = 0x8F74;
static constexpr UINT kCmdOpacity25         = 0x8F75;
static constexpr UINT kCmdOpacity10         = 0x8F76;
static constexpr UINT kCmdOpacityClass      = 0x8F77;

struct Msvc8StrBuf { uint8_t raw[28]; };

typedef void*       (__fastcall *FnFindMaterial)(void* matMgr, void* edx, const void* nameStr);
typedef void*       (__fastcall *FnMaterialCtor)(void* self, void* edx, float r, float g, float b, float a, uint8_t editable, const void* texStr);
typedef void*       (__fastcall *FnCreateRenderObj)(void* renderer, void* edx, void* geom, void* arg2, void* arg3);
typedef void*       (__fastcall *FnGetRenderColor)(void* ro, void* edx, void* drawModes, uint32_t flags);
typedef void        (__fastcall *FnWorldRedraw)(void* rendererPtrSlot, void* edx);
typedef void*       (__cdecl    *FnGetWorld)();
typedef void*       (__cdecl    *FnExeNew)(size_t sz);
typedef void*       (__fastcall *FnMsvc8StrCtorCStr)(void* str, void* edx, const char* s);
typedef void*       (__fastcall *FnMsvc8StrCtorDef)(void* str, void* edx);
typedef void*       (__fastcall *FnMsvc8StrAssign)(void* dst, void* edx, const void* src);
typedef const char* (__fastcall *FnMsvc8StrCStr)(const void* str, void* edx);
typedef void        (__fastcall *FnMsvc8StrDtor)(void* str, void* edx);
typedef const uint8_t* (__fastcall *FnThisRetConstU8Ptr)(void* self, void* edx);
typedef uint8_t     (__fastcall *FnThisRetU8)(void* self, void* edx);
typedef void*       (__cdecl    *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef BOOL        (WINAPI     *FnTrackPopupMenu)(HMENU, UINT, int, int, int, HWND, const RECT*);
typedef BOOL        (WINAPI     *FnTrackPopupMenuEx)(HMENU, UINT, int, int, HWND, LPTPMPARAMS);

static FnFindMaterial     g_origFindMaterial    = nullptr;
static FnCreateRenderObj  g_origCreateRenderObj = nullptr;
static FnGetRenderColor   g_origGetRenderColor  = nullptr;
static FnTrackPopupMenu   g_origTrackPopupMenu  = nullptr;
static FnTrackPopupMenuEx g_origTrackPopupMenuEx = nullptr;

static void* g_lastMatMgr = nullptr;
static CRITICAL_SECTION g_lock;
static bool g_lockInit = false;
struct TrackedRenderObj {
    void*     ro;
    uintptr_t vtbl;
};

static std::unordered_map<uint32_t, void*>                    g_customMaterials;    // packed RGBA -> Material*
static std::unordered_set<void*>                              g_customMaterialPtrs; // fast O(1) membership check in render hot path
static std::unordered_map<void*, std::vector<TrackedRenderObj>> g_geomToRenderObjs; // Geometry* -> live RenderObject*s
static std::unordered_map<void*, void*>                       g_renderObjToGeom;    // reverse map: RenderObject* -> current owning Geometry*
static std::unordered_map<void*, std::string>                 g_origClassMat;       // Geometry* -> original class renderMaterial
static COLORREF g_customColorPalette[16] = {
    RGB(220, 55, 55), RGB(235, 135, 40), RGB(235, 210, 50), RGB(60, 195, 85),
    RGB(55, 200, 215), RGB(65, 125, 235), RGB(155, 80, 225), RGB(230, 95, 175),
    RGB(240, 240, 240), RGB(180, 180, 185), RGB(110, 110, 115), RGB(40, 40, 44),
    RGB(160, 95, 55), RGB(95, 150, 190), RGB(190, 225, 255), RGB(255, 215, 120)
};

static inline void ensureLock() {
    if (!g_lockInit) {
        InitializeCriticalSection(&g_lock);
        g_lockInit = true;
    }
}

static inline const char* readMsvc8Str(const void* str) {
    if (!str) return "";
    auto fnCStr = *reinterpret_cast<FnMsvc8StrCStr const*>(kIatMsvc8StrCStr);
    const char* s = fnCStr ? fnCStr(str, nullptr) : nullptr;
    return s ? s : "";
}

static inline void writeMsvc8Str(void* dstStr, const char* text) {
    if (!dstStr || !text) return;
    auto fnCtor   = *reinterpret_cast<FnMsvc8StrCtorCStr const*>(kIatMsvc8StrCtorCStr);
    auto fnAssign = *reinterpret_cast<FnMsvc8StrAssign const*>(kIatMsvc8StrAssign);
    auto fnDtor   = *reinterpret_cast<FnMsvc8StrDtor const*>(kIatMsvc8StrDtor);
    if (!fnCtor || !fnAssign || !fnDtor) return;
    Msvc8StrBuf tmp{};
    fnCtor(&tmp, nullptr, text);
    fnAssign(dstStr, nullptr, &tmp);
    fnDtor(&tmp, nullptr);
}

static void* getOrCreateCustomMaterial(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    ensureLock();
    uint32_t key = packRgbaKey(r, g, b, a);
    EnterCriticalSection(&g_lock);
    auto it = g_customMaterials.find(key);
    if (it != g_customMaterials.end()) {
        void* mat = it->second;
        LeaveCriticalSection(&g_lock);
        return mat;
    }
    LeaveCriticalSection(&g_lock);

    auto fnNew      = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnMatCtor  = reinterpret_cast<FnMaterialCtor>(kAddrMaterialCtor);
    auto fnStrCtor  = *reinterpret_cast<FnMsvc8StrCtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnStrDtor  = *reinterpret_cast<FnMsvc8StrDtor const*>(kIatMsvc8StrDtor);
    if (!fnNew || !fnMatCtor || !fnStrCtor || !fnStrDtor) return nullptr;

    void* mem = fnNew(0x38);
    if (!mem) return nullptr;
    Msvc8StrBuf emptyTex{};
    fnStrCtor(&emptyTex, nullptr);
    void* mat = fnMatCtor(mem, nullptr, r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f, 0, &emptyTex);
    fnStrDtor(&emptyTex, nullptr);

    if (mat) {
        EnterCriticalSection(&g_lock);
        g_customMaterials[key] = mat;
        g_customMaterialPtrs.insert(mat);
        LeaveCriticalSection(&g_lock);
        InterlockedIncrement(&g_stats.customMatsCreated);
    }
    return mat;
}

static bool isCustomMaterialPtr(void* mat) {
    if (!mat || !g_lockInit) return false;
    EnterCriticalSection(&g_lock);
    bool found = (g_customMaterialPtrs.find(mat) != g_customMaterialPtrs.end());
    LeaveCriticalSection(&g_lock);
    return found;
}

static void* __fastcall hook_GetRenderColor(void* ro, void* /*edx*/, void* drawModes, uint32_t flags) {
    // Strip Simulation Event / Animation Event grey material overrides:
    //   0x00200000 = "animated" (Character: Simulation Level / Kinematic)
    //   0x01000000 = "collisionOnly" (Collision Only / Collision With Momentum)
    //   0x04000000 = partial simulation-level colour blend
    // Selection & dependent highlights (0x800, 0x20, 0x400, 0x2000) remain intact.
    flags &= ~(0x00200000u | 0x01000000u | 0x04000000u);

    // Preserve selection highlight (0x800), but keep custom user colours during simulation / active pose / constraints!
    if (ro && (flags & 0x800u) == 0 && g_stats.customMatsCreated > 0) {
        void* mat = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(ro) + 0x24);
        if (mat && isCustomMaterialPtr(mat)) {
            return reinterpret_cast<uint8_t*>(mat) + 8;
        }
    }
    return g_origGetRenderColor ? g_origGetRenderColor(ro, nullptr, drawModes, flags) : nullptr;
}

static void* resolveMaterialByName(const char* name) {
    if (!name || !name[0]) return nullptr;
    uint8_t rgba[4] = {};
    if (parseHexColorBytes(name, rgba)) {
        return getOrCreateCustomMaterial(rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    if (!g_lastMatMgr || !g_origFindMaterial) return nullptr;
    auto fnCtor = *reinterpret_cast<FnMsvc8StrCtorCStr const*>(kIatMsvc8StrCtorCStr);
    auto fnDtor = *reinterpret_cast<FnMsvc8StrDtor const*>(kIatMsvc8StrDtor);
    if (!fnCtor || !fnDtor) return nullptr;
    Msvc8StrBuf tmp{};
    fnCtor(&tmp, nullptr, name);
    void* mat = g_origFindMaterial(g_lastMatMgr, nullptr, &tmp);
    fnDtor(&tmp, nullptr);
    return mat;
}

static void* __fastcall hook_FindMaterial(void* matMgr, void* /*edx*/, const void* nameStr) {
    if (matMgr) g_lastMatMgr = matMgr;
    if (nameStr) {
        __try {
            const char* s = readMsvc8Str(nameStr);
            uint8_t rgba[4] = {};
            if (s && s[0] == '#' && parseHexColorBytes(s, rgba)) {
                void* custom = getOrCreateCustomMaterial(rgba[0], rgba[1], rgba[2], rgba[3]);
                if (custom) return custom;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return g_origFindMaterial ? g_origFindMaterial(matMgr, nullptr, nameStr) : nullptr;
}

static void* __fastcall hook_CreateRenderObj(void* renderer, void* /*edx*/, void* geom, void* arg2, void* arg3) {
    void* ro = g_origCreateRenderObj ? g_origCreateRenderObj(renderer, nullptr, geom, arg2, arg3) : nullptr;
    if (geom && ro) {
        uintptr_t vtbl = 0;
        __try {
            vtbl = *reinterpret_cast<const uintptr_t*>(ro);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            vtbl = 0;
        }
        ensureLock();
        EnterCriticalSection(&g_lock);
        // If this RenderObject* address was recycled by the heap from a previously destroyed object,
        // evict it from its old Geometry* list so editing the old object can never recolour this one!
        auto revIt = g_renderObjToGeom.find(ro);
        if (revIt != g_renderObjToGeom.end() && revIt->second != geom) {
            auto oldIt = g_geomToRenderObjs.find(revIt->second);
            if (oldIt != g_geomToRenderObjs.end()) {
                auto& oldVec = oldIt->second;
                oldVec.erase(
                    std::remove_if(oldVec.begin(), oldVec.end(),
                                   [ro](const TrackedRenderObj& e) { return e.ro == ro; }),
                    oldVec.end());
                if (oldVec.empty()) {
                    g_geomToRenderObjs.erase(oldIt);
                }
            }
        }
        g_renderObjToGeom[ro] = geom;

        auto& vec = g_geomToRenderObjs[geom];
        bool found = false;
        for (auto& e : vec) {
            if (e.ro == ro) {
                e.vtbl = vtbl;
                found = true;
                break;
            }
        }
        if (!found) {
            vec.push_back({ ro, vtbl });
        }
        LeaveCriticalSection(&g_lock);
    }
    return ro;
}

// ============================================================================
// Object -> Geometry & Class Material Helpers
// ============================================================================
struct ColorableGeom {
    void* geom;
    const char* fallbackClassMat;
};

static bool extractColorableGeomFromObjectNode(void* objNode, ColorableGeom& out) {
    if (!objNode) return false;
    uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(objNode);
    uint8_t* p = reinterpret_cast<uint8_t*>(objNode);
    if (vtbl == kVtblCollisionModel) {
        void* geom = *reinterpret_cast<void**>(p + 0x15C);
        if (geom && *reinterpret_cast<const uintptr_t*>(geom) == kVtblGeometry) {
            out.geom = geom;
            out.fallbackClassMat = "collision";
            return true;
        }
    } else if (vtbl == kVtblMetaBody) {
        void* ib = *reinterpret_cast<void**>(p + 0x158);
        if (ib) {
            void* geom = reinterpret_cast<uint8_t*>(ib) + 0x24;
            if (*reinterpret_cast<const uintptr_t*>(geom) == kVtblGeometry) {
                out.geom = geom;
                out.fallbackClassMat = "inertial";
                return true;
            }
        }
    } else if (vtbl == kVtblGraphicData) {
        void* geom = p + 0x154;
        if (*reinterpret_cast<const uintptr_t*>(geom) == kVtblGeometry) {
            out.geom = geom;
            out.fallbackClassMat = "meshImport";
            return true;
        }
    } else if (vtbl == kVtblFluidObject) {
        void* geom = *reinterpret_cast<void**>(p + 0x15C);
        if (geom && *reinterpret_cast<const uintptr_t*>(geom) == kVtblGeometry) {
            out.geom = geom;
            out.fallbackClassMat = "fluid";
            return true;
        }
    }
    return false;
}

static inline const char* getGeomRenderMatName(void* geom) {
    if (!geom) return "";
    return readMsvc8Str(reinterpret_cast<uint8_t*>(geom) + 0x28);
}

static inline bool isGeomCustomColored(void* geom) {
    const char* name = getGeomRenderMatName(geom);
    uint8_t dummy[4];
    return name && name[0] == '#' && parseHexColorBytes(name, dummy);
}

static const char* resolveDefaultClassMat(void* geom, const char* fallbackHint) {
    ensureLock();
    EnterCriticalSection(&g_lock);
    auto it = g_origClassMat.find(geom);
    if (it != g_origClassMat.end() && !it->second.empty()) {
        const char* saved = it->second.c_str();
        LeaveCriticalSection(&g_lock);
        return saved;
    }
    LeaveCriticalSection(&g_lock);
    if (fallbackHint && fallbackHint[0]) return fallbackHint;
    // Heuristic fallback from Geometry::type (+0x08) when called from Property Editor
    uint32_t gType = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(geom) + 0x08);
    if (gType == 0x0F) return "meshImport";
    return "collision";
}

static void rememberOrigClassMatIfNeeded(void* geom) {
    const char* cur = getGeomRenderMatName(geom);
    if (!cur || !cur[0] || cur[0] == '#') return;
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_origClassMat[geom] = cur;
    LeaveCriticalSection(&g_lock);
}

static bool getGeomCurrentRgba(void* geom, float outRgba[4]) {
    outRgba[0] = 0.7f; outRgba[1] = 0.7f; outRgba[2] = 0.7f; outRgba[3] = 1.0f;
    if (!geom) return false;
    __try {
        const char* name = getGeomRenderMatName(geom);
        if (name && name[0] == '#' && parseHexColorFloat(name, outRgba)) {
            return true;
        }
        void* mat = resolveMaterialByName(name);
        if (mat && *reinterpret_cast<const uintptr_t*>(mat) == kVtblMaterial) {
            const float* c = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(mat) + 0x08);
            outRgba[0] = c[0]; outRgba[1] = c[1]; outRgba[2] = c[2]; outRgba[3] = c[3];
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

static void triggerViewportRedraw() {
    __try {
        auto fnGetWorld = reinterpret_cast<FnGetWorld>(kAddrGetWorld);
        void* world = fnGetWorld ? fnGetWorld() : nullptr;
        if (world) {
            void* rendererSlot = reinterpret_cast<uint8_t*>(world) + 0x258;
            reinterpret_cast<FnWorldRedraw>(kAddrWorldRedraw)(rendererSlot, nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static int copyRenderObjsForGeom(void* geom, TrackedRenderObj* outBuf, int maxOut) {
    ensureLock();
    int n = 0;
    EnterCriticalSection(&g_lock);
    auto it = g_geomToRenderObjs.find(geom);
    if (it != g_geomToRenderObjs.end()) {
        // Iterate newest-first so recreated RenderObjects after simulation are always patched first
        const auto& vec = it->second;
        for (size_t i = vec.size(); i > 0 && n < maxOut; --i) {
            outBuf[n++] = vec[i - 1];
        }
    }
    LeaveCriticalSection(&g_lock);
    return n;
}

static bool patchRenderObjMaterial(void* ro, void* newMat, uintptr_t expectedVtbl = 0) {
    if (!ro || !newMat) return false;
    __try {
        if (expectedVtbl != 0 && *reinterpret_cast<const uintptr_t*>(ro) != expectedVtbl) {
            return false;
        }
        void* curMat = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ro) + 0x24);
        if (curMat && *reinterpret_cast<const uintptr_t*>(curMat) == kVtblMaterial) {
            *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ro) + 0x24) = newMat;
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

// Find live viewport RenderObject* directly from selected ObjectNode (+0x10) matching `geom`
static void patchLiveSelectedRenderObjsForGeom(void* geom, void* newMat) {
    if (!geom || !newMat) return;
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return;
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
        if (!selMgr || reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) != 0) return;

        const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(vmcs, nullptr);
        if (!vec) return;
        void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
        if (!sBegin || sEnd <= sBegin) return;

        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        for (void* const* it = sBegin; it < sEnd; ++it) {
            void* item = *it;
            if (!item) continue;
            void* objNode = dynCast(item, 0,
                                    reinterpret_cast<void*>(kRttiPropertySource),
                                    reinterpret_cast<void*>(kRttiObjectNode), 0);
            if (!objNode) continue;
            ColorableGeom cg{};
            if (extractColorableGeomFromObjectNode(objNode, cg) && cg.geom == geom) {
                void* vpPrim = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(objNode) + 0x10);
                patchRenderObjMaterial(vpPrim, newMat);
            }
            // Also check direct child CollisionModelData of selected MetaBodyData
            if (*reinterpret_cast<const uintptr_t*>(objNode) == kVtblMetaBody) {
                uint8_t* mb = reinterpret_cast<uint8_t*>(objNode);
                void* const* cBeg = *reinterpret_cast<void* const* const*>(mb + 0x80);
                void* const* cEnd = *reinterpret_cast<void* const* const*>(mb + 0x84);
                if (cBeg && cEnd && cEnd > cBeg) {
                    size_t n = static_cast<size_t>(cEnd - cBeg);
                    if (n > 256) n = 256;
                    for (size_t i = 0; i < n; ++i) {
                        void* ch = cBeg[i];
                        if (!ch || *reinterpret_cast<const uintptr_t*>(ch) != kVtblCollisionModel) continue;
                        void* colGeom = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ch) + 0x15C);
                        if (colGeom == geom) {
                            void* vpPrim = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(ch) + 0x10);
                            patchRenderObjMaterial(vpPrim, newMat);
                        }
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool applyRenderMaterialSingleGeom(void* geom, const char* matName) {
    if (!geom || !matName || !matName[0]) return false;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(geom) != kVtblGeometry) return false;
        rememberOrigClassMatIfNeeded(geom);
        writeMsvc8Str(reinterpret_cast<uint8_t*>(geom) + 0x28, matName);
        void* newMat = resolveMaterialByName(matName);
        if (newMat) {
            TrackedRenderObj ros[32] = {};
            int roCount = copyRenderObjsForGeom(geom, ros, 32);
            for (int i = 0; i < roCount; ++i) {
                patchRenderObjMaterial(ros[i].ro, newMat, ros[i].vtbl);
            }
            patchLiveSelectedRenderObjsForGeom(geom, newMat);
        }
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(geom) + 0x04) = 1; // dirty
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// When colouring a MassObject (MetaBodyData), its outer visible shell is its child CollisionSurface(s).
// Propagate the colour/opacity to those child CollisionModelData geometries so the MassObject visibly changes!
static void collectMetaBodyChildCollisionGeoms(void* ibGeom, void** outGeoms, int& outCount, int maxOut) {
    outCount = 0;
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return;
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
        if (!selMgr || reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) != 0) return;

        const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(vmcs, nullptr);
        if (!vec) return;
        void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
        if (!sBegin || sEnd <= sBegin) return;

        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        for (void* const* it = sBegin; it < sEnd; ++it) {
            void* item = *it;
            if (!item) continue;
            void* objNode = dynCast(item, 0,
                                    reinterpret_cast<void*>(kRttiPropertySource),
                                    reinterpret_cast<void*>(kRttiObjectNode), 0);
            if (!objNode || *reinterpret_cast<const uintptr_t*>(objNode) != kVtblMetaBody) continue;
            uint8_t* mb = reinterpret_cast<uint8_t*>(objNode);
            void* ib = *reinterpret_cast<void**>(mb + 0x158);
            if (!ib || (reinterpret_cast<uint8_t*>(ib) + 0x24) != ibGeom) continue;

            // Found the owning MetaBodyData! Collect all direct child CollisionModelData geometries.
            void* const* cBeg = *reinterpret_cast<void* const* const*>(mb + 0x80);
            void* const* cEnd = *reinterpret_cast<void* const* const*>(mb + 0x84);
            if (!cBeg || !cEnd || cEnd <= cBeg) continue;
            size_t n = static_cast<size_t>(cEnd - cBeg);
            if (n > 256) n = 256;
            for (size_t i = 0; i < n && outCount < maxOut; ++i) {
                void* ch = cBeg[i];
                if (!ch || *reinterpret_cast<const uintptr_t*>(ch) != kVtblCollisionModel) continue;
                void* colGeom = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ch) + 0x15C);
                if (colGeom && *reinterpret_cast<const uintptr_t*>(colGeom) == kVtblGeometry) {
                    outGeoms[outCount++] = colGeom;
                }
            }
            break;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool applyRenderMaterialToGeom(void* geom, const char* matName, bool redraw = true) {
    if (!geom || !matName || !matName[0]) return false;
    bool ok = applyRenderMaterialSingleGeom(geom, matName);

    // If this geom is a selected MassObject's InertialBody, also apply to its child CollisionSurfaces
    void* childGeoms[64] = {};
    int childCount = 0;
    collectMetaBodyChildCollisionGeoms(geom, childGeoms, childCount, 64);
    for (int i = 0; i < childCount; ++i) {
        const char* childMat = matName;
        // If resetting to "inertial", reset child CollisionSurfaces to their own class material ("collision")
        if (matName[0] != '#') {
            childMat = resolveDefaultClassMat(childGeoms[i], "collision");
        }
        applyRenderMaterialSingleGeom(childGeoms[i], childMat);
    }

    if (ok && redraw) triggerViewportRedraw();
    return ok;
}

static bool setGeomCustomRgb(void* geom, uint8_t r, uint8_t g, uint8_t b, bool redraw = true) {
    float cur[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
    getGeomCurrentRgba(geom, cur);
    char hex[10];
    formatHexColorBytes(r, g, b, floatToU8(cur[3]), hex);
    bool ok = applyRenderMaterialToGeom(geom, hex, redraw);
    if (ok) InterlockedIncrement(&g_stats.colorEdits);
    return ok;
}

static bool setGeomCustomOpacity(void* geom, float alpha, bool redraw = true) {
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    float cur[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
    getGeomCurrentRgba(geom, cur);
    char hex[10];
    formatHexColorFloat(cur[0], cur[1], cur[2], alpha, hex);
    bool ok = applyRenderMaterialToGeom(geom, hex, redraw);
    if (ok) InterlockedIncrement(&g_stats.opacityEdits);
    return ok;
}

static bool resetGeomToClassColor(void* geom, const char* fallbackHint = nullptr, bool redraw = true) {
    const char* cls = resolveDefaultClassMat(geom, fallbackHint);
    bool ok = applyRenderMaterialToGeom(geom, cls, redraw);
    if (ok) InterlockedIncrement(&g_stats.colorResets);
    return ok;
}

// ============================================================================
// Whole-Character Colouring (colours every MassObject, CollisionObject,
// GraphicData mesh & FluidObject inside a CharacterData subtree at once!)
// ============================================================================
struct CharNodeGeom {
    void*       objNode;
    void*       geom;
    const char* fallbackClassMat;
};

static void sehCollectSubtreeColorableGeoms(void* node, CharNodeGeom* outBuf, int& outCount, int maxOut, int depth) {
    if (!node || depth > 256 || outCount >= maxOut) return;
    __try {
        // When box-dragging across multiple objects, Property Editor passes Properties::MultiSelectProxy*.
        // Expand it to all currently selected ObjectNodes via VMCSEngine::getSelectionList().
        if (depth == 0 && *reinterpret_cast<const uintptr_t*>(node) == kVtblMultiSelectProxy) {
            void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
            if (!vmcs) return;
            const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(vmcs, nullptr);
            if (!vec) return;
            void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
            void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
            if (!sBegin || sEnd <= sBegin) return;
            auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
            size_t cnt = static_cast<size_t>(sEnd - sBegin);
            if (cnt > 4096) cnt = 4096;
            for (size_t i = 0; i < cnt && outCount < maxOut; ++i) {
                void* sel = sBegin[i];
                if (!sel) continue;
                void* obj = dynCast(sel, 0,
                                    reinterpret_cast<void*>(kRttiPropertySource),
                                    reinterpret_cast<void*>(kRttiObjectNode), 0);
                if (obj) {
                    sehCollectSubtreeColorableGeoms(obj, outBuf, outCount, maxOut, depth + 1);
                }
            }
            return;
        }
        ColorableGeom cg{};
        if (extractColorableGeomFromObjectNode(node, cg)) {
            bool dup = false;
            for (int i = 0; i < outCount; ++i) {
                if (outBuf[i].geom == cg.geom && outBuf[i].objNode == node) { dup = true; break; }
            }
            if (!dup && outCount < maxOut) {
                outBuf[outCount++] = { node, cg.geom, cg.fallbackClassMat };
            }
        }
        uint8_t* p = reinterpret_cast<uint8_t*>(node);
        void* const* cBeg = *reinterpret_cast<void* const* const*>(p + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(p + 0x84);
        if (cBeg && cEnd && cEnd > cBeg) {
            size_t n = static_cast<size_t>(cEnd - cBeg);
            if (n > 2048) n = 2048;
            for (size_t i = 0; i < n && outCount < maxOut; ++i) {
                if (cBeg[i]) {
                    sehCollectSubtreeColorableGeoms(cBeg[i], outBuf, outCount, maxOut, depth + 1);
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool patchNodeLiveRenderObj(void* objNode, void* newMat) {
    if (!objNode || !newMat) return false;
    __try {
        void* vpPrim = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(objNode) + 0x10);
        return patchRenderObjMaterial(vpPrim, newMat);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* getCharacterFirstColorableGeom(void* charNode) {
    if (!charNode) return nullptr;
    CharNodeGeom items[64] = {};
    int count = 0;
    sehCollectSubtreeColorableGeoms(charNode, items, count, 64, 0);
    for (int i = 0; i < count; ++i) {
        if (isGeomCustomColored(items[i].geom)) return items[i].geom;
    }
    return (count > 0) ? items[0].geom : nullptr;
}

static int setCharacterCustomRgb(void* charNode, uint8_t r, uint8_t g, uint8_t b) {
    if (!charNode) return 0;
    std::vector<CharNodeGeom> items(4096);
    int count = 0;
    sehCollectSubtreeColorableGeoms(charNode, items.data(), count, 4096, 0);
    if (count == 0) return 0;

    int applied = 0;
    for (int i = 0; i < count; ++i) {
        float itemRgba[4] = { 1, 1, 1, 1 };
        getGeomCurrentRgba(items[i].geom, itemRgba);
        uint8_t a = floatToU8(itemRgba[3]);
        if (a < 10) a = 255;
        char hex[10] = {};
        formatHexColorBytes(r, g, b, a, hex);
        if (applyRenderMaterialSingleGeom(items[i].geom, hex)) {
            void* newMat = resolveMaterialByName(hex);
            if (newMat) patchNodeLiveRenderObj(items[i].objNode, newMat);
            ++applied;
        }
    }
    if (applied > 0) {
        InterlockedIncrement(&g_stats.colorEdits);
        triggerViewportRedraw();
    }
    return applied;
}

static int setCharacterCustomOpacity(void* charNode, float alpha, bool resetToClassAlpha = false) {
    if (!charNode) return 0;
    std::vector<CharNodeGeom> items(4096);
    int count = 0;
    sehCollectSubtreeColorableGeoms(charNode, items.data(), count, 4096, 0);
    if (count == 0) return 0;

    int applied = 0;
    for (int i = 0; i < count; ++i) {
        if (resetToClassAlpha && !isGeomCustomColored(items[i].geom)) continue;
        float useAlpha = alpha;
        if (resetToClassAlpha) {
            const char* clsName = resolveDefaultClassMat(items[i].geom, items[i].fallbackClassMat);
            void* clsMat = resolveMaterialByName(clsName);
            useAlpha = 1.0f;
            if (clsMat && *reinterpret_cast<const uintptr_t*>(clsMat) == kVtblMaterial) {
                useAlpha = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(clsMat) + 0x14);
            }
        }
        float cur[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
        getGeomCurrentRgba(items[i].geom, cur);
        char hex[10] = {};
        formatHexColorFloat(cur[0], cur[1], cur[2], useAlpha, hex);
        if (applyRenderMaterialSingleGeom(items[i].geom, hex)) {
            void* newMat = resolveMaterialByName(hex);
            if (newMat) patchNodeLiveRenderObj(items[i].objNode, newMat);
            ++applied;
        }
    }
    if (applied > 0) {
        InterlockedIncrement(&g_stats.opacityEdits);
        triggerViewportRedraw();
    }
    return applied;
}

static bool promptWindowsColorPicker(HWND owner, uint8_t& ioR, uint8_t& ioG, uint8_t& ioB);

static int setCharacterColorWithPicker(void* charNode, HWND ownerHwnd = nullptr) {
    if (!charNode) return 0;
    std::vector<CharNodeGeom> items(4096);
    int count = 0;
    sehCollectSubtreeColorableGeoms(charNode, items.data(), count, 4096, 0);
    if (count == 0) return 0;

    // Seed picker with first custom-coloured part (or first part)
    float cur[4] = { 0.8f, 0.25f, 0.25f, 1.0f };
    bool seeded = false;
    for (int i = 0; i < count; ++i) {
        if (isGeomCustomColored(items[i].geom) && getGeomCurrentRgba(items[i].geom, cur)) {
            seeded = true;
            break;
        }
    }
    if (!seeded) {
        getGeomCurrentRgba(items[0].geom, cur);
    }
    uint8_t r = floatToU8(cur[0]);
    uint8_t g = floatToU8(cur[1]);
    uint8_t b = floatToU8(cur[2]);

    if (!promptWindowsColorPicker(ownerHwnd, r, g, b)) return -1; // cancelled

    int applied = 0;
    for (int i = 0; i < count; ++i) {
        float itemRgba[4] = { 1, 1, 1, 1 };
        getGeomCurrentRgba(items[i].geom, itemRgba);
        uint8_t a = floatToU8(itemRgba[3]);
        if (a < 10) a = 255;
        char hex[10] = {};
        formatHexColorBytes(r, g, b, a, hex);
        if (applyRenderMaterialSingleGeom(items[i].geom, hex)) {
            void* newMat = resolveMaterialByName(hex);
            if (newMat) patchNodeLiveRenderObj(items[i].objNode, newMat);
            ++applied;
        }
    }
    if (applied > 0) {
        InterlockedIncrement(&g_stats.colorEdits);
        triggerViewportRedraw();
    }
    return applied;
}

static int resetCharacterColor(void* charNode) {
    if (!charNode) return 0;
    std::vector<CharNodeGeom> items(4096);
    int count = 0;
    sehCollectSubtreeColorableGeoms(charNode, items.data(), count, 4096, 0);
    if (count == 0) return 0;

    int resetCount = 0;
    for (int i = 0; i < count; ++i) {
        const char* cls = resolveDefaultClassMat(items[i].geom, items[i].fallbackClassMat);
        if (applyRenderMaterialSingleGeom(items[i].geom, cls)) {
            void* newMat = resolveMaterialByName(cls);
            if (newMat) patchNodeLiveRenderObj(items[i].objNode, newMat);
            ++resetCount;
        }
    }
    if (resetCount > 0) {
        InterlockedIncrement(&g_stats.colorResets);
        triggerViewportRedraw();
    }
    return resetCount;
}

static HWND getMainWindowHwnd() {
    __try {
        void* mf = *reinterpret_cast<void* const*>(kPtrMainFrame);
        if (mf) {
            HWND h = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(mf) + 0x20);
            if (h && IsWindow(h)) return h;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return GetActiveWindow();
}

static bool promptWindowsColorPicker(HWND owner, uint8_t& ioR, uint8_t& ioG, uint8_t& ioB) {
    CHOOSECOLORW cc{};
    cc.lStructSize  = sizeof(cc);
    cc.hwndOwner    = owner ? owner : getMainWindowHwnd();
    cc.rgbResult    = RGB(ioR, ioG, ioB);
    cc.lpCustColors = g_customColorPalette;
    cc.Flags        = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
    if (!ChooseColorW(&cc)) return false;
    ioR = GetRValue(cc.rgbResult);
    ioG = GetGValue(cc.rgbResult);
    ioB = GetBValue(cc.rgbResult);
    return true;
}

// ============================================================================
// Selection Collection & Right-Click Context Menu Hook
// ============================================================================
static int collectSelectedColorableGeomsRaw(ColorableGeom* outBuf, int maxCount) {
    int count = 0;
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return 0;
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
        if (!selMgr || reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) != 0) return 0;

        const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(vmcs, nullptr);
        if (!vec) return 0;
        void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
        if (!sBegin || sEnd <= sBegin) return 0;

        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        for (void* const* it = sBegin; it < sEnd && count < maxCount; ++it) {
            void* item = *it;
            if (!item) continue;
            void* objNode = dynCast(item, 0,
                                    reinterpret_cast<void*>(kRttiPropertySource),
                                    reinterpret_cast<void*>(kRttiObjectNode), 0);
            if (!objNode) continue;
            ColorableGeom cg{};
            if (extractColorableGeomFromObjectNode(objNode, cg)) {
                bool dup = false;
                for (int j = 0; j < count; ++j) {
                    if (outBuf[j].geom == cg.geom) { dup = true; break; }
                }
                if (!dup) outBuf[count++] = cg;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return count;
}

static std::vector<ColorableGeom> collectSelectedColorableGeoms() {
    ColorableGeom tmp[256];
    int n = collectSelectedColorableGeomsRaw(tmp, 256);
    std::vector<ColorableGeom> out;
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) out.push_back(tmp[i]);
    return out;
}

struct InjectedMenuState {
    HMENU hMenu = nullptr;
    HMENU hOpacitySub = nullptr;
    int firstAddedPos = -1;
    int addedCount = 0;
};

static void injectColorMenuItems(HMENU hMenu, const std::vector<ColorableGeom>& sel, InjectedMenuState& st) {
    if (!hMenu || sel.empty()) return;
    // Don't inject twice if already present
    if (GetMenuState(hMenu, kCmdSetObjectColour, MF_BYCOMMAND) != static_cast<UINT>(-1)) return;

    bool anyCustom = false;
    for (const auto& cg : sel) {
        if (isGeomCustomColored(cg.geom)) { anyCustom = true; break; }
    }

    int baseCount = GetMenuItemCount(hMenu);
    if (baseCount < 0) return;
    st.hMenu = hMenu;
    st.firstAddedPos = baseCount;

    HMENU hSub = CreatePopupMenu();
    if (hSub) {
        AppendMenuA(hSub, MF_STRING, kCmdOpacity100,   "100% (Opaque)");
        AppendMenuA(hSub, MF_STRING, kCmdOpacity75,    "75%");
        AppendMenuA(hSub, MF_STRING, kCmdOpacity50,    "50% (Glass)");
        AppendMenuA(hSub, MF_STRING, kCmdOpacity25,    "25%");
        AppendMenuA(hSub, MF_STRING, kCmdOpacity10,    "10%");
        AppendMenuA(hSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(hSub, MF_STRING, kCmdOpacityClass, "Class Default");
        st.hOpacitySub = hSub;
    }

    int added = 0;
    if (baseCount > 0 && AppendMenuA(hMenu, MF_SEPARATOR, 0, nullptr)) ++added;
    if (AppendMenuA(hMenu, MF_STRING, kCmdSetObjectColour, "Set Object Colour...")) ++added;
    if (hSub && AppendMenuA(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSub), "Object Opacity")) ++added;
    if (AppendMenuA(hMenu, MF_STRING | (anyCustom ? MF_ENABLED : MF_GRAYED),
                    kCmdResetObjectColour, "Reset to Class Colour")) ++added;
    st.addedCount = added;
    InterlockedIncrement(&g_stats.menuOpens);
}

static void cleanupColorMenuItems(InjectedMenuState& st) {
    if (!st.hMenu || st.addedCount <= 0) return;
    for (int i = st.addedCount - 1; i >= 0; --i) {
        RemoveMenu(st.hMenu, static_cast<UINT>(st.firstAddedPos + i), MF_BYPOSITION);
    }
    if (st.hOpacitySub) {
        DestroyMenu(st.hOpacitySub);
        st.hOpacitySub = nullptr;
    }
    st.addedCount = 0;
}

static bool handleColorMenuCommand(UINT cmd, HWND owner, const std::vector<ColorableGeom>& sel) {
    if (sel.empty()) return false;
    if (cmd == kCmdSetObjectColour) {
        float rgba[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
        getGeomCurrentRgba(sel[0].geom, rgba);
        uint8_t r = floatToU8(rgba[0]);
        uint8_t g = floatToU8(rgba[1]);
        uint8_t b = floatToU8(rgba[2]);
        if (promptWindowsColorPicker(owner, r, g, b)) {
            for (const auto& cg : sel) {
                setGeomCustomRgb(cg.geom, r, g, b, false);
            }
            triggerViewportRedraw();
        }
        return true;
    }
    if (cmd == kCmdResetObjectColour) {
        for (const auto& cg : sel) {
            resetGeomToClassColor(cg.geom, cg.fallbackClassMat, false);
        }
        triggerViewportRedraw();
        return true;
    }
    float newAlpha = -1.0f;
    switch (cmd) {
        case kCmdOpacity100: newAlpha = 1.00f; break;
        case kCmdOpacity75:  newAlpha = 0.75f; break;
        case kCmdOpacity50:  newAlpha = 0.50f; break;
        case kCmdOpacity25:  newAlpha = 0.25f; break;
        case kCmdOpacity10:  newAlpha = 0.10f; break;
        case kCmdOpacityClass: {
            for (const auto& cg : sel) {
                if (!isGeomCustomColored(cg.geom)) continue;
                const char* clsName = resolveDefaultClassMat(cg.geom, cg.fallbackClassMat);
                void* clsMat = resolveMaterialByName(clsName);
                float clsAlpha = 1.0f;
                if (clsMat && *reinterpret_cast<const uintptr_t*>(clsMat) == kVtblMaterial) {
                    clsAlpha = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(clsMat) + 0x14);
                }
                setGeomCustomOpacity(cg.geom, clsAlpha, false);
            }
            triggerViewportRedraw();
            return true;
        }
        default: return false;
    }
    if (newAlpha >= 0.0f) {
        for (const auto& cg : sel) {
            setGeomCustomOpacity(cg.geom, newAlpha, false);
        }
        triggerViewportRedraw();
        return true;
    }
    return false;
}

static BOOL WINAPI hook_TrackPopupMenu(HMENU hMenu, UINT uFlags, int x, int y,
                                       int nReserved, HWND hWnd, const RECT* prcRect) {
    auto sel = collectSelectedColorableGeoms();
    if (sel.empty() || !g_origTrackPopupMenu) {
        return g_origTrackPopupMenu ? g_origTrackPopupMenu(hMenu, uFlags, x, y, nReserved, hWnd, prcRect) : FALSE;
    }
    InjectedMenuState st{};
    injectColorMenuItems(hMenu, sel, st);

    bool callerWantedCmd = (uFlags & TPM_RETURNCMD) != 0;
    BOOL res = g_origTrackPopupMenu(hMenu, uFlags | TPM_RETURNCMD, x, y, nReserved, hWnd, prcRect);
    cleanupColorMenuItems(st);

    UINT cmd = static_cast<UINT>(res);
    if (cmd != 0 && handleColorMenuCommand(cmd, hWnd, sel)) {
        return callerWantedCmd ? 0 : TRUE;
    }
    if (callerWantedCmd) return res;
    if (cmd != 0 && hWnd) {
        PostMessageA(hWnd, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
    }
    return (res != 0) ? TRUE : FALSE;
}

static BOOL WINAPI hook_TrackPopupMenuEx(HMENU hMenu, UINT uFlags, int x, int y,
                                         HWND hWnd, LPTPMPARAMS lptpm) {
    auto sel = collectSelectedColorableGeoms();
    if (sel.empty() || !g_origTrackPopupMenuEx) {
        return g_origTrackPopupMenuEx ? g_origTrackPopupMenuEx(hMenu, uFlags, x, y, hWnd, lptpm) : FALSE;
    }
    InjectedMenuState st{};
    injectColorMenuItems(hMenu, sel, st);

    bool callerWantedCmd = (uFlags & TPM_RETURNCMD) != 0;
    BOOL res = g_origTrackPopupMenuEx(hMenu, uFlags | TPM_RETURNCMD, x, y, hWnd, lptpm);
    cleanupColorMenuItems(st);

    UINT cmd = static_cast<UINT>(res);
    if (cmd != 0 && handleColorMenuCommand(cmd, hWnd, sel)) {
        return callerWantedCmd ? 0 : TRUE;
    }
    if (callerWantedCmd) return res;
    if (cmd != 0 && hWnd) {
        PostMessageA(hWnd, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
    }
    return (res != 0) ? TRUE : FALSE;
}

// ============================================================================
// Patching Helpers & Install
// ============================================================================
static void* installInlineHookN(uintptr_t targetAddr, const uint8_t* expected, size_t nBytes,
                                void* detour, uint8_t* trampSlot) {
    auto* target = reinterpret_cast<uint8_t*>(targetAddr);
    if (memcmp(target, expected, nBytes) != 0) return nullptr;

    memcpy(trampSlot, target, nBytes);
    trampSlot[nBytes] = 0xE9;
    int32_t backRel = static_cast<int32_t>((targetAddr + nBytes) - (reinterpret_cast<uintptr_t>(trampSlot) + nBytes + 5));
    memcpy(trampSlot + nBytes + 1, &backRel, 4);
    FlushInstructionCache(GetCurrentProcess(), trampSlot, nBytes + 5);

    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(target, nBytes, PAGE_EXECUTE_READWRITE, &oldProt)) return nullptr;
    target[0] = 0xE9;
    int32_t hookRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(detour) - (targetAddr + 5));
    memcpy(target + 1, &hookRel, 4);
    for (size_t i = 5; i < nBytes; ++i) target[i] = 0x90;
    VirtualProtect(target, nBytes, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), target, nBytes);
    return trampSlot;
}

static bool patchExeIatByName(const char* dllName, const char* funcName, void* hookFn, void** outOrig) {
    HMODULE hExe = GetModuleHandleA(nullptr);
    if (!hExe) return false;
    auto* base = reinterpret_cast<uint8_t*>(hExe);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char* mod = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(mod, dllName) != 0) continue;
        auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (; origThunk->u1.AddressOfData; ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) continue;
            auto* imp = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + origThunk->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(imp->Name), funcName) == 0) {
                DWORD oldProt = 0, dummy = 0;
                if (VirtualProtect(&iatThunk->u1.Function, sizeof(uintptr_t), PAGE_READWRITE, &oldProt)) {
                    if (outOrig) *outOrig = reinterpret_cast<void*>(iatThunk->u1.Function);
                    iatThunk->u1.Function = reinterpret_cast<uintptr_t>(hookFn);
                    VirtualProtect(&iatThunk->u1.Function, sizeof(uintptr_t), oldProt, &dummy);
                    return true;
                }
            }
        }
    }
    return false;
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_OBJ_COLOR", nullptr, 0) > 0) {
        return;
    }
    ensureLock();

    uint8_t* trampPage = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (trampPage) {
        // 0x0052AD00: MOV EAX, FS:[0] (64 A1 00 00 00 00) -> 6 bytes
        static const uint8_t kExpectFindMat[6] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
        void* t1 = installInlineHookN(kAddrFindMaterial, kExpectFindMat, 6,
                                      reinterpret_cast<void*>(&hook_FindMaterial), trampPage);
        if (t1) {
            g_origFindMaterial = reinterpret_cast<FnFindMaterial>(t1);
            g_stats.findMatHooked = true;
        }

        // 0x00534E60: PUSH -1 (6A FF); PUSH 0x0088D648 (68 48 D6 88 00) -> 7 bytes
        static const uint8_t kExpectCreateRo[7] = { 0x6A, 0xFF, 0x68, 0x48, 0xD6, 0x88, 0x00 };
        void* t2 = installInlineHookN(kAddrCreateRenderObj, kExpectCreateRo, 7,
                                      reinterpret_cast<void*>(&hook_CreateRenderObj), trampPage + 24);
        if (t2) {
            g_origCreateRenderObj = reinterpret_cast<FnCreateRenderObj>(t2);
            g_stats.createRoHooked = true;
        }

        // 0x0053A930: MOV EAX, FS:[0] (64 A1 00 00 00 00) -> 6 bytes
        static const uint8_t kExpectGetCol[6] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
        void* t3 = installInlineHookN(kAddrGetRenderColor, kExpectGetCol, 6,
                                      reinterpret_cast<void*>(&hook_GetRenderColor), trampPage + 48);
        if (t3) {
            g_origGetRenderColor = reinterpret_cast<FnGetRenderColor>(t3);
        }
    }

    bool m1 = patchExeIatByName("USER32.dll", "TrackPopupMenu",
                                reinterpret_cast<void*>(&hook_TrackPopupMenu),
                                reinterpret_cast<void**>(&g_origTrackPopupMenu));
    bool m2 = patchExeIatByName("USER32.dll", "TrackPopupMenuEx",
                                reinterpret_cast<void*>(&hook_TrackPopupMenuEx),
                                reinterpret_cast<void**>(&g_origTrackPopupMenuEx));
    g_stats.menuHooked = (m1 || m2);
    g_stats.active = g_stats.findMatHooked;
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "objColor=%d/%d/%d customMats=%ld colorEdits=%ld resets=%ld opacityEdits=%ld menus=%ld",
             g_stats.findMatHooked ? 1 : 0,
             g_stats.createRoHooked ? 1 : 0,
             g_stats.menuHooked ? 1 : 0,
             g_stats.customMatsCreated,
             g_stats.colorEdits,
             g_stats.colorResets,
             g_stats.opacityEdits,
             g_stats.menuOpens);
}

#endif // REENDO_OBJ_COLOR_CORE_ONLY

} // namespace EndorphinObjColor
