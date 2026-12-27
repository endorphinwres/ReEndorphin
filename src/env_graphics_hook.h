#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace EndorphinEnvGraphics {

struct EnvGraphicsStats {
    bool active = false;
    bool saveHookActive = false;
    bool meshCopyHookActive = false;
    volatile LONG envSavesHooked   = 0;
    volatile LONG worldGfxSaved    = 0;
    volatile LONG envLoadsHooked   = 0;
    volatile LONG childGfxMerged   = 0;
    volatile LONG graphicsMerged   = 0;
    volatile LONG fluidsMerged     = 0;
    volatile LONG meshesCopied     = 0;
    volatile LONG relNullGuardHits = 0;
};

static EnvGraphicsStats g_stats;
static volatile LONG g_inSaveEnvironment = 0;

// Verified Endorphin 2.7.1.7332 addresses (Ghidra)
// - Save Scene (0x00478D50) serializes <World><ChildNodes> from World+0x6C (World->m_ownedChildren),
//   where scene-level 3D .obj models & GraphicData objects live.
// - Save Environment (0x004FC160) ONLY calls EnvironmentCharacter->vtable[0x10] (saveToString ->
//   vtable[0x0C] = 0x005A2FB0), completely ignoring World+0x6C!
// - Load Environment (0x004F9970) calls EnvironmentCharacter->vtable[0x20] (loadFromFile ->
//   0x005A7FA0 -> 0x0058F630 -> 0x00589E30 -> 0x00589D40), which natively deserializes all
//   <Graphic> nodes in <ChildNodes> onto EnvironmentCharacter+0x04 and onto every MetaBody/CollisionModel!
// - Geometry::operator= (0x005B5990, called by GraphicData/MetaBody/CollisionModel copy ctors
//   during Add To Environment, Copy/Paste, and Duplicate):
//   For Mesh geometry (type == 0x0F, MeshType vtable 0x0096085C), creates a brand new EMPTY
//   MeshType (0x44 bytes) and calls vtable[0x1C](vtable[0x20]()), which are both NO-OP STUBS
//   (0x00402040 / 0x005B1110)! So every cloned 3D mesh had 0 vertices & 0 faces (invisible)!
// - EnvironmentCharacter::mergeFrom (0x005A68B0, called by Add To Environment 0x004FAC40):
//   Also drops GraphicData in EnvironmentCharacter+0x04's m_ownedChildren (+0x6C) and background's
//   m_ownedChildren (+0x6C), m_graphics (+0x174), and m_fluidObjects (+0x168).
static constexpr uintptr_t kVtblSlotEnvMergeFrom   = 0x0095ED48; // EnvironmentCharacter::vftable[0x4C] -> 0x005A68B0
static constexpr uintptr_t kAddrOrigEnvMergeFrom   = 0x005A68B0; // __thiscall void(EnvironmentCharacter*, CharacterData*) [RET 4]
static constexpr uintptr_t kVtblSlotEnvLoadFile    = 0x0095ED1C; // EnvironmentCharacter::vftable[0x20] -> 0x0065C830
static constexpr uintptr_t kAddrOrigEnvLoadFile    = 0x0065C830; // __thiscall int(EnvironmentCharacter*, const void* pathStr, int flag) [RET 8]
static constexpr uintptr_t kPtrFrameTimeGlobal     = 0x00B40640; // DAT_00b40640 passed to TransformNode::getLocalTMForEdit (+0x0C)
static constexpr uintptr_t kVtblSlotEnvSaveToXml   = 0x0095ED08; // EnvironmentCharacter::vftable[0x0C] -> 0x005A2FB0
static constexpr uintptr_t kAddrOrigEnvSaveToXml   = 0x005A2FB0; // __thiscall void*(EnvironmentCharacter*, void* xmlNode) [RET 4]
static constexpr uintptr_t kVtblSlotsSaveEnv[3]    = { 0x0094C6B8, 0x0094C9B8, 0x0094DE08 }; // PersistMgr::vftable[0x1C] -> 0x004FC160
static constexpr uintptr_t kAddrOrigSaveEnv        = 0x004FC160; // __thiscall void(PersistMgr*, void* pathStr) [RET 4]
static constexpr uintptr_t kAddrGeometryAssign     = 0x005B5990; // __thiscall void*(Geometry*, const Geometry*) [RET 4]
static constexpr uintptr_t kVtblMeshType           = 0x0096085C; // Geometry::MeshType::vftable
static constexpr uint32_t  kGeomTypeMesh           = 0x0F;       // MeshType enum value in Geometry+0x08
static constexpr uintptr_t kAddrOrigRelSetPhysLvl  = 0x005E4710; // __thiscall void(RelationshipData*, int level, void* ctx) [RET 8]
static constexpr uintptr_t kAddrRelNotifyState     = 0x00662400; // __thiscall void(void* ctx, void* statePtr) [RET 4]
static constexpr uintptr_t kVtblSlotsRelSetPhysLvl[9] = {
    0x00958788, 0x0095A430, 0x0095A640,
    0x0096B2E0, 0x0096B4F0, 0x0096B718,
    0x0096B928, 0x0096BB50, 0x0096BD60
};
static constexpr uintptr_t kAddrGetWorld           = 0x00594000; // __cdecl void*() -> World*
static constexpr uintptr_t kAddrXmlGetOrCreate     = 0x00640390; // __thiscall void*(XmlNode*, const char* tag, uint32_t idx) [RET 8]
static constexpr uintptr_t kAddrExeNew             = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kAddrGraphicCopyCtor    = 0x00587C80; // __thiscall void*(void* dst, const void* src) [RET 4], sizeof=0x1A0
static constexpr uintptr_t kAddrTransformAddChild  = 0x00587920; // __thiscall void(void* parentNode, void* childNode, uint8_t addToVec) [RET 8]
static constexpr uintptr_t kAddrMetaBodyAddGraphic = 0x005C0200; // __thiscall void(void* metaBody, void* graphic) [RET 4]
static constexpr uintptr_t kAddrFluidCopyCtor      = 0x005CC5C0; // __thiscall void*(void* dst, const void* src) [RET 4], sizeof=0x19C
static constexpr uintptr_t kAddrMetaBodyAddFluid   = 0x005BF510; // __thiscall void(void* metaBody, void* fluid) [RET 4]
static constexpr uintptr_t kVtblGraphicData        = 0x0095AC64; // NMData::GraphicData::vftable
static constexpr uintptr_t kVtblSlotGfxAttach      = 0x0095ABC0; // GraphicData+0x0C vftable[+0x34] -> 0x004701E0 (base stub!)
static constexpr uintptr_t kAddrOrigGfxAttach      = 0x004701E0; // __thiscall uint8_t(void*, void*) [RET 4] -> XOR AL,AL; RET 4
static constexpr uintptr_t kIatMsvc8StrCtorCStr    = 0x00924FE4; // msvcp80!std::string::string(const char*)
static constexpr uintptr_t kIatMsvc8StrAssign      = 0x00924FDC; // msvcp80!std::string::operator=(const std::string&)
static constexpr uintptr_t kIatMsvc8StrCStr        = 0x00924FF0; // msvcp80!std::string::c_str()
static constexpr uintptr_t kIatMsvc8StrDtor        = 0x00924FF4; // msvcp80!std::string::~string()

typedef void        (__fastcall *FnEnvMergeFrom)(void* envChar, void* edx, void* loadedEnv);
typedef int         (__fastcall *FnEnvLoadFile)(void* envChar, void* edx, const void* pathStr, int flag);
typedef float*      (__fastcall *FnSpatialGetTM)(void* spatial, void* edx, uint32_t frameArg);
typedef void*       (__fastcall *FnEnvSaveToXml)(void* envChar, void* edx, void* xmlNode);
typedef void        (__fastcall *FnSaveEnvironment)(void* persistMgr, void* edx, void* pathStr);
typedef void*       (__cdecl    *FnGetWorld)();
typedef void*       (__fastcall *FnXmlGetOrCreate)(void* xmlNode, void* edx, const char* tagName, uint32_t idx);
typedef void*       (__fastcall *FnNodeSaveToXml)(void* node, void* edx, void* xmlParent);
typedef void*       (__cdecl    *FnExeNew)(size_t sz);
typedef void*       (__fastcall *FnCopyCtor)(void* dst, void* edx, const void* src);
typedef void        (__fastcall *FnTransformAddChild)(void* parentNode, void* edx, void* childNode, uint8_t addToVec);
typedef void        (__fastcall *FnMetaBodyAdd)(void* metaBody, void* edx, void* child);
typedef const void* (__fastcall *FnGetNameStr)(void* obj, void* edx);
typedef void*       (__fastcall *FnMsvc8CtorCStr)(void* str, void* edx, const char* s);
typedef void*       (__fastcall *FnMsvc8Assign)(void* str, void* edx, const void* other);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void        (__fastcall *FnMsvc8Dtor)(void* str, void* edx);
typedef void        (__fastcall *FnRelSetPhysLevel)(void* relData, void* edx, int targetLevel, void* ctx);
typedef void        (__fastcall *FnRelNotifyState)(void* ctx, void* edx, void* statePtr);

static FnEnvMergeFrom    g_origEnvMergeFrom    = nullptr;
static FnEnvLoadFile     g_origEnvLoadFile     = nullptr;
static FnEnvSaveToXml    g_origEnvSaveToXml    = nullptr;
static FnSaveEnvironment g_origSaveEnv         = nullptr;
static FnCopyCtor        g_origGeometryAssign  = nullptr;
static FnRelSetPhysLevel g_origRelSetPhysLevel = nullptr;

// MSVC8 std::map / PointainerMap RB-tree node helpers
static inline bool isTreeNil(const uint8_t* node, const uint8_t* head) {
    return !node || node == head || node[0x2D] != 0;
}

static inline const uint8_t* treeNext(const uint8_t* node, const uint8_t* head) {
    const uint8_t* right = *reinterpret_cast<const uint8_t* const*>(node + 0x08);
    if (!isTreeNil(right, head)) {
        const uint8_t* cur = right;
        for (int guard = 0; guard < 65536; ++guard) {
            const uint8_t* left = *reinterpret_cast<const uint8_t* const*>(cur + 0x00);
            if (isTreeNil(left, head)) break;
            cur = left;
        }
        return cur;
    }
    const uint8_t* cur = node;
    const uint8_t* par = *reinterpret_cast<const uint8_t* const*>(cur + 0x04);
    for (int guard = 0; guard < 65536 && !isTreeNil(par, head); ++guard) {
        const uint8_t* parRight = *reinterpret_cast<const uint8_t* const*>(par + 0x08);
        if (cur != parRight) break;
        cur = par;
        par = *reinterpret_cast<const uint8_t* const*>(cur + 0x04);
    }
    return par;
}

static void* findBackgroundMetaBody(void* charData) {
    if (!charData) return nullptr;
    const uint8_t* head = *reinterpret_cast<const uint8_t* const*>(
        reinterpret_cast<const uint8_t*>(charData) + 0x59C);
    if (!head) return nullptr;

    auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    if (!fnCStr) return nullptr;

    // head->left (+0x00) is leftmost node (begin()) in MSVC8 std::_Tree
    const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(head + 0x00);
    for (int guard = 0; guard < 65536 && !isTreeNil(cur, head); ++guard) {
        void* mb = *reinterpret_cast<void* const*>(cur + 0x28);
        if (mb) {
            void** vtbl = *reinterpret_cast<void***>(mb);
            if (vtbl && vtbl[0x24 / 4]) {
                const void* nameStr = reinterpret_cast<FnGetNameStr>(vtbl[0x24 / 4])(mb, nullptr);
                const char* cstr = nameStr ? fnCStr(nameStr, nullptr) : nullptr;
                if (cstr && strcmp(cstr, "background") == 0) {
                    return mb;
                }
            }
        }
        cur = treeNext(cur, head);
    }
    return nullptr;
}

static bool subtreeContainsGraphic(void* node, int depth) {
    if (!node || depth > 16) return false;
    if (*reinterpret_cast<const uintptr_t*>(node) == kVtblGraphicData) {
        return true;
    }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(node);
    void* const* cFirst = *reinterpret_cast<void* const* const*>(p + 0x70);
    void* const* cLast  = *reinterpret_cast<void* const* const*>(p + 0x74);
    if (!cFirst || !cLast || cLast <= cFirst) return false;
    size_t count = static_cast<size_t>(cLast - cFirst);
    if (count > 65536) count = 65536;
    for (size_t i = 0; i < count; ++i) {
        if (subtreeContainsGraphic(cFirst[i], depth + 1)) {
            return true;
        }
    }
    return false;
}

static void appendWorldGraphicsToEnvXml(void* envChar, void* xmlNode) {
    __try {
        if (!envChar || !xmlNode) return;
        auto fnGetWorld = reinterpret_cast<FnGetWorld>(kAddrGetWorld);
        void* world = fnGetWorld ? fnGetWorld() : nullptr;
        if (!world) return;

        const uint8_t* w = reinterpret_cast<const uint8_t*>(world);
        void* const* cFirst = *reinterpret_cast<void* const* const*>(w + 0x70);
        void* const* cLast  = *reinterpret_cast<void* const* const*>(w + 0x74);
        if (!cFirst || !cLast || cLast <= cFirst) return;

        auto fnGetOrCreate = reinterpret_cast<FnXmlGetOrCreate>(kAddrXmlGetOrCreate);
        void* envTransform = reinterpret_cast<uint8_t*>(envChar) + 0x04;
        void* childNodesXml = nullptr;

        size_t count = static_cast<size_t>(cLast - cFirst);
        if (count > 65536) count = 65536;
        for (size_t i = 0; i < count; ++i) {
            void* node = cFirst[i];
            if (!node || node == envTransform) continue;
            if (!subtreeContainsGraphic(node, 0)) continue;

            if (!childNodesXml) {
                childNodesXml = fnGetOrCreate(xmlNode, nullptr, "ChildNodes", 0);
                if (!childNodesXml) break;
            }
            void** vtbl = *reinterpret_cast<void***>(node);
            if (vtbl && vtbl[0x58 / 4]) {
                reinterpret_cast<FnNodeSaveToXml>(vtbl[0x58 / 4])(node, nullptr, childNodesXml);
                InterlockedIncrement(&g_stats.worldGfxSaved);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void mergeTransformNodeGraphicChildren(void* destTransformNode, const void* srcTransformNode,
                                              volatile LONG* counter = &g_stats.childGfxMerged, int depth = 0) {
    if (!destTransformNode || !srcTransformNode || destTransformNode == srcTransformNode || depth > 16) return;
    auto fnNew       = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto fnGraphCopy = reinterpret_cast<FnCopyCtor>(kAddrGraphicCopyCtor);
    auto fnAddChild  = reinterpret_cast<FnTransformAddChild>(kAddrTransformAddChild);

    const uint8_t* src = reinterpret_cast<const uint8_t*>(srcTransformNode);
    void* const* cFirst = *reinterpret_cast<void* const* const*>(src + 0x70);
    void* const* cLast  = *reinterpret_cast<void* const* const*>(src + 0x74);
    if (!cFirst || !cLast || cLast <= cFirst) return;

    size_t count = static_cast<size_t>(cLast - cFirst);
    if (count > 65536) count = 65536;
    for (size_t i = 0; i < count; ++i) {
        void* child = cFirst[i];
        if (!child) continue;
        if (*reinterpret_cast<const uintptr_t*>(child) == kVtblGraphicData) {
            void* mem = fnNew(0x1A0);
            if (!mem) continue;
            void* cloned = fnGraphCopy(mem, nullptr, child);
            if (cloned) {
                fnAddChild(destTransformNode, nullptr, cloned, 1);
                if (counter) InterlockedIncrement(counter);
                // Recursively clone any child GraphicData attached to this GraphicData
                mergeTransformNodeGraphicChildren(cloned, child, counter, depth + 1);
            }
        } else if (subtreeContainsGraphic(child, 0)) {
            // Non-GraphicData container node (e.g. TransformNode group) holding GraphicData children
            mergeTransformNodeGraphicChildren(destTransformNode, child, counter, depth + 1);
        }
    }
}

static void mergeBackgroundGraphicsAndFluids(void* envChar, void* loadedEnv) {
    __try {
        if (!envChar || !loadedEnv || envChar == loadedEnv) return;

        // 0. Copy top-level GraphicData children (imported .obj 3D models & saved World graphics)
        //    attached to EnvironmentCharacter's TransformNode subobject (envChar + 0x04)
        //    and Skeleton root (envChar + 0x160)!
        mergeTransformNodeGraphicChildren(
            reinterpret_cast<uint8_t*>(envChar) + 0x04,
            reinterpret_cast<uint8_t*>(loadedEnv) + 0x04,
            &g_stats.childGfxMerged);
        mergeTransformNodeGraphicChildren(
            reinterpret_cast<uint8_t*>(envChar) + 0x160,
            reinterpret_cast<uint8_t*>(loadedEnv) + 0x160,
            &g_stats.childGfxMerged);

        void* loadedBg = findBackgroundMetaBody(loadedEnv);
        void* destBg   = findBackgroundMetaBody(envChar);
        if (!loadedBg || !destBg || loadedBg == destBg) return;

        // 0b. Also copy any GraphicData children attached to background MetaBody's TransformNode (+0x00)
        mergeTransformNodeGraphicChildren(destBg, loadedBg, &g_stats.childGfxMerged);

        auto fnNew        = reinterpret_cast<FnExeNew>(kAddrExeNew);
        auto fnGraphCopy  = reinterpret_cast<FnCopyCtor>(kAddrGraphicCopyCtor);
        auto fnAddGraphic = reinterpret_cast<FnMetaBodyAdd>(kAddrMetaBodyAddGraphic);
        auto fnFluidCopy  = reinterpret_cast<FnCopyCtor>(kAddrFluidCopyCtor);
        auto fnAddFluid   = reinterpret_cast<FnMetaBodyAdd>(kAddrMetaBodyAddFluid);

        // 1. Copy all GraphicData from loadedBg->m_graphics (+0x174)
        const uint8_t* lb = reinterpret_cast<const uint8_t*>(loadedBg);
        void* const* gFirst = *reinterpret_cast<void* const* const*>(lb + 0x178);
        void* const* gLast  = *reinterpret_cast<void* const* const*>(lb + 0x17C);
        if (gFirst && gLast && gLast > gFirst) {
            size_t count = static_cast<size_t>(gLast - gFirst);
            if (count > 65536) count = 65536;
            for (size_t i = 0; i < count; ++i) {
                void* srcGraphic = gFirst[i];
                if (!srcGraphic) continue;
                void* mem = fnNew(0x1A0);
                if (!mem) continue;
                void* cloned = fnGraphCopy(mem, nullptr, srcGraphic);
                if (cloned) {
                    fnAddGraphic(destBg, nullptr, cloned);
                    InterlockedIncrement(&g_stats.graphicsMerged);
                }
            }
        }

        // 2. Also copy any FluidObjectData on background (loadedBg + 0x168, tree head at +0x16C)
        const uint8_t* fHead = *reinterpret_cast<const uint8_t* const*>(lb + 0x16C);
        if (fHead) {
            const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(fHead + 0x00);
            for (int guard = 0; guard < 65536 && !isTreeNil(cur, fHead); ++guard) {
                void* srcFluid = *reinterpret_cast<void* const*>(cur + 0x28);
                if (srcFluid) {
                    void* mem = fnNew(0x19C);
                    if (mem) {
                        void* cloned = fnFluidCopy(mem, nullptr, srcFluid);
                        if (cloned) {
                            fnAddFluid(destBg, nullptr, cloned);
                            InterlockedIncrement(&g_stats.fluidsMerged);
                        }
                    }
                }
                cur = treeNext(cur, fHead);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

struct Msvc8VecRaw {
    uint32_t proxy;
    uint8_t* first;
    uint8_t* last;
    uint8_t* end;
};

static void copyPodMsvc8Vec(Msvc8VecRaw* dst, const Msvc8VecRaw* src, FnExeNew fnNew) {
    dst->proxy = 0;
    dst->first = dst->last = dst->end = nullptr;
    if (!src || !src->first || !src->last || src->last <= src->first) return;
    size_t bytes = static_cast<size_t>(src->last - src->first);
    uint8_t* mem = static_cast<uint8_t*>(fnNew(bytes));
    if (!mem) return;
    memcpy(mem, src->first, bytes);
    dst->first = mem;
    dst->last  = mem + bytes;
    dst->end   = mem + bytes;
}

// Deep-copy Geometry::MeshType (0x44 bytes):
//   +0x04: std::vector<float[3]> vertices      (POD)
//   +0x14: std::vector<float[3]> textureCoords (POD)
//   +0x24: std::vector<float[3]> normals       (POD)
//   +0x34: std::vector<Face>     faces         (each Face = 0x30 bytes = 3x std::vector<int>)
static void deepCopyMeshType(void* dstMesh, const void* srcMesh) {
    if (!dstMesh || !srcMesh || dstMesh == srcMesh) return;
    if (*reinterpret_cast<const uintptr_t*>(dstMesh) != kVtblMeshType) return;
    if (*reinterpret_cast<const uintptr_t*>(srcMesh) != kVtblMeshType) return;

    auto fnNew = reinterpret_cast<FnExeNew>(kAddrExeNew);
    uint8_t* d = reinterpret_cast<uint8_t*>(dstMesh);
    const uint8_t* s = reinterpret_cast<const uint8_t*>(srcMesh);

    // Only populate if dstMesh is empty (freshly created by Geometry::setType in operator=)
    auto* dVerts = reinterpret_cast<Msvc8VecRaw*>(d + 0x04);
    auto* dFaces = reinterpret_cast<Msvc8VecRaw*>(d + 0x34);
    if (dVerts->first != nullptr || dFaces->first != nullptr) return;

    copyPodMsvc8Vec(dVerts, reinterpret_cast<const Msvc8VecRaw*>(s + 0x04), fnNew);
    copyPodMsvc8Vec(reinterpret_cast<Msvc8VecRaw*>(d + 0x14), reinterpret_cast<const Msvc8VecRaw*>(s + 0x14), fnNew);
    copyPodMsvc8Vec(reinterpret_cast<Msvc8VecRaw*>(d + 0x24), reinterpret_cast<const Msvc8VecRaw*>(s + 0x24), fnNew);

    const auto* sFaces = reinterpret_cast<const Msvc8VecRaw*>(s + 0x34);
    dFaces->proxy = 0;
    dFaces->first = dFaces->last = dFaces->end = nullptr;
    if (sFaces->first && sFaces->last && sFaces->last > sFaces->first) {
        size_t totalBytes = static_cast<size_t>(sFaces->last - sFaces->first);
        size_t faceCount = totalBytes / 0x30;
        if (faceCount > 0 && faceCount * 0x30 == totalBytes) {
            uint8_t* mem = static_cast<uint8_t*>(fnNew(totalBytes));
            if (mem) {
                for (size_t i = 0; i < faceCount; ++i) {
                    auto* dstFace = reinterpret_cast<Msvc8VecRaw*>(mem + i * 0x30);
                    const auto* srcFace = reinterpret_cast<const Msvc8VecRaw*>(sFaces->first + i * 0x30);
                    copyPodMsvc8Vec(&dstFace[0], &srcFace[0], fnNew);
                    copyPodMsvc8Vec(&dstFace[1], &srcFace[1], fnNew);
                    copyPodMsvc8Vec(&dstFace[2], &srcFace[2], fnNew);
                }
                dFaces->first = mem;
                dFaces->last  = mem + totalBytes;
                dFaces->end   = mem + totalBytes;
            }
        }
    }
    InterlockedIncrement(&g_stats.meshesCopied);
}

static void* __fastcall hook_GeometryAssign(void* dstGeom, void* /*edx*/, const void* srcGeom) {
    void* ret = g_origGeometryAssign ? g_origGeometryAssign(dstGeom, nullptr, srcGeom) : dstGeom;
    if (dstGeom && srcGeom && dstGeom != srcGeom) {
        __try {
            const uint8_t* s = reinterpret_cast<const uint8_t*>(srcGeom);
            uint8_t* d = reinterpret_cast<uint8_t*>(dstGeom);
            if (*reinterpret_cast<const uint32_t*>(s + 0x08) == kGeomTypeMesh) {
                const void* srcMesh = *reinterpret_cast<const void* const*>(s + 0x0C);
                void* dstMesh = *reinterpret_cast<void* const*>(d + 0x0C);
                deepCopyMeshType(dstMesh, srcMesh);
                EndorphinMeshFast::copyMeshSourcePath(dstMesh, const_cast<void*>(srcMesh));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return ret;
}

static void __fastcall hook_SaveEnvironment(void* persistMgr, void* /*edx*/, void* pathStr) {
    InterlockedIncrement(&g_stats.envSavesHooked);
    InterlockedIncrement(&g_inSaveEnvironment);
    __try {
        if (g_origSaveEnv) {
            g_origSaveEnv(persistMgr, nullptr, pathStr);
        }
    } __finally {
        InterlockedDecrement(&g_inSaveEnvironment);
    }
}

static void* __fastcall hook_EnvSaveToXml(void* envChar, void* /*edx*/, void* xmlNode) {
    void* ret = nullptr;
    if (g_origEnvSaveToXml) {
        ret = g_origEnvSaveToXml(envChar, nullptr, xmlNode);
    }
    if (g_inSaveEnvironment > 0) {
        appendWorldGraphicsToEnvXml(envChar, xmlNode);
    }
    return ret;
}

static void __fastcall hook_RelSetPhysicsLevel(void* relData, void* /*edx*/, int targetLevel, void* ctx) {
    if (relData && targetLevel >= 5) {
        auto* base = reinterpret_cast<uint8_t*>(relData);
        int curLevel = *reinterpret_cast<int*>(base + 0x194);
        void* jointInst = *reinterpret_cast<void**>(base + 0x234);
        if (curLevel <= 4 && jointInst == nullptr) {
            // Vanilla 0x005E4710 writes *(jointInst + 0x5C) without null-checking jointInst,
            // crashing at 0x005E4802 after Add To Environment merges un-incarnated relationships.
            if (curLevel < 4 && g_origRelSetPhysLevel) {
                g_origRelSetPhysLevel(relData, nullptr, 4, ctx);
            }
            if (ctx) {
                reinterpret_cast<FnRelNotifyState>(kAddrRelNotifyState)(ctx, nullptr, base + 0x154);
            }
            *reinterpret_cast<int*>(base + 0x194) = (targetLevel == 5) ? 5 : 6;
            InterlockedIncrement(&g_stats.relNullGuardHits);
            return;
        }
    }
    if (g_origRelSetPhysLevel) {
        g_origRelSetPhysLevel(relData, nullptr, targetLevel, ctx);
    }
}

static void __fastcall hook_EnvMergeFrom(void* envChar, void* /*edx*/, void* loadedEnv) {
    if (g_origEnvMergeFrom) {
        g_origEnvMergeFrom(envChar, nullptr, loadedEnv);
    }
    InterlockedIncrement(&g_stats.envLoadsHooked);
    mergeBackgroundGraphicsAndFluids(envChar, loadedEnv);
}

static bool patchVtableSlot(uintptr_t slotAddr, uintptr_t expectedOrig, uintptr_t newTarget) {
    auto* slot = reinterpret_cast<uintptr_t*>(slotAddr);
    if (*slot != expectedOrig) return false;
    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(slot, sizeof(uintptr_t), PAGE_READWRITE, &oldProt)) return false;
    *slot = newTarget;
    VirtualProtect(slot, sizeof(uintptr_t), oldProt, &dummy);
    return true;
}

static void* installInlineHook6(uintptr_t targetAddr, const uint8_t expected[6], void* detour, uint8_t* trampSlot) {
    auto* target = reinterpret_cast<uint8_t*>(targetAddr);
    if (memcmp(target, expected, 6) != 0) return nullptr;

    // Build 11-byte trampoline: 6 original bytes + JMP rel32 back to target+6
    memcpy(trampSlot, target, 6);
    trampSlot[6] = 0xE9;
    int32_t backRel = static_cast<int32_t>((targetAddr + 6) - (reinterpret_cast<uintptr_t>(trampSlot) + 11));
    memcpy(trampSlot + 7, &backRel, 4);

    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(target, 6, PAGE_EXECUTE_READWRITE, &oldProt)) return nullptr;
    target[0] = 0xE9;
    int32_t hookRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(detour) - (targetAddr + 5));
    memcpy(target + 1, &hookRel, 4);
    target[5] = 0x90;
    VirtualProtect(target, 6, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), target, 6);
    return trampSlot;
}

static bool sehResetTransformNodeToIdentity(void* objNode) {
    if (!objNode) return false;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(objNode);
        void* spatial = base + 4;
        void** spVtbl = *reinterpret_cast<void***>(spatial);
        if (!spVtbl || !spVtbl[3]) return false;
        uint32_t frameArg = *reinterpret_cast<const uint32_t*>(kPtrFrameTimeGlobal);
        float* tm = reinterpret_cast<FnSpatialGetTM>(spVtbl[3])(spatial, nullptr, frameArg);
        if (!tm) return false;
        static const float kIdent[16] = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        memcpy(tm, kIdent, sizeof(kIdent));
        *reinterpret_cast<uint32_t*>(base + 0xEC) = 2;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool resetEnvironmentTransform(void* envChar) {
    if (!envChar) return false;
    // EnvironmentCharacter's TransformNode subobject is at +0x04 (see 0x005A2FBE: LEA ECX, [EDI+4]; CALL TransformNode::saveToXml).
    // MetaBody ("background") inherits TransformNode directly at +0x00 (see 0x005C0A70: MOV EBX, ECX; CALL TransformNode::loadFromXml).
    bool ok = sehResetTransformNodeToIdentity(reinterpret_cast<uint8_t*>(envChar) + 4);
    void* bg = findBackgroundMetaBody(envChar);
    if (bg) {
        sehResetTransformNodeToIdentity(bg);
    }
    return ok;
}

static bool resetActiveEnvironmentTransform() {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return false;
        void* envHolder = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!envHolder) return false;
        void* envChar = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(envHolder) + 0x24);
        return resetEnvironmentTransform(envChar);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static int __fastcall hook_EnvLoadFile(void* envChar, void* /*edx*/, const void* pathStr, int flag) {
    int ret = g_origEnvLoadFile ? g_origEnvLoadFile(envChar, nullptr, pathStr, flag) : 0;
    resetEnvironmentTransform(envChar);
    return ret;
}

// ---- GraphicData Copy/Paste Fix (GraphicData+0x0C vftable[+0x34] at 0x0095ABC0) ----
// Stock Endorphin left GraphicData::attachToParent pointing at the base no-op stub 0x004701E0
// ("return false"), so Edit->Copy/Paste (0x00483D20) cloned the GraphicData but never attached
// it to the Environment's background MetaBody, leaving an orphaned node with m_parent == NULL
// that either disappeared or crashed the scene.
static uint8_t __fastcall hook_GraphicDataAttachToParent(void* thisPlusC, void* /*edx*/, void* targetParent) {
    if (!thisPlusC || !targetParent) return 0;
    __try {
        uint8_t* graphic = reinterpret_cast<uint8_t*>(thisPlusC) - 0x0C;
        if (*reinterpret_cast<const uintptr_t*>(graphic) != kVtblGraphicData) return 0;

        auto fnCStr   = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        auto fnCtor   = *reinterpret_cast<FnMsvc8CtorCStr const*>(kIatMsvc8StrCtorCStr);
        auto fnAssign = *reinterpret_cast<FnMsvc8Assign const*>(kIatMsvc8StrAssign);
        auto fnDtor   = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);

        // Imported 3D models live directly under EnvironmentCharacter+0x04 (the parent of
        // background MetaBody), NOT inside background MetaBody — attaching to envRoot matches
        // OBJIO::loadGeometryFromFile (0x00574915) so mesh_collision.h gives it full Karma
        // collision and Save/Add Environment handles it identically to imported .obj models!
        void* attachParent = targetParent;
        void* envParent = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(targetParent) + 0x94);
        if (envParent) {
            attachParent = envParent;
        }

        if (fnCStr && fnCtor && fnAssign && fnDtor) {
            void* nameObj = graphic + 0x14;
            const char* curName = fnCStr(nameObj, nullptr);
            char baseBuf[200] = {};
            if (curName && curName[0]) {
                strncpy_s(baseBuf, sizeof(baseBuf), curName, _TRUNCATE);
            } else {
                strcpy_s(baseBuf, sizeof(baseBuf), "Graphic");
            }

            uint8_t* p = reinterpret_cast<uint8_t*>(attachParent);
            void* const* cBeg = *reinterpret_cast<void* const* const*>(p + 0x80);
            void* const* cEnd = *reinterpret_cast<void* const* const*>(p + 0x84);
            size_t childCount = (cBeg && cEnd && cEnd > cBeg) ? static_cast<size_t>(cEnd - cBeg) : 0;
            if (childCount > 4096) childCount = 4096;

            char candBuf[240] = {};
            snprintf(candBuf, sizeof(candBuf), "%s_copy", baseBuf);
            for (int idx = 2; idx < 1000; ++idx) {
                bool taken = false;
                for (size_t i = 0; i < childCount; ++i) {
                    if (!cBeg[i]) continue;
                    const char* s = fnCStr(reinterpret_cast<const uint8_t*>(cBeg[i]) + 0x14, nullptr);
                    if (s && _stricmp(s, candBuf) == 0) {
                        taken = true;
                        break;
                    }
                }
                if (!taken) break;
                snprintf(candBuf, sizeof(candBuf), "%s_copy%d", baseBuf, idx);
            }

            alignas(8) uint8_t tmpStr[64] = {};
            fnCtor(tmpStr, nullptr, candBuf);
            fnAssign(nameObj, nullptr, tmpStr);
            fnDtor(tmpStr, nullptr);
        }

        // Attach cloned GraphicData cleanly with ownsChild = 1 (matches OBJIO 0x00574915)
        reinterpret_cast<FnTransformAddChild>(kAddrTransformAddChild)(attachParent, nullptr, graphic, 1);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_ENV_GRAPHICS_FIX", nullptr, 0) > 0) {
        return;
    }
    if (patchVtableSlot(kVtblSlotEnvMergeFrom, kAddrOrigEnvMergeFrom, reinterpret_cast<uintptr_t>(&hook_EnvMergeFrom))) {
        g_origEnvMergeFrom = reinterpret_cast<FnEnvMergeFrom>(kAddrOrigEnvMergeFrom);
        g_stats.active = true;
    }
    if (patchVtableSlot(kVtblSlotEnvLoadFile, kAddrOrigEnvLoadFile, reinterpret_cast<uintptr_t>(&hook_EnvLoadFile))) {
        g_origEnvLoadFile = reinterpret_cast<FnEnvLoadFile>(kAddrOrigEnvLoadFile);
    }
    patchVtableSlot(kVtblSlotGfxAttach, kAddrOrigGfxAttach, reinterpret_cast<uintptr_t>(&hook_GraphicDataAttachToParent));
    if (patchVtableSlot(kVtblSlotEnvSaveToXml, kAddrOrigEnvSaveToXml, reinterpret_cast<uintptr_t>(&hook_EnvSaveToXml))) {
        g_origEnvSaveToXml = reinterpret_cast<FnEnvSaveToXml>(kAddrOrigEnvSaveToXml);
        bool anySaveSlot = false;
        for (int i = 0; i < 3; ++i) {
            if (patchVtableSlot(kVtblSlotsSaveEnv[i], kAddrOrigSaveEnv, reinterpret_cast<uintptr_t>(&hook_SaveEnvironment))) {
                anySaveSlot = true;
            }
        }
        if (anySaveSlot) {
            g_origSaveEnv = reinterpret_cast<FnSaveEnvironment>(kAddrOrigSaveEnv);
            g_stats.saveHookActive = true;
        }
    }
    uint8_t* trampPage = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (trampPage) {
        // 0x005B5990: PUSH ESI (56); PUSH EDI (57); MOV EDI, [ESP+0xC] (8B 7C 24 0C)
        static const uint8_t kExpectGeomAssign[6] = { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C };
        void* geomTramp = installInlineHook6(kAddrGeometryAssign, kExpectGeomAssign,
                                             reinterpret_cast<void*>(&hook_GeometryAssign), trampPage);
        if (geomTramp) {
            g_origGeometryAssign = reinterpret_cast<FnCopyCtor>(geomTramp);
            g_stats.meshCopyHookActive = true;
        }
    }
    bool anyRelSlot = false;
    for (int i = 0; i < 9; ++i) {
        if (patchVtableSlot(kVtblSlotsRelSetPhysLvl[i], kAddrOrigRelSetPhysLvl,
                            reinterpret_cast<uintptr_t>(&hook_RelSetPhysicsLevel))) {
            anyRelSlot = true;
        }
    }
    if (anyRelSlot) {
        g_origRelSetPhysLevel = reinterpret_cast<FnRelSetPhysLevel>(kAddrOrigRelSetPhysLvl);
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "envGfxFix=%d/%d/%d saves=%ld worldGfxSaved=%ld loads=%ld childGfx=%ld bgGfx=%ld fluids=%ld meshesCopied=%ld relGuard=%ld",
             g_stats.active ? 1 : 0,
             g_stats.saveHookActive ? 1 : 0,
             g_stats.meshCopyHookActive ? 1 : 0,
             g_stats.envSavesHooked,
             g_stats.worldGfxSaved,
             g_stats.envLoadsHooked,
             g_stats.childGfxMerged,
             g_stats.graphicsMerged,
             g_stats.fluidsMerged,
             g_stats.meshesCopied,
             g_stats.relNullGuardHits);
}

} // namespace EndorphinEnvGraphics
