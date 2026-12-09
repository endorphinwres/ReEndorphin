#pragma once

// Background GitHub Releases auto-updater for ReEndorphin (zero extra .lib dependencies).
// Checks https://api.github.com/repos/endorphinwres/ReEndorphin/releases/latest asynchronously
// on startup via winhttp.dll. If a newer version is available, prompts the user, downloads
// ReEndorphin-Release.zip with a live progress bar, stages a safe post-exit updater script
// (UAC-aware if installed in Program Files), gracefully closes Endorphin, swaps the files,
// and relaunches Endorphin.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef REENDO_VERSION
#define REENDO_VERSION "1.0.18"
#endif

namespace EndorphinUpdater {

static const wchar_t kGitHubHost[]      = L"api.github.com";
static const wchar_t kLatestPath[]      = L"/repos/endorphinwres/ReEndorphin/releases/latest";
static const char    kReleaseAsset[]    = "ReEndorphin-Release.zip";

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool valid = false;
};

static inline SemVer parseSemVer(const char* s) {
    SemVer v;
    if (!s) return v;
    while (*s == ' ' || *s == '\t' || *s == 'v' || *s == 'V') ++s;
    if (*s < '0' || *s > '9') return v;
    char* p = nullptr;
    unsigned long maj = strtoul(s, &p, 10);
    if (!p || p == s) return v;
    unsigned long min = 0, pat = 0;
    if (*p == '.') {
        char* p2 = nullptr;
        min = strtoul(p + 1, &p2, 10);
        if (p2 && p2 != p + 1) {
            p = p2;
            if (*p == '.') {
                char* p3 = nullptr;
                pat = strtoul(p + 1, &p3, 10);
                if (p3 && p3 != p + 1) p = p3;
            }
        }
    }
    v.major = static_cast<int>(maj);
    v.minor = static_cast<int>(min);
    v.patch = static_cast<int>(pat);
    v.valid = true;
    return v;
}

static inline bool isNewerVersion(const char* remoteTag, const char* currentVer) {
    SemVer r = parseSemVer(remoteTag);
    SemVer c = parseSemVer(currentVer);
    if (!r.valid || !c.valid) return false;
    if (r.major != c.major) return r.major > c.major;
    if (r.minor != c.minor) return r.minor > c.minor;
    return r.patch > c.patch;
}

// Minimal JSON string field extractor (handles \" and \/ escapes)
static inline bool extractJsonStringValue(const std::string& json, const char* key, size_t startPos,
                                          std::string& outVal, size_t* outEndPos = nullptr) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle, startPos);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    outVal.clear();
    while (pos < json.size()) {
        char ch = json[pos++];
        if (ch == '\\' && pos < json.size()) {
            char esc = json[pos++];
            if (esc == '"' || esc == '\\' || esc == '/') outVal.push_back(esc);
            else if (esc == 'n') outVal.push_back('\n');
            else if (esc == 'r') outVal.push_back('\r');
            else if (esc == 't') outVal.push_back('\t');
            else outVal.push_back(esc);
        } else if (ch == '"') {
            if (outEndPos) *outEndPos = pos;
            return true;
        } else {
            outVal.push_back(ch);
        }
    }
    return false;
}

struct ReleaseInfo {
    std::string tagName;
    std::string downloadUrl;
};

static inline bool parseLatestReleaseJson(const std::string& json, ReleaseInfo& out) {
    out = {};
    if (!extractJsonStringValue(json, "tag_name", 0, out.tagName)) return false;

    // Find the browser_download_url ending with ReEndorphin-Release.zip
    size_t searchPos = 0;
    std::string url;
    size_t endPos = 0;
    const size_t assetLen = strlen(kReleaseAsset);
    while (extractJsonStringValue(json, "browser_download_url", searchPos, url, &endPos)) {
        if (url.size() >= assetLen &&
            _stricmp(url.c_str() + (url.size() - assetLen), kReleaseAsset) == 0) {
            out.downloadUrl = url;
            return true;
        }
        searchPos = endPos;
    }
    return false;
}

struct WinHttpApi {
    HMODULE hMod = nullptr;

    typedef HINTERNET (WINAPI *FnOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
    typedef HINTERNET (WINAPI *FnConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
    typedef HINTERNET (WINAPI *FnOpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
    typedef BOOL      (WINAPI *FnSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
    typedef BOOL      (WINAPI *FnReceiveResponse)(HINTERNET, LPVOID);
    typedef BOOL      (WINAPI *FnQueryHeaders)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
    typedef BOOL      (WINAPI *FnQueryDataAvailable)(HINTERNET, LPDWORD);
    typedef BOOL      (WINAPI *FnReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
    typedef BOOL      (WINAPI *FnCloseHandle)(HINTERNET);
    typedef BOOL      (WINAPI *FnSetTimeouts)(HINTERNET, int, int, int, int);
    typedef BOOL      (WINAPI *FnCrackUrl)(LPCWSTR, DWORD, DWORD, LPURL_COMPONENTS);

    FnOpen               open               = nullptr;
    FnConnect            connect            = nullptr;
    FnOpenRequest        openRequest        = nullptr;
    FnSendRequest        sendRequest        = nullptr;
    FnReceiveResponse    receiveResponse    = nullptr;
    FnQueryHeaders       queryHeaders       = nullptr;
    FnQueryDataAvailable queryDataAvailable = nullptr;
    FnReadData           readData           = nullptr;
    FnCloseHandle        closeHandle        = nullptr;
    FnSetTimeouts        setTimeouts        = nullptr;
    FnCrackUrl           crackUrl           = nullptr;

    bool load() {
        if (open) return true;
        hMod = LoadLibraryA("winhttp.dll");
        if (!hMod) return false;
        open               = reinterpret_cast<FnOpen>(GetProcAddress(hMod, "WinHttpOpen"));
        connect            = reinterpret_cast<FnConnect>(GetProcAddress(hMod, "WinHttpConnect"));
        openRequest        = reinterpret_cast<FnOpenRequest>(GetProcAddress(hMod, "WinHttpOpenRequest"));
        sendRequest        = reinterpret_cast<FnSendRequest>(GetProcAddress(hMod, "WinHttpSendRequest"));
        receiveResponse    = reinterpret_cast<FnReceiveResponse>(GetProcAddress(hMod, "WinHttpReceiveResponse"));
        queryHeaders       = reinterpret_cast<FnQueryHeaders>(GetProcAddress(hMod, "WinHttpQueryHeaders"));
        queryDataAvailable = reinterpret_cast<FnQueryDataAvailable>(GetProcAddress(hMod, "WinHttpQueryDataAvailable"));
        readData           = reinterpret_cast<FnReadData>(GetProcAddress(hMod, "WinHttpReadData"));
        closeHandle        = reinterpret_cast<FnCloseHandle>(GetProcAddress(hMod, "WinHttpCloseHandle"));
        setTimeouts        = reinterpret_cast<FnSetTimeouts>(GetProcAddress(hMod, "WinHttpSetTimeouts"));
        crackUrl           = reinterpret_cast<FnCrackUrl>(GetProcAddress(hMod, "WinHttpCrackUrl"));
        return (open && connect && openRequest && sendRequest && receiveResponse &&
                queryHeaders && queryDataAvailable && readData && closeHandle &&
                setTimeouts && crackUrl);
    }
};

static bool fetchLatestReleaseInfo(WinHttpApi& api, ReleaseInfo& out) {
    if (!api.load()) return false;
    HINTERNET hSess = api.open(L"ReEndorphin/" L"" REENDO_VERSION,
                               WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    api.setTimeouts(hSess, 5000, 5000, 5000, 8000);

    HINTERNET hConn = api.connect(hSess, kGitHubHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) { api.closeHandle(hSess); return false; }

    HINTERNET hReq = api.openRequest(hConn, L"GET", kLatestPath, nullptr,
                                     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     WINHTTP_FLAG_SECURE);
    if (!hReq) { api.closeHandle(hConn); api.closeHandle(hSess); return false; }

    const wchar_t* hdrs = L"Accept: application/vnd.github+json\r\n";
    bool ok = false;
    std::string body;
    if (api.sendRequest(hReq, hdrs, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        api.receiveResponse(hReq, nullptr)) {
        DWORD status = 0, statusSize = sizeof(status);
        if (api.queryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            for (;;) {
                DWORD avail = 0;
                if (!api.queryDataAvailable(hReq, &avail) || avail == 0) break;
                if (body.size() + avail > 512 * 1024) break;
                size_t oldSz = body.size();
                body.resize(oldSz + avail);
                DWORD got = 0;
                if (!api.readData(hReq, &body[oldSz], avail, &got) || got == 0) {
                    body.resize(oldSz);
                    break;
                }
                body.resize(oldSz + got);
            }
            ok = parseLatestReleaseJson(body, out);
        }
    }

    api.closeHandle(hReq);
    api.closeHandle(hConn);
    api.closeHandle(hSess);
    return ok;
}

#ifndef REENDO_UPDATER_CORE_ONLY

struct UpdaterStats {
    bool active = false;
    volatile LONG checked = 0;
    volatile LONG updateFound = 0;
    volatile LONG updateApplied = 0;
};
static UpdaterStats g_stats;

static HANDLE  g_thread    = nullptr;
static HANDLE  g_stopEvent = nullptr;
static HMODULE g_selfDll   = nullptr;

class DownloadProgressWnd {
public:
    ~DownloadProgressWnd() { close(); }

    void open(const char* versionTag) {
        static bool s_reg = false;
        if (!s_reg) {
            WNDCLASSA wc = {};
            wc.lpfnWndProc = DefWindowProcA;
            wc.hInstance = GetModuleHandleA(nullptr);
            wc.hCursor = LoadCursorA(nullptr, IDC_WAIT);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = "ReEndoUpdateProgress";
            RegisterClassA(&wc);
            s_reg = true;
        }
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        int w = 380, h = 112;
        char title[96];
        snprintf(title, sizeof(title), "ReEndorphin Updater (%s)", versionTag);
        m_hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
                                 "ReEndoUpdateProgress", title,
                                 WS_POPUP | WS_CAPTION | WS_VISIBLE,
                                 (sw - w) / 2, (sh - h) / 2, w, h,
                                 nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
        if (!m_hwnd) return;
        m_font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
        HFONT f = m_font ? m_font : reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        m_lbl = CreateWindowExA(0, "STATIC", "Downloading ReEndorphin update...",
                                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                                16, 14, 344, 18, m_hwnd, nullptr, GetModuleHandleA(nullptr), nullptr);
        m_bar = CreateWindowExA(0, "msctls_progress32", "",
                                WS_CHILD | WS_VISIBLE | 0x0001 /*PBS_SMOOTH*/,
                                16, 40, 344, 20, m_hwnd, nullptr, GetModuleHandleA(nullptr), nullptr);
        if (m_lbl) SendMessageA(m_lbl, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        if (m_bar) SendMessageA(m_bar, 0x0406 /*PBM_SETRANGE32*/, 0, 100);
        pump();
    }

    void update(uint64_t got, uint64_t total) {
        if (!m_hwnd) return;
        char txt[128];
        if (total > 0) {
            int pct = static_cast<int>((got * 100u) / total);
            if (pct > 100) pct = 100;
            snprintf(txt, sizeof(txt), "Downloading update... %.0f KB / %.0f KB (%d%%)",
                     static_cast<double>(got) / 1024.0, static_cast<double>(total) / 1024.0, pct);
            if (m_bar) SendMessageA(m_bar, 0x0402 /*PBM_SETPOS*/, static_cast<WPARAM>(pct), 0);
        } else {
            snprintf(txt, sizeof(txt), "Downloading update... %.0f KB", static_cast<double>(got) / 1024.0);
        }
        if (m_lbl) SetWindowTextA(m_lbl, txt);
        pump();
    }

    void close() {
        if (m_hwnd) { DestroyWindow(m_hwnd); m_hwnd = nullptr; }
        m_lbl = nullptr;
        m_bar = nullptr;
        if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    }

private:
    void pump() {
        MSG msg = {};
        while (m_hwnd && PeekMessageA(&msg, m_hwnd, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    HWND  m_hwnd = nullptr;
    HWND  m_lbl  = nullptr;
    HWND  m_bar  = nullptr;
    HFONT m_font = nullptr;
};

static bool downloadFileHttps(WinHttpApi& api, const std::string& urlAnsi,
                              const std::string& destPath, DownloadProgressWnd& prog) {
    int wlen = MultiByteToWideChar(CP_UTF8, 0, urlAnsi.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wurl(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, urlAnsi.c_str(), -1, &wurl[0], wlen);
    wurl.resize(static_cast<size_t>(wlen - 1));

    wchar_t host[256] = {};
    wchar_t path[1024] = {};
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
    if (!api.crackUrl(wurl.c_str(), 0, 0, &uc)) return false;

    HINTERNET hSess = api.open(L"ReEndorphin/" L"" REENDO_VERSION,
                               WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    api.setTimeouts(hSess, 8000, 8000, 15000, 30000);

    HINTERNET hConn = api.connect(hSess, host, uc.nPort, 0);
    if (!hConn) { api.closeHandle(hSess); return false; }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = api.openRequest(hConn, L"GET", path, nullptr,
                                     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { api.closeHandle(hConn); api.closeHandle(hSess); return false; }

    bool ok = false;
    if (api.sendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        api.receiveResponse(hReq, nullptr)) {
        DWORD status = 0, statusSize = sizeof(status);
        if (api.queryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            DWORD contentLen = 0, clSize = sizeof(contentLen);
            api.queryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &contentLen, &clSize, WINHTTP_NO_HEADER_INDEX);

            HANDLE hFile = CreateFileA(destPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                uint8_t buf[32768];
                uint64_t totalGot = 0;
                uint8_t magic[4] = {};
                bool readOk = true;
                for (;;) {
                    DWORD avail = 0;
                    if (!api.queryDataAvailable(hReq, &avail)) { readOk = false; break; }
                    if (avail == 0) break;
                    DWORD toRead = (avail < sizeof(buf)) ? avail : static_cast<DWORD>(sizeof(buf));
                    DWORD got = 0;
                    if (!api.readData(hReq, buf, toRead, &got)) { readOk = false; break; }
                    if (got == 0) break;
                    if (totalGot < 4) {
                        for (DWORD i = 0; i < got && (totalGot + i) < 4; ++i) {
                            magic[totalGot + i] = buf[i];
                        }
                    }
                    DWORD written = 0;
                    if (!WriteFile(hFile, buf, got, &written, nullptr) || written != got) {
                        readOk = false;
                        break;
                    }
                    totalGot += got;
                    prog.update(totalGot, contentLen);
                }
                CloseHandle(hFile);
                // Verify valid ZIP signature (PK\x03\x04) and non-trivial size
                ok = readOk && totalGot > 1024 &&
                     magic[0] == 'P' && magic[1] == 'K' && magic[2] == 0x03 && magic[3] == 0x04;
                if (!ok) DeleteFileA(destPath.c_str());
            }
        }
    }

    api.closeHandle(hReq);
    api.closeHandle(hConn);
    api.closeHandle(hSess);
    return ok;
}

static bool isProcessElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) || !tok) return false;
    TOKEN_ELEVATION elev = {};
    DWORD sz = 0;
    bool elevated = GetTokenInformation(tok, TokenElevation, &elev, sizeof(elev), &sz) && elev.TokenIsElevated != 0;
    CloseHandle(tok);
    return elevated;
}

static bool pathStartsWithEnvDir(const std::string& path, const char* envVar) {
    char envBuf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableA(envVar, envBuf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    size_t len = strlen(envBuf);
    if (path.size() < len) return false;
    if (_strnicmp(path.c_str(), envBuf, len) != 0) return false;
    return (path.size() == len || path[len] == '\\' || path[len] == '/');
}

static bool needsAdminElevation(const std::string& binDir) {
    if (isProcessElevated()) return false;
    // 32-bit Endorphin has no UAC manifest, so Windows VirtualStore silently redirects
    // CreateFileA writes inside Program Files and fools a write-probe! Always elevate there.
    if (pathStartsWithEnvDir(binDir, "ProgramFiles") ||
        pathStartsWithEnvDir(binDir, "ProgramFiles(x86)") ||
        pathStartsWithEnvDir(binDir, "ProgramW6432")) {
        return true;
    }
    std::string probe = binDir + "\\.reendo_upd_probe.tmp";
    HANDLE h = CreateFileA(probe.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return true;
    CloseHandle(h);
    return false;
}

static void closeEndorphinGracefully() {
    struct CloseCtx { DWORD pid; HWND mainWnd; } ctx = { GetCurrentProcessId(), nullptr };
    // 1. First dismiss any owned modal dialogs (like "Getting Started") that block main WM_CLOSE
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<CloseCtx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != c->pid || !IsWindowVisible(h)) return TRUE;
        if (GetWindow(h, GW_OWNER) != nullptr) {
            char title[128] = {};
            GetWindowTextA(h, title, sizeof(title));
            if (strstr(title, "Getting Started") || strstr(title, "ReEndorphin")) {
                PostMessageA(h, WM_CLOSE, 0, 0);
            }
        } else {
            char title[128] = {};
            GetWindowTextA(h, title, sizeof(title));
            if (strstr(title, "endorphin") || strstr(title, "Endorphin")) {
                c->mainWnd = h;
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    if (ctx.mainWnd) {
        Sleep(150);
        PostMessageA(ctx.mainWnd, WM_CLOSE, 0, 0);
    }
}

static bool launchPostExitUpdater(const std::string& zipPath, const std::string& binDir, const std::string& exePath) {
    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) == 0) return false;
    std::string workDir = std::string(tempDir) + "ReEndo_Update";
    CreateDirectoryA(workDir.c_str(), nullptr);
    std::string scriptPath = workDir + "\\apply_update.ps1";

    // Escape single quotes for PowerShell single-quoted string literals
    auto psQuote = [](const std::string& s) {
        std::string out = "'";
        for (char c : s) {
            if (c == '\'') out += "''";
            else out.push_back(c);
        }
        out.push_back('\'');
        return out;
    };

    char pidStr[32];
    snprintf(pidStr, sizeof(pidStr), "%lu", static_cast<unsigned long>(GetCurrentProcessId()));

    std::string script;
    script += "$ErrorActionPreference = 'Stop'\r\n";
    script += "$targetPid = " + std::string(pidStr) + "\r\n";
    script += "$zipPath   = " + psQuote(zipPath) + "\r\n";
    script += "$binDir    = " + psQuote(binDir) + "\r\n";
    script += "$exePath   = " + psQuote(exePath) + "\r\n";
    script += "$stageDir  = Join-Path " + psQuote(workDir) + " ('stage_' + [guid]::NewGuid().ToString('N'))\r\n";
    script += "try {\r\n";
    // Wait until Endorphin actually exits (prompt user if still open after 15s)
    script += "  $waited = 0\r\n";
    script += "  while (Get-Process -Id $targetPid -ErrorAction SilentlyContinue) {\r\n";
    script += "    Start-Sleep -Milliseconds 300\r\n";
    script += "    $waited += 300\r\n";
    script += "    if ($waited -ge 15000) {\r\n";
    script += "      Stop-Process -Id $targetPid -Force -ErrorAction SilentlyContinue\r\n";
    script += "      Start-Sleep -Milliseconds 500\r\n";
    script += "      break\r\n";
    script += "    }\r\n";
    script += "  }\r\n";
    script += "  Start-Sleep -Milliseconds 500\r\n";
    // Extract using .NET ZipFile with explicit overwrite=$true into a fresh unique folder (avoids Expand-Archive ExtractToFile bug)
    script += "  New-Item -ItemType Directory -Path $stageDir -Force | Out-Null\r\n";
    script += "  Add-Type -AssemblyName System.IO.Compression.FileSystem\r\n";
    script += "  $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)\r\n";
    script += "  try {\r\n";
    script += "    foreach ($entry in $zip.Entries) {\r\n";
    script += "      if ([string]::IsNullOrEmpty($entry.Name)) { continue }\r\n";
    script += "      $dst = Join-Path $stageDir $entry.Name\r\n";
    script += "      [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dst, $true)\r\n";
    script += "    }\r\n";
    script += "  } finally { $zip.Dispose() }\r\n";
    // Copy with retry in case antivirus or Windows briefly holds opengl32.dll handle
    script += "  $files = @('opengl32.dll','ReEndo_GettingStarted.html','ReEndo_Logo.png','ReEndo.ico')\r\n";
    script += "  foreach ($f in $files) {\r\n";
    script += "    $src = Join-Path $stageDir $f\r\n";
    script += "    if (-not (Test-Path $src)) { continue }\r\n";
    script += "    $dst = Join-Path $binDir $f\r\n";
    script += "    $copied = $false\r\n";
    script += "    for ($try = 0; $try -lt 12; $try++) {\r\n";
    script += "      try { Copy-Item $src $dst -Force; $copied = $true; break } catch { Start-Sleep -Milliseconds 400 }\r\n";
    script += "    }\r\n";
    script += "    if (-not $copied) { Copy-Item $src $dst -Force }\r\n";
    script += "  }\r\n";
    script += "  Start-Process -FilePath $exePath -WorkingDirectory $binDir\r\n";
    script += "} catch {\r\n";
    script += "  Add-Type -AssemblyName System.Windows.Forms\r\n";
    script += "  [System.Windows.Forms.MessageBox]::Show(\"Update failed: $($_.Exception.Message)\", 'ReEndorphin Updater') | Out-Null\r\n";
    script += "} finally {\r\n";
    script += "  Remove-Item $stageDir -Recurse -Force -ErrorAction SilentlyContinue\r\n";
    script += "  Remove-Item $zipPath -Force -ErrorAction SilentlyContinue\r\n";
    script += "}\r\n";

    FILE* fp = nullptr;
    if (fopen_s(&fp, scriptPath.c_str(), "wb") != 0 || !fp) return false;
    fwrite(script.data(), 1, script.size(), fp);
    fclose(fp);

    std::string params = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + scriptPath + "\"";
    const char* verb = needsAdminElevation(binDir) ? "runas" : "open";
    HINSTANCE res = ShellExecuteA(nullptr, verb, "powershell.exe", params.c_str(), workDir.c_str(), SW_HIDE);
    return reinterpret_cast<intptr_t>(res) > 32;
}

static DWORD WINAPI updaterThreadProc(LPVOID) {
    // Wait 2.5s so Endorphin's window finishes initializing first (zero startup impact)
    if (WaitForSingleObject(g_stopEvent, 2500) != WAIT_TIMEOUT) return 0;

    WinHttpApi api;
    ReleaseInfo info;
    InterlockedIncrement(&g_stats.checked);
    if (!fetchLatestReleaseInfo(api, info)) return 0;
    if (!isNewerVersion(info.tagName.c_str(), REENDO_VERSION)) return 0;

    InterlockedIncrement(&g_stats.updateFound);
    if (WaitForSingleObject(g_stopEvent, 0) != WAIT_TIMEOUT) return 0;

    char prompt[512];
    snprintf(prompt, sizeof(prompt),
             "A new version of ReEndorphin is available!\n\n"
             "Current version: v%s\n"
             "Latest version:  %s\n\n"
             "Download and install the update now?\n"
             "(Endorphin will close and relaunch automatically to apply it.)",
             REENDO_VERSION, info.tagName.c_str());

    int choice = MessageBoxA(nullptr, prompt, "ReEndorphin Update Available",
                             MB_YESNO | MB_ICONINFORMATION | MB_TOPMOST);
    if (choice != IDYES) return 0;

    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) == 0) return 0;
    std::string workDir = std::string(tempDir) + "ReEndo_Update";
    CreateDirectoryA(workDir.c_str(), nullptr);
    std::string zipPath = workDir + "\\" + kReleaseAsset;

    DownloadProgressWnd prog;
    prog.open(info.tagName.c_str());
    bool dlOk = downloadFileHttps(api, info.downloadUrl, zipPath, prog);
    prog.close();

    if (!dlOk) {
        MessageBoxA(nullptr,
                    "Failed to download the update from GitHub.\n"
                    "You can download it manually from:\n"
                    "https://github.com/endorphinwres/ReEndorphin/releases",
                    "ReEndorphin Updater", MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 0;
    }

    char dllPath[MAX_PATH * 2] = {};
    char exePath[MAX_PATH * 2] = {};
    GetModuleFileNameA(g_selfDll, dllPath, static_cast<DWORD>(sizeof(dllPath)));
    GetModuleFileNameA(nullptr, exePath, static_cast<DWORD>(sizeof(exePath)));
    std::string binDir(dllPath);
    size_t sl = binDir.find_last_of("\\/");
    if (sl != std::string::npos) binDir.resize(sl);

    if (!launchPostExitUpdater(zipPath, binDir, exePath)) {
        MessageBoxA(nullptr,
                    "Could not launch the update installer.\n"
                    "Please extract the downloaded zip manually from:\n"
                    "https://github.com/endorphinwres/ReEndorphin/releases",
                    "ReEndorphin Updater", MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 0;
    }

    InterlockedIncrement(&g_stats.updateApplied);
    // Dismiss Getting Started if open, then gracefully close Endorphin
    closeEndorphinGracefully();
    return 0;
}

static void install(HMODULE selfDll) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_AUTO_UPDATE", nullptr, 0) > 0) return;
    g_selfDll = selfDll;
    g_stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!g_stopEvent) return;
    g_thread = CreateThread(nullptr, 128 * 1024, &updaterThreadProc, nullptr, 0, nullptr);
    g_stats.active = (g_thread != nullptr);
}

static void shutdown(bool processTerminating) {
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_thread) {
        if (!processTerminating) WaitForSingleObject(g_thread, 500);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_stopEvent) {
        CloseHandle(g_stopEvent);
        g_stopEvent = nullptr;
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap, "updaterActive=%d ver=%s checked=%ld found=%ld applied=%ld",
             g_stats.active ? 1 : 0, REENDO_VERSION,
             g_stats.checked, g_stats.updateFound, g_stats.updateApplied);
}

#endif // !REENDO_UPDATER_CORE_ONLY

} // namespace EndorphinUpdater
