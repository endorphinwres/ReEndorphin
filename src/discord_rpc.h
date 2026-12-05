#pragma once

// Minimal dependency-free Discord Rich Presence over the local Discord IPC named pipe.
// Shows "Playing Endorphin" with the ReEndorphin logo. Runs on its own background thread,
// reconnects automatically if Discord is started/restarted, and never blocks Endorphin.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace EndorphinDiscord {

// Discord Application ID (the application's name is what Discord shows after "Playing").
// Override at runtime with ENDORPHIN_DISCORD_APP_ID.
static const char kDefaultAppId[] = "1578874583619211364";

// Rich Presence accepts an https image URL directly as large_image (no asset upload needed).
static const char kLogoUrl[] =
    "https://raw.githubusercontent.com/endorphinwres/ReEndorphin/main/assets/ReEndo_Logo.png";

struct DiscordStats {
    bool active = false;
    volatile LONG connects = 0;
    volatile LONG activitySets = 0;
};
static DiscordStats g_stats;

static HANDLE        g_thread    = nullptr;
static HANDLE        g_stopEvent = nullptr;
static char          g_appId[32] = {};
static long long     g_startTime = 0;

static bool isValidAppId(const char* id) {
    size_t n = strlen(id);
    if (n < 15 || n > 21) return false;
    for (size_t i = 0; i < n; ++i) {
        if (id[i] < '0' || id[i] > '9') return false;
    }
    return true;
}

static bool writeFrame(HANDLE pipe, uint32_t opcode, const std::string& json) {
    std::string buf(8 + json.size(), '\0');
    uint32_t len = static_cast<uint32_t>(json.size());
    memcpy(&buf[0], &opcode, 4);
    memcpy(&buf[4], &len, 4);
    memcpy(&buf[8], json.data(), json.size());
    DWORD written = 0;
    return WriteFile(pipe, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr) &&
           written == buf.size();
}

// Drains any pending replies so Discord's pipe buffer never fills. Returns false if the pipe broke.
static bool drainReplies(HANDLE pipe) {
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) return false;
        if (avail == 0) return true;
        char tmp[4096];
        DWORD got = 0;
        if (!ReadFile(pipe, tmp, (avail < sizeof(tmp)) ? avail : sizeof(tmp), &got, nullptr)) return false;
    }
}

static HANDLE connectPipe() {
    for (int i = 0; i < 10; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "\\\\.\\pipe\\discord-ipc-%d", i);
        HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) return h;
    }
    return INVALID_HANDLE_VALUE;
}

static std::string buildActivityJson(uint32_t nonce) {
    char json[1024];
    snprintf(json, sizeof(json),
             "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":{"
             "\"timestamps\":{\"start\":%lld},"
             "\"assets\":{\"large_image\":\"%s\",\"large_text\":\"Endorphin\"}"
             "}},\"nonce\":\"reendo-%u\"}",
             static_cast<unsigned long>(GetCurrentProcessId()), g_startTime, kLogoUrl, nonce);
    return json;
}

static std::string buildClearActivityJson(uint32_t nonce) {
    char json[256];
    snprintf(json, sizeof(json),
             "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu},\"nonce\":\"reendo-clr-%u\"}",
             static_cast<unsigned long>(GetCurrentProcessId()), nonce);
    return json;
}

static bool waitForReady(HANDLE pipe) {
    // Wait up to 2.5s for Discord's READY handshake reply, waking immediately on stop
    for (int i = 0; i < 50; ++i) {
        if (WaitForSingleObject(g_stopEvent, 0) != WAIT_TIMEOUT) return false;
        DWORD avail = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) return false;
        if (avail >= 8) {
            return drainReplies(pipe);
        }
        if (WaitForSingleObject(g_stopEvent, 50) != WAIT_TIMEOUT) return false;
    }
    return false;
}

static DWORD WINAPI rpcThread(LPVOID) {
    uint32_t nonce = 0;
    while (WaitForSingleObject(g_stopEvent, 0) == WAIT_TIMEOUT) {
        HANDLE pipe = connectPipe();
        if (pipe == INVALID_HANDLE_VALUE) {
            // Discord not running yet: retry every 15s
            if (WaitForSingleObject(g_stopEvent, 15000) != WAIT_TIMEOUT) break;
            continue;
        }

        char hs[128];
        snprintf(hs, sizeof(hs), "{\"v\":1,\"client_id\":\"%s\"}", g_appId);
        bool ok = writeFrame(pipe, 0 /*HANDSHAKE*/, hs);
        if (ok) {
            InterlockedIncrement(&g_stats.connects);
            ok = waitForReady(pipe) && writeFrame(pipe, 1 /*FRAME*/, buildActivityJson(++nonce));
            if (ok) InterlockedIncrement(&g_stats.activitySets);
        }

        // Keep the connection alive; clear presence immediately on clean shutdown
        while (ok && WaitForSingleObject(g_stopEvent, 3000) == WAIT_TIMEOUT) {
            ok = drainReplies(pipe);
        }
        if (ok) {
            writeFrame(pipe, 1 /*FRAME*/, buildClearActivityJson(++nonce));
        }
        CloseHandle(pipe);
        if (WaitForSingleObject(g_stopEvent, 0) != WAIT_TIMEOUT) break;
        if (WaitForSingleObject(g_stopEvent, 5000) != WAIT_TIMEOUT) break;
    }
    return 0;
}

static bool loadAppIdFromSidecar(HMODULE selfDll, char* outBuf, size_t cap) {
    if (!selfDll || !outBuf || cap < 24) return false;
    char path[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameA(selfDll, path, static_cast<DWORD>(sizeof(path)));
    if (len == 0 || len >= sizeof(path) - 32) return false;
    char* slash = path;
    for (char* p = path; *p; ++p) if (*p == '\\' || *p == '/') slash = p;
    strcpy_s(slash + 1, sizeof(path) - static_cast<size_t>((slash + 1) - path), "ReEndo_DiscordAppId.txt");
    FILE* fp = nullptr;
    if (fopen_s(&fp, path, "r") != 0 || !fp) return false;
    char line[64] = {};
    bool ok = (fgets(line, sizeof(line), fp) != nullptr);
    fclose(fp);
    if (!ok) return false;
    // Trim whitespace / CR / LF
    size_t s = 0;
    while (line[s] == ' ' || line[s] == '\t' || line[s] == '\r' || line[s] == '\n') ++s;
    size_t e = strlen(line);
    while (e > s && (line[e - 1] == ' ' || line[e - 1] == '\t' || line[e - 1] == '\r' || line[e - 1] == '\n')) --e;
    line[e] = '\0';
    if (!isValidAppId(line + s)) return false;
    strncpy_s(outBuf, cap, line + s, _TRUNCATE);
    return true;
}

static void install(HMODULE selfDll = nullptr) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_DISCORD", nullptr, 0) > 0) return;

    char resolvedId[32] = {};
    DWORD n = GetEnvironmentVariableA("ENDORPHIN_DISCORD_APP_ID", resolvedId, sizeof(resolvedId));
    if (n == 0 || n >= sizeof(resolvedId) || !isValidAppId(resolvedId)) {
        if (!loadAppIdFromSidecar(selfDll, resolvedId, sizeof(resolvedId))) {
            if (!isValidAppId(kDefaultAppId)) return;
            strncpy_s(resolvedId, kDefaultAppId, _TRUNCATE);
        }
    }
    strncpy_s(g_appId, resolvedId, _TRUNCATE);

    g_startTime = static_cast<long long>(time(nullptr));
    g_stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!g_stopEvent) return;
    g_thread = CreateThread(nullptr, 64 * 1024, &rpcThread, nullptr, 0, nullptr);
    g_stats.active = (g_thread != nullptr);
}

static void shutdown(bool processTerminating) {
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_thread) {
        if (!processTerminating) WaitForSingleObject(g_thread, 1000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_stopEvent) {
        CloseHandle(g_stopEvent);
        g_stopEvent = nullptr;
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap, "discordActive=%d connects=%ld activitySets=%ld",
             g_stats.active ? 1 : 0, g_stats.connects, g_stats.activitySets);
}

} // namespace EndorphinDiscord
