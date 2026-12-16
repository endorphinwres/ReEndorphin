#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace EndorphinMeshScaleProp {

struct MeshScalePropStats {
    bool active = false;
    bool setParamHooksActive = false;
    bool uniformScaleHookActive = false;
    volatile LONG totalCalls = 0;
    volatile LONG graphicVisits = 0;
    volatile LONG geometryVisits = 0;
    volatile LONG geomInjected = 0;
    volatile LONG scaleRowsAdded = 0;
    volatile LONG scaleEditsApplied = 0;
    volatile LONG uniformEditsApplied = 0;
    volatile LONG matRowsAdded = 0;
    volatile LONG matEditsApplied = 0;
    volatile LONG colRowsAdded = 0;
    volatile LONG colEditsApplied = 0;
    uint32_t templateValKind = 12;
    uint32_t matValKind      = 0;
    uint32_t appliedStepMode = 1;
    double   appliedStepVal  = 0.01;
};

static MeshScalePropStats g_stats;

// Verified Endorphin 2.7.1.7332 PropertyManager, AttributeDef & Geometry addresses
static constexpr uintptr_t kAddrPropMgrPopulateChildren = 0x00676EC0; // __thiscall void(PropMgr*, SchemaNode*, void* iterType, void* objPtr, void* parentUi, void* parentIterPtr) [RET 0x14]
static constexpr uintptr_t kAddrPropMgrAddPropertyRow   = 0x006768F0; // __thiscall void*(PropMgr*, AttrDef*, ValPtr*, void* parentUi, PropIter* curIt, PropIter* parIt, const msvc8_str* label) [RET 0x18]
static constexpr uintptr_t kAddrSchemaDbFindByName      = 0x0067A050; // __thiscall void*(SchemaDb*, const msvc8_str*) [RET 4]
static constexpr uintptr_t kAddrAttrDefCtor             = 0x00689E20; // __thiscall void*(void* self, uint32_t a, uint32_t b) [RET 8], sizeof = 0x158
static constexpr uintptr_t kAddrIterIsNull              = 0x006616B0; // __thiscall uint8_t(PropIter*)
static constexpr uintptr_t kAddrIterGetSource           = 0x006616C0; // __thiscall void*(PropIter*)
static constexpr uintptr_t kAddrIterGetAttrVal          = 0x00661740; // __thiscall ValPtr*(PropIter*, ValPtr* out, void* attrDef) [RET 8]
static constexpr uintptr_t kAddrIterGetSubSource        = 0x00661840; // __thiscall PropIter*(PropIter*, PropIter* out, uint32_t propId) [RET 8]
static constexpr uintptr_t kAddrGeomSetParam0           = 0x005B1BE0; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kAddrGeomSetParam1           = 0x005B1CA0; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kAddrGeomSetParam2           = 0x005B1D60; // __thiscall void(Geometry*, float) [RET 4]
static constexpr uintptr_t kAddrSelMgrSetSelection      = 0x004B07E0; // __thiscall void(SelMgr*, vec*, a2, a3, a4, a5) [RET 0x14]
static constexpr uintptr_t kAddrExeNew                  = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kPtrNullValType              = 0x00B599BC; // global sentinel for empty ValuePtr.type

static constexpr uintptr_t kVtblGeometry                = 0x0095F88C; // Geometry::vftable
static constexpr uintptr_t kVtblGraphicData             = 0x0095AC64; // NMData::GraphicData::vftable
static constexpr uintptr_t kVtblParam0RW                = 0x0095FFD4; // ReadWriteMethodType<Geometry, param0> vftable (48 slots)
static constexpr uintptr_t kVtblDynamicEnumMat          = 0x0096552C; // DynamicEnumType<CollisionModelDataBase, Material> vftable (48 slots)
static constexpr uintptr_t kVtblBoolRW                  = 0x00964E1C; // ReadWriteMethodType<CollisionModelData, bool> vftable (reads byte at +0x19C)
static constexpr uintptr_t kVtblIntRW                   = 0x0093B24C; // ReadWriteMethodType<ImageExporter, int> vftable (reads int32 at +0x18 across all 48 slots!)
static constexpr uintptr_t kPtrMatListBegin             = 0x00B44C08; // std::vector<msvc8::string>::_Myfirst (stride 0x1C)
static constexpr uintptr_t kPtrMatListEnd               = 0x00B44C0C; // std::vector<msvc8::string>::_Mylast
static constexpr uintptr_t kVtblSlotMeshTypeGetProp     = 0x009608A4; // MeshType::vftable[0x48] -> 0x005B43B0
static constexpr uintptr_t kAddrOrigMeshTypeGetProp     = 0x005B43B0; // __thiscall ValPtr*(MeshType*, ValPtr* out, uint32_t propId, void* geom) [RET 0xC]

// Verified Property IDs in Endorphin's global table (0x00A9ECE8)
static constexpr uint32_t kPropIdGeometry         = 0x09C; // "Geometry"
static constexpr uint32_t kPropIdGraphic          = 0x0A3; // "Graphic" ("Graphical Object")
static constexpr uint32_t kPropIdCollisionEnabled = 0x223; // "collisionEnabled" -> Collision toggle checkbox
static constexpr uint32_t kPropIdHeight           = 0x271; // "height"
static constexpr uint32_t kPropIdLength           = 0x29E; // "length"
static constexpr uint32_t kPropIdMaterial         = 0x2B4; // "material" -> Collision material dropdown
static constexpr uint32_t kPropIdRadius           = 0x2F7; // "radius"
static constexpr uint32_t kPropIdScale    = 0x317; // "scale"  -> Uniform Scale (X, Y, Z proportionally)
static constexpr uint32_t kPropIdScale0   = 0x318; // "scale0" -> MeshType::param0 (X)
static constexpr uint32_t kPropIdScale1   = 0x319; // "scale1" -> MeshType::param1 (Y)
static constexpr uint32_t kPropIdScale2   = 0x31A; // "scale2" -> MeshType::param2 (Z)
static constexpr uint32_t kPropIdWidth    = 0x37E; // "width"
static constexpr uint32_t kPropIdObjColour   = 0x7F01; // Synthetic: Per-object Colour dropdown
static constexpr uint32_t kPropIdObjOpacity  = 0x7F02; // Synthetic: Per-object Opacity dropdown
static constexpr uint32_t kPropIdCharColour  = 0x7F03; // Synthetic: Whole-character Colour dropdown
static constexpr uint32_t kPropIdCharOpacity = 0x7F04; // Synthetic: Whole-character Opacity dropdown
static constexpr uintptr_t kRttiCharacterData = 0x00A2FB54; // RTTI: NMData::CharacterData

// Endorphin's MSVCP80 std::string IAT slots
static constexpr uintptr_t kIatMsvc8StrCtorCStr = 0x00924FE4;
static constexpr uintptr_t kIatMsvc8StrCtorDef  = 0x00924FE8;
static constexpr uintptr_t kIatMsvc8StrAssign   = 0x00924FDC;
static constexpr uintptr_t kIatMsvc8StrCStr     = 0x00924FF0;
static constexpr uintptr_t kIatMsvc8StrDtor     = 0x00924FF4;

struct PropIter {
    void* iterType;
    void* objPtr;
};

struct ValPtr {
    void* data;
    void* type;
};

typedef void    (__fastcall *FnPopulateChildren)(void* propMgr, void* edx,
                                                 void* schemaNode,
                                                 void* iterType, void* objPtr,
                                                 void* parentUiItem, void* parentIterPtr);
typedef void*   (__fastcall *FnAddPropertyRow)(void* propMgr, void* edx,
                                               void* attrDef, ValPtr* valPtr,
                                               void* parentUiItem, PropIter* curIt,
                                               PropIter* parIt, const void* customLabelStr);
typedef void*   (__fastcall *FnSchemaFindByName)(void* schemaDb, void* edx, const void* msvc8Str);
typedef void*   (__fastcall *FnAttrDefCtor)(void* self, void* edx, uint32_t a, uint32_t b);
typedef uint8_t (__fastcall *FnIterIsNull)(PropIter* it, void* edx);
typedef void*   (__fastcall *FnIterGetSource)(PropIter* it, void* edx);
typedef ValPtr* (__fastcall *FnIterGetAttrVal)(PropIter* it, void* edx, ValPtr* out, void* attrDef);
typedef PropIter* (__fastcall *FnIterGetSubSource)(PropIter* it, void* edx, PropIter* out, uint32_t propId);
typedef ValPtr* (__fastcall *FnMeshTypeGetProp)(void* meshType, void* edx, ValPtr* out, uint32_t propId, void* geom);
typedef float   (__fastcall *FnValGetFloat)(void* valType, void* edx, ValPtr* vp);
typedef int     (__fastcall *FnValGetInt)(void* valType, void* edx, ValPtr* vp);
typedef uint8_t (__fastcall *FnValGetBool)(void* valType, void* edx, ValPtr* vp);
typedef void    (__fastcall *FnValRelease)(void* valType, void* edx, ValPtr* vp);
typedef void    (__fastcall *FnGeomSetParam)(void* geom, void* edx, float val);
typedef void    (__fastcall *FnSelMgrSetSel)(void* selMgr, void* edx, void* itemsVec, void* a2, void* a3, void* a4, void* a5);
typedef void    (__fastcall *FnPrimSetSize)(void* vpPrim, void* edx, const float* size4);
typedef void*   (__cdecl    *FnExeNew)(size_t sz);

typedef void*       (__fastcall *FnMsvc8Ctor)(void* str, void* edx, const char* s);
typedef void*       (__fastcall *FnMsvc8CtorDef)(void* str, void* edx);
typedef void*       (__fastcall *FnMsvc8Assign)(void* str, void* edx, const void* other);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void        (__fastcall *FnMsvc8Dtor)(void* str, void* edx);

static FnPopulateChildren g_origPopulateChildren = nullptr;
static FnIterGetAttrVal   g_origIterGetAttrVal   = nullptr;
static FnMeshTypeGetProp  g_origMeshTypeGetProp  = nullptr;
static FnGeomSetParam     g_origSetParam0        = nullptr;
static FnGeomSetParam     g_origSetParam1        = nullptr;
static FnGeomSetParam     g_origSetParam2        = nullptr;
static FnSelMgrSetSel     g_origSelMgrSetSel     = nullptr;

// Persistent synthetic AttributeDef descriptors: [0]=Scale (uniform), [1]=Scale X, [2]=Scale Y, [3]=Scale Z
static uint8_t* g_scaleAttrDefs[4] = { nullptr, nullptr, nullptr, nullptr };
static uint8_t* g_materialAttrDef  = nullptr;
static uint8_t* g_collisionAttrDef = nullptr;
static uint8_t* g_objColourAttrDef   = nullptr;
static uint8_t* g_objOpacityAttrDef  = nullptr;
static uint8_t* g_charColourAttrDef  = nullptr;
static uint8_t* g_charOpacityAttrDef = nullptr;

// Static enum option entry (0x38 bytes: two MSVCP80 std::strings at +0x00 and +0x1C, per 0x0060E860 / 0x0041CD10)
struct alignas(8) StaticEnumOptEntry {
    uint8_t displayStr[0x1C];
    uint8_t valueStr[0x1C];
};
static_assert(sizeof(StaticEnumOptEntry) == 0x38, "StaticEnumOptEntry must be 0x38 bytes");

static StaticEnumOptEntry g_colourEnumEntries[2 + EndorphinObjColor::kColorPresetCount] = {};
static StaticEnumOptEntry g_opacityEnumEntries[6] = {};

static void*  g_objColourVtblRaw[49]  = {};
static void*  g_objColourTypeObj      = nullptr;
static bool   g_objColourVtblInit     = false;

static void*  g_objOpacityVtblRaw[49]  = {};
static void*  g_objOpacityTypeObj      = nullptr;
static bool   g_objOpacityVtblInit     = false;

static void*  g_charColourVtblRaw[49]  = {};
static void*  g_charColourTypeObj      = nullptr;
static bool   g_charColourVtblInit     = false;

static void*  g_charOpacityVtblRaw[49] = {};
static void*  g_charOpacityTypeObj     = nullptr;
static bool   g_charOpacityVtblInit    = false;

// Proxy layout matching kVtblIntRW (0x0093B24C): ALL 48 vtable slots read *(int32_t*)(this + 0x18) safely!
struct alignas(8) ObjColorIntProxy {
    uint8_t pad0[0x18];
    int32_t enumIndex; // +0x18
    void*   geom;      // +0x1C: owning Geometry*
};
static_assert(offsetof(ObjColorIntProxy, enumIndex) == 0x18, "enumIndex must be at +0x18");

static std::unordered_map<void*, ObjColorIntProxy*> g_colourProxies;
static std::unordered_map<void*, ObjColorIntProxy*> g_opacityProxies;
static std::unordered_map<void*, ObjColorIntProxy*> g_charColourProxies;
static std::unordered_map<void*, ObjColorIntProxy*> g_charOpacityProxies;

// Short-lived cache so picking "Custom Colour..." with multiple objects selected opens the picker ONCE
static ULONGLONG g_lastPickTickMs = 0;
static bool      g_lastPickOk     = false;
static uint8_t   g_lastPickRgb[3] = { 220, 55, 55 };

static int computeGeomColourIdx(void* geom) {
    if (!geom || !EndorphinObjColor::isGeomCustomColored(geom)) return 0; // Class Default
    float rgba[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
    EndorphinObjColor::getGeomCurrentRgba(geom, rgba);
    uint8_t r = EndorphinObjColor::floatToU8(rgba[0]);
    uint8_t g = EndorphinObjColor::floatToU8(rgba[1]);
    uint8_t b = EndorphinObjColor::floatToU8(rgba[2]);
    for (size_t i = 0; i < EndorphinObjColor::kColorPresetCount; ++i) {
        const auto& p = EndorphinObjColor::kColorPresets[i];
        int dr = static_cast<int>(r) - static_cast<int>(p.r);
        int dg = static_cast<int>(g) - static_cast<int>(p.g);
        int db = static_cast<int>(b) - static_cast<int>(p.b);
        if (dr >= -4 && dr <= 4 && dg >= -4 && dg <= 4 && db >= -4 && db <= 4) {
            return static_cast<int>(2 + i);
        }
    }
    return 1; // Custom Colour...
}

static int computeGeomOpacityIdx(void* geom) {
    if (!geom || !EndorphinObjColor::isGeomCustomColored(geom)) return 0; // Class Default
    float rgba[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
    EndorphinObjColor::getGeomCurrentRgba(geom, rgba);
    float a = rgba[3];
    if (a >= 0.90f) return 1; // 100%
    if (a >= 0.62f) return 2; // 75%
    if (a >= 0.37f) return 3; // 50%
    if (a >= 0.17f) return 4; // 25%
    return 5;                 // 10%
}

static ObjColorIntProxy* getOrCreateColourProxy(void* geom, bool isOpacity) {
    if (!geom) return nullptr;
    auto& mapRef = isOpacity ? g_opacityProxies : g_colourProxies;
    auto it = mapRef.find(geom);
    ObjColorIntProxy* proxy = (it != mapRef.end()) ? it->second : nullptr;
    if (!proxy) {
        proxy = new ObjColorIntProxy();
        memset(proxy, 0, sizeof(ObjColorIntProxy));
        proxy->geom = geom;
        mapRef[geom] = proxy;
    }
    proxy->enumIndex = isOpacity ? computeGeomOpacityIdx(geom) : computeGeomColourIdx(geom);
    return proxy;
}

static void __fastcall objColour_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<ObjColorIntProxy*>(dst->data);
    void* geom = proxy->geom;
    if (!geom) return;
    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[2]) return;
    int idx = reinterpret_cast<FnValGetInt>(srcVtbl[2])(src->type, nullptr, src);

    if (idx == 0) {
        EndorphinObjColor::resetGeomToClassColor(geom, nullptr, true);
    } else if (idx == 1) {
        ULONGLONG now = GetTickCount64();
        if (now - g_lastPickTickMs > 600) {
            float rgba[4] = { 0.7f, 0.7f, 0.7f, 1.0f };
            EndorphinObjColor::getGeomCurrentRgba(geom, rgba);
            uint8_t r = EndorphinObjColor::floatToU8(rgba[0]);
            uint8_t g = EndorphinObjColor::floatToU8(rgba[1]);
            uint8_t b = EndorphinObjColor::floatToU8(rgba[2]);
            g_lastPickOk = EndorphinObjColor::promptWindowsColorPicker(nullptr, r, g, b);
            if (g_lastPickOk) {
                g_lastPickRgb[0] = r;
                g_lastPickRgb[1] = g;
                g_lastPickRgb[2] = b;
            }
            g_lastPickTickMs = GetTickCount64();
        }
        if (g_lastPickOk) {
            EndorphinObjColor::setGeomCustomRgb(geom, g_lastPickRgb[0], g_lastPickRgb[1], g_lastPickRgb[2], true);
        }
    } else if (idx >= 2 && idx < static_cast<int>(2 + EndorphinObjColor::kColorPresetCount)) {
        const auto& p = EndorphinObjColor::kColorPresets[idx - 2];
        EndorphinObjColor::setGeomCustomRgb(geom, p.r, p.g, p.b, true);
    }
    proxy->enumIndex = computeGeomColourIdx(geom);
}

static void ensureObjColourVtbl() {
    if (g_objColourVtblInit) return;
    memcpy(g_objColourVtblRaw, reinterpret_cast<const void*>(kVtblIntRW - sizeof(void*)), sizeof(g_objColourVtblRaw));
    g_objColourVtblRaw[1 + (0xA4/4)] = reinterpret_cast<void*>(&objColour_setValue);
    g_objColourTypeObj = &g_objColourVtblRaw[1];
    g_objColourVtblInit = true;
}

static void __fastcall objOpacity_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<ObjColorIntProxy*>(dst->data);
    void* geom = proxy->geom;
    if (!geom) return;
    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[2]) return;
    int idx = reinterpret_cast<FnValGetInt>(srcVtbl[2])(src->type, nullptr, src);

    if (idx == 0) {
        if (EndorphinObjColor::isGeomCustomColored(geom)) {
            const char* clsName = EndorphinObjColor::resolveDefaultClassMat(geom, nullptr);
            void* clsMat = EndorphinObjColor::resolveMaterialByName(clsName);
            float clsAlpha = 1.0f;
            if (clsMat && *reinterpret_cast<const uintptr_t*>(clsMat) == EndorphinObjColor::kVtblMaterial) {
                clsAlpha = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(clsMat) + 0x14);
            }
            EndorphinObjColor::setGeomCustomOpacity(geom, clsAlpha, true);
        }
    } else {
        static constexpr float kAlphaSteps[5] = { 1.00f, 0.75f, 0.50f, 0.25f, 0.10f };
        if (idx >= 1 && idx <= 5) {
            EndorphinObjColor::setGeomCustomOpacity(geom, kAlphaSteps[idx - 1], true);
        }
    }
    proxy->enumIndex = computeGeomOpacityIdx(geom);
}

static void ensureObjOpacityVtbl() {
    if (g_objOpacityVtblInit) return;
    memcpy(g_objOpacityVtblRaw, reinterpret_cast<const void*>(kVtblIntRW - sizeof(void*)), sizeof(g_objOpacityVtblRaw));
    g_objOpacityVtblRaw[1 + (0xA4/4)] = reinterpret_cast<void*>(&objOpacity_setValue);
    g_objOpacityTypeObj = &g_objOpacityVtblRaw[1];
    g_objOpacityVtblInit = true;
}

static bool isCharacterDataSource(void* src) {
    if (!src) return false;
    __try {
        auto dynCast = reinterpret_cast<EndorphinObjColor::FnRtDynCast>(EndorphinObjColor::kAddrRtDynamicCast);
        return dynCast(src, 0,
                       reinterpret_cast<void*>(EndorphinObjColor::kRttiPropertySource),
                       reinterpret_cast<void*>(kRttiCharacterData), 0) != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static ObjColorIntProxy* getOrCreateCharColourProxy(void* charNode, bool isOpacity) {
    auto& mapRef = isOpacity ? g_charOpacityProxies : g_charColourProxies;
    auto it = mapRef.find(charNode);
    ObjColorIntProxy* proxy = (it != mapRef.end()) ? it->second : nullptr;
    if (!proxy) {
        proxy = new ObjColorIntProxy();
        memset(proxy, 0, sizeof(ObjColorIntProxy));
        proxy->geom = charNode;
        mapRef[charNode] = proxy;
    }
    void* firstGeom = EndorphinObjColor::getCharacterFirstColorableGeom(charNode);
    proxy->enumIndex = firstGeom
        ? (isOpacity ? computeGeomOpacityIdx(firstGeom) : computeGeomColourIdx(firstGeom))
        : 0;
    return proxy;
}

static void __fastcall charColour_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<ObjColorIntProxy*>(dst->data);
    void* charNode = proxy->geom;
    if (!charNode) return;
    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[2]) return;
    int idx = reinterpret_cast<FnValGetInt>(srcVtbl[2])(src->type, nullptr, src);

    if (idx == 0) {
        EndorphinObjColor::resetCharacterColor(charNode);
    } else if (idx == 1) {
        ULONGLONG now = GetTickCount64();
        if (now - g_lastPickTickMs > 600) {
            float rgba[4] = { 0.8f, 0.25f, 0.25f, 1.0f };
            void* fg = EndorphinObjColor::getCharacterFirstColorableGeom(charNode);
            if (fg) EndorphinObjColor::getGeomCurrentRgba(fg, rgba);
            uint8_t r = EndorphinObjColor::floatToU8(rgba[0]);
            uint8_t g = EndorphinObjColor::floatToU8(rgba[1]);
            uint8_t b = EndorphinObjColor::floatToU8(rgba[2]);
            g_lastPickOk = EndorphinObjColor::promptWindowsColorPicker(nullptr, r, g, b);
            if (g_lastPickOk) {
                g_lastPickRgb[0] = r;
                g_lastPickRgb[1] = g;
                g_lastPickRgb[2] = b;
            }
            g_lastPickTickMs = GetTickCount64();
        }
        if (g_lastPickOk) {
            EndorphinObjColor::setCharacterCustomRgb(charNode, g_lastPickRgb[0], g_lastPickRgb[1], g_lastPickRgb[2]);
        }
    } else if (idx >= 2 && idx < static_cast<int>(2 + EndorphinObjColor::kColorPresetCount)) {
        const auto& p = EndorphinObjColor::kColorPresets[idx - 2];
        EndorphinObjColor::setCharacterCustomRgb(charNode, p.r, p.g, p.b);
    }
    void* fg = EndorphinObjColor::getCharacterFirstColorableGeom(charNode);
    proxy->enumIndex = fg ? computeGeomColourIdx(fg) : 0;
}

static void ensureCharColourVtbl() {
    if (g_charColourVtblInit) return;
    memcpy(g_charColourVtblRaw, reinterpret_cast<const void*>(kVtblIntRW - sizeof(void*)), sizeof(g_charColourVtblRaw));
    g_charColourVtblRaw[1 + (0xA4/4)] = reinterpret_cast<void*>(&charColour_setValue);
    g_charColourTypeObj = &g_charColourVtblRaw[1];
    g_charColourVtblInit = true;
}

static void __fastcall charOpacity_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<ObjColorIntProxy*>(dst->data);
    void* charNode = proxy->geom;
    if (!charNode) return;
    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[2]) return;
    int idx = reinterpret_cast<FnValGetInt>(srcVtbl[2])(src->type, nullptr, src);

    if (idx == 0) {
        EndorphinObjColor::setCharacterCustomOpacity(charNode, 1.0f, true);
    } else {
        static constexpr float kAlphaSteps[5] = { 1.00f, 0.75f, 0.50f, 0.25f, 0.10f };
        if (idx >= 1 && idx <= 5) {
            EndorphinObjColor::setCharacterCustomOpacity(charNode, kAlphaSteps[idx - 1], false);
        }
    }
    void* fg = EndorphinObjColor::getCharacterFirstColorableGeom(charNode);
    proxy->enumIndex = fg ? computeGeomOpacityIdx(fg) : 0;
}

static void ensureCharOpacityVtbl() {
    if (g_charOpacityVtblInit) return;
    memcpy(g_charOpacityVtblRaw, reinterpret_cast<const void*>(kVtblIntRW - sizeof(void*)), sizeof(g_charOpacityVtblRaw));
    g_charOpacityVtblRaw[1 + (0xA4/4)] = reinterpret_cast<void*>(&charOpacity_setValue);
    g_charOpacityTypeObj = &g_charOpacityVtblRaw[1];
    g_charOpacityVtblInit = true;
}

static ValPtr* __fastcall hook_IterGetAttrVal(PropIter* it, void* /*edx*/, ValPtr* out, void* attrDef) {
    if (it && out && attrDef) {
        uint32_t pid = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(attrDef) + 0x4C);
        if (pid == kPropIdObjColour || pid == kPropIdObjOpacity) {
            void* src = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(it, nullptr);
            if (src && *reinterpret_cast<const uintptr_t*>(src) == kVtblGeometry) {
                bool isOpacity = (pid == kPropIdObjOpacity);
                ObjColorIntProxy* proxy = getOrCreateColourProxy(src, isOpacity);
                if (proxy) {
                    if (isOpacity) {
                        ensureObjOpacityVtbl();
                        out->data = proxy;
                        out->type = &g_objOpacityTypeObj;
                    } else {
                        ensureObjColourVtbl();
                        out->data = proxy;
                        out->type = &g_objColourTypeObj;
                    }
                    return out;
                }
            }
        } else if (pid == kPropIdCharColour || pid == kPropIdCharOpacity) {
            void* src = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(it, nullptr);
            if (src && (isCharacterDataSource(src) || EndorphinObjColor::getCharacterFirstColorableGeom(src) != nullptr)) {
                bool isOpacity = (pid == kPropIdCharOpacity);
                ObjColorIntProxy* proxy = getOrCreateCharColourProxy(src, isOpacity);
                if (proxy) {
                    if (isOpacity) {
                        ensureCharOpacityVtbl();
                        out->data = proxy;
                        out->type = &g_charOpacityTypeObj;
                    } else {
                        ensureCharColourVtbl();
                        out->data = proxy;
                        out->type = &g_charColourTypeObj;
                    }
                    return out;
                }
            }
        }
    }
    return g_origIterGetAttrVal ? g_origIterGetAttrVal(it, nullptr, out, attrDef) : out;
}

// Custom ValueType singleton for Uniform Scale (clones param0_RW vtable, overrides setValue [0xA4])
static void*  g_uniformScaleVtbl[48] = {};
static void*  g_uniformScaleTypeObj  = nullptr;
static bool   g_uniformVtblInit      = false;

// Custom ValueType singleton for 3D Model Material dropdown (clones DynamicEnumType<CollisionModelDataBase> 0x0096552C)
// Slot [0] holds the MSVC RTTI CompleteObjectLocator* from (kVtblDynamicEnumMat - 4) so dynamic_cast<DynamicEnum*> succeeds!
static void*  g_meshMatVtblRaw[49]   = {};
static void*  g_meshMatTypeObj       = nullptr;
static bool   g_meshMatVtblInit      = false;

// Custom ValueType singleton for 3D Model Collision toggle checkbox (clones ReadWriteMethodType<CollisionModelData, bool> 0x00964E1C)
static void*  g_meshColVtblRaw[49]   = {};
static void*  g_meshColTypeObj       = nullptr;
static bool   g_meshColVtblInit      = false;

// Proxy layout matching CollisionModelDataBase::getMaterialNameIndex (+0x17C) & CollisionModelData::collidesWithParent (+0x19C)
struct alignas(8) MeshMaterialProxy {
    uint8_t pad0[0x17C];
    uint8_t matNameStr[0x1C]; // +0x17C: real MSVCP80 std::string (read by 0x005C3FB0)
    int32_t matIndex;         // +0x198: cached index
    uint8_t colEnabled;       // +0x19C: bool (read by 0x005B6470 across all 48 slots of kVtblBoolRW!)
    uint8_t pad1[3];          // +0x19D: alignment
    void*   graphicNode;      // +0x1A0: owning NMData::GraphicData*
};
static_assert(offsetof(MeshMaterialProxy, matNameStr) == 0x17C, "matNameStr must be at +0x17C");
static_assert(offsetof(MeshMaterialProxy, matIndex)   == 0x198, "matIndex must be at +0x198");
static_assert(offsetof(MeshMaterialProxy, colEnabled) == 0x19C, "colEnabled must be at +0x19C");

static std::unordered_map<void*, MeshMaterialProxy*> g_matProxies;

static void setMsvc8String(void* dstStrObj, const char* text);
static void notifyGraphicViewportPrimIfMesh(void* geom);
static inline float sanitizeScaleForMesh(void* geom, float val);

static MeshMaterialProxy* getOrCreateMaterialProxy(void* geom) {
    if (!geom) return nullptr;
    uint8_t* g = reinterpret_cast<uint8_t*>(geom);
    if (*reinterpret_cast<const uintptr_t*>(g) != kVtblGeometry) return nullptr;
    if (*reinterpret_cast<const int*>(g + 0x08) != 15) return nullptr; // MeshType only
    uint8_t* gd = g - 0x154;
    if (*reinterpret_cast<const uintptr_t*>(gd) != kVtblGraphicData) return nullptr;

    auto it = g_matProxies.find(gd);
    MeshMaterialProxy* proxy = (it != g_matProxies.end()) ? it->second : nullptr;
    if (!proxy) {
        auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
        if (!fnCtorDef) return nullptr;
        proxy = new MeshMaterialProxy();
        memset(proxy, 0, sizeof(MeshMaterialProxy));
        fnCtorDef(proxy->matNameStr, nullptr);
        proxy->graphicNode = gd;
        g_matProxies[gd] = proxy;
    }

    std::string curMat = EndorphinMeshCol::getGraphicMaterialOverride(gd);
    setMsvc8String(proxy->matNameStr, curMat.c_str());
    proxy->colEnabled = EndorphinMeshCol::isGraphicCollisionEnabled(gd) ? 1u : 0u;
    return proxy;
}

static void __fastcall meshMaterial_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<MeshMaterialProxy*>(dst->data);
    if (!proxy->graphicNode) return;

    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[2]) return;
    int newIdx = reinterpret_cast<FnValGetInt>(srcVtbl[2])(src->type, nullptr, src);

    const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(kPtrMatListBegin);
    const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(kPtrMatListEnd);
    if (!begin || !end || end <= begin) return;
    int count = static_cast<int>((end - begin) / 0x1Cu);
    if (newIdx < 0 || newIdx >= count) return;

    auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    if (!fnCStr) return;
    const char* matName = fnCStr(begin + static_cast<size_t>(newIdx) * 0x1Cu, nullptr);
    if (!matName || !matName[0]) matName = "default";

    proxy->matIndex = newIdx;
    setMsvc8String(proxy->matNameStr, matName);
    EndorphinMeshCol::setGraphicMaterialOverride(proxy->graphicNode, matName);
    InterlockedIncrement(&g_stats.matEditsApplied);
}

static void ensureMeshMaterialVtbl() {
    if (g_meshMatVtblInit) return;
    memcpy(g_meshMatVtblRaw, reinterpret_cast<const void*>(kVtblDynamicEnumMat - sizeof(void*)), sizeof(g_meshMatVtblRaw));
    g_meshMatVtblRaw[1 + (0xA4 / 4)] = reinterpret_cast<void*>(&meshMaterial_setValue);
    g_meshMatTypeObj = &g_meshMatVtblRaw[1];
    g_meshMatVtblInit = true;
}

static void __fastcall meshCol_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    auto* proxy = reinterpret_cast<MeshMaterialProxy*>(dst->data);
    if (!proxy->graphicNode) return;
    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[3]) return;
    uint8_t enabled = reinterpret_cast<FnValGetBool>(srcVtbl[3])(src->type, nullptr, src);
    proxy->colEnabled = enabled ? 1u : 0u;
    EndorphinMeshCol::setGraphicCollisionEnabled(proxy->graphicNode, enabled != 0);
    InterlockedIncrement(&g_stats.colEditsApplied);
}

static void ensureMeshCollisionVtbl() {
    if (g_meshColVtblInit) return;
    memcpy(g_meshColVtblRaw, reinterpret_cast<const void*>(kVtblBoolRW - sizeof(void*)), sizeof(g_meshColVtblRaw));
    g_meshColVtblRaw[1 + (0xA4 / 4)] = reinterpret_cast<void*>(&meshCol_setValue);
    g_meshColTypeObj = &g_meshColVtblRaw[1];
    g_meshColVtblInit = true;
}

static void __fastcall uniformScale_setValue(void* /*valType*/, void* /*edx*/, ValPtr* dst, ValPtr* src) {
    if (!dst || !dst->data || !src || !src->type) return;
    void* geom = dst->data;
    uint8_t* g = reinterpret_cast<uint8_t*>(geom);
    if (*reinterpret_cast<const uintptr_t*>(g) != kVtblGeometry) return;

    void** srcVtbl = *reinterpret_cast<void***>(src->type);
    if (!srcVtbl || !srcVtbl[1]) return;
    float newScale = reinterpret_cast<FnValGetFloat>(srcVtbl[1])(src->type, nullptr, src);
    newScale = sanitizeScaleForMesh(geom, newScale);

    float sx = *reinterpret_cast<const float*>(g + 0x10);
    float sy = *reinterpret_cast<const float*>(g + 0x14);
    float sz = *reinterpret_cast<const float*>(g + 0x18);

    float nx = newScale;
    float ny = newScale;
    float nz = newScale;
    if (fabsf(sx) > 1e-5f) {
        const float eps = 1e-4f * (fabsf(sx) > 1.0f ? fabsf(sx) : 1.0f);
        const double ratio = static_cast<double>(newScale) / static_cast<double>(sx);
        if (fabsf(sy - sx) > eps) {
            ny = sanitizeScaleForMesh(geom, static_cast<float>(static_cast<double>(sy) * ratio));
        }
        if (fabsf(sz - sx) > eps) {
            nz = sanitizeScaleForMesh(geom, static_cast<float>(static_cast<double>(sz) * ratio));
        }
    }

    if (g_origSetParam0) g_origSetParam0(geom, nullptr, nx);
    if (g_origSetParam1) g_origSetParam1(geom, nullptr, ny);
    if (g_origSetParam2) g_origSetParam2(geom, nullptr, nz);
    notifyGraphicViewportPrimIfMesh(geom);
    InterlockedIncrement(&g_stats.uniformEditsApplied);
}

static void ensureUniformScaleVtbl() {
    if (g_uniformVtblInit) return;
    memcpy(g_uniformScaleVtbl, reinterpret_cast<const void*>(kVtblParam0RW), sizeof(g_uniformScaleVtbl));
    g_uniformScaleVtbl[0xA4 / 4] = reinterpret_cast<void*>(&uniformScale_setValue);
    g_uniformScaleTypeObj = g_uniformScaleVtbl;
    g_uniformVtblInit = true;
}

static ValPtr* __fastcall hook_MeshTypeGetProp(void* meshType, void* /*edx*/,
                                               ValPtr* out, uint32_t propId, void* geom) {
    if (propId == kPropIdScale && out && geom) {
        ensureUniformScaleVtbl();
        out->data = geom;
        out->type = &g_uniformScaleTypeObj;
        return out;
    }
    if (propId == kPropIdMaterial && out && geom) {
        MeshMaterialProxy* proxy = getOrCreateMaterialProxy(geom);
        if (proxy) {
            ensureMeshMaterialVtbl();
            out->data = proxy;
            out->type = &g_meshMatTypeObj;
            return out;
        }
    }
    if (propId == kPropIdCollisionEnabled && out && geom) {
        MeshMaterialProxy* proxy = getOrCreateMaterialProxy(geom);
        if (proxy) {
            ensureMeshCollisionVtbl();
            out->data = proxy;
            out->type = &g_meshColTypeObj;
            return out;
        }
    }
    return g_origMeshTypeGetProp(meshType, nullptr, out, propId, geom);
}

static void setMsvc8String(void* dstStrObj, const char* text) {
    if (!dstStrObj || !text) return;
    auto fnCStr   = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    auto fnCtor   = *reinterpret_cast<FnMsvc8Ctor const*>(kIatMsvc8StrCtorCStr);
    auto fnAssign = *reinterpret_cast<FnMsvc8Assign const*>(kIatMsvc8StrAssign);
    auto fnDtor   = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCStr || !fnCtor || !fnAssign || !fnDtor) return;

    const char* cur = fnCStr(dstStrObj, nullptr);
    if (cur && strcmp(cur, text) == 0) return;

    alignas(8) uint8_t tmp[64];
    memset(tmp, 0, sizeof(tmp));
    fnCtor(tmp, nullptr, text);
    fnAssign(dstStrObj, nullptr, tmp);
    fnDtor(tmp, nullptr);
}

static uint8_t* findSchemaNodeByName(void* schemaDb, const char* name) {
    if (!schemaDb || !name || !name[0]) return nullptr;
    auto fnCtor = *reinterpret_cast<FnMsvc8Ctor const*>(kIatMsvc8StrCtorCStr);
    auto fnDtor = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCtor || !fnDtor) return nullptr;

    alignas(8) uint8_t tmp[64];
    memset(tmp, 0, sizeof(tmp));
    fnCtor(tmp, nullptr, name);
    void* node = reinterpret_cast<FnSchemaFindByName>(kAddrSchemaDbFindByName)(schemaDb, nullptr, tmp);
    fnDtor(tmp, nullptr);
    return reinterpret_cast<uint8_t*>(node);
}

static uint32_t detectFloatValKindFromSchema(const uint8_t* geomSchema) {
    if (!geomSchema) return 12;
    const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(geomSchema + 0x144);
    const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(geomSchema + 0x148);
    if (!begin || end <= begin) return 12;
    size_t bytes = static_cast<size_t>(end - begin);
    if ((bytes % 0x24u) != 0 || (bytes / 0x24u) > 256u) return 12;
    for (const uint8_t* p = begin; p < end; p += 0x24u) {
        const uint8_t* attrDef = *reinterpret_cast<const uint8_t* const*>(p);
        if (!attrDef) continue;
        uint32_t pid = *reinterpret_cast<const uint32_t*>(attrDef + 0x4C);
        if (pid == kPropIdWidth || pid == kPropIdHeight || pid == kPropIdLength || pid == kPropIdRadius) {
            uint32_t vk = *reinterpret_cast<const uint32_t*>(attrDef + 0x48);
            // Only accept float kinds (11 or 12; 7/8 are integer spinboxes per 0x00448F63!)
            if (vk == 11 || vk == 12) {
                return vk;
            }
        }
    }
    return 12; // Verified float spinbox (0x0041F9BA -> 0x00448DD0)
}

// Configure smooth, fine-precision spinbox step matching Geometry's native Scale / lengthScale (0x00448BF0)
static void applyFineSpinStep(uint8_t* attrDef, const uint8_t* geomSchema, void* schemaDb) {
    if (!attrDef) return;
    // Default: fixed 0.01 step (1% increments: 1.000 -> 1.010 -> 1.020)
    uint32_t stepMode = 1;
    double   stepVal  = 0.01;

    // 1. Prefer Geometry's own native "scale" (0x317) attribute step spec if it defines one
    bool foundNative = false;
    if (geomSchema) {
        const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(geomSchema + 0x144);
        const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(geomSchema + 0x148);
        if (begin && end > begin) {
            size_t bytes = static_cast<size_t>(end - begin);
            if ((bytes % 0x24u) == 0 && (bytes / 0x24u) <= 256u) {
                for (const uint8_t* p = begin; p < end; p += 0x24u) {
                    const uint8_t* ad = *reinterpret_cast<const uint8_t* const*>(p);
                    if (ad && *reinterpret_cast<const uint32_t*>(ad + 0x4C) == kPropIdScale) {
                        uint32_t m = *reinterpret_cast<const uint32_t*>(ad + 0xFC);
                        double   v = *reinterpret_cast<const double*>(ad + 0x128);
                        if ((m == 1 || m == 2 || m == 3) && v > 1e-6 && v <= 0.1) {
                            stepMode = m;
                            stepVal  = v;
                            foundNative = true;
                        }
                        break;
                    }
                }
            }
        }
    }

    // 2. Otherwise adopt Endorphin's "lengthScale" schema attribute step if present
    if (!foundNative && schemaDb) {
        uint8_t* ls = findSchemaNodeByName(schemaDb, "lengthScale");
        if (ls) {
            uint32_t lsMode = *reinterpret_cast<const uint32_t*>(ls + 0xFC);
            double   lsVal  = *reinterpret_cast<const double*>(ls + 0x128);
            if ((lsMode == 1 || lsMode == 2) && lsVal > 1e-6 && lsVal <= 0.1) {
                stepMode = lsMode;
                stepVal  = lsVal;
            }
        }
    }

    *reinterpret_cast<uint32_t*>(attrDef + 0xFC)  = stepMode;
    *reinterpret_cast<double*>(attrDef + 0x128)   = stepVal;
    g_stats.appliedStepMode = stepMode;
    g_stats.appliedStepVal  = stepVal;
}

static bool schemaHasAttrPropId(const uint8_t* schemaNode, uint32_t targetId) {
    const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x144);
    const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x148);
    if (!begin || end <= begin) return false;
    size_t bytes = static_cast<size_t>(end - begin);
    if ((bytes % 0x24u) != 0 || (bytes / 0x24u) > 256u) return false;
    for (const uint8_t* p = begin; p < end; p += 0x24u) {
        const uint8_t* attrDef = *reinterpret_cast<const uint8_t* const*>(p);
        if (attrDef && *reinterpret_cast<const uint32_t*>(attrDef + 0x4C) == targetId) {
            return true;
        }
    }
    return false;
}

static bool schemaHasChildPropId(const uint8_t* schemaNode, uint32_t targetId) {
    const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x134);
    const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x138);
    if (!begin || end <= begin) return false;
    size_t bytes = static_cast<size_t>(end - begin);
    if ((bytes % 0x2Cu) != 0 || (bytes / 0x2Cu) > 256u) return false;
    for (const uint8_t* p = begin; p < end; p += 0x2Cu) {
        const uint8_t* childDef = *reinterpret_cast<const uint8_t* const*>(p);
        if (childDef && *reinterpret_cast<const uint32_t*>(childDef + 0x4C) == targetId) {
            return true;
        }
    }
    return false;
}

static bool ensureScaleAttrDefs(const uint8_t* geomSchema, void* schemaDb) {
    if (g_scaleAttrDefs[0] && g_scaleAttrDefs[1] && g_scaleAttrDefs[2] && g_scaleAttrDefs[3]) return true;

    uint32_t floatKind = detectFloatValKindFromSchema(geomSchema);
    g_stats.templateValKind = floatKind;

    static const uint32_t kIds[4]    = { kPropIdScale, kPropIdScale0, kPropIdScale1, kPropIdScale2 };
    static const char*    kXml[4]    = { "scale", "scale0", "scale1", "scale2" };
    static const char*    kLabels[4] = { "Scale", "Scale X", "Scale Y", "Scale Z" };
    static const char*    kDescs[4]  = {
        "Uniform scale factor of the 3D model across X, Y, and Z axes.",
        "Scale factor of the 3D model along the X axis.",
        "Scale factor of the 3D model along the Y axis.",
        "Scale factor of the 3D model along the Z axis."
    };

    auto exeNew   = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto attrCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);

    for (int i = 0; i < 4; ++i) {
        if (g_scaleAttrDefs[i]) continue;
        void* mem = exeNew(0x158);
        if (!mem) return false;
        attrCtor(mem, nullptr, 0, 0);
        uint8_t* def = reinterpret_cast<uint8_t*>(mem);
        setMsvc8String(def + 0x10, kXml[i]);     // m_xmlName
        setMsvc8String(def + 0x54, kLabels[i]);  // m_displayName
        setMsvc8String(def + 0x78, kDescs[i]);   // m_description (bottom help box)
        *reinterpret_cast<uint32_t*>(def + 0x48) = floatKind; // float spinbox (12)
        *reinterpret_cast<uint32_t*>(def + 0x4C) = kIds[i];   // 0x317 / 0x318 / 0x319 / 0x31A
        def[0xB1] = 1; // visible in Property Editor
        def[0xBB] = 1; // editable
        applyFineSpinStep(def, geomSchema, schemaDb);
        g_scaleAttrDefs[i] = def;
    }
    return true;
}

static void exposeExistingScaleAttrs(uint8_t* schemaNode, void* schemaDb) {
    if (!schemaNode) return;
    const uint8_t* begin = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x144);
    const uint8_t* end   = *reinterpret_cast<const uint8_t* const*>(schemaNode + 0x148);
    if (!begin || end <= begin) return;
    size_t bytes = static_cast<size_t>(end - begin);
    if ((bytes % 0x24u) != 0 || (bytes / 0x24u) > 256u) return;
    for (const uint8_t* p = begin; p < end; p += 0x24u) {
        uint8_t* attrDef = *reinterpret_cast<uint8_t* const*>(p);
        if (!attrDef) continue;
        uint32_t pid = *reinterpret_cast<const uint32_t*>(attrDef + 0x4C);
        const char* lbl = nullptr;
        if (pid == kPropIdScale)       lbl = "Scale";
        else if (pid == kPropIdScale0) lbl = "Scale X";
        else if (pid == kPropIdScale1) lbl = "Scale Y";
        else if (pid == kPropIdScale2) lbl = "Scale Z";
        if (lbl) {
            attrDef[0xB1] = 1;
            attrDef[0xBB] = 1;
            uint32_t& vk = *reinterpret_cast<uint32_t*>(attrDef + 0x48);
            if (vk != 11 && vk != 12) vk = 12;
            uint32_t curStepMode = *reinterpret_cast<const uint32_t*>(attrDef + 0xFC);
            if (curStepMode == 0) {
                applyFineSpinStep(attrDef, schemaNode, schemaDb);
            }
            if (pid != kPropIdScale) {
                setMsvc8String(attrDef + 0x54, lbl);
            }
        }
    }
}

static bool ensureMaterialAttrDef() {
    if (g_materialAttrDef) return true;
    static constexpr uint32_t kValKindDynamicEnum = 10u; // Verified: 0x0041FC3C[10 - 2] = case 5 -> 0x0041EC37
    g_stats.matValKind = kValKindDynamicEnum;

    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "material");
    setMsvc8String(def + 0x54, "Material");
    setMsvc8String(def + 0x78, "Collision material assigned to this 3D model (controls friction & bounciness).");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindDynamicEnum;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdMaterial;
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_materialAttrDef = def;
    return true;
}

static bool ensureCollisionAttrDef() {
    if (g_collisionAttrDef) return true;
    static constexpr uint32_t kValKindBoolCheckbox = 16u; // Verified: 0x0041FC3C[16 - 2] = case 7 -> 0x0041EACB

    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "collisionEnabled");
    setMsvc8String(def + 0x54, "Collision");
    setMsvc8String(def + 0x78, "Enable or disable physics collision for this 3D model.");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindBoolCheckbox;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdCollisionEnabled;
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_collisionAttrDef = def;
    return true;
}

static void initStaticEnumEntry(StaticEnumOptEntry& e, const char* label) {
    auto fnCtor = *reinterpret_cast<FnMsvc8Ctor const*>(kIatMsvc8StrCtorCStr);
    if (!fnCtor) return;
    memset(&e, 0, sizeof(e));
    fnCtor(e.displayStr, nullptr, label);
    fnCtor(e.valueStr,   nullptr, label);
}

static bool ensureObjColourAttrDef() {
    if (g_objColourAttrDef) return true;
    static constexpr uint32_t kValKindStaticEnum = 9u; // Verified: case 0x9 in 0x0041E5A0

    initStaticEnumEntry(g_colourEnumEntries[0], "Class Default");
    initStaticEnumEntry(g_colourEnumEntries[1], "Custom Colour...");
    for (size_t i = 0; i < EndorphinObjColor::kColorPresetCount; ++i) {
        initStaticEnumEntry(g_colourEnumEntries[2 + i], EndorphinObjColor::kColorPresets[i].name);
    }

    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "objectColour");
    setMsvc8String(def + 0x54, "Colour");
    setMsvc8String(def + 0x78, "Custom viewport colour for this object (saved in scene & character files).");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindStaticEnum;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdObjColour;
    constexpr size_t kCnt = 2 + EndorphinObjColor::kColorPresetCount;
    *reinterpret_cast<void**>(def + 0x118 + 4)  = &g_colourEnumEntries[0];
    *reinterpret_cast<void**>(def + 0x118 + 8)  = &g_colourEnumEntries[kCnt];
    *reinterpret_cast<void**>(def + 0x118 + 12) = &g_colourEnumEntries[kCnt];
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_objColourAttrDef = def;
    return true;
}

static bool ensureObjOpacityAttrDef() {
    if (g_objOpacityAttrDef) return true;
    static constexpr uint32_t kValKindStaticEnum = 9u;

    initStaticEnumEntry(g_opacityEnumEntries[0], "Class Default");
    initStaticEnumEntry(g_opacityEnumEntries[1], "100% (Opaque)");
    initStaticEnumEntry(g_opacityEnumEntries[2], "75%");
    initStaticEnumEntry(g_opacityEnumEntries[3], "50% (Glass)");
    initStaticEnumEntry(g_opacityEnumEntries[4], "25%");
    initStaticEnumEntry(g_opacityEnumEntries[5], "10%");

    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "objectOpacity");
    setMsvc8String(def + 0x54, "Opacity");
    setMsvc8String(def + 0x78, "Custom transparency / opacity for this object.");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindStaticEnum;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdObjOpacity;
    *reinterpret_cast<void**>(def + 0x118 + 4)  = &g_opacityEnumEntries[0];
    *reinterpret_cast<void**>(def + 0x118 + 8)  = &g_opacityEnumEntries[6];
    *reinterpret_cast<void**>(def + 0x118 + 12) = &g_opacityEnumEntries[6];
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_objOpacityAttrDef = def;
    return true;
}

static void addColourAndOpacityRows(void* propMgr, void* geomPropItem, PropIter* geomIter, PropIter* parentIter) {
    if (!propMgr || !geomPropItem || !geomIter || !parentIter) return;
    if (!g_origIterGetAttrVal) return;

    void* geomSrc = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(geomIter, nullptr);
    if (!geomSrc || *reinterpret_cast<const uintptr_t*>(geomSrc) != kVtblGeometry) return;

    auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCtorDef || !fnDtor) return;

    alignas(8) uint8_t emptyStr[64];
    memset(emptyStr, 0, sizeof(emptyStr));
    fnCtorDef(emptyStr, nullptr);

    void* nullValType = *reinterpret_cast<void* const*>(kPtrNullValType);
    auto fnAddRow     = reinterpret_cast<FnAddPropertyRow>(kAddrPropMgrAddPropertyRow);

    auto addOneRow = [&](uint8_t* attrDef) {
        if (!attrDef) return;
        ValPtr vp = { nullptr, nullptr };
        hook_IterGetAttrVal(geomIter, nullptr, &vp, attrDef);
        if (vp.type && vp.type != nullValType) {
            fnAddRow(propMgr, nullptr, attrDef, &vp, geomPropItem, geomIter, parentIter, emptyStr);
        }
    };

    if (ensureObjColourAttrDef())  addOneRow(g_objColourAttrDef);
    if (ensureObjOpacityAttrDef()) addOneRow(g_objOpacityAttrDef);
    fnDtor(emptyStr, nullptr);
}

static bool ensureCharColourAttrDef() {
    if (g_charColourAttrDef) return true;
    if (!ensureObjColourAttrDef()) return false;
    static constexpr uint32_t kValKindStaticEnum = 9u;
    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "characterColour");
    setMsvc8String(def + 0x54, "Colour");
    setMsvc8String(def + 0x78, "Custom viewport colour for the entire character (saved in scene & character files).");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindStaticEnum;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdCharColour;
    constexpr size_t kCnt = 2 + EndorphinObjColor::kColorPresetCount;
    *reinterpret_cast<void**>(def + 0x118 + 4)  = &g_colourEnumEntries[0];
    *reinterpret_cast<void**>(def + 0x118 + 8)  = &g_colourEnumEntries[kCnt];
    *reinterpret_cast<void**>(def + 0x118 + 12) = &g_colourEnumEntries[kCnt];
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_charColourAttrDef = def;
    return true;
}

static bool ensureCharOpacityAttrDef() {
    if (g_charOpacityAttrDef) return true;
    if (!ensureObjOpacityAttrDef()) return false;
    static constexpr uint32_t kValKindStaticEnum = 9u;
    auto fnNew  = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnCtor = reinterpret_cast<FnAttrDefCtor>(kAddrAttrDefCtor);
    uint8_t* def = reinterpret_cast<uint8_t*>(fnNew(0x158));
    if (!def) return false;
    fnCtor(def, nullptr, 0, 0);
    setMsvc8String(def + 0x10, "characterOpacity");
    setMsvc8String(def + 0x54, "Opacity");
    setMsvc8String(def + 0x78, "Custom transparency / opacity for the entire character.");
    *reinterpret_cast<uint32_t*>(def + 0x48) = kValKindStaticEnum;
    *reinterpret_cast<uint32_t*>(def + 0x4C) = kPropIdCharOpacity;
    *reinterpret_cast<void**>(def + 0x118 + 4)  = &g_opacityEnumEntries[0];
    *reinterpret_cast<void**>(def + 0x118 + 8)  = &g_opacityEnumEntries[6];
    *reinterpret_cast<void**>(def + 0x118 + 12) = &g_opacityEnumEntries[6];
    def[0xB1] = 1;
    def[0xBB] = 1;
    g_charOpacityAttrDef = def;
    return true;
}

static void addCharColourAndOpacityRows(void* propMgr, void* charPropItem, PropIter* charIter, PropIter* parentIter) {
    if (!propMgr || !charPropItem || !charIter || !parentIter) return;
    if (!g_origIterGetAttrVal) return;

    void* charSrc = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(charIter, nullptr);
    if (!charSrc || (!isCharacterDataSource(charSrc) && EndorphinObjColor::getCharacterFirstColorableGeom(charSrc) == nullptr)) return;

    auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCtorDef || !fnDtor) return;

    alignas(8) uint8_t emptyStr[64];
    memset(emptyStr, 0, sizeof(emptyStr));
    fnCtorDef(emptyStr, nullptr);

    void* nullValType = *reinterpret_cast<void* const*>(kPtrNullValType);
    auto fnAddRow     = reinterpret_cast<FnAddPropertyRow>(kAddrPropMgrAddPropertyRow);

    auto addOneRow = [&](uint8_t* attrDef) {
        if (!attrDef) return;
        ValPtr vp = { nullptr, nullptr };
        hook_IterGetAttrVal(charIter, nullptr, &vp, attrDef);
        if (vp.type && vp.type != nullValType) {
            fnAddRow(propMgr, nullptr, attrDef, &vp, charPropItem, charIter, parentIter, emptyStr);
        }
    };

    if (ensureCharColourAttrDef())  addOneRow(g_charColourAttrDef);
    if (ensureCharOpacityAttrDef()) addOneRow(g_charOpacityAttrDef);
    fnDtor(emptyStr, nullptr);
}

static void addCollisionAndMaterialRows(void* propMgr, void* parentUiItem, PropIter* geomIter, PropIter* parentIter) {
    if (!propMgr || !parentUiItem || !geomIter || !parentIter) return;

    auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCtorDef || !fnDtor) return;

    alignas(8) uint8_t emptyStr[64];
    memset(emptyStr, 0, sizeof(emptyStr));
    fnCtorDef(emptyStr, nullptr);

    void* nullValType = *reinterpret_cast<void* const*>(kPtrNullValType);
    auto fnGetAttrVal = reinterpret_cast<FnIterGetAttrVal>(kAddrIterGetAttrVal);
    auto fnAddRow     = reinterpret_cast<FnAddPropertyRow>(kAddrPropMgrAddPropertyRow);

    auto addOneRow = [&](uint8_t* attrDef, volatile LONG* counter) {
        if (!attrDef) return;
        ValPtr vp = { nullptr, nullptr };
        fnGetAttrVal(geomIter, nullptr, &vp, attrDef);
        if (vp.type && vp.type != nullValType) {
            fnAddRow(propMgr, nullptr, attrDef, &vp, parentUiItem, geomIter, parentIter, emptyStr);
            if (counter) InterlockedIncrement(counter);
        }
        if (vp.type) {
            void** vtbl = *reinterpret_cast<void***>(vp.type);
            if (vtbl && vtbl[0x78 / 4]) {
                reinterpret_cast<FnValRelease>(vtbl[0x78 / 4])(vp.type, nullptr, &vp);
            }
        }
    };

    if (ensureCollisionAttrDef()) addOneRow(g_collisionAttrDef, &g_stats.colRowsAdded);
    if (ensureMaterialAttrDef())  addOneRow(g_materialAttrDef,  &g_stats.matRowsAdded);
    fnDtor(emptyStr, nullptr);
}

static void addScaleRowsToGeomUi(void* propMgr, const uint8_t* geomSchema, void* schemaDb,
                                 void* geomPropItem, PropIter* geomIter, PropIter* parentIter,
                                 bool includeUniform, bool includeAxes) {
    if (!propMgr || !geomSchema || !geomPropItem || !geomIter || !parentIter) return;
    if (!includeUniform && !includeAxes) return;
    if (!ensureScaleAttrDefs(geomSchema, schemaDb)) return;

    auto fnCtorDef = *reinterpret_cast<FnMsvc8CtorDef const*>(kIatMsvc8StrCtorDef);
    auto fnDtor    = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
    if (!fnCtorDef || !fnDtor) return;

    alignas(8) uint8_t emptyStr[64];
    memset(emptyStr, 0, sizeof(emptyStr));
    fnCtorDef(emptyStr, nullptr);

    void* nullValType = *reinterpret_cast<void* const*>(kPtrNullValType);
    auto fnGetAttrVal = reinterpret_cast<FnIterGetAttrVal>(kAddrIterGetAttrVal);
    auto fnAddRow     = reinterpret_cast<FnAddPropertyRow>(kAddrPropMgrAddPropertyRow);

    int startIdx = includeUniform ? 0 : 1;
    int endIdx   = includeAxes ? 4 : 1;
    for (int i = startIdx; i < endIdx; ++i) {
        uint8_t* def = g_scaleAttrDefs[i];
        if (!def) continue;

        ValPtr vp = { nullptr, nullptr };
        fnGetAttrVal(geomIter, nullptr, &vp, def);
        if (vp.type && vp.type != nullValType) {
            fnAddRow(propMgr, nullptr, def, &vp, geomPropItem, geomIter, parentIter, emptyStr);
            InterlockedIncrement(&g_stats.scaleRowsAdded);
        }
        if (vp.type) {
            void** vtbl = *reinterpret_cast<void***>(vp.type);
            if (vtbl && vtbl[0x78 / 4]) {
                reinterpret_cast<FnValRelease>(vtbl[0x78 / 4])(vp.type, nullptr, &vp);
            }
        }
    }

    fnDtor(emptyStr, nullptr);
}

static bool isMultiSelectionActive() {
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(EndorphinObjColor::kPtrVmcsSingleton);
        if (!vmcs) return false;
        const uint8_t* vec = reinterpret_cast<EndorphinObjColor::FnThisRetConstU8Ptr>(EndorphinObjColor::kAddrGetSelList)(vmcs, nullptr);
        if (!vec) return false;
        void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
        return (sBegin && sEnd > sBegin && (sEnd - sBegin) >= 2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- Hook 1: PropertyManager::populateChildren (0x00676EC0) ----
static void __fastcall hook_PopulateChildren(void* propMgr, void* /*edx*/,
                                             void* schemaNode,
                                             void* iterType, void* objPtr,
                                             void* parentUiItem, void* parentIterPtr) {
    InterlockedIncrement(&g_stats.totalCalls);
    uint8_t* sNode = reinterpret_cast<uint8_t*>(schemaNode);
    uint32_t nodePropId = sNode ? *reinterpret_cast<const uint32_t*>(sNode + 0x4C) : 0;
    void* schemaDb = propMgr ? *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(propMgr) + 0x08) : nullptr;
    if (sNode && nodePropId == kPropIdGeometry) {
        InterlockedIncrement(&g_stats.geometryVisits);
        exposeExistingScaleAttrs(sNode, schemaDb);
    }

    uint8_t* listHead = nullptr;
    uint8_t* prevTail = nullptr;
    const bool isGraphic  = (sNode && nodePropId == kPropIdGraphic);
    const bool isGeometry = (sNode && nodePropId == kPropIdGeometry);
    bool isCharacter = false;
    bool isMultiTransform = false;
    if (sNode && !isGraphic && !isGeometry && iterType && objPtr) {
        PropIter probeIter = { iterType, objPtr };
        void* probeSrc = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(&probeIter, nullptr);
        if (probeSrc) {
            auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
            const char* sn = fnCStr ? fnCStr(sNode + 0x10, nullptr) : nullptr;
            if (sn && _stricmp(sn, "Character") == 0 && isCharacterDataSource(probeSrc)) {
                isCharacter = true;
            } else if (sn && isMultiSelectionActive() &&
                       (_stricmp(sn, "Position And Orientation") == 0 ||
                        _stricmp(sn, "Transform") == 0 ||
                        _stricmp(sn, "TransformMatrix") == 0 ||
                        _stricmp(sn, "Object") == 0) &&
                       EndorphinObjColor::getCharacterFirstColorableGeom(probeSrc) != nullptr) {
                isMultiTransform = true;
            }
        }
    }
    if ((isGraphic || isGeometry || isCharacter || isMultiTransform) && propMgr) {
        if (isGraphic) InterlockedIncrement(&g_stats.graphicVisits);
        listHead = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(propMgr) + 0x18);
        if (listHead) {
            prevTail = *reinterpret_cast<uint8_t* const*>(listHead + 4); // head->_Prev
        }
    }

    g_origPopulateChildren(propMgr, nullptr, schemaNode, iterType, objPtr, parentUiItem, parentIterPtr);

    if ((isCharacter || isMultiTransform) && propMgr && listHead && prevTail) {
        uint8_t* firstNewNode = *reinterpret_cast<uint8_t* const*>(prevTail);
        void* targetUiItem = isMultiTransform
            ? (parentUiItem ? parentUiItem : ((firstNewNode && firstNewNode != listHead) ? (firstNewNode + 8) : nullptr))
            : ((firstNewNode && firstNewNode != listHead) ? (firstNewNode + 8) : parentUiItem);
        PropIter charIter = { iterType, objPtr };
        PropIter fallbackPar = { iterType, objPtr };
        PropIter* parIt = parentIterPtr ? reinterpret_cast<PropIter*>(parentIterPtr) : &fallbackPar;
        addCharColourAndOpacityRows(propMgr, targetUiItem, &charIter, parIt);
    }

    if (isGeometry && propMgr && listHead && prevTail) {
        uint8_t* firstNewNode = *reinterpret_cast<uint8_t* const*>(prevTail);
        void* geomPropItem = (firstNewNode && firstNewNode != listHead) ? (firstNewNode + 8) : parentUiItem;
        PropIter geomIter = { iterType, objPtr };
        PropIter fallbackPar = { iterType, objPtr };
        PropIter* parIt = parentIterPtr ? reinterpret_cast<PropIter*>(parentIterPtr) : &fallbackPar;
        addColourAndOpacityRows(propMgr, geomPropItem, &geomIter, parIt);
    }

    if (isGraphic && propMgr && listHead && prevTail && !schemaHasChildPropId(sNode, kPropIdGeometry)) {
        uint8_t* firstNewNode = *reinterpret_cast<uint8_t* const*>(prevTail); // prevTail->_Next
        void* graphicPropItem = (firstNewNode && firstNewNode != listHead) ? (firstNewNode + 8) : nullptr;
        if (!graphicPropItem) return;

        PropIter srcIter = { iterType, objPtr };
        PropIter geomIter = { nullptr, nullptr };
        reinterpret_cast<FnIterGetSubSource>(kAddrIterGetSubSource)(&srcIter, nullptr, &geomIter, kPropIdGeometry);
        if (!geomIter.iterType || reinterpret_cast<FnIterIsNull>(kAddrIterIsNull)(&geomIter, nullptr) != 0) {
            return;
        }

        void* geomSrc = reinterpret_cast<FnIterGetSource>(kAddrIterGetSource)(&geomIter, nullptr);
        if (geomSrc && *reinterpret_cast<const uintptr_t*>(geomSrc) == kVtblGeometry) {
            int geomTypeId = *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(geomSrc) + 0x08);
            if (geomTypeId != 15) {
                return;
            }
        }

        uint8_t* geomSchema = findSchemaNodeByName(schemaDb, "Geometry");
        if (!geomSchema) return;

        exposeExistingScaleAttrs(geomSchema, schemaDb);

        uint8_t* prevGeomTail = *reinterpret_cast<uint8_t* const*>(listHead + 4);
        InterlockedIncrement(&g_stats.geomInjected);
        g_origPopulateChildren(propMgr, nullptr, geomSchema,
                               geomIter.iterType, geomIter.objPtr,
                               graphicPropItem, &srcIter);

        uint8_t* geomListNode = *reinterpret_cast<uint8_t* const*>(prevGeomTail);
        void* geomPropItem = (geomListNode && geomListNode != listHead) ? (geomListNode + 8) : graphicPropItem;
        bool needUniform = !schemaHasAttrPropId(geomSchema, kPropIdScale);
        bool needAxes    = !schemaHasAttrPropId(geomSchema, kPropIdScale0);
        addScaleRowsToGeomUi(propMgr, geomSchema, schemaDb, geomPropItem, &geomIter, &srcIter,
                             needUniform, needAxes);
        addColourAndOpacityRows(propMgr, geomPropItem, &geomIter, &srcIter);
        addCollisionAndMaterialRows(propMgr, graphicPropItem, &geomIter, &srcIter);
    }
}

// ---- Hooks 2-4: Geometry::setParam0/1/2 -> ensure live viewport Primitives::Mesh rebuild ----
static void notifyGraphicViewportPrimIfMesh(void* geom) {
    if (!geom) return;
    uint8_t* g = reinterpret_cast<uint8_t*>(geom);
    if (*reinterpret_cast<const uintptr_t*>(g) != kVtblGeometry) return;
    int geomTypeId = *reinterpret_cast<const int*>(g + 0x08);
    if (geomTypeId != 15) return; // MeshType only

    uint8_t* gd = g - 0x154;
    if (*reinterpret_cast<const uintptr_t*>(gd) != kVtblGraphicData) return;
    void* vpPrim = *reinterpret_cast<void* const*>(gd + 0x10);
    if (!vpPrim) return;

    void** vtbl = *reinterpret_cast<void***>(vpPrim);
    if (vtbl && vtbl[0x34 / 4]) {
        float scale4[4] = {
            *reinterpret_cast<const float*>(g + 0x10),
            *reinterpret_cast<const float*>(g + 0x14),
            *reinterpret_cast<const float*>(g + 0x18),
            0.0f
        };
        reinterpret_cast<FnPrimSetSize>(vtbl[0x34 / 4])(vpPrim, nullptr, scale4);
        InterlockedIncrement(&g_stats.scaleEditsApplied);
    }
}

static inline float sanitizeScaleForMesh(void* geom, float val) {
    if (geom && *reinterpret_cast<const uintptr_t*>(geom) == kVtblGeometry &&
        *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(geom) + 0x08) == 15) {
        if (fabsf(val) < 1e-4f) return (val < 0.0f) ? -0.001f : 0.001f;
    }
    return val;
}

static void __fastcall hook_GeomSetParam0(void* geom, void* /*edx*/, float val) {
    g_origSetParam0(geom, nullptr, sanitizeScaleForMesh(geom, val));
    notifyGraphicViewportPrimIfMesh(geom);
}

static void __fastcall hook_GeomSetParam1(void* geom, void* /*edx*/, float val) {
    g_origSetParam1(geom, nullptr, sanitizeScaleForMesh(geom, val));
    notifyGraphicViewportPrimIfMesh(geom);
}

static bool sehIsDescendantOf(void* ancestor, void* candidate, int depth) {
    if (!ancestor || !candidate || depth > 16) return false;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(ancestor);
        void* const* cBeg = *reinterpret_cast<void* const* const*>(p + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(p + 0x84);
        if (!cBeg || !cEnd || cEnd <= cBeg) return false;
        size_t n = static_cast<size_t>(cEnd - cBeg);
        if (n > 4096) n = 4096;
        for (size_t i = 0; i < n; ++i) {
            if (!cBeg[i]) continue;
            if (cBeg[i] == candidate) return true;
            if (sehIsDescendantOf(cBeg[i], candidate, depth + 1)) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

static bool sehFilterRedundantChildSelection(void* itemsVec, void** outItems, size_t maxOut, size_t& outCount) {
    outCount = 0;
    if (!itemsVec || !outItems || maxOut == 0) return false;
    __try {
        const uint8_t* v = reinterpret_cast<const uint8_t*>(itemsVec);
        void* const* beg = *reinterpret_cast<void* const* const*>(v + 4);
        void* const* end = *reinterpret_cast<void* const* const*>(v + 8);
        if (!beg || !end || end <= beg) return false;
        size_t cnt = static_cast<size_t>(end - beg);
        if (cnt < 2 || cnt > maxOut) return false;

        auto dynCast = reinterpret_cast<EndorphinObjColor::FnRtDynCast>(EndorphinObjColor::kAddrRtDynamicCast);
        void* objs[1024];
        size_t n = (cnt > 1024) ? 1024 : cnt;
        for (size_t i = 0; i < n; ++i) {
            objs[i] = beg[i] ? dynCast(beg[i], 0,
                                       reinterpret_cast<void*>(EndorphinObjColor::kRttiPropertySource),
                                       reinterpret_cast<void*>(EndorphinObjColor::kRttiObjectNode), 0)
                             : nullptr;
        }

        bool droppedAny = false;
        for (size_t i = 0; i < n; ++i) {
            bool dropRedundantCollision = false;
            // ONLY strip a CollisionModelData child when its parent MetaBodyData (MassObject) is also selected.
            // Never strip MetaBodyData/MassObjects when a CharacterData or parent group is in the selection
            // (otherwise marquee-selecting character parts in Force Event / Constraint "Selecting..." mode drops all parts!).
            if (objs[i] && *reinterpret_cast<const uintptr_t*>(objs[i]) == EndorphinObjColor::kVtblCollisionModel) {
                for (size_t j = 0; j < n; ++j) {
                    if (i != j && objs[j] &&
                        *reinterpret_cast<const uintptr_t*>(objs[j]) == EndorphinObjColor::kVtblMetaBody &&
                        sehIsDescendantOf(objs[j], objs[i], 0)) {
                        dropRedundantCollision = true;
                        break;
                    }
                }
            }
            if (dropRedundantCollision) {
                droppedAny = true;
            } else {
                outItems[outCount++] = beg[i];
            }
        }
        return droppedAny && outCount > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Fix vanilla Endorphin bug: box-dragging over MassObjects selects both each MassObject AND its child
// CollisionObject, causing MultiSelectProxy to drop Mass Object properties and causing the Move Gizmo
// to double-apply translation (launching objects into the sky). Strip redundant children when their
// parent is already in the same selection!
static void __fastcall hook_SelMgrSetSelection(void* selMgr, void* /*edx*/,
                                               void* itemsVec, void* a2, void* a3, void* a4, void* a5) {
    if (itemsVec) {
        void* filtered[1024];
        size_t filteredCnt = 0;
        if (sehFilterRedundantChildSelection(itemsVec, filtered, 1024, filteredCnt)) {
            struct RawVec { uint32_t proxy; void** first; void** last; void** end; };
            RawVec tmpVec = { 0, filtered, filtered + filteredCnt, filtered + filteredCnt };
            g_origSelMgrSetSel(selMgr, nullptr, &tmpVec, a2, a3, a4, a5);
            return;
        }
    }
    g_origSelMgrSetSel(selMgr, nullptr, itemsVec, a2, a3, a4, a5);
}

static void __fastcall hook_GeomSetParam2(void* geom, void* /*edx*/, float val) {
    g_origSetParam2(geom, nullptr, sanitizeScaleForMesh(geom, val));
    notifyGraphicViewportPrimIfMesh(geom);
}

template <typename MatchFn, typename DetourFn>
static void install(MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_MESH_SCALE_PROP", nullptr, 0) > 0) {
        return;
    }

    static const uint8_t kSigPopulate[7] = { 0x6A, 0xFF, 0x68, 0xBD, 0x46, 0x8B, 0x00 };
    if (matchBytes(kAddrPropMgrPopulateChildren, kSigPopulate, sizeof(kSigPopulate))) {
        void* tr = nullptr;
        bool ok = writeJumpDetour(kAddrPropMgrPopulateChildren,
                                  reinterpret_cast<void*>(&hook_PopulateChildren),
                                  7, &tr);
        g_origPopulateChildren = reinterpret_cast<FnPopulateChildren>(tr);
        g_stats.active = ok;
    }

    static const uint8_t kSigGetAttrVal[7] = { 0x6A, 0xFF, 0x68, 0xA9, 0x28, 0x8B, 0x00 };
    if (g_stats.active && matchBytes(kAddrIterGetAttrVal, kSigGetAttrVal, sizeof(kSigGetAttrVal))) {
        void* tr = nullptr;
        if (writeJumpDetour(kAddrIterGetAttrVal, reinterpret_cast<void*>(&hook_IterGetAttrVal), 7, &tr)) {
            g_origIterGetAttrVal = reinterpret_cast<FnIterGetAttrVal>(tr);
        }
    }

    static const uint8_t kSigSetParam[7] = { 0x6A, 0xFF, 0x68, 0xC8, 0x33, 0x8A, 0x00 };
    if (g_stats.active &&
        matchBytes(kAddrGeomSetParam0, kSigSetParam, sizeof(kSigSetParam)) &&
        matchBytes(kAddrGeomSetParam1, kSigSetParam, sizeof(kSigSetParam)) &&
        matchBytes(kAddrGeomSetParam2, kSigSetParam, sizeof(kSigSetParam))) {
        void *tr0 = nullptr, *tr1 = nullptr, *tr2 = nullptr;
        bool ok0 = writeJumpDetour(kAddrGeomSetParam0, reinterpret_cast<void*>(&hook_GeomSetParam0), 7, &tr0);
        bool ok1 = writeJumpDetour(kAddrGeomSetParam1, reinterpret_cast<void*>(&hook_GeomSetParam1), 7, &tr1);
        bool ok2 = writeJumpDetour(kAddrGeomSetParam2, reinterpret_cast<void*>(&hook_GeomSetParam2), 7, &tr2);
        g_origSetParam0 = reinterpret_cast<FnGeomSetParam>(tr0);
        g_origSetParam1 = reinterpret_cast<FnGeomSetParam>(tr1);
        g_origSetParam2 = reinterpret_cast<FnGeomSetParam>(tr2);
        g_stats.setParamHooksActive = (ok0 && ok1 && ok2);
    }

    // 0x004B07E0: MOV EAX, [ESP+8] (8B 44 24 08); TEST EAX, EAX (85 C0)
    static const uint8_t kSigSetSel[6] = { 0x8B, 0x44, 0x24, 0x08, 0x85, 0xC0 };
    if (matchBytes(kAddrSelMgrSetSelection, kSigSetSel, sizeof(kSigSetSel))) {
        void* trSel = nullptr;
        if (writeJumpDetour(kAddrSelMgrSetSelection, reinterpret_cast<void*>(&hook_SelMgrSetSelection), 6, &trSel)) {
            g_origSelMgrSetSel = reinterpret_cast<FnSelMgrSetSel>(trSel);
        }
    }

    // Vtable hook on MeshType::vftable[0x48] (0x009608A4) to serve uniform Scale (0x317)
    if (g_stats.active && g_stats.setParamHooksActive) {
        auto* slot = reinterpret_cast<uintptr_t*>(kVtblSlotMeshTypeGetProp);
        if (*slot == kAddrOrigMeshTypeGetProp) {
            DWORD oldProt = 0, dummy = 0;
            if (VirtualProtect(slot, sizeof(uintptr_t), PAGE_READWRITE, &oldProt)) {
                g_origMeshTypeGetProp = reinterpret_cast<FnMeshTypeGetProp>(*slot);
                *slot = reinterpret_cast<uintptr_t>(&hook_MeshTypeGetProp);
                VirtualProtect(slot, sizeof(uintptr_t), oldProt, &dummy);
                g_stats.uniformScaleHookActive = true;
            }
        }
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "meshScalePropActive=%d setHooks=%d uniformHook=%d calls=%ld graphic=%ld geom=%ld "
             "injected=%ld rowsAdded=%ld edits=%ld uniEdits=%ld matRows=%ld matEdits=%ld colRows=%ld colEdits=%ld matVk=%u valKind=%u stepMode=%u stepVal=%.4f",
             g_stats.active ? 1 : 0,
             g_stats.setParamHooksActive ? 1 : 0,
             g_stats.uniformScaleHookActive ? 1 : 0,
             g_stats.totalCalls,
             g_stats.graphicVisits,
             g_stats.geometryVisits,
             g_stats.geomInjected,
             g_stats.scaleRowsAdded,
             g_stats.scaleEditsApplied,
             g_stats.uniformEditsApplied,
             g_stats.matRowsAdded,
             g_stats.matEditsApplied,
             g_stats.colRowsAdded,
             g_stats.colEditsApplied,
             g_stats.matValKind,
             g_stats.templateValKind,
             g_stats.appliedStepMode,
             g_stats.appliedStepVal);
}

} // namespace EndorphinMeshScaleProp
