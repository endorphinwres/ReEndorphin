#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace EndorphinCharClipboard {

// ============================================================================
// Pure Testable XML Helpers (no Endorphin runtime dependency)
// ============================================================================
static inline std::string makeUniqueEventName(
    const std::string& base,
    const std::unordered_set<std::string>& existing) {
    if (base.empty()) return base;
    if (existing.find(base) == existing.end()) return base;
    for (int i = 2; i < 10000; ++i) {
        std::string cand = base + "_" + std::to_string(i);
        if (existing.find(cand) == existing.end()) return cand;
    }
    return base + "_copy";
}

// Rewrites owner character references in serialized <Events> XML when a pasted
// character was renamed (e.g. "Wrestler" -> "Wrestler01") and deduplicates
// top-level event `name="..."` attributes against `existingEventNames`.
static inline std::string prepareEventsXmlForPaste(
    const std::string& xml,
    const std::string& oldCharName,
    const std::string& newCharName,
    std::unordered_set<std::string>& existingEventNames) {
    if (xml.empty()) return xml;

    static const char* kOwnerCharAttrs[] = {
        "character", "characterName", "sourceCharacter"
    };

    std::string out;
    out.reserve(xml.size() + 256);
    const size_t n = xml.size();
    size_t i = 0;
    int depth = 0; // depth 0 = outside, 1 = <Events>, 2 = direct child event tag

    while (i < n) {
        size_t lt = xml.find('<', i);
        if (lt == std::string::npos) {
            out.append(xml, i, n - i);
            break;
        }
        out.append(xml, i, lt - i);

        bool inQ = false;
        size_t gt = std::string::npos;
        for (size_t j = lt + 1; j < n; ++j) {
            if (xml[j] == '"') inQ = !inQ;
            else if (!inQ && xml[j] == '>') { gt = j; break; }
        }
        if (gt == std::string::npos) {
            out.append(xml, lt, n - lt);
            break;
        }

        std::string tag = xml.substr(lt, gt - lt + 1);
        bool isDecl  = (tag.size() > 1 && (tag[1] == '!' || tag[1] == '?'));
        bool isClose = (tag.size() > 1 && tag[1] == '/');
        bool isSelf  = (tag.size() > 2 && tag[tag.size() - 2] == '/');

        if (isClose) {
            if (depth > 0) --depth;
            out.append(tag);
            i = gt + 1;
            continue;
        }

        if (!isDecl) {
            int tagDepth = depth + 1;

            // 1. Rewrite owner character name attributes if renamed
            if (!oldCharName.empty() && !newCharName.empty() && oldCharName != newCharName) {
                for (const char* attr : kOwnerCharAttrs) {
                    std::string pat = std::string(" ") + attr + "=\"" + oldCharName + "\"";
                    std::string rep = std::string(" ") + attr + "=\"" + newCharName + "\"";
                    size_t p = 0;
                    while ((p = tag.find(pat, p)) != std::string::npos) {
                        tag.replace(p, pat.size(), rep);
                        p += rep.size();
                    }
                }
                // Also rewrite dotted node paths inside attribute values (e.g. "character10.MetaBodies...")
                std::string qDotPat = std::string("\"") + oldCharName + ".";
                std::string qDotRep = std::string("\"") + newCharName + ".";
                size_t p = 0;
                while ((p = tag.find(qDotPat, p)) != std::string::npos) {
                    tag.replace(p, qDotPat.size(), qDotRep);
                    p += qDotRep.size();
                }
            }

            // 2. Deduplicate top-level event `name="..."` attributes (depth == 2 inside <Events>)
            if (tagDepth == 2) {
                std::string namePat = " name=\"";
                size_t np = tag.find(namePat);
                if (np != std::string::npos) {
                    size_t vStart = np + namePat.size();
                    size_t vEnd   = tag.find('"', vStart);
                    if (vEnd != std::string::npos) {
                        std::string origName = tag.substr(vStart, vEnd - vStart);
                        std::string uniqName = makeUniqueEventName(origName, existingEventNames);
                        existingEventNames.insert(uniqName);
                        if (uniqName != origName) {
                            tag.replace(vStart, origName.size(), uniqName);
                        }
                    }
                }
            }

            if (!isSelf) ++depth;
        }

        out.append(tag);
        i = gt + 1;
    }

    // 3. Rewrite dotted node paths inside text content (e.g. <Object>character10.MetaBodies.LeftHeelMass</Object>)
    if (!oldCharName.empty() && !newCharName.empty() && oldCharName != newCharName) {
        std::string gtDotPat = std::string(">") + oldCharName + ".";
        std::string gtDotRep = std::string(">") + newCharName + ".";
        size_t p = 0;
        while ((p = out.find(gtDotPat, p)) != std::string::npos) {
            out.replace(p, gtDotPat.size(), gtDotRep);
            p += gtDotRep.size();
        }
    }

    return out;
}

#ifndef REENDO_CHAR_CLIPBOARD_CORE_ONLY

// ============================================================================
// Endorphin 2.7.1.7332 Verified Addresses & Helpers
// ============================================================================
static constexpr uintptr_t kPtrVmcsSingleton     = 0x00AD7CD8; // VMCSEngine*
static constexpr uintptr_t kPtrElcExtStr         = 0x00B59208; // global msvc8::string ("elc")
static constexpr uintptr_t kRttiObjectNode       = 0x00A2E2BC; // RTTI: ObjectNode
static constexpr uintptr_t kRttiCharacterData    = 0x00A2FB54; // RTTI: NMData::CharacterData

static constexpr uintptr_t kAddrGetWorld         = 0x00594000; // __cdecl void*()
static constexpr uintptr_t kAddrGetPersistMgr    = 0x00468660; // __thiscall void*(VMCSEngine*)
static constexpr uintptr_t kAddrGetElcIO         = 0x0047A6C0; // __thiscall void*(SceneData*, const msvc8_str*) [RET 4]
static constexpr uintptr_t kAddrGetSelCharMgr    = 0x005B11F0; // __thiscall void*(selHelper)
static constexpr uintptr_t kAddrGetSelList       = 0x00469170; // __thiscall const void*(VMCSEngine*)
static constexpr uintptr_t kAddrIsSelEmpty       = 0x004AEC60; // __thiscall uint8_t(SelectionMgr*)
static constexpr uintptr_t kAddrGetNodeDispName  = 0x00584A10; // __thiscall const msvc8_str*(ObjectNode*)
static constexpr uintptr_t kAddrRtDynamicCast    = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)
static constexpr uintptr_t kAddrExeNew           = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kAddrExeDelete        = 0x006A5C5C; // __cdecl void(void*)

// CharacterData XML clone & registration (verified in 0x004E3DE0 & 0x004FB710)
static constexpr uintptr_t kAddrCharDataCtor     = 0x005A9110; // __thiscall void*(void*) [RET 0]
static constexpr uintptr_t kAddrCharUpdateTms    = 0x005A1070; // __thiscall void(void* ch, uint32_t refFrame) [RET 4]
static constexpr uintptr_t kAddrWorldAddChar     = 0x0059B4B0; // __thiscall void(void* world, void* ch) [RET 4]
static constexpr uintptr_t kAddrWorldRegNode     = 0x0059A8D0; // __thiscall void(void* world, const void* nameStr, void* objNode) [RET 8]
static constexpr uintptr_t kAddrCharSetWorld     = 0x0059DBA0; // __thiscall void(void* ch, void* world) [RET 4]
static constexpr uintptr_t kAddrSceneInsCharMap  = 0x004796D0; // __thiscall void*(void* charMap, msvc8_str byVal, void* ch) [RET 0x20]
static constexpr uintptr_t kAddrPoseDataCtor     = 0x005B0CA0; // __thiscall void*(void*) [RET 0]
static constexpr uintptr_t kAddrSceneInsPoseMap  = 0x00479990; // __thiscall void*(void* poseMap, msvc8_str byVal, void* pose) [RET 0x20]
static constexpr uintptr_t kAddrSceneFindPoseMap = 0x004FB660; // __thiscall void*(void* poseMap, msvc8_str byVal) [RET 0x1C]
static constexpr uintptr_t kAddrPoseDataClear    = 0x005B0780; // __thiscall void(void* pose) [RET 0]
static constexpr uintptr_t kAddrCharApplyPose    = 0x005A17D0; // __thiscall void(void* ch, void* pose, void* fb) [RET 8]
static constexpr uintptr_t kAddrWorldSetState    = 0x0059C770; // __thiscall void(void* world, uint32_t state) [RET 4]
static constexpr uintptr_t kAddrWorldSyncPoses   = 0x0059B5A0; // __thiscall void(void* world) [RET 0]
static constexpr uintptr_t kPtrCurrentFb         = 0x00B40640; // void* g_currentFrameBuffer
// PersistMgr::addCharacterFromFile(const std::vector<std::string>* paths, void* elcIO) -> CharacterData*
static constexpr uintptr_t kAddrAddCharFromFile  = 0x004FB710; // __thiscall void*(PersistMgr*, const void*, void*) [RET 8]
// ElcIO::setCharacterData(CharacterData* ch) (verified in PersistMgr::saveCharacter 0x004FCB3F)
static constexpr uintptr_t kAddrElcIOSetChar     = 0x00559180; // __thiscall void(void* elcIO, void* charData) [RET 4]
// FrameBufferStateGuard & bind-pose reset (verified in AnimationEvent::cloneChar 0x004E3E15..0x004E3EFD)
static constexpr uintptr_t kAddrFbGuardSave      = 0x00466F00; // __thiscall void(void* stateBuf, void* fbPtr) [RET 4]
static constexpr uintptr_t kAddrFbResetBindPose  = 0x00662120; // __thiscall void(void* fbPtr) [RET 0]
static constexpr uintptr_t kAddrFbSeekFrame      = 0x00661F70; // __thiscall void(void* fbPtr, int frameIdx) [RET 4]
static constexpr uintptr_t kAddrFbGuardRestore   = 0x00466910; // __thiscall void(void* guardObj) [RET 0]
// SceneData::addTriggeredEvent(TriggeredEventData* ev)
static constexpr uintptr_t kAddrAddTriggeredEv   = 0x0047D7C0; // __thiscall void(SceneData*, void*) [RET 4]
// SceneData::m_eventMap.insert(name, &ev) (this = sceneData + 0x44)
static constexpr uintptr_t kAddrInsertEventMap   = 0x004797D0; // __thiscall void*(void* map, const void* msvc8Name, void** pEv) [RET 8]
// ObjectNode::setParent(ObjectNode* parent)
static constexpr uintptr_t kAddrObjSetParent     = 0x00587450; // __thiscall void(ObjectNode*, ObjectNode*) [RET 4]
// RuntimeEngine::stopPlaybackAndBgSim() & resumeBgSim()
static constexpr uintptr_t kAddrStopSim          = 0x00472350; // __thiscall void(RuntimeEngine*) [RET]
static constexpr uintptr_t kAddrResumeBgSim      = 0x0046F930; // __thiscall void(RuntimeEngine*) [RET]
static constexpr uintptr_t kPtrBgSimPauseCount   = 0x00AD89B4; // int g_bgSimPauseCount

// AdvXMLParser Document & Parser (verified in FUN_0065cb50 & FUN_0065cce0)
static constexpr uintptr_t kAddrXmlDocCtor       = 0x006405C0; // __thiscall void*(void* doc, const char* rootTag) [RET 4]
static constexpr uintptr_t kAddrXmlGenCtxCtor    = 0x006408C0; // __thiscall void(void* ctx, void* msvc8Str, const char* indent, int flags) [RET 0x0C]
static constexpr uintptr_t kAddrXmlDocGenXml     = 0x006410D0; // __thiscall void(void* doc, void* ctx) [RET 4]
static constexpr uintptr_t kAddrXmlDocDtor       = 0x0063F750; // __thiscall void(void* doc) [RET]
static constexpr uintptr_t kAddrXmlParserCtor    = 0x00870E10; // __thiscall void*(void* parser) [RET]
static constexpr uintptr_t kAddrXmlParserParse   = 0x008726F0; // __thiscall void*(void* parser, const char* xml, int len) [RET 8]

// The 9 typed TriggeredEventData XML loaders (verified in SceneData::loadFromXml 0x0047f0fa..0x0047f370)
// Signature: __cdecl void(void* eventsXmlEl, void* dstMsvc8Vec, const char* tagName, uint32_t clearFirst)
struct EventLoaderEntry {
    uintptr_t fnAddr;
    uintptr_t tagPtrAddr; // pointer to const char* in endorphin.exe .data
};
static constexpr EventLoaderEntry kEventLoaders[9] = {
    { 0x0047B1E0, 0x00A9F358 },
    { 0x0047B370, 0x00A9EFB8 },
    { 0x0047B500, 0x00A9F240 },
    { 0x0047B6A0, 0x00A9EF28 },
    { 0x0047B830, 0x00A9F314 },
    { 0x0047B9C0, 0x00A9F274 },
    { 0x0047BB50, 0x00A9F218 },
    { 0x0047BCE0, 0x00A9EE2C },
    { 0x0047BE70, 0x00A9ED30 },
};

// msvcp80 std::string IAT slots
static constexpr uintptr_t kIatMsvc8StrCopyCtor  = 0x00924FE0; // __thiscall void*(void*, const void*) [RET 4]
static constexpr uintptr_t kIatMsvc8StrCtorCStr  = 0x00924FE4; // __thiscall void*(void*, const char*) [RET 4]
static constexpr uintptr_t kIatMsvc8StrCStr      = 0x00924FF0; // __thiscall const char*(const void*)
static constexpr uintptr_t kIatMsvc8StrDtor      = 0x00924FF4; // __thiscall void(void*)

// Function pointer typedefs
typedef void*       (__cdecl    *FnGetWorld)();
typedef void*       (__cdecl    *FnExeNew)(size_t);
typedef void        (__cdecl    *FnExeDelete)(void*);
typedef void*       (__cdecl    *FnRtDynCast)(void*, int, void*, void*, int);
typedef void        (__cdecl    *FnLoadEventType)(void* eventsEl, void* dstVec, const char* tagName, uint32_t clearFirst);
typedef void*       (__fastcall *FnThisRetPtr)(void* self, void* edx);
typedef void        (__fastcall *FnThisVoid)(void* self, void* edx);
typedef void        (__fastcall *FnThisPtr)(void* self, void* edx, void* arg);
typedef void        (__fastcall *FnThisU32)(void* self, void* edx, uint32_t arg);
typedef void        (__fastcall *FnThisPtrPtr)(void* self, void* edx, void* arg1, void* arg2);
typedef void        (__fastcall *FnCharSaveXmlStr)(void* self, void* edx, void* msvc8StrOut, uint32_t includeMesh);
typedef void        (__fastcall *FnCharLoadXmlStr)(void* self, void* edx, const char* xmlCStr, uint32_t a, uint32_t b);
typedef uint8_t     (__fastcall *FnThisRetU8)(void* self, void* edx);
typedef const void* (__fastcall *FnThisRetConstPtr)(void* self, void* edx);
typedef void*       (__fastcall *FnGetElcIO)(void* sceneData, void* edx, const void* extStr);
typedef void        (__fastcall *FnSaveCharacter)(void* persistMgr, void* edx, const void* pathStr, void* elcIO, uint32_t charIdx);
typedef void*       (__fastcall *FnAddCharFromFile)(void* persistMgr, void* edx, const void* pathsVec, void* elcIO);
typedef void*       (__fastcall *FnXmlDocCtor)(void* doc, void* edx, const char* rootTag);
typedef void*       (__fastcall *FnInsertEventMap)(void* mapObj, void* edx, const void* nameStr, void** pEv);
typedef void        (__fastcall *FnXmlDocGenerate)(void* doc, void* edx, void* msvc8Str, const char* indent, int flags);
typedef void*       (__fastcall *FnXmlParserParse)(void* parser, void* edx, const char* xml, int len);
typedef void        (__fastcall *FnScalarDtor)(void* obj, void* edx, uint32_t flags);
typedef void*       (__fastcall *FnMsvc8Ctor)(void* self, void* edx, const char* s);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* self, void* edx);
typedef void        (__fastcall *FnMsvc8Dtor)(void* self, void* edx);

struct Msvc8Str {
    alignas(8) uint8_t buf[64];
    bool alive = false;

    explicit Msvc8Str(const char* s = "") {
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
    const char* c_str() const {
        if (!alive) return "";
        auto fn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        const char* s = fn ? fn(buf, nullptr) : nullptr;
        return s ? s : "";
    }
    Msvc8Str(const Msvc8Str&) = delete;
    Msvc8Str& operator=(const Msvc8Str&) = delete;
};

struct Msvc8VecRaw {
    uint32_t aux;
    void**   first;
    void**   last;
    void**   end;
};

struct ClipboardStats {
    volatile LONG copiesOk = 0;
    volatile LONG pastesOk = 0;
    volatile LONG lastEventsCopied = 0;
    volatile LONG lastEventsPasted = 0;
};
static ClipboardStats g_stats;
static bool g_busy = false;

static std::string getClipboardDir() {
    char tmp[MAX_PATH * 2] = {};
    DWORD n = GetTempPathA(static_cast<DWORD>(sizeof(tmp)), tmp);
    std::string dir = (n > 0) ? std::string(tmp, n) : std::string(".\\");
    if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') dir.push_back('\\');
    dir += "ReEndo";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir;
}

static std::string getClipboardCharXmlPath(){ return getClipboardDir() + "\\char_clipboard.xml"; }
static std::string getClipboardPoseXmlPath(){ return getClipboardDir() + "\\char_clipboard_pose.xml"; }
static std::string getClipboardElcPath()    { return getClipboardDir() + "\\char_clipboard.elc"; }
static std::string getClipboardEventsPath() { return getClipboardDir() + "\\char_clipboard_events.xml"; }
static std::string getClipboardMetaPath()   { return getClipboardDir() + "\\char_clipboard_meta.ini"; }

static bool fileExistsNonEmptyA(const std::string& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    return (fad.nFileSizeHigh != 0 || fad.nFileSizeLow != 0);
}

static bool hasClipboardData() {
    return fileExistsNonEmptyA(getClipboardCharXmlPath()) || fileExistsNonEmptyA(getClipboardElcPath());
}

static bool writeAllTextFileA(const std::string& path, const std::string& data) {
    FILE* fp = nullptr;
    if (fopen_s(&fp, path.c_str(), "wb") != 0 || !fp) return false;
    bool ok = data.empty() || (fwrite(data.data(), 1, data.size(), fp) == data.size());
    fclose(fp);
    return ok;
}

static bool readAllTextFileA(const std::string& path, std::string& out) {
    out.clear();
    FILE* fp = nullptr;
    if (fopen_s(&fp, path.c_str(), "rb") != 0 || !fp) return false;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz > 0 && sz < 64 * 1024 * 1024) {
        out.resize(static_cast<size_t>(sz));
        size_t got = fread(&out[0], 1, static_cast<size_t>(sz), fp);
        out.resize(got);
    }
    fclose(fp);
    return true;
}

static inline void* getVmcs() {
    return *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
}

static inline bool isAnySimRunning() {
    void* eng = getVmcs();
    if (!eng) return false;
    void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x14);
    if (!rt) return false;
    return (reinterpret_cast<const uint8_t*>(rt)[0x150] != 0);
}

struct SceneCharEntry {
    void*    charPtr;
    uint32_t worldIdx;
};

static bool nodeSubtreeContains(void* root, void* target, int depth) {
    if (!root || !target || depth > 12) return false;
    if (root == target) return true;
    const uint8_t* nb = reinterpret_cast<const uint8_t*>(root);
    void* const* begin = *reinterpret_cast<void* const* const*>(nb + 0x80);
    void* const* end   = *reinterpret_cast<void* const* const*>(nb + 0x84);
    if (!begin || !end || end <= begin) return false;
    size_t count = static_cast<size_t>(end - begin);
    if (count > 50000) return false;
    for (size_t i = 0; i < count; ++i) {
        if (begin[i] && nodeSubtreeContains(begin[i], target, depth + 1)) return true;
    }
    return false;
}

static size_t sehCollectSceneCharacters(SceneCharEntry* outBuf, size_t maxOut) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return 0;
        const uint8_t* wb = reinterpret_cast<const uint8_t*>(world);
        void* const* cBeg = *reinterpret_cast<void* const* const*>(wb + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(wb + 0x84);
        void* const* wBeg = *reinterpret_cast<void* const* const*>(wb + 0x23C);
        void* const* wEnd = *reinterpret_cast<void* const* const*>(wb + 0x240);
        if (!cBeg || !cEnd || cEnd <= cBeg) return 0;

        size_t cTotal = static_cast<size_t>(cEnd - cBeg);
        if (cTotal > 1024) cTotal = 1024;
        size_t wTotal = (wBeg && wEnd > wBeg) ? static_cast<size_t>(wEnd - wBeg) : 0;
        if (wTotal > 256) wTotal = 256;

        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        size_t found = 0;
        for (size_t i = 0; i < cTotal; ++i) {
            if (!cBeg[i]) continue;
            void* ch = dynCast(cBeg[i], 0,
                               reinterpret_cast<void*>(kRttiObjectNode),
                               reinterpret_cast<void*>(kRttiCharacterData), 0);
            if (!ch) continue;
            uint32_t worldIdx = 0;
            for (size_t wi = 0; wi < wTotal; ++wi) {
                if (wBeg[wi] == ch || wBeg[wi] == cBeg[i]) {
                    worldIdx = static_cast<uint32_t>(wi);
                    break;
                }
            }
            if (outBuf && found < maxOut) {
                outBuf[found] = { ch, worldIdx };
            }
            found++;
        }
        return found;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static int sehResolveTargetCharacter(const SceneCharEntry* chars, size_t charCount,
                                     void** outChar, uint32_t* outWorldIdx) {
    if (!chars || charCount == 0) return 0;
    if (charCount == 1) {
        *outChar     = chars[0].charPtr;
        *outWorldIdx = chars[0].worldIdx;
        return 1;
    }
    __try {
        void* vmcs = getVmcs();
        if (!vmcs) return 2;
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
        if (!selMgr) return 2;
        if (reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) == 0) {
            const uint8_t* selVec = reinterpret_cast<const uint8_t*>(
                reinterpret_cast<FnThisRetConstPtr>(kAddrGetSelList)(vmcs, nullptr));
            if (selVec) {
                void* const* sBeg = *reinterpret_cast<void* const* const*>(selVec + 4);
                void* const* sEnd = *reinterpret_cast<void* const* const*>(selVec + 8);
                if (sBeg && sEnd && sEnd > sBeg) {
                    size_t sCnt = static_cast<size_t>(sEnd - sBeg);
                    if (sCnt > 1024) sCnt = 1024;
                    for (size_t si = 0; si < sCnt; ++si) {
                        void* selItem = sBeg[si];
                        if (!selItem) continue;
                        for (size_t ci = 0; ci < charCount; ++ci) {
                            if (chars[ci].charPtr == selItem ||
                                nodeSubtreeContains(chars[ci].charPtr, selItem, 0)) {
                                *outChar     = chars[ci].charPtr;
                                *outWorldIdx = chars[ci].worldIdx;
                                return 1;
                            }
                        }
                    }
                }
            }
        }
        return 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 2;
    }
}

static bool sehGetNodeDisplayNameSafe(void* node, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    __try {
        if (!node) return false;
        const void* strObj = reinterpret_cast<FnThisRetPtr>(kAddrGetNodeDispName)(node, nullptr);
        if (!strObj) return false;
        auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        const char* s = cstrFn ? cstrFn(strObj, nullptr) : nullptr;
        if (!s || reinterpret_cast<uintptr_t>(s) < 0x10000u) return false;
        size_t i = 0;
        while (i + 1 < outCap && s[i] != '\0') { outBuf[i] = s[i]; ++i; }
        outBuf[i] = '\0';
        return (i > 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

// CharacterData's ObjectNode subobject is at charPtr + 4
static bool sehGetCharDisplayNameSafe(void* charPtr, char* outBuf, size_t outCap) {
    if (!charPtr) {
        if (outBuf && outCap > 0) outBuf[0] = '\0';
        return false;
    }
    return sehGetNodeDisplayNameSafe(reinterpret_cast<uint8_t*>(charPtr) + 4, outBuf, outCap);
}

// Get internal ObjectNode name via (charPtr + 4)->vftable[0x24 / 4]()
static bool sehGetCharInternalNameSafe(void* charPtr, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    __try {
        if (!charPtr) return false;
        void* nodeBase = reinterpret_cast<uint8_t*>(charPtr) + 4;
        void** vtbl = *reinterpret_cast<void***>(nodeBase);
        if (!vtbl || !vtbl[0x24 / 4]) return false;
        const void* strObj = reinterpret_cast<FnThisRetPtr>(vtbl[0x24 / 4])(nodeBase, nullptr);
        if (!strObj) return false;
        auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        const char* s = cstrFn ? cstrFn(strObj, nullptr) : nullptr;
        if (!s || reinterpret_cast<uintptr_t>(s) < 0x10000u) return false;
        size_t i = 0;
        while (i + 1 < outCap && s[i] != '\0') { outBuf[i] = s[i]; ++i; }
        outBuf[i] = '\0';
        return (i > 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

// Save the exact `targetChar` directly via elcIO (bypasses PersistMgr::saveCharacter's
// viewport-selection override and avoids clobbering targetChar + 0x490 with the temp path).
// Lossless CharacterData XML serialization (matches Endorphin's internal cloner at 0x004E3DE0):
// resets FrameBuffer to bind pose (frame 0), serializes full CharacterData XML (preserving
// T-pose rest orientations, joint limits, masses, scaleFactor, ExpressionManager, meshes),
// then restores FrameBuffer state.
static bool sehSerializeCharacterToXml(void* targetChar, void* outMsvc8Str) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs || !targetChar || !outMsvc8Str) return false;
        void** chVtbl = *reinterpret_cast<void***>(targetChar);
        if (!chVtbl || !chVtbl[0x10 / 4]) return false;

        uint8_t* rt = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        int* pPauseCnt = reinterpret_cast<int*>(kPtrBgSimPauseCount);
        if (rt) {
            if (*pPauseCnt == 0) {
                rt[0x153] = 1;
                reinterpret_cast<FnThisVoid>(kAddrStopSim)(rt, nullptr);
            }
            (*pPauseCnt)++;
        }

        void* fbPtr = reinterpret_cast<uint8_t*>(world) + 0x168;
        struct alignas(8) FbGuard {
            void*   fb;
            uint8_t state[0x80];
        } guard = {};
        guard.fb = fbPtr;
        reinterpret_cast<FnThisPtr>(kAddrFbGuardSave)(guard.state, nullptr, fbPtr);
        reinterpret_cast<FnThisVoid>(kAddrFbResetBindPose)(fbPtr, nullptr);

        reinterpret_cast<FnCharSaveXmlStr>(chVtbl[0x10 / 4])(targetChar, nullptr, outMsvc8Str, 1);

        reinterpret_cast<FnThisVoid>(kAddrFbGuardRestore)(&guard, nullptr);

        if (rt) {
            (*pPauseCnt)--;
            if (*pPauseCnt <= 0) {
                *pPauseCnt = 0;
                rt[0x153] = 0;
                reinterpret_cast<FnThisVoid>(kAddrResumeBgSim)(rt, nullptr);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static __declspec(noinline) void callMapInsertByValStr(
    void* mapObj, uintptr_t fnAddr, const void* msvc8StrPtr, void* valuePtr) {
    void* copyCtor = *reinterpret_cast<void* const*>(kIatMsvc8StrCopyCtor);
    __asm {
        push valuePtr
        sub  esp, 0x1C
        mov  ecx, esp
        push msvc8StrPtr
        call copyCtor
        mov  ecx, mapObj
        mov  eax, fnAddr
        call eax
    }
}

static __declspec(noinline) void* callMapLookupByValStr(
    void* mapObj, uintptr_t fnAddr, const void* msvc8StrPtr) {
    void* copyCtor = *reinterpret_cast<void* const*>(kIatMsvc8StrCopyCtor);
    void* result = nullptr;
    __asm {
        sub  esp, 0x1C
        mov  ecx, esp
        push msvc8StrPtr
        call copyCtor
        mov  ecx, mapObj
        mov  eax, fnAddr
        call eax
        mov  result, eax
    }
    return result;
}

static bool sehSerializeCharacterPoseToXml(void* targetChar, void* outPoseXmlMsvc8Str) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world || !targetChar || !outPoseXmlMsvc8Str) return false;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return false;
        void* nodeBase = reinterpret_cast<uint8_t*>(targetChar) + 4;
        void** nodeVtbl = *reinterpret_cast<void***>(nodeBase);
        if (!nodeVtbl || !nodeVtbl[0x24 / 4]) return false;
        const void* intrNameStr = reinterpret_cast<FnThisRetPtr>(nodeVtbl[0x24 / 4])(nodeBase, nullptr);
        if (!intrNameStr) return false;
        void* poseData = callMapLookupByValStr(
            reinterpret_cast<uint8_t*>(sceneData) + 0x524, kAddrSceneFindPoseMap, intrNameStr);
        if (!poseData) return false;
        void** poseVtbl = *reinterpret_cast<void***>(poseData);
        if (!poseVtbl || !poseVtbl[0x10 / 4]) return false;
        reinterpret_cast<FnCharSaveXmlStr>(poseVtbl[0x10 / 4])(poseData, nullptr, outPoseXmlMsvc8Str, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Deserialize a CharacterData directly from lossless XML and register it in World & SceneData
// (matching PersistMgr::addCharacterFromFile 0x004FB93B..0x004FBA48).
static void* sehAddCharacterFromXml(const char* xmlCStr,
                                    const char* poseXmlCStr,
                                    const void* uniqueInternalNameMsvc8,
                                    const void* uniqueDisplayNameMsvc8) {
    if (!xmlCStr || !xmlCStr[0] || !uniqueInternalNameMsvc8 || !uniqueDisplayNameMsvc8) return nullptr;
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs) return nullptr;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        void* persistMgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (!sceneData || !persistMgr) return nullptr;

        uint8_t* rt = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        int* pPauseCnt = reinterpret_cast<int*>(kPtrBgSimPauseCount);
        if (rt) {
            if (*pPauseCnt == 0) {
                rt[0x153] = 1;
                reinterpret_cast<FnThisVoid>(kAddrStopSim)(rt, nullptr);
            }
            (*pPauseCnt)++;
        }

        // Drop World to state 2 (pre-frame-1 bind pose) BEFORE inserting newChar & poseData,
        // so World::setState(2) captures existing characters' poses first and cannot overwrite
        // our new character's PoseData; then setState(targetState) runs World::resetToFrame0
        // (0x00599C40), keeping Frame 0 as pure T-pose bind pose and applying PoseData onto Frame 1!
        uint32_t prevWorldState = *reinterpret_cast<const uint32_t*>(
            reinterpret_cast<const uint8_t*>(world) + 0xF4);
        uint32_t targetWorldState = (prevWorldState >= 3 && prevWorldState <= 6) ? prevWorldState : 6;
        reinterpret_cast<FnThisU32>(kAddrWorldSetState)(world, nullptr, 2);

        void* newChar = reinterpret_cast<FnExeNew>(kAddrExeNew)(0x65C);
        if (newChar) {
            reinterpret_cast<FnThisRetPtr>(kAddrCharDataCtor)(newChar, nullptr);
            void** chVtbl = *reinterpret_cast<void***>(newChar);
            if (chVtbl && chVtbl[0x08 / 4]) {
                reinterpret_cast<FnCharLoadXmlStr>(chVtbl[0x08 / 4])(newChar, nullptr, xmlCStr, 0, 0);
            }

            // Assign unique internal & display names BEFORE registering in World/SceneData
            void* nodeBase = reinterpret_cast<uint8_t*>(newChar) + 4;
            void** nodeVtbl = *reinterpret_cast<void***>(nodeBase);
            if (nodeVtbl && nodeVtbl[0x5C / 4]) {
                reinterpret_cast<FnThisPtr>(nodeVtbl[0x5C / 4])(
                    nodeBase, nullptr, const_cast<void*>(uniqueInternalNameMsvc8));
            }
            if (nodeVtbl && nodeVtbl[0x60 / 4]) {
                reinterpret_cast<FnThisPtr>(nodeVtbl[0x60 / 4])(
                    nodeBase, nullptr, const_cast<void*>(uniqueDisplayNameMsvc8));
            }
            reinterpret_cast<FnThisU32>(kAddrCharUpdateTms)(newChar, nullptr, 2);

            // Register in World & SceneData (exact sequence from 0x004FB93B..0x004FBA48)
            reinterpret_cast<FnThisPtr>(kAddrWorldAddChar)(world, nullptr, newChar);
            const void* actualNameStr = (nodeVtbl && nodeVtbl[0x24 / 4])
                ? reinterpret_cast<FnThisRetPtr>(nodeVtbl[0x24 / 4])(nodeBase, nullptr)
                : uniqueInternalNameMsvc8;
            reinterpret_cast<FnThisPtrPtr>(kAddrWorldRegNode)(
                world, nullptr, const_cast<void*>(actualNameStr), nodeBase);
            reinterpret_cast<FnThisPtr>(kAddrCharSetWorld)(newChar, nullptr, world);

            callMapInsertByValStr(reinterpret_cast<uint8_t*>(sceneData) + 0x18,
                                  kAddrSceneInsCharMap, actualNameStr, newChar);

            void* poseData = reinterpret_cast<FnExeNew>(kAddrExeNew)(0x84);
            bool loadedPose = false;
            if (poseData) {
                reinterpret_cast<FnThisRetPtr>(kAddrPoseDataCtor)(poseData, nullptr);
                if (poseXmlCStr && poseXmlCStr[0]) {
                    void** poseVtbl = *reinterpret_cast<void***>(poseData);
                    if (poseVtbl && poseVtbl[0x08 / 4]) {
                        reinterpret_cast<FnCharLoadXmlStr>(poseVtbl[0x08 / 4])(poseData, nullptr, poseXmlCStr, 0, 0);
                        loadedPose = true;
                    }
                }
            }
            callMapInsertByValStr(reinterpret_cast<uint8_t*>(sceneData) + 0x524,
                                  kAddrSceneInsPoseMap, actualNameStr, poseData);
            if (poseData && !loadedPose) {
                reinterpret_cast<FnThisVoid>(kAddrPoseDataClear)(poseData, nullptr);
            }

            void** pVtbl = *reinterpret_cast<void***>(persistMgr);
            if (pVtbl && pVtbl[0xAC / 4]) {
                reinterpret_cast<FnThisVoid>(pVtbl[0xAC / 4])(persistMgr, nullptr);
            }
            if (pVtbl && pVtbl[0x64 / 4]) {
                reinterpret_cast<FnThisVoid>(pVtbl[0x64 / 4])(persistMgr, nullptr);
            }
            // Transition World from state 2 -> targetWorldState (calls FUN_00599C40):
            // preserves Frame 0 bind pose (T-pose) and applies PoseData onto Frame 1!
            reinterpret_cast<FnThisU32>(kAddrWorldSetState)(world, nullptr, targetWorldState);
        }

        if (rt) {
            (*pPauseCnt)--;
            if (*pPauseCnt <= 0) {
                *pPauseCnt = 0;
                rt[0x153] = 0;
                reinterpret_cast<FnThisVoid>(kAddrResumeBgSim)(rt, nullptr);
            }
        }
        return newChar;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool sehSaveExactCharacterToElc(const void* msvc8PathBuf, void* targetChar) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs || !msvc8PathBuf || !targetChar) return false;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return false;
        void* elcIO = reinterpret_cast<FnGetElcIO>(kAddrGetElcIO)(
            sceneData, nullptr, reinterpret_cast<const void*>(kPtrElcExtStr));
        if (!elcIO) return false;
        void** ioVtbl = *reinterpret_cast<void***>(elcIO);
        if (!ioVtbl || !ioVtbl[0x34 / 4]) return false;

        uint8_t* rt = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        int* pPauseCnt = reinterpret_cast<int*>(kPtrBgSimPauseCount);
        if (rt) {
            if (*pPauseCnt == 0) {
                rt[0x153] = 1;
                reinterpret_cast<FnThisVoid>(kAddrStopSim)(rt, nullptr);
            }
            (*pPauseCnt)++;
        }

        // Save current FrameBuffer cursor and reset to bind pose (frame 0) before exporting,
        // matching Endorphin's internal character cloner (0x004E3E15..0x004E3EFD), so a
        // mid-simulation/animated pose is never baked into the exported .elc joint rest angles.
        void* fbPtr = reinterpret_cast<uint8_t*>(world) + 0x168;
        struct alignas(8) FbGuard {
            void*   fb;
            uint8_t state[0x80];
        } guard = {};
        guard.fb = fbPtr;
        reinterpret_cast<FnThisPtr>(kAddrFbGuardSave)(guard.state, nullptr, fbPtr);
        reinterpret_cast<FnThisVoid>(kAddrFbResetBindPose)(fbPtr, nullptr);

        reinterpret_cast<FnThisPtr>(kAddrElcIOSetChar)(elcIO, nullptr, targetChar);
        *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(elcIO) + 0x420) = fbPtr;
        reinterpret_cast<FnThisPtr>(ioVtbl[0x34 / 4])(elcIO, nullptr, const_cast<void*>(msvc8PathBuf));

        reinterpret_cast<FnThisVoid>(kAddrFbGuardRestore)(&guard, nullptr);

        if (rt) {
            (*pPauseCnt)--;
            if (*pPauseCnt <= 0) {
                *pPauseCnt = 0;
                rt[0x153] = 0;
                reinterpret_cast<FnThisVoid>(kAddrResumeBgSim)(rt, nullptr);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Serialize all TriggeredEventData belonging to `targetChar` into an XML string using AdvXMLParser::Document
static bool sehSerializeCharacterEvents(void* targetChar, void* outMsvc8Str, int* outCount) {
    if (outCount) *outCount = 0;
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world || !targetChar || !outMsvc8Str) return false;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return false;

        const uint8_t* sd = reinterpret_cast<const uint8_t*>(sceneData);
        void* const* evBeg = *reinterpret_cast<void* const* const*>(sd + 0x34);
        void* const* evEnd = *reinterpret_cast<void* const* const*>(sd + 0x38);

        alignas(8) uint8_t docBuf[0x120];
        memset(docBuf, 0, sizeof(docBuf));
        reinterpret_cast<FnXmlDocCtor>(kAddrXmlDocCtor)(docBuf, nullptr, "Events");

        void* rootEl = *reinterpret_cast<void* const*>(docBuf + 0x78);
        int count = 0;
        if (rootEl && evBeg && evEnd && evEnd > evBeg) {
            size_t total = static_cast<size_t>(evEnd - evBeg);
            if (total > 65536) total = 65536;
            for (size_t i = 0; i < total; ++i) {
                void* ev = evBeg[i];
                if (!ev) continue;
                void* ownerChar = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(ev) + 0x168);
                if (ownerChar != targetChar) continue;
                void** evVtbl = *reinterpret_cast<void***>(ev);
                if (evVtbl && evVtbl[0xEC / 4]) {
                    reinterpret_cast<FnThisPtr>(evVtbl[0xEC / 4])(ev, nullptr, rootEl);
                    count++;
                }
            }
        }

        if (count > 0) {
            alignas(8) uint8_t ctxBuf[0x20];
            memset(ctxBuf, 0, sizeof(ctxBuf));
            reinterpret_cast<FnXmlDocGenerate>(kAddrXmlGenCtxCtor)(ctxBuf, nullptr, outMsvc8Str, "\t", 2);
            reinterpret_cast<FnThisPtr>(kAddrXmlDocGenXml)(docBuf, nullptr, ctxBuf);
        }
        reinterpret_cast<FnThisVoid>(kAddrXmlDocDtor)(docBuf, nullptr);
        if (outCount) *outCount = count;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Leaf SEH helper: snapshot TriggeredEventData* pointers from SceneData+0x34..0x38
static size_t sehSnapshotSceneEventPtrs(void** outPtrs, size_t maxOut) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        if (!world) return 0;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return 0;
        const uint8_t* sd = reinterpret_cast<const uint8_t*>(sceneData);
        void* const* evBeg = *reinterpret_cast<void* const* const*>(sd + 0x34);
        void* const* evEnd = *reinterpret_cast<void* const* const*>(sd + 0x38);
        if (!evBeg || !evEnd || evEnd <= evBeg) return 0;
        size_t total = static_cast<size_t>(evEnd - evBeg);
        if (total > maxOut) total = maxOut;
        for (size_t i = 0; i < total; ++i) {
            outPtrs[i] = evBeg[i];
        }
        return total;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Collect existing TriggeredEventData names in SceneData for deduplication
static void collectExistingEventNames(std::unordered_set<std::string>& outNames) {
    std::vector<void*> ptrs(4096, nullptr);
    size_t cnt = sehSnapshotSceneEventPtrs(ptrs.data(), ptrs.size());
    char tmpBuf[256];
    for (size_t i = 0; i < cnt; ++i) {
        if (ptrs[i] && sehGetNodeDisplayNameSafe(ptrs[i], tmpBuf, sizeof(tmpBuf))) {
            outNames.insert(tmpBuf);
        }
    }
}

// Load copied .elc into the active scene via PersistMgr::addCharacterFromFile (0x004FB710)
static void* sehAddCharacterFromFile(const void* msvc8PathBuf) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs || !msvc8PathBuf) return nullptr;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return nullptr;
        void* elcIO = reinterpret_cast<FnGetElcIO>(kAddrGetElcIO)(
            sceneData, nullptr, reinterpret_cast<const void*>(kPtrElcExtStr));
        if (!elcIO) return nullptr;
        void* persistMgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (!persistMgr) return nullptr;

        // MSVC8 std::vector<std::string> pointing at our single 0x1C-byte msvc8 std::string
        struct SingleStrVec {
            uint32_t aux;
            const uint8_t* first;
            const uint8_t* last;
            const uint8_t* end;
        };
        const uint8_t* p = reinterpret_cast<const uint8_t*>(msvc8PathBuf);
        SingleStrVec vec = { 0, p, p + 0x1C, p + 0x1C };
        return reinterpret_cast<FnAddCharFromFile>(kAddrAddCharFromFile)(persistMgr, nullptr, &vec, elcIO);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Parse <Events> XML, bind every loaded TriggeredEventData to `newChar`, and add to SceneData
static int sehLoadAndAttachEvents(const char* xmlData, int xmlLen, void* newChar, const void* newCharNameMsvc8) {
    if (!xmlData || xmlLen <= 0 || !newChar || !newCharNameMsvc8) return 0;
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs) return 0;
        void* sceneData = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!sceneData) return 0;

        // Properly pause background simulation (matching PersistMgr::importFile 0x004FC280)
        uint8_t* rt = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        int* pPauseCnt = reinterpret_cast<int*>(kPtrBgSimPauseCount);
        if (rt) {
            if (*pPauseCnt == 0) {
                rt[0x153] = 1;
                reinterpret_cast<FnThisVoid>(kAddrStopSim)(rt, nullptr);
            }
            (*pPauseCnt)++;
        }

        alignas(8) uint8_t parserBuf[0x80];
        memset(parserBuf, 0, sizeof(parserBuf));
        reinterpret_cast<FnThisVoid>(kAddrXmlParserCtor)(parserBuf, nullptr);
        void* doc = reinterpret_cast<FnXmlParserParse>(kAddrXmlParserParse)(parserBuf, nullptr, xmlData, xmlLen);
        int pasted = 0;
        if (doc) {
            void* rootEl = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(doc) + 0x78);
            if (rootEl) {
                Msvc8VecRaw tempVec = { 0, nullptr, nullptr, nullptr };
                for (int i = 0; i < 9; ++i) {
                    const char* tagName = *reinterpret_cast<const char* const*>(kEventLoaders[i].tagPtrAddr);
                    if (!tagName) continue;
                    reinterpret_cast<FnLoadEventType>(kEventLoaders[i].fnAddr)(rootEl, &tempVec, tagName, 0);
                }

                if (tempVec.first && tempVec.last && tempVec.last > tempVec.first) {
                    size_t cnt = static_cast<size_t>(tempVec.last - tempVec.first);
                    if (cnt > 65536) cnt = 65536;
                    void* eventsParentNode = reinterpret_cast<uint8_t*>(sceneData) + 0x5C;
                    void* eventMapObj      = reinterpret_cast<uint8_t*>(sceneData) + 0x40;
                    for (size_t i = 0; i < cnt; ++i) {
                        void* ev = tempVec.first[i];
                        if (!ev) continue;
                        reinterpret_cast<FnThisPtr>(kAddrObjSetParent)(ev, nullptr, eventsParentNode);
                        void** evVtbl = *reinterpret_cast<void***>(ev);
                        if (evVtbl) {
                            void* boundChar = *reinterpret_cast<void* const*>(
                                reinterpret_cast<const uint8_t*>(ev) + 0x168);
                            if (boundChar != newChar) {
                                if (evVtbl[0x148 / 4]) {
                                    reinterpret_cast<FnThisPtr>(evVtbl[0x148 / 4])(ev, nullptr, newChar);
                                }
                                if (evVtbl[0x144 / 4]) {
                                    reinterpret_cast<FnThisPtr>(evVtbl[0x144 / 4])(
                                        ev, nullptr, const_cast<void*>(newCharNameMsvc8));
                                }
                            }
                            // Register event in SceneData's event name map (matching SceneData::loadFromXml)
                            if (evVtbl[0x24 / 4]) {
                                const void* evNameStr = reinterpret_cast<FnThisRetPtr>(evVtbl[0x24 / 4])(ev, nullptr);
                                if (evNameStr) {
                                    void* evCopy = ev;
                                    __try {
                                        reinterpret_cast<FnInsertEventMap>(kAddrInsertEventMap)(
                                            eventMapObj, nullptr, evNameStr, &evCopy);
                                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                                    }
                                }
                            }
                        }
                        reinterpret_cast<FnThisPtr>(kAddrAddTriggeredEv)(sceneData, nullptr, ev);
                        pasted++;
                    }
                }
                if (tempVec.first) {
                    reinterpret_cast<FnExeDelete>(kAddrExeDelete)(tempVec.first);
                }
            }

            // Delete AdvXMLParser::Document
            void** docVtbl = *reinterpret_cast<void***>(doc);
            if (docVtbl && docVtbl[0]) {
                reinterpret_cast<FnScalarDtor>(docVtbl[0])(doc, nullptr, 1);
            }
        }

        // Rebuild runtime & refresh UI / viewport before resuming background sim
        void* persistMgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (persistMgr) {
            void** pVtbl = *reinterpret_cast<void***>(persistMgr);
            if (pVtbl && pVtbl[0x64 / 4]) {
                reinterpret_cast<FnThisVoid>(pVtbl[0x64 / 4])(persistMgr, nullptr);
            }
            if (pVtbl && pVtbl[0xAC / 4]) {
                reinterpret_cast<FnThisVoid>(pVtbl[0xAC / 4])(persistMgr, nullptr);
            }
        }

        if (rt) {
            (*pPauseCnt)--;
            if (*pPauseCnt <= 0) {
                *pPauseCnt = 0;
                rt[0x153] = 0;
                reinterpret_cast<FnThisVoid>(kAddrResumeBgSim)(rt, nullptr);
            }
        }

        return pasted;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// ============================================================================
// Public Commands (called from Character menu in save_character_hook.h)
// ============================================================================
// Copy a specific character directly (used by Timeline Editor right-click menu)
static void copySpecificCharacter(HWND ownerHwnd, void* targetChar, uint32_t charIndex) {
    if (g_busy || !targetChar) return;
    g_busy = true;

    char dispName[256] = {};
    char internalName[256] = {};
    sehGetCharDisplayNameSafe(targetChar, dispName, sizeof(dispName));
    sehGetCharInternalNameSafe(targetChar, internalName, sizeof(internalName));
    if (!internalName[0]) strncpy_s(internalName, dispName, _TRUNCATE);

    std::string charXmlPath = getClipboardCharXmlPath();
    std::string poseXmlPath = getClipboardPoseXmlPath();
    std::string elcPath     = getClipboardElcPath();
    std::string eventsPath  = getClipboardEventsPath();
    std::string metaPath    = getClipboardMetaPath();

    DeleteFileA(charXmlPath.c_str());
    DeleteFileA(poseXmlPath.c_str());
    DeleteFileA(elcPath.c_str());
    DeleteFileA(eventsPath.c_str());

    bool savedChar = false;
    {
        Msvc8Str charXmlStr("");
        if (charXmlStr.alive && sehSerializeCharacterToXml(targetChar, charXmlStr.buf)) {
            const char* xmlTxt = charXmlStr.c_str();
            if (xmlTxt && xmlTxt[0] != '\0') {
                savedChar = writeAllTextFileA(charXmlPath, xmlTxt) && fileExistsNonEmptyA(charXmlPath);
            }
        }
    }
    if (!savedChar) {
        Msvc8Str pathStr(elcPath.c_str());
        if (pathStr.alive) {
            savedChar = sehSaveExactCharacterToElc(pathStr.buf, targetChar) && fileExistsNonEmptyA(elcPath);
        }
    }

    int eventCount = 0;
    if (savedChar) {
        {
            Msvc8Str poseXmlStr("");
            if (poseXmlStr.alive && sehSerializeCharacterPoseToXml(targetChar, poseXmlStr.buf)) {
                const char* pTxt = poseXmlStr.c_str();
                if (pTxt && pTxt[0] != '\0') {
                    writeAllTextFileA(poseXmlPath, pTxt);
                }
            }
        }
        Msvc8Str eventsXmlStr("");
        if (eventsXmlStr.alive && sehSerializeCharacterEvents(targetChar, eventsXmlStr.buf, &eventCount)) {
            if (eventCount > 0) {
                writeAllTextFileA(eventsPath, eventsXmlStr.c_str());
                // Also mirror into timeline-only clipboard so "Paste Timeline Events" works after Copy Character + Timeline
                std::string tlEvPath   = getClipboardDir() + "\\timeline_events.xml";
                std::string tlMetaPath = getClipboardDir() + "\\timeline_meta.ini";
                writeAllTextFileA(tlEvPath, eventsXmlStr.c_str());
                WritePrivateProfileStringA("TimelineClipboard", "InternalName", internalName, tlMetaPath.c_str());
                WritePrivateProfileStringA("TimelineClipboard", "DisplayName",  dispName[0] ? dispName : internalName, tlMetaPath.c_str());
            }
        }
        WritePrivateProfileStringA("Clipboard", "InternalName", internalName, metaPath.c_str());
        WritePrivateProfileStringA("Clipboard", "DisplayName",  dispName[0] ? dispName : internalName, metaPath.c_str());
        char cntBuf[32];
        snprintf(cntBuf, sizeof(cntBuf), "%d", eventCount);
        WritePrivateProfileStringA("Clipboard", "EventCount", cntBuf, metaPath.c_str());

        InterlockedIncrement(&g_stats.copiesOk);
        g_stats.lastEventsCopied = eventCount;
    }

    g_busy = false;

    if (savedChar) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "Copied \"%s\" + %d timeline event(s) to clipboard.\n\n"
                 "Use Paste Character + Timeline in this scene or another scene.",
                 dispName[0] ? dispName : internalName, eventCount);
        MessageBoxA(ownerHwnd, msg, "Copy Character + Timeline", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxA(ownerHwnd, "Failed to copy character to clipboard.",
                    "Copy Character + Timeline", MB_OK | MB_ICONWARNING);
    }
}

static void handleCopyCharacterWithTimeline(HWND ownerHwnd);

static void handleCopyCharacterByDisplayName(HWND ownerHwnd, const char* targetName) {
    if (g_busy || !targetName || !targetName[0]) return;
    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    for (size_t i = 0; i < charCount; ++i) {
        char disp[256] = {};
        char intr[256] = {};
        sehGetCharDisplayNameSafe(chars[i].charPtr, disp, sizeof(disp));
        sehGetCharInternalNameSafe(chars[i].charPtr, intr, sizeof(intr));
        if ((disp[0] && _stricmp(disp, targetName) == 0) ||
            (intr[0] && _stricmp(intr, targetName) == 0)) {
            copySpecificCharacter(ownerHwnd, chars[i].charPtr, chars[i].worldIdx);
            return;
        }
    }
    // Fallback if header name didn't match directly
    handleCopyCharacterWithTimeline(ownerHwnd);
}

static void handleCopyCharacterWithTimeline(HWND ownerHwnd) {
    if (g_busy) return;
    if (!reinterpret_cast<FnGetWorld>(kAddrGetWorld)()) {
        MessageBoxA(ownerHwnd, "No scene is currently loaded.",
                    "Copy Character + Timeline", MB_OK | MB_ICONINFORMATION);
        return;
    }

    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    if (charCount == 0) {
        MessageBoxA(ownerHwnd, "There are no characters in the current scene to copy.",
                    "Copy Character + Timeline", MB_OK | MB_ICONINFORMATION);
        return;
    }

    void* targetChar = nullptr;
    uint32_t charIndex = 0;
    int res = sehResolveTargetCharacter(chars, charCount, &targetChar, &charIndex);
    if (res == 2 && charCount > 1) {
        HMENU hPick = CreatePopupMenu();
        if (hPick) {
            for (size_t i = 0; i < charCount; ++i) {
                char nmBuf[256] = {};
                std::string label = sehGetCharDisplayNameSafe(chars[i].charPtr, nmBuf, sizeof(nmBuf))
                    ? (std::string("Copy \"") + nmBuf + "\" + Timeline")
                    : (std::string("Copy Character ") + std::to_string(i + 1) + " + Timeline");
                AppendMenuA(hPick, MF_STRING, static_cast<UINT_PTR>(i + 1), label.c_str());
            }
            POINT pt = {};
            GetCursorPos(&pt);
            UINT chosen = static_cast<UINT>(TrackPopupMenu(
                hPick, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
                pt.x, pt.y, 0, ownerHwnd, nullptr));
            DestroyMenu(hPick);
            if (chosen == 0 || chosen > charCount) return;
            targetChar = chars[chosen - 1].charPtr;
            charIndex  = chars[chosen - 1].worldIdx;
            res = 1;
        }
    }
    if (res != 1 || !targetChar) return;

    copySpecificCharacter(ownerHwnd, targetChar, charIndex);
}

static void handlePasteCharacterWithTimeline(HWND ownerHwnd) {
    if (g_busy) return;
    if (!reinterpret_cast<FnGetWorld>(kAddrGetWorld)()) {
        MessageBoxA(ownerHwnd, "No scene is currently loaded.",
                    "Paste Character + Timeline", MB_OK | MB_ICONINFORMATION);
        return;
    }

    std::string charXmlPath = getClipboardCharXmlPath();
    std::string poseXmlPath = getClipboardPoseXmlPath();
    std::string elcPath     = getClipboardElcPath();
    std::string eventsPath  = getClipboardEventsPath();
    std::string metaPath    = getClipboardMetaPath();
    bool hasCharXml = fileExistsNonEmptyA(charXmlPath);
    bool hasElc     = fileExistsNonEmptyA(elcPath);
    if (!hasCharXml && !hasElc) {
        MessageBoxA(ownerHwnd, "Character clipboard is empty.\nUse Character -> Copy Character + Timeline first.",
                    "Paste Character + Timeline", MB_OK | MB_ICONINFORMATION);
        return;
    }

    g_busy = true;

    char oldInternalName[256] = {};
    char oldDisplayName[256]  = {};
    GetPrivateProfileStringA("Clipboard", "InternalName", "", oldInternalName, sizeof(oldInternalName), metaPath.c_str());
    GetPrivateProfileStringA("Clipboard", "DisplayName",  "", oldDisplayName,  sizeof(oldDisplayName),  metaPath.c_str());

    // Collect existing event names & character names BEFORE adding new character
    std::unordered_set<std::string> existingEventNames;
    collectExistingEventNames(existingEventNames);

    std::unordered_set<std::string> existingCharIntr;
    std::unordered_set<std::string> existingCharDisp;
    {
        SceneCharEntry existingChars[64];
        size_t nChars = sehCollectSceneCharacters(existingChars, 64);
        for (size_t i = 0; i < nChars; ++i) {
            char b1[256] = {}, b2[256] = {};
            if (sehGetCharInternalNameSafe(existingChars[i].charPtr, b1, sizeof(b1))) existingCharIntr.insert(b1);
            if (sehGetCharDisplayNameSafe(existingChars[i].charPtr, b2, sizeof(b2)))  existingCharDisp.insert(b2);
        }
    }

    void* newChar = nullptr;
    if (hasCharXml) {
        std::string charXml;
        if (readAllTextFileA(charXmlPath, charXml) && !charXml.empty()) {
            // Pick unique internal name (character01, character02, ...)
            std::string uniqIntr;
            for (int n = 1; n < 1000; ++n) {
                char buf[32];
                snprintf(buf, sizeof(buf), "character%02d", n);
                if (existingCharIntr.find(buf) == existingCharIntr.end()) {
                    uniqIntr = buf;
                    break;
                }
            }
            if (uniqIntr.empty()) uniqIntr = "character99";

            // Pick unique display name (keep original if pasting into a fresh scene, else add Copy)
            std::string baseDisp = oldDisplayName[0] ? std::string(oldDisplayName) : std::string("Character");
            std::string uniqDisp = baseDisp;
            if (existingCharDisp.find(uniqDisp) != existingCharDisp.end()) {
                for (int n = 1; n < 1000; ++n) {
                    std::string cand = (n == 1) ? (baseDisp + " Copy") : (baseDisp + " Copy " + std::to_string(n));
                    if (existingCharDisp.find(cand) == existingCharDisp.end()) {
                        uniqDisp = cand;
                        break;
                    }
                }
            }

            std::string poseXml;
            if (fileExistsNonEmptyA(poseXmlPath) && readAllTextFileA(poseXmlPath, poseXml) && !poseXml.empty()) {
                std::unordered_set<std::string> dummyNames;
                poseXml = prepareEventsXmlForPaste(poseXml, oldInternalName, uniqIntr, dummyNames);
            }

            Msvc8Str intrStr(uniqIntr.c_str());
            Msvc8Str dispStr(uniqDisp.c_str());
            if (intrStr.alive && dispStr.alive) {
                newChar = sehAddCharacterFromXml(
                    charXml.c_str(),
                    poseXml.empty() ? nullptr : poseXml.c_str(),
                    intrStr.buf, dispStr.buf);
            }
        }
    }
    if (!newChar && hasElc) {
        Msvc8Str pathStr(elcPath.c_str());
        if (pathStr.alive) {
            newChar = sehAddCharacterFromFile(pathStr.buf);
        }
    }

    int eventsPasted = 0;
    char newInternalName[256] = {};
    char newDisplayName[256]  = {};
    if (newChar) {
        sehGetCharInternalNameSafe(newChar, newInternalName, sizeof(newInternalName));
        sehGetCharDisplayNameSafe(newChar, newDisplayName, sizeof(newDisplayName));

        std::string rawEventsXml;
        if (fileExistsNonEmptyA(eventsPath) && readAllTextFileA(eventsPath, rawEventsXml) && !rawEventsXml.empty()) {
            std::string preparedXml = prepareEventsXmlForPaste(
                rawEventsXml, oldInternalName, newInternalName, existingEventNames);
            Msvc8Str newNameStr(newInternalName);
            if (newNameStr.alive) {
                eventsPasted = sehLoadAndAttachEvents(
                    preparedXml.c_str(), static_cast<int>(preparedXml.size()), newChar, newNameStr.buf);
            }
        }
        InterlockedIncrement(&g_stats.pastesOk);
        g_stats.lastEventsPasted = eventsPasted;
    }

    g_busy = false;

    if (newChar) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "Pasted \"%s\" + %d timeline event(s).",
                 newDisplayName[0] ? newDisplayName : newInternalName, eventsPasted);
        MessageBoxA(ownerHwnd, msg, "Paste Character + Timeline", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxA(ownerHwnd, "Failed to paste character from clipboard.",
                    "Paste Character + Timeline", MB_OK | MB_ICONWARNING);
    }
}

// ============================================================================
// Timeline-Only Copy & Paste (reuses lossless XML serializer + name remapper)
// ============================================================================
static std::string getTimelineClipboardEventsPath() { return getClipboardDir() + "\\timeline_events.xml"; }
static std::string getTimelineClipboardMetaPath()   { return getClipboardDir() + "\\timeline_meta.ini"; }

static bool hasTimelineClipboardData() {
    return fileExistsNonEmptyA(getTimelineClipboardEventsPath()) ||
           fileExistsNonEmptyA(getClipboardEventsPath());
}

static void copySpecificCharacterTimelineOnly(HWND ownerHwnd, void* targetChar) {
    if (g_busy || !targetChar) return;
    g_busy = true;

    char dispName[256]     = {};
    char internalName[256] = {};
    sehGetCharDisplayNameSafe(targetChar, dispName, sizeof(dispName));
    sehGetCharInternalNameSafe(targetChar, internalName, sizeof(internalName));

    int eventCount = 0;
    bool ok = false;
    std::string tlEvPath   = getTimelineClipboardEventsPath();
    std::string tlMetaPath = getTimelineClipboardMetaPath();

    Msvc8Str eventsXmlStr("");
    if (eventsXmlStr.alive && sehSerializeCharacterEvents(targetChar, eventsXmlStr.buf, &eventCount)) {
        if (eventCount > 0) {
            ok = writeAllTextFileA(tlEvPath, eventsXmlStr.c_str()) && fileExistsNonEmptyA(tlEvPath);
            if (ok) {
                WritePrivateProfileStringA("TimelineClipboard", "InternalName", internalName, tlMetaPath.c_str());
                WritePrivateProfileStringA("TimelineClipboard", "DisplayName",  dispName[0] ? dispName : internalName, tlMetaPath.c_str());
                char cntBuf[32];
                snprintf(cntBuf, sizeof(cntBuf), "%d", eventCount);
                WritePrivateProfileStringA("TimelineClipboard", "EventCount", cntBuf, tlMetaPath.c_str());
                g_stats.lastEventsCopied = eventCount;
            }
        }
    }

    g_busy = false;

    const char* label = dispName[0] ? dispName : (internalName[0] ? internalName : "Character");
    if (eventCount == 0) {
        char msg[512];
        snprintf(msg, sizeof(msg), "\"%s\" has no timeline events to copy.", label);
        MessageBoxA(ownerHwnd, msg, "Copy Timeline Events", MB_OK | MB_ICONINFORMATION);
    } else if (ok) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "Copied %d timeline event(s) from \"%s\".\n\n"
                 "Right-click any character in the Timeline Editor (or use Character -> Paste Timeline Events) to paste.",
                 eventCount, label);
        MessageBoxA(ownerHwnd, msg, "Copy Timeline Events", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxA(ownerHwnd, "Failed to copy timeline events.",
                    "Copy Timeline Events", MB_OK | MB_ICONWARNING);
    }
}

static void pasteTimelineOntoSpecificCharacter(HWND ownerHwnd, void* targetChar) {
    if (g_busy || !targetChar) return;

    std::string tlEvPath   = getTimelineClipboardEventsPath();
    std::string tlMetaPath = getTimelineClipboardMetaPath();
    const char* section    = "TimelineClipboard";
    if (!fileExistsNonEmptyA(tlEvPath)) {
        tlEvPath   = getClipboardEventsPath();
        tlMetaPath = getClipboardMetaPath();
        section    = "Clipboard";
    }
    if (!fileExistsNonEmptyA(tlEvPath)) {
        MessageBoxA(ownerHwnd, "Timeline clipboard is empty.\nUse Copy Timeline Events first.",
                    "Paste Timeline Events", MB_OK | MB_ICONINFORMATION);
        return;
    }

    g_busy = true;

    char oldInternalName[256] = {};
    GetPrivateProfileStringA(section, "InternalName", "", oldInternalName, sizeof(oldInternalName), tlMetaPath.c_str());

    char targetInternalName[256] = {};
    char targetDisplayName[256]  = {};
    sehGetCharInternalNameSafe(targetChar, targetInternalName, sizeof(targetInternalName));
    sehGetCharDisplayNameSafe(targetChar,  targetDisplayName,  sizeof(targetDisplayName));

    std::unordered_set<std::string> existingEventNames;
    collectExistingEventNames(existingEventNames);

    int eventsPasted = 0;
    std::string rawEventsXml;
    if (readAllTextFileA(tlEvPath, rawEventsXml) && !rawEventsXml.empty()) {
        std::string preparedXml = prepareEventsXmlForPaste(
            rawEventsXml, oldInternalName, targetInternalName, existingEventNames);
        Msvc8Str targetNameStr(targetInternalName);
        if (targetNameStr.alive) {
            eventsPasted = sehLoadAndAttachEvents(
                preparedXml.c_str(), static_cast<int>(preparedXml.size()), targetChar, targetNameStr.buf);
        }
    }
    if (eventsPasted > 0) {
        g_stats.lastEventsPasted = eventsPasted;
    }

    g_busy = false;

    const char* label = targetDisplayName[0] ? targetDisplayName : (targetInternalName[0] ? targetInternalName : "Character");
    if (eventsPasted > 0) {
        char msg[512];
        snprintf(msg, sizeof(msg), "Pasted %d timeline event(s) onto \"%s\".", eventsPasted, label);
        MessageBoxA(ownerHwnd, msg, "Paste Timeline Events", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxA(ownerHwnd, "No timeline events were pasted.",
                    "Paste Timeline Events", MB_OK | MB_ICONWARNING);
    }
}

static void* pickTargetCharacterInteractive(HWND ownerHwnd, const char* verbPrefix, const char* dlgTitle) {
    if (!reinterpret_cast<FnGetWorld>(kAddrGetWorld)()) {
        MessageBoxA(ownerHwnd, "No scene is currently loaded.", dlgTitle, MB_OK | MB_ICONINFORMATION);
        return nullptr;
    }
    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    if (charCount == 0) {
        MessageBoxA(ownerHwnd, "There are no characters in the current scene.", dlgTitle, MB_OK | MB_ICONINFORMATION);
        return nullptr;
    }
    void* targetChar = nullptr;
    uint32_t charIndex = 0;
    int res = sehResolveTargetCharacter(chars, charCount, &targetChar, &charIndex);
    if (res == 1 && targetChar) return targetChar;
    if (charCount == 1) return chars[0].charPtr;

    HMENU hPick = CreatePopupMenu();
    if (!hPick) return nullptr;
    for (size_t i = 0; i < charCount; ++i) {
        char nmBuf[256] = {};
        std::string label = sehGetCharDisplayNameSafe(chars[i].charPtr, nmBuf, sizeof(nmBuf))
            ? (std::string(verbPrefix) + " \"" + nmBuf + "\"")
            : (std::string(verbPrefix) + " Character " + std::to_string(i + 1));
        AppendMenuA(hPick, MF_STRING, static_cast<UINT_PTR>(i + 1), label.c_str());
    }
    POINT pt = {};
    GetCursorPos(&pt);
    UINT chosen = static_cast<UINT>(TrackPopupMenu(
        hPick, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
        pt.x, pt.y, 0, ownerHwnd, nullptr));
    DestroyMenu(hPick);
    if (chosen == 0 || chosen > charCount) return nullptr;
    return chars[chosen - 1].charPtr;
}

static void handleCopyTimelineOnly(HWND ownerHwnd) {
    if (g_busy) return;
    void* ch = pickTargetCharacterInteractive(ownerHwnd, "Copy Timeline from", "Copy Timeline Events");
    if (ch) copySpecificCharacterTimelineOnly(ownerHwnd, ch);
}

static void handlePasteTimelineOnly(HWND ownerHwnd) {
    if (g_busy) return;
    if (!hasTimelineClipboardData()) {
        MessageBoxA(ownerHwnd, "Timeline clipboard is empty.\nUse Copy Timeline Events first.",
                    "Paste Timeline Events", MB_OK | MB_ICONINFORMATION);
        return;
    }
    void* ch = pickTargetCharacterInteractive(ownerHwnd, "Paste Timeline onto", "Paste Timeline Events");
    if (ch) pasteTimelineOntoSpecificCharacter(ownerHwnd, ch);
}

static void handleCopyTimelineByDisplayName(HWND ownerHwnd, const char* targetName) {
    if (g_busy || !targetName || !targetName[0]) return;
    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    for (size_t i = 0; i < charCount; ++i) {
        char disp[256] = {}, intr[256] = {};
        sehGetCharDisplayNameSafe(chars[i].charPtr, disp, sizeof(disp));
        sehGetCharInternalNameSafe(chars[i].charPtr, intr, sizeof(intr));
        if ((disp[0] && _stricmp(disp, targetName) == 0) ||
            (intr[0] && _stricmp(intr, targetName) == 0)) {
            copySpecificCharacterTimelineOnly(ownerHwnd, chars[i].charPtr);
            return;
        }
    }
    handleCopyTimelineOnly(ownerHwnd);
}

static void handlePasteTimelineByDisplayName(HWND ownerHwnd, const char* targetName) {
    if (g_busy || !targetName || !targetName[0]) return;
    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    for (size_t i = 0; i < charCount; ++i) {
        char disp[256] = {}, intr[256] = {};
        sehGetCharDisplayNameSafe(chars[i].charPtr, disp, sizeof(disp));
        sehGetCharInternalNameSafe(chars[i].charPtr, intr, sizeof(intr));
        if ((disp[0] && _stricmp(disp, targetName) == 0) ||
            (intr[0] && _stricmp(intr, targetName) == 0)) {
            pasteTimelineOntoSpecificCharacter(ownerHwnd, chars[i].charPtr);
            return;
        }
    }
    handlePasteTimelineOnly(ownerHwnd);
}

// ============================================================================
// Timeline Editor Character Right-Click Menu Hook (MFC80.DLL / endorphin.exe IAT)
// ============================================================================
static constexpr UINT kCmdCtxCopyCharTimeline  = 0x8F46;
static constexpr UINT kCmdCtxPasteCharTimeline = 0x8F47;
static constexpr UINT kCmdCtxSep               = 0x8F48;
static constexpr UINT kCmdCtxCopyTimelineOnly  = 0x8F4B;
static constexpr UINT kCmdCtxPasteTimelineOnly = 0x8F4C;

typedef BOOL (WINAPI *FnTrackPopupMenu)(HMENU, UINT, int, int, int, HWND, const RECT*);
typedef BOOL (WINAPI *FnTrackPopupMenuEx)(HMENU, UINT, int, int, HWND, LPTPMPARAMS);
static FnTrackPopupMenu   g_origTrackPopupMenu   = nullptr;
static FnTrackPopupMenuEx g_origTrackPopupMenuEx = nullptr;

// Detect Timeline Editor character header context menu ("Show Character" / "Edit Character In Scene...")
static bool isTimelineCharContextMenu(HMENU hMenu, std::string& outCharName) {
    outCharName.clear();
    if (!hMenu) return false;
    int cnt = GetMenuItemCount(hMenu);
    if (cnt < 3 || cnt > 40) return false;
    bool hasShowChar = false;
    bool hasEditChar = false;
    char buf[256] = {};
    for (int i = 0; i < cnt; ++i) {
        buf[0] = '\0';
        int n = GetMenuStringA(hMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION);
        if (n <= 0) continue;
        if (i == 0) outCharName = buf;
        if (_stricmp(buf, "Show Character") == 0 || _stricmp(buf, "Hide Character") == 0) {
            hasShowChar = true;
        } else if (strstr(buf, "Edit Character In Scene") != nullptr) {
            hasEditChar = true;
        }
    }
    if (!hasShowChar && !hasEditChar) return false;
    if (outCharName.empty() || _stricmp(outCharName.c_str(), "Environment") == 0) return false;
    return true;
}

// Detect 3D viewport / scene right-click menu (contains "Paste", "Select All", "Frame Selected", etc.)
static bool isViewportContextMenu(HMENU hMenu) {
    if (!hMenu) return false;
    int cnt = GetMenuItemCount(hMenu);
    if (cnt < 2 || cnt > 50) return false;
    char buf[256] = {};
    for (int i = 0; i < cnt; ++i) {
        buf[0] = '\0';
        int n = GetMenuStringA(hMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION);
        if (n <= 0) continue;
        // Strip '&' accelerators
        std::string clean;
        for (int k = 0; k < n; ++k) {
            if (buf[k] != '&') clean.push_back(buf[k]);
        }
        if (_stricmp(clean.c_str(), "Paste") == 0 ||
            strstr(clean.c_str(), "Paste\t") != nullptr ||
            _stricmp(clean.c_str(), "Select All") == 0 ||
            _stricmp(clean.c_str(), "Frame Selected") == 0) {
            return true;
        }
    }
    return false;
}

static bool injectTimelineClipboardItems(HMENU hMenu, bool includeCopy) {
    if (GetMenuState(hMenu, kCmdCtxPasteCharTimeline, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        return false;
    }
    AppendMenuA(hMenu, MF_SEPARATOR, kCmdCtxSep, nullptr);
    if (includeCopy) {
        AppendMenuA(hMenu, MF_STRING, kCmdCtxCopyCharTimeline, "Copy Character + Timeline");
    }
    UINT pasteFlags = MF_STRING | (hasClipboardData() ? MF_ENABLED : (MF_DISABLED | MF_GRAYED));
    AppendMenuA(hMenu, pasteFlags, kCmdCtxPasteCharTimeline, "Paste Character + Timeline");
    if (includeCopy) {
        AppendMenuA(hMenu, MF_STRING, kCmdCtxCopyTimelineOnly, "Copy Timeline Events");
    }
    UINT pasteTlFlags = MF_STRING | (hasTimelineClipboardData() ? MF_ENABLED : (MF_DISABLED | MF_GRAYED));
    AppendMenuA(hMenu, pasteTlFlags, kCmdCtxPasteTimelineOnly, "Paste Timeline Events");
    return true;
}

static void removeTimelineClipboardItems(HMENU hMenu) {
    RemoveMenu(hMenu, kCmdCtxPasteTimelineOnly, MF_BYCOMMAND);
    RemoveMenu(hMenu, kCmdCtxCopyTimelineOnly,  MF_BYCOMMAND);
    RemoveMenu(hMenu, kCmdCtxPasteCharTimeline, MF_BYCOMMAND);
    RemoveMenu(hMenu, kCmdCtxCopyCharTimeline,  MF_BYCOMMAND);
    RemoveMenu(hMenu, kCmdCtxSep,               MF_BYCOMMAND);
}

static BOOL WINAPI hook_TrackPopupMenu(HMENU hMenu, UINT uFlags, int x, int y,
                                       int nReserved, HWND hWnd, const RECT* prcRect) {
    if (!g_origTrackPopupMenu) return FALSE;
    std::string charName;
    bool isTimelineChar = isTimelineCharContextMenu(hMenu, charName);
    bool isViewportMenu = !isTimelineChar && isViewportContextMenu(hMenu);
    if (!isTimelineChar && !isViewportMenu) {
        return g_origTrackPopupMenu(hMenu, uFlags, x, y, nReserved, hWnd, prcRect);
    }
    bool includeCopy = isTimelineChar || (isViewportMenu && sehCollectSceneCharacters(nullptr, 0) > 0);
    bool injected = injectTimelineClipboardItems(hMenu, includeCopy);
    bool callerWantedCmd = (uFlags & TPM_RETURNCMD) != 0;
    BOOL res = g_origTrackPopupMenu(hMenu, uFlags | TPM_RETURNCMD, x, y, nReserved, hWnd, prcRect);
    if (injected) removeTimelineClipboardItems(hMenu);

    UINT cmd = static_cast<UINT>(res);
    HWND owner = hWnd ? GetAncestor(hWnd, GA_ROOT) : nullptr;
    if (!owner) owner = hWnd;
    if (cmd == kCmdCtxCopyCharTimeline) {
        if (isTimelineChar) {
            handleCopyCharacterByDisplayName(owner, charName.c_str());
        } else {
            handleCopyCharacterWithTimeline(owner);
        }
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxPasteCharTimeline) {
        handlePasteCharacterWithTimeline(owner);
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxCopyTimelineOnly) {
        if (isTimelineChar) {
            handleCopyTimelineByDisplayName(owner, charName.c_str());
        } else {
            handleCopyTimelineOnly(owner);
        }
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxPasteTimelineOnly) {
        if (isTimelineChar) {
            handlePasteTimelineByDisplayName(owner, charName.c_str());
        } else {
            handlePasteTimelineOnly(owner);
        }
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
    if (!g_origTrackPopupMenuEx) return FALSE;
    std::string charName;
    bool isTimelineChar = isTimelineCharContextMenu(hMenu, charName);
    bool isViewportMenu = !isTimelineChar && isViewportContextMenu(hMenu);
    if (!isTimelineChar && !isViewportMenu) {
        return g_origTrackPopupMenuEx(hMenu, uFlags, x, y, hWnd, lptpm);
    }
    bool includeCopy = isTimelineChar || (isViewportMenu && sehCollectSceneCharacters(nullptr, 0) > 0);
    bool injected = injectTimelineClipboardItems(hMenu, includeCopy);
    bool callerWantedCmd = (uFlags & TPM_RETURNCMD) != 0;
    BOOL res = g_origTrackPopupMenuEx(hMenu, uFlags | TPM_RETURNCMD, x, y, hWnd, lptpm);
    if (injected) removeTimelineClipboardItems(hMenu);

    UINT cmd = static_cast<UINT>(res);
    HWND owner = hWnd ? GetAncestor(hWnd, GA_ROOT) : nullptr;
    if (!owner) owner = hWnd;
    if (cmd == kCmdCtxCopyCharTimeline) {
        if (isTimelineChar) {
            handleCopyCharacterByDisplayName(owner, charName.c_str());
        } else {
            handleCopyCharacterWithTimeline(owner);
        }
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxPasteCharTimeline) {
        handlePasteCharacterWithTimeline(owner);
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxCopyTimelineOnly) {
        if (isTimelineChar) {
            handleCopyTimelineByDisplayName(owner, charName.c_str());
        } else {
            handleCopyTimelineOnly(owner);
        }
        return callerWantedCmd ? 0 : TRUE;
    }
    if (cmd == kCmdCtxPasteTimelineOnly) {
        if (isTimelineChar) {
            handlePasteTimelineByDisplayName(owner, charName.c_str());
        } else {
            handlePasteTimelineOnly(owner);
        }
        return callerWantedCmd ? 0 : TRUE;
    }
    if (callerWantedCmd) return res;
    if (cmd != 0 && hWnd) {
        PostMessageA(hWnd, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
    }
    return (res != 0) ? TRUE : FALSE;
}

static bool patchModIat(HMODULE hMod, const char* dllName, const char* fnName, void* hookFn, void** outOrig) {
    if (!hMod) return false;
    auto* base = reinterpret_cast<uint8_t*>(hMod);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        if (_stricmp(reinterpret_cast<const char*>(base + desc->Name), dllName) != 0) continue;
        auto* oft = reinterpret_cast<const IMAGE_THUNK_DATA32*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* ft  = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);
        for (; oft->u1.AddressOfData; ++oft, ++ft) {
            if (IMAGE_SNAP_BY_ORDINAL32(oft->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + oft->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(ibn->Name), fnName) == 0) {
                DWORD oldProt = 0, dummy = 0;
                if (VirtualProtect(&ft->u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) {
                    if (outOrig && !*outOrig) *outOrig = reinterpret_cast<void*>(static_cast<uintptr_t>(ft->u1.Function));
                    ft->u1.Function = static_cast<DWORD>(reinterpret_cast<uintptr_t>(hookFn));
                    VirtualProtect(&ft->u1.Function, sizeof(DWORD), oldProt, &dummy);
                    return true;
                }
            }
        }
    }
    return false;
}

static void install() {
    HMODULE hMfc = GetModuleHandleA("MFC80.DLL");
    if (!hMfc) hMfc = GetModuleHandleA("mfc80.dll");
    HMODULE hExe = GetModuleHandleA(nullptr);
    patchModIat(hMfc, "USER32.dll", "TrackPopupMenu",   reinterpret_cast<void*>(&hook_TrackPopupMenu),   reinterpret_cast<void**>(&g_origTrackPopupMenu));
    patchModIat(hMfc, "USER32.dll", "TrackPopupMenuEx", reinterpret_cast<void*>(&hook_TrackPopupMenuEx), reinterpret_cast<void**>(&g_origTrackPopupMenuEx));
    patchModIat(hExe, "USER32.dll", "TrackPopupMenu",   reinterpret_cast<void*>(&hook_TrackPopupMenu),   reinterpret_cast<void**>(&g_origTrackPopupMenu));
    patchModIat(hExe, "USER32.dll", "TrackPopupMenuEx", reinterpret_cast<void*>(&hook_TrackPopupMenuEx), reinterpret_cast<void**>(&g_origTrackPopupMenuEx));
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap, "charClip copies=%ld pastes=%ld lastCopiedEv=%ld lastPastedEv=%ld",
             g_stats.copiesOk, g_stats.pastesOk, g_stats.lastEventsCopied, g_stats.lastEventsPasted);
}

#endif // REENDO_CHAR_CLIPBOARD_CORE_ONLY

} // namespace EndorphinCharClipboard
