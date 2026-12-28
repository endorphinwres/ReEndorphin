#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "endo_file_dialog.h"

namespace EndorphinDefaultFolders {

enum class FolderCat : int {
    None         = 0,
    Characters   = 1,
    Poses        = 2,
    Environments = 3,
    Scenes       = 4
};

struct Stats {
    bool          active = false;
    bool          hookOpenOk = false;
    bool          hookSaveOk = false;
    bool          wndHooked = false;
    volatile LONG dialogsIntercepted = 0;
    volatile LONG dialogsRedirected = 0;
};

static Stats g_stats;

static constexpr UINT kCmdSetCharsFolder = 0x8F60;
static constexpr UINT kCmdSetPosesFolder = 0x8F61;
static constexpr UINT kCmdSetEnvFolder   = 0x8F62;
static constexpr UINT kCmdSetScenesFolder= 0x8F63;
static constexpr UINT kCmdToggleEnabled  = 0x8F64;
static constexpr UINT kCmdClearAll       = 0x8F65;

static std::string g_iniPath;
static bool        g_enabled = true;
static std::string g_dirCharacters;
static std::string g_dirPoses;
static std::string g_dirEnvironments;
static std::string g_dirScenes;

static HWND        g_mainHwnd = nullptr;
static WNDPROC     g_origMainWndProc = nullptr;
static HMENU       g_foldersSubMenu = nullptr;

typedef BOOL (WINAPI *FnGetFileNameA)(LPOPENFILENAMEA lpofn);
static FnGetFileNameA g_origGetOpenFileNameA = nullptr;
static FnGetFileNameA g_origGetSaveFileNameA = nullptr;
static uint8_t*       g_trampPage = nullptr;
static size_t         g_trampUsed = 0;

// ============================================================================
// Pure Classification & Path Helpers
// ============================================================================
static inline std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

static inline std::string flattenFilter(const char* filter) {
    if (!filter || reinterpret_cast<uintptr_t>(filter) < 0x10000u) return "";
    std::string out;
    const char* p = filter;
    // Double-NUL terminated filter string; read up to 6 segments safely
    for (int seg = 0; seg < 6 && *p; ++seg) {
        size_t len = strnlen(p, 256);
        if (!out.empty()) out.push_back('|');
        out.append(p, len);
        p += len + 1;
    }
    return toLowerAscii(out);
}

static inline FolderCat classifyFileDialog(const char* filter, const char* defExt, const char* title) {
    std::string flt = flattenFilter(filter);
    std::string ext = (defExt && reinterpret_cast<uintptr_t>(defExt) >= 0x10000u) ? toLowerAscii(defExt) : std::string();
    std::string ttl = (title  && reinterpret_cast<uintptr_t>(title)  >= 0x10000u) ? toLowerAscii(title)  : std::string();

    // 1. Poses (.elp / .enp or "pose" in filter/title)
    if (flt.find(".elp") != std::string::npos ||
        flt.find(".enp") != std::string::npos ||
        ext == "elp" || ext == ".elp" || ext == "enp" || ext == ".enp" ||
        flt.find("pose") != std::string::npos ||
        ttl.find("pose") != std::string::npos) {
        return FolderCat::Poses;
    }

    // 2. Environments (check BEFORE .elc since Endorphin uses "endorphin LE Environments (*.elc)")
    if (flt.find("environment") != std::string::npos ||
        flt.find(".ele") != std::string::npos ||
        ext == "ele" || ext == ".ele" ||
        ttl.find("environment") != std::string::npos) {
        return FolderCat::Environments;
    }

    // 3. Characters (.elc / .enc or "character" in filter/title)
    if (flt.find(".elc") != std::string::npos ||
        flt.find(".enc") != std::string::npos ||
        ext == "elc" || ext == ".elc" || ext == "enc" || ext == ".enc" ||
        flt.find("character") != std::string::npos ||
        ttl.find("character") != std::string::npos) {
        return FolderCat::Characters;
    }

    // 4. Scenes (.els / .ens or "scene" in filter/title)
    if (flt.find(".els") != std::string::npos ||
        flt.find(".ens") != std::string::npos ||
        ext == "els" || ext == ".els" || ext == "ens" || ext == ".ens" ||
        flt.find("scene") != std::string::npos ||
        ttl.find("scene") != std::string::npos) {
        return FolderCat::Scenes;
    }

    return FolderCat::None;
}

static inline bool dirExistsA(const std::string& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

static inline std::string trimTrailingSlashes(std::string p) {
    while (p.size() > 3 && (p.back() == '\\' || p.back() == '/')) {
        p.pop_back();
    }
    return p;
}

static inline std::string shortFolderLabel(const std::string& dir) {
    if (dir.empty()) return "(Default)";
    size_t slash = dir.find_last_of("\\/");
    std::string leaf = (slash != std::string::npos && slash + 1 < dir.size()) ? dir.substr(slash + 1) : dir;
    if (leaf.size() > 32) leaf = leaf.substr(0, 29) + "...";
    return leaf;
}

static inline std::string& dirRefForCat(FolderCat cat) {
    static std::string empty;
    switch (cat) {
        case FolderCat::Characters:   return g_dirCharacters;
        case FolderCat::Poses:        return g_dirPoses;
        case FolderCat::Environments: return g_dirEnvironments;
        case FolderCat::Scenes:       return g_dirScenes;
        default:                      return empty;
    }
}

// ============================================================================
// INI Persistence (reendo_folders.ini next to endorphin.exe)
// ============================================================================
static void initIniPath() {
    if (!g_iniPath.empty()) return;
    char exePath[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameA(nullptr, exePath, static_cast<DWORD>(sizeof(exePath)));
    if (n > 0) {
        std::string s(exePath, n);
        size_t sl = s.find_last_of("\\/");
        if (sl != std::string::npos) s.resize(sl + 1);
        g_iniPath = s + "reendo_folders.ini";
    } else {
        g_iniPath = "reendo_folders.ini";
    }
}

static void loadSettings() {
    initIniPath();
    g_enabled = (GetPrivateProfileIntA("DefaultFolders", "Enabled", 1, g_iniPath.c_str()) != 0);
    auto readKey = [](const char* key) -> std::string {
        char buf[MAX_PATH * 2] = {};
        DWORD n = GetPrivateProfileStringA("DefaultFolders", key, "", buf, static_cast<DWORD>(sizeof(buf)), g_iniPath.c_str());
        return (n > 0) ? trimTrailingSlashes(std::string(buf, n)) : std::string();
    };
    g_dirCharacters   = readKey("Characters");
    g_dirPoses        = readKey("Poses");
    g_dirEnvironments = readKey("Environments");
    g_dirScenes       = readKey("Scenes");
}

static void saveSettings() {
    initIniPath();
    WritePrivateProfileStringA("DefaultFolders", "Enabled",      g_enabled ? "1" : "0",      g_iniPath.c_str());
    WritePrivateProfileStringA("DefaultFolders", "Characters",   g_dirCharacters.c_str(),    g_iniPath.c_str());
    WritePrivateProfileStringA("DefaultFolders", "Poses",        g_dirPoses.c_str(),         g_iniPath.c_str());
    WritePrivateProfileStringA("DefaultFolders", "Environments", g_dirEnvironments.c_str(),  g_iniPath.c_str());
    WritePrivateProfileStringA("DefaultFolders", "Scenes",       g_dirScenes.c_str(),        g_iniPath.c_str());
}

// ============================================================================
// comdlg32.dll GetOpenFileNameA / GetSaveFileNameA Hook
// ============================================================================
static BOOL runRedirectedFileDialog(LPOPENFILENAMEA lpofn, FnGetFileNameA origFn, bool isSave) {
    if (!origFn) return FALSE;
    if (!lpofn) return origFn(lpofn);

    InterlockedIncrement(&g_stats.dialogsIntercepted);

    FolderCat cat = g_enabled
        ? classifyFileDialog(lpofn->lpstrFilter, lpofn->lpstrDefExt, lpofn->lpstrTitle)
        : FolderCat::None;
    const std::string& customDir = dirRefForCat(cat);
    const bool hasCustomDir = (cat != FolderCat::None && dirExistsA(customDir));
    if (hasCustomDir) InterlockedIncrement(&g_stats.dialogsRedirected);

    // Use our custom Endorphin-themed (#626675) file picker for all standard single-file
    // Open/Save dialogs (including Scene Save As, whose OFN_ENABLETEMPLATE only adds the
    // optional unchecked "Bake data" box — users can click "Windows..." if they ever need Bake).
    const bool isSceneSaveAs = isSave &&
        (classifyFileDialog(lpofn->lpstrFilter, lpofn->lpstrDefExt, lpofn->lpstrTitle) == FolderCat::Scenes);
    const bool canUseThemed =
        ((lpofn->Flags & OFN_ALLOWMULTISELECT) == 0) &&
        (isSceneSaveAs || (lpofn->Flags & (OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE)) == 0);
    if (canUseThemed) {
        std::vector<EndorphinFileDialog::QuickPlace> customPlaces;
        if (dirExistsA(g_dirScenes))       customPlaces.push_back({ "Scenes",       g_dirScenes,       false });
        if (dirExistsA(g_dirCharacters))   customPlaces.push_back({ "Characters",   g_dirCharacters,   false });
        if (dirExistsA(g_dirPoses))        customPlaces.push_back({ "Poses",        g_dirPoses,        false });
        if (dirExistsA(g_dirEnvironments)) customPlaces.push_back({ "Environments", g_dirEnvironments, false });

        auto res = EndorphinFileDialog::showThemedFileDialog(
            lpofn, isSave, hasCustomDir ? customDir : std::string(), customPlaces);
        if (res == EndorphinFileDialog::Result::Confirmed) return TRUE;
        if (res == EndorphinFileDialog::Result::Cancelled) return FALSE;
        // FallbackWindows -> continue below to native Windows Explorer dialog
    }

    // Save caller fields so we never leave dangling pointers or mutated flags
    LPCSTR        origInitialDir = lpofn->lpstrInitialDir;
    DWORD         origFlags      = lpofn->Flags;
    LPOFNHOOKPROC origHook       = lpofn->lpfnHook;

    // Upgrade legacy Windows XP-style MFC file dialogs to modern Windows 10/11 Explorer dialog
    if ((lpofn->Flags & (OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE)) == 0 &&
        (lpofn->Flags & OFN_ENABLEHOOK) != 0) {
        lpofn->Flags   &= ~OFN_ENABLEHOOK;
        lpofn->lpfnHook = nullptr;
    }

    if (!hasCustomDir) {
        BOOL res = origFn(lpofn);
        lpofn->Flags    = origFlags;
        lpofn->lpfnHook = origHook;
        return res;
    }

    char  savedCwd[MAX_PATH * 2] = {};
    DWORD cwdLen = GetCurrentDirectoryA(static_cast<DWORD>(sizeof(savedCwd)), savedCwd);

    std::string dirCopy = customDir;
    lpofn->lpstrInitialDir = dirCopy.c_str();
    lpofn->Flags |= OFN_NOCHANGEDIR;

    if (lpofn->lpstrFile && lpofn->nMaxFile > 4) {
        std::string curFile(lpofn->lpstrFile);
        if (!curFile.empty()) {
            size_t sl = curFile.find_last_of("\\/");
            std::string baseName = (sl != std::string::npos) ? curFile.substr(sl + 1) : curFile;
            if (!baseName.empty()) {
                std::string fullCandidate = dirCopy + "\\" + baseName;
                if (fullCandidate.size() + 1 < lpofn->nMaxFile) {
                    memcpy(lpofn->lpstrFile, fullCandidate.c_str(), fullCandidate.size() + 1);
                } else if (baseName.size() + 1 < lpofn->nMaxFile) {
                    memcpy(lpofn->lpstrFile, baseName.c_str(), baseName.size() + 1);
                }
            } else {
                lpofn->lpstrFile[0] = '\0';
            }
        }
    }

    SetCurrentDirectoryA(dirCopy.c_str());
    BOOL res = origFn(lpofn);
    if (cwdLen > 0) SetCurrentDirectoryA(savedCwd);

    lpofn->lpstrInitialDir = origInitialDir;
    lpofn->Flags           = origFlags;
    lpofn->lpfnHook        = origHook;
    return res;
}

static BOOL WINAPI hook_GetOpenFileNameA(LPOPENFILENAMEA lpofn) {
    return runRedirectedFileDialog(lpofn, g_origGetOpenFileNameA, false);
}

static BOOL WINAPI hook_GetSaveFileNameA(LPOPENFILENAMEA lpofn) {
    return runRedirectedFileDialog(lpofn, g_origGetSaveFileNameA, true);
}

static uint8_t* allocLocalTramp(size_t bytes) {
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

static bool installHotpatch5(void* targetFn, void* hookFn, void** outOrig) {
    if (!targetFn || !hookFn || !outOrig) return false;
    const uint8_t* b = reinterpret_cast<const uint8_t*>(targetFn);
    // Standard 32-bit Windows DLL hotpatchable prologue: mov edi, edi; push ebp; mov ebp, esp
    static const uint8_t kStdPrologue[5] = { 0x8B, 0xFF, 0x55, 0x8B, 0xEC };
    if (memcmp(b, kStdPrologue, 5) != 0) return false;

    uint8_t* tramp = allocLocalTramp(10);
    if (!tramp) return false;
    memcpy(tramp, b, 5);
    tramp[5] = 0xE9;
    int32_t backRel = static_cast<int32_t>((reinterpret_cast<uintptr_t>(targetFn) + 5) -
                                           (reinterpret_cast<uintptr_t>(tramp) + 10));
    memcpy(tramp + 6, &backRel, 4);
    FlushInstructionCache(GetCurrentProcess(), tramp, 10);

    DWORD oldProt = 0;
    if (!VirtualProtect(targetFn, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    uint8_t* dst = reinterpret_cast<uint8_t*>(targetFn);
    dst[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(hookFn) -
                                       (reinterpret_cast<uintptr_t>(targetFn) + 5));
    memcpy(dst + 1, &rel, 4);
    DWORD dummy = 0;
    VirtualProtect(targetFn, 5, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), targetFn, 5);

    *outOrig = tramp;
    return true;
}

// ============================================================================
// Native Folder Picker (Modern IFileOpenDialog with SHBrowseForFolderA fallback)
// ============================================================================
static bool pickFolderDialog(HWND owner, const char* title, const std::string& initialDir, std::string& outDir) {
    bool picked = false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = (hrInit == S_OK || hrInit == S_FALSE);

    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dlg));
    if (SUCCEEDED(hr) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        if (title && title[0]) {
            WCHAR wTitle[256] = {};
            MultiByteToWideChar(CP_ACP, 0, title, -1, wTitle, 256);
            dlg->SetTitle(wTitle);
        }
        if (dirExistsA(initialDir)) {
            WCHAR wInit[MAX_PATH * 2] = {};
            MultiByteToWideChar(CP_ACP, 0, initialDir.c_str(), -1, wInit, MAX_PATH * 2);
            typedef HRESULT (WINAPI *FnSHCreateItemFromParsingName)(PCWSTR, IBindCtx*, REFIID, void**);
            HMODULE hShell32 = GetModuleHandleA("shell32.dll");
            auto fnCreateItem = hShell32
                ? reinterpret_cast<FnSHCreateItemFromParsingName>(GetProcAddress(hShell32, "SHCreateItemFromParsingName"))
                : nullptr;
            IShellItem* initItem = nullptr;
            if (fnCreateItem && SUCCEEDED(fnCreateItem(wInit, nullptr, IID_PPV_ARGS(&initItem))) && initItem) {
                dlg->SetFolder(initItem);
                initItem->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* resItem = nullptr;
            if (SUCCEEDED(dlg->GetResult(&resItem)) && resItem) {
                PWSTR wPath = nullptr;
                if (SUCCEEDED(resItem->GetDisplayName(SIGDN_FILESYSPATH, &wPath)) && wPath) {
                    char aPath[MAX_PATH * 2] = {};
                    WideCharToMultiByte(CP_ACP, 0, wPath, -1, aPath, static_cast<int>(sizeof(aPath)), nullptr, nullptr);
                    CoTaskMemFree(wPath);
                    if (aPath[0]) {
                        outDir = trimTrailingSlashes(aPath);
                        picked = true;
                    }
                }
                resItem->Release();
            }
        }
        dlg->Release();
        if (shouldUninit) CoUninitialize();
        return picked;
    }

    if (shouldUninit) CoUninitialize();

    // Fallback: SHBrowseForFolderA
    BROWSEINFOA bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = title ? title : "Select Default Folder";
    bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        char aPath[MAX_PATH * 2] = {};
        if (SHGetPathFromIDListA(pidl, aPath) && aPath[0]) {
            outDir = trimTrailingSlashes(aPath);
            picked = true;
        }
        CoTaskMemFree(pidl);
    }
    return picked;
}

// ============================================================================
// Options -> Default Folders Submenu Injection & WndProc Handler
// ============================================================================
static HMENU findOptionsSubMenu(HMENU hMainMenu) {
    if (!hMainMenu) return nullptr;
    int count = GetMenuItemCount(hMainMenu);
    if (count <= 0) return nullptr;
    for (int i = 0; i < count; ++i) {
        char buf[128] = {};
        if (GetMenuStringA(hMainMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION) > 0) {
            std::string clean;
            for (const char* p = buf; *p; ++p) {
                if (*p != '&') clean.push_back(*p);
            }
            if (_stricmp(clean.c_str(), "Options") == 0) {
                return GetSubMenu(hMainMenu, i);
            }
        }
    }
    // Fallback: in Endorphin's menu bar (File..Simulation | Options | Help), Options is second-to-last
    if (count >= 4) {
        return GetSubMenu(hMainMenu, count - 2);
    }
    return nullptr;
}

static void refreshFoldersSubMenuLabels() {
    if (!g_foldersSubMenu) return;
    auto setLabel = [](UINT id, const char* prefix, const std::string& dir) {
        std::string txt = std::string(prefix) + ": " + shortFolderLabel(dir) + "...";
        MENUITEMINFOA mii = {};
        mii.cbSize     = sizeof(mii);
        mii.fMask      = MIIM_STRING | MIIM_STATE;
        mii.fState     = MFS_ENABLED;
        mii.dwTypeData = const_cast<char*>(txt.c_str());
        SetMenuItemInfoA(g_foldersSubMenu, id, FALSE, &mii);
    };
    setLabel(kCmdSetCharsFolder,  "Characters Folder",   g_dirCharacters);
    setLabel(kCmdSetPosesFolder,  "Poses Folder",        g_dirPoses);
    setLabel(kCmdSetEnvFolder,    "Environments Folder", g_dirEnvironments);
    setLabel(kCmdSetScenesFolder, "Scenes Folder",       g_dirScenes);

    MENUITEMINFOA tog = {};
    tog.cbSize = sizeof(tog);
    tog.fMask  = MIIM_STATE;
    tog.fState = MFS_ENABLED | (g_enabled ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfoA(g_foldersSubMenu, kCmdToggleEnabled, FALSE, &tog);

    MENUITEMINFOA clr = {};
    clr.cbSize = sizeof(clr);
    clr.fMask  = MIIM_STATE;
    bool hasAny = !g_dirCharacters.empty() || !g_dirPoses.empty() || !g_dirEnvironments.empty() || !g_dirScenes.empty();
    clr.fState = hasAny ? MFS_ENABLED : MFS_GRAYED;
    SetMenuItemInfoA(g_foldersSubMenu, kCmdClearAll, FALSE, &clr);
}

static void injectDefaultFoldersMenu(HWND hWnd, HMENU hMainMenu) {
    if (!hMainMenu) return;
    HMENU optMenu = findOptionsSubMenu(hMainMenu);
    if (!optMenu) return;

    // Remove the legacy "Version Control..." item (unused in LE)
    for (int i = GetMenuItemCount(optMenu) - 1; i >= 0; --i) {
        char buf[128] = {};
        if (GetMenuStringA(optMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION) > 0) {
            std::string low = toLowerAscii(buf);
            if (low.find("version control") != std::string::npos) {
                DeleteMenu(optMenu, static_cast<UINT>(i), MF_BYPOSITION);
            }
        }
    }

    // Already injected into this Options menu?
    if (GetMenuState(optMenu, kCmdSetCharsFolder, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        // Locate existing submenu handle if needed
        if (!g_foldersSubMenu) {
            int n = GetMenuItemCount(optMenu);
            for (int i = 0; i < n; ++i) {
                HMENU sub = GetSubMenu(optMenu, i);
                if (sub && GetMenuState(sub, kCmdSetCharsFolder, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
                    g_foldersSubMenu = sub;
                    break;
                }
            }
        }
        refreshFoldersSubMenuLabels();
        return;
    }

    HMENU sub = CreatePopupMenu();
    if (!sub) return;
    AppendMenuA(sub, MF_STRING, kCmdSetCharsFolder,  "Characters Folder: (Default)...");
    AppendMenuA(sub, MF_STRING, kCmdSetPosesFolder,  "Poses Folder: (Default)...");
    AppendMenuA(sub, MF_STRING, kCmdSetEnvFolder,    "Environments Folder: (Default)...");
    AppendMenuA(sub, MF_STRING, kCmdSetScenesFolder, "Scenes Folder: (Default)...");
    AppendMenuA(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(sub, MF_STRING, kCmdToggleEnabled,   "Always Open Custom Folders");
    AppendMenuA(sub, MF_STRING, kCmdClearAll,        "Clear All Default Folders");

    AppendMenuA(optMenu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(sub), "Default &Folders");
    g_foldersSubMenu = sub;
    refreshFoldersSubMenuLabels();
    if (hWnd && IsWindow(hWnd)) DrawMenuBar(hWnd);
}

static void handleFolderMenuCommand(HWND hWnd, UINT cmd) {
    auto doPick = [&](FolderCat cat, const char* title) {
        std::string& slot = dirRefForCat(cat);
        std::string chosen;
        if (pickFolderDialog(hWnd, title, slot, chosen) && !chosen.empty()) {
            slot = chosen;
            g_enabled = true;
            saveSettings();
            refreshFoldersSubMenuLabels();
        }
    };

    switch (cmd) {
        case kCmdSetCharsFolder:
            doPick(FolderCat::Characters, "Select Default Characters Folder (.elc)");
            break;
        case kCmdSetPosesFolder:
            doPick(FolderCat::Poses, "Select Default Poses Folder (.elp)");
            break;
        case kCmdSetEnvFolder:
            doPick(FolderCat::Environments, "Select Default Environments Folder");
            break;
        case kCmdSetScenesFolder:
            doPick(FolderCat::Scenes, "Select Default Scenes Folder (.els)");
            break;
        case kCmdToggleEnabled:
            g_enabled = !g_enabled;
            saveSettings();
            refreshFoldersSubMenuLabels();
            break;
        case kCmdClearAll:
            g_dirCharacters.clear();
            g_dirPoses.clear();
            g_dirEnvironments.clear();
            g_dirScenes.clear();
            saveSettings();
            refreshFoldersSubMenuLabels();
            break;
        default:
            break;
    }
}

static bool handleCommandIfOurs(HWND hWnd, UINT cmd) {
    if (cmd >= kCmdSetCharsFolder && cmd <= kCmdClearAll) {
        handleFolderMenuCommand(hWnd, cmd);
        return true;
    }
    return false;
}

static void onInitMenuPopup(HMENU hPopup) {
    if (!hPopup) return;
    if (hPopup == g_foldersSubMenu ||
        GetMenuState(hPopup, kCmdSetCharsFolder, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        refreshFoldersSubMenuLabels();
    }
}

static void onSetMenu(HWND hWnd, HMENU hMenu) {
    if (!hWnd || !IsWindow(hWnd) || !hMenu) return;
    g_mainHwnd = hWnd;
    g_stats.wndHooked = true;
    EndorphinFileDialog::installStdDialogThemer();
    EndorphinFileDialog::themeMainWindowFrame(hWnd);
    injectDefaultFoldersMenu(hWnd, hMenu);
}

static void install() {
    if (g_stats.active) return;
    loadSettings();

    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    if (hComDlg) {
        void* pOpen = reinterpret_cast<void*>(GetProcAddress(hComDlg, "GetOpenFileNameA"));
        void* pSave = reinterpret_cast<void*>(GetProcAddress(hComDlg, "GetSaveFileNameA"));
        void* origOpen = nullptr;
        void* origSave = nullptr;
        if (installHotpatch5(pOpen, reinterpret_cast<void*>(&hook_GetOpenFileNameA), &origOpen)) {
            g_origGetOpenFileNameA = reinterpret_cast<FnGetFileNameA>(origOpen);
            g_stats.hookOpenOk = true;
        }
        if (installHotpatch5(pSave, reinterpret_cast<void*>(&hook_GetSaveFileNameA), &origSave)) {
            g_origGetSaveFileNameA = reinterpret_cast<FnGetFileNameA>(origSave);
            g_stats.hookSaveOk = true;
        }
    }

    // Attach to CMainFrame menu immediately if already created
    static constexpr uintptr_t kPtrMainFrameLocal = 0x00B387C8;
    void* frame = *reinterpret_cast<void* const*>(kPtrMainFrameLocal);
    if (frame) {
        HWND hWnd = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(frame) + 0x20);
        if (hWnd && IsWindow(hWnd)) {
            HMENU hMain = GetMenu(hWnd);
            if (hMain) onSetMenu(hWnd, hMain);
        }
    }

    g_stats.active = (g_stats.hookOpenOk || g_stats.hookSaveOk);
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "defaultFolders: active=%d openHook=%d saveHook=%d wndHook=%d intercepted=%ld redirected=%ld",
             g_stats.active ? 1 : 0,
             g_stats.hookOpenOk ? 1 : 0,
             g_stats.hookSaveOk ? 1 : 0,
             g_stats.wndHooked ? 1 : 0,
             g_stats.dialogsIntercepted,
             g_stats.dialogsRedirected);
}

} // namespace EndorphinDefaultFolders
