#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <intrin.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace EndorphinQoL {

// ============================================================================
// Configuration & Diagnostics
// ============================================================================
struct QoLConfig {
    bool     enabled            = true;
    uint32_t maxUndoLevels      = 30;   // ENDORPHIN_UNDO_LEVELS (1..200)
    uint32_t autosaveIntervalMs = 60000;  // ENDORPHIN_AUTOSAVE_SEC (default 60s, 0 disables)
    uint32_t maxBackups         = 10;   // ENDORPHIN_MAX_BACKUPS (default 10, 0 disables)
    uint32_t baselineDebounceMs = 400;  // Wait after edits before refreshing idle baseline
    uint32_t coalesceResetMs    = 250;  // Unstick Endorphin's UndoManager coalesceState==2 bug
};

struct QoLStats {
    bool active = false;
    bool undoHooksActive = false;
    bool backupHooksActive = false;
    bool crashExtPatched = false;
    bool crashHandlerActive = false;
    volatile LONG snapUndoCaptures = 0;
    volatile LONG snapUndoRestores = 0;
    volatile LONG snapRedoRestores = 0;
    volatile LONG timelineClearsBlocked = 0;
    volatile LONG coalesceUnstuck = 0;
    volatile LONG cleanBackupsSaved = 0;
    volatile LONG preSaveBackups = 0;
    volatile LONG preSimBackups = 0;
    volatile LONG autosaveBackups = 0;
    volatile LONG backupsPruned = 0;
};

static QoLConfig g_cfg;
static QoLStats  g_stats;

// ============================================================================
// File & Hash Utilities (pure Win32, testable outside Endorphin)
// ============================================================================
static inline bool fileExistsA(const std::string& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static inline uint64_t hashFileFnv1a(const std::string& path, uint64_t* outSize = nullptr) {
    if (outSize) *outSize = 0;
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;

    uint64_t hash = 14695981039346656037ULL;
    uint64_t total = 0;
    uint8_t buf[32768];
    DWORD readBytes = 0;
    while (ReadFile(h, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
        total += readBytes;
        for (DWORD i = 0; i < readBytes; ++i) {
            hash ^= buf[i];
            hash *= 1099511628211ULL;
        }
    }
    CloseHandle(h);
    if (outSize) *outSize = total;
    return (total > 0) ? hash : 0;
}

static inline bool ensureDirA(const std::string& dir) {
    if (dir.empty()) return false;
    DWORD attr = GetFileAttributesA(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    // Create parent chain if needed
    size_t pos = dir.find_first_of("\\/", 3);
    while (pos != std::string::npos) {
        std::string sub = dir.substr(0, pos);
        CreateDirectoryA(sub.c_str(), nullptr);
        pos = dir.find_first_of("\\/", pos + 1);
    }
    CreateDirectoryA(dir.c_str(), nullptr);
    attr = GetFileAttributesA(dir.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
}

static inline std::string extractDirA(const std::string& path) {
    size_t pos = path.find_last_of("\\/");
    if (pos == std::string::npos) return "";
    return path.substr(0, pos);
}

static inline std::string extractStemA(const std::string& path) {
    size_t slash = path.find_last_of("\\/");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
    // Sanitize filename characters
    for (char& c : name) {
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
            c == '\\' || c == '|' || c == '?' || c == '*') {
            c = '_';
        }
    }
    if (name.empty()) name = "Untitled";
    return name;
}

static inline void deleteDirectoryFilesA(const std::string& dir) {
    if (dir.empty()) return;
    std::string pattern = dir + "\\*";
    WIN32_FIND_DATAA fd = {};
    HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::string full = dir + "\\" + fd.cFileName;
                DeleteFileA(full.c_str());
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
    RemoveDirectoryA(dir.c_str());
}

static inline void cleanupStaleTempUndoDirs(const std::string& tempRoot) {
    if (tempRoot.empty()) return;
    std::string base = tempRoot;
    while (!base.empty() && (base.back() == '\\' || base.back() == '/')) base.pop_back();
    std::string pattern = base + "\\ReEndo_Undo_*";
    DWORD myPid = GetCurrentProcessId();
    WIN32_FIND_DATAA fd = {};
    HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const char* p = fd.cFileName + strlen("ReEndo_Undo_");
        char* endPtr = nullptr;
        unsigned long pid = strtoul(p, &endPtr, 10);
        if (!endPtr || *endPtr != '\0' || pid == 0 || pid == myPid) continue;
        // Check if owning process is still alive
        bool alive = false;
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
        if (hProc) {
            DWORD exitCode = 0;
            if (GetExitCodeProcess(hProc, &exitCode) && exitCode == STILL_ACTIVE) {
                alive = true;
            }
            CloseHandle(hProc);
        }
        if (!alive) {
            deleteDirectoryFilesA(base + "\\" + fd.cFileName);
        }
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);
}

// ============================================================================
// Pure Testable Core #1: Multi-Level Snapshot Undo / Redo History
// ============================================================================
struct SnapshotEntry {
    std::string path;
    uint64_t    hash = 0;
    uint64_t    size = 0;

    bool valid() const { return !path.empty() && hash != 0 && fileExistsA(path); }
    void clear() { path.clear(); hash = 0; size = 0; }
};

enum class ClearCallerKind {
    PreMutation,   // clearAllHistory called BEFORE scene is modified
    PostMutation,  // clearAllHistory called AFTER scene is modified (e.g. gizmo drag)
    Unknown        // Auto-detect via hash comparison against lastBaseline
};

class SnapshotUndoHistory {
public:
    using SaveFn = std::function<bool(const std::string& path)>;
    using LoadFn = std::function<bool(const std::string& path)>;

    void init(const std::string& tempDir, uint32_t maxLevels) {
        m_tempDir = tempDir;
        while (!m_tempDir.empty() && (m_tempDir.back() == '\\' || m_tempDir.back() == '/')) {
            m_tempDir.pop_back();
        }
        m_maxLevels = (maxLevels < 1) ? 1 : (maxLevels > 200 ? 200 : maxLevels);
        ensureDirA(m_tempDir);
        clearAll();
    }

    void shutdown() {
        clearAll();
        if (!m_tempDir.empty()) {
            deleteDirectoryFilesA(m_tempDir);
            m_tempDir.clear();
        }
    }

    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    size_t undoDepth() const { return m_undo.size(); }
    size_t redoDepth() const { return m_redo.size(); }
    bool baselineDirty() const { return m_baselineDirty; }
    uint64_t baselineDirtyTick() const { return m_baselineDirtyTick; }
    const SnapshotEntry& lastBaseline() const { return m_lastBaseline; }

    void clearAll() {
        std::vector<std::string> toDelete;
        for (const auto& e : m_undo) toDelete.push_back(e.path);
        for (const auto& e : m_redo) toDelete.push_back(e.path);
        if (!m_lastBaseline.path.empty()) toDelete.push_back(m_lastBaseline.path);
        if (!m_preNativeBaseline.path.empty()) toDelete.push_back(m_preNativeBaseline.path);
        m_undo.clear();
        m_redo.clear();
        m_lastBaseline.clear();
        m_preNativeBaseline.clear();
        m_baselineDirty = false;
        m_baselineDirtyTick = 0;
        for (const auto& p : toDelete) {
            if (!p.empty()) DeleteFileA(p.c_str());
        }
    }

    // Call right after a scene finishes loading from disk: copy the already-saved file directly
    // (NEVER call FUN_00469800/FUN_0059b5a0 during load — that overwrites starting poses with T-pose!)
    bool resetWithBaselineFromFile(const std::string& srcFile) {
        clearAll();
        if (m_tempDir.empty() || !fileExistsA(srcFile)) return false;
        ensureDirA(m_tempDir);
        char fileBuf[64];
        snprintf(fileBuf, sizeof(fileBuf), "snap_%06u.els", ++m_seq);
        std::string path = m_tempDir + "\\" + fileBuf;
        if (!CopyFileA(srcFile.c_str(), path.c_str(), FALSE)) {
            return false;
        }
        uint64_t sz = 0;
        uint64_t h = hashFileFnv1a(path, &sz);
        if (h == 0 || sz == 0) {
            DeleteFileA(path.c_str());
            return false;
        }
        m_lastBaseline = { path, h, sz };
        m_baselineDirty = false;
        return true;
    }

    // Call right after a scene finishes loading or a new scene is created (used by tests)
    bool resetWithBaseline(const SaveFn& saveFn) {
        clearAll();
        SnapshotEntry snap = captureTempSnapshot(saveFn);
        if (!snap.valid()) return false;
        m_lastBaseline = snap;
        m_baselineDirty = false;
        return true;
    }

    // Call when Endorphin's native UndoManager pushes a command
    void onNativeCommandPushed(uint32_t nativeCountBeforePush, uint64_t nowMs) {
        if (nativeCountBeforePush == 0 && m_lastBaseline.valid()) {
            std::string oldPre = m_preNativeBaseline.path;
            m_preNativeBaseline = m_lastBaseline;
            maybeDeleteIfUnreferenced(oldPre);
        }
        clearRedoStack();
        m_baselineDirty = true;
        m_baselineDirtyTick = nowMs;
    }

    // Call when native Undo / Redo runs
    void onNativeUndoOrRedo(uint32_t nativeCountAfter, uint64_t nowMs) {
        if (nativeCountAfter == 0) {
            std::string oldPre = m_preNativeBaseline.path;
            m_preNativeBaseline.clear();
            maybeDeleteIfUnreferenced(oldPre);
        }
        m_baselineDirty = true;
        m_baselineDirtyTick = nowMs;
    }

    // Call on idle once baselineDebounceMs has elapsed after last mutation
    bool refreshBaselineIfDirty(const SaveFn& saveFn, uint64_t nowMs, uint32_t debounceMs) {
        if (!m_baselineDirty) return false;
        if (nowMs >= m_baselineDirtyTick && (nowMs - m_baselineDirtyTick) < debounceMs) return false;
        SnapshotEntry snap = captureTempSnapshot(saveFn);
        if (!snap.valid()) return false; // Keep m_baselineDirty = true so we retry once idle/editable
        m_baselineDirty = false;
        if (m_lastBaseline.valid() && snap.hash == m_lastBaseline.hash) {
            DeleteFileA(snap.path.c_str());
            return true;
        }
        std::string oldBase = m_lastBaseline.path;
        m_lastBaseline = snap;
        maybeDeleteIfUnreferenced(oldBase);
        return true;
    }

    // Call from UndoManager::clearAllHistory when an edit is wiping native undo
    bool onEditClearHistory(ClearCallerKind kind, uint32_t nativeUndoCount, uint64_t nowMs, const SaveFn& saveFn) {
        // If native edits happened before this destructive edit, preserve the state before those native edits too
        if (nativeUndoCount > 0 && m_preNativeBaseline.valid()) {
            pushUndoUnique(m_preNativeBaseline);
            std::string oldPre = m_preNativeBaseline.path;
            m_preNativeBaseline.clear();
            maybeDeleteIfUnreferenced(oldPre);
        } else if (!m_preNativeBaseline.path.empty()) {
            std::string oldPre = m_preNativeBaseline.path;
            m_preNativeBaseline.clear();
            maybeDeleteIfUnreferenced(oldPre);
        }

        clearRedoStack();

        if (kind == ClearCallerKind::PostMutation) {
            // Scene is ALREADY modified; lastBaseline holds the pre-edit state!
            bool pushed = false;
            if (m_lastBaseline.valid()) {
                pushed = pushUndoUnique(m_lastBaseline);
            }
            SnapshotEntry cur = captureTempSnapshot(saveFn);
            if (cur.valid()) {
                if (m_lastBaseline.valid() && cur.hash == m_lastBaseline.hash) {
                    // Nothing actually changed; drop redundant snapshot and pop if we just pushed identical
                    DeleteFileA(cur.path.c_str());
                } else {
                    std::string oldBase = m_lastBaseline.path;
                    m_lastBaseline = cur;
                    m_baselineDirty = false;
                    maybeDeleteIfUnreferenced(oldBase);
                }
            } else {
                m_baselineDirty = true;
                m_baselineDirtyTick = nowMs;
            }
            return pushed;
        }

        if (kind == ClearCallerKind::PreMutation) {
            // Scene is STILL in its pre-edit state right now!
            SnapshotEntry cur = captureTempSnapshot(saveFn);
            if (!cur.valid()) {
                if (m_lastBaseline.valid()) {
                    bool pushed = pushUndoUnique(m_lastBaseline);
                    m_baselineDirty = true;
                    m_baselineDirtyTick = nowMs;
                    return pushed;
                }
                return false;
            }
            // Reuse existing baseline file if identical hash to avoid extra temp files
            SnapshotEntry toPush = cur;
            if (m_lastBaseline.valid() && cur.hash == m_lastBaseline.hash) {
                DeleteFileA(cur.path.c_str());
                toPush = m_lastBaseline;
            } else {
                std::string oldBase = m_lastBaseline.path;
                m_lastBaseline = cur;
                maybeDeleteIfUnreferenced(oldBase);
            }
            bool pushed = pushUndoUnique(toPush);
            m_baselineDirty = true;
            m_baselineDirtyTick = nowMs;
            return pushed;
        }

        // ClearCallerKind::Unknown: auto-detect via hash comparison
        SnapshotEntry cur = captureTempSnapshot(saveFn);
        if (!cur.valid()) {
            if (m_lastBaseline.valid()) {
                bool pushed = pushUndoUnique(m_lastBaseline);
                m_baselineDirty = true;
                m_baselineDirtyTick = nowMs;
                return pushed;
            }
            return false;
        }
        if (m_lastBaseline.valid() && cur.hash != m_lastBaseline.hash) {
            // Looks post-mutation (or had unrefreshed edits): push lastBaseline, advance baseline to cur
            bool pushed = pushUndoUnique(m_lastBaseline);
            std::string oldBase = m_lastBaseline.path;
            m_lastBaseline = cur;
            m_baselineDirty = false;
            maybeDeleteIfUnreferenced(oldBase);
            return pushed;
        } else {
            // Same as lastBaseline -> pre-mutation
            if (m_lastBaseline.valid()) {
                DeleteFileA(cur.path.c_str());
                cur = m_lastBaseline;
            } else {
                m_lastBaseline = cur;
            }
            bool pushed = pushUndoUnique(cur);
            m_baselineDirty = true;
            m_baselineDirtyTick = nowMs;
            return pushed;
        }
    }

    // Perform one snapshot Undo step
    bool undo(const SaveFn& saveFn, const LoadFn& loadFn) {
        if (m_undo.empty()) return false;
        SnapshotEntry cur = captureTempSnapshot(saveFn);

        // Pop the top undo entry, skipping any identical-hash no-op entries
        SnapshotEntry target;
        while (!m_undo.empty()) {
            SnapshotEntry cand = m_undo.back();
            m_undo.pop_back();
            if (!cand.valid()) {
                maybeDeleteIfUnreferenced(cand.path);
                continue;
            }
            if (cur.valid() && cand.hash == cur.hash) {
                maybeDeleteIfUnreferenced(cand.path);
                continue;
            }
            target = cand;
            break;
        }

        if (!target.valid()) {
            if (cur.valid()) maybeDeleteIfUnreferenced(cur.path);
            return false;
        }

        // Push current state to redo stack
        if (cur.valid()) {
            pushRedoUnique(cur);
        }

        if (!loadFn(target.path)) {
            // Restore failed: roll back undo/redo stack
            if (cur.valid() && !m_redo.empty() && m_redo.back().path == cur.path) {
                m_redo.pop_back();
                maybeDeleteIfUnreferenced(cur.path);
            }
            m_undo.push_back(target);
            return false;
        }

        std::string oldBase = m_lastBaseline.path;
        std::string oldPre = m_preNativeBaseline.path;
        m_lastBaseline = target;
        m_preNativeBaseline.clear();
        m_baselineDirty = false;
        maybeDeleteIfUnreferenced(oldBase);
        maybeDeleteIfUnreferenced(oldPre);
        return true;
    }

    // Perform one snapshot Redo step
    bool redo(const SaveFn& saveFn, const LoadFn& loadFn) {
        if (m_redo.empty()) return false;
        SnapshotEntry cur = captureTempSnapshot(saveFn);

        SnapshotEntry target;
        while (!m_redo.empty()) {
            SnapshotEntry cand = m_redo.back();
            m_redo.pop_back();
            if (!cand.valid()) {
                maybeDeleteIfUnreferenced(cand.path);
                continue;
            }
            if (cur.valid() && cand.hash == cur.hash) {
                maybeDeleteIfUnreferenced(cand.path);
                continue;
            }
            target = cand;
            break;
        }

        if (!target.valid()) {
            if (cur.valid()) maybeDeleteIfUnreferenced(cur.path);
            return false;
        }

        if (cur.valid()) {
            pushUndoUnique(cur);
        }

        if (!loadFn(target.path)) {
            if (cur.valid() && !m_undo.empty() && m_undo.back().path == cur.path) {
                m_undo.pop_back();
                maybeDeleteIfUnreferenced(cur.path);
            }
            m_redo.push_back(target);
            return false;
        }

        std::string oldBase = m_lastBaseline.path;
        std::string oldPre = m_preNativeBaseline.path;
        m_lastBaseline = target;
        m_preNativeBaseline.clear();
        m_baselineDirty = false;
        maybeDeleteIfUnreferenced(oldBase);
        maybeDeleteIfUnreferenced(oldPre);
        return true;
    }

private:
    SnapshotEntry captureTempSnapshot(const SaveFn& saveFn) {
        SnapshotEntry out;
        if (m_tempDir.empty() || !saveFn) return out;
        ensureDirA(m_tempDir);
        char fileBuf[64];
        snprintf(fileBuf, sizeof(fileBuf), "snap_%06u.els", ++m_seq);
        std::string path = m_tempDir + "\\" + fileBuf;
        if (!saveFn(path)) {
            DeleteFileA(path.c_str());
            return out;
        }
        uint64_t sz = 0;
        uint64_t h = hashFileFnv1a(path, &sz);
        if (h == 0 || sz == 0) {
            DeleteFileA(path.c_str());
            return out;
        }
        out.path = path;
        out.hash = h;
        out.size = sz;
        return out;
    }

    bool isPathReferenced(const std::string& path) const {
        if (path.empty()) return false;
        if (m_lastBaseline.path == path) return true;
        if (m_preNativeBaseline.path == path) return true;
        for (const auto& e : m_undo) if (e.path == path) return true;
        for (const auto& e : m_redo) if (e.path == path) return true;
        return false;
    }

    void maybeDeleteIfUnreferenced(const std::string& path) {
        if (!path.empty() && !isPathReferenced(path)) {
            DeleteFileA(path.c_str());
        }
    }

    bool pushUndoUnique(const SnapshotEntry& e) {
        if (!e.valid()) return false;
        if (!m_undo.empty() && m_undo.back().hash == e.hash) {
            return false;
        }
        m_undo.push_back(e);
        while (m_undo.size() > m_maxLevels) {
            std::string oldPath = m_undo.front().path;
            m_undo.erase(m_undo.begin());
            maybeDeleteIfUnreferenced(oldPath);
        }
        return true;
    }

    bool pushRedoUnique(const SnapshotEntry& e) {
        if (!e.valid()) return false;
        if (!m_redo.empty() && m_redo.back().hash == e.hash) {
            return false;
        }
        m_redo.push_back(e);
        while (m_redo.size() > m_maxLevels) {
            std::string oldPath = m_redo.front().path;
            m_redo.erase(m_redo.begin());
            maybeDeleteIfUnreferenced(oldPath);
        }
        return true;
    }

    void clearRedoStack() {
        std::vector<std::string> oldPaths;
        oldPaths.reserve(m_redo.size());
        for (const auto& e : m_redo) oldPaths.push_back(e.path);
        m_redo.clear();
        for (const auto& p : oldPaths) maybeDeleteIfUnreferenced(p);
    }

    std::string m_tempDir;
    uint32_t    m_maxLevels = 30;
    uint32_t    m_seq = 0;
    std::vector<SnapshotEntry> m_undo;
    std::vector<SnapshotEntry> m_redo;
    SnapshotEntry m_lastBaseline;
    SnapshotEntry m_preNativeBaseline;
    bool          m_baselineDirty = false;
    uint64_t      m_baselineDirtyTick = 0;
};

// ============================================================================
// Pure Testable Core #2: Clean Rolling Backup Manager
// ============================================================================
class RollingBackupManager {
public:
    void init(const std::string& fallbackDir, uint32_t maxBackups) {
        m_fallbackDir = fallbackDir;
        while (!m_fallbackDir.empty() && (m_fallbackDir.back() == '\\' || m_fallbackDir.back() == '/')) {
            m_fallbackDir.pop_back();
        }
        m_maxBackups = maxBackups;
        m_lastBackupHash = 0;
        m_lastBackupPath.clear();
        m_seq = 0;
    }

    void resetSceneTracking() {
        m_lastBackupHash = 0;
        m_lastBackupPath.clear();
    }

    // Resolve backup folder: "<sceneDir>\ReEndo_Backups" or fallback dir for untitled scenes
    std::string resolveBackupDir(const std::string& scenePath) const {
        std::string dir = extractDirA(scenePath);
        if (!dir.empty()) {
            return dir + "\\ReEndo_Backups";
        }
        return m_fallbackDir;
    }

    // Back up an existing file on disk (e.g. before Save overwrites it, or copying a fresh baseline)
    // Returns true if a new backup file was written; false if skipped (identical hash or disabled)
    bool backupFromFile(const std::string& sourceFile, const std::string& scenePath,
                        const char* tag, std::string* outDestPath = nullptr, uint32_t* outPruned = nullptr) {
        if (outPruned) *outPruned = 0;
        if (m_maxBackups == 0 || !fileExistsA(sourceFile)) return false;

        uint64_t sz = 0;
        uint64_t h = hashFileFnv1a(sourceFile, &sz);
        if (h == 0 || sz == 0) return false;

        // Deduplicate if identical to last backup and last backup still exists
        if (h == m_lastBackupHash && fileExistsA(m_lastBackupPath)) {
            if (outDestPath) *outDestPath = m_lastBackupPath;
            return false;
        }

        std::string backupDir = resolveBackupDir(scenePath);
        if (!ensureDirA(backupDir)) {
            // Fallback if scene directory is read-only
            if (m_fallbackDir.empty() || !ensureDirA(m_fallbackDir)) return false;
            backupDir = m_fallbackDir;
        }

        std::string stem = extractStemA(scenePath);
        std::string dest = makeBackupFilename(backupDir, stem, tag);

        if (!CopyFileA(sourceFile.c_str(), dest.c_str(), FALSE)) {
            return false;
        }

        m_lastBackupHash = h;
        m_lastBackupPath = dest;
        if (outDestPath) *outDestPath = dest;

        uint32_t pruned = pruneOldBackups(backupDir, stem);
        if (outPruned) *outPruned = pruned;
        return true;
    }

    // Back up live scene via callback (saves to temp file first, hashes, moves if changed)
    bool backupLiveScene(const std::string& tempDir, const std::string& scenePath, const char* tag,
                         const std::function<bool(const std::string&)>& saveFn,
                         std::string* outDestPath = nullptr, uint32_t* outPruned = nullptr) {
        if (outPruned) *outPruned = 0;
        if (m_maxBackups == 0 || !saveFn || tempDir.empty()) return false;
        ensureDirA(tempDir);
        char tmpName[64];
        snprintf(tmpName, sizeof(tmpName), "bk_tmp_%06u.els", ++m_seq);
        std::string tmpPath = tempDir + "\\" + tmpName;
        if (!saveFn(tmpPath)) {
            DeleteFileA(tmpPath.c_str());
            return false;
        }
        bool written = backupFromFile(tmpPath, scenePath, tag, outDestPath, outPruned);
        DeleteFileA(tmpPath.c_str());
        return written;
    }

    uint64_t lastBackupHash() const { return m_lastBackupHash; }
    const std::string& lastBackupPath() const { return m_lastBackupPath; }

private:
    std::string makeBackupFilename(const std::string& dir, const std::string& stem, const char* tag) {
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        char stamp[96];
        snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u_%02u-%02u-%02u",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        std::string base = dir + "\\" + stem + "_" + stamp;
        if (tag && tag[0]) {
            base += "_";
            base += tag;
        }
        std::string candidate = base + ".els";
        if (!fileExistsA(candidate)) return candidate;
        for (int n = 1; n <= 99; ++n) {
            char suf[16];
            snprintf(suf, sizeof(suf), "_%02d.els", n);
            candidate = base + suf;
            if (!fileExistsA(candidate)) return candidate;
        }
        return base + "_99.els";
    }

    uint32_t pruneOldBackups(const std::string& dir, const std::string& stem) {
        if (m_maxBackups == 0) return 0;
        std::string prefix = stem + "_";
        std::string pattern = dir + "\\" + prefix + "*.els";
        struct Item {
            std::string path;
            uint64_t    writeTime;
            std::string name;
        };
        std::vector<Item> items;
        WIN32_FIND_DATAA fd = {};
        HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return 0;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            uint64_t ft = (static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) |
                          static_cast<uint64_t>(fd.ftLastWriteTime.dwLowDateTime);
            items.push_back({ dir + "\\" + fd.cFileName, ft, fd.cFileName });
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);

        if (items.size() <= m_maxBackups) return 0;
        // Sort newest first (by writeTime desc, tie-break by filename desc)
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.writeTime != b.writeTime) return a.writeTime > b.writeTime;
            return a.name > b.name;
        });

        uint32_t deleted = 0;
        for (size_t i = m_maxBackups; i < items.size(); ++i) {
            if (DeleteFileA(items[i].path.c_str())) {
                deleted++;
            }
        }
        return deleted;
    }

    std::string m_fallbackDir;
    uint32_t    m_maxBackups = 10;
    uint64_t    m_lastBackupHash = 0;
    std::string m_lastBackupPath;
    uint32_t    m_seq = 0;
};

#ifndef REENDO_QOL_CORE_ONLY
// ============================================================================
// Endorphin 2.7.1.7332 Runtime Hooks & Crash Diagnostics
// ============================================================================
static constexpr uintptr_t kAddrOnEditUndo       = 0x00435270; // __thiscall void(CMainFrame*)
static constexpr uintptr_t kAddrOnEditRedo       = 0x00435290; // __thiscall void(CMainFrame*)
static constexpr uintptr_t kAddrOnUpdateEditUndo = 0x004345B0; // __thiscall void(CMainFrame*, CCmdUI*) [RET 4]
static constexpr uintptr_t kAddrOnUpdateEditRedo = 0x004345E0; // __thiscall void(CMainFrame*, CCmdUI*) [RET 4]
static constexpr uintptr_t kAddrUndoClearAll     = 0x00666120; // __thiscall void(UndoManager*)
static constexpr uintptr_t kAddrUndoPushCmd      = 0x00666210; // __thiscall void(UndoManager*, void*) [RET 4]
static constexpr uintptr_t kAddrDocLoadScene     = 0x00466A30; // __thiscall int(CEndorphinDoc*, const char*) [RET 4]
static constexpr uintptr_t kAddrDocOnSave        = 0x004666E0; // __thiscall int(CEndorphinDoc*, const char*) [RET 4]
static constexpr uintptr_t kAddrDocOnNew         = 0x00466970; // __thiscall int(CEndorphinDoc*)
static constexpr uintptr_t kAddrDocOnNewTemplate = 0x00467050; // __thiscall int(CEndorphinDoc*, uint32_t) [RET 4]
static constexpr uintptr_t kAddrReloadCharacter  = 0x00436130; // __thiscall void(CMainFrame*)
static constexpr uintptr_t kAddrStartSimulation  = 0x004F28E0; // __thiscall void(void*, int) [RET 4]
static constexpr uintptr_t kAddrAppOnIdle        = 0x00465010; // __thiscall int(CWinApp*, long) [RET 4]
static constexpr uintptr_t kAddrSetSelection     = 0x00469000; // __thiscall void(VMCSEngine*, void* vec, int flag) [RET 8]
static constexpr uintptr_t kAddrCrashFilter      = 0x00464890; // LONG WINAPI(PEXCEPTION_POINTERS) [RET 4]
static constexpr uintptr_t kAddrCrashBackupExt   = 0x009396CC; // "_backup.ens\0" (12 bytes)
static constexpr uintptr_t kAddrCrashMsgSaveFail = 0x00939518; // "endorphin performed an illegal operation while trying to save..." (95 bytes)
static constexpr uintptr_t kAddrCrashMsgClean    = 0x00939648; // "endorphin has performed an illegal operation. No changes need..." (100 bytes)
static constexpr uintptr_t kAddrCrashMsgPrompt   = 0x009396D8; // "endorphin has performed an illegal operation and will shut down..." (101 bytes)

// Verified Endorphin internal helpers & singletons
static constexpr uintptr_t kPtrDocSingleton      = 0x00AD6C80; // CEndorphinDoc*
static constexpr uintptr_t kPtrVmcsSingleton     = 0x00AD7CD8; // VMCSEngine*
static constexpr uintptr_t kPtrUndoSingleton     = 0x00B59420; // UndoManager*
static constexpr uintptr_t kPtrStrSceneLiteral   = 0x00A9F23C; // const char* -> "Scene"
static constexpr uintptr_t kRttiPropertySource   = 0x00A2E2D8; // RTTI: PropertySource
static constexpr uintptr_t kRttiTriggeredEvent   = 0x00A2E914; // RTTI: NMData::TriggeredEventData

static constexpr uintptr_t kAddrFramePreEdit     = 0x004332B0; // __thiscall void(CMainFrame*)
static constexpr uintptr_t kAddrFramePostEdit    = 0x004332D0; // __thiscall void(CMainFrame*)
static constexpr uintptr_t kAddrGetVmcsEngine    = 0x00465B30; // __cdecl void*()
static constexpr uintptr_t kAddrNativeUndo       = 0x00468C80; // __thiscall void(VMCSEngine*)
static constexpr uintptr_t kAddrNativeRedo       = 0x00468CA0; // __thiscall void(VMCSEngine*)
static constexpr uintptr_t kAddrGetSelList       = 0x00469170; // __thiscall const void*(VMCSEngine*)
static constexpr uintptr_t kAddrIsSelEmpty       = 0x004AEC60; // __thiscall uint8_t(SelectionMgr*)
static constexpr uintptr_t kAddrRtDynamicCast    = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)
static constexpr uintptr_t kAddrSaveSceneSilent  = 0x00469800; // __thiscall void(VMCSEngine*, const char*) [RET 4]
static constexpr uintptr_t kAddrStopPlaybackSim  = 0x00472350; // __thiscall void(RuntimeEngine*)
static constexpr uintptr_t kAddrGetFileProject   = 0x006690D0; // __cdecl void*()
static constexpr uintptr_t kAddrFindProjectEntry = 0x00668F50; // __thiscall void*(FileProject*, uint32_t, msvc8_str*, msvc8_str*) [RET 0xC]

// Endorphin's msvcp80 / MFC IAT slots (zero ABI layout assumptions)
static constexpr uintptr_t kIatMsvc8StrCtorCStr  = 0x00924FE4; // __thiscall void*(void*, const char*) [RET 4]
static constexpr uintptr_t kIatMsvc8StrAssign    = 0x00924FDC; // __thiscall void*(void*, const void*) [RET 4]
static constexpr uintptr_t kIatMsvc8StrCStr      = 0x00924FF0; // __thiscall const char*(const void*)
static constexpr uintptr_t kIatMsvc8StrDtor      = 0x00924FF4; // __thiscall void(void*)
static constexpr uintptr_t kIatCStringCStr       = 0x00924300; // __thiscall const char*(const void*)

// Function pointer typedefs
typedef void (__fastcall *FnThisVoid)(void* self, void* edx);
typedef void (__fastcall *FnThisPtr)(void* self, void* edx, void* arg);
typedef void (__fastcall *FnThisInt)(void* self, void* edx, int arg);
typedef void (__fastcall *FnThisCStr)(void* self, void* edx, const char* s);
typedef int  (__fastcall *FnThisRetInt)(void* self, void* edx);
typedef int  (__fastcall *FnThisCStrRetInt)(void* self, void* edx, const char* s);
typedef int  (__fastcall *FnThisU32RetInt)(void* self, void* edx, uint32_t v);
typedef int  (__fastcall *FnThisLongRetInt)(void* self, void* edx, long v);
typedef void (__fastcall *FnSetSelection)(void* vmcs, void* edx, void* vec, int flag);
typedef uint8_t (__fastcall *FnThisRetU8)(void* self, void* edx);
typedef const uint8_t* (__fastcall *FnThisRetConstU8Ptr)(void* self, void* edx);
typedef void* (__cdecl *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef void* (__cdecl   *FnCdeclPtr)();
typedef void* (__fastcall *FnFindProjEntry)(void* proj, void* edx, uint32_t idx, const void* cat, const void* name);
typedef void* (__fastcall *FnMsvc8Ctor)(void* str, void* edx, const char* s);
typedef void* (__fastcall *FnMsvc8Assign)(void* str, void* edx, const void* other);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void (__fastcall *FnMsvc8Dtor)(void* str, void* edx);
typedef void (__fastcall *FnCmdUIEnable)(void* cmdUI, void* edx, int enable);

// Trampolines to originals
static FnThisVoid        g_origUndoClearAll     = nullptr;
static FnThisPtr         g_origUndoPushCmd      = nullptr;
static FnThisCStrRetInt  g_origDocLoadScene     = nullptr;
static FnThisCStrRetInt  g_origDocOnSave        = nullptr;
static FnThisRetInt      g_origDocOnNew         = nullptr;
static FnThisU32RetInt   g_origDocOnNewTemplate = nullptr;
static FnThisVoid        g_origReloadCharacter  = nullptr;
static FnThisInt         g_origStartSimulation  = nullptr;
static FnThisLongRetInt  g_origAppOnIdle        = nullptr;
static FnSetSelection    g_origSetSelection     = nullptr;

// Runtime state
static SnapshotUndoHistory  g_undoHistory;
static RollingBackupManager g_backupMgr;
static std::string          g_tempUndoDir;
static std::string          g_preSimRecoveryPath;
static std::string          g_currentScenePath;
static bool                 g_inSnapshotRestore  = false;
static bool                 g_inSilentSave       = false;
static bool                 g_allowSelChgInSave  = false;
static int                  g_inDocLifecycle     = 0;
static uint64_t             g_lastNativePushMs  = 0;
static uint64_t             g_lastAutosaveMs    = 0;
static uint64_t             g_lastIdleCheckMs   = 0;
static uint64_t             g_sceneLoadTickMs   = 0;
static uint64_t             g_lastSilentSaveMs  = 0;
static uint64_t             g_loadedSceneBytes  = 0;
static bool                 g_heavySceneHint    = false;

typedef void (*FnLifecycleCb)();
typedef void (*FnScenePathCb)(const std::string& path);
static FnLifecycleCb        g_onSceneResetCb      = nullptr;
static FnLifecycleCb        g_onBeforeHeavySaveCb = nullptr;
static FnLifecycleCb        g_onBeforeCrashDialogCb = nullptr;
static FnScenePathCb        g_onSceneLoadedPathCb = nullptr;
static FnScenePathCb        g_onSceneSavedPathCb  = nullptr;

static void notifyHeavySceneHint() { g_heavySceneHint = true; }
static void setSceneResetCallback(FnLifecycleCb cb) { g_onSceneResetCb = cb; }
static void setBeforeHeavySaveCallback(FnLifecycleCb cb) { g_onBeforeHeavySaveCb = cb; }
static void setBeforeCrashDialogCallback(FnLifecycleCb cb) { g_onBeforeCrashDialogCb = cb; }
static void setSceneLoadedPathCallback(FnScenePathCb cb) { g_onSceneLoadedPathCb = cb; }
static void setSceneSavedPathCallback(FnScenePathCb cb) { g_onSceneSavedPathCb = cb; }

static uint64_t getFileSizeBytesA(const std::string& path) {
    if (path.empty()) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | static_cast<uint64_t>(fad.nFileSizeLow);
}

// Large scenes (>= 4 MB .els, >= 400 ms silent save, or large imported .obj mesh) contain huge embedded 3D meshes.
// Synchronous .els serialization on Start/Stop Simulation, autosave, or UndoClearAll would freeze the UI for seconds.
static bool isHeavyScene() {
    static constexpr uint64_t kHeavySceneBytes = 4ULL * 1024ULL * 1024ULL;
    if (g_heavySceneHint) return true;
    if (g_lastSilentSaveMs >= 400) return true;
    if (g_loadedSceneBytes >= kHeavySceneBytes) return true;
    const SnapshotEntry& base = g_undoHistory.lastBaseline();
    if (base.valid() && base.size >= kHeavySceneBytes) return true;
    return false;
}
typedef void (__cdecl *FnInvalidParamHandler)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
typedef FnInvalidParamHandler (__cdecl *FnSetInvalidParamHandler)(FnInvalidParamHandler);
typedef void (__cdecl *FnInvalidParamNoInfo)(void);

static PVOID                    g_vehHandle         = nullptr;
static LPTOP_LEVEL_EXCEPTION_FILTER g_prevUef       = nullptr;
static FnSetInvalidParamHandler g_msvc8SetInvParam  = nullptr;
static FnInvalidParamNoInfo     g_msvc8InvParamNoInfo = nullptr;
static FnInvalidParamHandler    g_prevMsvc8InvParam = nullptr;
static char                     g_crashLogPath[MAX_PATH * 2] = {};
static volatile LONG            g_crashInProgress   = 0;
static uint64_t             g_lastCrashLogMs    = 0;
static HMODULE              g_selfDll           = nullptr;

// RAII wrapper for Endorphin's msvcp80 std::string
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
    const char* c_str() const {
        if (!alive) return "";
        auto fn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        const char* r = fn ? fn(buf, nullptr) : "";
        return r ? r : "";
    }
    void assignTo(void* dstMsvc8Str) const {
        if (!alive || !dstMsvc8Str) return;
        auto fn = *reinterpret_cast<FnMsvc8Assign const*>(kIatMsvc8StrAssign);
        if (fn) fn(dstMsvc8Str, nullptr, buf);
    }
    Msvc8Str(const Msvc8Str&) = delete;
    Msvc8Str& operator=(const Msvc8Str&) = delete;
};

static inline void* getDoc() {
    return *reinterpret_cast<void* const*>(kPtrDocSingleton);
}

static inline void* getVmcs() {
    return *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
}

static inline void* getUndoMgr() {
    return *reinterpret_cast<void* const*>(kPtrUndoSingleton);
}

static inline bool isSceneLoaded() {
    void* eng = getVmcs();
    if (!eng) return false;
    return (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(eng) + 0x10)) != 0;
}

static inline bool isFgSimRunning() {
    void* eng = getVmcs();
    if (!eng) return false;
    void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x14);
    if (!rt) return false;
    return (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(rt) + 0x290)) != 0;
}

static inline bool isAnySimRunning() {
    void* eng = getVmcs();
    if (!eng) return false;
    void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x14);
    if (!rt) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(rt);
    return (p[0x150] != 0) || (p[0x290] != 0);
}

static inline void stopSimIfRunning() {
    void* eng = getVmcs();
    if (!eng) return;
    void* rt = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x14);
    if (!rt) return;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(rt);
    if (p[0x150] != 0 || p[0x290] != 0) {
        reinterpret_cast<FnThisVoid>(kAddrStopPlaybackSim)(rt, nullptr);
    }
}

static inline uint32_t getNativeUndoCount() {
    void* mgr = getUndoMgr();
    if (!mgr) return 0;
    return *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(mgr) + 0x18);
}

static inline uint32_t getNativeRedoCount() {
    void* mgr = getUndoMgr();
    if (!mgr) return 0;
    return *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(mgr) + 0x24);
}

static inline void* findSceneProjectEntry() {
    void* proj = reinterpret_cast<FnCdeclPtr>(kAddrGetFileProject)();
    if (!proj) return nullptr;
    const char* sceneLit = *reinterpret_cast<const char* const*>(kPtrStrSceneLiteral);
    if (!sceneLit) sceneLit = "Scene";
    Msvc8Str sCat(sceneLit);
    Msvc8Str sName("scene01");
    if (!sCat.alive || !sName.alive) return nullptr;
    return reinterpret_cast<FnFindProjEntry>(kAddrFindProjectEntry)(proj, nullptr, 0, sCat.buf, sName.buf);
}

static inline std::string getActiveScenePath() {
    // Prefer MFC CDocument::m_strPathName (doc + 0x20)
    void* doc = getDoc();
    if (doc) {
        auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatCStringCStr);
        if (fnCStr) {
            const char* p = fnCStr(reinterpret_cast<const uint8_t*>(doc) + 0x20, nullptr);
            if (p && p[0]) return std::string(p);
        }
    }
    return g_currentScenePath;
}

static inline bool isSceneDirty() {
    void* entry = findSceneProjectEntry();
    if (!entry) return false;
    void* dirtyObj = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(entry) + 0x94);
    if (!dirtyObj) return false;
    return (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(dirtyObj) + 4)) != 0;
}

static inline bool isAnyMouseButtonDown() {
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
}

// Leaf SEH check: returns true if any Active Pose event (TriggeredEventData type == 6) is currently selected
static bool sehCheckActivePoseSelected(void* eng) {
    __try {
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(eng) + 0x2C);
        if (!selMgr) return false;
        if (reinterpret_cast<FnThisRetU8>(kAddrIsSelEmpty)(selMgr, nullptr) != 0) return false;
        const uint8_t* vec = reinterpret_cast<FnThisRetConstU8Ptr>(kAddrGetSelList)(eng, nullptr);
        if (!vec) return false;
        void* const* begin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* end   = *reinterpret_cast<void* const* const*>(vec + 8);
        if (!begin || !end || end <= begin) return false;
        auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
        for (void* const* it = begin; it < end; ++it) {
            void* item = *it;
            if (!item) continue;
            void* trig = dynCast(item, 0,
                                 reinterpret_cast<void*>(kRttiPropertySource),
                                 reinterpret_cast<void*>(kRttiTriggeredEvent), 0);
            if (trig) {
                void** vtbl = *reinterpret_cast<void***>(trig);
                if (vtbl && vtbl[0xF8 / 4]) {
                    int evType = reinterpret_cast<FnThisRetInt>(vtbl[0xF8 / 4])(trig, nullptr);
                    if (evType == 6) return true; // Active Pose event
                }
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static inline bool isActivePoseSelected() {
    void* eng = getVmcs();
    if (!eng || !isSceneLoaded()) return false;
    return sehCheckActivePoseSelected(eng);
}

// Suppress FUN_004fbf60's redundant setSelection() during silent background snapshots so UI selection never flickers
static void __fastcall hook_SetSelection(void* vmcs, void* /*edx*/, void* vec, int flag) {
    if (g_inSilentSave && !g_allowSelChgInSave) {
        return;
    }
    g_origSetSelection(vmcs, nullptr, vec, flag);
}

// Leaf SEH wrappers (no C++ destructors inside) so Endorphin exceptions can never crash the app
static bool sehCallSaveSceneSilent(void* eng, const char* path) {
    __try {
        reinterpret_cast<FnThisCStr>(kAddrSaveSceneSilent)(eng, nullptr, path);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static int sehCallLoadScene(FnThisCStrRetInt origFn, void* doc, const char* path) {
    __try {
        return origFn(doc, nullptr, path);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Silently serialize current scene to `destPath` without altering FileProject path, dirty bit, or Active Pose editing
static bool saveSceneSilentInternal(const std::string& destPath, bool allowDeselectActivePose) {
    if (g_inSilentSave || !isSceneLoaded() || isAnySimRunning()) return false;
    // FUN_004fbf60 deselects Active Pose events (type==6) on save; never interrupt active pose editing!
    if (!allowDeselectActivePose && isActivePoseSelected()) return false;

    void* eng = getVmcs();
    if (!eng) return false;
    void* entry = findSceneProjectEntry();
    if (!entry) return false;

    uint8_t* entryBytes = reinterpret_cast<uint8_t*>(entry);
    void* entryPathObj = entryBytes + 0x74;
    void* dirtyObj = *reinterpret_cast<void* const*>(entryBytes + 0x94);
    uint8_t* dirtyFlag = dirtyObj ? (reinterpret_cast<uint8_t*>(dirtyObj) + 4) : nullptr;

    // Save current sceneEntry path & dirty flag
    auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    const char* prevCStr = fnCStr ? fnCStr(entryPathObj, nullptr) : "";
    std::string savedPath = prevCStr ? prevCStr : "";
    uint8_t savedDirty = dirtyFlag ? *dirtyFlag : 0;

    // Temporarily mark dirty so FileProject always serializes scene01 to destPath
    if (dirtyFlag) *dirtyFlag = 1;

    g_inSilentSave = true;
    g_allowSelChgInSave = allowDeselectActivePose;
    uint64_t saveT0 = GetTickCount64();
    bool ok = sehCallSaveSceneSilent(eng, destPath.c_str());
    g_lastSilentSaveMs = GetTickCount64() - saveT0;
    g_allowSelChgInSave = false;
    g_inSilentSave = false;

    // Restore original FileProject path & dirty flag
    Msvc8Str restoredPath(savedPath.c_str());
    if (restoredPath.alive) {
        restoredPath.assignTo(entryPathObj);
    }
    if (dirtyFlag) *dirtyFlag = savedDirty;

    if (!ok || !fileExistsA(destPath)) return false;
    return true;
}

static bool saveSceneSilentPreservingState(const std::string& destPath) {
    return saveSceneSilentInternal(destPath, false);
}

static bool saveSceneSilentAllowPoseExit(const std::string& destPath) {
    return saveSceneSilentInternal(destPath, true);
}

// Restore a snapshot `.els` without altering CDocument::m_strPathName or FileProject save path
static bool restoreSceneSnapshot(const std::string& snapPath) {
    if (!g_origDocLoadScene || !fileExistsA(snapPath)) return false;
    void* doc = getDoc();
    if (!doc) return false;

    stopSimIfRunning();

    // Remember original FileProject scene01 path
    std::string savedProjPath;
    void* entryBefore = findSceneProjectEntry();
    if (entryBefore) {
        auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        const char* p = fnCStr ? fnCStr(reinterpret_cast<uint8_t*>(entryBefore) + 0x74, nullptr) : "";
        if (p) savedProjPath = p;
    }
    if (savedProjPath.empty()) {
        savedProjPath = getActiveScenePath();
    }

    g_inSnapshotRestore = true;
    int res = sehCallLoadScene(g_origDocLoadScene, doc, snapPath.c_str());
    g_inSnapshotRestore = false;

    // Restore FileProject scene01 path (even if empty for untitled scenes) and mark document dirty
    void* entryAfter = findSceneProjectEntry();
    if (entryAfter) {
        Msvc8Str restored(savedProjPath.c_str());
        if (restored.alive) {
            restored.assignTo(reinterpret_cast<uint8_t*>(entryAfter) + 0x74);
        }
        void* dirtyObj = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(entryAfter) + 0x94);
        if (dirtyObj) {
            *(reinterpret_cast<uint8_t*>(dirtyObj) + 4) = 1;
        }
    }
    return res != 0;
}

// ---- Hook 1 & 2: OnUpdateEditUndo (0x004345B0) & OnUpdateEditRedo (0x004345E0) ----
static void __fastcall hook_OnUpdateEditUndo(void* /*frame*/, void* /*edx*/, void* pCmdUI) {
    if (!pCmdUI) return;
    // Always allow native Undo (matches stock Endorphin 0x004345B0 — required during Active Pose editing
    // where rt+0x290 live pose physics is active); only gate snapshot fallback on !isFgSimRunning().
    bool canNative = (getNativeUndoCount() > 0);
    bool canSnap   = (isSceneLoaded() && !isFgSimRunning() && g_undoHistory.canUndo());
    int enable     = (canNative || canSnap) ? 1 : 0;
    auto vtbl = *reinterpret_cast<void***>(pCmdUI);
    if (vtbl && vtbl[0]) {
        reinterpret_cast<FnCmdUIEnable>(vtbl[0])(pCmdUI, nullptr, enable);
    }
}

static void __fastcall hook_OnUpdateEditRedo(void* /*frame*/, void* /*edx*/, void* pCmdUI) {
    if (!pCmdUI) return;
    bool canNative = (getNativeRedoCount() > 0);
    bool canSnap   = (isSceneLoaded() && !isFgSimRunning() && g_undoHistory.canRedo());
    int enable     = (canNative || canSnap) ? 1 : 0;
    auto vtbl = *reinterpret_cast<void***>(pCmdUI);
    if (vtbl && vtbl[0]) {
        reinterpret_cast<FnCmdUIEnable>(vtbl[0])(pCmdUI, nullptr, enable);
    }
}

// ---- Hook 3 & 4: OnEditUndo (0x00435270) & OnEditRedo (0x00435290) ----
static void __fastcall hook_OnEditUndo(void* frame, void* /*edx*/) {
    if (getNativeUndoCount() > 0) {
        reinterpret_cast<FnThisVoid>(kAddrFramePreEdit)(frame, nullptr);
        void* vmcs = reinterpret_cast<FnCdeclPtr>(kAddrGetVmcsEngine)();
        if (vmcs) reinterpret_cast<FnThisVoid>(kAddrNativeUndo)(vmcs, nullptr);
        reinterpret_cast<FnThisVoid>(kAddrFramePostEdit)(frame, nullptr);
        g_undoHistory.onNativeUndoOrRedo(getNativeUndoCount(), GetTickCount64());
        return;
    }
    if (isSceneLoaded() && !isFgSimRunning() && g_undoHistory.canUndo()) {
        if (g_undoHistory.undo(saveSceneSilentAllowPoseExit, restoreSceneSnapshot)) {
            InterlockedIncrement(&g_stats.snapUndoRestores);
        }
    }
}

static void __fastcall hook_OnEditRedo(void* frame, void* /*edx*/) {
    if (getNativeRedoCount() > 0) {
        reinterpret_cast<FnThisVoid>(kAddrFramePreEdit)(frame, nullptr);
        void* vmcs = reinterpret_cast<FnCdeclPtr>(kAddrGetVmcsEngine)();
        if (vmcs) reinterpret_cast<FnThisVoid>(kAddrNativeRedo)(vmcs, nullptr);
        reinterpret_cast<FnThisVoid>(kAddrFramePostEdit)(frame, nullptr);
        g_undoHistory.onNativeUndoOrRedo(getNativeUndoCount(), GetTickCount64());
        return;
    }
    if (isSceneLoaded() && !isFgSimRunning() && g_undoHistory.canRedo()) {
        if (g_undoHistory.redo(saveSceneSilentAllowPoseExit, restoreSceneSnapshot)) {
            InterlockedIncrement(&g_stats.snapRedoRestores);
        }
    }
}

// ---- Hook 5: UndoManager::pushCommand (0x00666210) ----
static void __fastcall hook_UndoPushCmd(void* mgr, void* /*edx*/, void* cmd) {
    uint64_t now = GetTickCount64();
    uint32_t nativeBefore = 0;
    if (mgr) {
        uint32_t* coalesce = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(mgr) + 0x0C);
        nativeBefore = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(mgr) + 0x18);
        // Fix Endorphin bug: coalesceState stuck at 2 causes every new edit to overwrite the top slot
        if (*coalesce == 2 && (now - g_lastNativePushMs) > g_cfg.coalesceResetMs) {
            *coalesce = 0;
            InterlockedIncrement(&g_stats.coalesceUnstuck);
        }
    }
    g_lastNativePushMs = now;
    if (!g_inSnapshotRestore && g_inDocLifecycle == 0) {
        g_undoHistory.onNativeCommandPushed(nativeBefore, now);
    }
    g_origUndoPushCmd(mgr, nullptr, cmd);
}

// ---- Hook 6: UndoManager::clearAllHistory (0x00666120) ----
static void __fastcall hook_UndoClearAll(void* mgr, void* /*edx*/) {
    uintptr_t retAddr = reinterpret_cast<uintptr_t>(_ReturnAddress());

    // Inside document load/new/save or our own snapshot restore: NEVER snapshot or call FUN_00469800!
    // Calling FUN_00469800 -> FUN_0059b5a0 mid-load overwrites every character's starting pose with T-pose.
    if (g_inDocLifecycle > 0 || g_inSnapshotRestore || g_inSilentSave) {
        g_origUndoClearAll(mgr, nullptr);
        return;
    }

    // Pure timeline frame seeks (FUN_004f4810..004f4ab0): NEVER wipe undo just for scrubbing!
    if (retAddr >= 0x004F4810u && retAddr < 0x004F4B50u) {
        InterlockedIncrement(&g_stats.timelineClearsBlocked);
        return;
    }

    // Scene teardown / load / reload / import / destructor: clear normally without snapshotting.
    // 0x004FA000..0x004FD500 covers PersistMgr::reloadScene (0x004FA330, called by Reload Character
    // right after World::setState(0)), PersistMgr::importFile (0x004FB710), and PersistMgr::loadScene
    // (0x004FCBD0). Calling saveSceneSilentPreservingState (FUN_00469800 -> FUN_0059b5a0) here while
    // the world is torn down overwrites every character's starting pose & position with T-pose!
    if ((retAddr >= 0x0046BB30u && retAddr < 0x0046BEA0u) ||
        (retAddr >= 0x004FA000u && retAddr < 0x004FD500u) ||
        (retAddr >= 0x00666360u && retAddr < 0x00666400u)) {
        g_origUndoClearAll(mgr, nullptr);
        return;
    }

    // Scene-mutating edit that lacks native undo: snapshot into our multi-level stack!
    // Skip synchronous .els snapshot serialization on heavy scenes (huge imported 3D meshes)
    // to prevent multi-second UI freezes on Stop/Reset Simulation or edits.
    if (isSceneLoaded() && !isAnySimRunning() && !isHeavyScene()) {
        ClearCallerKind kind = ClearCallerKind::Unknown;
        if (retAddr >= 0x004F2F90u && retAddr < 0x004F4700u) {
            kind = ClearCallerKind::PreMutation;
        } else if ((retAddr >= 0x004824B0u && retAddr < 0x00483600u) ||
                   (retAddr >= 0x00666670u && retAddr < 0x00666760u)) {
            kind = ClearCallerKind::PostMutation;
        }
        uint32_t nativeCount = mgr ? *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(mgr) + 0x18) : 0;
        if (g_undoHistory.onEditClearHistory(kind, nativeCount, GetTickCount64(), saveSceneSilentPreservingState)) {
            InterlockedIncrement(&g_stats.snapUndoCaptures);
        }
    }

    g_origUndoClearAll(mgr, nullptr);
}

// ---- Hook 7, 8, 9: Document Lifecycle (Load / New / NewFromTemplate) ----
static void clearPreSimRecoverySnapshot() {
    if (!g_preSimRecoveryPath.empty()) {
        DeleteFileA(g_preSimRecoveryPath.c_str());
        g_preSimRecoveryPath.clear();
    }
}

static void onNewSceneLoaded(const char* pathOpt) {
    g_currentScenePath = (pathOpt && pathOpt[0]) ? pathOpt : getActiveScenePath();
    g_backupMgr.resetSceneTracking();
    clearPreSimRecoverySnapshot();
    uint64_t now = GetTickCount64();
    g_lastAutosaveMs   = now;
    g_sceneLoadTickMs  = now;
    g_lastSilentSaveMs = 0;
    g_heavySceneHint   = false;
    g_loadedSceneBytes = (pathOpt && pathOpt[0]) ? getFileSizeBytesA(pathOpt) : 0;
    if (g_onSceneResetCb) g_onSceneResetCb();
    if (g_onSceneLoadedPathCb) g_onSceneLoadedPathCb(g_currentScenePath);
    // IMPORTANT: Never call FUN_00469800/FUN_0059b5a0 during OnOpenDocument!
    // Poses aren't evaluated into the viewport buffer until after OnOpenDocument returns,
    // so saving here overwrites every character's starting pose with T-pose.
    // Also skip copying huge (>= 4 MB) .els files on load to avoid disk/hash hitches.
    if (pathOpt && pathOpt[0] && fileExistsA(pathOpt) && g_loadedSceneBytes < (4ULL * 1024ULL * 1024ULL)) {
        g_undoHistory.resetWithBaselineFromFile(pathOpt);
    } else {
        g_undoHistory.clearAll();
    }
}

static int __fastcall hook_DocLoadScene(void* doc, void* /*edx*/, const char* path) {
    g_inDocLifecycle++;
    int res = g_origDocLoadScene(doc, nullptr, path);
    g_inDocLifecycle--;
    if (!g_inSnapshotRestore && res != 0) {
        onNewSceneLoaded(path);
    }
    return res;
}

static int __fastcall hook_DocOnNew(void* doc, void* /*edx*/) {
    g_inDocLifecycle++;
    int res = g_origDocOnNew(doc, nullptr);
    g_inDocLifecycle--;
    if (!g_inSnapshotRestore && res != 0) {
        g_currentScenePath.clear();
        onNewSceneLoaded("");
    }
    return res;
}

static int __fastcall hook_DocOnNewTemplate(void* doc, void* /*edx*/, uint32_t tplId) {
    g_inDocLifecycle++;
    int res = g_origDocOnNewTemplate(doc, nullptr, tplId);
    g_inDocLifecycle--;
    if (!g_inSnapshotRestore && res != 0) {
        g_currentScenePath.clear();
        onNewSceneLoaded("");
    }
    return res;
}

// ---- Hook 9b: CMainFrame::OnReloadCharacter (0x00436130) ----
// Reload Character saves to a temp .els, tears down the world (World::setState(0)),
// reloads the scene directly (bypassing DocLoadScene), and shows a modal "Character has been
// reloaded." MessageBox which pumps OnIdle BEFORE starting poses finish evaluating!
// Wrapping it in g_inDocLifecycle and refreshing g_sceneLoadTickMs prevents hook_UndoClearAll
// and hook_AppOnIdle from calling FUN_00469800 -> World::syncPoses and wiping poses to T-pose.
static void __fastcall hook_ReloadCharacter(void* frame, void* /*edx*/) {
    g_inDocLifecycle++;
    g_origReloadCharacter(frame, nullptr);
    g_inDocLifecycle--;
    uint64_t now = GetTickCount64();
    g_sceneLoadTickMs = now;
    g_lastAutosaveMs  = now;
    g_undoHistory.clearAll();
    clearPreSimRecoverySnapshot();
}

// ---- Hook 10: OnSaveDocument (0x004666E0) ----
static int __fastcall hook_DocOnSave(void* doc, void* /*edx*/, const char* path) {
    uint64_t existingSz = (path && path[0]) ? getFileSizeBytesA(path) : 0;
    bool heavy = isHeavyScene() || (existingSz >= (4ULL * 1024ULL * 1024ULL));
    // Free cached collision BVHs before heavy XML serialization so 32-bit endorphin.exe has max VA headroom
    if (heavy && g_onBeforeHeavySaveCb) {
        g_onBeforeHeavySaveCb();
    }
    g_inDocLifecycle++;
    int res = g_origDocOnSave(doc, nullptr, path);
    g_inDocLifecycle--;
    if (res != 0 && path && path[0]) {
        g_currentScenePath = path;
        uint64_t savedSz = getFileSizeBytesA(path);
        if (savedSz > 0) g_loadedSceneBytes = savedSz;
        if (g_onSceneSavedPathCb) g_onSceneSavedPathCb(g_currentScenePath);
    }
    return res;
}

// Atomically capture the live scene into a single %TEMP% pre-sim recovery snapshot.
// Never touches the user's .els file or creates a ReEndo_Backups folder; only copied out
// if Endorphin actually crashes and the user chooses "Yes" in Crash Recovery.
static bool savePreSimRecoverySnapshot() {
    if (!isSceneLoaded() || g_tempUndoDir.empty()) return false;
    ensureDirA(g_tempUndoDir);
    std::string tmpPath  = g_tempUndoDir + "\\presim_recovery.tmp.els";
    std::string destPath = g_tempUndoDir + "\\presim_recovery.els";
    DeleteFileA(tmpPath.c_str());

    if (!saveSceneSilentAllowPoseExit(tmpPath) || getFileSizeBytesA(tmpPath) < 512ULL) {
        DeleteFileA(tmpPath.c_str());
        return false;
    }

    if (!MoveFileExA(tmpPath.c_str(), destPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        if (!CopyFileA(tmpPath.c_str(), destPath.c_str(), FALSE)) {
            DeleteFileA(tmpPath.c_str());
            return false;
        }
        DeleteFileA(tmpPath.c_str());
    }

    g_preSimRecoveryPath = destPath;
    InterlockedIncrement(&g_stats.cleanBackupsSaved);
    InterlockedIncrement(&g_stats.preSimBackups);
    return true;
}

// ---- Hook 11: StartSimulation (0x004F28E0) -> Always Capture Clean Pre-Sim Temp Snapshot ----
static void __fastcall hook_StartSimulation(void* self, void* /*edx*/, int param2) {
    if (!g_inSnapshotRestore && !g_inSilentSave && isSceneLoaded()) {
        // If playback (rt+0x150) or Active Pose live preview (rt+0x290) is active, stop it first
        // (StartSimulation calls the exact same StopPlaybackSim at 0x004F292A anyway) so the
        // pre-sim snapshot always succeeds even when hitting Ctrl+Space straight from Active Pose!
        if (isAnySimRunning()) {
            stopSimIfRunning();
        }
        // Always capture the live pre-sim recovery snapshot (even on heavy scenes >= 4 MB)
        savePreSimRecoverySnapshot();

        // Keep undo baseline updated on light scenes
        if (!isHeavyScene() && g_undoHistory.baselineDirty()) {
            g_undoHistory.refreshBaselineIfDirty(saveSceneSilentAllowPoseExit, GetTickCount64(), 0);
        }
    }
    g_origStartSimulation(self, nullptr, param2);
}

// ---- Hook 12: CWinApp::OnIdle (0x00465010) -> Undo Baseline Refresh ----
static int __fastcall hook_AppOnIdle(void* app, void* /*edx*/, long lCount) {
    if (lCount == 0 && g_inDocLifecycle == 0 && !g_inSnapshotRestore && !g_inSilentSave) {
        uint64_t now = GetTickCount64();
        if (now - g_lastIdleCheckMs >= 200) {
            g_lastIdleCheckMs = now;
            // Wait >= 1.5s after scene load so Endorphin finishes evaluating starting poses first!
            bool settledAfterLoad = (g_sceneLoadTickMs == 0) || ((now - g_sceneLoadTickMs) >= 1500);
            if (settledAfterLoad && isSceneLoaded() && !isAnySimRunning() &&
                !isAnyMouseButtonDown() && !isActivePoseSelected() && !isHeavyScene()) {
                // Only refresh undo baseline AFTER actual user edits (never overwrite unedited loaded scenes!)
                if (g_undoHistory.baselineDirty()) {
                    uint32_t effDebounce = g_cfg.baselineDebounceMs;
                    if (g_lastSilentSaveMs > 150) {
                        uint32_t scaled = static_cast<uint32_t>(g_lastSilentSaveMs * 6);
                        if (scaled > effDebounce) effDebounce = scaled;
                    }
                    g_undoHistory.refreshBaselineIfDirty(saveSceneSilentPreservingState, now, effDebounce);
                }
            }
        }
    }
    return g_origAppOnIdle(app, nullptr, lCount);
}

// ============================================================================
// Lightweight Crash Diagnostics Logger (VEH -> endorphin_crash.log)
// ============================================================================
static bool isFatalExceptionCode(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_IN_PAGE_ERROR:
            return true;
        default:
            return false;
    }
}

static void formatModuleAndOffset(uintptr_t addr, char* out, size_t cap) {
    HMODULE mod = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        char modPath[MAX_PATH] = {};
        GetModuleFileNameA(mod, modPath, MAX_PATH);
        const char* baseName = modPath;
        for (const char* p = modPath; *p; ++p) if (*p == '\\' || *p == '/') baseName = p + 1;
        uintptr_t off = addr - reinterpret_cast<uintptr_t>(mod);
        snprintf(out, cap, "%s+0x%08X", baseName, static_cast<unsigned>(off));
    } else {
        snprintf(out, cap, "0x%08X", static_cast<unsigned>(addr));
    }
}

static void writeCrashLogFromPointers(PEXCEPTION_POINTERS ep, const char* sourceTag) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return;
    if (InterlockedExchange(&g_crashInProgress, 1) != 0) return;
    uint64_t nowMs = GetTickCount64();
    if (g_lastCrashLogMs != 0 && (nowMs - g_lastCrashLogMs) < 2000) {
        InterlockedExchange(&g_crashInProgress, 0);
        return;
    }
    g_lastCrashLogMs = nowMs;
    if (!g_crashLogPath[0]) {
        InterlockedExchange(&g_crashInProgress, 0);
        return;
    }

    HANDLE h = CreateFileA(g_crashLogPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        InterlockedExchange(&g_crashInProgress, 0);
        return;
    }

    char line[512];
    auto writeLine = [&](const char* s) {
        DWORD written = 0;
        WriteFile(h, s, static_cast<DWORD>(strlen(s)), &written, nullptr);
    };

    DWORD code = ep->ExceptionRecord->ExceptionCode;
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    uintptr_t faultAddr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
    char modBuf[160];
    formatModuleAndOffset(faultAddr, modBuf, sizeof(modBuf));

    snprintf(line, sizeof(line),
             "=== ReEndo Crash Diagnostics (%04u-%02u-%02u %02u:%02u:%02u) [%s] ===\r\n"
             "ExceptionCode : 0x%08lX\r\n"
             "FaultAddress  : 0x%08X (%s)\r\n",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
             sourceTag ? sourceTag : "VEH",
             code, static_cast<unsigned>(faultAddr), modBuf);
    writeLine(line);

    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        const char* op = (ep->ExceptionRecord->ExceptionInformation[0] == 1) ? "WRITE" :
                         (ep->ExceptionRecord->ExceptionInformation[0] == 8) ? "EXEC" : "READ";
        snprintf(line, sizeof(line), "AccessType    : %s at 0x%08X\r\n",
                 op, static_cast<unsigned>(ep->ExceptionRecord->ExceptionInformation[1]));
        writeLine(line);
    }

    const CONTEXT* c = ep->ContextRecord;
    snprintf(line, sizeof(line),
             "Registers     : EIP=0x%08lX ESP=0x%08lX EBP=0x%08lX\r\n"
             "                EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX\r\n"
             "                ESI=0x%08lX EDI=0x%08lX\r\n",
             c->Eip, c->Esp, c->Ebp, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
    writeLine(line);

    snprintf(line, sizeof(line), "SimRunning    : fg=%d any=%d\r\n",
             isFgSimRunning() ? 1 : 0, isAnySimRunning() ? 1 : 0);
    writeLine(line);

    // Safe EBP chain walk (max 16 frames)
    writeLine("FrameChain    :\r\n");
    uintptr_t ebp = c->Ebp;
    for (int i = 0; i < 16 && ebp >= 0x10000 && (ebp & 3) == 0; ++i) {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<void*>(ebp), &mbi, sizeof(mbi)) == 0 ||
            mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            break;
        }
        uintptr_t nextEbp = *reinterpret_cast<const uintptr_t*>(ebp);
        uintptr_t retIp   = *reinterpret_cast<const uintptr_t*>(ebp + 4);
        if (retIp < 0x10000) break;
        formatModuleAndOffset(retIp, modBuf, sizeof(modBuf));
        snprintf(line, sizeof(line), "  #%02d 0x%08X (%s)\r\n", i, static_cast<unsigned>(retIp), modBuf);
        writeLine(line);
        if (nextEbp <= ebp || nextEbp - ebp > 0x100000) break;
        ebp = nextEbp;
    }

    // Raw stack scan for endorphin.exe code return addresses (helps when FPO omits frame pointers)
    writeLine("ExeStackScan  :\r\n");
    uintptr_t esp = c->Esp;
    int hits = 0;
    for (int i = 0; i < 256 && hits < 24; ++i) {
        uintptr_t slot = esp + static_cast<uintptr_t>(i) * 4;
        MEMORY_BASIC_INFORMATION mbi = {};
        if (i == 0 && (VirtualQuery(reinterpret_cast<void*>(slot), &mbi, sizeof(mbi)) == 0 ||
                       mbi.State != MEM_COMMIT)) {
            break;
        }
        if ((slot & 0xFFF) < 4) {
            if (VirtualQuery(reinterpret_cast<void*>(slot), &mbi, sizeof(mbi)) == 0 ||
                mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
                break;
            }
        }
        uintptr_t val = *reinterpret_cast<const uintptr_t*>(slot);
        if (val >= 0x00401000u && val < 0x00920000u) {
            snprintf(line, sizeof(line), "  [ESP+0x%03X] 0x%08X\r\n", i * 4, static_cast<unsigned>(val));
            writeLine(line);
            hits++;
        }
    }

    // Top-of-stack module-resolved dump (catches DLL callers like mfc80 / behaviour plugins)
    formatModuleAndOffset(c->Ebp, modBuf, sizeof(modBuf));
    snprintf(line, sizeof(line), "EbpModule     : %s\r\nRawStackMods  :\r\n", modBuf);
    writeLine(line);
    int modHits = 0;
    for (int i = 0; i < 128 && modHits < 20; ++i) {
        uintptr_t slot = esp + static_cast<uintptr_t>(i) * 4;
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<void*>(slot), &mbi, sizeof(mbi)) == 0 ||
            mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            break;
        }
        uintptr_t val = *reinterpret_cast<const uintptr_t*>(slot);
        if (val < 0x10000u) continue;
        HMODULE hMod = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(val), &hMod) && hMod) {
            formatModuleAndOffset(val, modBuf, sizeof(modBuf));
            snprintf(line, sizeof(line), "  [ESP+0x%03X] %s\r\n", i * 4, modBuf);
            writeLine(line);
            modHits++;
        }
    }

    CloseHandle(h);
    InterlockedExchange(&g_crashInProgress, 0);
}

static LONG CALLBACK reendoCrashVeh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (g_inSilentSave) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (!isFatalExceptionCode(code)) return EXCEPTION_CONTINUE_SEARCH;
    writeCrashLogFromPointers(ep, "VEH");
    return EXCEPTION_CONTINUE_SEARCH;
}

static volatile LONG            g_inCrashDialog     = 0;

static uint64_t getFileSizeA(const std::string& path) {
    if (path.empty()) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    return (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | static_cast<uint64_t>(fad.nFileSizeLow);
}

static uint64_t getFileWriteTimeA(const std::string& path) {
    if (path.empty()) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
           static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
}

static std::string ensureElsExtension(const std::string& rawPath) {
    if (rawPath.empty()) return rawPath;
    size_t slash = rawPath.find_last_of("\\/");
    size_t dot   = rawPath.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        std::string ext = rawPath.substr(dot);
        if (_stricmp(ext.c_str(), ".els") == 0) return rawPath;
        if (_stricmp(ext.c_str(), ".ens") == 0) return rawPath.substr(0, dot) + ".els";
    }
    return rawPath + ".els";
}

static std::string pickBestCleanSnapshotPath(bool preferPreSim = false) {
    if (preferPreSim && !g_preSimRecoveryPath.empty() && getFileSizeA(g_preSimRecoveryPath) >= 512u) {
        return g_preSimRecoveryPath;
    }

    std::string best;
    uint64_t bestTime = 0;

    auto consider = [&](const std::string& candidate) {
        if (candidate.empty()) return;
        if (getFileSizeA(candidate) < 512u) return;
        uint64_t wt = getFileWriteTimeA(candidate);
        if (best.empty() || wt >= bestTime) {
            best = candidate;
            bestTime = wt;
        }
    };

    consider(g_preSimRecoveryPath);
    const SnapshotEntry& base = g_undoHistory.lastBaseline();
    if (base.valid()) consider(base.path);
    consider(g_backupMgr.lastBackupPath());
    return best;
}

static bool tryCrashLiveSaveToFile(const std::string& destPath) {
    if (!isSceneLoaded()) return false;
    void* eng = getVmcs();
    if (!eng) return false;

    // Force dirty bit on FileProject's scene01 entry so VMCSEngine::saveScene always writes it
    void* entry = findSceneProjectEntry();
    if (entry) {
        void* dirtyObj = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(entry) + 0x94);
        if (dirtyObj) {
            *(reinterpret_cast<uint8_t*>(dirtyObj) + 4) = 1;
        }
    }

    // Write to a sibling .tmp path first so a mid-save crash never leaves a corrupt 0-byte .els
    std::string tmpPath = destPath + ".reendo_tmp.els";
    DeleteFileA(tmpPath.c_str());

    g_inSilentSave = true;
    g_allowSelChgInSave = true;
    bool ok = sehCallSaveSceneSilent(eng, tmpPath.c_str());
    g_allowSelChgInSave = false;
    g_inSilentSave = false;

    if (ok && getFileSizeA(tmpPath) >= 512u) {
        if (MoveFileExA(tmpPath.c_str(), destPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
            return true;
        }
        if (CopyFileA(tmpPath.c_str(), destPath.c_str(), FALSE)) {
            DeleteFileA(tmpPath.c_str());
            return true;
        }
    }
    DeleteFileA(tmpPath.c_str());
    return false;
}

static bool showCrashSaveFileDialog(const std::string& scenePath, std::string& outPath) {
    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    if (!hComDlg) return false;
    typedef BOOL (WINAPI *FnGetSaveFileNameA)(LPOPENFILENAMEA);
    auto fnGetSave = reinterpret_cast<FnGetSaveFileNameA>(GetProcAddress(hComDlg, "GetSaveFileNameA"));
    if (!fnGetSave) return false;

    std::string initDir = extractDirA(scenePath);
    if (initDir.empty()) {
        char profile[MAX_PATH] = {};
        if (GetEnvironmentVariableA("USERPROFILE", profile, MAX_PATH) > 0) {
            std::string desktop = std::string(profile) + "\\Desktop";
            DWORD attr = GetFileAttributesA(desktop.c_str());
            initDir = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? desktop : profile;
        }
    }

    std::string stem = extractStemA(scenePath);
    if (stem.empty()) stem = "Untitled";
    std::string defName = stem + "_backup.els";

    char fileBuf[MAX_PATH * 2] = {};
    snprintf(fileBuf, sizeof(fileBuf), "%s", defName.c_str());

    OPENFILENAMEA ofn = {};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = nullptr; // Safe from ANY thread (including crashed simulation worker threads!)
    ofn.lpstrFilter     = "Endorphin Scene (*.els)\0*.els\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = static_cast<DWORD>(sizeof(fileBuf));
    ofn.lpstrInitialDir = initDir.empty() ? nullptr : initDir.c_str();
    ofn.lpstrTitle      = "Save Crash Recovery Backup";
    ofn.lpstrDefExt     = "els";
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!fnGetSave(&ofn)) return false;
    outPath = ensureElsExtension(fileBuf);
    return !outPath.empty();
}

// Replaces Endorphin's broken 0x00464890 crash backup handler with a thread-safe,
// SEH-guarded pure Win32 crash recovery Save As dialog + clean snapshot fallback!
static LONG WINAPI hook_EndorphinCrashFilter(PEXCEPTION_POINTERS ep) {
    if (InterlockedCompareExchange(&g_inCrashDialog, 1, 0) != 0) {
        return EXCEPTION_EXECUTE_HANDLER;
    }

    if (ep && ep->ExceptionRecord && ep->ContextRecord) {
        writeCrashLogFromPointers(ep, "CRASH_HANDLER");
    }

    if (g_onBeforeCrashDialogCb) {
        g_onBeforeCrashDialogCb();
    }

    if (!isSceneLoaded()) {
        MessageBoxA(nullptr,
                    "Yeah it crashed sorry we still aint perfect\n\nNo scene was loaded to back up.",
                    "ReEndorphin Crash Recovery",
                    MB_OK | MB_ICONERROR | MB_SYSTEMMODAL);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    int choice = MessageBoxA(
        nullptr,
        "Yeah it crashed sorry we still aint perfect\n\nhey atleast backups work now would you like to save",
        "ReEndorphin Crash Recovery",
        MB_YESNO | MB_ICONEXCLAMATION | MB_SYSTEMMODAL);

    if (choice == IDYES) {
        std::string scenePath = getActiveScenePath();
        std::string destPath;
        if (showCrashSaveFileDialog(scenePath, destPath)) {
            bool saved = false;
            const char* sourceNote = nullptr;
            bool simWasRunning = isAnySimRunning();
            std::string cleanSnap = pickBestCleanSnapshotPath(simWasRunning);

            if (simWasRunning && !cleanSnap.empty()) {
                // Crashed mid-simulation: prefer verified clean pre-simulation snapshot so the file isn't corrupted!
                if (CopyFileA(cleanSnap.c_str(), destPath.c_str(), FALSE) && getFileSizeA(destPath) >= 512u) {
                    saved = true;
                    sourceNote = "Saved from clean pre-simulation snapshot (guaranteed uncorrupted).";
                }
            }

            if (!saved) {
                // Try live SEH-protected scene serialization first (captures edits right up to the crash)
                if (tryCrashLiveSaveToFile(destPath)) {
                    saved = true;
                    sourceNote = "Saved from current scene state.";
                }
            }

            if (!saved && !cleanSnap.empty()) {
                // Automatic fallback if live scene was corrupted by the crash
                if (CopyFileA(cleanSnap.c_str(), destPath.c_str(), FALSE) && getFileSizeA(destPath) >= 512u) {
                    saved = true;
                    sourceNote = "Live scene was corrupted by the crash, so your most recent clean snapshot was saved instead.";
                }
            }

            if (saved) {
                char msg[MAX_PATH * 3];
                snprintf(msg, sizeof(msg),
                         "Backup saved successfully!\n\n%s\n\n%s",
                         destPath.c_str(), sourceNote ? sourceNote : "");
                MessageBoxA(nullptr, msg, "ReEndorphin Crash Recovery", MB_OK | MB_ICONINFORMATION | MB_SYSTEMMODAL);
            } else {
                char msg[MAX_PATH * 3];
                snprintf(msg, sizeof(msg),
                         "Could not save a backup of the crashed scene.\n\nCrash details were logged to:\n%s",
                         g_crashLogPath[0] ? g_crashLogPath : "endorphin_crash.log");
                MessageBoxA(nullptr, msg, "ReEndorphin Crash Recovery", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL);
            }
        }
    }

    return EXCEPTION_EXECUTE_HANDLER;
}

static LONG WINAPI reendoUnhandledFilter(PEXCEPTION_POINTERS ep) {
    if (ep && ep->ExceptionRecord && ep->ContextRecord) {
        writeCrashLogFromPointers(ep, "UEF");
    }
    if (g_stats.crashHandlerActive) {
        return hook_EndorphinCrashFilter(ep);
    }
    return g_prevUef ? g_prevUef(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static void __cdecl reendoMsvc8InvalidParam(const wchar_t* /*expr*/, const wchar_t* /*func*/,
                                            const wchar_t* /*file*/, unsigned int /*line*/, uintptr_t /*res*/) {
    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_FULL;
    RtlCaptureContext(&ctx);
    EXCEPTION_RECORD rec = {};
    rec.ExceptionCode = 0xC000000Du; // STATUS_INVALID_PARAMETER
    rec.ExceptionAddress = reinterpret_cast<PVOID>(ctx.Eip);
    EXCEPTION_POINTERS ep = { &rec, &ctx };
    writeCrashLogFromPointers(&ep, "MSVCR80_INVALID_PARAM");
    hook_EndorphinCrashFilter(&ep);
    ExitProcess(1);
}

// ============================================================================
// Configuration Loader, Install & Shutdown
// ============================================================================
static uint32_t readEnvU32(const char* name, uint32_t defVal, uint32_t minVal, uint32_t maxVal) {
    char buf[32] = {};
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) return defVal;
    char* end = nullptr;
    unsigned long v = strtoul(buf, &end, 10);
    if (!end || end == buf) return defVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint32_t>(v);
}

static void initPaths(HMODULE selfDll) {
    g_selfDll = selfDll;
    // Crash log next to opengl32.dll
    char dllPath[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameA(selfDll, dllPath, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2 - 32) {
        char* slash = dllPath;
        for (char* p = dllPath; *p; ++p) if (*p == '\\' || *p == '/') slash = p;
        strcpy_s(slash + 1, 32, "endorphin_crash.log");
        strcpy_s(g_crashLogPath, dllPath);
    }

    // Temp snapshot directory: %TEMP%\ReEndo_Undo_<pid>
    char tempRoot[MAX_PATH] = {};
    DWORD tlen = GetTempPathA(MAX_PATH, tempRoot);
    if (tlen > 0 && tlen < MAX_PATH - 40) {
        cleanupStaleTempUndoDirs(tempRoot);
        while (tlen > 0 && (tempRoot[tlen - 1] == '\\' || tempRoot[tlen - 1] == '/')) tempRoot[--tlen] = '\0';
        char dirBuf[MAX_PATH];
        snprintf(dirBuf, sizeof(dirBuf), "%s\\ReEndo_Undo_%lu", tempRoot, GetCurrentProcessId());
        g_tempUndoDir = dirBuf;
    }

    // Fallback backup dir for untitled scenes: %LOCALAPPDATA%\ReEndo\Backups
    std::string fallbackBk;
    char localApp[MAX_PATH] = {};
    if (GetEnvironmentVariableA("LOCALAPPDATA", localApp, MAX_PATH) > 0) {
        fallbackBk = std::string(localApp) + "\\ReEndo\\Backups";
    } else if (!g_tempUndoDir.empty()) {
        fallbackBk = extractDirA(g_tempUndoDir) + "\\ReEndo_Backups";
    }
    g_backupMgr.init(fallbackBk, g_cfg.maxBackups);
}

template <typename MatchFn, typename DetourFn>
static void install(HMODULE selfDll, MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_QOL", nullptr, 0) > 0) {
        g_cfg.enabled = false;
        return;
    }

    g_cfg.maxUndoLevels      = readEnvU32("ENDORPHIN_UNDO_LEVELS", 30, 1, 200);
    g_cfg.autosaveIntervalMs = readEnvU32("ENDORPHIN_AUTOSAVE_SEC", 60, 0, 86400) * 1000u;
    g_cfg.maxBackups         = readEnvU32("ENDORPHIN_MAX_BACKUPS", 10, 0, 200);

    initPaths(selfDll);
    g_undoHistory.init(g_tempUndoDir, g_cfg.maxUndoLevels);
    g_lastAutosaveMs = GetTickCount64();
    g_stats.active = true;

    // 1. Install multi-level Undo/Redo hooks (only if all 6 signatures match)
    static const uint8_t kSigOnEditUndo[8]    = { 0x56, 0x8B, 0xF1, 0xE8, 0x38, 0xE0, 0xFF, 0xFF };
    static const uint8_t kSigOnEditRedo[8]    = { 0x56, 0x8B, 0xF1, 0xE8, 0x18, 0xE0, 0xFF, 0xFF };
    static const uint8_t kSigOnUpdUndo[7]     = { 0x56, 0x57, 0xE8, 0xC9, 0x3B, 0x03, 0x00 };
    static const uint8_t kSigOnUpdRedo[7]     = { 0x56, 0x57, 0xE8, 0x99, 0x3B, 0x03, 0x00 };
    static const uint8_t kSigUndoClearAll[6]  = { 0x56, 0x8B, 0xF1, 0x8D, 0x46, 0x10 };
    static const uint8_t kSigUndoPushCmd[5]   = { 0x53, 0x55, 0x56, 0x8B, 0xF1 };
    static const uint8_t kSigStdPrologue[5]   = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
    static const uint8_t kSigAppOnIdle[6]     = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t kSigReloadChar[5]    = { 0x55, 0x8D, 0x6C, 0x24, 0x98 };
    static const uint8_t kSigSetSelection[8]  = { 0x8B, 0x44, 0x24, 0x08, 0x8B, 0x54, 0x24, 0x04 };

    if (matchBytes(kAddrSetSelection, kSigSetSelection, 8)) {
        void* trSel = nullptr;
        if (writeJumpDetour(kAddrSetSelection, reinterpret_cast<void*>(&hook_SetSelection), 8, &trSel)) {
            g_origSetSelection = reinterpret_cast<FnSetSelection>(trSel);
        }
    }

    if (matchBytes(kAddrReloadCharacter, kSigReloadChar, 5)) {
        void* trReload = nullptr;
        if (writeJumpDetour(kAddrReloadCharacter, reinterpret_cast<void*>(&hook_ReloadCharacter), 5, &trReload)) {
            g_origReloadCharacter = reinterpret_cast<FnThisVoid>(trReload);
        }
    }

    // Always install doc lifecycle & idle hooks first (shared by both Undo and Backups)
    bool lifecycleOk = false;
    if (matchBytes(kAddrDocLoadScene, kSigStdPrologue, 5) &&
        matchBytes(kAddrDocOnSave, kSigStdPrologue, 5) &&
        matchBytes(kAddrDocOnNew, kSigStdPrologue, 5) &&
        matchBytes(kAddrDocOnNewTemplate, kSigStdPrologue, 5) &&
        matchBytes(kAddrStartSimulation, kSigStdPrologue, 5) &&
        matchBytes(kAddrAppOnIdle, kSigAppOnIdle, 6)) {
        void* trLoad = nullptr;
        void* trSave = nullptr;
        void* trNew  = nullptr;
        void* trTpl  = nullptr;
        void* trSim  = nullptr;
        void* trIdle = nullptr;
        bool b1 = writeJumpDetour(kAddrDocLoadScene,     reinterpret_cast<void*>(&hook_DocLoadScene),     5, &trLoad);
        bool b2 = writeJumpDetour(kAddrDocOnSave,        reinterpret_cast<void*>(&hook_DocOnSave),        5, &trSave);
        bool b3 = writeJumpDetour(kAddrDocOnNew,         reinterpret_cast<void*>(&hook_DocOnNew),         5, &trNew);
        bool b4 = writeJumpDetour(kAddrDocOnNewTemplate, reinterpret_cast<void*>(&hook_DocOnNewTemplate), 5, &trTpl);
        bool b5 = writeJumpDetour(kAddrStartSimulation,  reinterpret_cast<void*>(&hook_StartSimulation),  5, &trSim);
        bool b6 = writeJumpDetour(kAddrAppOnIdle,        reinterpret_cast<void*>(&hook_AppOnIdle),        6, &trIdle);
        g_origDocLoadScene     = reinterpret_cast<FnThisCStrRetInt>(trLoad);
        g_origDocOnSave        = reinterpret_cast<FnThisCStrRetInt>(trSave);
        g_origDocOnNew         = reinterpret_cast<FnThisRetInt>(trNew);
        g_origDocOnNewTemplate = reinterpret_cast<FnThisU32RetInt>(trTpl);
        g_origStartSimulation  = reinterpret_cast<FnThisInt>(trSim);
        g_origAppOnIdle        = reinterpret_cast<FnThisLongRetInt>(trIdle);
        lifecycleOk = (b1 && b2 && b3 && b4 && b5 && b6);
        g_stats.backupHooksActive = lifecycleOk;
    }

    if (lifecycleOk &&
        matchBytes(kAddrOnEditUndo, kSigOnEditUndo, 8) &&
        matchBytes(kAddrOnEditRedo, kSigOnEditRedo, 8) &&
        matchBytes(kAddrOnUpdateEditUndo, kSigOnUpdUndo, 7) &&
        matchBytes(kAddrOnUpdateEditRedo, kSigOnUpdRedo, 7) &&
        matchBytes(kAddrUndoClearAll, kSigUndoClearAll, 6) &&
        matchBytes(kAddrUndoPushCmd, kSigUndoPushCmd, 5)) {
        void* trClear = nullptr;
        void* trPush  = nullptr;
        bool u1 = writeJumpDetour(kAddrUndoClearAll, reinterpret_cast<void*>(&hook_UndoClearAll), 6, &trClear);
        bool u2 = writeJumpDetour(kAddrUndoPushCmd,  reinterpret_cast<void*>(&hook_UndoPushCmd),  5, &trPush);
        g_origUndoClearAll = reinterpret_cast<FnThisVoid>(trClear);
        g_origUndoPushCmd  = reinterpret_cast<FnThisPtr>(trPush);
        if (u1 && u2) {
            bool u3 = writeJumpDetour(kAddrOnUpdateEditUndo, reinterpret_cast<void*>(&hook_OnUpdateEditUndo), 7, nullptr);
            bool u4 = writeJumpDetour(kAddrOnUpdateEditRedo, reinterpret_cast<void*>(&hook_OnUpdateEditRedo), 7, nullptr);
            bool u5 = writeJumpDetour(kAddrOnEditUndo,       reinterpret_cast<void*>(&hook_OnEditUndo),       8, nullptr);
            bool u6 = writeJumpDetour(kAddrOnEditRedo,       reinterpret_cast<void*>(&hook_OnEditRedo),       8, nullptr);
            g_stats.undoHooksActive = (u3 && u4 && u5 && u6);
        }
    }

    // 2. Patch crash backup suffix "_backup.ens\0" -> "_backup.els\0" AND replace Endorphin's
    //    broken crash backup handler (0x00464890) with our fail-safe Win32 crash recovery dialog!
    static const uint8_t kSigCrashExt[12] = { '_', 'b', 'a', 'c', 'k', 'u', 'p', '.', 'e', 'n', 's', '\0' };
    if (matchBytes(kAddrCrashBackupExt, kSigCrashExt, sizeof(kSigCrashExt))) {
        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<void*>(kAddrCrashBackupExt), 12, PAGE_READWRITE, &oldProt)) {
            static const char kNewExt[12] = { '_', 'b', 'a', 'c', 'k', 'u', 'p', '.', 'e', 'l', 's', '\0' };
            memcpy(reinterpret_cast<void*>(kAddrCrashBackupExt), kNewExt, 12);
            DWORD dummy = 0;
            VirtualProtect(reinterpret_cast<void*>(kAddrCrashBackupExt), 12, oldProt, &dummy);
            g_stats.crashExtPatched = true;
        }
    }

    static const uint8_t kSigCrashFilter[6] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
    if (matchBytes(kAddrCrashFilter, kSigCrashFilter, sizeof(kSigCrashFilter))) {
        writeJumpDetour(kAddrCrashFilter, reinterpret_cast<void*>(&hook_EndorphinCrashFilter), 6, nullptr);
    }

    // 3. Install lightweight crash diagnostics (VEH + UEF + MSVCR80 invalid-parameter handler -> endorphin_crash.log)
    g_vehHandle = AddVectoredExceptionHandler(1, reendoCrashVeh);
    g_prevUef   = SetUnhandledExceptionFilter(reendoUnhandledFilter);
    HMODULE hMsvcr80 = GetModuleHandleA("MSVCR80.dll");
    if (hMsvcr80) {
        g_msvc8SetInvParam    = reinterpret_cast<FnSetInvalidParamHandler>(GetProcAddress(hMsvcr80, "_set_invalid_parameter_handler"));
        g_msvc8InvParamNoInfo = reinterpret_cast<FnInvalidParamNoInfo>(GetProcAddress(hMsvcr80, "_invalid_parameter_noinfo"));
        if (g_msvc8SetInvParam) {
            g_prevMsvc8InvParam = g_msvc8SetInvParam(&reendoMsvc8InvalidParam);
        }
    }
    g_stats.crashHandlerActive = (g_vehHandle != nullptr);
}

static void shutdown(bool processTerminating) {
    if (!processTerminating) {
        if (g_msvc8SetInvParam) {
            g_msvc8SetInvParam(g_prevMsvc8InvParam);
            g_msvc8SetInvParam = nullptr;
        }
        if (g_prevUef) {
            SetUnhandledExceptionFilter(g_prevUef);
            g_prevUef = nullptr;
        }
        if (g_vehHandle) {
            RemoveVectoredExceptionHandler(g_vehHandle);
            g_vehHandle = nullptr;
        }
    }
    if (!g_tempUndoDir.empty()) {
        deleteDirectoryFilesA(g_tempUndoDir);
    }
    if (!processTerminating) {
        g_undoHistory.shutdown();
    }
}

static bool loadSceneForBatch(const std::string& elsPath) {
    if (!fileExistsA(elsPath)) return false;
    void* doc = getDoc();
    if (!doc) return false;
    stopSimIfRunning();
    FnThisCStrRetInt loadFn = g_origDocLoadScene
        ? &hook_DocLoadScene
        : reinterpret_cast<FnThisCStrRetInt>(kAddrDocLoadScene);
    return sehCallLoadScene(loadFn, doc, elsPath.c_str()) != 0;
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "qolActive=%d undoHooks=%d backupHooks=%d crashExt=%d crashVeh=%d "
             "snapCaptures=%ld snapUndos=%ld snapRedos=%ld timelineBlocked=%ld coalesceFixed=%ld "
             "backupsSaved=%ld preSimBk=%ld preSaveBk=%ld autosaveBk=%ld bkPruned=%ld",
             g_stats.active ? 1 : 0,
             g_stats.undoHooksActive ? 1 : 0,
             g_stats.backupHooksActive ? 1 : 0,
             g_stats.crashExtPatched ? 1 : 0,
             g_stats.crashHandlerActive ? 1 : 0,
             g_stats.snapUndoCaptures,
             g_stats.snapUndoRestores,
             g_stats.snapRedoRestores,
             g_stats.timelineClearsBlocked,
             g_stats.coalesceUnstuck,
             g_stats.cleanBackupsSaved,
             g_stats.preSimBackups,
             g_stats.preSaveBackups,
             g_stats.autosaveBackups,
             g_stats.backupsPruned);
}
#endif // !REENDO_QOL_CORE_ONLY

} // namespace EndorphinQoL
