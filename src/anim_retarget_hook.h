#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "anim_retarget.h"

namespace EndorphinAnimHook {

struct AnimRetargetStats {
    bool active = false;
    bool hookInstalled = false;
    volatile LONG importsIntercepted = 0;
    volatile LONG retargetedOk = 0;
    volatile LONG passthroughNative = 0;
    volatile LONG retargetFailed = 0;
    volatile LONG lastMappedBones = 0;
    volatile LONG lastFrames = 0;
};

static AnimRetargetStats g_stats;

// Verified Endorphin 2.7.1.7332 addresses
static constexpr uintptr_t kAddrImportAnimFile  = 0x00439250; // __thiscall void(CMainFrame*, msvc8_str* path, msvc8_str* ext, u32, u32, u32) [RET 0x14]
static constexpr uintptr_t kAddrGetWorld        = 0x00594000; // __cdecl World*()
static constexpr uintptr_t kAddrGetSelCharMgr   = 0x005B11F0; // __thiscall void*(selHelper)
static constexpr uintptr_t kAddrRtDynamicCast   = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)
static constexpr uintptr_t kPtrVmcsSingleton    = 0x00AD7CD8; // VMCSEngine*
static constexpr uintptr_t kRttiObjectNode      = 0x00A2E2BC; // RTTI: ObjectNode
static constexpr uintptr_t kRttiCharacterData   = 0x00A2FB54; // RTTI: NMData::CharacterData
static constexpr uintptr_t kIatMsvc8StrCtorCStr = 0x00924FE4;
static constexpr uintptr_t kIatMsvc8StrCStr     = 0x00924FF0;
static constexpr uintptr_t kIatMsvc8StrDtor     = 0x00924FF4;

typedef void  (__fastcall *FnImportAnimFile)(void* frame, void* edx, void* pathStr, void* extStr, uint32_t p4, uint32_t p5, uint32_t p6);
typedef void* (__cdecl *FnGetWorld)();
typedef void* (__cdecl *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef void* (__fastcall *FnThisRetPtr)(void* self, void* edx);
typedef void* (__fastcall *FnMsvc8Ctor)(void* str, void* edx, const char* s);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void  (__fastcall *FnMsvc8Dtor)(void* str, void* edx);

static FnImportAnimFile g_origImportAnimFile = nullptr;
static bool             g_inHook             = false;

struct Msvc8Str {
    alignas(8) uint8_t buf[64];
    bool alive = false;

    explicit Msvc8Str(const char* s) {
        memset(buf, 0, sizeof(buf));
        auto fn = *reinterpret_cast<FnMsvc8Ctor const*>(kIatMsvc8StrCtorCStr);
        if (fn) {
            fn(buf, nullptr, s ? s : "");
            alive = true;
        }
    }
    ~Msvc8Str() {
        if (alive) {
            auto fn = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
            if (fn) fn(buf, nullptr);
            alive = false;
        }
    }
    Msvc8Str(const Msvc8Str&) = delete;
    Msvc8Str& operator=(const Msvc8Str&) = delete;
};

static inline bool isCharacterDataNode(void* node) {
    if (!node) return false;
    auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
    return dynCast(node, 0,
                   reinterpret_cast<void*>(kRttiObjectNode),
                   reinterpret_cast<void*>(kRttiCharacterData), 0) != nullptr;
}

// Find active target CharacterData* in the scene (selected character first, otherwise first Simulation Character)
static void* sehFindTargetCharacter() {
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return nullptr;
        if ((*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x10)) == 0) return nullptr;

        // 1. Check selected character via RuntimeEngine+0x34 -> FUN_005b11f0() -> vtbl[0x1C]()
        void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        if (rt) {
            void* selHelper = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(rt) + 0x34);
            if (selHelper) {
                void* selMgr = reinterpret_cast<FnThisRetPtr>(kAddrGetSelCharMgr)(selHelper, nullptr);
                if (selMgr) {
                    void** vtbl = *reinterpret_cast<void***>(selMgr);
                    if (vtbl && vtbl[0x1C / 4]) {
                        void* selVec = reinterpret_cast<FnThisRetPtr>(vtbl[0x1C / 4])(selMgr, nullptr);
                        if (selVec) {
                            void* const* sBeg = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(selVec) + 4);
                            void* const* sEnd = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(selVec) + 8);
                            if (sBeg && sEnd > sBeg && sBeg[0]) {
                                return sBeg[0];
                            }
                        }
                    }
                }
            }
        }

        // 2. Fallback: find first real CharacterData* from World's ObjectNode children (World+0x80..0x84)
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return nullptr;
        const uint8_t* wb = reinterpret_cast<const uint8_t*>(world);
        void* const* cBeg = *reinterpret_cast<void* const* const*>(wb + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(wb + 0x84);
        if (!cBeg || !cEnd || cEnd <= cBeg) return nullptr;
        size_t n = static_cast<size_t>(cEnd - cBeg);
        if (n > 1024) n = 1024;
        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        for (size_t i = 0; i < n; ++i) {
            if (!cBeg[i]) continue;
            void* ch = dynCast(cBeg[i], 0,
                               reinterpret_cast<void*>(kRttiObjectNode),
                               reinterpret_cast<void*>(kRttiCharacterData), 0);
            if (ch) return ch;
        }
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Raw POD buffer for leaf SEH extraction of a live Endorphin CharacterData's skeleton tree
struct RawJointPod {
    char  name[128];
    int   parent;
    float ox, oy, oz;
    float rotMat[9]; // 3x3 col-major
    bool  hasRot;
    bool  isEndSite;
};

static size_t sehExtractJointRec(void* joint, int parentIdx, int depth, RawJointPod* outBuf, size_t maxOut, size_t count) {
    if (!joint || depth > 24 || count >= maxOut) return count;

    auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    void** vtbl = *reinterpret_cast<void***>(joint);
    if (!vtbl || !vtbl[0x24 / 4]) return count;

    const void* nameStrObj = reinterpret_cast<FnThisRetPtr>(vtbl[0x24 / 4])(joint, nullptr);
    const char* jName = (nameStrObj && cstrFn) ? cstrFn(nameStrObj, nullptr) : "";

    const uint8_t* jb = reinterpret_cast<const uint8_t*>(joint);
    void* const* cBeg = *reinterpret_cast<void* const* const*>(jb + 0x1D4);
    void* const* cEnd = *reinterpret_cast<void* const* const*>(jb + 0x1D8);
    size_t childCount = (cBeg && cEnd > cBeg) ? static_cast<size_t>(cEnd - cBeg) : 0;
    if (childCount > 64) childCount = 0;

    RawJointPod& dst = outBuf[count];
    memset(&dst, 0, sizeof(dst));
    snprintf(dst.name, sizeof(dst.name), "%s", (jName && jName[0]) ? jName : "Joint");
    dst.parent = parentIdx;
    dst.isEndSite = (childCount == 0 && parentIdx >= 0);

    // Local rest transform via (joint + 4)->vtable[0x30 / 4]() (exact same call as FUN_0056de10!)
    void* spatial = reinterpret_cast<uint8_t*>(joint) + 4;
    void** spVtbl = *reinterpret_cast<void***>(spatial);
    if (spVtbl && spVtbl[0x30 / 4]) {
        const float* tm = reinterpret_cast<const float*>(reinterpret_cast<FnThisRetPtr>(spVtbl[0x30 / 4])(spatial, nullptr));
        if (tm) {
            if (parentIdx >= 0) {
                dst.ox = tm[12];
                dst.oy = tm[13];
                dst.oz = tm[14];
            }
            dst.rotMat[0] = tm[0]; dst.rotMat[1] = tm[1]; dst.rotMat[2] = tm[2];
            dst.rotMat[3] = tm[4]; dst.rotMat[4] = tm[5]; dst.rotMat[5] = tm[6];
            dst.rotMat[6] = tm[8]; dst.rotMat[7] = tm[9]; dst.rotMat[8] = tm[10];
            dst.hasRot = true;
        }
    }

    int myIdx = static_cast<int>(count);
    count++;

    for (size_t i = 0; i < childCount; ++i) {
        if (cBeg[i]) {
            count = sehExtractJointRec(cBeg[i], myIdx, depth + 1, outBuf, maxOut, count);
        }
    }
    return count;
}

static size_t sehExtractLiveSkeleton(void* charData, RawJointPod* outBuf, size_t maxOut) {
    __try {
        if (!charData) return 0;
        void* rootJoint = reinterpret_cast<uint8_t*>(charData) + 0x160;
        return sehExtractJointRec(rootJoint, -1, 0, outBuf, maxOut, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static std::string makeTempRetargetedBvhPath(const std::string& origPath) {
    char tmpRoot[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tmpRoot) == 0) return "";
    std::string dir = std::string(tmpRoot) + "ReEndo_Anim";
    CreateDirectoryA(dir.c_str(), nullptr);

    size_t slash = origPath.find_last_of("\\/");
    std::string base = (slash != std::string::npos) ? origPath.substr(slash + 1) : origPath;
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
    for (char& c : base) {
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
            c == '\\' || c == '|' || c == '?' || c == '*') c = '_';
    }
    if (base.empty()) base = "Animation";
    return dir + "\\" + base + ".bvh";
}

// ---- Hook: CMainFrame::importAnimationFile (0x00439250) ----
static void __fastcall hook_ImportAnimFile(void* frame, void* /*edx*/,
                                           void* pathMsvc8Str, void* extMsvc8Str,
                                           uint32_t p4, uint32_t p5, uint32_t p6) {
    if (g_inHook || !pathMsvc8Str || !extMsvc8Str) {
        g_origImportAnimFile(frame, nullptr, pathMsvc8Str, extMsvc8Str, p4, p5, p6);
        return;
    }

    auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    const char* pathCStr = cstrFn ? cstrFn(pathMsvc8Str, nullptr) : "";
    const char* extCStr  = cstrFn ? cstrFn(extMsvc8Str, nullptr) : "";

    bool isBvhOrFbx = (extCStr && (_stricmp(extCStr, "BVH") == 0 || _stricmp(extCStr, "FBX") == 0 ||
                                   _stricmp(extCStr, ".BVH") == 0 || _stricmp(extCStr, ".FBX") == 0));

    if (isBvhOrFbx && pathCStr && pathCStr[0]) {
        InterlockedIncrement(&g_stats.importsIntercepted);
        void* targetChar = sehFindTargetCharacter();
        if (targetChar) {
            RawJointPod pods[256];
            size_t nJoints = sehExtractLiveSkeleton(targetChar, pods, 256);
            if (nJoints >= 5) {
                EndorphinAnimRetarget::TargetSkeleton dstSkel;
                dstSkel.joints.reserve(nJoints);
                for (size_t i = 0; i < nJoints; ++i) {
                    EndorphinAnimRetarget::JointDef jd;
                    jd.name = pods[i].name;
                    jd.parent = pods[i].parent;
                    jd.restOffset = { pods[i].ox, pods[i].oy, pods[i].oz };
                    jd.isEndSite = pods[i].isEndSite;
                    jd.hasPosition = (pods[i].parent < 0);
                    if (pods[i].hasRot) {
                        jd.restLocalRot = EndorphinAnimRetarget::Quat::fromMat3ColMajor(
                            pods[i].rotMat[0], pods[i].rotMat[1], pods[i].rotMat[2],
                            pods[i].rotMat[3], pods[i].rotMat[4], pods[i].rotMat[5],
                            pods[i].rotMat[6], pods[i].rotMat[7], pods[i].rotMat[8]);
                    }
                    dstSkel.joints.push_back(std::move(jd));
                }

                std::string outBvh = makeTempRetargetedBvhPath(pathCStr);
                bool alreadyMatching = false;
                EndorphinAnimRetarget::RetargetReport rep = {};
                bool ok = !outBvh.empty() &&
                          EndorphinAnimRetarget::retargetAnimationFileToBvh(
                              pathCStr, dstSkel, outBvh, &alreadyMatching, &rep);

                if (ok && alreadyMatching) {
                    InterlockedIncrement(&g_stats.passthroughNative);
                } else if (ok && rep.success) {
                    InterlockedIncrement(&g_stats.retargetedOk);
                    g_stats.lastMappedBones = rep.mappedBones;
                    g_stats.lastFrames = static_cast<LONG>(rep.frameCount);

                    Msvc8Str newPath(outBvh.c_str());
                    Msvc8Str newExt("BVH");
                    if (newPath.alive && newExt.alive) {
                        g_inHook = true;
                        g_origImportAnimFile(frame, nullptr, newPath.buf, newExt.buf, p4, p5, p6);
                        g_inHook = false;
                        return;
                    }
                } else {
                    InterlockedIncrement(&g_stats.retargetFailed);
                }
            }
        }
    }

    g_inHook = true;
    g_origImportAnimFile(frame, nullptr, pathMsvc8Str, extMsvc8Str, p4, p5, p6);
    g_inHook = false;
}

template <typename MatchFn, typename DetourFn>
static void install(MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_ANIM_RETARGET", nullptr, 0) > 0) {
        return;
    }

    // Verified prologue of FUN_00439250 (8 bytes, zero relative ops):
    //   55 8D 6C 24 A0 83 EC 60
    static const uint8_t kSigImportAnim[8] = { 0x55, 0x8D, 0x6C, 0x24, 0xA0, 0x83, 0xEC, 0x60 };
    if (matchBytes(kAddrImportAnimFile, kSigImportAnim, sizeof(kSigImportAnim))) {
        void* tramp = nullptr;
        if (writeJumpDetour(kAddrImportAnimFile, reinterpret_cast<void*>(&hook_ImportAnimFile), 8, &tramp)) {
            g_origImportAnimFile = reinterpret_cast<FnImportAnimFile>(tramp);
            g_stats.hookInstalled = true;
            g_stats.active = true;
        }
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "animRetargetActive=%d hook=%d intercepted=%ld retargeted=%ld nativePass=%ld failed=%ld lastBones=%ld lastFrames=%ld",
             g_stats.active ? 1 : 0,
             g_stats.hookInstalled ? 1 : 0,
             g_stats.importsIntercepted,
             g_stats.retargetedOk,
             g_stats.passthroughNative,
             g_stats.retargetFailed,
             g_stats.lastMappedBones,
             g_stats.lastFrames);
}

} // namespace EndorphinAnimHook
