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

    static float dot(const Quat& a, const Quat& b) {
        return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    }

    Quat conjugate() const { return { w, -x, -y, -z }; }

    static Quat mul(const Quat& a, const Quat& b) {
        return {
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
        };
    }

    static Vec3 logVec(Quat q) {
        q = q.normalized();
        if (q.w < 0.0f) { q.w = -q.w; q.x = -q.x; q.y = -q.y; q.z = -q.z; }
        float vLen = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
        if (vLen < 1e-6f) return { 0.0f, 0.0f, 0.0f };
        float theta = atan2f(vLen, q.w);
        float s = theta / vLen;
        return { q.x * s, q.y * s, q.z * s };
    }

    static Quat expVec(const Vec3& v) {
        float theta = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (theta < 1e-6f) return Quat::identity();
        float s = sinf(theta) / theta;
        return Quat{ cosf(theta), v.x * s, v.y * s, v.z * s }.normalized();
    }

    static Quat squad(const Quat& q1, const Quat& q2, const Quat& s1, const Quat& s2, float u) {
        Quat sl1 = slerp(q1, q2, u);
        Quat sl2 = slerp(s1, s2, u);
        return slerp(sl1, sl2, 2.0f * u * (1.0f - u));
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

// Build a camera-to-world quaternion looking from `eye` toward `target` (OpenGL -Z forward, +Y up)
static inline Quat composeLookAtQuat(const Vec3& eye, const Vec3& target) {
    Vec3 f = target - eye;
    float fLen = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z);
    if (fLen < 1e-5f) return { 1, 0, 0, 0 };
    f = f * (1.0f / fLen);

    Vec3 z = { -f.x, -f.y, -f.z };
    Vec3 worldUp = (fabsf(f.y) > 0.99f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 0.0f, 1.0f, 0.0f };
    Vec3 x = {
        worldUp.y * z.z - worldUp.z * z.y,
        worldUp.z * z.x - worldUp.x * z.z,
        worldUp.x * z.y - worldUp.y * z.x
    };
    float xLen = sqrtf(x.x * x.x + x.y * x.y + x.z * x.z);
    if (xLen < 1e-5f) x = { 1, 0, 0 };
    else x = x * (1.0f / xLen);

    Vec3 y = {
        z.y * x.z - z.z * x.y,
        z.z * x.x - z.x * x.z,
        z.x * x.y - z.y * x.x
    };

    float V[16] = {
        x.x, y.x, z.x, 0.0f,
        x.y, y.y, z.y, 0.0f,
        x.z, y.z, z.z, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    Vec3 dummyPos;
    Quat q;
    decomposeViewMatrix(V, dummyPos, q);
    return q.normalized();
}

struct CameraShakeKey {
    int   frame     = 0;
    float intensity = 0.22f; // world meters (0.09=Light, 0.22=Medium, 0.45=Heavy)
    int   duration  = 22;    // frames
};

class CameraKeyframeTrack {
public:
    void clear() { m_keys.clear(); m_shakes.clear(); }
    void clearShakes() { m_shakes.clear(); }
    bool empty() const { return m_keys.empty(); }
    size_t size() const { return m_keys.size(); }
    const std::vector<CameraKeyframe>& keys() const { return m_keys; }
    const std::vector<CameraShakeKey>& shakes() const { return m_shakes; }

    void setShake(const CameraShakeKey& sk) {
        CameraShakeKey k = sk;
        if (k.intensity < 0.01f) k.intensity = 0.01f;
        if (k.intensity > 3.0f)  k.intensity = 3.0f;
        if (k.duration < 2)      k.duration  = 2;
        if (k.duration > 300)    k.duration  = 300;
        for (auto& ex : m_shakes) {
            if (ex.frame == k.frame) { ex = k; return; }
        }
        m_shakes.push_back(k);
        std::sort(m_shakes.begin(), m_shakes.end(), [](const CameraShakeKey& a, const CameraShakeKey& b) {
            return a.frame < b.frame;
        });
    }

    bool deleteShake(int frame) {
        for (auto it = m_shakes.begin(); it != m_shakes.end(); ++it) {
            if (it->frame == frame) { m_shakes.erase(it); return true; }
        }
        return false;
    }

    bool evaluateShake(float frame, Vec3& outLocalPos, Vec3& outLocalRotRad) const {
        outLocalPos = { 0.0f, 0.0f, 0.0f };
        outLocalRotRad = { 0.0f, 0.0f, 0.0f };
        bool active = false;
        for (const auto& k : m_shakes) {
            float df = frame - static_cast<float>(k.frame);
            if (df < 0.0f || df >= static_cast<float>(k.duration)) continue;
            active = true;
            float t = df / static_cast<float>(k.duration);
            float env = (1.0f - t) * (1.0f - t) * expf(-2.1f * t);
            float seed = static_cast<float>(k.frame) * 1.37f;
            float p = df * 1.85f + seed;
            float nx = sinf(p * 1.13f) * 0.65f + sinf(p * 2.71f + 1.3f) * 0.35f;
            float ny = cosf(p * 1.41f + 0.7f) * 0.65f + sinf(p * 3.17f + 2.1f) * 0.35f;
            float nz = sinf(p * 0.89f + 2.4f) * 0.50f;
            float nr = sinf(p * 1.63f + 0.4f) * 0.70f + cosf(p * 2.93f) * 0.30f;

            float amp = k.intensity * env;
            outLocalPos.x += nx * amp;
            outLocalPos.y += ny * amp * 1.15f;
            outLocalPos.z += nz * amp * 0.35f;
            outLocalRotRad.x += ny * amp * 0.08f;
            outLocalRotRad.y += nx * amp * 0.06f;
            outLocalRotRad.z += nr * amp * 0.14f;
        }
        return active;
    }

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

        // Smooth: Time-aware C1 Hermite spline for position & FOV + SQUAD cubic spline for rotation.
        // Zero velocity at start/end/holds (silky ease-in/out into the final angle) and continuous
        // motion through interior keyframes with zero whip or stop-start hitching.
        auto computePosTangent = [&](size_t idx) -> Vec3 {
            if (idx == 0 || idx + 1 >= m_keys.size()) return { 0.0f, 0.0f, 0.0f };
            const CameraKeyframe& kp = m_keys[idx - 1];
            const CameraKeyframe& kc = m_keys[idx];
            const CameraKeyframe& kn = m_keys[idx + 1];
            if (kp.mode == CamInterpMode::Step || kc.mode == CamInterpMode::Step) {
                return { 0.0f, 0.0f, 0.0f };
            }
            float dt0 = static_cast<float>(kc.frame - kp.frame);
            float dt1 = static_cast<float>(kn.frame - kc.frame);
            if (dt0 < 1e-4f || dt1 < 1e-4f) return { 0.0f, 0.0f, 0.0f };
            Vec3 v0 = (kc.pos - kp.pos) * (1.0f / dt0);
            Vec3 v1 = (kn.pos - kc.pos) * (1.0f / dt1);
            float l0 = sqrtf(v0.x * v0.x + v0.y * v0.y + v0.z * v0.z);
            float l1 = sqrtf(v1.x * v1.x + v1.y * v1.y + v1.z * v1.z);
            if (l0 < 1e-5f || l1 < 1e-5f) return { 0.0f, 0.0f, 0.0f };
            float wSum = dt0 + dt1;
            return (v0 * dt1 + v1 * dt0) * (1.0f / wSum);
        };

        auto computeFovTangent = [&](size_t idx) -> float {
            if (idx == 0 || idx + 1 >= m_keys.size()) return 0.0f;
            const CameraKeyframe& kp = m_keys[idx - 1];
            const CameraKeyframe& kc = m_keys[idx];
            const CameraKeyframe& kn = m_keys[idx + 1];
            if (kp.mode == CamInterpMode::Step || kc.mode == CamInterpMode::Step) return 0.0f;
            float dt0 = static_cast<float>(kc.frame - kp.frame);
            float dt1 = static_cast<float>(kn.frame - kc.frame);
            if (dt0 < 1e-4f || dt1 < 1e-4f) return 0.0f;
            float v0 = (kc.fovYDeg - kp.fovYDeg) / dt0;
            float v1 = (kn.fovYDeg - kc.fovYDeg) / dt1;
            if (v0 * v1 <= 0.0f) return 0.0f;
            return (v0 * dt1 + v1 * dt0) / (dt0 + dt1);
        };

        auto alignQuat = [](const Quat& ref, Quat q) -> Quat {
            q = q.normalized();
            if (Quat::dot(ref, q) < 0.0f) {
                q.w = -q.w; q.x = -q.x; q.y = -q.y; q.z = -q.z;
            }
            return q;
        };

        auto computeSquadCtrl = [&](size_t idx, const Quat& qAligned) -> Quat {
            if (idx == 0 || idx + 1 >= m_keys.size()) return qAligned;
            const CameraKeyframe& kp = m_keys[idx - 1];
            const CameraKeyframe& kc = m_keys[idx];
            const CameraKeyframe& kn = m_keys[idx + 1];
            if (kp.mode == CamInterpMode::Step || kc.mode == CamInterpMode::Step) return qAligned;
            float dt0 = static_cast<float>(kc.frame - kp.frame);
            float dt1 = static_cast<float>(kn.frame - kc.frame);
            if (dt0 < 1e-4f || dt1 < 1e-4f) return qAligned;
            Quat qp = alignQuat(qAligned, kp.rot);
            Quat qn = alignQuat(qAligned, kn.rot);
            Quat qInv = qAligned.conjugate();
            Vec3 lp = Quat::logVec(Quat::mul(qInv, qp));
            Vec3 ln = Quat::logVec(Quat::mul(qInv, qn));
            float lenP = sqrtf(lp.x * lp.x + lp.y * lp.y + lp.z * lp.z);
            float lenN = sqrtf(ln.x * ln.x + ln.y * ln.y + ln.z * ln.z);
            if (lenP < 1e-5f || lenN < 1e-5f) return qAligned;
            float sP = (2.0f * dt1) / (dt0 + dt1);
            float sN = (2.0f * dt0) / (dt0 + dt1);
            Vec3 arg = (lp * sP + ln * sN) * (-0.25f);
            return Quat::mul(qAligned, Quat::expVec(arg)).normalized();
        };

        float u2 = u * u;
        float u3 = u2 * u;
        float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
        float h10 = u3 - 2.0f * u2 + u;
        float h01 = -2.0f * u3 + 3.0f * u2;
        float h11 = u3 - u2;

        Vec3 m1 = computePosTangent(i)     * span;
        Vec3 m2 = computePosTangent(i + 1) * span;
        outPos = k1.pos * h00 + m1 * h10 + k2.pos * h01 + m2 * h11;

        float fm1 = computeFovTangent(i)     * span;
        float fm2 = computeFovTangent(i + 1) * span;
        outFovYDeg = k1.fovYDeg * h00 + fm1 * h10 + k2.fovYDeg * h01 + fm2 * h11;
        if (outFovYDeg < 5.0f)   outFovYDeg = 5.0f;
        if (outFovYDeg > 160.0f) outFovYDeg = 160.0f;

        Quat q1 = k1.rot.normalized();
        Quat q2 = alignQuat(q1, k2.rot);
        Quat s1 = computeSquadCtrl(i, q1);
        Quat s2 = computeSquadCtrl(i + 1, q2);
        outRot = Quat::squad(q1, q2, s1, s2, u);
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
        for (const auto& sk : m_shakes) {
            fprintf(fp, "SHAKE %d %.4f %d\n", sk.frame, sk.intensity, sk.duration);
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
            if (strncmp(line, "SHAKE ", 6) == 0) {
                CameraShakeKey sk;
                if (sscanf_s(line + 6, "%d %f %d", &sk.frame, &sk.intensity, &sk.duration) == 3) {
                    setShake(sk);
                }
                continue;
            }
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
        return !m_keys.empty() || !m_shakes.empty();
    }

private:
    std::vector<CameraKeyframe> m_keys;
    std::vector<CameraShakeKey> m_shakes;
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
static float g_manualRollDeg   = 0.0f; // Camera roll (Dutch angle) in degrees, [-180, 180]

// Endorphin 2.7.1.7332 addresses (verified in Ghidra)
static constexpr uintptr_t kIatUser32SetMenu  = 0x009256F4;
static constexpr uintptr_t kPtrMainFrame      = 0x00ACDB40;
static constexpr uintptr_t kPtrVmcsSingleton  = 0x00AD7CD8;
static constexpr uintptr_t kAddrGetPersistMgr  = 0x00468660; // __thiscall void*(VMCSEngine*)
static constexpr uintptr_t kAddrGetViewportMgr = 0x0046F7F0; // __cdecl void*()
static constexpr uintptr_t kAddrSeekFrame      = 0x004F4810; // __thiscall void(persistMgr*, int frame) [RET 4]

// Custom Win32 command IDs (unused by Endorphin)
static constexpr UINT kCmdCamKeysWindow    = 0x8F50;
static constexpr UINT kCmdCamSetKey        = 0x8F51;
static constexpr UINT kCmdCamTogglePlay    = 0x8F52;
static constexpr UINT kCmdCamToggleFreeCam = 0x8F53;
static constexpr UINT kCmdToggleSsao       = 0x8F54;
static constexpr UINT kCmdCamDropShake     = 0x8F56;
static constexpr UINT kCmdCamToggleTrack   = 0x8F57;
static constexpr UINT kCmdBatchRenderQueue = 0x8F5B;
static constexpr UINT kCmdToggleShadows    = 0x8F5C;
static constexpr UINT kCmdShadowSettings   = 0x8F5D;
static constexpr UINT kCmdResetEnvXform    = 0x8F5E;
static constexpr UINT kCmdShatterTool      = 0x8F5F;
static constexpr UINT kCmdSaveViewport     = 0x812E; // View -> Save Viewport...

// Floating panel child control IDs
static constexpr int kCtlListKeys    = 101;
static constexpr int kCtlBtnSet      = 102;
static constexpr int kCtlBtnDel      = 103;
static constexpr int kCtlBtnClear    = 104;
static constexpr int kCtlBtnToggle   = 105;
static constexpr int kCtlComboMode   = 106;
static constexpr int kCtlBtnSave     = 107;
static constexpr int kCtlBtnLoad     = 108;
static constexpr int kCtlLblStatus   = 109;
static constexpr int kCtlBtnResetFov  = 110;
static constexpr int kCtlBtnResetRoll = 117;
static constexpr int kCtlBtnFreeCam   = 111;
static constexpr int kCtlBtnAddShake = 112;
static constexpr int kCtlComboShake  = 113;
static constexpr int kCtlBtnTrack    = 114;
static constexpr int kCtlComboTrack  = 115;
static constexpr int kCtlBtnDelShake = 116;
static constexpr int kItemDataShakeBit = 0x40000000;
static constexpr UINT_PTR kTimerId        = 1;
static constexpr UINT_PTR kFreeCamTimerId = 2;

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
static float     g_lastUiRoll      = -9999.0f;

// Free Cam (WASD + Mouse Look) state
static bool          g_freeCamEnabled      = false;
static bool          g_freeCamRmbLook      = false;
static float         g_freeCamSpeed        = 6.0f;  // meters per second
static LARGE_INTEGER g_freeCamQpcFreq      = {};
static LARGE_INTEGER g_freeCamLastQpc      = {};
static float         g_freeCamVel[3]       = { 0.0f, 0.0f, 0.0f };
static float         g_freeCamLookPendX    = 0.0f;
static float         g_freeCamLookPendY    = 0.0f;
static bool          g_freeCamHiResTimer   = false;
static HHOOK         g_freeCamGetMsgHook   = nullptr;

static void setFreeCamHighResTimer(bool enable) {
    if (enable == g_freeCamHiResTimer) return;
    HMODULE hWinmm = GetModuleHandleA("winmm.dll");
    if (!hWinmm) hWinmm = LoadLibraryA("winmm.dll");
    if (!hWinmm) return;
    typedef UINT (WINAPI *FnTimePeriod)(UINT);
    auto fn = reinterpret_cast<FnTimePeriod>(
        GetProcAddress(hWinmm, enable ? "timeBeginPeriod" : "timeEndPeriod"));
    if (fn) {
        fn(1);
        g_freeCamHiResTimer = enable;
    }
}

static void resetFreeCamMotionState() {
    g_freeCamVel[0] = g_freeCamVel[1] = g_freeCamVel[2] = 0.0f;
    g_freeCamLookPendX = 0.0f;
    g_freeCamLookPendY = 0.0f;
    QueryPerformanceFrequency(&g_freeCamQpcFreq);
    QueryPerformanceCounter(&g_freeCamLastQpc);
}

// Forward declarations for Free Cam / keyframe / shake / tracking actions
static void actionSetKeyframeAtCurrentFrame();
static void actionTogglePlayback();
static void actionToggleFreeCam();
static void actionDropImpactShake();
static void actionToggleSmoothTracking();

// Impact Shake preset (0=Light, 1=Medium, 2=Heavy) & Smooth Camera Tracking state
static int         g_shakePresetIdx    = 1; // Medium default
static bool        g_trackActive       = false;
static void*       g_trackTargetNode   = nullptr;
static std::string g_trackTargetName;
static int         g_trackSmoothIdx    = 1; // 0=Tight, 1=Smooth, 2=Cinematic
static bool        g_trackHasSmoothPos = false;
static Vec3        g_trackSmoothedPos  = { 0, 0, 0 };
static int         g_trackLastFrame    = -999999;

static constexpr uintptr_t kPtrCamFrameTime    = 0x00B40640;
static constexpr uintptr_t kAddrCamGetSelList  = 0x00469170;
static constexpr uintptr_t kAddrCamIsSelEmpty  = 0x004AEC60;
static constexpr uintptr_t kAddrCamRtDynCast   = 0x006A6E9E;
static constexpr uintptr_t kRttiCamPropSrc     = 0x00A2E2D8;
static constexpr uintptr_t kRttiCamObjNode     = 0x00A2E2BC;
static constexpr uintptr_t kRttiCamCharData    = 0x00A2FB54;
static constexpr uintptr_t kVtblCamMetaBody    = 0x00962F64;

typedef const float* (__fastcall *FnCamGetWorldTM)(void* spatial, void* edx, uint32_t frameArg);
typedef const uint8_t* (__fastcall *FnCamSelList)(void* vmcs, void* edx);
typedef uint8_t (__fastcall *FnCamIsSelEmpty)(void* selMgr, void* edx);
typedef void* (__cdecl *FnCamDynCast)(void* p, int vfDelta, void* src, void* dst, int isRef);
typedef const void* (__fastcall *FnCamGetNameStr)(void* obj, void* edx);
typedef const char* (__fastcall *FnCamMsvc8CStr)(const void* s, void* edx);

static void* sehFindDynamicMetaBodyInSubtree(void* node, int depth) {
    if (!node || depth > 12) return nullptr;
    __try {
        if (*reinterpret_cast<const uintptr_t*>(node) == kVtblCamMetaBody) {
            return node;
        }
        uint8_t* p = reinterpret_cast<uint8_t*>(node);
        void* const* cBeg = *reinterpret_cast<void* const* const*>(p + 0x80);
        void* const* cEnd = *reinterpret_cast<void* const* const*>(p + 0x84);
        if (cBeg && cEnd && cEnd > cBeg) {
            size_t n = static_cast<size_t>(cEnd - cBeg);
            if (n > 256) n = 256;
            for (size_t i = 0; i < n; ++i) {
                void* found = sehFindDynamicMetaBodyInSubtree(cBeg[i], depth + 1);
                if (found) return found;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

static bool sehGetSelectedTrackTarget(void*& outNode, char* outName, size_t nameCap) {
    outNode = nullptr;
    if (outName && nameCap > 0) outName[0] = '\0';
    __try {
        void* vmcs = *reinterpret_cast<void* const*>(kPtrVmcsSingleton);
        if (!vmcs) return false;
        void* selMgr = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(vmcs) + 0x2C);
        if (!selMgr || reinterpret_cast<FnCamIsSelEmpty>(kAddrCamIsSelEmpty)(selMgr, nullptr) != 0) return false;

        const uint8_t* vec = reinterpret_cast<FnCamSelList>(kAddrCamGetSelList)(vmcs, nullptr);
        if (!vec) return false;
        void* const* sBegin = *reinterpret_cast<void* const* const*>(vec + 4);
        void* const* sEnd   = *reinterpret_cast<void* const* const*>(vec + 8);
        if (!sBegin || sEnd <= sBegin) return false;

        auto dynCast = reinterpret_cast<FnCamDynCast>(kAddrCamRtDynCast);
        void* item = *sBegin;
        if (!item) return false;

        void* charNode = dynCast(item, 0, reinterpret_cast<void*>(kRttiCamPropSrc),
                                 reinterpret_cast<void*>(kRttiCamCharData), 0);
        void* target = nullptr;
        if (charNode) {
            target = sehFindDynamicMetaBodyInSubtree(charNode, 0);
            if (!target) target = charNode;
        } else {
            target = dynCast(item, 0, reinterpret_cast<void*>(kRttiCamPropSrc),
                             reinterpret_cast<void*>(kRttiCamObjNode), 0);
        }
        if (!target) return false;

        outNode = target;
        void* nameOwner = charNode ? charNode : target;
        void** vtbl = *reinterpret_cast<void***>(nameOwner);
        auto fnCStr = *reinterpret_cast<FnCamMsvc8CStr const*>(0x00924FF0);
        if (vtbl && vtbl[0x24 / 4] && fnCStr) {
            const void* ns = reinterpret_cast<FnCamGetNameStr>(vtbl[0x24 / 4])(nameOwner, nullptr);
            const char* c = ns ? fnCStr(ns, nullptr) : nullptr;
            if (c && c[0] && outName && nameCap > 0) {
                strncpy_s(outName, nameCap, c, _TRUNCATE);
            }
        }
        if (outName && nameCap > 0 && outName[0] == '\0') {
            strncpy_s(outName, nameCap, "Target", _TRUNCATE);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehReadNodeWorldPos(void* objNode, Vec3& outPos) {
    if (!objNode) return false;
    __try {
        uint8_t* base = reinterpret_cast<uint8_t*>(objNode);
        void* spatial = base + 4;
        void** spVtbl = *reinterpret_cast<void***>(spatial);
        if (!spVtbl || !spVtbl[2]) return false;
        uint32_t frameArg = *reinterpret_cast<const uint32_t*>(kPtrCamFrameTime);
        const float* tm = reinterpret_cast<FnCamGetWorldTM>(spVtbl[2])(spatial, nullptr, frameArg);
        if (!tm) return false;
        outPos = { tm[12], tm[13], tm[14] };
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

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

static inline bool getManualRollOverride(float& outRollDeg) {
    AcquireSRWLockShared(&g_camLock);
    outRollDeg = g_manualRollDeg;
    bool active = (fabsf(g_manualRollDeg) > 1e-3f);
    ReleaseSRWLockShared(&g_camLock);
    return active;
}

static inline float getActiveLiveRollDeg() {
    AcquireSRWLockShared(&g_camLock);
    float r = g_manualRollDeg;
    ReleaseSRWLockShared(&g_camLock);
    return r;
}

// Left-multiply OpenGL column-major view matrix by Rz(+rollDeg) around camera forward axis (-Z)
static inline void applyRollToViewMatrix(float v[16], float rollDeg) {
    if (fabsf(rollDeg) < 1e-4f) return;
    float a = rollDeg * 0.0174532925f;
    float c = cosf(a);
    float s = sinf(a);
    for (int col = 0; col < 4; ++col) {
        float vx = v[col * 4 + 0];
        float vy = v[col * 4 + 1];
        v[col * 4 + 0] = c * vx - s * vy;
        v[col * 4 + 1] = s * vx + c * vy;
    }
}

static inline float extractRollDegFromQuat(const Quat& camRot) {
    float V[16];
    composeViewMatrix({ 0.0f, 0.0f, 0.0f }, camRot, V);
    Vec3 rx = { V[0], V[4], V[8] };
    Vec3 f  = { -V[2], -V[6], -V[10] };
    if (fabsf(f.y) > 0.995f) return 0.0f;
    // Level right = normalize(cross(f, (0, 1, 0))) = normalize((-f.z, 0, f.x))
    Vec3 r0 = { -f.z, 0.0f, f.x };
    float r0Len = sqrtf(r0.x * r0.x + r0.z * r0.z);
    if (r0Len < 1e-5f) return 0.0f;
    r0.x /= r0Len; r0.z /= r0Len;
    // Level up = cross(r0, f)
    Vec3 u0 = {
        r0.y * f.z - r0.z * f.y,
        r0.z * f.x - r0.x * f.z,
        r0.x * f.y - r0.y * f.x
    };
    float dotR = rx.x * r0.x + rx.y * r0.y + rx.z * r0.z;
    float dotU = rx.x * u0.x + rx.y * u0.y + rx.z * u0.z;
    return atan2f(-dotU, dotR) * 57.2957795f;
}

static inline float wrapRollDeg(float deg) {
    while (deg >  180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    if (fabsf(deg) < 0.05f) deg = 0.0f;
    return deg;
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

static void adjustManualRoll(float deltaDeg) {
    AcquireSRWLockExclusive(&g_camLock);
    g_manualRollDeg = wrapRollDeg(g_manualRollDeg + deltaDeg);
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static void resetManualRoll() {
    AcquireSRWLockExclusive(&g_camLock);
    g_manualRollDeg = 0.0f;
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static bool      g_freeLookActive  = false;
static bool      g_rollDragActive  = false;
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

static bool sehApplyFreeLookDelta(float dx, float dy) {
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
        *pYaw   -= dx * kSens;
        *pPitch -= dy * kSens;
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

static bool sehStepFreeCam(float inputFwd, float inputRgt, float inputUp,
                           float targetSpeed, float lookDx, float lookDy, float dt) {
    __try {
        void* cam = sehGetActiveViewportCamera();
        if (!cam) return false;
        auto* base = reinterpret_cast<uint8_t*>(cam);
        void** vtbl = *reinterpret_cast<void***>(cam);
        if (!vtbl || !vtbl[0x44 / 4]) return false;

        if (vtbl[0x40 / 4]) {
            int camType = reinterpret_cast<FnThisRetInt>(vtbl[0x40 / 4])(cam, nullptr);
            uint8_t* lockFlagPtr = *reinterpret_cast<uint8_t**>(base + 0x28);
            if (camType == 1 && lockFlagPtr && *lockFlagPtr != 0) return false;
        }

        auto fnUpdateCam = reinterpret_cast<void (__fastcall *)(void*, void*)>(vtbl[0x44 / 4]);
        float* pPitch  = reinterpret_cast<float*>(base + 0x68);
        float* pYaw    = reinterpret_cast<float*>(base + 0x6C);
        float* pLookat = reinterpret_cast<float*>(base + 0x80);
        float* pOffset = reinterpret_cast<float*>(base + 0xD8);
        float* pEye    = reinterpret_cast<float*>(base + 0xE8);

        bool changed = false;

        // 1. Apply smoothed mouse look delta first (pivoting around pinned eye)
        if (fabsf(lookDx) > 1e-4f || fabsf(lookDy) > 1e-4f) {
            float savedEye[3] = { pEye[0], pEye[1], pEye[2] };
            constexpr float kSens = 0.0045f;
            *pYaw   -= lookDx * kSens;
            *pPitch -= lookDy * kSens;
            if (*pPitch < -1.56f) *pPitch = -1.56f;
            if (*pPitch >  1.56f) *pPitch =  1.56f;
            fnUpdateCam(cam, nullptr);
            pLookat[0] = savedEye[0] + pOffset[0];
            pLookat[1] = savedEye[1] + pOffset[1];
            pLookat[2] = savedEye[2] + pOffset[2];
            changed = true;
        }

        // 2. Compute target world-space velocity from camera basis + WASD/QE input
        float targetVel[3] = { 0.0f, 0.0f, 0.0f };
        bool hasInput = (inputFwd != 0.0f || inputRgt != 0.0f || inputUp != 0.0f);
        if (hasInput) {
            float fx = pOffset[0], fy = pOffset[1], fz = pOffset[2];
            float fLen = sqrtf(fx * fx + fy * fy + fz * fz);
            if (fLen > 1e-6f) {
                fx /= fLen; fy /= fLen; fz /= fLen;
                bool zUp = false;
                uint8_t* yUpPtr = *reinterpret_cast<uint8_t**>(base + 0x24);
                if (yUpPtr && *yUpPtr == 0) zUp = true;

                float ux = 0.0f, uy = zUp ? 0.0f : 1.0f, uz = zUp ? 1.0f : 0.0f;
                float rx = fy * uz - fz * uy;
                float ry = fz * ux - fx * uz;
                float rz = fx * uy - fy * ux;
                float rLen = sqrtf(rx * rx + ry * ry + rz * rz);
                if (rLen > 1e-6f) { rx /= rLen; ry /= rLen; rz /= rLen; }
                else { rx = 1.0f; ry = 0.0f; rz = 0.0f; }

                targetVel[0] = (fx * inputFwd + rx * inputRgt + ux * inputUp) * targetSpeed;
                targetVel[1] = (fy * inputFwd + ry * inputRgt + uy * inputUp) * targetSpeed;
                targetVel[2] = (fz * inputFwd + rz * inputRgt + uz * inputUp) * targetSpeed;
            }
        }

        // 3. Frame-rate independent exponential smoothing (silky acceleration & coast-to-stop)
        float dampRate = hasInput ? 16.0f : 12.0f;
        float alpha = 1.0f - expf(-dampRate * dt);
        g_freeCamVel[0] += (targetVel[0] - g_freeCamVel[0]) * alpha;
        g_freeCamVel[1] += (targetVel[1] - g_freeCamVel[1]) * alpha;
        g_freeCamVel[2] += (targetVel[2] - g_freeCamVel[2]) * alpha;

        float velSq = g_freeCamVel[0] * g_freeCamVel[0] +
                      g_freeCamVel[1] * g_freeCamVel[1] +
                      g_freeCamVel[2] * g_freeCamVel[2];
        if (!hasInput && velSq < 1e-5f) {
            g_freeCamVel[0] = g_freeCamVel[1] = g_freeCamVel[2] = 0.0f;
        } else if (velSq > 1e-8f) {
            pLookat[0] += g_freeCamVel[0] * dt;
            pLookat[1] += g_freeCamVel[1] * dt;
            pLookat[2] += g_freeCamVel[2] * dt;
            changed = true;
        }

        if (changed) {
            fnUpdateCam(cam, nullptr);
        }
        return changed;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool isTextInputFocused() {
    HWND foc = GetFocus();
    if (!foc) return false;
    char cls[64] = {};
    if (GetClassNameA(foc, cls, static_cast<int>(sizeof(cls))) > 0) {
        if (_stricmp(cls, "Edit") == 0 || _stricmp(cls, "RichEdit20A") == 0 ||
            _stricmp(cls, "RichEdit20W") == 0 || _stricmp(cls, "RICHEDIT50W") == 0) {
            return true;
        }
    }
    return false;
}

static bool isEndorphinForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == GetCurrentProcessId();
}

static void tickFreeCamMovement() {
    if (!g_freeCamEnabled) return;

    if (g_freeCamQpcFreq.QuadPart == 0) {
        QueryPerformanceFrequency(&g_freeCamQpcFreq);
        QueryPerformanceCounter(&g_freeCamLastQpc);
        return;
    }
    LARGE_INTEGER now = {};
    QueryPerformanceCounter(&now);
    float dt = static_cast<float>(now.QuadPart - g_freeCamLastQpc.QuadPart) /
               static_cast<float>(g_freeCamQpcFreq.QuadPart);
    g_freeCamLastQpc = now;
    if (dt < 0.0005f) return;
    if (dt > 0.05f)   dt = 0.05f;

    if (!isEndorphinForeground() || isTextInputFocused()) {
        g_freeCamVel[0] = g_freeCamVel[1] = g_freeCamVel[2] = 0.0f;
        g_freeCamLookPendX = g_freeCamLookPendY = 0.0f;
        return;
    }

    bool ctrlOnly = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) &&
                    ((GetAsyncKeyState(VK_SHIFT)   & 0x8000) == 0);
    bool altDown  = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;

    float fwd = 0.0f, rgt = 0.0f, up = 0.0f, rollInput = 0.0f;
    bool resetRollKey = false;
    if (!ctrlOnly && !altDown) {
        if (GetAsyncKeyState('W') & 0x8000) fwd += 1.0f;
        if (GetAsyncKeyState('S') & 0x8000) fwd -= 1.0f;
        if (GetAsyncKeyState('D') & 0x8000) rgt += 1.0f;
        if (GetAsyncKeyState('A') & 0x8000) rgt -= 1.0f;
        if ((GetAsyncKeyState('E') & 0x8000) || (GetAsyncKeyState(VK_SPACE) & 0x8000)) up += 1.0f;
        if ((GetAsyncKeyState('Q') & 0x8000) || (GetAsyncKeyState('C') & 0x8000))       up -= 1.0f;
        if (GetAsyncKeyState('Z') & 0x8000) rollInput -= 1.0f;
        if (GetAsyncKeyState('X') & 0x8000) rollInput += 1.0f;
        if (GetAsyncKeyState('R') & 0x8000) resetRollKey = true;
    }

    float len = sqrtf(fwd * fwd + rgt * rgt + up * up);
    if (len > 1.0f) { fwd /= len; rgt /= len; up /= len; }

    float mult = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2.5f : 1.0f;
    float targetSpeed = g_freeCamSpeed * mult;

    bool rollChanged = false;
    if (resetRollKey) {
        AcquireSRWLockExclusive(&g_camLock);
        if (fabsf(g_manualRollDeg) > 1e-3f) { g_manualRollDeg = 0.0f; rollChanged = true; }
        ReleaseSRWLockExclusive(&g_camLock);
    } else if (rollInput != 0.0f) {
        float rollRate = 55.0f * ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2.0f : 1.0f);
        AcquireSRWLockExclusive(&g_camLock);
        g_manualRollDeg = wrapRollDeg(g_manualRollDeg + rollInput * rollRate * dt);
        ReleaseSRWLockExclusive(&g_camLock);
        rollChanged = true;
    }

    // Smoothly drain pending RMB mouse-look deltas in lockstep with WASD movement
    float lookStepX = 0.0f, lookStepY = 0.0f;
    if (fabsf(g_freeCamLookPendX) > 1e-3f || fabsf(g_freeCamLookPendY) > 1e-3f) {
        float lookAlpha = 1.0f - expf(-30.0f * dt);
        lookStepX = g_freeCamLookPendX * lookAlpha;
        lookStepY = g_freeCamLookPendY * lookAlpha;
        g_freeCamLookPendX -= lookStepX;
        g_freeCamLookPendY -= lookStepY;
        if (fabsf(g_freeCamLookPendX) < 1e-3f) g_freeCamLookPendX = 0.0f;
        if (fabsf(g_freeCamLookPendY) < 1e-3f) g_freeCamLookPendY = 0.0f;
    }

    bool hasVel = (g_freeCamVel[0] != 0.0f || g_freeCamVel[1] != 0.0f || g_freeCamVel[2] != 0.0f);
    if (fwd == 0.0f && rgt == 0.0f && up == 0.0f && !hasVel &&
        lookStepX == 0.0f && lookStepY == 0.0f) {
        if (rollChanged) {
            refreshPanelUi();
            forceViewportRepaint();
        }
        return;
    }

    bool moved = sehStepFreeCam(fwd, rgt, up, targetSpeed, lookStepX, lookStepY, dt);
    if (moved || rollChanged) {
        if (rollChanged) refreshPanelUi();
        forceViewportRepaint();
    }
}

static LRESULT CALLBACK freeCamGetMsgProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && wParam == PM_REMOVE && lParam != 0) {
        MSG* m = reinterpret_cast<MSG*>(lParam);
        if ((m->message == WM_KEYDOWN || m->message == WM_KEYUP || m->message == WM_CHAR) &&
            !isTextInputFocused()) {
            bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool ctrlDown  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool altDown   = (GetKeyState(VK_MENU) & 0x8000) != 0;

            if (m->message == WM_KEYDOWN && shiftDown && !ctrlDown && !altDown) {
                if (m->wParam == 'F') {
                    actionToggleFreeCam();
                    m->message = WM_NULL;
                    return CallNextHookEx(g_freeCamGetMsgHook, code, wParam, lParam);
                }
                if (m->wParam == 'K') {
                    actionSetKeyframeAtCurrentFrame();
                    m->message = WM_NULL;
                    return CallNextHookEx(g_freeCamGetMsgHook, code, wParam, lParam);
                }
                if (m->wParam == 'P') {
                    actionTogglePlayback();
                    m->message = WM_NULL;
                    return CallNextHookEx(g_freeCamGetMsgHook, code, wParam, lParam);
                }
            }

            if (g_freeCamEnabled && !ctrlDown && !altDown) {
                if (m->message == WM_KEYDOWN && m->wParam == VK_ESCAPE) {
                    actionToggleFreeCam();
                    m->message = WM_NULL;
                    return CallNextHookEx(g_freeCamGetMsgHook, code, wParam, lParam);
                }
                WPARAM vk = m->wParam;
                if (m->message == WM_CHAR) {
                    if (vk >= 'a' && vk <= 'z') vk = vk - 'a' + 'A';
                }
                if (vk == 'W' || vk == 'A' || vk == 'S' || vk == 'D' ||
                    vk == 'Q' || vk == 'E' || vk == 'C' || vk == 'Z' ||
                    vk == 'X' || vk == 'R' || vk == VK_SPACE) {
                    m->message = WM_NULL;
                }
            }
        }
    }
    return CallNextHookEx(g_freeCamGetMsgHook, code, wParam, lParam);
}

static LRESULT CALLBACK viewportFovWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origVpWndProc;
    if (msg == WM_TIMER && wParam == kFreeCamTimerId) {
        tickFreeCamMovement();
        return 0;
    } else if (msg == WM_RBUTTONDOWN &&
               (GetAsyncKeyState(VK_CAPITAL) & 0x8000) &&
               !(GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
               !(GetAsyncKeyState(VK_MENU) & 0x8000)) {
        if (sehGetActiveViewportCamera() != nullptr) {
            g_rollDragActive = true;
            g_freeLookActive = false;
            g_freeCamRmbLook = false;
            g_freeLookLastX  = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            g_freeLookLastY  = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            SetCapture(hwnd);
            return 0;
        }
    } else if (msg == WM_RBUTTONDOWN && g_freeCamEnabled &&
               !(GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
               !(GetAsyncKeyState(VK_MENU) & 0x8000)) {
        if (sehGetActiveViewportCamera() != nullptr) {
            g_freeCamRmbLook = true;
            g_freeLookActive = true;
            g_rollDragActive = false;
            g_freeLookLastX  = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            g_freeLookLastY  = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            SetFocus(hwnd);
            SetCapture(hwnd);
            return 0;
        }
    } else if (msg == WM_LBUTTONDOWN &&
        (GetAsyncKeyState(VK_CAPITAL) & 0x8000) &&
        !(GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
        !(GetAsyncKeyState(VK_MENU) & 0x8000)) {
        if (sehGetActiveViewportCamera() != nullptr) {
            g_freeCamRmbLook = false;
            g_freeLookActive = true;
            g_rollDragActive = false;
            g_freeLookLastX  = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            g_freeLookLastY  = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            SetCapture(hwnd);
            return 0;
        }
    } else if (msg == WM_MOUSEMOVE && g_rollDragActive) {
        if ((wParam & MK_RBUTTON) == 0) {
            g_rollDragActive = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            return 0;
        }
        int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        int dx = x - g_freeLookLastX;
        g_freeLookLastX = x;
        if (dx != 0) {
            adjustManualRoll(static_cast<float>(dx) * 0.35f);
        }
        return 0;
    } else if (msg == WM_RBUTTONUP && g_rollDragActive) {
        g_rollDragActive = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    } else if ((msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) && g_rollDragActive) {
        g_rollDragActive = false;
    } else if (msg == WM_MOUSEMOVE && g_freeLookActive) {
        DWORD reqBtn = g_freeCamRmbLook ? MK_RBUTTON : MK_LBUTTON;
        if ((wParam & reqBtn) == 0) {
            g_freeLookActive = false;
            g_freeCamRmbLook = false;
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
            if (g_freeCamEnabled && g_freeCamRmbLook) {
                // Accumulate for lockstep smoothed update in tickFreeCamMovement()
                g_freeCamLookPendX += static_cast<float>(dx);
                g_freeCamLookPendY += static_cast<float>(dy);
            } else if (sehApplyFreeLookDelta(static_cast<float>(dx), static_cast<float>(dy))) {
                forceViewportRepaint();
            }
        }
        return 0;
    } else if ((msg == WM_LBUTTONUP && g_freeLookActive && !g_freeCamRmbLook) ||
               (msg == WM_RBUTTONUP && g_freeLookActive && g_freeCamRmbLook)) {
        g_freeLookActive = false;
        g_freeCamRmbLook = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    } else if ((msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) && g_freeLookActive) {
        g_freeLookActive = false;
        g_freeCamRmbLook = false;
    } else if (msg == WM_MOUSEWHEEL && (GetAsyncKeyState(VK_CAPITAL) & 0x8000)) {
        short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta != 0) {
            float step = (delta > 0) ? -2.0f : 2.0f;
            adjustManualFov(step);
            return 0;
        }
    } else if (msg == WM_MOUSEWHEEL && g_freeCamEnabled) {
        short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta != 0) {
            float factor = (delta > 0) ? 1.2f : (1.0f / 1.2f);
            g_freeCamSpeed *= factor;
            if (g_freeCamSpeed < 0.5f)  g_freeCamSpeed = 0.5f;
            if (g_freeCamSpeed > 40.0f) g_freeCamSpeed = 40.0f;
            refreshPanelUi();
            return 0;
        }
    } else if (msg == WM_MBUTTONDOWN && (GetAsyncKeyState(VK_CAPITAL) & 0x8000)) {
        resetManualFov();
        resetManualRoll();
        return 0;
    } else if (msg == WM_NCDESTROY && hwnd == g_vpHwnd) {
        KillTimer(hwnd, kFreeCamTimerId);
        setFreeCamHighResTimer(false);
        g_freeLookActive = false;
        g_rollDragActive = false;
        g_freeCamRmbLook = false;
        g_freeCamEnabled = false;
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
    if (g_origVpWndProc) {
        g_vpHwnd = vpHwnd;
        if (g_freeCamEnabled) {
            setFreeCamHighResTimer(true);
            SetTimer(g_vpHwnd, kFreeCamTimerId, 8, nullptr);
        }
    }
}

static inline bool evaluateCameraOverride(float outViewMat[16], float& outFovYDeg) {
    int curFrame = sehGetCurrentFrame();

    AcquireSRWLockShared(&g_camLock);
    bool usePath  = g_playbackEnabled && !g_track.empty();
    bool useTrack = g_trackActive && (g_trackTargetNode != nullptr);
    Vec3 shakePos, shakeRot;
    bool useShake = g_track.evaluateShake(static_cast<float>(curFrame), shakePos, shakeRot);

    if (!usePath && !useTrack && !useShake) {
        ReleaseSRWLockShared(&g_camLock);
        return false;
    }

    Vec3 pos;
    Quat rot;
    float fovY = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    float manualRoll = g_manualRollDeg;
    bool haveBase = false;
    if (usePath) {
        haveBase = g_track.evaluate(static_cast<float>(curFrame), pos, rot, fovY);
    } else if (g_hasLiveCam) {
        float rolledLive[16];
        memcpy(rolledLive, g_liveView, sizeof(rolledLive));
        if (fabsf(manualRoll) > 1e-3f) applyRollToViewMatrix(rolledLive, manualRoll);
        decomposeViewMatrix(rolledLive, pos, rot);
        haveBase = true;
    }
    void* trackNode = g_trackTargetNode;
    int smoothIdx = g_trackSmoothIdx;
    ReleaseSRWLockShared(&g_camLock);

    if (!haveBase) return false;

    if (useTrack && trackNode) {
        Vec3 rawTarget;
        if (sehReadNodeWorldPos(trackNode, rawTarget)) {
            if (!g_trackHasSmoothPos || abs(curFrame - g_trackLastFrame) > 5) {
                g_trackSmoothedPos = rawTarget;
                g_trackHasSmoothPos = true;
            } else if (curFrame != g_trackLastFrame) {
                static constexpr float kSmoothAlphas[3] = { 0.40f, 0.18f, 0.08f };
                float a = kSmoothAlphas[(smoothIdx >= 0 && smoothIdx <= 2) ? smoothIdx : 1];
                g_trackSmoothedPos = g_trackSmoothedPos + (rawTarget - g_trackSmoothedPos) * a;
            }
            g_trackLastFrame = curFrame;
            rot = composeLookAtQuat(pos, g_trackSmoothedPos);
            if (!usePath && fabsf(manualRoll) > 1e-3f) {
                float tv[16];
                composeViewMatrix(pos, rot, tv);
                applyRollToViewMatrix(tv, manualRoll);
                Vec3 dummyP;
                decomposeViewMatrix(tv, dummyP, rot);
            }
        }
    }

    if (useShake) {
        float tmpV[16];
        composeViewMatrix({ 0, 0, 0 }, rot, tmpV);
        pos.x += tmpV[0] * shakePos.x + tmpV[1] * shakePos.y + tmpV[2] * shakePos.z;
        pos.y += tmpV[4] * shakePos.x + tmpV[5] * shakePos.y + tmpV[6] * shakePos.z;
        pos.z += tmpV[8] * shakePos.x + tmpV[9] * shakePos.y + tmpV[10] * shakePos.z;

        Quat qShake = Quat::expVec({ shakeRot.x * 0.5f, shakeRot.y * 0.5f, shakeRot.z * 0.5f });
        rot = Quat::mul(rot, qShake).normalized();
    }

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
    g_manualRollDeg = 0.0f;
    g_trackActive = false;
    g_trackTargetNode = nullptr;
    g_trackTargetName.clear();
    g_trackHasSmoothPos = false;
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
    float rolledLive[16];
    memcpy(rolledLive, g_liveView, sizeof(rolledLive));
    if (fabsf(g_manualRollDeg) > 1e-3f) {
        applyRollToViewMatrix(rolledLive, g_manualRollDeg);
    }
    decomposeViewMatrix(rolledLive, kf.pos, kf.rot);
    kf.fovYDeg = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    kf.mode = g_defaultMode;
    g_track.setKeyframe(kf);
    InterlockedIncrement(&g_stats.keysSet);
    ReleaseSRWLockExclusive(&g_camLock);
    refreshPanelUi();
    forceViewportRepaint();
}

static bool sehApplyPoseToViewportCamera(const Vec3& eyePos, const Quat& camRot) {
    __try {
        void* cam = sehGetActiveViewportCamera();
        if (!cam) return false;
        auto* base = reinterpret_cast<uint8_t*>(cam);
        void** vtbl = *reinterpret_cast<void***>(cam);
        if (!vtbl || !vtbl[0x44 / 4]) return false;

        if (vtbl[0x40 / 4]) {
            int camType = reinterpret_cast<FnThisRetInt>(vtbl[0x40 / 4])(cam, nullptr);
            uint8_t* lockFlagPtr = *reinterpret_cast<uint8_t**>(base + 0x28);
            if (camType == 1 && lockFlagPtr && *lockFlagPtr != 0) return false;
        }

        // World-space camera forward vector (-Z column of camera-to-world rotation)
        float viewM[16];
        composeViewMatrix(eyePos, camRot, viewM);
        float fx = -viewM[2], fy = -viewM[6], fz = -viewM[10];
        float fLen = sqrtf(fx * fx + fy * fy + fz * fz);
        if (fLen < 1e-6f) return false;
        fx /= fLen; fy /= fLen; fz /= fLen;

        // Endorphin camera uses Y-up unless *(char*)*(cam+0x24) == 0 (Z-up rotated -90 deg around X)
        bool zUp = false;
        uint8_t* yUpPtr = *reinterpret_cast<uint8_t**>(base + 0x24);
        if (yUpPtr && *yUpPtr == 0) zUp = true;

        // Convert world-space forward/pos into Endorphin's Camera space
        float cfx = fx, cfy = fy, cfz = fz;
        float cex = eyePos.x, cey = eyePos.y, cez = eyePos.z;
        if (zUp) {
            // Undo glRotatef(-90, 1, 0, 0): (x, y, z)_world -> (x, -z, y)_cam
            cfy = -fz; cfz = fy;
            cey = -eyePos.z; cez = eyePos.y;
        }

        float* pPitch  = reinterpret_cast<float*>(base + 0x68);
        float* pYaw    = reinterpret_cast<float*>(base + 0x6C);
        float* pBaseD  = reinterpret_cast<float*>(base + 0x74);
        float* pLookat = reinterpret_cast<float*>(base + 0x80);
        float* pOffset = reinterpret_cast<float*>(base + 0xD8);
        auto fnUpdateCam = reinterpret_cast<void (__fastcall *)(void*, void*)>(vtbl[0x44 / 4]);

        float bx = pBaseD[0], by = pBaseD[1], bz = pBaseD[2];
        float bYaw   = atan2f(bx, bz);
        float tYaw   = atan2f(cfx, cfz);
        float dYaw   = tYaw - bYaw;
        float cfyC   = (cfy < -0.9999f) ? -0.9999f : ((cfy > 0.9999f) ? 0.9999f : cfy);
        float tPitch = asinf(cfyC);

        // Self-verifying sign match against Endorphin's own FUN_005490e0 (guarantees exact orientation!)
        float bestDot = -2.0f;
        float bestYaw = dYaw, bestPitch = tPitch;
        const float ySigns[2] = { 1.0f, -1.0f };
        const float pSigns[2] = { 1.0f, -1.0f };
        for (int yi = 0; yi < 2; ++yi) {
            for (int pi = 0; pi < 2; ++pi) {
                float candY = dYaw * ySigns[yi];
                float candP = tPitch * pSigns[pi];
                *pYaw   = candY;
                *pPitch = candP;
                fnUpdateCam(cam, nullptr);
                float ox = pOffset[0], oy = pOffset[1], oz = pOffset[2];
                float oLen = sqrtf(ox * ox + oy * oy + oz * oz);
                if (oLen > 1e-6f) {
                    float d = (ox * cfx + oy * cfy + oz * cfz) / oLen;
                    if (d > bestDot) {
                        bestDot   = d;
                        bestYaw   = candY;
                        bestPitch = candP;
                    }
                }
            }
        }

        *pYaw   = bestYaw;
        *pPitch = bestPitch;
        fnUpdateCam(cam, nullptr);

        // Pin eye at (cex, cey, cez): FUN_005490e0 computes eye = lookat - offset
        pLookat[0] = cex + pOffset[0];
        pLookat[1] = cey + pOffset[1];
        pLookat[2] = cez + pOffset[2];
        fnUpdateCam(cam, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void actionTogglePlayback() {
    bool turningOff = false;
    Vec3  holdPos;
    Quat  holdRot;
    float holdFov = 45.0f;
    bool  hasHoldPose = false;

    AcquireSRWLockExclusive(&g_camLock);
    turningOff = g_playbackEnabled;
    if (turningOff && !g_track.empty()) {
        int curFrame = sehGetCurrentFrame();
        hasHoldPose = g_track.evaluate(static_cast<float>(curFrame), holdPos, holdRot, holdFov);
    }
    g_playbackEnabled = !g_playbackEnabled;
    if (turningOff && hasHoldPose) {
        g_manualFovYDeg   = holdFov;
        g_manualFovActive = (fabsf(holdFov - g_liveFovYDeg) > 0.25f);
        g_manualRollDeg   = wrapRollDeg(extractRollDegFromQuat(holdRot));
    }
    ReleaseSRWLockExclusive(&g_camLock);

    if (!turningOff && g_freeCamEnabled) {
        g_freeCamEnabled = false;
        g_freeCamRmbLook = false;
        resetFreeCamMotionState();
        setFreeCamHighResTimer(false);
        if (g_vpHwnd && IsWindow(g_vpHwnd)) KillTimer(g_vpHwnd, kFreeCamTimerId);
    }
    if (turningOff && hasHoldPose) {
        sehApplyPoseToViewportCamera(holdPos, holdRot);
    }
    refreshPanelUi();
    forceViewportRepaint();
}

static void actionToggleFreeCam() {
    if (!g_freeCamEnabled) {
        // If Camera Path playback is ON, turn it OFF cleanly first (keeping current pose!)
        if (g_playbackEnabled) {
            actionTogglePlayback();
        }
        g_freeCamEnabled = true;
        resetFreeCamMotionState();
        setFreeCamHighResTimer(true);
        if (g_vpHwnd && IsWindow(g_vpHwnd)) {
            SetTimer(g_vpHwnd, kFreeCamTimerId, 8, nullptr);
        }
    } else {
        g_freeCamEnabled = false;
        g_freeCamRmbLook = false;
        resetFreeCamMotionState();
        setFreeCamHighResTimer(false);
        if (g_freeLookActive) {
            g_freeLookActive = false;
            if (g_vpHwnd && GetCapture() == g_vpHwnd) ReleaseCapture();
        }
        if (g_vpHwnd && IsWindow(g_vpHwnd)) {
            KillTimer(g_vpHwnd, kFreeCamTimerId);
        }
    }
    refreshPanelUi();
    forceViewportRepaint();
}

static void actionDropImpactShake() {
    int curFrame = sehGetCurrentFrame();
    static constexpr float kShakeAmps[3] = { 0.09f, 0.22f, 0.45f };
    static constexpr int   kShakeDurs[3] = { 16,    22,    30    };
    int pi = (g_shakePresetIdx >= 0 && g_shakePresetIdx <= 2) ? g_shakePresetIdx : 1;

    CameraShakeKey sk;
    sk.frame     = curFrame;
    sk.intensity = kShakeAmps[pi];
    sk.duration  = kShakeDurs[pi];

    AcquireSRWLockExclusive(&g_camLock);
    g_track.setShake(sk);
    ReleaseSRWLockExclusive(&g_camLock);

    refreshPanelUi();
    forceViewportRepaint();
}

static void actionToggleSmoothTracking() {
    if (g_trackActive) {
        AcquireSRWLockExclusive(&g_camLock);
        g_trackActive = false;
        g_trackTargetNode = nullptr;
        g_trackTargetName.clear();
        g_trackHasSmoothPos = false;
        ReleaseSRWLockExclusive(&g_camLock);
        refreshPanelUi();
        forceViewportRepaint();
        return;
    }

    void* node = nullptr;
    char nameBuf[128] = {};
    if (!sehGetSelectedTrackTarget(node, nameBuf, sizeof(nameBuf)) || !node) {
        MessageBoxA(g_panelHwnd ? g_panelHwnd : g_mainHwnd,
                    "Select a character or body part first, then click Track Selected.",
                    "Smooth Camera Tracking", MB_OK | MB_ICONINFORMATION);
        return;
    }

    AcquireSRWLockExclusive(&g_camLock);
    g_trackTargetNode = node;
    g_trackTargetName = nameBuf;
    g_trackActive = true;
    g_trackHasSmoothPos = false;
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

// ---- Exact 1:1 Endorphin 2.7 Property Editor Palette (sampled directly from Property Editor) ----
static constexpr COLORREF kColHeaderLeft  = RGB(48, 50, 56);   // Title gradient left (#303238)
static constexpr COLORREF kColHeaderRight = RGB(98, 102, 117); // Title gradient right (#626675)
static constexpr COLORREF kColHeaderBg    = RGB(77, 79, 86);   // Section header charcoal (#4D4F56)
static constexpr COLORREF kColSectionBg   = RGB(77, 79, 86);   // Section header bar (#4D4F56)
static constexpr COLORREF kColRowBg       = RGB(98, 102, 117); // Exact Property Editor slate (#626675)
static constexpr COLORREF kColRowAltBg    = RGB(93, 97, 112);  // Subtle alternating row
static constexpr COLORREF kColGridLine    = RGB(77, 79, 86);   // Crisp 1px divider (#4D4F56)
static constexpr COLORREF kColOuterBdr    = RGB(105, 105, 105);// Outer dark bevel (#696969)
static constexpr COLORREF kColBevelWhite  = RGB(255, 255, 255);// Outer crisp white highlight
static constexpr COLORREF kColBevelMid    = RGB(160, 160, 160);// Mid bevel grey
static constexpr COLORREF kColBtnBg       = RGB(86, 90, 104);  // Flat slate button
static constexpr COLORREF kColBtnPress    = RGB(68, 72, 84);   // Pressed button
static constexpr COLORREF kColAccentBg   = RGB(71, 106, 150); // Endorphin blue highlight (#476A96)
static constexpr COLORREF kColTextMain   = RGB(242, 244, 248);// Crisp off-white text
static constexpr COLORREF kColTextMuted  = RGB(206, 210, 218);// Footer / secondary text

static HFONT  g_uiFontBold  = nullptr;
static HBRUSH g_brPanelBg   = nullptr;
static HBRUSH g_brRowBg     = nullptr;
static HBRUSH g_brSectionBg = nullptr;

static constexpr int kPanelW      = 328;
static constexpr int kPanelH      = 468;
static constexpr int kHeaderH     = 22;
static constexpr int kCloseBtnW   = 22;

static void ensureThemeResources() {
    if (!g_uiFont) {
        g_uiFont = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_uiFontBold) {
        g_uiFontBold = CreateFontA(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_brPanelBg)   g_brPanelBg   = CreateSolidBrush(kColSectionBg);
    if (!g_brRowBg)     g_brRowBg     = CreateSolidBrush(kColRowBg);
    if (!g_brSectionBg) g_brSectionBg = CreateSolidBrush(kColHeaderBg);
}

static void fillHorizGradient(HDC hdc, int x, int y, int w, int h, COLORREF cL, COLORREF cR) {
    if (w <= 0 || h <= 0) return;
    int r0 = GetRValue(cL), g0 = GetGValue(cL), b0 = GetBValue(cL);
    int r1 = GetRValue(cR), g1 = GetGValue(cR), b1 = GetBValue(cR);
    int denom = (w > 1) ? (w - 1) : 1;
    for (int i = 0; i < w; ++i) {
        int r = r0 + (r1 - r0) * i / denom;
        int g = g0 + (g1 - g0) * i / denom;
        int b = b0 + (b1 - b0) * i / denom;
        RECT strip = { x + i, y, x + i + 1, y + h };
        HBRUSH br = CreateSolidBrush(RGB(r, g, b));
        FillRect(hdc, &strip, br);
        DeleteObject(br);
    }
}

static void drawEndorphinFrameAndTitle(HDC hdc, int w, int h, const char* title) {
    // 1. Exact Property Editor title gradient (#303238 -> #626675) inside the 2px bevel frame
    fillHorizGradient(hdc, 2, 2, w - 4, kHeaderH - 3, kColHeaderLeft, kColHeaderRight);

    // 2. Regular (non-bold) Tahoma title text + crisp white 'x' close glyph
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColTextMain);
    HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_uiFont));
    RECT titleRc = { 8, 2, w - kCloseBtnW - 4, kHeaderH - 1 };
    DrawTextA(hdc, title, -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);

    HPEN penX = CreatePen(PS_SOLID, 1, kColTextMain);
    HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penX));
    int cx = w - 12;
    int cy = kHeaderH / 2;
    MoveToEx(hdc, cx - 3, cy - 3, nullptr); LineTo(hdc, cx + 4, cy + 4);
    MoveToEx(hdc, cx + 3, cy - 3, nullptr); LineTo(hdc, cx - 4, cy + 4);
    SelectObject(hdc, oldPen);
    DeleteObject(penX);

    // 3. Exact 2px sunken divider below title bar (#A0A0A0 + #696969)
    HPEN pMid = CreatePen(PS_SOLID, 1, kColBevelMid);
    HPEN pDrk = CreatePen(PS_SOLID, 1, kColOuterBdr);
    HPEN pWht = CreatePen(PS_SOLID, 1, kColBevelWhite);

    oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, pMid));
    MoveToEx(hdc, 2, kHeaderH - 1, nullptr); LineTo(hdc, w - 2, kHeaderH - 1);
    SelectObject(hdc, pDrk);
    MoveToEx(hdc, 2, kHeaderH, nullptr); LineTo(hdc, w - 2, kHeaderH);

    // 4. Exact Property Editor outer white highlight + classic 3D border
    SelectObject(hdc, pMid);
    MoveToEx(hdc, 0, h - 1, nullptr); LineTo(hdc, 0, 0); LineTo(hdc, w, 0);
    SelectObject(hdc, pDrk);
    MoveToEx(hdc, w - 1, 0, nullptr); LineTo(hdc, w - 1, h - 1); LineTo(hdc, -1, h - 1);

    // Inner white highlight border (#FFFFFF) on all 4 sides
    SelectObject(hdc, pWht);
    MoveToEx(hdc, 1, h - 2, nullptr); LineTo(hdc, 1, 1); LineTo(hdc, w - 1, 1);
    MoveToEx(hdc, w - 2, 1, nullptr); LineTo(hdc, w - 2, h - 2); LineTo(hdc, 0, h - 2);

    SelectObject(hdc, oldPen);
    DeleteObject(pMid);
    DeleteObject(pDrk);
    DeleteObject(pWht);
}

static void drawSectionHeader(HDC hdc, int x, int y, int w, int h, const char* title) {
    RECT rc = { x, y, x + w, y + h };
    FillRect(hdc, &rc, g_brSectionBg);

    // Subtle bottom divider line
    HPEN penGrid = CreatePen(PS_SOLID, 1, kColOuterBdr);
    HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penGrid));
    MoveToEx(hdc, x, y + h - 1, nullptr);
    LineTo(hdc, x + w, y + h - 1);

    // Classic Endorphin [-] collapse box glyph on the left
    HPEN penBox = CreatePen(PS_SOLID, 1, kColTextMuted);
    SelectObject(hdc, penBox);
    int bx = x + 6;
    int by = y + (h - 9) / 2;
    HBRUSH oldBr = reinterpret_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
    Rectangle(hdc, bx, by, bx + 9, by + 9);
    MoveToEx(hdc, bx + 2, by + 4, nullptr);
    LineTo(hdc, bx + 7, by + 4);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(penBox);
    DeleteObject(penGrid);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColTextMain);
    HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_uiFontBold ? g_uiFontBold : g_uiFont));
    RECT trc = { x + 20, y, x + w - 4, y + h };
    DrawTextA(hdc, title, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);
}

// ---- Floating Win32 Tool Window ----
static void refreshPanelUi() {
    if (!g_panelHwnd || !IsWindow(g_panelHwnd)) return;

    int curFrame  = sehGetCurrentFrame();
    HWND hList    = GetDlgItem(g_panelHwnd, kCtlListKeys);
    HWND hStatus  = GetDlgItem(g_panelHwnd, kCtlLblStatus);
    HWND hToggle  = GetDlgItem(g_panelHwnd, kCtlBtnToggle);
    HWND hFreeCam = GetDlgItem(g_panelHwnd, kCtlBtnFreeCam);

    AcquireSRWLockShared(&g_camLock);
    auto keysCopy   = g_track.keys();
    auto shakesCopy = g_track.shakes();
    bool playOn     = g_playbackEnabled;
    float curFov    = g_manualFovActive ? g_manualFovYDeg : g_liveFovYDeg;
    float curRoll   = g_manualRollDeg;
    ReleaseSRWLockShared(&g_camLock);

    if (hStatus) {
        char sbuf[160];
        if (g_freeCamEnabled) {
            snprintf(sbuf, sizeof(sbuf), "  F%d | K:%zu | FOV:%.0f | Roll:%.0f | %.1fm/s",
                     curFrame, keysCopy.size(), curFov, curRoll, g_freeCamSpeed);
        } else {
            snprintf(sbuf, sizeof(sbuf), "  F%d | Keys:%zu | FOV:%.0f | Roll:%.0f | %s",
                     curFrame, keysCopy.size(), curFov, curRoll, playOn ? "ON" : "OFF");
        }
        SetWindowTextA(hStatus, sbuf);
        InvalidateRect(hStatus, nullptr, TRUE);
    }
    if (hToggle) {
        SetWindowTextA(hToggle, playOn ? "Path: ON  (Shift+P)" : "Path: OFF (Shift+P)");
        InvalidateRect(hToggle, nullptr, TRUE);
    }
    if (hFreeCam) {
        SetWindowTextA(hFreeCam, g_freeCamEnabled ? "Free Cam: ON  (Shift+F)" : "Free Cam: OFF (Shift+F)");
        InvalidateRect(hFreeCam, nullptr, TRUE);
    }
    HWND hTrackBtn = GetDlgItem(g_panelHwnd, kCtlBtnTrack);
    if (hTrackBtn) {
        char tbuf[96];
        if (g_trackActive && !g_trackTargetName.empty()) {
            snprintf(tbuf, sizeof(tbuf), "Track: %.14s (ON)", g_trackTargetName.c_str());
        } else {
            snprintf(tbuf, sizeof(tbuf), "Track Selected: OFF");
        }
        SetWindowTextA(hTrackBtn, tbuf);
        InvalidateRect(hTrackBtn, nullptr, TRUE);
    }
    HWND hShakeBtn = GetDlgItem(g_panelHwnd, kCtlBtnAddShake);
    if (hShakeBtn) {
        char sbuf[64];
        if (!shakesCopy.empty()) snprintf(sbuf, sizeof(sbuf), "+ Shake (%zu)", shakesCopy.size());
        else                     snprintf(sbuf, sizeof(sbuf), "+ Shake");
        SetWindowTextA(hShakeBtn, sbuf);
        InvalidateRect(hShakeBtn, nullptr, TRUE);
    }
    if (hList) {
        int prevSel = static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0));
        SendMessageA(hList, LB_RESETCONTENT, 0, 0);
        for (const auto& k : keysCopy) {
            char row[160];
            snprintf(row, sizeof(row), "F%04d  [%s]|FOV %.0f  (%.1f, %.1f, %.1f)",
                     k.frame, interpModeName(k.mode), k.fovYDeg, k.pos.x, k.pos.y, k.pos.z);
            int idx = static_cast<int>(SendMessageA(hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row)));
            SendMessageA(hList, LB_SETITEMDATA, idx, static_cast<LPARAM>(k.frame));
        }
        for (const auto& s : shakesCopy) {
            char row[160];
            snprintf(row, sizeof(row), "F%04d  [SHAKE]|Int %.2f  Dur %df",
                     s.frame, s.intensity, s.duration);
            int idx = static_cast<int>(SendMessageA(hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row)));
            SendMessageA(hList, LB_SETITEMDATA, idx, static_cast<LPARAM>(kItemDataShakeBit | (s.frame & 0x3FFFFFFF)));
        }
        int totalRows = static_cast<int>(keysCopy.size() + shakesCopy.size());
        if (prevSel >= 0 && prevSel < totalRows) {
            SendMessageA(hList, LB_SETCURSEL, prevSel, 0);
        }
        InvalidateRect(hList, nullptr, TRUE);
    }
}

static LRESULT CALLBACK camKeysPanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            ensureThemeResources();
            auto mk = [&](const char* cls, const char* txt, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                         x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                if (c && g_uiFont) SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                return c;
            };

            const int innerW = kPanelW - 2; // 1px border left & right
            // Status row under "Camera Status" section header (y=22..42)
            mk("STATIC", "  Frame: 0   |   Keys: 0   |   FOV: 45   |   Path: OFF",
               SS_CENTERIMAGE, 1, 43, innerW, 20, kCtlLblStatus);

            // Keyframe list under "Keyframes" section header (y=64..84)
            mk("LISTBOX", "",
               WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
               1, 85, innerW, 132, kCtlListKeys);

            // Controls under "Controls" section header (y=218..238)
            mk("BUTTON", "+ Set Key (Shift+K)", BS_OWNERDRAW, 6,   243, 154, 22, kCtlBtnSet);
            mk("BUTTON", "- Delete Key",        BS_OWNERDRAW, 166, 243, 156, 22, kCtlBtnDel);
            mk("BUTTON", "Path: OFF (Shift+P)", BS_OWNERDRAW, 6,   269, 154, 22, kCtlBtnToggle);
            HWND hCombo = mk("COMBOBOX", "",
                             CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                             166, 269, 156, 96, kCtlComboMode);
            if (hCombo) {
                SendMessageA(hCombo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
                SendMessageA(hCombo, CB_SETITEMHEIGHT, 0, 18);
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Smooth (Spline)"));
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Linear"));
                SendMessageA(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Cut (Step)"));
                SendMessageA(hCombo, CB_SETCURSEL, static_cast<WPARAM>(g_defaultMode), 0);
            }
            mk("BUTTON", "Free Cam: OFF (Shift+F)", BS_OWNERDRAW, 6,   295, 154, 22, kCtlBtnFreeCam);
            mk("BUTTON", "Reset FOV",               BS_OWNERDRAW, 166, 295, 76,  22, kCtlBtnResetFov);
            mk("BUTTON", "Reset Roll",              BS_OWNERDRAW, 246, 295, 76,  22, kCtlBtnResetRoll);
            mk("BUTTON", "Save...",                 BS_OWNERDRAW, 6,   321, 102, 21, kCtlBtnSave);
            mk("BUTTON", "Load...",                 BS_OWNERDRAW, 112, 321, 102, 21, kCtlBtnLoad);
            mk("BUTTON", "Clear",                   BS_OWNERDRAW, 218, 321, 104, 21, kCtlBtnClear);

            // Impact Shake & Smooth Tracking under section header (y=347..367)
            mk("BUTTON", "+ Shake",                 BS_OWNERDRAW, 6,   372, 80,  22, kCtlBtnAddShake);
            mk("BUTTON", "- Del Shake",             BS_OWNERDRAW, 90,  372, 70,  22, kCtlBtnDelShake);
            HWND hShakeCmb = mk("COMBOBOX", "",
                                CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                                166, 372, 156, 86, kCtlComboShake);
            if (hShakeCmb) {
                SendMessageA(hShakeCmb, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
                SendMessageA(hShakeCmb, CB_SETITEMHEIGHT, 0, 18);
                SendMessageA(hShakeCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Shake: Light"));
                SendMessageA(hShakeCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Shake: Medium"));
                SendMessageA(hShakeCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Shake: Heavy"));
                SendMessageA(hShakeCmb, CB_SETCURSEL, static_cast<WPARAM>(g_shakePresetIdx), 0);
            }
            mk("BUTTON", "Track Selected: OFF",     BS_OWNERDRAW, 6,   398, 154, 22, kCtlBtnTrack);
            HWND hTrackCmb = mk("COMBOBOX", "",
                                CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                                166, 398, 156, 86, kCtlComboTrack);
            if (hTrackCmb) {
                SendMessageA(hTrackCmb, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 16);
                SendMessageA(hTrackCmb, CB_SETITEMHEIGHT, 0, 18);
                SendMessageA(hTrackCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Follow: Tight"));
                SendMessageA(hTrackCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Follow: Smooth"));
                SendMessageA(hTrackCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("Follow: Cinematic"));
                SendMessageA(hTrackCmb, CB_SETCURSEL, static_cast<WPARAM>(g_trackSmoothIdx), 0);
            }

            SetTimer(hwnd, kTimerId, 120, nullptr);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1; // Handled in WM_PAINT (flicker-free)
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            ensureThemeResources();

            RECT rc;
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            // Fill main body with exact Endorphin slate (#626675)
            FillRect(hdc, &rc, g_brRowBg);

            // Section headers matching Property Editor ("Unit Settings", "Timeline Settings", etc.)
            drawSectionHeader(hdc, 2, 23,  w - 4, 20, "Camera Status");
            drawSectionHeader(hdc, 2, 65,  w - 4, 20, "Keyframes");
            drawSectionHeader(hdc, 2, 219, w - 4, 20, "Controls");
            drawSectionHeader(hdc, 2, 348, w - 4, 20, "Impact Shake & Tracking");

            // Footer bar matching Property Editor's "endorphin 2.7" info strip
            RECT footRc = { 2, h - 36, w - 2, h - 2 };
            FillRect(hdc, &footRc, g_brRowBg);
            HPEN penDiv = CreatePen(PS_SOLID, 1, kColSectionBg);
            HPEN oldPen = reinterpret_cast<HPEN>(SelectObject(hdc, penDiv));
            MoveToEx(hdc, 2, h - 36, nullptr); LineTo(hdc, w - 2, h - 36);
            SelectObject(hdc, oldPen);
            DeleteObject(penDiv);

            SetBkMode(hdc, TRANSPARENT);
            HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_uiFontBold ? g_uiFontBold : g_uiFont));
            SetTextColor(hdc, kColTextMain);
            RECT f1 = { 8, h - 33, w - 8, h - 18 };
            DrawTextA(hdc, "Free Cam: WASD + Q/E + Z/X Roll + R Reset + RMB", -1, &f1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, g_uiFont);
            SetTextColor(hdc, kColTextMuted);
            RECT f2 = { 8, h - 18, w - 8, h - 3 };
            DrawTextA(hdc, "Caps + LMB: Look | RMB: Roll | Scroll: FOV | MMB: Rst", -1, &f2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, oldF);

            // Exact Property Editor gradient title bar + white border frame
            drawEndorphinFrameAndTitle(hdc, w, h, "Camera Keyframes");
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_NCHITTEST: {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &pt);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (pt.y >= 0 && pt.y < kHeaderH) {
                if (pt.x >= rc.right - kCloseBtnW) return HTCLIENT; // Close 'x' click
                return HTCAPTION; // Drag anywhere on title bar!
            }
            return HTCLIENT;
        }
        case WM_LBUTTONUP: {
            int x = static_cast<short>(LOWORD(lParam));
            int y = static_cast<short>(HIWORD(lParam));
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (y >= 0 && y < kHeaderH && x >= rc.right - kCloseBtnW) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColTextMain);
            SetBkColor(hdc, kColRowBg);
            return reinterpret_cast<INT_PTR>(g_brRowBg ? g_brRowBg : GetStockObject(DKGRAY_BRUSH));
        }
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColTextMain);
            SetBkColor(hdc, kColRowBg);
            return reinterpret_cast<INT_PTR>(g_brRowBg ? g_brRowBg : GetStockObject(DKGRAY_BRUSH));
        }
        case WM_MEASUREITEM: {
            auto* mis = reinterpret_cast<LPMEASUREITEMSTRUCT>(lParam);
            if (mis->CtlID == kCtlListKeys) {
                mis->itemHeight = 19;
                return TRUE;
            }
            if (mis->CtlID == kCtlComboMode) {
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
                bool pressed   = (dis->itemState & ODS_SELECTED) != 0;
                bool activeBtn = false;
                if (dis->CtlID == kCtlBtnToggle) {
                    AcquireSRWLockShared(&g_camLock);
                    activeBtn = g_playbackEnabled;
                    ReleaseSRWLockShared(&g_camLock);
                } else if (dis->CtlID == kCtlBtnFreeCam) {
                    activeBtn = g_freeCamEnabled;
                } else if (dis->CtlID == kCtlBtnTrack) {
                    activeBtn = g_trackActive;
                }
                COLORREF bg = pressed ? kColBtnPress : (activeBtn ? kColAccentBg : kColBtnBg);
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);

                HBRUSH brBdr = CreateSolidBrush(kColOuterBdr);
                FrameRect(hdc, &rc, brBdr);
                DeleteObject(brBdr);

                char txt[128] = {};
                GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, (activeBtn && g_uiFontBold) ? g_uiFontBold : g_uiFont));
                DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldF);
                return TRUE;
            }

            if (dis->CtlID == kCtlListKeys && dis->itemID != static_cast<UINT>(-1)) {
                bool sel = (dis->itemState & ODS_SELECTED) != 0;
                COLORREF bg = sel ? kColAccentBg : ((dis->itemID & 1) ? kColRowAltBg : kColRowBg);
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);

                char txt[192] = {};
                SendMessageA(dis->hwndItem, LB_GETTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt));

                // Split two-column Property Editor grid on '|'
                const char* sep = strchr(txt, '|');
                int splitX = rc.left + 124;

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
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_uiFont));
                if (sep) {
                    RECT leftRc  = { rc.left + 8, rc.top, splitX - 4, rc.bottom - 1 };
                    RECT rightRc = { splitX + 6, rc.top, rc.right - 4, rc.bottom - 1 };
                    DrawTextA(hdc, txt, static_cast<int>(sep - txt), &leftRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    DrawTextA(hdc, sep + 1, -1, &rightRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                } else {
                    RECT fullRc = { rc.left + 8, rc.top, rc.right - 4, rc.bottom - 1 };
                    DrawTextA(hdc, txt, -1, &fullRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                SelectObject(hdc, oldF);
                return TRUE;
            }

            if ((dis->CtlID == kCtlComboMode || dis->CtlID == kCtlComboShake || dis->CtlID == kCtlComboTrack) &&
                dis->itemID != static_cast<UINT>(-1)) {
                bool sel = (dis->itemState & ODS_SELECTED) != 0;
                COLORREF bg = sel ? kColAccentBg : kColBtnBg;
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);

                char txt[128] = {};
                SendMessageA(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt));
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(hdc, g_uiFont));
                RECT trc = { rc.left + 6, rc.top, rc.right - 4, rc.bottom };
                DrawTextA(hdc, txt, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldF);
                return TRUE;
            }
            break;
        }
        case WM_TIMER: {
            if (wParam == kTimerId) {
                int f = sehGetCurrentFrame();
                float curFov  = getActiveLiveFovYDeg();
                float curRoll = getActiveLiveRollDeg();
                if (f != g_lastUiFrame || fabsf(curFov - g_lastUiFov) > 0.1f || fabsf(curRoll - g_lastUiRoll) > 0.1f) {
                    g_lastUiFrame = f;
                    g_lastUiFov   = curFov;
                    g_lastUiRoll  = curRoll;
                    HWND hStatus = GetDlgItem(hwnd, kCtlLblStatus);
                    if (hStatus) {
                        AcquireSRWLockShared(&g_camLock);
                        size_t cnt = g_track.size();
                        bool playOn = g_playbackEnabled;
                        ReleaseSRWLockShared(&g_camLock);
                        char sbuf[160];
                        if (g_freeCamEnabled) {
                            snprintf(sbuf, sizeof(sbuf), "  F%d | K:%zu | FOV:%.0f | Roll:%.0f | %.1fm/s",
                                     f, cnt, curFov, curRoll, g_freeCamSpeed);
                        } else {
                            snprintf(sbuf, sizeof(sbuf), "  F%d | Keys:%zu | FOV:%.0f | Roll:%.0f | %s",
                                     f, cnt, curFov, curRoll, playOn ? "ON" : "OFF");
                        }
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
                if (sel != LB_ERR) {
                    int itemData = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, sel, 0));
                    bool isShake = (itemData & kItemDataShakeBit) != 0;
                    int targetFrame = itemData & ~kItemDataShakeBit;
                    AcquireSRWLockExclusive(&g_camLock);
                    if (isShake) {
                        g_track.deleteShake(targetFrame);
                    } else {
                        g_track.deleteKeyframe(targetFrame);
                        if (g_track.empty()) g_playbackEnabled = false;
                    }
                    ReleaseSRWLockExclusive(&g_camLock);
                } else {
                    int curF = sehGetCurrentFrame();
                    AcquireSRWLockExclusive(&g_camLock);
                    g_track.deleteKeyframe(curF);
                    if (g_track.empty()) g_playbackEnabled = false;
                    ReleaseSRWLockExclusive(&g_camLock);
                }
                refreshPanelUi();
                forceViewportRepaint();
                return 0;
            }
            if (id == kCtlBtnDelShake) {
                HWND hList = GetDlgItem(hwnd, kCtlListKeys);
                int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                bool deleted = false;
                AcquireSRWLockExclusive(&g_camLock);
                if (sel != LB_ERR) {
                    int itemData = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, sel, 0));
                    if ((itemData & kItemDataShakeBit) != 0) {
                        deleted = g_track.deleteShake(itemData & ~kItemDataShakeBit);
                    }
                }
                if (!deleted) {
                    deleted = g_track.deleteShake(sehGetCurrentFrame());
                }
                if (!deleted && !g_track.shakes().empty()) {
                    g_track.deleteShake(g_track.shakes().back().frame);
                }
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
            if (id == kCtlBtnFreeCam) {
                actionToggleFreeCam();
                return 0;
            }
            if (id == kCtlBtnAddShake) {
                actionDropImpactShake();
                return 0;
            }
            if (id == kCtlBtnTrack) {
                actionToggleSmoothTracking();
                return 0;
            }
            if (id == kCtlComboShake && code == CBN_SELCHANGE) {
                HWND hCmb = GetDlgItem(hwnd, kCtlComboShake);
                int sel = hCmb ? static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0)) : 1;
                if (sel >= 0 && sel <= 2) g_shakePresetIdx = sel;
                return 0;
            }
            if (id == kCtlComboTrack && code == CBN_SELCHANGE) {
                HWND hCmb = GetDlgItem(hwnd, kCtlComboTrack);
                int sel = hCmb ? static_cast<int>(SendMessageA(hCmb, CB_GETCURSEL, 0, 0)) : 1;
                if (sel >= 0 && sel <= 2) g_trackSmoothIdx = sel;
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
                        int itemData = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, selKey, 0));
                        if ((itemData & kItemDataShakeBit) == 0) {
                            AcquireSRWLockExclusive(&g_camLock);
                            g_track.setKeyframeMode(itemData, g_defaultMode);
                            ReleaseSRWLockExclusive(&g_camLock);
                            refreshPanelUi();
                            forceViewportRepaint();
                        }
                    }
                }
                return 0;
            }
            if (id == kCtlListKeys && code == LBN_DBLCLK) {
                HWND hList = GetDlgItem(hwnd, kCtlListKeys);
                int sel = hList ? static_cast<int>(SendMessageA(hList, LB_GETCURSEL, 0, 0)) : LB_ERR;
                if (sel != LB_ERR) {
                    int itemData = static_cast<int>(SendMessageA(hList, LB_GETITEMDATA, sel, 0));
                    int targetFrame = itemData & ~kItemDataShakeBit;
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
            if (id == kCtlBtnResetRoll) {
                resetManualRoll();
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
        ensureThemeResources();
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = &camKeysPanelProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = g_brRowBg;
        wc.lpszClassName = "ReEndoCamKeysPanel";
        RegisterClassA(&wc);
        s_registered = true;
    }

    RECT rc = { 120, 120, 120 + kPanelW, 120 + kPanelH };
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
        WS_POPUP | WS_VISIBLE,
        rc.left, rc.top, kPanelW, kPanelH,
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

static int findTopLevelPosForCharacterMenu(HMENU hMainMenu) {
    if (!hMainMenu) return -1;
    int count = GetMenuItemCount(hMainMenu);
    for (int i = 0; i < count; ++i) {
        HMENU sub = GetSubMenu(hMainMenu, i);
        if (sub && GetMenuState(sub, 0x810E, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            return i; // Character menu (contains Add Character... 0x810E)
        }
        char buf[64] = {};
        if (GetMenuStringA(hMainMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION) > 0) {
            std::string clean;
            for (const char* p = buf; *p; ++p) if (*p != '&') clean.push_back(*p);
            if (_stricmp(clean.c_str(), "Character") == 0) return i;
        }
    }
    return -1;
}

static std::string getSsaoIniPath() {
    char exePath[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameA(nullptr, exePath, static_cast<DWORD>(sizeof(exePath)));
    if (len == 0 || len >= sizeof(exePath) - 32) return "reendo_ssao.ini";
    char* slash = exePath;
    for (char* p = exePath; *p; ++p) {
        if (*p == '\\' || *p == '/') slash = p;
    }
    *(slash + 1) = '\0';
    return std::string(exePath) + "reendo_ssao.ini";
}

static void loadSsaoConfig() {
    std::string ini = getSsaoIniPath();
    // Default ON (1) so subtle ambient occlusion & soft shadows are immediately visible; user can toggle anytime
    UINT val = GetPrivateProfileIntA("SSAO", "Enabled", 1, ini.c_str());
    VkBackend::setSsaoEnabled(val != 0);
    int aoStr = static_cast<int>(GetPrivateProfileIntA("SSAO", "AoStrength", 85, ini.c_str()));
    VkBackend::setSsaoStrength(static_cast<float>(aoStr) / 100.0f);
    UINT shVal = GetPrivateProfileIntA("SSAO", "SoftShadows", 1, ini.c_str());
    VkBackend::setSoftShadowsEnabled(shVal != 0);

    int az  = static_cast<int>(GetPrivateProfileIntA("SSAO", "ShadowAzimuth",  45, ini.c_str()));
    int tlt = static_cast<int>(GetPrivateProfileIntA("SSAO", "ShadowTilt",      4, ini.c_str()));
    int str = static_cast<int>(GetPrivateProfileIntA("SSAO", "ShadowStrength", 32, ini.c_str()));
    int hgt = static_cast<int>(GetPrivateProfileIntA("SSAO", "ShadowHeight",   10, ini.c_str()));
    VkBackend::setShadowConfig(static_cast<float>(az), static_cast<float>(tlt), static_cast<float>(str) / 100.0f, static_cast<float>(hgt));
}

static void saveSsaoConfig(bool enabled) {
    std::string ini = getSsaoIniPath();
    WritePrivateProfileStringA("SSAO", "Enabled", enabled ? "1" : "0", ini.c_str());
}

static void saveAoStrengthConfig(float strength) {
    std::string ini = getSsaoIniPath();
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", static_cast<int>(strength * 100.0f + 0.5f));
    WritePrivateProfileStringA("SSAO", "AoStrength", buf, ini.c_str());
}

static void saveSoftShadowsConfig(bool enabled) {
    std::string ini = getSsaoIniPath();
    WritePrivateProfileStringA("SSAO", "SoftShadows", enabled ? "1" : "0", ini.c_str());
}

static void saveShadowParamsConfig(float azDeg, float tiltDeg, float strength, float heightM) {
    std::string ini = getSsaoIniPath();
    char b1[16], b2[16], b3[16], b4[16];
    snprintf(b1, sizeof(b1), "%d", static_cast<int>(azDeg + 0.5f));
    snprintf(b2, sizeof(b2), "%d", static_cast<int>(tiltDeg + 0.5f));
    snprintf(b3, sizeof(b3), "%d", static_cast<int>(strength * 100.0f + 0.5f));
    snprintf(b4, sizeof(b4), "%d", static_cast<int>(heightM + 0.5f));
    WritePrivateProfileStringA("SSAO", "ShadowAzimuth",  b1, ini.c_str());
    WritePrivateProfileStringA("SSAO", "ShadowTilt",     b2, ini.c_str());
    WritePrivateProfileStringA("SSAO", "ShadowStrength", b3, ini.c_str());
    WritePrivateProfileStringA("SSAO", "ShadowHeight",   b4, ini.c_str());
}

static void actionToggleSsao() {
    bool next = !VkBackend::isSsaoEnabled();
    VkBackend::setSsaoEnabled(next);
    saveSsaoConfig(next);
    forceViewportRepaint();
}

static void actionToggleSoftShadows() {
    bool next = !VkBackend::isSoftShadowsEnabled();
    VkBackend::setSoftShadowsEnabled(next);
    saveSoftShadowsConfig(next);
    forceViewportRepaint();
}

// ---- Compact Dark-Themed Shadow & AO Settings Panel ----
static HWND g_shadowPanelHwnd = nullptr;
static bool g_shadowClassReg  = false;
static constexpr int kShCtlSldAz   = 301;
static constexpr int kShCtlSldTilt = 302;
static constexpr int kShCtlSldStr  = 303;
static constexpr int kShCtlSldHgt  = 308;
static constexpr int kShCtlSldAo   = 310;
static constexpr int kShCtlLblAz   = 304;
static constexpr int kShCtlLblTilt = 305;
static constexpr int kShCtlLblStr  = 306;
static constexpr int kShCtlLblHgt  = 309;
static constexpr int kShCtlLblAo   = 311;
static constexpr int kShCtlBtnRst  = 307;
static constexpr int kShWinW       = 300;
static constexpr int kShWinH       = 240;

static void syncShadowPanelLabels(HWND hwnd) {
    if (!hwnd) return;
    float az = 45.0f, tlt = 4.0f, str = 0.32f, hgt = 10.0f;
    VkBackend::getShadowConfig(az, tlt, str, hgt);
    float aoStr = VkBackend::getSsaoStrength();
    char b1[48], b2[48], b3[48], b4[48], b5[48];
    snprintf(b1, sizeof(b1), "Direction: %d deg", static_cast<int>(az + 0.5f));
    snprintf(b2, sizeof(b2), "Angle/Len: %d deg", static_cast<int>(tlt + 0.5f));
    snprintf(b3, sizeof(b3), "Shadow Str: %d%%",  static_cast<int>(str * 100.0f + 0.5f));
    snprintf(b4, sizeof(b4), "Height:    %d m",   static_cast<int>(hgt + 0.5f));
    snprintf(b5, sizeof(b5), "AO Strength: %d%%", static_cast<int>(aoStr * 100.0f + 0.5f));
    SetDlgItemTextA(hwnd, kShCtlLblAz,   b1);
    SetDlgItemTextA(hwnd, kShCtlLblTilt, b2);
    SetDlgItemTextA(hwnd, kShCtlLblStr,  b3);
    SetDlgItemTextA(hwnd, kShCtlLblHgt,  b4);
    SetDlgItemTextA(hwnd, kShCtlLblAo,   b5);
}

static LRESULT CALLBACK shadowPanelWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            ensureThemeResources();
            float az = 45.0f, tlt = 4.0f, str = 0.32f, hgt = 10.0f;
            VkBackend::getShadowConfig(az, tlt, str, hgt);
            auto mk = [&](const char* cls, const char* txt, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExA(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                         x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                if (c && g_uiFont) SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                return c;
            };
            mk("STATIC", "Direction: 45 deg", SS_CENTERIMAGE, 10, 32, 110, 22, kShCtlLblAz);
            HWND s1 = mk("msctls_trackbar32", "", TBS_HORZ | TBS_NOTICKS, 122, 32, 168, 22, kShCtlSldAz);
            if (s1) { SendMessageA(s1, TBM_SETRANGE, TRUE, MAKELPARAM(0, 360)); SendMessageA(s1, TBM_SETPOS, TRUE, static_cast<LPARAM>(az + 0.5f)); }

            mk("STATIC", "Angle/Len: 4 deg",  SS_CENTERIMAGE, 10, 64, 110, 22, kShCtlLblTilt);
            HWND s2 = mk("msctls_trackbar32", "", TBS_HORZ | TBS_NOTICKS, 122, 64, 168, 22, kShCtlSldTilt);
            if (s2) { SendMessageA(s2, TBM_SETRANGE, TRUE, MAKELPARAM(0, 55)); SendMessageA(s2, TBM_SETPOS, TRUE, static_cast<LPARAM>(tlt + 0.5f)); }

            mk("STATIC", "Strength: 32%",     SS_CENTERIMAGE, 10, 96, 110, 22, kShCtlLblStr);
            HWND s3 = mk("msctls_trackbar32", "", TBS_HORZ | TBS_NOTICKS, 122, 96, 168, 22, kShCtlSldStr);
            if (s3) { SendMessageA(s3, TBM_SETRANGE, TRUE, MAKELPARAM(5, 65)); SendMessageA(s3, TBM_SETPOS, TRUE, static_cast<LPARAM>(str * 100.0f + 0.5f)); }

            mk("STATIC", "Height: 10 m",      SS_CENTERIMAGE, 10, 128, 110, 22, kShCtlLblHgt);
            HWND s4 = mk("msctls_trackbar32", "", TBS_HORZ | TBS_NOTICKS, 122, 128, 168, 22, kShCtlSldHgt);
            if (s4) { SendMessageA(s4, TBM_SETRANGE, TRUE, MAKELPARAM(3, 22)); SendMessageA(s4, TBM_SETPOS, TRUE, static_cast<LPARAM>(hgt + 0.5f)); }

            float aoStr = VkBackend::getSsaoStrength();
            mk("STATIC", "AO Strength: 85%",  SS_CENTERIMAGE, 10, 160, 110, 22, kShCtlLblAo);
            HWND s5 = mk("msctls_trackbar32", "", TBS_HORZ | TBS_NOTICKS, 122, 160, 168, 22, kShCtlSldAo);
            if (s5) { SendMessageA(s5, TBM_SETRANGE, TRUE, MAKELPARAM(0, 200)); SendMessageA(s5, TBM_SETPOS, TRUE, static_cast<LPARAM>(aoStr * 100.0f + 0.5f)); }

            mk("BUTTON", "Reset Defaults", BS_OWNERDRAW, 10, 198, 280, 26, kShCtlBtnRst);
            syncShadowPanelLabels(hwnd);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            ensureThemeResources();
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_brRowBg);
            drawEndorphinFrameAndTitle(hdc, rc.right, rc.bottom, "Shadow & AO Settings");
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_NCHITTEST: {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &pt);
            RECT rc; GetClientRect(hwnd, &rc);
            if (pt.y >= 0 && pt.y < 22) return (pt.x >= rc.right - 24) ? HTCLIENT : HTCAPTION;
            return HTCLIENT;
        }
        case WM_LBUTTONUP: {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            RECT rc; GetClientRect(hwnd, &rc);
            if (pt.y >= 0 && pt.y < 22 && pt.x >= rc.right - 24) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColTextMain);
            SetBkColor(hdc, kColRowBg);
            return reinterpret_cast<INT_PTR>(g_brRowBg ? g_brRowBg : GetStockObject(DKGRAY_BRUSH));
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
            if (dis && dis->CtlType == ODT_BUTTON) {
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                HBRUSH br = CreateSolidBrush(pressed ? kColBtnPress : kColBtnBg);
                FillRect(dis->hDC, &dis->rcItem, br);
                DeleteObject(br);
                HBRUSH brBdr = CreateSolidBrush(kColOuterBdr);
                FrameRect(dis->hDC, &dis->rcItem, brBdr);
                DeleteObject(brBdr);
                char txt[64] = {};
                GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, kColTextMain);
                HFONT oldF = reinterpret_cast<HFONT>(SelectObject(dis->hDC, g_uiFont));
                DrawTextA(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, oldF);
                return TRUE;
            }
            break;
        }
        case WM_HSCROLL: {
            HWND srcCtl = reinterpret_cast<HWND>(lParam);
            HWND hAoSld = GetDlgItem(hwnd, kShCtlSldAo);
            if (srcCtl == hAoSld) {
                int aoStr = static_cast<int>(SendMessageA(hAoSld, TBM_GETPOS, 0, 0));
                if (aoStr > 0 && !VkBackend::isSsaoEnabled()) {
                    VkBackend::setSsaoEnabled(true);
                    saveSsaoConfig(true);
                }
                float aoF = static_cast<float>(aoStr) / 100.0f;
                VkBackend::setSsaoStrength(aoF);
                saveAoStrengthConfig(aoF);
            } else {
                int az  = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kShCtlSldAz),   TBM_GETPOS, 0, 0));
                int tlt = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kShCtlSldTilt), TBM_GETPOS, 0, 0));
                int str = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kShCtlSldStr),  TBM_GETPOS, 0, 0));
                int hgt = static_cast<int>(SendMessageA(GetDlgItem(hwnd, kShCtlSldHgt),  TBM_GETPOS, 0, 0));
                if (!VkBackend::isSoftShadowsEnabled()) {
                    VkBackend::setSoftShadowsEnabled(true);
                    saveSoftShadowsConfig(true);
                }
                VkBackend::setShadowConfig(static_cast<float>(az), static_cast<float>(tlt), static_cast<float>(str) / 100.0f, static_cast<float>(hgt));
                saveShadowParamsConfig(static_cast<float>(az), static_cast<float>(tlt), static_cast<float>(str) / 100.0f, static_cast<float>(hgt));
            }
            syncShadowPanelLabels(hwnd);
            forceViewportRepaint();
            return 0;
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == kShCtlBtnRst) {
                VkBackend::setShadowConfig(45.0f, 4.0f, 0.32f, 10.0f);
                saveShadowParamsConfig(45.0f, 4.0f, 0.32f, 10.0f);
                VkBackend::setSsaoStrength(0.85f);
                saveAoStrengthConfig(0.85f);
                SendMessageA(GetDlgItem(hwnd, kShCtlSldAz),   TBM_SETPOS, TRUE, 45);
                SendMessageA(GetDlgItem(hwnd, kShCtlSldTilt), TBM_SETPOS, TRUE, 4);
                SendMessageA(GetDlgItem(hwnd, kShCtlSldStr),  TBM_SETPOS, TRUE, 32);
                SendMessageA(GetDlgItem(hwnd, kShCtlSldHgt),  TBM_SETPOS, TRUE, 10);
                SendMessageA(GetDlgItem(hwnd, kShCtlSldAo),   TBM_SETPOS, TRUE, 85);
                syncShadowPanelLabels(hwnd);
                forceViewportRepaint();
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case WM_DESTROY:
            g_shadowPanelHwnd = nullptr;
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void showShadowSettingsPanel(HWND owner) {
    if (g_shadowPanelHwnd && IsWindow(g_shadowPanelHwnd)) {
        ShowWindow(g_shadowPanelHwnd, SW_SHOW);
        SetForegroundWindow(g_shadowPanelHwnd);
        syncShadowPanelLabels(g_shadowPanelHwnd);
        return;
    }
    if (!g_shadowClassReg) {
        WNDCLASSA wc = {};
        wc.lpfnWndProc   = &shadowPanelWndProc;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH));
        wc.lpszClassName = "ReEndoShadowSettingsWnd";
        if (RegisterClassA(&wc)) g_shadowClassReg = true;
    }
    int x = 180, y = 180;
    if (owner && IsWindow(owner)) {
        RECT orc = {}; GetWindowRect(owner, &orc);
        x = orc.left + 80;
        y = orc.top + 80;
    }
    g_shadowPanelHwnd = CreateWindowExA(WS_EX_TOOLWINDOW, "ReEndoShadowSettingsWnd", "Shadow & AO Settings",
                                        WS_POPUP | WS_CLIPCHILDREN, x, y, kShWinW, kShWinH,
                                        owner, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (g_shadowPanelHwnd) {
        ShowWindow(g_shadowPanelHwnd, SW_SHOW);
        UpdateWindow(g_shadowPanelHwnd);
    }
}

static void injectCameraMenuItems(HWND hWnd, HMENU hMainMenu) {
    if (!hMainMenu) return;
    // Only inject into Scene-mode menu (has View -> Save Viewport... or Character menu)
    int charPos = findTopLevelPosForCharacterMenu(hMainMenu);
    if (charPos < 0) return;

    if (GetMenuState(hMainMenu, kCmdCamKeysWindow, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        HMENU camMenu = CreatePopupMenu();
        if (!camMenu) return;
        AppendMenuA(camMenu, MF_STRING, kCmdCamKeysWindow,    "Camera &Keyframes...");
        AppendMenuA(camMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(camMenu, MF_STRING, kCmdCamToggleFreeCam, "&Free Cam (WASD)\tShift+F");
        AppendMenuA(camMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(camMenu, MF_STRING, kCmdCamSetKey,        "Set Camera Keyframe\tShift+K");
        AppendMenuA(camMenu, MF_STRING, kCmdCamTogglePlay,    "Toggle Camera Path\tShift+P");
        AppendMenuA(camMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(camMenu, MF_STRING, kCmdCamDropShake,     "Drop &Impact Shake (Current Frame)");
        AppendMenuA(camMenu, MF_STRING, kCmdCamToggleTrack,   "Smooth &Track Selected Target");

        // Insert top-level "Camera" dropdown right between Character and Environment
        InsertMenuA(hMainMenu, static_cast<UINT>(charPos + 1),
                    MF_BYPOSITION | MF_POPUP | MF_STRING,
                    reinterpret_cast<UINT_PTR>(camMenu), "Ca&mera");
        if (hWnd && IsWindow(hWnd)) DrawMenuBar(hWnd);
    }

    // Add toggleable "Ambient Occlusion" & "Soft Shadows" items to the View menu
    if (GetMenuState(hMainMenu, kCmdToggleSsao, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        HMENU viewMenu = findSubmenuContainingId(hMainMenu, kCmdSaveViewport, nullptr);
        if (viewMenu) {
            AppendMenuA(viewMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuA(viewMenu, MF_STRING | (VkBackend::isSsaoEnabled() ? MF_CHECKED : MF_UNCHECKED),
                        kCmdToggleSsao, "&Ambient Occlusion");
            AppendMenuA(viewMenu, MF_STRING | (VkBackend::isSoftShadowsEnabled() ? MF_CHECKED : MF_UNCHECKED),
                        kCmdToggleShadows, "Soft &Shadows");
            AppendMenuA(viewMenu, MF_STRING, kCmdShadowSettings, "Shadow && AO Se&ttings...");
        }
    }

    // Add "Reset Environment Transform" to the Environment menu (fixes scenes whose Environment root got rotated/offset)
    if (GetMenuState(hMainMenu, kCmdResetEnvXform, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        int topCnt = GetMenuItemCount(hMainMenu);
        for (int i = 0; i < topCnt; ++i) {
            char buf[64] = {};
            if (GetMenuStringA(hMainMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION) > 0) {
                std::string clean;
                for (const char* p = buf; *p; ++p) if (*p != '&') clean.push_back(*p);
                if (_stricmp(clean.c_str(), "Environment") == 0) {
                    HMENU envMenu = GetSubMenu(hMainMenu, i);
                    if (envMenu) {
                        AppendMenuA(envMenu, MF_SEPARATOR, 0, nullptr);
                        AppendMenuA(envMenu, MF_STRING, kCmdShatterTool,    "&Split Box Mass Object...");
                        AppendMenuA(envMenu, MF_STRING, kCmdResetEnvXform,  "Reset Environment &Transform (0,0,0)");
                    }
                    break;
                }
            }
        }
    }

    // Add "Batch MP4 Render Queue..." to the File menu right after Export... (or near bottom before Exit)
    if (GetMenuState(hMainMenu, kCmdBatchRenderQueue, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
        HMENU fileMenu = GetSubMenu(hMainMenu, 0);
        if (fileMenu) {
            int fcnt = GetMenuItemCount(fileMenu);
            int insertPos = (fcnt > 1) ? (fcnt - 1) : fcnt;
            for (int i = 0; i < fcnt; ++i) {
                char buf[96] = {};
                if (GetMenuStringA(fileMenu, static_cast<UINT>(i), buf, static_cast<int>(sizeof(buf)), MF_BYPOSITION) > 0) {
                    std::string clean;
                    for (const char* p = buf; *p; ++p) if (*p != '&') clean.push_back(*p);
                    if (_strnicmp(clean.c_str(), "Export", 6) == 0) {
                        insertPos = i + 1;
                        break;
                    }
                }
            }
            InsertMenuA(fileMenu, static_cast<UINT>(insertPos), MF_BYPOSITION | MF_STRING,
                        kCmdBatchRenderQueue, "Batch MP4 &Render Queue...");
        }
    }
}

static LRESULT CALLBACK mainFrameCamWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC prev = g_origMainWndProc;
    if (msg == WM_COMMAND) {
        UINT id = LOWORD(wParam);
        if (id == kCmdCamKeysWindow)    { showOrFocusCamKeysPanel(hwnd); return 0; }
        if (id == kCmdCamToggleFreeCam) { actionToggleFreeCam(); return 0; }
        if (id == kCmdCamSetKey)        { actionSetKeyframeAtCurrentFrame(); return 0; }
        if (id == kCmdCamTogglePlay)    { actionTogglePlayback(); return 0; }
        if (id == kCmdCamDropShake)     { actionDropImpactShake(); return 0; }
        if (id == kCmdCamToggleTrack)   { actionToggleSmoothTracking(); return 0; }
        if (id == kCmdToggleSsao)       { actionToggleSsao(); return 0; }
        if (id == kCmdToggleShadows)    { actionToggleSoftShadows(); return 0; }
        if (id == kCmdShadowSettings)   { showShadowSettingsPanel(hwnd); return 0; }
        if (id == kCmdShatterTool) {
            EndorphinShatter::showPanel(hwnd);
            return 0;
        }
        if (id == kCmdResetEnvXform) {
            EndorphinEnvGraphics::resetActiveEnvironmentTransform();
            forceViewportRepaint();
            return 0;
        }
        if (id == kCmdBatchRenderQueue) { EndorphinBatchQueue::showOrFocusWindow(hwnd); return 0; }
    } else if (msg == WM_MOUSEWHEEL && (GetAsyncKeyState(VK_CAPITAL) & 0x8000)) {
        short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta != 0) {
            adjustManualFov((delta > 0) ? -2.0f : 2.0f);
            return 0;
        }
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
            mii.fState = MFS_ENABLED | (g_freeCamEnabled ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdCamToggleFreeCam, FALSE, &mii);
            mii.fState = MFS_ENABLED | (g_playbackEnabled ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdCamTogglePlay, FALSE, &mii);
            mii.fState = MFS_ENABLED;
            SetMenuItemInfoA(hPopup, kCmdCamDropShake, FALSE, &mii);
            mii.fState = MFS_ENABLED | (g_trackActive ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdCamToggleTrack, FALSE, &mii);
        }
        if (GetMenuState(hPopup, kCmdToggleSsao, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            MENUITEMINFOA mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_STATE;
            mii.fState = MFS_ENABLED | (VkBackend::isSsaoEnabled() ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdToggleSsao, FALSE, &mii);
            mii.fState = MFS_ENABLED | (VkBackend::isSoftShadowsEnabled() ? MFS_CHECKED : MFS_UNCHECKED);
            SetMenuItemInfoA(hPopup, kCmdToggleShadows, FALSE, &mii);
            mii.fState = MFS_ENABLED;
            SetMenuItemInfoA(hPopup, kCmdShadowSettings, FALSE, &mii);
        }
        if (GetMenuState(hPopup, kCmdBatchRenderQueue, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            MENUITEMINFOA mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_STATE;
            mii.fState = MFS_ENABLED;
            SetMenuItemInfoA(hPopup, kCmdBatchRenderQueue, FALSE, &mii);
        }
        if (GetMenuState(hPopup, kCmdResetEnvXform, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
            MENUITEMINFOA mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_STATE;
            mii.fState = MFS_ENABLED;
            SetMenuItemInfoA(hPopup, kCmdResetEnvXform, FALSE, &mii);
            SetMenuItemInfoA(hPopup, kCmdShatterTool,   FALSE, &mii);
        }
    } else if (msg == WM_NCDESTROY && hwnd == g_mainHwnd) {
        if (g_freeCamGetMsgHook) {
            UnhookWindowsHookEx(g_freeCamGetMsgHook);
            g_freeCamGetMsgHook = nullptr;
        }
        g_freeCamEnabled = false;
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
    if (g_origMainWndProc) {
        g_mainHwnd = hWnd;
        if (!g_freeCamGetMsgHook) {
            DWORD tid = GetWindowThreadProcessId(hWnd, nullptr);
            g_freeCamGetMsgHook = SetWindowsHookExA(WH_GETMESSAGE, &freeCamGetMsgProc, nullptr, tid);
        }
    }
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

    loadSsaoConfig();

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
