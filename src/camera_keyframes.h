#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace EndorphinCamKeys {

// ============================================================================
// Pure Testable Core: Camera Keyframe Track, Catmull-Rom Spline & View Matrix
// ============================================================================
struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
};

struct Quat {
    float w = 1.0f, x = 0.0f, y = 0.0f, z = 0.0f;

    static Quat identity() { return { 1.0f, 0.0f, 0.0f, 0.0f }; }

    Quat normalized() const {
        float l = sqrtf(w * w + x * x + y * y + z * z);
        if (l < 1e-8f) return identity();
        return { w / l, x / l, y / l, z / l };
    }

    static Quat slerp(Quat a, Quat b, float t) {
        a = a.normalized();
        b = b.normalized();
        float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
        if (d < 0.0f) {
            d = -d;
            b = { -b.w, -b.x, -b.y, -b.z };
        }
        if (d > 0.9995f) {
            Quat r = { a.w + (b.w - a.w) * t, a.x + (b.x - a.x) * t,
                       a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
            return r.normalized();
        }
        float theta0 = acosf(d);
        float theta = theta0 * t;
        float s0 = cosf(theta) - d * sinf(theta) / sinf(theta0);
        float s1 = sinf(theta) / sinf(theta0);
        return { a.w * s0 + b.w * s1, a.x * s0 + b.x * s1,
                 a.y * s0 + b.y * s1, a.z * s0 + b.z * s1 };
    }
};

enum class CamInterpMode : int {
    Smooth = 0, // Catmull-Rom position + smoothstep Slerp rotation
    Linear = 1, // Linear position + Slerp rotation
    Step   = 2  // Instant hard camera cut
};

static inline const char* interpModeName(CamInterpMode m) {
    switch (m) {
        case CamInterpMode::Linear: return "Linear";
        case CamInterpMode::Step:   return "Cut";
        default:                    return "Smooth";
    }
}

struct CameraKeyframe {
    int           frame   = 0;
    Vec3          pos     = { 0.0f, 1.5f, 4.0f };
    Quat          rot     = Quat::identity(); // Camera-to-world orientation (columns = Right, Up, Back)
    float         fovYDeg = 45.0f;
    CamInterpMode mode    = CamInterpMode::Smooth;
};

// Decompose OpenGL column-major 4x4 view matrix V = [R^T | -R^T * pos] into camera world pos & orientation
static inline void decomposeViewMatrix(const float v[16], Vec3& outPos, Quat& outRot) {
    // R = upper-left 3x3 transpose of V (rows of V are Right, Up, Back axes of camera in world space)
    float r00 = v[0], r01 = v[1], r02 = v[2];   // Camera Right (col 0 of R)
    float r10 = v[4], r11 = v[5], r12 = v[6];   // Camera Up    (col 1 of R)
    float r20 = v[8], r21 = v[9], r22 = v[10];  // Camera Back  (col 2 of R)

    // Normalize axes to guard against scale
    auto norm3 = [](float& a, float& b, float& c) {
        float l = sqrtf(a * a + b * b + c * c);
        if (l > 1e-6f) { a /= l; b /= l; c /= l; }
    };
    norm3(r00, r10, r20);
    norm3(r01, r11, r21);
    norm3(r02, r12, r22);

    // Camera world position = -R * t, where t = (v[12], v[13], v[14])
    // Note: R's columns are (r00,r10,r20), (r01,r11,r21), (r02,r12,r22)
    float tx = v[12], ty = v[13], tz = v[14];
    outPos.x = -(r00 * tx + r01 * ty + r02 * tz);
    outPos.y = -(r10 * tx + r11 * ty + r12 * tz);
    outPos.z = -(r20 * tx + r21 * ty + r22 * tz);

    // Rotation matrix R (row-major elements: m[row][col]) -> Quaternion
    float tr = r00 + r11 + r22;
    Quat q;
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (r21 - r12) / s;
        q.y = (r02 - r20) / s;
        q.z = (r10 - r01) / s;
    } else if (r00 > r11 && r00 > r22) {
        float s = sqrtf(1.0f + r00 - r11 - r22) * 2.0f;
        q.w = (r21 - r12) / s;
        q.x = 0.25f * s;
        q.y = (r01 + r10) / s;
        q.z = (r02 + r20) / s;
    } else if (r11 > r22) {
        float s = sqrtf(1.0f + r11 - r00 - r22) * 2.0f;
        q.w = (r02 - r20) / s;
        q.x = (r01 + r10) / s;
        q.y = 0.25f * s;
        q.z = (r12 + r21) / s;
    } else {
        float s = sqrtf(1.0f + r22 - r00 - r11) * 2.0f;
        q.w = (r10 - r01) / s;
        q.x = (r02 + r20) / s;
        q.y = (r12 + r21) / s;
        q.z = 0.25f * s;
    }
    outRot = q.normalized();
}

// Compose OpenGL column-major 4x4 view matrix V = [R^T | -R^T * pos] from camera world pos & orientation
static inline void composeViewMatrix(const Vec3& pos, const Quat& rotIn, float outV[16]) {
    Quat q = rotIn.normalized();
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

    // R (camera-to-world)
    float r00 = 1.0f - 2.0f * (yy + zz), r01 = 2.0f * (xy - wz),        r02 = 2.0f * (xz + wy);
    float r10 = 2.0f * (xy + wz),        r11 = 1.0f - 2.0f * (xx + zz), r12 = 2.0f * (yz - wx);
    float r20 = 2.0f * (xz - wy),        r21 = 2.0f * (yz + wx),        r22 = 1.0f - 2.0f * (xx + yy);

    // V = R^T in upper-left 3x3 (column-major)
    outV[0]  = r00; outV[1]  = r01; outV[2]  = r02; outV[3]  = 0.0f;
    outV[4]  = r10; outV[5]  = r11; outV[6]  = r12; outV[7]  = 0.0f;
    outV[8]  = r20; outV[9]  = r21; outV[10] = r22; outV[11] = 0.0f;
    // Translation = -R^T * pos
    outV[12] = -(r00 * pos.x + r10 * pos.y + r20 * pos.z);
    outV[13] = -(r01 * pos.x + r11 * pos.y + r21 * pos.z);
    outV[14] = -(r02 * pos.x + r12 * pos.y + r22 * pos.z);
    outV[15] = 1.0f;
}

class CameraKeyframeTrack {
public:
    void clear() { m_keys.clear(); }
    bool empty() const { return m_keys.empty(); }
    size_t size() const { return m_keys.size(); }
    const std::vector<CameraKeyframe>& keys() const { return m_keys; }

    void setKeyframe(const CameraKeyframe& kf) {
        CameraKeyframe k = kf;
        k.rot = k.rot.normalized();
        if (k.fovYDeg < 5.0f) k.fovYDeg = 5.0f;
        if (k.fovYDeg > 160.0f) k.fovYDeg = 160.0f;

        for (auto& ex : m_keys) {
            if (ex.frame == k.frame) {
                ex = k;
                return;
            }
        }
        m_keys.push_back(k);
        std::sort(m_keys.begin(), m_keys.end(), [](const CameraKeyframe& a, const CameraKeyframe& b) {
            return a.frame < b.frame;
        });
    }

    bool deleteKeyframe(int frame) {
        for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
            if (it->frame == frame) {
                m_keys.erase(it);
                return true;
            }
        }
        return false;
    }

    bool setKeyframeMode(int frame, CamInterpMode mode) {
        for (auto& ex : m_keys) {
            if (ex.frame == frame) {
                ex.mode = mode;
                return true;
            }
        }
        return false;
    }

    bool evaluate(float frame, Vec3& outPos, Quat& outRot, float& outFovYDeg) const {
        if (m_keys.empty()) return false;
        if (m_keys.size() == 1 || frame <= static_cast<float>(m_keys.front().frame)) {
            outPos = m_keys.front().pos;
            outRot = m_keys.front().rot;
            outFovYDeg = m_keys.front().fovYDeg;
            return true;
        }
        if (frame >= static_cast<float>(m_keys.back().frame)) {
            outPos = m_keys.back().pos;
            outRot = m_keys.back().rot;
            outFovYDeg = m_keys.back().fovYDeg;
            return true;
        }

        // Locate segment [i, i+1]
        size_t i = 0;
        while (i + 1 < m_keys.size() && static_cast<float>(m_keys[i + 1].frame) < frame) {
            ++i;
        }
        const CameraKeyframe& k1 = m_keys[i];
        const CameraKeyframe& k2 = m_keys[i + 1];
        float span = static_cast<float>(k2.frame - k1.frame);
        float u = (span > 1e-5f) ? ((frame - static_cast<float>(k1.frame)) / span) : 0.0f;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;

        if (k1.mode == CamInterpMode::Step) {
            outPos = k1.pos;
            outRot = k1.rot;
            outFovYDeg = k1.fovYDeg;
            return true;
        }

        if (k1.mode == CamInterpMode::Linear) {
            outPos = k1.pos + (k2.pos - k1.pos) * u;
            outRot = Quat::slerp(k1.rot, k2.rot, u);
            outFovYDeg = k1.fovYDeg + (k2.fovYDeg - k1.fovYDeg) * u;
            return true;
        }

        // Smooth: Catmull-Rom spline for position + smoothstep Slerp for rotation & FOV
        const Vec3& p0 = (i > 0) ? m_keys[i - 1].pos : (k1.pos + (k1.pos - k2.pos));
        const Vec3& p1 = k1.pos;
        const Vec3& p2 = k2.pos;
        const Vec3& p3 = (i + 2 < m_keys.size()) ? m_keys[i + 2].pos : (k2.pos + (k2.pos - k1.pos));

        float u2 = u * u;
        float u3 = u2 * u;
        outPos = ((p1 * 2.0f) +
                  (p2 - p0) * u +
                  (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * u2 +
                  (p1 * 3.0f - p0 - p2 * 3.0f + p3) * u3) * 0.5f;

        float su = u * u * (3.0f - 2.0f * u);
        outRot = Quat::slerp(k1.rot, k2.rot, su);
        outFovYDeg = k1.fovYDeg + (k2.fovYDeg - k1.fovYDeg) * su;
        return true;
    }

    bool saveToFile(const std::string& path) const {
        FILE* fp = nullptr;
        if (fopen_s(&fp, path.c_str(), "w") != 0 || !fp) return false;
        fprintf(fp, "# ReEndorphin Camera Keyframes v1\n");
        fprintf(fp, "# frame px py pz qw qx qy qz fovY mode(0=Smooth,1=Linear,2=Cut)\n");
        for (const auto& k : m_keys) {
            fprintf(fp, "%d %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.4f %d\n",
                    k.frame, k.pos.x, k.pos.y, k.pos.z,
                    k.rot.w, k.rot.x, k.rot.y, k.rot.z,
                    k.fovYDeg, static_cast<int>(k.mode));
        }
        fclose(fp);
        return true;
    }

    bool loadFromFile(const std::string& path) {
        FILE* fp = nullptr;
        if (fopen_s(&fp, path.c_str(), "r") != 0 || !fp) return false;
        clear();
        char line[512];
        while (fgets(line, sizeof(line), fp)) {
            if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
            CameraKeyframe k;
            int mInt = 0;
            if (sscanf_s(line, "%d %f %f %f %f %f %f %f %f %d",
                         &k.frame, &k.pos.x, &k.pos.y, &k.pos.z,
                         &k.rot.w, &k.rot.x, &k.rot.y, &k.rot.z,
                         &k.fovYDeg, &mInt) >= 9) {
                k.mode = (mInt == 1) ? CamInterpMode::Linear
                       : (mInt == 2) ? CamInterpMode::Step
                                     : CamInterpMode::Smooth;
                setKeyframe(k);
            }
        }
        fclose(fp);
        return !m_keys.empty();
    }

private:
    std::vector<CameraKeyframe> m_keys;
};

#ifndef REENDO_CAM_KEYS_CORE_ONLY

// ============================================================================
// Runtime Hook, Floating Tool Window, Menu & Viewport Override Bridge
// ============================================================================
struct CamKeysStats {
    bool active = false;
    volatile LONG keysSet = 0;
    volatile LONG framesOverridden = 0;
};

static CamKeysStats        g_stats;
static SRWLOCK             g_camLock = SRWLOCK_INIT;
static CameraKeyframeTrack g_track;
static bool                g_playbackEnabled = false;
static CamInterpMode       g_defaultMode     = CamInterpMode::Smooth;

// Latest live viewport camera captured from gl_frontend.cpp
static bool  g_hasLiveCam      = false;
static float g_liveView[16]    = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
static float g_liveFovYDeg     = 45.0f;
static bool  g_manualFovActive = false;
static float g_manualFovYDeg   = 45.0f;

// Endorphin 2.7.1.7332 addresses (verified in Ghidra)
static constexpr uintptr_t kIatUser32SetMenu  = 0x009256F4;
static constexpr uintptr_t kPtrMainFrame      = 0x00ACDB40;
static constexpr uintptr_t kPtrVmcsSingleton  = 0x00AD7CD8;
static constexpr uintptr_t kAddrGetPersistMgr  = 0x00468660; // __thiscall void*(VMCSEngine*)
static constexpr uintptr_t kAddrGetViewportMgr = 0x0046F7F0; // __cdecl void*()
static constexpr uintptr_t kAddrSeekFrame      = 0x004F4810; // __thiscall void(persistMgr*, int frame) [RET 4]

// Custom Win32 command IDs (unused by Endorphin)
static constexpr UINT kCmdCamKeysWindow  = 0x8F50;
static constexpr UINT kCmdCamSetKey      = 0x8F51;
static constexpr UINT kCmdCamTogglePlay  = 0x8F52;
static constexpr UINT kCmdSaveViewport   = 0x812E; // View -> Save Viewport...

// Floating panel child control IDs
static constexpr int kCtlListKeys   = 101;
static constexpr int kCtlBtnSet     = 102;
static constexpr int kCtlBtnDel     = 103;
static constexpr int kCtlBtnClear   = 104;
static constexpr int kCtlBtnToggle  = 105;
static constexpr int kCtlComboMode  = 106;
static constexpr int kCtlBtnSave    = 107;
static constexpr int kCtlBtnLoad    = 108;
static constexpr int kCtlLblStatus  = 109;
static constexpr int kCtlBtnResetFov = 110;
static constexpr UINT_PTR kTimerId  = 1;

typedef BOOL  (WINAPI *FnSetMenu)(HWND, HMENU);
typedef BOOL  (WINAPI *FnGetFileNameA)(LPOPENFILENAMEA);
typedef void* (__fastcall *FnThisRetPtr)(void* self, void* edx);
typedef int   (__fastcall *FnThisRetInt)(void* self, void* edx);
typedef void  (__fastcall *FnSeekFrame)(void* persistMgr, void* edx, int frame);

static FnSetMenu g_origSetMenu     = nullptr;
static HWND      g_mainHwnd        = nullptr;
static WNDPROC   g_origMainWndProc = nullptr;
static HWND      g_vpHwnd          = nullptr;
static WNDPROC   g_origVpWndProc   = nullptr;
static HWND      g_panelHwnd       = nullptr;
static HFONT     g_uiFont          = nullptr;
static int       g_lastUiFrame     = -999999;
static float     g_lastUiFov       = -1.0f;

// ---- Endorphin timeline frame reader & seeker ----
static int sehGetCurrentFrame() {
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return 0;
        if ((*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x10)) == 0) return 0;
        void* mgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (!mgr) return 0;
        void** vtbl = *reinterpret_cast<void***>(mgr);
        if (!vtbl || !vtbl[0x9C / 4]) return 0;
        return reinterpret_cast<FnThisRetInt>(vtbl[0x9C / 4])(mgr, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void sehSeekToFrame(int frame) {
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return;
        if ((*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x10)) == 0) return;
        void* mgr = reinterpret_cast<FnThisRetPtr>(kAddrGetPersistMgr)(vmcs, nullptr);
        if (!mgr) return;
        reinterpret_cast<FnSeekFrame>(kAddrSeekFrame)(mgr, nullptr, frame);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// ---- Viewport bridge called from gl_frontend.cpp ----
static inline void recordLiveViewportCamera(const float viewMat[16], float fovYDeg) {
    AcquireSRWLockExclusive(&g_camLock);
    memcpy(g_liveView, viewMat, 16 * sizeof(float));
    if (fovYDeg >= 5.0f && fovYDeg <= 160.0f) g_liveFovYDeg = fovYDeg;
    g_hasLiveCam = true;
    ReleaseSRWLockExclusive(&g_camLock);
}

static inline bool getManualFovOverride(float& outFovYDeg) {
    AcquireSRWLockShared(&g_camLock);
    bool active = g_manualFovActive;
    outFovYDeg = g_manualFovYDeg;
    ReleaseSRWLockShared(&g_camLock);
    return active;
}

static inline float getActiveLiveFovYDeg() {
    AcquireSRWLockShared(&g_camLock);
    float f = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    ReleaseSRWLockShared(&g_camLock);
    return f;
}

static void forceViewportRepaint();
static void refreshPanelUi();

static void adjustManualFov(float deltaDeg) {
    AcquireSRWLockExclusive(&g_camLock);
    if (!g_manualFovActive) {
        g_manualFovYDeg = g_liveFovYDeg;
        g_manualFovActive = true;
    }
    g_manualFovYDeg += deltaDeg;
    if (g_manualFovYDeg < 10.0f)  g_manualFovYDeg = 10.0f;
    if (g_manualFovYDeg > 120.0f) g_manualFovYDeg = 120.0f;
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static void resetManualFov() {
    AcquireSRWLockExclusive(&g_camLock);
    g_manualFovActive = false;
    g_manualFovYDeg = g_liveFovYDeg;
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static bool      g_freeLookActive  = false;
static int       g_freeLookLastX   = 0;
static int       g_freeLookLastY   = 0;

static void* sehGetActiveViewportCamera() {
    __try {
        auto fnGetVpMgr = reinterpret_cast<void* (__cdecl *)()>(kAddrGetViewportMgr);
        void* vpMgr = fnGetVpMgr();
        if (!vpMgr) return nullptr;
        void* vpHost = reinterpret_cast<uint8_t*>(vpMgr) + 0x180;
        void* vpRenderer = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(vpHost) + 0x20);
        if (!vpRenderer) return nullptr;
        int activeIdx = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(vpRenderer) + 0x194);
        if (activeIdx < 0 || activeIdx >= 4) activeIdx = 0;
        void* cam = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(vpRenderer) + 0xA4 + activeIdx * 0x3C);
        if (!cam) return nullptr;
        if (*reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(cam) + 0xA0) != 0) return nullptr;
        return cam;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool sehApplyFreeLookDelta(int dx, int dy) {
    __try {
        void* cam = sehGetActiveViewportCamera();
        if (!cam) return false;
        auto* base = reinterpret_cast<uint8_t*>(cam);
        void** vtbl = *reinterpret_cast<void***>(cam);
        if (!vtbl || !vtbl[0x44 / 4]) return false;

        // Respect Endorphin's orthographic view lock (same check as FUN_00547d70 / FUN_00547dc0)
        if (vtbl[0x40 / 4]) {
            int camType = reinterpret_cast<FnThisRetInt>(vtbl[0x40 / 4])(cam, nullptr);
            uint8_t* lockFlagPtr = *reinterpret_cast<uint8_t**>(base + 0x28);
            if (camType == 1 && lockFlagPtr && *lockFlagPtr != 0) return false;
        }

        float* pPitch  = reinterpret_cast<float*>(base + 0x68);
        float* pYaw    = reinterpret_cast<float*>(base + 0x6C);
        float* pLookat = reinterpret_cast<float*>(base + 0x80);
        float* pOffset = reinterpret_cast<float*>(base + 0xD8);
        float* pEye    = reinterpret_cast<float*>(base + 0xE8);

        // Pin the camera eye in place so yaw/pitch pivots around the lens instead of orbiting lookat
        float savedEye[3] = { pEye[0], pEye[1], pEye[2] };

        constexpr float kSens = 0.0045f; // radians per pixel
        *pYaw   -= static_cast<float>(dx) * kSens;
        *pPitch -= static_cast<float>(dy) * kSens;
        if (*pPitch < -1.56f) *pPitch = -1.56f;
        if (*pPitch >  1.56f) *pPitch =  1.56f;

        auto fnUpdateCam = reinterpret_cast<void (__fastcall *)(void*, void*)>(vtbl[0x44 / 4]);
        fnUpdateCam(cam, nullptr);

        // FUN_005490e0 computes eye = lookat - offset (offset points forward from eye to lookat),
        // so lookat = savedEye + offset keeps eye pinned at savedEye with zero drift.
        pLookat[0] = savedEye[0] + pOffset[0];
        pLookat[1] = savedEye[1] + pOffset[1];
        pLookat[2] = savedEye[2] + pOffset[2];
        fnUpdateCam(cam, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static LRESULT CALLBACK viewportFovWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origVpWndProc;
    if (msg == WM_LBUTTONDOWN &&
        (GetKeyState(VK_SHIFT) & 0x8000) &&
        !(GetKeyState(VK_CONTROL) & 0x8000) &&
        !(GetKeyState(VK_MENU) & 0x8000)) {
        if (sehGetActiveViewportCamera() != nullptr) {
            g_freeLookActive = true;
            g_freeLookLastX  = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            g_freeLookLastY  = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            SetCapture(hwnd);
            return 0;
        }
    } else if (msg == WM_MOUSEMOVE && g_freeLookActive) {
        if ((wParam & MK_LBUTTON) == 0) {
            g_freeLookActive = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            return 0;
        }
        int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        int dx = x - g_freeLookLastX;
        int dy = y - g_freeLookLastY;
        g_freeLookLastX = x;
        g_freeLookLastY = y;
        if (dx != 0 || dy != 0) {
            if (sehApplyFreeLookDelta(dx, dy)) {
                forceViewportRepaint();
            }
        }
        return 0;
    } else if (msg == WM_LBUTTONUP && g_freeLookActive) {
        g_freeLookActive = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    } else if ((msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) && g_freeLookActive) {
        g_freeLookActive = false;
    } else if (msg == WM_MOUSEWHEEL && (GetKeyState(VK_CONTROL) & 0x8000)) {
        short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta != 0) {
            // Scroll UP = zoom in (narrower FOV), Scroll DOWN = zoom out (wider FOV)
            float step = (delta > 0) ? -2.0f : 2.0f;
            adjustManualFov(step);
            return 0;
        }
    } else if (msg == WM_MBUTTONDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        resetManualFov();
        return 0;
    } else if (msg == WM_NCDESTROY && hwnd == g_vpHwnd) {
        g_freeLookActive = false;
        if (prev) SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prev));
        g_origVpWndProc = nullptr;
        g_vpHwnd = nullptr;
    }
    return prev ? CallWindowProcA(prev, hwnd, msg, wParam, lParam)
                : DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void attachViewportHwnd(HWND vpHwnd) {
    if (!vpHwnd || !IsWindow(vpHwnd) || g_vpHwnd == vpHwnd) return;
    WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(vpHwnd, GWLP_WNDPROC));
    if (!cur || cur == &viewportFovWndProc) return;
    g_origVpWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(vpHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&viewportFovWndProc)));
    if (g_origVpWndProc) g_vpHwnd = vpHwnd;
}

static inline bool evaluateCameraOverride(float outViewMat[16], float& outFovYDeg) {
    if (!g_playbackEnabled) return false;
    int curFrame = sehGetCurrentFrame();

    AcquireSRWLockShared(&g_camLock);
    if (g_track.empty()) {
        ReleaseSRWLockShared(&g_camLock);
        return false;
    }
    Vec3 pos;
    Quat rot;
    float fovY = 45.0f;
    bool ok = g_track.evaluate(static_cast<float>(curFrame), pos, rot, fovY);
    ReleaseSRWLockShared(&g_camLock);

    if (!ok) return false;
    composeViewMatrix(pos, rot, outViewMat);
    outFovYDeg = fovY;
    InterlockedIncrement(&g_stats.framesOverridden);
    return true;
}

// ---- Sidecar persistence with .els scenes ----
static std::string makeSidecarPath(const std::string& scenePath) {
    if (scenePath.empty()) return "";
    size_t dot = scenePath.find_last_of('.');
    size_t slash = scenePath.find_last_of("\\/");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        return scenePath.substr(0, dot) + ".camkeys";
    }
    return scenePath + ".camkeys";
}

static void onSceneLoadedOrNew(const std::string& scenePath) {
    AcquireSRWLockExclusive(&g_camLock);
    g_track.clear();
    g_playbackEnabled = false;
    g_manualFovActive = false;
    if (!scenePath.empty()) {
        std::string sc = makeSidecarPath(scenePath);
        if (GetFileAttributesA(sc.c_str()) != INVALID_FILE_ATTRIBUTES) {
            if (g_track.loadFromFile(sc) && g_track.size() >= 2) {
                g_playbackEnabled = true;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
}

static void onSceneSaved(const std::string& scenePath) {
    if (scenePath.empty()) return;
    AcquireSRWLockShared(&g_camLock);
    if (!g_track.empty()) {
        g_track.saveToFile(makeSidecarPath(scenePath));
    }
    ReleaseSRWLockShared(&g_camLock);
}

// ---- User actions ----
static void forceViewportRepaint() {
    if (g_mainHwnd && IsWindow(g_mainHwnd)) {
        RedrawWindow(g_mainHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
}

static void actionSetKeyframeAtCurrentFrame() {
    int curFrame = sehGetCurrentFrame();
    AcquireSRWLockExclusive(&g_camLock);
    if (!g_hasLiveCam) {
        ReleaseSRWLockExclusive(&g_camLock);
        return;
    }
    CameraKeyframe kf;
    kf.frame = curFrame;
    decomposeViewMatrix(g_liveView, kf.pos, kf.rot);
    kf.fovYDeg = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    kf.mode = g_defaultMode;
    g_track.setKeyframe(kf);
    InterlockedIncrement(&g_stats.keysSet);
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static void actionTogglePlayback() {
    AcquireSRWLockExclusive(&g_camLock);
    g_playbackEnabled = !g_playbackEnabled;
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static void actionSaveKeysDialog(HWND owner) {
    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    auto fn = hComDlg ? reinterpret_cast<FnGetFileNameA>(GetProcAddress(hComDlg, "GetSaveFileNameA")) : nullptr;
    if (!fn) return;
    char buf[MAX_PATH * 2] = "camera.camkeys";
    OPENFILENAMEA ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = "Camera Keyframes (*.camkeys)\0*.camkeys\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = sizeof(buf);
    ofn.lpstrTitle  = "Save Camera Keyframes";
    ofn.lpstrDefExt = "camkeys";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (fn(&ofn)) {
        AcquireSRWLockShared(&g_camLock);
        g_track.saveToFile(buf);
        ReleaseSRWLockShared(&g_camLock);
    }
}

static void actionLoadKeysDialog(HWND owner) {
    HMODULE hComDlg = LoadLibraryA("comdlg32.dll");
    auto fn = hComDlg ? reinterpret_cast<FnGetFileNameA>(GetProcAddress(hComDlg, "GetOpenFileNameA")) : nullptr;
    if (!fn) return;
    char buf[MAX_PATH * 2] = "";
    OPENFILENAMEA ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = "Camera Keyframes (*.camkeys)\0*.camkeys\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = sizeof(buf);
    ofn.lpstrTitle  = "Load Camera Keyframes";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (fn(&ofn)) {
        AcquireSRWLockExclusive(&g_camLock);
        if (g_track.loadFromFile(buf) && g_track.size() >= 2) {
            g_playbackEnabled = true;
        }
        ReleaseSRWLockExclusive(&g_camLock);
        refreshPanelUi();
        forceViewportRepaint();
    }
}

// ---- Floating Win32 Tool Window ----
static void refreshPanelUi() {
    if (!g_panelHwnd || !IsWindow(g_panelHwnd)) return;

    int curFrame = sehGetCurrentFrame();
    HWND hList   = GetDlgItem(g_panelHwnd, kCtlListKeys);
    HWND hStatus = GetDlgItem(g_panelHwnd, kCtlLblStatus);
    HWND hToggle = GetDlgItem(g_panelHwnd, kCtlBtnToggle);

    AcquireSRWLockShared(&g_camLock);
    auto keysCopy = g_track.keys();
    bool playOn   = g_playbackEnabled;
    float curFov  = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    ReleaseSRWLockShared(&g_camLock);

    if (hStatus) {
        char sbuf[128];
        snprintf(sbuf, sizeof(sbuf), "Frame: %d | Keys: %zu | FOV: %.0f | Path: %s",
                 curFrame, keysCopy.size(), curFov, playOn ? "ON" : "OFF");
        SetWindowTextA(hStatus, sbuf);
    }
    if (hToggle) {
        SetWindowTextA(hToggle, playOn ? "Path: ON  (Shift+P)" : "Path: OFF (Shift+P)");
    }
    if (hList) {
        int prevSel = static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0));
        SendMessageA(hList, LB_RESETCONTENT, 0, 0);
        for (const auto& k : keysCopy) {
            char row[160];
            snprintf(row, sizeof(row), "F%04d  [%s]  FOV %.0f  (%.1f, %.1f, %.1f)",
                     k.frame, interpModeName(k.mode), k.fovYDeg, k.pos.x, k.pos.y, k.pos.z);
            int idx = static_cast<int>(SendMessageA(hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row)));
            SendMessageA(hList, LB_SETITEMDATA, idx, static_cast<LPARAM>(k.frame));
        }
        if (prevSel >= 0 && prevSel < static_cast<int>(keysCopy.size())) {
            SendMessageA(hList, LB_SETCURSEL, prevSel, 0);
        }
    }
}

static LRESULT CALLBACK camKeysPanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            if (!g_uiFont) {
                g_uiFont = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
            }
            auto mk = [&](const char* cls, const char* txt, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                         x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                if (c && g_uiFont) SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                return c;
            };

            mk("STATIC", "Frame: 0  |  Keys: 0  |  Path: OFF", 0, 10, 8, 300, 18, kCtlLblStatus);
            mk("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 10, 30, 300, 145, kCtlListKeys);
            mk("BUTTON", "+ Set Key (Shift+K)", BS_PUSHBUTTON, 10, 182, 146, 26, kCtlBtnSet);
            mk("BUTTON", "- Delete Key", BS_PUSHBUTTON, 164, 182, 146, 26, kCtlBtnDel);
            mk("BUTTON", "Path: OFF (Shift+P)", BS_PUSHBUTTON, 10, 214, 146, 26, kCtlBtnToggle);
            HWND hCombo = mk("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 164, 215, 146, 90, kCtlComboMode);
            if (hCombo) {
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Smooth (Spline)"));
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Linear"));
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Cut (Step)"));
                SendMessageA(hCombo, CB_SETCURSEL, static_cast<WPARAM>(g_defaultMode), 0);
            }
            mk("BUTTON", "Save...", BS_PUSHBUTTON, 10, 246, 70, 24, kCtlBtnSave);
            mk("BUTTON", "Load...", BS_PUSHBUTTON, 86, 246, 70, 24, kCtlBtnLoad);
            mk("BUTTON", "Reset FOV", BS_PUSHBUTTON, 162, 246, 72, 24, kCtlBtnResetFov);
            mk("BUTTON", "Clear", BS_PUSHBUTTON, 240, 246, 70, 24, kCtlBtnClear);

            SetTimer(hwnd, kTimerId, 120, nullptr);
            return 0;
        }
        case WM_TIMER: {
            if (wParam == kTimerId) {
                int f = sehGetCurrentFrame();
                float curFov = getActiveLiveFovYDeg();
                if (f != g_lastUiFrame || fabsf(curFov - g_lastUiFov) > 0.1f) {
                    g_lastUiFrame = f;
                    g_lastUiFov = curFov;
                    HWND hStatus = GetDlgItem(hwnd, kCtlLblStatus);
                    if (hStatus) {
                        AcquireSRWLockShared(&g_camLock);
                        size_t cnt = g_track.size();
                        bool playOn = g_playbackEnabled;
                        ReleaseSRWLockShared(&g_camLock);
                        char sbuf[128];
                        snprintf(sbuf, sizeof(sbuf), "Frame: %d | Keys: %zu | FOV: %.0f | Path: %s",
                                 f, cnt, curFov, playOn ? "ON" : "OFF");
                        SetWindowTextA(hStatus, sbuf);
                    }
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == kCtlBtnSet) {
                actionSetKeyframeAtCurrentFrame();
                return 0;
            }
            if (id == kCtlBtnDel) {
                HWND hList = GetDlgItem(hwnd, kCtlListKeys);
                int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                int targetFrame = (sel != LB_ERR)
                    ? static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, sel, 0))
                    : sehGetCurrentFrame();
                AcquireSRWLockExclusive(&g_camLock);
                g_track.deleteKeyframe(targetFrame);
                if (g_track.empty()) g_playbackEnabled = false;
                ReleaseSRWLockExclusive(&g_camLock);
                refreshPanelUi();
                forceViewportRepaint();
                return 0;
            }
            if (id == kCtlBtnClear) {
                AcquireSRWLockExclusive(&g_camLock);
                g_track.clear();
                g_playbackEnabled = false;
                ReleaseSRWLockExclusive(&g_camLock);
                refreshPanelUi();
                forceViewportRepaint();
                return 0;
            }
            if (id == kCtlBtnToggle) {
                actionTogglePlayback();
                return 0;
            }
            if (id == kCtlComboMode && code == CBN_SELCHANGE) {
                HWND hCombo = GetDlgItem(hwnd, kCtlComboMode);
                int selMode = hCombo ? static_cast<int>(SendMessageA(hCombo, CB_GETCURSEL, 0, 0)) : 0;
                if (selMode >= 0 && selMode <= 2) {
                    g_defaultMode = static_cast<CamInterpMode>(selMode);
                    HWND hList = GetDlgItem(hwnd, kCtlListKeys);
                    int selKey = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                    if (selKey != LB_ERR) {
                        int kfFrame = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, selKey, 0));
                        AcquireSRWLockExclusive(&g_camLock);
                        g_track.setKeyframeMode(kfFrame, g_defaultMode);
                        ReleaseSRWLockExclusive(&g_camLock);
                        refreshPanelUi();
                        forceViewportRepaint();
                    }
                }
                return 0;
            }
            if (id == kCtlListKeys && code == LBN_DBLCLK) {
                HWND hList = GetDlgItem(hwnd, kCtlListKeys);
                int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                if (sel != LB_ERR) {
                    int targetFrame = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, sel, 0));
                    sehSeekToFrame(targetFrame);
                    forceViewportRepaint();
                }
                return 0;
            }
            if (id == kCtlBtnSave) {
                actionSaveKeysDialog(hwnd);
                return 0;
            }
            if (id == kCtlBtnLoad) {
                actionLoadKeysDialog(hwnd);
                return 0;
            }
            if (id == kCtlBtnResetFov) {
                resetManualFov();
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimerId);
            g_panelHwnd = nullptr;
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void showOrFocusCamKeysPanel(HWND owner) {
    if (g_panelHwnd && IsWindow(g_panelHwnd)) {
        ShowWindow(g_panelHwnd, SW_SHOW);
        SetForegroundWindow(g_panelHwnd);
        refreshPanelUi();
        return;
    }
    static bool s_registered = false;
    if (!s_registered) {
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = &camKeysPanelProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = "ReEndoCamKeysPanel";
        RegisterClassA(&wc);
        s_registered = true;
    }

    RECT rc = { 120, 120, 440, 400 };
    if (owner && IsWindow(owner)) {
        RECT orc = {};
        GetWindowRect(owner, &orc);
        rc.left = orc.left + 40;
        rc.top  = orc.top + 80;
    }
    g_panelHwnd = CreateWindowExA(
        WS_EX_TOOLWINDOW,
        "ReEndoCamKeysPanel",
        "Camera Keyframes",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        rc.left, rc.top, 336, 312,
        owner, nullptr, GetModuleHandleA(nullptr), nullptr);
    refreshPanelUi();
}

// ---- Menu Injection & Hotkey Handling ----
static HMENU findSubmenuContainingId(HMENU hMenu, UINT targetId, int* outPos) {
    if (!hMenu) return nullptr;
    int count = GetMenuItemCount(hMenu);
    for (int i = 0; i < count; ++i) {
        if (GetMenuItemID(hMenu, i) == targetId) {
            if (outPos) *outPos = i;
            return hMenu;
        }
        HMENU sub = GetSubMenu(hMenu, i);
        if (sub) {
            HMENU found = findSubmenuContainingId(sub, targetId, outPos);
            if (found) return found;
        }
    }
    return nullptr;
}

static void injectCameraMenuItems(HWND hWnd, HMENU hMainMenu) {
    if (!hMainMenu) return;
    int saveVpPos = -1;
    HMENU viewMenu = findSubmenuContainingId(hMainMenu, kCmdSaveViewport, &saveVpPos);
    if (!viewMenu || saveVpPos < 0) return;

    if (GetMenuState(viewMenu, kCmdCamKeysWindow, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        UINT pos = static_cast<UINT>(saveVpPos + 1);
        InsertMenuA(viewMenu, pos++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        InsertMenuA(viewMenu, pos++, MF_BYPOSITION | MF_STRING, kCmdCamKeysWindow, "Camera &Keyframes...");
        InsertMenuA(viewMenu, pos++, MF_BYPOSITION | MF_STRING, kCmdCamSetKey,     "Set Camera Keyframe\tShift+K");
        InsertMenuA(viewMenu, pos++, MF_BYPOSITION | MF_STRING, kCmdCamTogglePlay, "Toggle Camera Path\tShift+P");
        if (hWnd && IsWindow(hWnd)) DrawMenuBar(hWnd);
    }
}

static LRESULT CALLBACK mainFrameCamWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origMainWndProc;
    if (msg == WM_COMMAND) {
        UINT id = LOWORD(wParam);
        if (id == kCmdCamKeysWindow) { showOrFocusCamKeysPanel(hwnd); return 0; }
        if (id == kCmdCamSetKey)     { actionSetKeyframeAtCurrentFrame(); return 0; }
        if (id == kCmdCamTogglePlay) { actionTogglePlayback(); return 0; }
    } else if (msg == WM_MOUSEWHEEL && (GetKeyState(VK_CONTROL) & 0x8000)) {
        short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta != 0) {
            adjustManualFov((delta > 0) ? -2.0f : 2.0f);
            return 0;
        }
    } else if (msg == WM_KEYDOWN && (GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
        if (wParam == 'K') { actionSetKeyframeAtCurrentFrame(); return 0; }
        if (wParam == 'P') { actionTogglePlayback(); return 0; }
    }

    LRESULT lr = prev ? CallWindowProcA(prev, hwnd, msg, wParam, lParam)
                      : DefWindowProcA(hwnd, msg, wParam, lParam);

    if ((msg == WM_INITMENUPOPUP || msg == WM_INITMENU) && wParam != 0) {
        HMENU hPopup = reinterpret_cast<HMENU>(wParam);
        if (GetMenuState(hPopup, kCmdCamKeysWindow, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            MENUITEMINFOA mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_STATE;
            mii.fState = MFS_ENABLED;
            SetMenuItemInfoA(hPopup, kCmdCamKeysWindow, FALSE, &mii);
            SetMenuItemInfoA(hPopup, kCmdCamSetKey, FALSE, &mii);
            mii.fState = MFS_ENABLED | (g_playbackEnabled ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdCamTogglePlay, FALSE, &mii);
        }
    } else if (msg == WM_NCDESTROY && hwnd == g_mainHwnd) {
        if (prev) SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prev));
        g_origMainWndProc = nullptr;
        g_mainHwnd = nullptr;
    }
    return lr;
}

static void ensureSubclassed(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd) || g_mainHwnd == hWnd) return;
    WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC));
    if (!cur || cur == &mainFrameCamWndProc) return;
    g_origMainWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&mainFrameCamWndProc)));
    if (g_origMainWndProc) g_mainHwnd = hWnd;
}

static BOOL WINAPI hook_SetMenu(HWND hWnd, HMENU hMenu) {
    BOOL ok = g_origSetMenu ? g_origSetMenu(hWnd, hMenu) : SetMenu(hWnd, hMenu);
    if (ok && hWnd && hMenu) {
        ensureSubclassed(hWnd);
        injectCameraMenuItems(hWnd, hMenu);
    }
    return ok;
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_CAM_KEYS", nullptr, 0) > 0) return;

    auto* iatSlot = reinterpret_cast<FnSetMenu*>(kIatUser32SetMenu);
    if (iatSlot && *iatSlot) {
        DWORD oldProt = 0;
        if (VirtualProtect(iatSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            g_origSetMenu = *iatSlot;
            *iatSlot = &hook_SetMenu;
            DWORD dummy = 0;
            VirtualProtect(iatSlot, sizeof(void*), oldProt, &dummy);
            g_stats.active = true;
        }
    }

    void* frame = *reinterpret_cast<void* const*>(kPtrMainFrame);
    if (frame) {
        HWND hWnd = *reinterpret_cast<HWND const*>(reinterpret_cast<const uint8_t*>(frame) + 0x20);
        if (hWnd && IsWindow(hWnd)) {
            ensureSubclassed(hWnd);
            HMENU hMenu = GetMenu(hWnd);
            if (hMenu) injectCameraMenuItems(hWnd, hMenu);
            g_stats.active = true;
        }
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "camKeysActive=%d keysSet=%ld framesOver=%ld",
             g_stats.active ? 1 : 0,
             g_stats.keysSet,
             g_stats.framesOverridden);
}

#endif // !REENDO_CAM_KEYS_CORE_ONLY

} // namespace EndorphinCamKeys
