#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <string>

namespace EndorphinProf {

static volatile LONG g_running = 0;
static HANDLE g_profThread = nullptr;
static DWORD g_mainTid = 0;
static DWORD g_profTid = 0;
static uintptr_t g_exeBase = 0;
static uintptr_t g_exeEnd = 0;
static WCHAR g_logPath[MAX_PATH * 2] = {};

static size_t safeScanStack(uintptr_t esp, uintptr_t exeStart, uintptr_t exeEnd,
                            uintptr_t* outAddrs, size_t maxOut) {
    size_t found = 0;
    __try {
        const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(esp);
        // Scan top 4096 bytes (1024 dwords) of stack for return addresses in endorphin.exe code
        for (size_t i = 0; i < 1024 && found < maxOut; ++i) {
            uintptr_t val = sp[i];
            if (val >= exeStart && val < exeEnd) {
                // Deduplicate consecutive identical entries
                if (found == 0 || outAddrs[found - 1] != val) {
                    outAddrs[found++] = val;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return found;
}

struct FreezeRecord {
    double startSec;
    double durationMs;
    uint32_t samples;
    std::unordered_map<uint32_t, uint32_t> exeHits;
    std::unordered_map<uint32_t, uint32_t> eipHits;
};

static std::string describeAddr(uint32_t addr) {
    HMODULE mod = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>((uintptr_t)addr), &mod) && mod) {
        char modPath[MAX_PATH] = {};
        if (GetModuleFileNameA(mod, modPath, MAX_PATH) > 0) {
            const char* base = modPath;
            for (const char* p = modPath; *p; ++p) if (*p == '\\' || *p == '/') base = p + 1;
            char buf[128];
            snprintf(buf, sizeof(buf), "%s+0x%X (0x%08X)", base, (unsigned)((uintptr_t)addr - (uintptr_t)mod), addr);
            return buf;
        }
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "0x%08X", addr);
    return buf;
}

static void writeTopMap(FILE* fp, const std::unordered_map<uint32_t, uint32_t>& m,
                        uint32_t totalSamples, int maxEntries, bool resolveMod) {
    if (m.empty() || totalSamples == 0) {
        fprintf(fp, "  (none)\n");
        return;
    }
    std::vector<std::pair<uint32_t, uint32_t>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    int n = std::min<int>((int)v.size(), maxEntries);
    for (int i = 0; i < n; ++i) {
        double pct = 100.0 * (double)v[i].second / (double)totalSamples;
        if (resolveMod) {
            std::string desc = describeAddr(v[i].first);
            fprintf(fp, "  %6.1f%% (%5u)  %s\n", pct, v[i].second, desc.c_str());
        } else {
            fprintf(fp, "  %6.1f%% (%5u)  0x%08X\n", pct, v[i].second, v[i].first);
        }
    }
}

static bool isExeCodeAddr(uintptr_t addr) {
    // endorphin.exe .text is ~0x00401000 .. 0x00920000
    return addr >= g_exeBase + 0x1000 && addr < g_exeEnd;
}

static DWORD WINAPI profilerThreadProc(LPVOID) {
    g_profTid = GetCurrentThreadId();
    LARGE_INTEGER freq = {}, tStart = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&tStart);

    auto elapsedSec = [&]() -> double {
        LARGE_INTEGER now = {};
        QueryPerformanceCounter(&now);
        return (double)(now.QuadPart - tStart.QuadPart) / (double)freq.QuadPart;
    };

    // Detect main EXE code range from PE header
    g_exeBase = (uintptr_t)GetModuleHandleA(nullptr);
    g_exeEnd = g_exeBase + 0x520000; // safe fallback
    if (g_exeBase) {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_exeBase);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(g_exeBase + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) {
                g_exeEnd = g_exeBase + nt->OptionalHeader.BaseOfCode + nt->OptionalHeader.SizeOfCode;
            }
        }
    }

    // Track per-thread CPU times & handles
    struct ThreadState {
        HANDLE handle = nullptr;
        uint64_t lastCpu100ns = 0;
        uint32_t cpuSamples = 0;
        int priority = 0;
    };
    std::unordered_map<DWORD, ThreadState> threads;

    // Buckets
    uint32_t startupSamples = 0;
    std::unordered_map<uint32_t, uint32_t> startupExeStack;
    std::unordered_map<uint32_t, uint32_t> startupEip;

    uint32_t cpuTotalSamples = 0;
    std::unordered_map<uint32_t, uint32_t> cpuEip;
    std::unordered_map<uint32_t, uint32_t> cpuExeStack;

    uint32_t mainBusySamples = 0;
    std::unordered_map<uint32_t, uint32_t> mainBusyExeStack;
    std::unordered_map<uint32_t, uint32_t> mainBusyEip;

    std::vector<FreezeRecord> freezes;
    bool inBurst = false;
    double burstStartSec = 0.0;
    FreezeRecord curBurst = {};

    // Check if main thread is idle in Windows message pump (NtUserGetMessage / NtUserWaitMessage / win32u / user32)
    auto isIdleMsgPump = [&](uint32_t eip, const uintptr_t* stackAddrs, size_t stackCnt) -> bool {
        // If main thread has NO endorphin.exe user code above MFC Run/PumpMessage or is inside GetMessage
        if (eip >= g_exeBase + 0x1000 && eip < g_exeEnd) return false;
        // If stack has endorphin.exe frames, check if CPU moved or if it's stuck in GetMessage
        // Actually: we detect UI freezes cleanly via BOTH CPU-active samples AND wall-clock blocked stacks
        // where the stack contains endorphin.exe frames (excluding known idle message loop)!
        (void)stackAddrs;
        return stackCnt == 0;
    };

    DWORD myPid = GetCurrentProcessId();
    double lastEnumSec = -10.0;
    double lastFlushSec = -1.7;

    auto flushLog = [&]() {
        if (!g_logPath[0]) return;
        FILE* fp = nullptr;
        _wfopen_s(&fp, g_logPath, L"w");
        if (!fp) return;
        fprintf(fp, "=== Endorphin Sampling Profile (elapsed=%.1fs, exeBase=0x%08X..0x%08X, mainTid=%lu) ===\n\n",
                elapsedSec(), (unsigned)g_exeBase, (unsigned)g_exeEnd, (unsigned long)g_mainTid);

        fprintf(fp, "[Threads observed: %zu]\n", threads.size());
        for (const auto& kv : threads) {
            fprintf(fp, "  tid=%-6lu prio=%-3d cpuSamples=%-6u totalCpuMs=%.1f%s\n",
                    (unsigned long)kv.first, kv.second.priority, kv.second.cpuSamples,
                    (double)kv.second.lastCpu100ns / 10000.0,
                    (kv.first == g_mainTid) ? " [MAIN]" : "");
        }

        fprintf(fp, "\n[1] STARTUP (0-8s, Main Thread wall-clock samples=%u)\n", startupSamples);
        fprintf(fp, " -- Top EIP (module+offset):\n");
        writeTopMap(fp, startupEip, startupSamples, 15, true);
        fprintf(fp, " -- Top endorphin.exe stack frames:\n");
        writeTopMap(fp, startupExeStack, startupSamples, 20, false);

        fprintf(fp, "\n[2] LONG MAIN-THREAD FREEZES / BUSY BURSTS (>= 800ms): count=%zu\n", freezes.size());
        for (size_t i = 0; i < freezes.size(); ++i) {
            const auto& fr = freezes[i];
            fprintf(fp, " -- Freeze #%zu: t=%.1fs, duration=%.0f ms (%u samples)\n",
                    i + 1, fr.startSec, fr.durationMs, fr.samples);
            fprintf(fp, "    Top EIP:\n");
            writeTopMap(fp, fr.eipHits, fr.samples, 8, true);
            fprintf(fp, "    Top endorphin.exe stack frames:\n");
            writeTopMap(fp, fr.exeHits, fr.samples, 12, false);
        }

        fprintf(fp, "\n[3] ALL-THREAD CPU-ACTIVE HOTSPOTS (total active samples=%u)\n", cpuTotalSamples);
        fprintf(fp, " -- Top EIP (module+offset):\n");
        writeTopMap(fp, cpuEip, cpuTotalSamples, 25, true);
        fprintf(fp, " -- Top endorphin.exe stack frames:\n");
        writeTopMap(fp, cpuExeStack, cpuTotalSamples, 25, false);

        fprintf(fp, "\n[4] MAIN THREAD ACTIVE/BUSY (after 8s, samples=%u)\n", mainBusySamples);
        fprintf(fp, " -- Top EIP (module+offset):\n");
        writeTopMap(fp, mainBusyEip, mainBusySamples, 15, true);
        fprintf(fp, " -- Top endorphin.exe stack frames:\n");
        writeTopMap(fp, mainBusyExeStack, mainBusySamples, 20, false);

        fclose(fp);
    };

    while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
        Sleep(10);
        double nowSec = elapsedSec();

        // Refresh thread list every 1.0s
        if (nowSec - lastEnumSec >= 1.0) {
            lastEnumSec = nowSec;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap != INVALID_HANDLE_VALUE) {
                THREADENTRY32 te = {};
                te.dwSize = sizeof(te);
                if (Thread32First(snap, &te)) {
                    do {
                        if (te.th32OwnerProcessID == myPid && te.th32ThreadID != g_profTid) {
                            if (threads.find(te.th32ThreadID) == threads.end()) {
                                HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME | THREAD_QUERY_INFORMATION,
                                                      FALSE, te.th32ThreadID);
                                if (h) {
                                    ThreadState ts = {};
                                    ts.handle = h;
                                    ts.priority = GetThreadPriority(h);
                                    FILETIME ct, et, kt, ut;
                                    if (GetThreadTimes(h, &ct, &et, &kt, &ut)) {
                                        ULARGE_INTEGER k = { kt.dwLowDateTime, kt.dwHighDateTime };
                                        ULARGE_INTEGER u = { ut.dwLowDateTime, ut.dwHighDateTime };
                                        ts.lastCpu100ns = k.QuadPart + u.QuadPart;
                                    }
                                    threads[te.th32ThreadID] = ts;
                                }
                            }
                        }
                    } while (Thread32Next(snap, &te));
                }
                CloseHandle(snap);
            }
        }

        // Sample each thread
        for (auto it = threads.begin(); it != threads.end(); ) {
            DWORD tid = it->first;
            ThreadState& ts = it->second;

            DWORD exitCode = 0;
            if (!GetExitCodeThread(ts.handle, &exitCode) || exitCode != STILL_ACTIVE) {
                CloseHandle(ts.handle);
                it = threads.erase(it);
                continue;
            }
            ts.priority = GetThreadPriority(ts.handle);

            FILETIME ct, et, kt, ut;
            uint64_t curCpu = ts.lastCpu100ns;
            if (GetThreadTimes(ts.handle, &ct, &et, &kt, &ut)) {
                ULARGE_INTEGER k = { kt.dwLowDateTime, kt.dwHighDateTime };
                ULARGE_INTEGER u = { ut.dwLowDateTime, ut.dwHighDateTime };
                curCpu = k.QuadPart + u.QuadPart;
            }
            bool cpuActive = (curCpu > ts.lastCpu100ns);
            ts.lastCpu100ns = curCpu;

            bool isMain = (tid == g_mainTid);
            // Always sample main thread (catches both CPU-bound and mutex/network-blocked freezes);
            // sample worker threads whenever their CPU time increased!
            bool shouldSample = cpuActive || isMain;
            if (!shouldSample) {
                ++it;
                continue;
            }

            uint32_t eip = 0;
            uintptr_t stackAddrs[16] = {};
            size_t stackCnt = 0;

            if (SuspendThread(ts.handle) != (DWORD)-1) {
                CONTEXT ctx = {};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(ts.handle, &ctx)) {
                    eip = (uint32_t)ctx.Eip;
                    stackCnt = safeScanStack((uintptr_t)ctx.Esp, g_exeBase + 0x1000, g_exeEnd, stackAddrs, 16);
                }
                ResumeThread(ts.handle);
            }

            if (eip != 0) {
                if (cpuActive) {
                    ts.cpuSamples++;
                    cpuTotalSamples++;
                    cpuEip[eip]++;
                    if (isExeCodeAddr(eip)) cpuExeStack[eip]++;
                    for (size_t k = 0; k < std::min<size_t>(stackCnt, 8); ++k) {
                        cpuExeStack[(uint32_t)stackAddrs[k]]++;
                    }
                }

                if (isMain) {
                    if (nowSec <= 8.0) {
                        startupSamples++;
                        startupEip[eip]++;
                        if (isExeCodeAddr(eip)) startupExeStack[eip]++;
                        for (size_t k = 0; k < std::min<size_t>(stackCnt, 8); ++k) {
                            startupExeStack[(uint32_t)stackAddrs[k]]++;
                        }
                    } else {
                        bool busy = cpuActive || !isIdleMsgPump(eip, stackAddrs, stackCnt);
                        if (busy) {
                            mainBusySamples++;
                            mainBusyEip[eip]++;
                            if (isExeCodeAddr(eip)) mainBusyExeStack[eip]++;
                            for (size_t k = 0; k < std::min<size_t>(stackCnt, 8); ++k) {
                                mainBusyExeStack[(uint32_t)stackAddrs[k]]++;
                            }
                            if (!inBurst) {
                                inBurst = true;
                                burstStartSec = nowSec;
                                curBurst = {};
                                curBurst.startSec = nowSec;
                            }
                            curBurst.samples++;
                            curBurst.eipHits[eip]++;
                            if (isExeCodeAddr(eip)) curBurst.exeHits[eip]++;
                            for (size_t k = 0; k < std::min<size_t>(stackCnt, 8); ++k) {
                                curBurst.exeHits[(uint32_t)stackAddrs[k]]++;
                            }
                        } else if (inBurst) {
                            double durMs = (nowSec - burstStartSec) * 1000.0;
                            if (durMs >= 800.0 && curBurst.samples >= 30) {
                                curBurst.durationMs = durMs;
                                if (freezes.size() < 20) freezes.push_back(std::move(curBurst));
                            }
                            inBurst = false;
                            curBurst = {};
                        }
                    }
                }
            }
            ++it;
        }

        if (nowSec - lastFlushSec >= 2.0) {
            lastFlushSec = nowSec;
            flushLog();
        }
    }

    if (inBurst) {
        double durMs = (elapsedSec() - burstStartSec) * 1000.0;
        if (durMs >= 800.0 && curBurst.samples >= 30) {
            curBurst.durationMs = durMs;
            if (freezes.size() < 20) freezes.push_back(std::move(curBurst));
        }
    }
    flushLog();

    for (auto& kv : threads) CloseHandle(kv.second.handle);
    return 0;
}

static void start(HMODULE selfDll) {
    if (InterlockedCompareExchange(&g_running, 1, 0) != 0) return;
    g_mainTid = GetCurrentThreadId();
    // Only run profiler when explicitly enabled via ENDORPHIN_PROFILE=1
    if (GetEnvironmentVariableA("ENDORPHIN_PROFILE", nullptr, 0) == 0) {
        InterlockedExchange(&g_running, 0);
        return;
    }

    WCHAR path[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(selfDll, path, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2 - 40) {
        WCHAR* slash = path;
        for (WCHAR* p = path; *p; ++p) if (*p == L'\\' || *p == L'/') slash = p;
        wcscpy_s(slash + 1, 40, L"endorphin_profile.log");
        wcscpy_s(g_logPath, path);
    }
    g_profThread = CreateThread(nullptr, 0, profilerThreadProc, nullptr, 0, nullptr);
}

static void stop() {
    if (InterlockedExchange(&g_running, 0) == 1 && g_profThread) {
        WaitForSingleObject(g_profThread, 500);
        CloseHandle(g_profThread);
        g_profThread = nullptr;
    }
}

} // namespace EndorphinProf
