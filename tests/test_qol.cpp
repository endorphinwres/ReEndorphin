#define REENDO_QOL_CORE_ONLY
#include "../src/qol_hooks.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace EndorphinQoL;

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, msg); \
        g_failures++; \
    } \
} while (0)

static bool writeStringToFile(const std::string& path, const std::string& content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

static std::string readStringFromFile(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return "";
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

static size_t countFilesInDir(const std::string& dir, const std::string& pattern) {
    size_t count = 0;
    WIN32_FIND_DATAA fd = {};
    HANDLE h = FindFirstFileA((dir + "\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) count++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return count;
}

static void testMultiLevelUndoRedo(const std::string& root) {
    std::string tempDir = root + "\\undo_tmp";
    SnapshotUndoHistory hist;
    hist.init(tempDir, 5); // Small ring size to also test pruning

    std::string scene = "S0_initial";
    auto saveFn = [&](const std::string& p) { return writeStringToFile(p, scene); };
    auto loadFn = [&](const std::string& p) {
        std::string loaded = readStringFromFile(p);
        if (loaded.empty()) return false;
        scene = loaded;
        return true;
    };

    // 1. Initial load baseline
    CHECK(hist.resetWithBaseline(saveFn), "resetWithBaseline should succeed");
    CHECK(!hist.canUndo() && !hist.canRedo(), "fresh scene has empty undo/redo");

    // 2. Pre-mutation edit: S0 -> S1 (clearAllHistory called BEFORE mutation)
    CHECK(hist.onEditClearHistory(ClearCallerKind::PreMutation, 0, 1000, saveFn), "pre-mutation capture S0");
    scene = "S1_added_char";
    CHECK(hist.refreshBaselineIfDirty(saveFn, 1500, 400), "idle baseline refresh to S1");
    CHECK(hist.undoDepth() == 1, "undo depth == 1");

    // 3. Post-mutation edit (gizmo drag): S1 -> S2 (clearAllHistory called AFTER mutation)
    scene = "S2_gizmo_moved";
    CHECK(hist.onEditClearHistory(ClearCallerKind::PostMutation, 0, 2000, saveFn), "post-mutation capture S1");
    CHECK(hist.undoDepth() == 2, "undo depth == 2");

    // 4. Rapid consecutive post-mutation edit (<400ms later, no idle between!): S2 -> S3
    scene = "S3_gizmo_moved_again";
    CHECK(hist.onEditClearHistory(ClearCallerKind::PostMutation, 0, 2050, saveFn), "rapid post-mutation capture S2");
    CHECK(hist.undoDepth() == 3, "undo depth == 3");

    // 5. Interleaved native edit (S3 -> S4) followed by destructive edit (S4 -> S5)
    hist.onNativeCommandPushed(0, 3000);
    scene = "S4_native_slider";
    CHECK(hist.refreshBaselineIfDirty(saveFn, 3500, 400), "refresh baseline to S4 after native edit");
    // Destructive pre-mutation edit wipes native undo (nativeCount=1) -> should preserve BOTH S3 and S4!
    CHECK(hist.onEditClearHistory(ClearCallerKind::PreMutation, 1, 4000, saveFn), "preserve pre-native S3 + pre-edit S4");
    scene = "S5_deleted_prop";
    CHECK(hist.refreshBaselineIfDirty(saveFn, 4500, 400), "refresh baseline to S5");
    CHECK(hist.undoDepth() == 5, "undo depth == 5 (S0, S1, S2, S3, S4)");

    // 6. Multi-step Undo all the way back S5 -> S4 -> S3 -> S2 -> S1 -> S0!
    CHECK(hist.undo(saveFn, loadFn) && scene == "S4_native_slider", "undo 1 -> S4");
    CHECK(hist.undo(saveFn, loadFn) && scene == "S3_gizmo_moved_again", "undo 2 -> S3");
    CHECK(hist.undo(saveFn, loadFn) && scene == "S2_gizmo_moved", "undo 3 -> S2");
    CHECK(hist.undo(saveFn, loadFn) && scene == "S1_added_char", "undo 4 -> S1");
    CHECK(hist.undo(saveFn, loadFn) && scene == "S0_initial", "undo 5 -> S0");
    CHECK(!hist.canUndo(), "undo stack empty at S0");
    CHECK(hist.redoDepth() == 5, "redo stack has all 5 states");

    // 7. Multi-step Redo S0 -> S1 -> S2
    CHECK(hist.redo(saveFn, loadFn) && scene == "S1_added_char", "redo 1 -> S1");
    CHECK(hist.redo(saveFn, loadFn) && scene == "S2_gizmo_moved", "redo 2 -> S2");
    CHECK(hist.redoDepth() == 3, "redo depth == 3");

    // 8. Branching edit at S2 clears redo stack
    scene = "S2b_branched";
    CHECK(hist.onEditClearHistory(ClearCallerKind::PostMutation, 0, 5000, saveFn), "branch edit captures S2");
    CHECK(!hist.canRedo(), "new edit clears redo stack");

    // 9. Ring buffer pruning beyond maxLevels=5
    for (int i = 0; i < 8; ++i) {
        scene = "S_ring_" + std::to_string(i);
        hist.onEditClearHistory(ClearCallerKind::PostMutation, 0, 6000 + i * 100, saveFn);
    }
    CHECK(hist.undoDepth() == 5, "ring buffer capped at maxLevels=5");
    CHECK(hist.undo(saveFn, loadFn) && scene == "S_ring_6", "undo after ring cap -> S_ring_6");

    // 10. Shutdown deletes all temp snapshot files and folder
    hist.shutdown();
    DWORD attr = GetFileAttributesA(tempDir.c_str());
    CHECK(attr == INVALID_FILE_ATTRIBUTES, "shutdown removes temp undo directory");
}

static void testRollingBackups(const std::string& root) {
    std::string sceneDir  = root + "\\my_scenes";
    std::string fallback  = root + "\\fallback_bk";
    std::string tempDir   = root + "\\bk_tmp";
    ensureDirA(sceneDir);
    ensureDirA(tempDir);

    std::string sceneFile = sceneDir + "\\Backdrop_Driver.els";
    writeStringToFile(sceneFile, "VERSION_1");

    RollingBackupManager mgr;
    mgr.init(fallback, 3); // Keep max 3 backups

    std::string dest1;
    uint32_t pruned = 0;
    // 1. Pre-save backup of VERSION_1
    CHECK(mgr.backupFromFile(sceneFile, sceneFile, "presave", &dest1, &pruned), "first backup written");
    CHECK(fileExistsA(dest1), "backup file exists on disk");
    CHECK(readStringFromFile(dest1) == "VERSION_1", "backup content matches VERSION_1");
    CHECK(pruned == 0, "nothing pruned yet");

    // 2. Hash deduplication: identical file should NOT create duplicate backup
    std::string destDup;
    CHECK(!mgr.backupFromFile(sceneFile, sceneFile, "presim", &destDup, &pruned), "identical hash deduplicated");

    // 3. Create 4 more distinct backups -> should prune oldest to keep exactly 3
    std::string liveContent = "VERSION_2";
    auto saveFn = [&](const std::string& p) { return writeStringToFile(p, liveContent); };

    Sleep(15);
    CHECK(mgr.backupLiveScene(tempDir, sceneFile, "presim", saveFn, nullptr, &pruned), "backup V2 written");
    Sleep(15);
    liveContent = "VERSION_3";
    CHECK(mgr.backupLiveScene(tempDir, sceneFile, "autosave", saveFn, nullptr, &pruned), "backup V3 written");
    Sleep(15);
    liveContent = "VERSION_4";
    CHECK(mgr.backupLiveScene(tempDir, sceneFile, "presim", saveFn, nullptr, &pruned), "backup V4 written");
    CHECK(pruned == 1, "oldest backup pruned when exceeding maxBackups=3");

    std::string bkDir = sceneDir + "\\ReEndo_Backups";
    CHECK(countFilesInDir(bkDir, "Backdrop_Driver_*.els") == 3, "exactly 3 rolling backups remain");

    // 4. Untitled scene goes to fallback dir
    liveContent = "UNTITLED_V1";
    std::string destUnt;
    CHECK(mgr.backupLiveScene(tempDir, "", "autosave", saveFn, &destUnt, &pruned), "untitled scene backed up");
    CHECK(destUnt.find(fallback) == 0, "untitled backup stored in fallback dir");
    CHECK(fileExistsA(destUnt), "untitled backup file exists");

    // 5. Stale PID directory cleanup (PID 99999999 does not exist)
    std::string staleDir = root + "\\ReEndo_Undo_99999999";
    ensureDirA(staleDir);
    writeStringToFile(staleDir + "\\snap_000001.els", "STALE");
    cleanupStaleTempUndoDirs(root);
    CHECK(GetFileAttributesA(staleDir.c_str()) == INVALID_FILE_ATTRIBUTES, "stale PID temp dir cleaned up");

    // Clean up test dirs
    deleteDirectoryFilesA(bkDir);
    deleteDirectoryFilesA(sceneDir);
    deleteDirectoryFilesA(fallback);
    deleteDirectoryFilesA(tempDir);
}

int main() {
    char tmpRoot[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmpRoot);
    std::string testRoot = std::string(tmpRoot) + "ReEndo_QoL_Test_" + std::to_string(GetCurrentProcessId());
    ensureDirA(testRoot);

    testMultiLevelUndoRedo(testRoot);
    testRollingBackups(testRoot);

    deleteDirectoryFilesA(testRoot);

    if (g_failures == 0) {
        printf("[test_qol] PASS: multi-level undo/redo, pre/post-mutation, ring cap, rolling backups & pruning verified.\n");
        return 0;
    }
    fprintf(stderr, "[test_qol] FAILED with %d error(s).\n", g_failures);
    return 1;
}
