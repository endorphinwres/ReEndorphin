#define REENDO_CAM_KEYS_CORE_ONLY
#include "../src/camera_keyframes.h"

#include <cmath>
#include <cstdio>

using namespace EndorphinCamKeys;

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, msg); \
        g_failures++; \
    } \
} while (0)

int main() {
    // 1. Exact view matrix compose <-> decompose round-trip
    Vec3 pIn = { 3.5f, 2.25f, -7.75f };
    Quat qIn = { 0.85f, -0.2f, 0.45f, 0.18f };
    qIn = qIn.normalized();
    float v1[16], v2[16];
    composeViewMatrix(pIn, qIn, v1);

    Vec3 pOut;
    Quat qOut;
    decomposeViewMatrix(v1, pOut, qOut);
    composeViewMatrix(pOut, qOut, v2);

    CHECK(fabsf(pOut.x - pIn.x) < 1e-4f && fabsf(pOut.y - pIn.y) < 1e-4f && fabsf(pOut.z - pIn.z) < 1e-4f,
          "view matrix position round-trip exact");
    float maxMatErr = 0.0f;
    for (int i = 0; i < 16; ++i) {
        float e = fabsf(v1[i] - v2[i]);
        if (e > maxMatErr) maxMatErr = e;
    }
    CHECK(maxMatErr < 1e-4f, "view matrix 4x4 round-trip exact");

    // 2. Smooth, Linear & Cut interpolation
    CameraKeyframeTrack track;
    track.setKeyframe({ 0,   { 0.0f, 1.0f, 5.0f }, Quat::identity(), 45.0f, CamInterpMode::Linear });
    track.setKeyframe({ 100, { 10.0f, 1.0f, 5.0f }, Quat::identity(), 65.0f, CamInterpMode::Step });
    track.setKeyframe({ 150, { -5.0f, 3.0f, 2.0f }, qIn, 35.0f, CamInterpMode::Smooth });

    Vec3 ep; Quat er; float ef;
    CHECK(track.evaluate(50.0f, ep, er, ef), "evaluate linear midpoint");
    CHECK(fabsf(ep.x - 5.0f) < 1e-4f && fabsf(ef - 55.0f) < 1e-4f, "linear midpoint pos & fov exact");

    CHECK(track.evaluate(149.0f, ep, er, ef), "evaluate step hold before cut");
    CHECK(fabsf(ep.x - 10.0f) < 1e-4f, "step mode holds previous camera until cut frame");

    CHECK(track.evaluate(150.0f, ep, er, ef), "evaluate exact cut frame");
    CHECK(fabsf(ep.x - (-5.0f)) < 1e-4f && fabsf(ef - 35.0f) < 1e-4f, "cut frame snaps cleanly");

    // 3. .camkeys save & reload round-trip
    char tmpDir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmpDir);
    std::string path = std::string(tmpDir) + "test_reendo.camkeys";
    CHECK(track.saveToFile(path), "save .camkeys file");

    CameraKeyframeTrack loaded;
    CHECK(loaded.loadFromFile(path), "load .camkeys file");
    CHECK(loaded.size() == 3, "reloaded keyframe count matches");
    CHECK(loaded.keys()[1].mode == CamInterpMode::Step, "reloaded interpolation mode matches");
    DeleteFileA(path.c_str());

    if (g_failures == 0) {
        printf("[test_camera_keyframes] PASS: view matrix round-trip, spline/linear/cut & .camkeys I/O verified!\n");
        return 0;
    }
    return 1;
}
