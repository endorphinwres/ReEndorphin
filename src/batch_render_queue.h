#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "qol_hooks.h"
#include "movie_res_hook.h"

namespace EndorphinBatchQueue {

enum class JobStatus {
    Queued = 0,
    Loading,
    Simulating,
    Exporting,
    Done,
    Failed,
    Cancelled
};

struct BatchJob {
    std::string elsPath;
    std::string displayName;
    std::string outMp4Path;
    JobStatus   status = JobStatus::Queued;
};

struct ResOpt {
    const char* label;
    uint32_t w;
    uint32_t h;
};

static constexpr ResOpt kResOpts[] = {
    { "1920 x 1080 (1080p)",    1920, 1080 },
    { "1280 x 720 (720p)",      1280,  720 },
    { "2560 x 1440 (1440p)",    2560, 1440 },
    { "3840 x 2160 (4K UHD)",   3840, 2160 },
    { "1080 x 1920 (Vertical)", 1080, 1920 },
    { "Viewport Size",             0,    0 }
};
static constexpr int kResOptCount = static_cast<int>(sizeof(kResOpts) / sizeof(kResOpts[0]));

enum class QueuePhase {
    Idle = 0,
    Loading,
    PostLoadWait,
    StartSim,
    WaitSim,
    Exporting
};

// Child control IDs
static constexpr int kCtlLblStatus  = 201;
static constexpr int kCtlListJobs   = 202;
static constexpr int kCtlBtnAdd     = 203;
static constexpr int kCtlBtnAddCur  = 204;
static constexpr int kCtlBtnRemove  = 205;
static constexpr int kCtlBtnClear   = 206;
static constexpr int kCtlComboRes   = 207;
static constexpr int kCtlComboFps   = 208;
static constexpr int kCtlBtnSimTog  = 209;
static constexpr int kCtlEditFrames = 214;
static constexpr int kCtlBtnFolder  = 210;
static constexpr int kCtlBtnDefDir  = 215;
static constexpr int kCtlLblFolder  = 211;
static constexpr int kCtlBtnStart   = 212;
static constexpr int kCtlBtnOpenDir = 213;

static constexpr UINT_PTR kTimerTick = 10;

// Property Editor theme palette (exact #626675 match to Endorphin 2.7 Property Editor)
static constexpr COLORREF kColOuterBdr   = RGB(105, 105, 105);
static constexpr COLORREF kColBevelWhite = RGB(255, 255, 255);
static constexpr COLORREF kColBevelMid   = RGB(160, 160, 160);
static constexpr COLORREF kColTitleLeft  = RGB(48, 50, 56);   // #303238
static constexpr COLORREF kColTitleRight = RGB(98, 102, 117); // #626675
static constexpr COLORREF kColTitleBg    = RGB(77, 79, 86);
static constexpr COLORREF kColTitleText  = RGB(242, 244, 248);
static constexpr COLORREF kColSectBg     = RGB(77, 79, 86);   // #4D4F56
static constexpr COLORREF kColSectText   = RGB(242, 244, 248);
static constexpr COLORREF kColRowBg      = RGB(98, 102, 117); // #626675
static constexpr COLORREF kColRowAltBg   = RGB(93, 97, 112);
static constexpr COLORREF kColGridLine   = RGB(77, 79, 86);
static constexpr COLORREF kColBtnBg      = RGB(86, 90, 104);
static constexpr COLORREF kColBtnPress   = RGB(68, 72, 84);
static constexpr COLORREF kColAccentBg   = RGB(71, 106, 150);
static constexpr COLORREF kColDoneBg     = RGB(56, 128, 80);
static constexpr COLORREF kColTextMain   = RGB(242, 244, 248);
static constexpr COLORREF kColFooterBg   = RGB(98, 102, 117);

static constexpr int kWinW = 420;
static constexpr int kWinH = 424;

static HWND        g_hwnd          = nullptr;
static HWND        g_ownerHwnd     = nullptr;
static HFONT       g_font          = nullptr;
static HFONT       g_fontBold      = nullptr;
static HBRUSH      g_brRowBg       = nullptr;
static bool        g_winClassReg   = false;
static HHOOK       g_editKeyHook   = nullptr;

static LRESULT CALLBACK batchEditGetMsgProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code >= 0 && wParam == PM_REMOVE && lParam && g_hwnd && IsWindowVisible(g_hwnd)) {
        MSG* m = reinterpret_cast<MSG*>(lParam);
        HWND hEd = GetDlgItem(g_hwnd, kCtlEditFrames);
        if (hEd && m->hwnd == hEd && (m->message == WM_KEYDOWN || m->message == WM_KEYUP || m->message == WM_CHAR)) {
            // Bypass Endorphin's MFC TranslateAccelerator (which otherwise steals '1','2','3','4'!)
            TranslateMessage(m);
            DispatchMessageA(m);
            m->message = WM_NULL;
        }
    }
    return CallNextHookEx(g_editKeyHook, code, wParam, lParam);
}

static std::vector<BatchJob> g_jobs;
static int         g_resIdx        = 0;    // 1080p default
static int         g_fpsIdx        = 1;    // 0=30fps, 1=60fps (default 60fps)
static bool        g_simBeforeExp  = true; // default ON ('.els' files need simulation)
static int         g_simFramesCfg  = 300;  // target frames to simulate & export
static std::string g_outputDir;            // empty = same folder as each .els
static std::string g_lastDoneDir;
static bool        g_configLoaded  = false;

static std::string getBatchIniPath() {
    char exePath[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameA(nullptr, exePath, static_cast<DWORD>(sizeof(exePath)));
    if (len == 0 || len >= sizeof(exePath) - 32) return "reendo_folders.ini";
    char* slash = exePath;
    for (char* p = exePath; *p; ++p) {
        if (*p == '\\' || *p == '/') slash = p;
    }
    *(slash + 1) = '\0';
    return std::string(exePath) + "reendo_folders.ini";
}

static void loadDefaultOutputDir() {
    if (g_configLoaded) return;
    g_configLoaded = true;
    std::string ini = getBatchIniPath();
    char buf[MAX_PATH * 2] = {};
    if (GetPrivateProfileStringA("BatchRender", "OutputDir", "", buf, static_cast<DWORD>(sizeof(buf)), ini.c_str()) > 0) {
        g_outputDir = buf;
    }
}

static void saveDefaultOutputDir() {
    std::string ini = getBatchIniPath();
    WritePrivateProfileStringA("BatchRender", "OutputDir", g_outputDir.c_str(), ini.c_str());
}

static QueuePhase  g_phase         = QueuePhase::Idle;
static size_t      g_curJobIdx     = 0;
static int         g_waitTicks     = 0;
static bool        g_simSawRunning = false;
static uint64_t    g_simStartMs    = 0;
static int         g_simTargetEnd  = 300;
static int         g_doneCount     = 0;
static int         g_failCount     = 0;
static bool        g_stopRequested = false;

static const char* statusLabel(JobStatus st) {
    switch (st) {
        case JobStatus::Queued:     return "Queued";
        case JobStatus::Loading:    return "Loading...";
        case JobStatus::Simulating: return "Simulating...";
        case JobStatus::Exporting:  return "Exporting...";
        case JobStatus::Done:       return "Done";
        case JobStatus::Failed:     return "Failed";
        case JobStatus::Cancelled:  return "Cancelled";
    }
    return "";
}

static void ensureTheme() {
    if (!g_font) {
        g_font = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_fontBold) {
        g_fontBold = CreateFontA(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_brRowBg) {
        g_brRowBg = CreateSolidBrush(kColRowBg);
    }
}

static void drawSectionHeader(HDC hdc, int x, int y, int w, int h, const char* title) {
    RECT rc = { x, y, x + w, y + h };
    HBRUSH br = CreateSolidBrush(kColSectBg);
    FillRect(hdc, &rc, br);
    DeleteObject(br);

    HPEN pen = CreatePen(PS_SOLID, 1, kColOuterBdr);
    HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, pen));
    MoveToEx(hdc, x, y + h - 1, nullptr);
    LineTo(hdc, x + w, y + h - 1);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColSectText);
    HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_fontBold ? g_fontBold : g_font));
    RECT trc = { x + 10, y, x + w - 4, y + h };
    DrawTextA(hdc, title, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);
}

static int sehGetCurrentFrame() {
    __try {
        void* vmcs = EndorphinQoL::getVmcs();
        if (!vmcs) return 0;
        void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
        if (!rt) return 0;
        return *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(rt) + 0x10);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool sehStartSimulationUpTo(int stopFrame) {
    __try {
        typedef void* (__cdecl *FnGetPtr0)();
        typedef void* (__fastcall *FnPtrThis)(void*, void*);
        typedef void  (__fastcall *FnStartSim)(void*, void*, int);
        void* appCtrl = reinterpret_cast<FnGetPtr0>(EndorphinMovieRes::kAddrGetAppCtrl)();
        if (!appCtrl) return false;
        void* tl = reinterpret_cast<FnPtrThis>(EndorphinMovieRes::kAddrGetTimeline)(appCtrl, nullptr);
        if (!tl) return false;

        // Start async simulation via Endorphin's StartSimulation(tl, 0), then set rt+0x178 = stopFrame
        // so FUN_00472a50 stops automatically at the exact frame (instead of 0x7fffffff)!
        reinterpret_cast<FnStartSim>(EndorphinQoL::kAddrStartSimulation)(tl, nullptr, 0);

        void* vmcs = EndorphinQoL::getVmcs();
        if (vmcs && stopFrame > 0) {
            void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x14);
            if (rt) {
                *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(rt) + 0x178) = stopFrame;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static std::string extractFilename(const std::string& path) {
    size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

static std::string computeMp4OutputPath(const std::string& elsPath) {
    std::string dir = g_outputDir.empty() ? EndorphinQoL::extractDirA(elsPath) : g_outputDir;
    std::string stem = EndorphinQoL::extractStemA(elsPath);
    if (dir.empty()) return stem + ".mp4";
    if (dir.back() == '\\' || dir.back() == '/') return dir + stem + ".mp4";
    return dir + "\\" + stem + ".mp4";
}

static void refreshUi(const char* statusOverride = nullptr) {
    if (!g_hwnd || !IsWindow(g_hwnd)) return;
    bool running = (g_phase != QueuePhase::Idle);

    HWND hStatus = GetDlgItem(g_hwnd, kCtlLblStatus);
    if (hStatus) {
        if (statusOverride) {
            SetWindowTextA(hStatus, statusOverride);
        } else {
            char buf[192];
            if (running) {
                snprintf(buf, sizeof(buf), "  Running job %zu / %zu  |  Done: %d  Failed: %d",
                         g_curJobIdx + 1, g_jobs.size(), g_doneCount, g_failCount);
            } else {
                snprintf(buf, sizeof(buf), "  Queued scenes: %zu  |  Ready", g_jobs.size());
            }
            SetWindowTextA(hStatus, buf);
        }
        InvalidateRect(hStatus, nullptr, TRUE);
    }

    HWND hList = GetDlgItem(g_hwnd, kCtlListJobs);
    if (hList) {
        int prevSel = static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0));
        SendMessageA(hList, LB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < g_jobs.size(); ++i) {
            char row[260];
            snprintf(row, sizeof(row), "%s|%s", statusLabel(g_jobs[i].status), g_jobs[i].displayName.c_str());
            int idx = static_cast<int>(SendMessageA(hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row)));
            SendMessageA(hList, LB_SETITEMDATA, idx, static_cast<LPARAM>(g_jobs[i].status));
        }
        if (running && g_curJobIdx < g_jobs.size()) {
            SendMessageA(hList, LB_SETCURSEL, static_cast<WPARAM>(g_curJobIdx), 0);
        } else if (prevSel >= 0 && prevSel < static_cast<int>(g_jobs.size())) {
            SendMessageA(hList, LB_SETCURSEL, prevSel, 0);
        }
        InvalidateRect(hList, nullptr, TRUE);
    }

    HWND hSimBtn = GetDlgItem(g_hwnd, kCtlBtnSimTog);
    if (hSimBtn) {
        SetWindowTextA(hSimBtn, g_simBeforeExp ? "Sim: ON" : "Sim: OFF");
        InvalidateRect(hSimBtn, nullptr, TRUE);
    }

    HWND hFolderLbl = GetDlgItem(g_hwnd, kCtlLblFolder);
    if (hFolderLbl) {
        std::string txt = g_outputDir.empty() ? "  Output: (Same folder as each .els)" : ("  Output: " + g_outputDir);
        SetWindowTextA(hFolderLbl, txt.c_str());
        InvalidateRect(hFolderLbl, nullptr, TRUE);
    }

    HWND hStartBtn = GetDlgItem(g_hwnd, kCtlBtnStart);
    if (hStartBtn) {
        SetWindowTextA(hStartBtn, running ? "Stop Queue" : "Start Batch Render");
        InvalidateRect(hStartBtn, nullptr, TRUE);
    }

    const int editIds[] = { kCtlBtnAdd, kCtlBtnAddCur, kCtlBtnRemove, kCtlBtnClear,
                            kCtlComboRes, kCtlComboFps, kCtlBtnSimTog, kCtlEditFrames, kCtlBtnFolder, kCtlBtnDefDir };
    for (int id : editIds) {
        HWND c = GetDlgItem(g_hwnd, id);
        if (c) EnableWindow(c, running ? FALSE : TRUE);
    }
}

static void addScenesDialog(HWND parent) {
    std::vector<char> buf(32768, '\0');
    OPENFILENAMEA ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = parent;
    ofn.lpstrFilter = "Endorphin Scenes (*.els)\0*.els\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = buf.data();
    ofn.nMaxFile    = static_cast<DWORD>(buf.size());
    ofn.lpstrTitle  = "Add Scenes to Batch MP4 Render Queue";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameA(&ofn)) return;

    const char* p = buf.data();
    std::string first = p;
    p += first.size() + 1;
    if (*p == '\0') {
        // Single file selected
        BatchJob job;
        job.elsPath = first;
        job.displayName = extractFilename(first);
        g_jobs.push_back(job);
    } else {
        // Multiple files selected: first is directory, followed by null-separated filenames
        while (*p) {
            std::string name = p;
            p += name.size() + 1;
            BatchJob job;
            job.elsPath = first + "\\" + name;
            job.displayName = name;
            g_jobs.push_back(job);
        }
    }
    refreshUi();
}

static void addCurrentScene() {
    std::string cur = EndorphinQoL::getActiveScenePath();
    if (cur.empty() || !EndorphinQoL::fileExistsA(cur)) {
        MessageBoxA(g_hwnd, "Please save your current scene (.els) first before adding it to the batch queue.",
                    "Batch MP4 Render Queue", MB_OK | MB_ICONINFORMATION);
        return;
    }
    BatchJob job;
    job.elsPath = cur;
    job.displayName = extractFilename(cur);
    g_jobs.push_back(job);
    refreshUi();
}

static void chooseOutputFolder(HWND parent) {
    BROWSEINFOA bi = {};
    bi.hwndOwner = parent;
    bi.lpszTitle = "Select Output Folder for Batch MP4 Exports (Cancel = same folder as each .els)";
    bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        char path[MAX_PATH] = {};
        if (SHGetPathFromIDListA(pidl, path) && path[0]) {
            g_outputDir = path;
        }
        CoTaskMemFree(pidl);
    } else {
        g_outputDir.clear();
    }
    refreshUi();
}

static void finishQueue(const char* reasonMsg) {
    g_phase = QueuePhase::Idle;
    g_stopRequested = false;
    if (g_hwnd) KillTimer(g_hwnd, kTimerTick);
    refreshUi(reasonMsg);
}

static void advanceToNextJob() {
    while (g_curJobIdx < g_jobs.size() && g_jobs[g_curJobIdx].status == JobStatus::Done) {
        ++g_curJobIdx;
    }
    if (g_stopRequested) {
        for (size_t i = g_curJobIdx; i < g_jobs.size(); ++i) {
            if (g_jobs[i].status == JobStatus::Queued) g_jobs[i].status = JobStatus::Cancelled;
        }
        char msg[160];
        snprintf(msg, sizeof(msg), "  Batch stopped. Done: %d  Failed: %d", g_doneCount, g_failCount);
        finishQueue(msg);
        return;
    }
    if (g_curJobIdx >= g_jobs.size()) {
        char msg[160];
        snprintf(msg, sizeof(msg), "  Batch complete! Exported %d / %zu MP4s", g_doneCount, g_jobs.size());
        finishQueue(msg);
        return;
    }
    g_phase = QueuePhase::Loading;
    refreshUi();
}

static void startQueue() {
    if (g_jobs.empty()) {
        MessageBoxA(g_hwnd, "Add at least one .els scene to the queue first.",
                    "Batch MP4 Render Queue", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (g_hwnd) {
        char fbuf[32] = {};
        if (GetDlgItemTextA(g_hwnd, kCtlEditFrames, fbuf, static_cast<int>(sizeof(fbuf))) > 0) {
            int fval = atoi(fbuf);
            if (fval >= 10 && fval <= 10000) g_simFramesCfg = fval;
        }
    }
    for (auto& j : g_jobs) {
        if (j.status != JobStatus::Done) j.status = JobStatus::Queued;
    }
    g_curJobIdx = 0;
    g_doneCount = 0;
    g_failCount = 0;
    g_stopRequested = false;
    g_lastDoneDir.clear();
    if (g_hwnd) SetTimer(g_hwnd, kTimerTick, 60, nullptr);
    advanceToNextJob();
}

static void stopQueue() {
    g_stopRequested = true;
    EndorphinQoL::stopSimIfRunning();
    refreshUi("  Stopping after current step...");
}

static void onQueueTimerTick() {
    if (g_phase == QueuePhase::Idle || g_curJobIdx >= g_jobs.size()) return;
    BatchJob& job = g_jobs[g_curJobIdx];

    if (g_stopRequested && g_phase != QueuePhase::Exporting) {
        EndorphinQoL::stopSimIfRunning();
        job.status = JobStatus::Cancelled;
        advanceToNextJob();
        return;
    }

    switch (g_phase) {
        case QueuePhase::Loading: {
            job.status = JobStatus::Loading;
            char msg[192];
            snprintf(msg, sizeof(msg), "  [%zu/%zu] Loading %s...", g_curJobIdx + 1, g_jobs.size(), job.displayName.c_str());
            refreshUi(msg);

            bool loaded = EndorphinQoL::loadSceneForBatch(job.elsPath);
            if (!loaded) {
                job.status = JobStatus::Failed;
                ++g_failCount;
                ++g_curJobIdx;
                advanceToNextJob();
                return;
            }
            g_waitTicks = 5; // ~300 ms for viewport & UI to settle
            g_phase = QueuePhase::PostLoadWait;
            break;
        }
        case QueuePhase::PostLoadWait: {
            if (--g_waitTicks > 0) return;
            g_simTargetEnd = (g_simFramesCfg >= 10) ? g_simFramesCfg : 300;
            if (g_simBeforeExp) {
                g_phase = QueuePhase::StartSim;
            } else {
                g_phase = QueuePhase::Exporting;
            }
            break;
        }
        case QueuePhase::StartSim: {
            job.status = JobStatus::Simulating;
            char msg[192];
            snprintf(msg, sizeof(msg), "  [%zu/%zu] Simulating %s (0 / %d)...",
                     g_curJobIdx + 1, g_jobs.size(), job.displayName.c_str(), g_simTargetEnd);
            refreshUi(msg);

            g_simSawRunning = false;
            g_simStartMs = GetTickCount64();
            if (sehStartSimulationUpTo(g_simTargetEnd)) {
                g_phase = QueuePhase::WaitSim;
            } else {
                g_phase = QueuePhase::Exporting;
            }
            break;
        }
        case QueuePhase::WaitSim: {
            bool running = EndorphinQoL::isAnySimRunning();
            int curF = sehGetCurrentFrame();

            if (running) {
                g_simSawRunning = true;
                if (g_simTargetEnd > 0 && curF >= g_simTargetEnd) {
                    EndorphinQoL::stopSimIfRunning();
                    g_phase = QueuePhase::Exporting;
                    return;
                }
                char msg[192];
                snprintf(msg, sizeof(msg), "  [%zu/%zu] Simulating %s (frame %d / %d)...",
                         g_curJobIdx + 1, g_jobs.size(), job.displayName.c_str(), curF, g_simTargetEnd);
                refreshUi(msg);
                return;
            }
            uint64_t elapsed = GetTickCount64() - g_simStartMs;
            if (!g_simSawRunning && elapsed < 1000) {
                return;
            }
            if (elapsed < 300) return;
            g_phase = QueuePhase::Exporting;
            break;
        }
        case QueuePhase::Exporting: {
            // Pause timer while export runs synchronously (export has its own responsive message pump)
            if (g_hwnd) KillTimer(g_hwnd, kTimerTick);

            job.status = JobStatus::Exporting;
            job.outMp4Path = computeMp4OutputPath(job.elsPath);
            std::string outDir = EndorphinQoL::extractDirA(job.outMp4Path);
            if (!outDir.empty()) EndorphinQoL::ensureDirA(outDir);

            char msg[192];
            snprintf(msg, sizeof(msg), "  [%zu/%zu] Exporting %s...", g_curJobIdx + 1, g_jobs.size(), job.displayName.c_str());
            refreshUi(msg);

            const uint32_t reqW = (g_resIdx >= 0 && g_resIdx < kResOptCount) ? kResOpts[g_resIdx].w : 1920u;
            const uint32_t reqH = (g_resIdx >= 0 && g_resIdx < kResOptCount) ? kResOpts[g_resIdx].h : 1080u;
            const float fps = (g_fpsIdx == 1) ? 60.0f : 30.0f;
            int simFrames = EndorphinMovieRes::sehGetSimFrameCount();
            int totalFrames = (simFrames > 1) ? simFrames : g_simTargetEnd;
            if (g_simTargetEnd > 1 && totalFrames > g_simTargetEnd) totalFrames = g_simTargetEnd;

            bool cancelled = false;
            bool ok = EndorphinMovieRes::exportCurrentSceneToMp4(
                job.outMp4Path.c_str(), 0, totalFrames, fps, reqW, reqH, &cancelled);

            if (cancelled) {
                job.status = JobStatus::Cancelled;
                g_stopRequested = true;
            } else if (ok) {
                job.status = JobStatus::Done;
                g_lastDoneDir = outDir;
                ++g_doneCount;
            } else {
                job.status = JobStatus::Failed;
                ++g_failCount;
            }

            ++g_curJobIdx;
            if (g_hwnd) SetTimer(g_hwnd, kTimerTick, 60, nullptr);
            advanceToNextJob();
            break;
        }
        default:
            break;
    }
}

static LRESULT CALLBACK batchQueueWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            ensureTheme();
            auto mk = [&](const char* cls, const char* txt, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                         x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                if (c && g_font) SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
                return c;
            };

            const int innerW = kWinW - 2;
            // Status row under "Queue Status" (y=22..42)
            mk("STATIC", "  Queued scenes: 0  |  Ready", SS_CENTERIMAGE, 1, 43, innerW, 20, kCtlLblStatus);

            // Scene list under "Queued Scenes (.els)" (y=64..84)
            mk("LISTBOX", "",
               WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
               1, 85, innerW, 148, kCtlListJobs);

            // Queue actions row (y=238..260)
            mk("BUTTON", "+ Add Scenes...", BS_OWNERDRAW, 6,   238, 108, 22, kCtlBtnAdd);
            mk("BUTTON", "+ Current Scene", BS_OWNERDRAW, 118, 238, 108, 22, kCtlBtnAddCur);
            mk("BUTTON", "- Remove",        BS_OWNERDRAW, 230, 238, 90,  22, kCtlBtnRemove);
            mk("BUTTON", "Clear",           BS_OWNERDRAW, 324, 238, 90,  22, kCtlBtnClear);

            // Settings under "Render Settings" (y=266..286)
            HWND hRes = mk("COMBOBOX", "",
                           CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                           6, 291, 154, 140, kCtlComboRes);
            if (hRes) {
                SendMessageA(hRes, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
                SendMessageA(hRes, CB_SETITEMHEIGHT, 0, 18);
                for (int i = 0; i < kResOptCount; ++i) {
                    SendMessageA(hRes, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kResOpts[i].label));
                }
                SendMessageA(hRes, CB_SETCURSEL, static_cast<WPARAM>(g_resIdx), 0);
            }

            HWND hFps = mk("COMBOBOX", "",
                           CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                           164, 291, 68, 80, kCtlComboFps);
            if (hFps) {
                SendMessageA(hFps, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
                SendMessageA(hFps, CB_SETITEMHEIGHT, 0, 18);
                SendMessageA(hFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("30 fps"));
                SendMessageA(hFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("60 fps"));
                SendMessageA(hFps, CB_SETCURSEL, static_cast<WPARAM>(g_fpsIdx), 0);
            }

            mk("BUTTON", "Sim: ON", BS_OWNERDRAW, 236, 291, 66, 22, kCtlBtnSimTog);
            mk("STATIC", "Frames:", SS_CENTERIMAGE | SS_RIGHT, 306, 291, 46, 22, -1);
            char fstr[16];
            snprintf(fstr, sizeof(fstr), "%d", g_simFramesCfg);
            HWND hEdF = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", fstr,
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                        356, 292, 58, 20, hwnd,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtlEditFrames)), nullptr, nullptr);
            if (hEdF && g_font) SendMessageA(hEdF, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);

            mk("STATIC", "  Output: (Same folder as each .els)", SS_CENTERIMAGE | SS_PATHELLIPSIS,
               6, 319, 250, 20, kCtlLblFolder);
            mk("BUTTON", "Folder...",   BS_OWNERDRAW, 260, 318, 72, 22, kCtlBtnFolder);
            mk("BUTTON", "Set Default", BS_OWNERDRAW, 336, 318, 78, 22, kCtlBtnDefDir);

            // Start / Open Folder row
            mk("BUTTON", "Start Batch Render", BS_OWNERDRAW, 6,   348, 284, 26, kCtlBtnStart);
            mk("BUTTON", "Open Folder",        BS_OWNERDRAW, 296, 348, 118, 26, kCtlBtnOpenDir);

            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            ensureTheme();

            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            HBRUSH brBg = CreateSolidBrush(kColRowBg);
            FillRect(hdc, &rc, brBg);
            DeleteObject(brBg);

            // Custom title bar matching Property Editor exact horizontal gradient (#303238 -> #626675)
            {
                int r0 = GetRValue(kColTitleLeft),  g0 = GetGValue(kColTitleLeft),  b0 = GetBValue(kColTitleLeft);
                int r1 = GetRValue(kColTitleRight), g1 = GetGValue(kColTitleRight), b1 = GetBValue(kColTitleRight);
                int tw = (w > 4) ? (w - 4) : 1;
                int denom = (tw > 1) ? (tw - 1) : 1;
                for (int i = 0; i < tw; ++i) {
                    RECT strip = { 2 + i, 2, 3 + i, 21 };
                    HBRUSH br = CreateSolidBrush(RGB(r0 + (r1 - r0) * i / denom,
                                                     g0 + (g1 - g0) * i / denom,
                                                     b0 + (b1 - b0) * i / denom));
                    FillRect(hdc, &strip, br);
                    DeleteObject(br);
                }
            }

            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, kColTitleText);
            HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_font));
            RECT titleTxtRc = { 8, 2, w - 26, 21 };
            DrawTextA(hdc, "Batch MP4 Render Queue", -1, &titleTxtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, oldF);

            HPEN penX = CreatePen(PS_SOLID, 1, kColTitleText);
            HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penX));
            int cx = w - 12, cy = 11;
            MoveToEx(hdc, cx - 3, cy - 3, nullptr); LineTo(hdc, cx + 4, cy + 4);
            MoveToEx(hdc, cx + 3, cy - 3, nullptr); LineTo(hdc, cx - 4, cy + 4);
            SelectObject(hdc, oldPen);
            DeleteObject(penX);

            drawSectionHeader(hdc, 2, 23,  w - 4, 20, "Queue Status");
            drawSectionHeader(hdc, 2, 65,  w - 4, 20, "Queued Scenes (.els)");
            drawSectionHeader(hdc, 2, 267, w - 4, 20, "Render Settings");

            // Footer tip strip
            RECT footRc = { 2, h - 38, w - 2, h - 2 };
            HBRUSH brFoot = CreateSolidBrush(kColFooterBg);
            FillRect(hdc, &footRc, brFoot);
            DeleteObject(brFoot);

            SetTextColor(hdc, RGB(215, 218, 226));
            oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_font));
            RECT ftxt = { 8, h - 34, w - 8, h - 4 };
            DrawTextA(hdc, "Auto-loads .camkeys, AO & per-object colours per scene.\nKeep Endorphin visible while batch rendering.",
                      -1, &ftxt, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(hdc, oldF);

            // Exact Property Editor white inner frame + classic outer bevel + title divider
            HPEN pMid = CreatePen(PS_SOLID, 1, kColBevelMid);
            HPEN pDrk = CreatePen(PS_SOLID, 1, kColOuterBdr);
            HPEN pWht = CreatePen(PS_SOLID, 1, kColBevelWhite);
            oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, pMid));
            MoveToEx(hdc, 2, 21, nullptr); LineTo(hdc, w - 2, 21);
            MoveToEx(hdc, 0, h - 1, nullptr); LineTo(hdc, 0, 0); LineTo(hdc, w, 0);
            SelectObject(hdc, pDrk);
            MoveToEx(hdc, 2, 22, nullptr); LineTo(hdc, w - 2, 22);
            MoveToEx(hdc, w - 1, 0, nullptr); LineTo(hdc, w - 1, h - 1); LineTo(hdc, -1, h - 1);
            SelectObject(hdc, pWht);
            MoveToEx(hdc, 1, h - 2, nullptr); LineTo(hdc, 1, 1); LineTo(hdc, w - 1, 1);
            MoveToEx(hdc, w - 2, 1, nullptr); LineTo(hdc, w - 2, h - 2); LineTo(hdc, 0, h - 2);
            SelectObject(hdc, oldPen);
            DeleteObject(pMid); DeleteObject(pDrk); DeleteObject(pWht);

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_NCHITTEST: {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &pt);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (pt.y >= 0 && pt.y < 22) {
                if (pt.x >= rc.right - 24) return HTCLIENT;
                return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_LBUTTONUP: {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (pt.y >= 0 && pt.y < 22 && pt.x >= rc.right - 24) {
                if (g_phase != QueuePhase::Idle) stopQueue();
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColTextMain);
            SetBkColor(hdc, kColRowBg);
            return reinterpret_cast<INT_PTR>(g_brRowBg ? g_brRowBg : GetStockObject(DKGRAY_BRUSH));
        }
        case WM_MEASUREITEM: {
            auto* mis = reinterpret_cast<LPMEASUREITEMSTRUCT>(lParam);
            if (mis->CtlID == kCtlListJobs) {
                mis->itemHeight = 19;
                return TRUE;
            }
            if (mis->CtlID == kCtlComboRes || mis->CtlID == kCtlComboFps) {
                mis->itemHeight = 18;
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
            if (!dis) break;
            HDC hdc = dis->hDC;
            RECT rc = dis->rcItem;

            if (dis->CtlType == ODT_BUTTON) {
                bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
                bool disabled = (dis->itemState & ODS_DISABLED) != 0;
                bool active   = false;
                if (dis->CtlID == kCtlBtnStart)  active = true;
                if (dis->CtlID == kCtlBtnSimTog) active = g_simBeforeExp;

                COLORREF bg = pressed ? kColBtnPress : (active ? kColAccentBg : kColBtnBg);
                if (disabled) bg = RGB(84, 86, 94);
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);

                HBRUSH brBdr = CreateSolidBrush(kColOuterBdr);
                FrameRect(hdc, &rc, brBdr);
                DeleteObject(brBdr);

                char txt[128] = {};
                GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, disabled ? RGB(165, 168, 178) : kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, (active && g_fontBold) ? g_fontBold : g_font));
                DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldF);
                return TRUE;
            }

            if (dis->CtlID == kCtlListJobs && dis->itemID != static_cast<UINT>(-1)) {
                bool sel = (dis->itemState & ODS_SELECTED) != 0;
                JobStatus st = static_cast<JobStatus>(SendMessageA(dis->hwndItem, LB_GETITEMDATA, dis->itemID, 0));
                COLORREF bg = sel ? kColAccentBg : ((st == JobStatus::Done) ? kColDoneBg : ((dis->itemID & 1) ? kColRowAltBg : kColRowBg));
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);

                char txt[260] = {};
                SendMessageA(dis->hwndItem, LB_GETTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt));
                const char* sep = strchr(txt, '|');
                int splitX = rc.left + 96;

                HPEN penGrid = CreatePen(PS_SOLID, 1, kColGridLine);
                HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penGrid));
                MoveToEx(hdc, rc.left, rc.bottom - 1, nullptr);
                LineTo(hdc, rc.right, rc.bottom - 1);
                MoveToEx(hdc, splitX, rc.top, nullptr);
                LineTo(hdc, splitX, rc.bottom);
                SelectObject(hdc, oldPen);
                DeleteObject(penGrid);

                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_font));
                if (sep) {
                    RECT lrc = { rc.left + 8, rc.top, splitX - 4, rc.bottom - 1 };
                    RECT rrc = { splitX + 6, rc.top, rc.right - 4, rc.bottom - 1 };
                    DrawTextA(hdc, txt, static_cast<int>(sep - txt), &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    DrawTextA(hdc, sep + 1, -1, &rrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                } else {
                    RECT frc = { rc.left + 8, rc.top, rc.right - 4, rc.bottom - 1 };
                    DrawTextA(hdc, txt, -1, &frc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                SelectObject(hdc, oldF);
                return TRUE;
            }

            if ((dis->CtlID == kCtlComboRes || dis->CtlID == kCtlComboFps) && dis->itemID != static_cast<UINT>(-1)) {
                bool sel = (dis->itemState & ODS_SELECTED) != 0;
                HBRUSH br = CreateSolidBrush(sel ? kColAccentBg : kColBtnBg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);
                char txt[128] = {};
                SendMessageA(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt));
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_font));
                RECT trc = { rc.left + 6, rc.top, rc.right - 4, rc.bottom };
                DrawTextA(hdc, txt, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldF);
                return TRUE;
            }
            break;
        }
        case WM_TIMER: {
            if (wParam == kTimerTick) {
                onQueueTimerTick();
                return 0;
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == kCtlBtnAdd)    { addScenesDialog(hwnd); return 0; }
            if (id == kCtlBtnAddCur) { addCurrentScene(); return 0; }
            if (id == kCtlBtnRemove) {
                HWND hList = GetDlgItem(hwnd, kCtlListJobs);
                int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                if (sel >= 0 && sel < static_cast<int>(g_jobs.size())) {
                    g_jobs.erase(g_jobs.begin() + sel);
                    refreshUi();
                }
                return 0;
            }
            if (id == kCtlBtnClear) {
                g_jobs.clear();
                refreshUi();
                return 0;
            }
            if (id == kCtlComboRes && code == CBN_SELCHANGE) {
                HWND hCmb = GetDlgItem(hwnd, kCtlComboRes);
                int sel = hCmb ? static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0)) : 0;
                if (sel >= 0 && sel < kResOptCount) g_resIdx = sel;
                return 0;
            }
            if (id == kCtlComboFps && code == CBN_SELCHANGE) {
                HWND hCmb = GetDlgItem(hwnd, kCtlComboFps);
                int sel = hCmb ? static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0)) : 0;
                if (sel >= 0 && sel <= 1) g_fpsIdx = sel;
                return 0;
            }
            if (id == kCtlBtnSimTog) {
                g_simBeforeExp = !g_simBeforeExp;
                refreshUi();
                return 0;
            }
            if (id == kCtlBtnFolder) {
                chooseOutputFolder(hwnd);
                return 0;
            }
            if (id == kCtlBtnDefDir) {
                saveDefaultOutputDir();
                if (g_outputDir.empty()) {
                    refreshUi("  Default output reset to: (Same folder as each .els)");
                } else {
                    std::string m = "  Default output saved: " + g_outputDir;
                    refreshUi(m.c_str());
                }
                return 0;
            }
            if (id == kCtlBtnStart) {
                if (g_phase != QueuePhase::Idle) stopQueue();
                else startQueue();
                return 0;
            }
            if (id == kCtlBtnOpenDir) {
                std::string dir = !g_outputDir.empty() ? g_outputDir
                    : (!g_lastDoneDir.empty() ? g_lastDoneDir
                    : (!g_jobs.empty() ? EndorphinQoL::extractDirA(g_jobs.front().elsPath) : ""));
                if (!dir.empty()) {
                    ShellExecuteA(hwnd, "open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (g_phase != QueuePhase::Idle) stopQueue();
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimerTick);
            if (g_editKeyHook) {
                UnhookWindowsHookEx(g_editKeyHook);
                g_editKeyHook = nullptr;
            }
            g_hwnd = nullptr;
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void showOrFocusWindow(HWND owner) {
    loadDefaultOutputDir();
    g_ownerHwnd = owner;
    if (g_hwnd && IsWindow(g_hwnd)) {
        ShowWindow(g_hwnd, SW_SHOW);
        SetForegroundWindow(g_hwnd);
        refreshUi();
        return;
    }

    if (!g_winClassReg) {
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = &batchQueueWndProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH));
        wc.lpszClassName = "ReEndoBatchRenderQueueWnd";
        if (RegisterClassA(&wc)) g_winClassReg = true;
    }

    int x = 140, y = 140;
    if (owner && IsWindow(owner)) {
        RECT orc = {};
        GetWindowRect(owner, &orc);
        x = orc.left + ((orc.right - orc.left) - kWinW) / 2;
        y = orc.top + ((orc.bottom - orc.top) - kWinH) / 2;
        if (x < 20) x = 20;
        if (y < 20) y = 20;
    }

    g_hwnd = CreateWindowExA(WS_EX_TOOLWINDOW,
                             "ReEndoBatchRenderQueueWnd",
                             "Batch MP4 Render Queue",
                             WS_POPUP | WS_CLIPCHILDREN,
                             x, y, kWinW, kWinH,
                             owner, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (g_hwnd) {
        if (!g_editKeyHook) {
            g_editKeyHook = SetWindowsHookExA(WH_GETMESSAGE, &batchEditGetMsgProc, nullptr, GetCurrentThreadId());
        }
        ShowWindow(g_hwnd, SW_SHOW);
        UpdateWindow(g_hwnd);
        refreshUi();
    }
}

} // namespace EndorphinBatchQueue
