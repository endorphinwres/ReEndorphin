#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace EndorphinCharSave {

// ============================================================================
// Pure Testable Core Utilities
// ============================================================================
static inline std::string sanitizeCharacterFilename(const char* displayName) {
    std::string out;
    if (displayName) {
        for (const char* p = displayName; *p; ++p) {
            unsigned char c = static_cast<unsigned char>(*p);
            if (c < 0x20) continue;
            if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
                c == '\\' || c == '|' || c == '?' || c == '*') {
                out.push_back('_');
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    size_t start = 0;
    while (start < out.size() && out[start] == ' ') ++start;
    if (start > 0) out.erase(0, start);
    if (out.empty()) out = "Character";
    return out;
}

static inline std::string ensureElcExtension(const std::string& rawPath) {
    if (rawPath.empty()) return rawPath;
    size_t slash = rawPath.find_last_of("\\/");
    size_t dot   = rawPath.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        std::string ext = rawPath.substr(dot);
        if (_stricmp(ext.c_str(), ".elc") == 0) return rawPath;
    }
    return rawPath + ".elc";
}

static inline bool dirExistsA(const std::string& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

static inline std::string resolveCustomCharactersDir(const std::string& exePath) {
    size_t slash = exePath.find_last_of("\\/");
    if (slash == std::string::npos) return "";
    std::string binDir = exePath.substr(0, slash);

    // Typical Endorphin layout: <root>\bin\endorphin.exe -> <root>\Resources\Characters\Custom
    size_t parentSlash = binDir.find_last_of("\\/");
    if (parentSlash != std::string::npos) {
        std::string rootDir = binDir.substr(0, parentSlash);
        std::string customDir = rootDir + "\\Resources\\Characters\\Custom";
        if (dirExistsA(customDir)) return customDir;
        std::string charsDir = rootDir + "\\Resources\\Characters";
        if (dirExistsA(charsDir)) return charsDir;
    }
    std::string localCustom = binDir + "\\Resources\\Characters\\Custom";
    if (dirExistsA(localCustom)) return localCustom;
    return "";
}

#ifndef REENDO_CHAR_SAVE_CORE_ONLY

// ============================================================================
// Diagnostics
// ============================================================================
struct CharSaveStats {
    bool active = false;
    bool iatHooked = false;
    bool subclassed = false;
    volatile LONG menuInjected = 0;
    volatile LONG initPopups = 0;
    volatile LONG lastChars = -1;
    volatile LONG lastCanSave = -1;
    volatile LONG savesOk = 0;
    volatile LONG savesFailed = 0;
};

static CharSaveStats g_stats;

// ============================================================================
// Verified Endorphin 2.7.1.7332 Addresses (Ghidra-verified)
// ============================================================================
static constexpr uintptr_t kIatUser32SetMenu    = 0x009256F4; // user32!SetMenu
static constexpr uintptr_t kIatMsvc8StrCtorCStr = 0x00924FE4; // msvcp80!string::string(const char*)
static constexpr uintptr_t kIatMsvc8StrCStr     = 0x00924FF0; // msvcp80!string::c_str()
static constexpr uintptr_t kIatMsvc8StrDtor     = 0x00924FF4; // msvcp80!string::~string()

static constexpr uintptr_t kPtrMainFrame        = 0x00ACDB40; // CMainFrame*
static constexpr uintptr_t kPtrVmcsSingleton    = 0x00AD7CD8; // VMCSEngine*
static constexpr uintptr_t kPtrElcExtStr        = 0x00B59208; // global msvc8::string ("elc")

static constexpr uintptr_t kAddrGetWorld        = 0x00594000; // __cdecl World*()
static constexpr uintptr_t kAddrGetElcIO        = 0x0047A6C0; // __thiscall void*(ioRegistry, const msvc8_str* ext) [RET 4]
static constexpr uintptr_t kAddrGetPersistMgr   = 0x00468660; // __thiscall void*(VMCSEngine*)
static constexpr uintptr_t kAddrGetSelCharMgr   = 0x005B11F0; // __thiscall void*(selHelper)
static constexpr uintptr_t kAddrGetSelList      = 0x00469170; // __thiscall const void*(VMCSEngine*)
static constexpr uintptr_t kAddrIsSelEmpty      = 0x004AEC60; // __thiscall uint8_t(SelectionMgr*)
static constexpr uintptr_t kAddrGetNodeDispName = 0x00584A10; // __thiscall const msvc8_str*(ObjectNode*)
static constexpr uintptr_t kAddrRtDynamicCast   = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)
static constexpr uintptr_t kRttiObjectNode      = 0x00A2E2BC; // RTTI: ObjectNode
static constexpr uintptr_t kRttiPropertySource  = 0x00A2E2D8; // RTTI: PropertySource
static constexpr uintptr_t kRttiCharacterData   = 0x00A2FB54; // RTTI: NMData::CharacterData

// Custom Win32 command IDs (unused by Endorphin's menus)
static constexpr UINT kCmdSaveCharacter        = 0x8F40;
static constexpr UINT kCmdMergeSceneToChar     = 0x8F41;
static constexpr UINT kCmdSetCharacterColour   = 0x8F42;
static constexpr UINT kCmdResetCharacterColour = 0x8F43;
static constexpr UINT kCmdCopyCharTimeline     = 0x8F44;
static constexpr UINT kCmdPasteCharTimeline    = 0x8F45;
static constexpr UINT kCmdCopyTimelineOnly     = 0x8F49;
static constexpr UINT kCmdPasteTimelineOnly    = 0x8F4A;
static constexpr UINT kCmdAddCharacter         = 0x810E; // Character -> Add Character...
static constexpr UINT kCmdOpenCharacter  = 0x8161; // File -> Open Character...

typedef BOOL  (WINAPI *FnSetMenu)(HWND hWnd, HMENU hMenu);
typedef BOOL  (WINAPI *FnGetSaveFileNameA)(LPOPENFILENAMEA lpofn);
typedef void* (__cdecl *FnGetWorld)();
typedef void* (__cdecl *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef void* (__fastcall *FnThisRetPtr)(void* self, void* edx);
typedef uint8_t (__fastcall *FnThisRetU8)(void* self, void* edx);
typedef const uint8_t* (__fastcall *FnThisRetConstU8Ptr)(void* self, void* edx);
typedef void* (__fastcall *FnGetElcIO)(void* ioReg, void* edx, const void* extStr);
typedef void  (__fastcall *FnSaveCharacter)(void* persistMgr, void* edx, const void* pathStr, void* elcIO, uint32_t charIdx);
typedef void* (__fastcall *FnMsvc8Ctor)(void* str, void* edx, const char* s);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void  (__fastcall *FnMsvc8Dtor)(void* str, void* edx);

static FnSetMenu g_origSetMenu     = nullptr;
static HWND      g_subclassedHwnd  = nullptr;
static WNDPROC   g_origMainWndProc = nullptr;
static bool      g_inSaveCharacter = false;
static std::string g_lastSaveDir;

// RAII msvcp80 std::string wrapper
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

static inline void* getVmcs() {
    return *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
}

static inline bool isSceneLoaded() {
    void* eng = getVmcs();
    if (!eng) return false;
    return (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(eng) + 0x10)) != 0;
}

static inline bool isAnySimRunning() {
    void* eng = getVmcs();
    if (!eng) return false;
    void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x14);
    if (!rt) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(rt);
    // Only block during active foreground playback/simulation (p[0x150]);
    // background sim (p[0x290]) stays active in idle scenes and is safe to serialize!
    return (p[0x150] != 0);
}

struct SceneCharEntry {
    void*    charPtr;
    uint32_t worldIdx;
};

static bool isCharacterDataNode(void* node) {
    if (!node) return false;
    auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
    return dynCast(node, 0,
                   reinterpret_cast<void*>(kRttiObjectNode),
                   reinterpret_cast<void*>(kRttiCharacterData), 0) != nullptr;
}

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

// Collect ONLY real NMData::CharacterData* entries from World+0x80..0x84 and match their index in World+0x23C..0x240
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

static size_t sehGetWorldCharacterCount() {
    return sehCollectSceneCharacters(nullptr, 0);
}

// Resolve which real CharacterData* is currently selected (via Character selection OR viewport/timeline/node selection).
// Returns: 0 = no real characters in scene, 1 = resolved cleanly, 2 = multiple real characters & none selected
static int sehResolveTargetCharacter(const SceneCharEntry* chars, size_t charCount,
                                     void** outCharPtr, uint32_t* outCharIndex) {
    if (outCharPtr) *outCharPtr = nullptr;
    if (outCharIndex) *outCharIndex = 0;
    if (!chars || charCount == 0) return 0;

    __try {
        void* vmcs = getVmcs();
        if (!vmcs) return 0;

        // 1. Check Endorphin's active character selection (RuntimeEngine+0x34 -> FUN_005b11f0() -> vtbl[0x1C]())
        void* selectedChar = nullptr;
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
                            void* const* sBegin = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(selVec) + 4);
                            void* const* sEnd   = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(selVec) + 8);
                            if (sBegin && sEnd > sBegin && sBegin[0]) {
                                selectedChar = sBegin[0];
                            }
                        }
                    }
                }
            }
        }

        // 2. Fallback: check viewport / Timeline / Node View selection (VMCSEngine::getSelectionList)
        //    Matches if the user clicked a Character OR any limb/body part/event owned by that character!
        if (!selectedChar) {
            void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
            if (selMgr && reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) == 0) {
                const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(vmcs, nullptr);
                if (vec) {
                    void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
                    void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
                    auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
                    if (sBegin && sEnd > sBegin) {
                        for (void* const* it = sBegin; it < sEnd && !selectedChar; ++it) {
                            void* item = *it;
                            if (!item) continue;
                            void* objNode = dynCast(item, 0,
                                                    reinterpret_cast<void*>(kRttiPropertySource),
                                                    reinterpret_cast<void*>(kRttiObjectNode), 0);
                            if (!objNode) continue;
                            for (size_t c = 0; c < charCount; ++c) {
                                if (chars[c].charPtr == objNode || nodeSubtreeContains(chars[c].charPtr, objNode, 0)) {
                                    selectedChar = chars[c].charPtr;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (selectedChar) {
            for (size_t i = 0; i < charCount; ++i) {
                if (chars[i].charPtr == selectedChar) {
                    if (outCharPtr) *outCharPtr = chars[i].charPtr;
                    if (outCharIndex) *outCharIndex = chars[i].worldIdx;
                    return 1;
                }
            }
        }

        // 3. Only 1 real character in scene (e.g. Simulation Character + Environment): pick it directly!
        if (charCount == 1) {
            if (outCharPtr) *outCharPtr = chars[0].charPtr;
            if (outCharIndex) *outCharIndex = chars[0].worldIdx;
            return 1;
        }

        return 2; // Multiple real characters in scene, none selected
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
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
        while (i + 1 < outCap && s[i] != '\0') {
            outBuf[i] = s[i];
            ++i;
        }
        outBuf[i] = '\0';
        return (i > 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBuf[0] = '\0';
        return false;
    }
}

// Leaf SEH call into Endorphin's native FUN_004fc890 (persistMgr->vtable[0x2C / 4])
static bool sehInvokeNativeSaveCharacter(const void* msvc8PathBuf, uint32_t charIndex) {
    __try {
        void* world = reinterpret_cast<FnGetWorld>(kAddrGetWorld)();
        void* vmcs  = getVmcs();
        if (!world || !vmcs || !msvc8PathBuf) return false;

        void* ioReg = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(world) + 0x26C);
        if (!ioReg) return false;

        void* elcIO = reinterpret_cast<FnGetElcIO>(kAddrGetElcIO)(
            ioReg, nullptr, reinterpret_cast<const void*>(kPtrElcExtStr));
        if (!elcIO) return false;

        void* persistMgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (!persistMgr) return false;

        void** vtbl = *reinterpret_cast<void***>(persistMgr);
        if (!vtbl || !vtbl[0x2C / 4]) return false;

        reinterpret_cast<FnSaveCharacter>(vtbl[0x2C / 4])(persistMgr, nullptr, msvc8PathBuf, elcIO, charIndex);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool fileHasNonZeroSize(const std::string& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    return (fad.nFileSizeHigh != 0 || fad.nFileSizeLow != 0);
}

static void handleSaveCharacterCommand(HWND ownerHwnd) {
    if (g_inSaveCharacter) return;
    if (!reinterpret_cast<FnGetWorld>(kAddrGetWorld)()) {
        MessageBoxA(ownerHwnd, "No scene is currently loaded.",
                    "Save Character", MB_OK | MB_ICONINFORMATION);
        return;
    }

    SceneCharEntry chars[64];
    size_t charCount = sehCollectSceneCharacters(chars, 64);
    if (charCount == 0) {
        MessageBoxA(ownerHwnd, "There are no characters in the current scene to save.",
                    "Save Character", MB_OK | MB_ICONINFORMATION);
        return;
    }

    void* targetChar = nullptr;
    uint32_t charIndex = 0;
    int res = sehResolveTargetCharacter(chars, charCount, &targetChar, &charIndex);
    if (res == 2 && charCount > 1) {
        // Multiple characters in scene and none selected: show a quick popup menu to pick which character to save!
        HMENU hPick = CreatePopupMenu();
        if (hPick) {
            for (size_t i = 0; i < charCount; ++i) {
                char nmBuf[256] = {};
                std::string label = sehGetNodeDisplayNameSafe(chars[i].charPtr, nmBuf, sizeof(nmBuf))
                    ? (std::string("Save \"") + nmBuf + "\"...")
                    : (std::string("Save Character ") + std::to_string(i + 1) + "...");
                AppendMenuA(hPick, MF_STRING, static_cast<UINT_PTR>(i + 1), label.c_str());
            }
            POINT pt = {};
            GetCursorPos(&pt);
            UINT chosen = static_cast<UINT>(TrackPopupMenu(
                hPick, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
                pt.x, pt.y, 0, ownerHwnd, nullptr));
            DestroyMenu(hPick);
            if (chosen == 0 || chosen > charCount) return; // Cancelled
            targetChar = chars[chosen - 1].charPtr;
            charIndex  = chars[chosen - 1].worldIdx;
            res = 1;
        }
    }
    if (res != 1 || !targetChar) {
        return;
    }

    // Build default filename from the character's display name
    char targetNmBuf[256] = {};
    sehGetNodeDisplayNameSafe(targetChar, targetNmBuf, sizeof(targetNmBuf));
    std::string baseName = sanitizeCharacterFilename(targetNmBuf);
    char fileBuf[MAX_PATH * 2] = {};
    snprintf(fileBuf, sizeof(fileBuf), "%s.elc", baseName.c_str());

    // Resolve default initial folder (<Endorphin>\Resources\Characters\Custom)
    if (g_lastSaveDir.empty()) {
        char exePath[MAX_PATH * 2] = {};
        if (GetModuleFileNameA(nullptr, exePath, sizeof(exePath)) > 0) {
            g_lastSaveDir = resolveCustomCharactersDir(exePath);
        }
    }

    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    auto fnGetSaveFileNameA = hComDlg
        ? reinterpret_cast<FnGetSaveFileNameA>(GetProcAddress(hComDlg, "GetSaveFileNameA"))
        : nullptr;
    if (!fnGetSaveFileNameA) {
        MessageBoxA(ownerHwnd, "Failed to open the Save Character file dialog.",
                    "Save Character", MB_OK | MB_ICONERROR);
        return;
    }

    OPENFILENAMEA ofn = {};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = ownerHwnd;
    ofn.lpstrFilter     = "endorphin LE Characters (*.elc)\0*.elc\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = sizeof(fileBuf);
    ofn.lpstrInitialDir = g_lastSaveDir.empty() ? nullptr : g_lastSaveDir.c_str();
    ofn.lpstrTitle      = "Save Character";
    ofn.lpstrDefExt     = "elc";
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!fnGetSaveFileNameA(&ofn)) {
        return; // User cancelled
    }

    std::string destPath = ensureElcExtension(fileBuf);
    size_t slash = destPath.find_last_of("\\/");
    if (slash != std::string::npos) {
        g_lastSaveDir = destPath.substr(0, slash);
    }

    g_inSaveCharacter = true;
    Msvc8Str msvcPath(destPath.c_str());
    bool ok = msvcPath.alive && sehInvokeNativeSaveCharacter(msvcPath.buf, charIndex);
    g_inSaveCharacter = false;

    if (ok && fileHasNonZeroSize(destPath)) {
        InterlockedIncrement(&g_stats.savesOk);
    } else {
        InterlockedIncrement(&g_stats.savesFailed);
        MessageBoxA(ownerHwnd, "Failed to save character to the selected .elc file.",
                    "Save Character", MB_OK | MB_ICONERROR);
    }
}

static void handleMergeSceneToCharacterCommand(HWND ownerHwnd) {
    if (g_inSaveCharacter) return;
    if (!reinterpret_cast<FnGetWorld>(kAddrGetWorld)()) {
        MessageBoxA(ownerHwnd, "No scene is currently loaded.",
                    "Merge Scene to Single Character", MB_OK | MB_ICONINFORMATION);
        return;
    }

    void* srcPtrs[64] = {};
    bool  srcIsEnv[64] = {};
    size_t nSrc = EndorphinMergeChar::sehCollectAllSceneMergeSources(srcPtrs, srcIsEnv, 64);
    if (nSrc == 0) {
        MessageBoxA(ownerHwnd, "No characters or environment objects were found in this scene.",
                    "Merge Scene to Single Character", MB_OK | MB_ICONINFORMATION);
        return;
    }

    if (g_lastSaveDir.empty()) {
        char exePath[MAX_PATH * 2] = {};
        if (GetModuleFileNameA(nullptr, exePath, static_cast<DWORD>(sizeof(exePath))) > 0) {
            g_lastSaveDir = resolveCustomCharactersDir(exePath);
        }
    }

    char fileBuf[MAX_PATH * 2] = {};
    snprintf(fileBuf, sizeof(fileBuf), "MergedScene.elc");

    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    auto fnGetSaveFileNameA = hComDlg
        ? reinterpret_cast<FnGetSaveFileNameA>(GetProcAddress(hComDlg, "GetSaveFileNameA"))
        : nullptr;
    if (!fnGetSaveFileNameA) {
        MessageBoxA(ownerHwnd, "Failed to open the Save dialog.",
                    "Merge Scene to Single Character", MB_OK | MB_ICONERROR);
        return;
    }

    OPENFILENAMEA ofn = {};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = ownerHwnd;
    ofn.lpstrFilter     = "endorphin LE Characters (*.elc)\0*.elc\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = sizeof(fileBuf);
    ofn.lpstrInitialDir = g_lastSaveDir.empty() ? nullptr : g_lastSaveDir.c_str();
    ofn.lpstrTitle      = "Merge Scene to Single Character (.elc)";
    ofn.lpstrDefExt     = "elc";
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!fnGetSaveFileNameA(&ofn)) return;

    std::string destPath = ensureElcExtension(fileBuf);
    size_t slash = destPath.find_last_of("\\/");
    if (slash != std::string::npos) {
        g_lastSaveDir = destPath.substr(0, slash);
    }

    // Derive displayName from filename stem
    std::string stem = (slash != std::string::npos) ? destPath.substr(slash + 1) : destPath;
    size_t dot = stem.rfind('.');
    if (dot != std::string::npos) stem.resize(dot);
    stem = sanitizeCharacterFilename(stem.c_str());

    g_inSaveCharacter = true;
    std::vector<EndorphinMergeChar::MergeSourceDoc> docs;
    int charNum = 0;
    for (size_t i = 0; i < nSrc; ++i) {
        std::string xml;
        if (EndorphinMergeChar::sehSerializeCharacterToXml(srcPtrs[i], srcIsEnv[i], xml) && !xml.empty()) {
            EndorphinMergeChar::MergeSourceDoc d;
            d.xml = std::move(xml);
            d.isEnvironment = srcIsEnv[i];
            if (d.isEnvironment) {
                d.prefix = "Env_";
            } else {
                char pbuf[16];
                snprintf(pbuf, sizeof(pbuf), "C%d_", ++charNum);
                d.prefix = pbuf;
            }
            docs.push_back(std::move(d));
        }
    }
    g_inSaveCharacter = false;

    int freezeAns = MessageBoxA(
        ownerHwnd,
        "Freeze dynamic MassObjects as static?\n\n"
        "Yes = Solid immovable geometry (won't fall without Constraints)\n"
        "No  = Keep MassObjects dynamic (requires Constraint events)",
        "Merge Scene to Single Character",
        MB_YESNOCANCEL | MB_ICONQUESTION);
    if (freezeAns == IDCANCEL) return;
    bool freezeMassObjects = (freezeAns == IDYES);

    EndorphinMergeChar::MergeResult res = EndorphinMergeChar::mergeCharacterXmlDocs(docs, stem, freezeMassObjects);
    bool wroteOk = false;
    if (res.ok && !res.mergedXml.empty()) {
        FILE* fp = nullptr;
        if (fopen_s(&fp, destPath.c_str(), "wb") == 0 && fp) {
            size_t written = fwrite(res.mergedXml.data(), 1, res.mergedXml.size(), fp);
            fclose(fp);
            wroteOk = (written == res.mergedXml.size());
        }
    }

    if (wroteOk) {
        InterlockedIncrement(&g_stats.savesOk);
        char msg[640];
        snprintf(msg, sizeof(msg),
                 "Merged %d character(s)%s into one .elc file:\n%s\n\n"
                 "Ground collision surfaces excluded: %d\n"
                 "Character transforms baked: %d\n"
                 "Dynamic MassObjects frozen static: %d\n\n"
                 "You can now load this into any scene via Character -> Add Character...",
                 res.charsMerged,
                 res.envIncluded ? " + Environment (3D models & objects)" : "",
                 destPath.c_str(),
                 res.groundSurfacesStripped,
                 res.charTransformsBaked,
                 res.massObjectsFrozen);
        MessageBoxA(ownerHwnd, msg, "Merge Scene to Single Character", MB_OK | MB_ICONINFORMATION);
    } else {
        InterlockedIncrement(&g_stats.savesFailed);
        MessageBoxA(ownerHwnd, "Failed to merge and write the .elc file.",
                    "Merge Scene to Single Character", MB_OK | MB_ICONERROR);
    }
}

// ============================================================================
// Menu Injection & CMainFrame WndProc Chaining
// ============================================================================
static HMENU findSubmenuContainingId(HMENU hMenu, UINT targetId, int* outPos) {
    if (!hMenu) return nullptr;
    int count = GetMenuItemCount(hMenu);
    for (int i = 0; i < count; ++i) {
        UINT id = GetMenuItemID(hMenu, i);
        if (id == targetId) {
            if (outPos) *outPos = i;
            return hMenu;
        }
        HMENU sub = GetSubMenu(hMenu, i);
        if (sub) {
            HMENU found = findSubmenuContainingId(sub, targetId, outPos);
            if (found) return found;
        }
    }
    return nullptr;
}

static void injectSaveCharacterMenuItems(HWND hWnd, HMENU hMainMenu) {
    if (!hMainMenu) return;

    // Only inject into Scene-mode menu (identified by Character -> Add Character... 0x810E)
    int addCharPos = -1;
    HMENU charMenu = findSubmenuContainingId(hMainMenu, kCmdAddCharacter, &addCharPos);
    if (!charMenu || addCharPos < 0) return;

    bool injectedAny = false;

    // 1. Insert "&Save Character..." and "Merge Scene to Single Character..." right under "Add Character..." in the Character menu
    if (GetMenuState(charMenu, kCmdSaveCharacter, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 1),
                        MF_BYPOSITION | MF_STRING, kCmdSaveCharacter, "&Save Character...")) {
            injectedAny = true;
        }
    }
    if (GetMenuState(charMenu, kCmdMergeSceneToChar, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 2),
                        MF_BYPOSITION | MF_STRING, kCmdMergeSceneToChar, "&Merge Scene to Single Character...")) {
            injectedAny = true;
        }
    }
    if (GetMenuState(charMenu, kCmdSetCharacterColour, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 3),
                        MF_BYPOSITION | MF_STRING, kCmdSetCharacterColour, "Set Character &Colour...")) {
            injectedAny = true;
        }
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 4),
                        MF_BYPOSITION | MF_STRING, kCmdResetCharacterColour, "Reset Character Colour")) {
            injectedAny = true;
        }
    }
    if (GetMenuState(charMenu, kCmdCopyCharTimeline, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 5),
                        MF_BYPOSITION | MF_STRING, kCmdCopyCharTimeline, "Copy Character + Timeline")) {
            injectedAny = true;
        }
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 6),
                        MF_BYPOSITION | MF_STRING, kCmdPasteCharTimeline, "Paste Character + Timeline")) {
            injectedAny = true;
        }
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 7),
                        MF_BYPOSITION | MF_STRING, kCmdCopyTimelineOnly, "Copy Timeline Events")) {
            injectedAny = true;
        }
        if (InsertMenuA(charMenu, static_cast<UINT>(addCharPos + 8),
                        MF_BYPOSITION | MF_STRING, kCmdPasteTimelineOnly, "Paste Timeline Events")) {
            injectedAny = true;
        }
    }

    // 2. Also insert "Save &Character..." right under "Open Character..." in the File menu
    int openCharPos = -1;
    HMENU fileMenu = findSubmenuContainingId(hMainMenu, kCmdOpenCharacter, &openCharPos);
    if (fileMenu && openCharPos >= 0 &&
        GetMenuState(fileMenu, kCmdSaveCharacter, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        if (InsertMenuA(fileMenu, static_cast<UINT>(openCharPos + 1),
                        MF_BYPOSITION | MF_STRING, kCmdSaveCharacter, "Save &Character...")) {
            injectedAny = true;
        }
    }

    if (injectedAny) {
        InterlockedIncrement(&g_stats.menuInjected);
        if (hWnd && IsWindow(hWnd)) {
            DrawMenuBar(hWnd);
        }
    }
}

static void updateSaveCharMenuState(HMENU hMenu) {
    if (!hMenu) return;

    // Keep Timeline & Viewport context-menu Copy/Paste Character + Timeline enabled
    // (MFC CFrameWnd::OnInitMenuPopup auto-disables unknown command IDs unless re-enabled here)
    if (GetMenuState(hMenu, EndorphinCharClipboard::kCmdCtxPasteCharTimeline, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        bool hasWorld = (reinterpret_cast<FnGetWorld>(kAddrGetWorld)() != nullptr);
        MENUITEMINFOA cmii = {};
        cmii.cbSize = sizeof(cmii);
        cmii.fMask  = MIIM_STATE;
        if (GetMenuState(hMenu, EndorphinCharClipboard::kCmdCtxCopyCharTimeline, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            cmii.fState = hasWorld ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            SetMenuItemInfoA(hMenu, EndorphinCharClipboard::kCmdCtxCopyCharTimeline, FALSE, &cmii);
        }
        cmii.fState = (hasWorld && EndorphinCharClipboard::hasClipboardData()) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
        SetMenuItemInfoA(hMenu, EndorphinCharClipboard::kCmdCtxPasteCharTimeline, FALSE, &cmii);
        if (GetMenuState(hMenu, EndorphinCharClipboard::kCmdCtxCopyTimelineOnly, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            cmii.fState = hasWorld ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            SetMenuItemInfoA(hMenu, EndorphinCharClipboard::kCmdCtxCopyTimelineOnly, FALSE, &cmii);
        }
        if (GetMenuState(hMenu, EndorphinCharClipboard::kCmdCtxPasteTimelineOnly, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            cmii.fState = (hasWorld && EndorphinCharClipboard::hasTimelineClipboardData()) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            SetMenuItemInfoA(hMenu, EndorphinCharClipboard::kCmdCtxPasteTimelineOnly, FALSE, &cmii);
        }
    }

    if (GetMenuState(hMenu, kCmdSaveCharacter, MF_BYCOMMAND) == static_cast<UINT>(-1)) return;
    InterlockedIncrement(&g_stats.initPopups);
    size_t nChars = sehGetWorldCharacterCount();
    g_stats.lastChars = static_cast<LONG>(nChars);
    // Always keep enabled whenever a World exists (same as Add Character...);
    // serializing character/environment XML is read-only and safe at any time.
    bool canSave = (reinterpret_cast<FnGetWorld>(kAddrGetWorld)() != nullptr);
    g_stats.lastCanSave = canSave ? 1 : 0;

    MENUITEMINFOA mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask  = MIIM_STATE;
    mii.fState = canSave ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
    SetMenuItemInfoA(hMenu, kCmdSaveCharacter, FALSE, &mii);
    if (GetMenuState(hMenu, kCmdMergeSceneToChar, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        SetMenuItemInfoA(hMenu, kCmdMergeSceneToChar, FALSE, &mii);
    }
    if (GetMenuState(hMenu, kCmdSetCharacterColour, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        mii.fState = (canSave && nChars > 0) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
        SetMenuItemInfoA(hMenu, kCmdSetCharacterColour, FALSE, &mii);
        SetMenuItemInfoA(hMenu, kCmdResetCharacterColour, FALSE, &mii);
    }
    if (GetMenuState(hMenu, kCmdCopyCharTimeline, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        mii.fState = (canSave && nChars > 0) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
        SetMenuItemInfoA(hMenu, kCmdCopyCharTimeline, FALSE, &mii);
        mii.fState = (canSave && EndorphinCharClipboard::hasClipboardData()) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
        SetMenuItemInfoA(hMenu, kCmdPasteCharTimeline, FALSE, &mii);
        if (GetMenuState(hMenu, kCmdCopyTimelineOnly, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            mii.fState = (canSave && nChars > 0) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            SetMenuItemInfoA(hMenu, kCmdCopyTimelineOnly, FALSE, &mii);
            mii.fState = (canSave && nChars > 0 && EndorphinCharClipboard::hasTimelineClipboardData()) ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            SetMenuItemInfoA(hMenu, kCmdPasteTimelineOnly, FALSE, &mii);
        }
    }
}

static void handleCharacterColourCommand(HWND ownerHwnd, bool resetOnly) {
    SceneCharEntry chars[64] = {};
    size_t nChars = sehCollectSceneCharacters(chars, 64);
    if (nChars == 0) {
        MessageBoxA(ownerHwnd, "No characters were found in this scene.",
                    resetOnly ? "Reset Character Colour" : "Set Character Colour",
                    MB_OK | MB_ICONINFORMATION);
        return;
    }

    uint32_t charIndex = 0;
    void* charNode = nullptr;
    int res = sehResolveTargetCharacter(chars, nChars, &charNode, &charIndex);
    if (res != 1 || !charNode) {
        MessageBoxA(ownerHwnd,
                    "Please select a character (or any body part / rope segment of it) first.",
                    resetOnly ? "Reset Character Colour" : "Set Character Colour",
                    MB_OK | MB_ICONINFORMATION);
        return;
    }

    if (resetOnly) {
        EndorphinObjColor::resetCharacterColor(charNode);
    } else {
        EndorphinObjColor::setCharacterColorWithPicker(charNode, ownerHwnd);
    }
}

static LRESULT CALLBACK mainFrameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origMainWndProc;
    if (msg == WM_COMMAND) {
        UINT cmd = LOWORD(wParam);
        if (cmd == kCmdSaveCharacter) {
            handleSaveCharacterCommand(hwnd);
            return 0;
        }
        if (cmd == kCmdMergeSceneToChar) {
            handleMergeSceneToCharacterCommand(hwnd);
            return 0;
        }
        if (cmd == kCmdSetCharacterColour) {
            handleCharacterColourCommand(hwnd, false);
            return 0;
        }
        if (cmd == kCmdResetCharacterColour) {
            handleCharacterColourCommand(hwnd, true);
            return 0;
        }
        if (cmd == kCmdCopyCharTimeline) {
            EndorphinCharClipboard::handleCopyCharacterWithTimeline(hwnd);
            return 0;
        }
        if (cmd == kCmdPasteCharTimeline) {
            EndorphinCharClipboard::handlePasteCharacterWithTimeline(hwnd);
            return 0;
        }
        if (cmd == kCmdCopyTimelineOnly) {
            EndorphinCharClipboard::handleCopyTimelineOnly(hwnd);
            return 0;
        }
        if (cmd == kCmdPasteTimelineOnly) {
            EndorphinCharClipboard::handlePasteTimelineOnly(hwnd);
            return 0;
        }
        if (EndorphinDefaultFolders::handleCommandIfOurs(hwnd, cmd)) {
            return 0;
        }
    }

    LRESULT lr = prev ? CallWindowProcA(prev, hwnd, msg, wParam, lParam)
                      : DefWindowProcA(hwnd, msg, wParam, lParam);

    if (msg == WM_INITMENU && wParam != 0) {
        HMENU hMenu = reinterpret_cast<HMENU>(wParam);
        updateSaveCharMenuState(hMenu);
        EndorphinDefaultFolders::onSetMenu(hwnd, hMenu);
    } else if (msg == WM_INITMENUPOPUP && wParam != 0) {
        HMENU hPopup = reinterpret_cast<HMENU>(wParam);
        updateSaveCharMenuState(hPopup);
        EndorphinDefaultFolders::onInitMenuPopup(hPopup);
    } else if (msg == WM_NCDESTROY && hwnd == g_subclassedHwnd) {
        if (prev) {
            SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prev));
        }
        g_origMainWndProc = nullptr;
        g_subclassedHwnd  = nullptr;
    }
    return lr;
}

static void ensureMainFrameSubclassed(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;
    if (g_subclassedHwnd == hWnd) return;

    WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC));
    if (!cur || cur == &mainFrameWndProc) return;

    g_origMainWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&mainFrameWndProc)));
    if (g_origMainWndProc) {
        g_subclassedHwnd = hWnd;
        g_stats.subclassed = true;
    }
}

static BOOL WINAPI hook_SetMenu(HWND hWnd, HMENU hMenu) {
    BOOL ok = g_origSetMenu ? g_origSetMenu(hWnd, hMenu) : SetMenu(hWnd, hMenu);
    if (ok && hWnd && hMenu) {
        ensureMainFrameSubclassed(hWnd);
        injectSaveCharacterMenuItems(hWnd, hMenu);
        EndorphinDefaultFolders::onSetMenu(hWnd, hMenu);
    }
    return ok;
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_CHAR_SAVE", nullptr, 0) > 0) {
        return;
    }

    // 1. Patch endorphin.exe's IAT slot for user32!SetMenu so every Scene menu activation gets "Save Character..."
    auto* iatSlot = reinterpret_cast<FnSetMenu*>(kIatUser32SetMenu);
    HMODULE hUser32 = GetModuleHandleA("user32.dll");
    void* realSetMenu = hUser32 ? reinterpret_cast<void*>(GetProcAddress(hUser32, "SetMenu")) : nullptr;
    if (realSetMenu && reinterpret_cast<void*>(*iatSlot) == realSetMenu) {
        DWORD oldProt = 0;
        if (VirtualProtect(iatSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            g_origSetMenu = *iatSlot;
            *iatSlot = &hook_SetMenu;
            DWORD dummy = 0;
            VirtualProtect(iatSlot, sizeof(void*), oldProt, &dummy);
            g_stats.iatHooked = true;
        }
    }

    // 2. If CMainFrame already exists & has its Scene menu loaded, attach immediately
    void* frame = *reinterpret_cast<void* const*>(kPtrMainFrame);
    if (frame) {
        HWND hWnd = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(frame) + 0x20);
        if (hWnd && IsWindow(hWnd)) {
            ensureMainFrameSubclassed(hWnd);
            HMENU hMenu = GetMenu(hWnd);
            if (hMenu) {
                injectSaveCharacterMenuItems(hWnd, hMenu);
            }
        }
    }

    g_stats.active = g_stats.iatHooked || g_stats.subclassed;
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "charSaveActive=%d iat=%d sub=%d menuInj=%ld popups=%ld chars=%ld canSave=%ld savesOk=%ld savesFail=%ld",
             g_stats.active ? 1 : 0,
             g_stats.iatHooked ? 1 : 0,
             g_stats.subclassed ? 1 : 0,
             g_stats.menuInjected,
             g_stats.initPopups,
             g_stats.lastChars,
             g_stats.lastCanSave,
             g_stats.savesOk,
             g_stats.savesFailed);
}

#endif // !REENDO_CHAR_SAVE_CORE_ONLY

} // namespace EndorphinCharSave
