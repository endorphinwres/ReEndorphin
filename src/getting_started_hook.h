#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <ocidl.h>
#include <exdisp.h>
#include <oleauto.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifndef REENDO_VERSION
#define REENDO_VERSION "1.0.12"
#endif

namespace EndorphinSplash {

struct SplashStats {
    bool active = false;
    bool htmlFound = false;
    bool iconLoaded = false;
    volatile LONG dialogsCustomized = 0;
    volatile LONG externalLinksOpened = 0;
    volatile LONG windowsIconApplied = 0;
};

static SplashStats g_stats;

// Verified Endorphin 2.7.1.7332 GettingStartedDialog vtable slots (vtable base = 0x0092D5C4)
static constexpr uintptr_t kVtblSlotOnInitDialog     = 0x0092D714; // GettingStartedDialog::OnInitDialog (0x0041B210)
static constexpr uintptr_t kVtblSlotOnBeforeNavigate = 0x0092D72C; // CDHtmlDialog::OnBeforeNavigate     (0x006A6268)
static constexpr uintptr_t kAddrOrigOnInitDialog     = 0x0041B210;
static constexpr uintptr_t kAddrOrigOnBeforeNavigate = 0x006A6268;

// Verified MFC 8.0 CWnd / CDHtmlDialog offsets (from MFC80.DLL ord 604 / 4579)
static constexpr size_t kOffWndHwnd     = 0x20; // HWND CWnd::m_hWnd
static constexpr size_t kOffCurrentUrl  = 0x7C; // CString CDHtmlDialog::m_strCurrentUrl
static constexpr size_t kOffHtmlResStr  = 0x80; // LPCTSTR CDHtmlDialog::m_szHtmlResID
static constexpr size_t kOffHtmlResId   = 0x84; // UINT CDHtmlDialog::m_nHtmlResID (0x9E = #158)
static constexpr size_t kOffBrowserApp  = 0x88; // CComPtr<IWebBrowser2> CDHtmlDialog::m_pBrowserApp

typedef int  (__fastcall *FnOnInitDialog)(void* dlg, void* edx);
typedef void (__fastcall *FnOnBeforeNavigate)(void* dlg, void* edx, void* pDisp, const char* szUrl);

static FnOnInitDialog     g_origOnInitDialog     = nullptr;
static FnOnBeforeNavigate g_origOnBeforeNavigate = nullptr;
static std::wstring       g_htmlFileUrl;
static HICON              g_hIconSmall           = nullptr;
static HICON              g_hIconBig             = nullptr;
static bool               g_localPageNavigated   = false;
static bool               g_sinkAdvised          = false;

static const GUID kIidUnknown                  = { 0x00000000, 0x0000, 0x0000, { 0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46 } };
static const GUID kIidDispatch                 = { 0x00020400, 0x0000, 0x0000, { 0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46 } };
static const GUID kIidConnectionPointContainer = { 0xB196B284, 0xBAB4, 0x101A, { 0xB6,0x9C,0x00,0xAA,0x00,0x34,0x1D,0x07 } };
static const GUID kDiidDWebBrowserEvents2      = { 0x34A715A0, 0x6587, 0x11D0, { 0x92,0x4A,0x00,0x20,0xAF,0xC7,0xAC,0x4D } };

static bool isExternalHttpUrlW(const wchar_t* url) {
    if (!url) return false;
    const wchar_t* host = nullptr;
    if (_wcsnicmp(url, L"http://", 7) == 0) host = url + 7;
    else if (_wcsnicmp(url, L"https://", 8) == 0) host = url + 8;
    else return false;
    wchar_t ch = *host;
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9');
}

static const wchar_t* extractVariantBstr(const VARIANT& v) {
    if (v.vt == VT_BSTR && v.bstrVal) return v.bstrVal;
    if (v.vt == (VT_BSTR | VT_BYREF) && v.pbstrVal && *v.pbstrVal) return *v.pbstrVal;
    if (v.vt == (VT_VARIANT | VT_BYREF) && v.pvarVal) {
        if (v.pvarVal->vt == VT_BSTR && v.pvarVal->bstrVal) return v.pvarVal->bstrVal;
        if (v.pvarVal->vt == (VT_BSTR | VT_BYREF) && v.pvarVal->pbstrVal && *v.pvarVal->pbstrVal) return *v.pvarVal->pbstrVal;
    }
    return nullptr;
}

static void setCancelVariantTrue(VARIANT& v) {
    if (v.vt == (VT_BOOL | VT_BYREF) && v.pboolVal) {
        *v.pboolVal = VARIANT_TRUE;
    } else if (v.vt == (VT_VARIANT | VT_BYREF) && v.pvarVal &&
               v.pvarVal->vt == (VT_BOOL | VT_BYREF) && v.pvarVal->pboolVal) {
        *v.pvarVal->pboolVal = VARIANT_TRUE;
    }
}

// Lightweight DWebBrowserEvents2 sink that cancels MSHTML in-dialog navigation for external
// http(s):// links (Cancel = VARIANT_TRUE) and opens them directly in the default web browser.
class BrowserNavSink final : public IDispatch {
    volatile LONG m_ref = 1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (memcmp(&riid, &kIidUnknown, sizeof(GUID)) == 0 ||
            memcmp(&riid, &kIidDispatch, sizeof(GUID)) == 0 ||
            memcmp(&riid, &kDiidDWebBrowserEvents2, sizeof(GUID)) == 0) {
            *ppv = static_cast<IDispatch*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_ref));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = static_cast<ULONG>(InterlockedDecrement(&m_ref));
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* pctinfo) override {
        if (pctinfo) *pctinfo = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo** ppTInfo) override {
        if (ppTInfo) *ppTInfo = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID dispIdMember, REFIID, LCID, WORD,
                                     DISPPARAMS* pDispParams, VARIANT*, EXCEPINFO*, UINT*) override {
        if (!pDispParams || !pDispParams->rgvarg) return S_OK;

        // DISPID_BEFORENAVIGATE2 (250): args reversed -> [6]=pDisp, [5]=URL, ..., [0]=Cancel
        if (dispIdMember == 250 && pDispParams->cArgs >= 6) {
            const wchar_t* url = extractVariantBstr(pDispParams->rgvarg[5]);
            if (url && g_localPageNavigated && isExternalHttpUrlW(url)) {
                setCancelVariantTrue(pDispParams->rgvarg[0]);
                ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
                InterlockedIncrement(&g_stats.externalLinksOpened);
            }
        }
        // DISPID_NEWWINDOW3 (273): args reversed -> [4]=ppDisp, [3]=Cancel, [2]=dwFlags, [1]=bstrUrlContext, [0]=bstrUrl
        else if (dispIdMember == 273 && pDispParams->cArgs >= 5) {
            const wchar_t* url = extractVariantBstr(pDispParams->rgvarg[0]);
            if (url && g_localPageNavigated && isExternalHttpUrlW(url)) {
                setCancelVariantTrue(pDispParams->rgvarg[3]);
                ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
                InterlockedIncrement(&g_stats.externalLinksOpened);
            }
        }
        return S_OK;
    }
};

static bool attachBrowserNavSink(void* dlg) {
    if (!dlg) return false;
    auto* browser = *reinterpret_cast<IWebBrowser2* const*>(reinterpret_cast<const uint8_t*>(dlg) + kOffBrowserApp);
    if (!browser) return false;

    IConnectionPointContainer* cpc = nullptr;
    if (FAILED(browser->QueryInterface(kIidConnectionPointContainer, reinterpret_cast<void**>(&cpc))) || !cpc) {
        return false;
    }
    IConnectionPoint* cp = nullptr;
    bool ok = false;
    if (SUCCEEDED(cpc->FindConnectionPoint(kDiidDWebBrowserEvents2, &cp)) && cp) {
        BrowserNavSink* sink = new BrowserNavSink();
        DWORD cookie = 0;
        if (SUCCEEDED(cp->Advise(static_cast<IUnknown*>(sink), &cookie))) {
            ok = true;
        }
        sink->Release(); // Connection point holds its own ref until WebBrowser control is destroyed
        cp->Release();
    }
    cpc->Release();
    return ok;
}

static bool buildSiblingPath(HMODULE selfDll, const WCHAR* fileName, WCHAR* outPath, size_t outCap) {
    if (!outPath || outCap < 64) return false;
    outPath[0] = L'\0';
    DWORD len = GetModuleFileNameW(selfDll, outPath, static_cast<DWORD>(outCap));
    if (len == 0 || len + wcslen(fileName) + 2 >= outCap) return false;

    WCHAR* slash = outPath;
    for (WCHAR* p = outPath; *p; ++p) {
        if (*p == L'\\' || *p == L'/') slash = p;
    }
    wcscpy_s(slash + 1, outCap - static_cast<size_t>((slash + 1) - outPath), fileName);

    DWORD attr = GetFileAttributesW(outPath);
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

static std::wstring encodeLocalPathToFileUrl(const WCHAR* path) {
    std::wstring url = L"file:///";
    for (const WCHAR* p = path; *p; ++p) {
        if (*p == L'\\')      url += L'/';
        else if (*p == L' ')  url += L"%20";
        else if (*p == L'#')  url += L"%23";
        else                  url += *p;
    }
    return url;
}

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], needed, nullptr, nullptr);
    return out;
}

static bool buildLocalFileUrl(HMODULE selfDll, std::wstring& outUrl) {
    outUrl.clear();
    WCHAR htmlPath[MAX_PATH * 2] = {};
    if (!buildSiblingPath(selfDll, L"ReEndo_GettingStarted.html", htmlPath, MAX_PATH * 2)) {
        return false;
    }

    // Default fallback URL (the original file in bin\)
    outUrl = encodeLocalPathToFileUrl(htmlPath);

    // Stamp the compiled REENDO_VERSION into a live temp copy with <base href="...">
    // so the version badge always reflects the running DLL without needing JavaScript.
    FILE* inFp = nullptr;
    if (_wfopen_s(&inFp, htmlPath, L"rb") != 0 || !inFp) {
        return true;
    }
    fseek(inFp, 0, SEEK_END);
    long sz = ftell(inFp);
    fseek(inFp, 0, SEEK_SET);
    std::string html;
    if (sz > 0 && sz < 512 * 1024) {
        html.resize(static_cast<size_t>(sz));
        size_t got = fread(&html[0], 1, html.size(), inFp);
        html.resize(got);
    }
    fclose(inFp);
    if (html.empty()) return true;

    const std::string verStart = "<!--VER-->";
    const std::string verEnd   = "<!--/VER-->";
    size_t p1 = html.find(verStart);
    size_t p2 = (p1 != std::string::npos) ? html.find(verEnd, p1 + verStart.size()) : std::string::npos;
    if (p1 != std::string::npos && p2 != std::string::npos) {
        html.replace(p1 + verStart.size(), p2 - (p1 + verStart.size()), REENDO_VERSION);
    }

    // Build <base href="file:///.../bin/"> so relative assets like ReEndo_Logo.png resolve
    std::wstring dirPath(htmlPath);
    size_t sl = dirPath.find_last_of(L"\\/");
    if (sl != std::wstring::npos) {
        dirPath.resize(sl + 1);
        std::string baseTag = "\r\n<base href=\"" + wideToUtf8(encodeLocalPathToFileUrl(dirPath.c_str())) + "\" />";
        size_t headPos = html.find("<head>");
        if (headPos != std::string::npos) {
            html.insert(headPos + 6, baseTag);
        }
    }

    WCHAR tempDir[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tempDir) > 0) {
        std::wstring livePath = std::wstring(tempDir) + L"ReEndo_GettingStarted_live.html";
        FILE* outFp = nullptr;
        if (_wfopen_s(&outFp, livePath.c_str(), L"wb") == 0 && outFp) {
            fwrite(html.data(), 1, html.size(), outFp);
            fclose(outFp);
            outUrl = encodeLocalPathToFileUrl(livePath.c_str());
        }
    }
    return true;
}

static void loadAppIcons(HMODULE selfDll) {
    WCHAR icoPath[MAX_PATH * 2] = {};
    if (!buildSiblingPath(selfDll, L"ReEndo.ico", icoPath, MAX_PATH * 2)) {
        if (!buildSiblingPath(selfDll, L"endorphin.ico", icoPath, MAX_PATH * 2)) {
            return;
        }
    }

    int smX = GetSystemMetrics(SM_CXSMICON); if (smX <= 0) smX = 16;
    int smY = GetSystemMetrics(SM_CYSMICON); if (smY <= 0) smY = 16;
    int lgX = GetSystemMetrics(SM_CXICON);   if (lgX <= 0) lgX = 32;
    int lgY = GetSystemMetrics(SM_CYICON);   if (lgY <= 0) lgY = 32;

    g_hIconSmall = reinterpret_cast<HICON>(LoadImageW(nullptr, icoPath, IMAGE_ICON, smX, smY, LR_LOADFROMFILE));
    g_hIconBig   = reinterpret_cast<HICON>(LoadImageW(nullptr, icoPath, IMAGE_ICON, lgX, lgY, LR_LOADFROMFILE));
    if (!g_hIconSmall && g_hIconBig) g_hIconSmall = g_hIconBig;
    if (!g_hIconBig && g_hIconSmall) g_hIconBig   = g_hIconSmall;
    g_stats.iconLoaded = (g_hIconSmall != nullptr || g_hIconBig != nullptr);
}

static void applyAppIconToWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || (!g_hIconSmall && !g_hIconBig)) return;
    if (g_hIconSmall) {
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_hIconSmall));
        SetClassLongPtrW(hwnd, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(g_hIconSmall));
    }
    if (g_hIconBig) {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_hIconBig));
        SetClassLongPtrW(hwnd, GCLP_HICON, reinterpret_cast<LONG_PTR>(g_hIconBig));
    }
    InterlockedIncrement(&g_stats.windowsIconApplied);
}

static HWND    g_mainTitleHwnd     = nullptr;
static WNDPROC g_origMainTitleProc = nullptr;

static bool rewriteMainWindowTitle(const char* src, std::string& out) {
    if (!src || !src[0]) return false;
    static const char kOldFull[]  = "endorphin 2.7 Learning Edition - NaturalMotion";
    static const char kOldShort[] = "endorphin 2.7 Learning Edition";
    static const char kNewBrand[] = "ReEndorphin - Unfucked Edition - NaturalMotion/eNDo";

    const char* hit = strstr(src, kOldFull);
    size_t hitLen = sizeof(kOldFull) - 1;
    if (!hit) {
        hit = strstr(src, kOldShort);
        hitLen = sizeof(kOldShort) - 1;
    }
    if (!hit) return false;

    out.assign(src, static_cast<size_t>(hit - src));
    out += kNewBrand;
    out += (hit + hitLen);
    return true;
}

static LRESULT CALLBACK mainWindowTitleProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origMainTitleProc;
    if (msg == WM_SETTEXT && lParam != 0) {
        std::string rewritten;
        if (rewriteMainWindowTitle(reinterpret_cast<const char*>(lParam), rewritten)) {
            return prev ? CallWindowProcA(prev, hWnd, msg, wParam, reinterpret_cast<LPARAM>(rewritten.c_str()))
                        : DefWindowProcA(hWnd, msg, wParam, reinterpret_cast<LPARAM>(rewritten.c_str()));
        }
    } else if (msg == WM_NCDESTROY && hWnd == g_mainTitleHwnd && prev) {
        SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prev));
        g_mainTitleHwnd = nullptr;
        g_origMainTitleProc = nullptr;
    }
    return prev ? CallWindowProcA(prev, hWnd, msg, wParam, lParam)
                : DefWindowProcA(hWnd, msg, wParam, lParam);
}

static void attachMainTitleRewriter(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    // Only subclass the main top-level frame (never modal/owned dialogs like Getting Started)
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return;
    DWORD style = static_cast<DWORD>(GetWindowLongPtrA(hwnd, GWL_STYLE));
    if ((style & WS_CAPTION) == 0) return;

    if (g_mainTitleHwnd != hwnd) {
        if (g_mainTitleHwnd && IsWindow(g_mainTitleHwnd) && g_origMainTitleProc) {
            SetWindowLongPtrA(g_mainTitleHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origMainTitleProc));
        }
        g_mainTitleHwnd = hwnd;
        g_origMainTitleProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&mainWindowTitleProc)));
    }

    // Rewrite current title immediately if already populated
    char cur[512] = {};
    if (GetWindowTextA(hwnd, cur, static_cast<int>(sizeof(cur))) > 0) {
        std::string rewritten;
        if (rewriteMainWindowTitle(cur, rewritten)) {
            SetWindowTextA(hwnd, rewritten.c_str());
        }
    }
}

static void applyAppIconToRootOf(HWND childOrTop) {
    if (!childOrTop) return;
    HWND root = GetAncestor(childOrTop, GA_ROOT);
    if (root) {
        applyAppIconToWindow(root);
        attachMainTitleRewriter(root);
        HWND owner = GetWindow(root, GW_OWNER);
        if (owner) {
            applyAppIconToWindow(owner);
            attachMainTitleRewriter(owner);
        }
    }
}

static bool navigateBrowserToLocalHtml(void* dlg) {
    if (!dlg || g_htmlFileUrl.empty()) return false;
    auto* browser = *reinterpret_cast<IWebBrowser2* const*>(reinterpret_cast<const uint8_t*>(dlg) + kOffBrowserApp);
    if (!browser) return false;

    BSTR bstrUrl = SysAllocString(g_htmlFileUrl.c_str());
    if (!bstrUrl) return false;

    VARIANT vFlags, vEmpty;
    VariantInit(&vFlags);
    VariantInit(&vEmpty);
    vFlags.vt = VT_I4;
    vFlags.lVal = 0x02; // navNoHistory only (avoid cache-busting flags that stall local PNG loads in MSHTML)

    HRESULT hr = browser->Navigate(bstrUrl, &vFlags, &vEmpty, &vEmpty, &vEmpty);
    SysFreeString(bstrUrl);
    return SUCCEEDED(hr);
}

static bool isExternalHttpUrl(const char* url) {
    if (!url) return false;
    const char* host = nullptr;
    if (_strnicmp(url, "http://", 7) == 0) host = url + 7;
    else if (_strnicmp(url, "https://", 8) == 0) host = url + 8;
    else return false;
    // Require a real non-empty hostname (rejects IE's synthetic "http:///" from Navigate(""))
    unsigned char ch = static_cast<unsigned char>(*host);
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
}

static int __fastcall hook_GettingStartedOnInitDialog(void* dlg, void* /*edx*/) {
    void* savedUrlPtr = nullptr;
    bool suppressedInitNav = false;
    if (dlg && !g_htmlFileUrl.empty()) {
        // Suppress all three CDHtmlDialog::OnInitDialog auto-nav paths (m_nHtmlResID, m_szHtmlResID, m_strCurrentUrl)
        // so the stock #158 page never flashes AND empty CString m_strCurrentUrl never triggers Navigate("") -> "http:///"!
        uint8_t* d = reinterpret_cast<uint8_t*>(dlg);
        *reinterpret_cast<uint32_t*>(d + kOffHtmlResId) = 0;
        *reinterpret_cast<void**>(d + kOffHtmlResStr)   = nullptr;
        savedUrlPtr = *reinterpret_cast<void**>(d + kOffCurrentUrl);
        *reinterpret_cast<void**>(d + kOffCurrentUrl)   = nullptr;
        suppressedInitNav = true;
        g_localPageNavigated = false;
    }

    int res = g_origOnInitDialog ? g_origOnInitDialog(dlg, nullptr) : 1;

    if (dlg) {
        if (suppressedInitNav) {
            *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(dlg) + kOffCurrentUrl) = savedUrlPtr;
        }
        HWND dlgHwnd = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(dlg) + kOffWndHwnd);
        if (dlgHwnd) {
            applyAppIconToWindow(dlgHwnd);
            HWND owner = GetWindow(dlgHwnd, GW_OWNER);
            if (owner) applyAppIconToWindow(owner);
            HWND parent = GetParent(dlgHwnd);
            if (parent) applyAppIconToRootOf(parent);
        }
        g_sinkAdvised = attachBrowserNavSink(dlg);
        if (!g_htmlFileUrl.empty() && navigateBrowserToLocalHtml(dlg)) {
            g_localPageNavigated = true;
            InterlockedIncrement(&g_stats.dialogsCustomized);
        }
    }
    return res;
}

static void __fastcall hook_GettingStartedOnBeforeNavigate(void* dlg, void* /*edx*/, void* pDisp, const char* szUrl) {
    if (g_origOnBeforeNavigate) {
        g_origOnBeforeNavigate(dlg, nullptr, pDisp, szUrl);
    }

    // When our DWebBrowserEvents2 sink is attached, it cancels navigation via *Cancel=VARIANT_TRUE
    // and launches the default browser directly. Only use this fallback if advising failed.
    if (g_sinkAdvised) {
        return;
    }

    if (dlg && g_localPageNavigated && isExternalHttpUrl(szUrl)) {
        ShellExecuteA(nullptr, "open", szUrl, nullptr, nullptr, SW_SHOWNORMAL);
        InterlockedIncrement(&g_stats.externalLinksOpened);

        auto* browser = *reinterpret_cast<IWebBrowser2* const*>(reinterpret_cast<const uint8_t*>(dlg) + kOffBrowserApp);
        if (browser) {
            browser->Stop();
        }
        navigateBrowserToLocalHtml(dlg);
    }
}

static void install(HMODULE selfDll) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_CUSTOM_SPLASH", nullptr, 0) > 0) {
        return;
    }

    loadAppIcons(selfDll);
    g_stats.htmlFound = buildLocalFileUrl(selfDll, g_htmlFileUrl);
    if (!g_stats.htmlFound && !g_stats.iconLoaded) {
        return;
    }

    auto* slotInit = reinterpret_cast<uintptr_t*>(kVtblSlotOnInitDialog);
    auto* slotNav  = reinterpret_cast<uintptr_t*>(kVtblSlotOnBeforeNavigate);
    if (*slotInit != kAddrOrigOnInitDialog || *slotNav != kAddrOrigOnBeforeNavigate) {
        return;
    }

    DWORD oldProt1 = 0, oldProt2 = 0, dummy = 0;
    if (VirtualProtect(slotInit, sizeof(uintptr_t), PAGE_READWRITE, &oldProt1)) {
        g_origOnInitDialog = reinterpret_cast<FnOnInitDialog>(*slotInit);
        *slotInit = reinterpret_cast<uintptr_t>(&hook_GettingStartedOnInitDialog);
        VirtualProtect(slotInit, sizeof(uintptr_t), oldProt1, &dummy);

        if (g_stats.htmlFound && VirtualProtect(slotNav, sizeof(uintptr_t), PAGE_READWRITE, &oldProt2)) {
            g_origOnBeforeNavigate = reinterpret_cast<FnOnBeforeNavigate>(*slotNav);
            *slotNav = reinterpret_cast<uintptr_t>(&hook_GettingStartedOnBeforeNavigate);
            VirtualProtect(slotNav, sizeof(uintptr_t), oldProt2, &dummy);
        }
        g_stats.active = true;
    }
}

static void shutdown(bool processTerminating) {
    if (!processTerminating) {
        if (g_hIconBig && g_hIconBig != g_hIconSmall) {
            DestroyIcon(g_hIconBig);
        }
        if (g_hIconSmall) {
            DestroyIcon(g_hIconSmall);
        }
        g_hIconBig = nullptr;
        g_hIconSmall = nullptr;
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "splashActive=%d htmlFound=%d iconLoaded=%d customized=%ld extLinks=%ld winIcons=%ld",
             g_stats.active ? 1 : 0,
             g_stats.htmlFound ? 1 : 0,
             g_stats.iconLoaded ? 1 : 0,
             g_stats.dialogsCustomized,
             g_stats.externalLinksOpened,
             g_stats.windowsIconApplied);
}

} // namespace EndorphinSplash
