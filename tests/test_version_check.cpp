#define REENDO_UPDATER_CORE_ONLY
#include "auto_updater.h"
#include <cstdio>

static int fail(const char* msg) {
    printf("[test_updater] FAIL: %s\n", msg);
    return 1;
}

int main() {
    using namespace EndorphinUpdater;

    // 1. SemVer comparison tests
    if (!isNewerVersion("v1.0.5", "1.0.4"))   return fail("v1.0.5 > 1.0.4");
    if (!isNewerVersion("v1.0.10", "1.0.9"))  return fail("v1.0.10 > 1.0.9");
    if (!isNewerVersion("v2.0.0", "1.9.9"))   return fail("v2.0.0 > 1.9.9");
    if (!isNewerVersion("1.1.0", "1.0.9"))    return fail("1.1.0 > 1.0.9");
    if (isNewerVersion("v1.0.4", "1.0.4"))    return fail("equal should not be newer");
    if (isNewerVersion("v1.0.3", "1.0.4"))    return fail("older should not be newer");
    if (isNewerVersion("invalid", "1.0.4"))   return fail("invalid tag should be false");

    // 2. GitHub Releases JSON parser test
    const std::string sampleJson = R"json({
        "tag_name": "v1.2.3",
        "assets": [
            { "name": "other.txt", "browser_download_url": "https://example.com/other.txt" },
            { "name": "ReEndorphin-Release.zip", "browser_download_url": "https:\/\/github.com\/endorphinwres\/ReEndorphin\/releases\/download\/v1.2.3\/ReEndorphin-Release.zip" }
        ]
    })json";
    ReleaseInfo parsed;
    if (!parseLatestReleaseJson(sampleJson, parsed)) return fail("parseLatestReleaseJson failed");
    if (parsed.tagName != "v1.2.3") return fail("tagName mismatch");
    if (parsed.downloadUrl != "https://github.com/endorphinwres/ReEndorphin/releases/download/v1.2.3/ReEndorphin-Release.zip") {
        return fail("downloadUrl mismatch");
    }

    // 3. Live GitHub API check (best-effort; prints fetched tag/URL when online)
    WinHttpApi api;
    ReleaseInfo live;
    if (fetchLatestReleaseInfo(api, live)) {
        printf("[test_updater] PASS (offline tests + live GitHub latest=%s, asset=%s)\n",
               live.tagName.c_str(), live.downloadUrl.c_str());
    } else {
        printf("[test_updater] PASS (offline tests; GitHub API unreachable)\n");
    }
    return 0;
}
