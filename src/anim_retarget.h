#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "../third_party/ufbx/ufbx.h"

namespace EndorphinAnimRetarget {

// ============================================================================
// Minimal 3D Vector & Quaternion Math (Right-Handed, Y-Up)
// ============================================================================
struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
    float lenSq() const { return x * x + y * y + z * z; }
    float len() const { return sqrtf(lenSq()); }
    Vec3 normalized() const {
        float l = len();
        return (l > 1e-6f) ? Vec3{ x / l, y / l, z / l } : Vec3{ 0.0f, 0.0f, 0.0f };
    }
};

static inline float dot3(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline Vec3 cross3(const Vec3& a, const Vec3& b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

struct Quat {
    float w = 1.0f, x = 0.0f, y = 0.0f, z = 0.0f;

    static Quat identity() { return { 1.0f, 0.0f, 0.0f, 0.0f }; }

    Quat normalized() const {
        float l = sqrtf(w * w + x * x + y * y + z * z);
        if (l < 1e-8f) return identity();
        return { w / l, x / l, y / l, z / l };
    }

    Quat conjugate() const { return { w, -x, -y, -z }; }

    Quat operator*(const Quat& b) const {
        return {
            w * b.w - x * b.x - y * b.y - z * b.z,
            w * b.x + x * b.w + y * b.z - z * b.y,
            w * b.y - x * b.z + y * b.w + z * b.x,
            w * b.z + x * b.y - y * b.x + z * b.w
        };
    }

    Vec3 rotate(const Vec3& v) const {
        Vec3 qv = { x, y, z };
        Vec3 t = cross3(qv, v) * 2.0f;
        return v + t * w + cross3(qv, t);
    }

    static Quat fromAxisAngle(const Vec3& axis, float rad) {
        Vec3 a = axis.normalized();
        float half = rad * 0.5f;
        float s = sinf(half);
        return { cosf(half), a.x * s, a.y * s, a.z * s };
    }

    static Quat fromTo(const Vec3& fromRaw, const Vec3& toRaw) {
        Vec3 f = fromRaw.normalized();
        Vec3 t = toRaw.normalized();
        if (f.lenSq() < 1e-6f || t.lenSq() < 1e-6f) return identity();
        float d = dot3(f, t);
        if (d > 0.99995f) return identity();
        if (d < -0.99995f) {
            Vec3 ortho = (fabsf(f.x) < 0.8f) ? Vec3{ 1, 0, 0 } : Vec3{ 0, 1, 0 };
            Vec3 ax = cross3(f, ortho).normalized();
            return { 0.0f, ax.x, ax.y, ax.z };
        }
        Vec3 c = cross3(f, t);
        Quat q = { 1.0f + d, c.x, c.y, c.z };
        return q.normalized();
    }

    // Build quaternion from 3x3 column-major rotation matrix (cols c0, c1, c2)
    static Quat fromMat3ColMajor(float m00, float m10, float m20,
                                 float m01, float m11, float m21,
                                 float m02, float m12, float m22) {
        // Normalize columns to strip any scale
        Vec3 c0 = Vec3{ m00, m10, m20 }.normalized();
        Vec3 c1 = Vec3{ m01, m11, m21 }.normalized();
        Vec3 c2 = Vec3{ m02, m12, m22 }.normalized();
        float tr = c0.x + c1.y + c2.z;
        Quat q;
        if (tr > 0.0f) {
            float s = sqrtf(tr + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (c1.z - c2.y) / s;
            q.y = (c2.x - c0.z) / s;
            q.z = (c0.y - c1.x) / s;
        } else if (c0.x > c1.y && c0.x > c2.z) {
            float s = sqrtf(1.0f + c0.x - c1.y - c2.z) * 2.0f;
            q.w = (c1.z - c2.y) / s;
            q.x = 0.25f * s;
            q.y = (c0.y + c1.x) / s;
            q.z = (c2.x + c0.z) / s;
        } else if (c1.y > c2.z) {
            float s = sqrtf(1.0f + c1.y - c0.x - c2.z) * 2.0f;
            q.w = (c2.x - c0.z) / s;
            q.x = (c0.y + c1.x) / s;
            q.y = 0.25f * s;
            q.z = (c1.z + c2.y) / s;
        } else {
            float s = sqrtf(1.0f + c2.z - c0.x - c1.y) * 2.0f;
            q.w = (c0.y - c1.x) / s;
            q.x = (c2.x + c0.z) / s;
            q.y = (c1.z + c2.y) / s;
            q.z = 0.25f * s;
        }
        return q.normalized();
    }

    // Decompose quaternion to intrinsic XYZ Euler angles (degrees) such that R = Rx(rx) * Ry(ry) * Rz(rz)
    // Matches Endorphin BVHIO's "CHANNELS 3 Xrotation Yrotation Zrotation" convention.
    void toEulerXYZDeg(float& rxDeg, float& ryDeg, float& rzDeg) const {
        Quat q = normalized();
        float r00 = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
        float r01 = 2.0f * (q.x * q.y - q.w * q.z);
        float r02 = 2.0f * (q.x * q.z + q.w * q.y);
        float r10 = 2.0f * (q.x * q.y + q.w * q.z);
        float r11 = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);
        float r12 = 2.0f * (q.y * q.z - q.w * q.x);
        float r22 = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);

        float sy = r02;
        if (sy > 1.0f) sy = 1.0f;
        if (sy < -1.0f) sy = -1.0f;
        float ry = asinf(sy);
        float rx = 0.0f, rz = 0.0f;
        if (fabsf(sy) < 0.99999f) {
            rx = atan2f(-r12, r22);
            rz = atan2f(-r01, r00);
        } else {
            rx = atan2f(r10, r11);
            rz = 0.0f;
        }
        static constexpr float kRad2Deg = 57.29577951308232f;
        rxDeg = rx * kRad2Deg;
        ryDeg = ry * kRad2Deg;
        rzDeg = rz * kRad2Deg;
    }
};

// ============================================================================
// Canonical Humanoid Bone Roles
// ============================================================================
enum class HumanBone : int {
    Unknown = -1,
    Hips = 0,
    Spine,
    Spine1,
    Spine2,
    Neck,
    Head,
    LeftShoulder,
    LeftUpperArm,
    LeftLowerArm,
    LeftHand,
    RightShoulder,
    RightUpperArm,
    RightLowerArm,
    RightHand,
    LeftUpperLeg,
    LeftLowerLeg,
    LeftFoot,
    LeftToe,
    RightUpperLeg,
    RightLowerLeg,
    RightFoot,
    RightToe,
    Count
};

// ============================================================================
// Unified Skeleton & Animation Clip Representation
// ============================================================================
struct JointDef {
    std::string name;
    int         parent = -1;
    Vec3        restOffset;             // Local offset from parent in rest pose
    Quat        restLocalRot = Quat::identity();
    bool        isEndSite = false;
    bool        hasPosition = false;    // Root translation channels
    // BVH channel order (if loaded from BVH): 0=Xpos,1=Ypos,2=Zpos,3=Xrot,4=Yrot,5=Zrot
    int         channelCount = 0;
    int         channels[6] = { -1, -1, -1, -1, -1, -1 };
    int         channelBase = 0;
};

struct AnimClip {
    std::vector<JointDef> joints;
    float                 frameTime = 1.0f / 30.0f;
    size_t                frameCount = 0;
    // Per-frame local transforms: [frame * joints.size() + jointIdx]
    std::vector<Vec3>     localPos;
    std::vector<Quat>     localRot;
};

struct TargetSkeleton {
    std::vector<JointDef> joints;
};

// ============================================================================
// Fuzzy Humanoid Bone Name Classifier (Mixamo, UE4/UE5, Unity, Blender/Rigify,
// MotionBuilder/HIK, CMU, EyesJapan, Rokoko, OptiTrack, Biped, Endorphin)
// ============================================================================
static inline std::string normalizeBoneName(const std::string& raw) {
    // Strip namespace prefixes like "mixamorig:", "Character1:", "Armature|"
    size_t sep = raw.find_last_of(":|/");
    std::string s = (sep != std::string::npos) ? raw.substr(sep + 1) : raw;

    // Lowercase and strip common rig prefixes
    std::string low;
    low.reserve(s.size());
    for (char c : s) low.push_back(static_cast<char>(tolower(static_cast<unsigned char>(c))));

    static const char* kPrefixes[] = {
        "mixamorig_", "mixamorig", "bip001_", "bip001 ", "bip01_", "bip01 ",
        "valvebiped_", "valvebiped.", "character1_", "def-", "def_", "org-", "mch-", "jnt_", "bn_"
    };
    for (const char* pre : kPrefixes) {
        size_t plen = strlen(pre);
        if (low.size() > plen && low.compare(0, plen, pre) == 0) {
            low.erase(0, plen);
            break;
        }
    }
    return low;
}

static inline std::string stripNonAlnum(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (isalnum(static_cast<unsigned char>(c))) out.push_back(c);
    }
    return out;
}

// Detect left (-1), right (+1), or center (0) from a normalized bone name
static inline int detectBoneSide(const std::string& norm) {
    if (norm.find("left") != std::string::npos) return -1;
    if (norm.find("right") != std::string::npos) return +1;

    // Token-based L/R detection (e.g. "thigh_l", "l_thigh", "upperarm.l", "l thigh", "lthigh")
    size_t n = norm.size();
    if (n >= 2) {
        if ((norm[0] == 'l' && (norm[1] == '_' || norm[1] == '-' || norm[1] == '.' || norm[1] == ' ')) ||
            (norm[n - 1] == 'l' && (norm[n - 2] == '_' || norm[n - 2] == '-' || norm[n - 2] == '.' || norm[n - 2] == ' '))) {
            return -1;
        }
        if ((norm[0] == 'r' && (norm[1] == '_' || norm[1] == '-' || norm[1] == '.' || norm[1] == ' ')) ||
            (norm[n - 1] == 'r' && (norm[n - 2] == '_' || norm[n - 2] == '-' || norm[n - 2] == '.' || norm[n - 2] == ' '))) {
            return +1;
        }
    }
    // Compact camelCase prefixes: "lthigh", "rthigh", "lhip", "rarm", "lforearm", "lhand", "lfoot", "lcollar", "lclavicle", "lshoulder", "lknee", "lankle", "lelbow", "lwrist"
    static const char* kSideStems[] = {
        "thigh", "upleg", "upperleg", "hip", "leg", "shin", "calf", "lowleg", "lowerleg", "knee",
        "foot", "ankle", "toe", "ball", "collar", "clavicle", "clav", "shoulder",
        "upperarm", "uparm", "arm", "humerus", "forearm", "lowerarm", "lowarm", "elbow", "hand", "wrist"
    };
    std::string compact = stripNonAlnum(norm);
    if (compact.size() >= 4 && (compact[0] == 'l' || compact[0] == 'r')) {
        std::string rest = compact.substr(1);
        for (const char* stem : kSideStems) {
            if (rest.find(stem) == 0) {
                return (compact[0] == 'l') ? -1 : +1;
            }
        }
    }
    return 0;
}

static inline bool containsAny(const std::string& s, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (s.find(list[i]) != std::string::npos) return true;
    }
    return false;
}

// Classify a single bone name into a HumanBone role (with optional EyesJapan/CMU collar+shoulder flag)
static inline HumanBone classifyBoneName(const std::string& rawName, bool hasCollarAndShoulder) {
    std::string norm = normalizeBoneName(rawName);
    std::string c = stripNonAlnum(norm);
    if (c.empty()) return HumanBone::Unknown;

    // Ignore finger / twist / roll / helper / IK / end bones
    static const char* kIgnore[] = {
        "thumb", "index", "middle", "ring", "pinky", "little", "finger",
        "twist", "roll", "ik", "pole", "target", "end", "nub", "eye", "jaw", "tongue", "hair", "weapon", "prop", "cloth"
    };
    for (const char* ig : kIgnore) {
        if (c.find(ig) != std::string::npos) return HumanBone::Unknown;
    }

    int side = detectBoneSide(norm);

    if (side == 0) {
        if (c == "hips" || c == "pelvis" || c == "hip" || c == "root" || c == "cog" || c == "center" || c == "waist") {
            return HumanBone::Hips;
        }
        if (c.find("head") != std::string::npos) return HumanBone::Head;
        if (c.find("neck") != std::string::npos) return HumanBone::Neck;
        if (c.find("upperchest") != std::string::npos || c == "chest2" || c == "spine2" || c == "spine03" || c == "spine3" || c == "upperspine" || c == "upperback" || c == "thorax") {
            return HumanBone::Spine2;
        }
        if (c == "chest" || c == "spine1" || c == "spine02" || c == "midspine" || c == "torso" || c == "ribcage" || c == "abdomen2") {
            return HumanBone::Spine1;
        }
        if (c.find("spine") != std::string::npos || c.find("abdomen") != std::string::npos || c.find("lowerback") != std::string::npos || c.find("lumbar") != std::string::npos) {
            return HumanBone::Spine;
        }
        return HumanBone::Unknown;
    }

    const bool isLeft = (side < 0);

    // Legs
    if (c.find("toe") != std::string::npos || c.find("ball") != std::string::npos) {
        return isLeft ? HumanBone::LeftToe : HumanBone::RightToe;
    }
    if (c.find("foot") != std::string::npos || c.find("ankle") != std::string::npos) {
        return isLeft ? HumanBone::LeftFoot : HumanBone::RightFoot;
    }
    if (c.find("knee") != std::string::npos || c.find("shin") != std::string::npos ||
        c.find("calf") != std::string::npos || c.find("lowerleg") != std::string::npos ||
        c.find("lowleg") != std::string::npos || c.find("leg") != std::string::npos) {
        // Distinguish UpperLeg vs LowerLeg ("upleg"/"upperleg"/"thigh" -> UpperLeg)
        if (c.find("upleg") != std::string::npos || c.find("upperleg") != std::string::npos ||
            c.find("thigh") != std::string::npos) {
            return isLeft ? HumanBone::LeftUpperLeg : HumanBone::RightUpperLeg;
        }
        return isLeft ? HumanBone::LeftLowerLeg : HumanBone::RightLowerLeg;
    }
    if (c.find("thigh") != std::string::npos || c.find("hip") != std::string::npos || c.find("femur") != std::string::npos) {
        return isLeft ? HumanBone::LeftUpperLeg : HumanBone::RightUpperLeg;
    }

    // Arms
    if (c.find("hand") != std::string::npos || c.find("wrist") != std::string::npos) {
        return isLeft ? HumanBone::LeftHand : HumanBone::RightHand;
    }
    if (c.find("forearm") != std::string::npos || c.find("lowerarm") != std::string::npos ||
        c.find("lowarm") != std::string::npos || c.find("elbow") != std::string::npos) {
        return isLeft ? HumanBone::LeftLowerArm : HumanBone::RightLowerArm;
    }
    if (c.find("collar") != std::string::npos || c.find("clav") != std::string::npos) {
        return isLeft ? HumanBone::LeftShoulder : HumanBone::RightShoulder;
    }
    if (c.find("upperarm") != std::string::npos || c.find("uparm") != std::string::npos ||
        c.find("humerus") != std::string::npos) {
        return isLeft ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm;
    }
    if (c.find("shoulder") != std::string::npos) {
        if (hasCollarAndShoulder) {
            return isLeft ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm;
        }
        return isLeft ? HumanBone::LeftShoulder : HumanBone::RightShoulder;
    }
    if (c.find("arm") != std::string::npos) {
        return isLeft ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm;
    }

    return HumanBone::Unknown;
}

// Compute rest-pose world positions for all joints
static inline void computeRestWorldPositions(const std::vector<JointDef>& joints,
                                             std::vector<Vec3>& outPos,
                                             std::vector<Quat>& outRot) {
    const size_t n = joints.size();
    outPos.resize(n);
    outRot.resize(n);
    for (size_t i = 0; i < n; ++i) {
        int p = joints[i].parent;
        if (p < 0 || static_cast<size_t>(p) >= i) {
            outPos[i] = joints[i].restOffset;
            outRot[i] = joints[i].restLocalRot.normalized();
        } else {
            outPos[i] = outPos[p] + outRot[p].rotate(joints[i].restOffset);
            outRot[i] = (outRot[p] * joints[i].restLocalRot).normalized();
        }
    }
}

// Map every HumanBone role to a joint index (-1 if absent) in `joints`
static inline void mapSkeletonToHumanoid(const std::vector<JointDef>& joints,
                                         int outRoleToJoint[static_cast<int>(HumanBone::Count)]) {
    for (int r = 0; r < static_cast<int>(HumanBone::Count); ++r) outRoleToJoint[r] = -1;
    if (joints.empty()) return;

    // Detect EyesJapan / CMU naming convention (has Collar AND Shoulder, no UpperArm/Arm)
    bool hasCollar = false, hasShoulder = false, hasUpperArm = false;
    for (const auto& j : joints) {
        if (j.isEndSite) continue;
        std::string c = stripNonAlnum(normalizeBoneName(j.name));
        if (c.find("collar") != std::string::npos || c.find("clav") != std::string::npos) hasCollar = true;
        if (c.find("shoulder") != std::string::npos) hasShoulder = true;
        if (c.find("upperarm") != std::string::npos || c.find("uparm") != std::string::npos ||
            (c.find("arm") != std::string::npos && c.find("forearm") == std::string::npos && c.find("lowerarm") == std::string::npos)) {
            hasUpperArm = true;
        }
    }
    bool collarAndShoulder = hasCollar && hasShoulder && !hasUpperArm;

    // Pass 1: Name-based classification
    for (size_t i = 0; i < joints.size(); ++i) {
        if (joints[i].isEndSite) continue;
        HumanBone role = classifyBoneName(joints[i].name, collarAndShoulder);
        if (role != HumanBone::Unknown) {
            int ri = static_cast<int>(role);
            if (outRoleToJoint[ri] == -1) {
                outRoleToJoint[ri] = static_cast<int>(i);
            }
        }
    }

    // Ensure root joint is mapped to Hips if Hips wasn't matched by name
    if (outRoleToJoint[static_cast<int>(HumanBone::Hips)] == -1) {
        for (size_t i = 0; i < joints.size(); ++i) {
            if (!joints[i].isEndSite && joints[i].parent < 0) {
                outRoleToJoint[static_cast<int>(HumanBone::Hips)] = static_cast<int>(i);
                break;
            }
        }
    }

    // If a skeleton has Shoulder mapped but NO UpperArm (e.g. a 3-bone arm named Shoulder->Elbow->Wrist),
    // promote Shoulder to UpperArm!
    auto promoteShoulderIfNoUpper = [&](HumanBone sh, HumanBone ua) {
        int sIdx = static_cast<int>(sh), uIdx = static_cast<int>(ua);
        if (outRoleToJoint[sIdx] != -1 && outRoleToJoint[uIdx] == -1) {
            outRoleToJoint[uIdx] = outRoleToJoint[sIdx];
            outRoleToJoint[sIdx] = -1;
        }
    };
    promoteShoulderIfNoUpper(HumanBone::LeftShoulder, HumanBone::LeftUpperArm);
    promoteShoulderIfNoUpper(HumanBone::RightShoulder, HumanBone::RightUpperArm);

    // Pass 2: Structural fallback if fewer than 6 core bones matched by name
    int matchedCount = 0;
    for (int r = 0; r < static_cast<int>(HumanBone::Count); ++r) {
        if (outRoleToJoint[r] != -1) matchedCount++;
    }
    if (matchedCount >= 6) return;

    std::vector<Vec3> wPos;
    std::vector<Quat> wRot;
    computeRestWorldPositions(joints, wPos, wRot);

    // Build adjacency list
    std::vector<std::vector<int>> children(joints.size());
    for (size_t i = 0; i < joints.size(); ++i) {
        if (!joints[i].isEndSite && joints[i].parent >= 0) {
            children[joints[i].parent].push_back(static_cast<int>(i));
        }
    }

    int hips = outRoleToJoint[static_cast<int>(HumanBone::Hips)];
    if (hips < 0) return;

    // Identify 2 leg chains (descending from hips) and 1 spine chain (ascending from hips)
    std::vector<int> legs;
    int spineStart = -1;
    for (int ch : children[hips]) {
        // Walk down to check whether chain goes downward (leg) or upward (spine)
        int cur = ch;
        float minY = wPos[cur].y, maxY = wPos[cur].y;
        for (int step = 0; step < 4 && !children[cur].empty(); ++step) {
            cur = children[cur][0];
            if (wPos[cur].y < minY) minY = wPos[cur].y;
            if (wPos[cur].y > maxY) maxY = wPos[cur].y;
        }
        if (minY < wPos[hips].y - 0.1f) {
            legs.push_back(ch);
        } else if (maxY > wPos[hips].y + 0.05f && spineStart < 0) {
            spineStart = ch;
        }
    }

    if (legs.size() == 2) {
        int leftLeg = (wPos[legs[0]].x >= wPos[legs[1]].x) ? legs[0] : legs[1];
        int rightLeg = (leftLeg == legs[0]) ? legs[1] : legs[0];
        auto assignLeg = [&](int start, HumanBone up, HumanBone lo, HumanBone ft) {
            int j0 = start;
            int j1 = (!children[j0].empty()) ? children[j0][0] : -1;
            int j2 = (j1 >= 0 && !children[j1].empty()) ? children[j1][0] : -1;
            if (outRoleToJoint[static_cast<int>(up)] == -1) outRoleToJoint[static_cast<int>(up)] = j0;
            if (j1 >= 0 && outRoleToJoint[static_cast<int>(lo)] == -1) outRoleToJoint[static_cast<int>(lo)] = j1;
            if (j2 >= 0 && outRoleToJoint[static_cast<int>(ft)] == -1) outRoleToJoint[static_cast<int>(ft)] = j2;
        };
        assignLeg(leftLeg, HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, HumanBone::LeftFoot);
        assignLeg(rightLeg, HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, HumanBone::RightFoot);
    }

    if (spineStart >= 0) {
        int cur = spineStart;
        std::vector<int> torso;
        int branchNode = -1;
        while (cur >= 0) {
            torso.push_back(cur);
            if (children[cur].size() >= 3) {
                branchNode = cur;
                break;
            }
            if (children[cur].size() == 1) cur = children[cur][0];
            else break;
        }
        if (!torso.empty() && outRoleToJoint[static_cast<int>(HumanBone::Spine)] == -1) {
            outRoleToJoint[static_cast<int>(HumanBone::Spine)] = torso[0];
        }
        if (torso.size() >= 2 && outRoleToJoint[static_cast<int>(HumanBone::Spine1)] == -1) {
            outRoleToJoint[static_cast<int>(HumanBone::Spine1)] = torso[torso.size() / 2];
        }
        if (torso.size() >= 3 && outRoleToJoint[static_cast<int>(HumanBone::Spine2)] == -1) {
            outRoleToJoint[static_cast<int>(HumanBone::Spine2)] = torso.back();
        }
        if (branchNode >= 0) {
            std::vector<int> br = children[branchNode];
            std::sort(br.begin(), br.end(), [&](int a, int b) { return wPos[a].x > wPos[b].x; });
            // Leftmost (+X) = left arm, middle = neck->head, rightmost (-X) = right arm
            auto assignArm = [&](int start, HumanBone sh, HumanBone ua, HumanBone la, HumanBone hd) {
                std::vector<int> chain;
                int c = start;
                while (c >= 0 && chain.size() < 4) {
                    chain.push_back(c);
                    c = (!children[c].empty()) ? children[c][0] : -1;
                }
                if (chain.size() >= 4) {
                    outRoleToJoint[static_cast<int>(sh)] = chain[0];
                    outRoleToJoint[static_cast<int>(ua)] = chain[1];
                    outRoleToJoint[static_cast<int>(la)] = chain[2];
                    outRoleToJoint[static_cast<int>(hd)] = chain[3];
                } else if (chain.size() == 3) {
                    outRoleToJoint[static_cast<int>(ua)] = chain[0];
                    outRoleToJoint[static_cast<int>(la)] = chain[1];
                    outRoleToJoint[static_cast<int>(hd)] = chain[2];
                }
            };
            if (br.size() >= 3) {
                assignArm(br.front(), HumanBone::LeftShoulder, HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, HumanBone::LeftHand);
                assignArm(br.back(), HumanBone::RightShoulder, HumanBone::RightUpperArm, HumanBone::RightLowerArm, HumanBone::RightHand);
                int nk = br[br.size() / 2];
                if (outRoleToJoint[static_cast<int>(HumanBone::Neck)] == -1) outRoleToJoint[static_cast<int>(HumanBone::Neck)] = nk;
                if (!children[nk].empty() && outRoleToJoint[static_cast<int>(HumanBone::Head)] == -1) {
                    outRoleToJoint[static_cast<int>(HumanBone::Head)] = children[nk][0];
                }
            }
        }
    }
}

// ============================================================================
// BVH Loader (Handles any channel order, tabs/spaces, CRLF/LF, End Sites)
// ============================================================================
static inline bool loadBvhFile(const std::string& path, AnimClip& outClip) {
    outClip = {};
    FILE* fp = nullptr;
    if (fopen_s(&fp, path.c_str(), "rb") != 0 || !fp) return false;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 128L * 1024 * 1024) { fclose(fp); return false; }

    std::string text(static_cast<size_t>(fsz), '\0');
    size_t got = fread(&text[0], 1, static_cast<size_t>(fsz), fp);
    fclose(fp);
    text.resize(got);

    const char* p = text.c_str();
    const char* end = p + text.size();

    auto skipWs = [&]() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    };
    auto nextToken = [&](std::string& tok) -> bool {
        skipWs();
        if (p >= end) return false;
        const char* s = p;
        while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
        tok.assign(s, static_cast<size_t>(p - s));
        return true;
    };
    auto nextFloat = [&](float& val) -> bool {
        skipWs();
        if (p >= end) return false;
        char* np = nullptr;
        val = strtof(p, &np);
        if (np == p) return false;
        p = np;
        return true;
    };

    std::string tok;
    if (!nextToken(tok) || _stricmp(tok.c_str(), "HIERARCHY") != 0) return false;

    std::vector<int> parentStack;
    int totalChannels = 0;
    bool inMotion = false;

    while (nextToken(tok)) {
        if (_stricmp(tok.c_str(), "MOTION") == 0) {
            inMotion = true;
            break;
        }
        if (_stricmp(tok.c_str(), "ROOT") == 0 || _stricmp(tok.c_str(), "JOINT") == 0) {
            // Read rest of line as joint name (handles spaces in joint names!)
            while (p < end && (*p == ' ' || *p == '\t')) ++p;
            const char* nameStart = p;
            while (p < end && *p != '\r' && *p != '\n' && *p != '{') ++p;
            std::string jname(nameStart, static_cast<size_t>(p - nameStart));
            while (!jname.empty() && (jname.back() == ' ' || jname.back() == '\t')) jname.pop_back();

            JointDef jd;
            jd.name = jname;
            jd.parent = parentStack.empty() ? -1 : parentStack.back();
            jd.isEndSite = false;
            int idx = static_cast<int>(outClip.joints.size());
            outClip.joints.push_back(jd);

            if (!nextToken(tok) || tok != "{") return false;
            parentStack.push_back(idx);
        } else if (_stricmp(tok.c_str(), "End") == 0) {
            nextToken(tok); // "Site"
            JointDef jd;
            jd.name = "EndSite";
            jd.parent = parentStack.empty() ? -1 : parentStack.back();
            jd.isEndSite = true;
            int idx = static_cast<int>(outClip.joints.size());
            outClip.joints.push_back(jd);

            if (!nextToken(tok) || tok != "{") return false;
            parentStack.push_back(idx);
        } else if (_stricmp(tok.c_str(), "OFFSET") == 0) {
            if (parentStack.empty()) return false;
            float ox = 0, oy = 0, oz = 0;
            if (!nextFloat(ox) || !nextFloat(oy) || !nextFloat(oz)) return false;
            outClip.joints[parentStack.back()].restOffset = { ox, oy, oz };
        } else if (_stricmp(tok.c_str(), "CHANNELS") == 0) {
            if (parentStack.empty()) return false;
            float cf = 0;
            if (!nextFloat(cf)) return false;
            int cnt = static_cast<int>(cf);
            if (cnt < 0 || cnt > 6) return false;
            JointDef& jd = outClip.joints[parentStack.back()];
            jd.channelCount = cnt;
            jd.channelBase = totalChannels;
            totalChannels += cnt;
            for (int c = 0; c < cnt; ++c) {
                if (!nextToken(tok)) return false;
                if (_stricmp(tok.c_str(), "Xposition") == 0) { jd.channels[c] = 0; jd.hasPosition = true; }
                else if (_stricmp(tok.c_str(), "Yposition") == 0) { jd.channels[c] = 1; jd.hasPosition = true; }
                else if (_stricmp(tok.c_str(), "Zposition") == 0) { jd.channels[c] = 2; jd.hasPosition = true; }
                else if (_stricmp(tok.c_str(), "Xrotation") == 0) jd.channels[c] = 3;
                else if (_stricmp(tok.c_str(), "Yrotation") == 0) jd.channels[c] = 4;
                else if (_stricmp(tok.c_str(), "Zrotation") == 0) jd.channels[c] = 5;
            }
        } else if (tok == "}") {
            if (!parentStack.empty()) parentStack.pop_back();
        }
    }

    if (!inMotion || outClip.joints.empty() || totalChannels == 0) return false;

    // Parse "Frames: N" and "Frame Time: dt"
    size_t frames = 0;
    float frameTime = 1.0f / 30.0f;
    while (nextToken(tok)) {
        if (_stricmp(tok.c_str(), "Frames:") == 0) {
            float nf = 0;
            if (!nextFloat(nf)) return false;
            frames = static_cast<size_t>(nf);
        } else if (_stricmp(tok.c_str(), "Frame") == 0) {
            nextToken(tok); // "Time:"
            if (!nextFloat(frameTime)) return false;
            break;
        }
    }
    if (frames == 0) return false;
    if (frameTime <= 1e-5f || frameTime > 1.0f) frameTime = 1.0f / 30.0f;

    outClip.frameTime = frameTime;
    outClip.frameCount = frames;
    const size_t nj = outClip.joints.size();
    outClip.localPos.resize(frames * nj);
    outClip.localRot.resize(frames * nj, Quat::identity());

    std::vector<float> row(static_cast<size_t>(totalChannels));
    static constexpr float kDeg2Rad = 0.017453292519943295f;

    size_t actualFrames = 0;
    for (size_t f = 0; f < frames; ++f) {
        bool rowOk = true;
        for (int c = 0; c < totalChannels; ++c) {
            if (!nextFloat(row[c])) { rowOk = false; break; }
        }
        if (!rowOk) break;
        actualFrames++;

        for (size_t j = 0; j < nj; ++j) {
            const JointDef& jd = outClip.joints[j];
            Vec3 pos = jd.restOffset;
            Quat q = Quat::identity();
            for (int c = 0; c < jd.channelCount; ++c) {
                float v = row[jd.channelBase + c];
                switch (jd.channels[c]) {
                    case 0: pos.x = v; break;
                    case 1: pos.y = v; break;
                    case 2: pos.z = v; break;
                    case 3: q = q * Quat::fromAxisAngle({ 1, 0, 0 }, v * kDeg2Rad); break;
                    case 4: q = q * Quat::fromAxisAngle({ 0, 1, 0 }, v * kDeg2Rad); break;
                    case 5: q = q * Quat::fromAxisAngle({ 0, 0, 1 }, v * kDeg2Rad); break;
                    default: break;
                }
            }
            outClip.localPos[f * nj + j] = pos;
            outClip.localRot[f * nj + j] = q.normalized();
        }
    }

    if (actualFrames == 0) return false;
    outClip.frameCount = actualFrames;
    outClip.localPos.resize(actualFrames * nj);
    outClip.localRot.resize(actualFrames * nj);
    return true;
}

// ============================================================================
// FBX Loader via MIT-licensed ufbx (Binary & ASCII FBX 3.0 - 7.7)
// ============================================================================
static inline bool loadFbxFile(const std::string& path, AnimClip& outClip) {
    outClip = {};
    ufbx_load_opts opts = {};
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;
    opts.ignore_geometry = true;
    opts.ignore_embedded = true;

    ufbx_error err = {};
    ufbx_scene* scene = ufbx_load_file(path.c_str(), &opts, &err);
    if (!scene) return false;

    // Collect skeleton/bone nodes (prefer actual ufbx_bone nodes; fallback to all non-root transform nodes)
    std::vector<const ufbx_node*> skelNodes;
    std::unordered_map<const ufbx_node*, int> nodeToIdx;

    auto addNodeRec = [&](auto&& self, const ufbx_node* node, int parentIdx, bool includeAll) -> void {
        if (!node) return;
        bool isBone = (node->bone != nullptr) ||
                      (node->attrib_type == UFBX_ELEMENT_BONE) ||
                      includeAll;
        int myIdx = parentIdx;
        if (!node->is_root && isBone) {
            JointDef jd;
            jd.name = std::string(node->name.data, node->name.length);
            jd.parent = parentIdx;
            jd.isEndSite = false;
            jd.hasPosition = (parentIdx < 0);

            // Compute rest local transform relative to parentIdx
            ufbx_matrix m = node->node_to_parent;
            if (parentIdx < 0) {
                m = node->node_to_world;
            }
            jd.restOffset = { static_cast<float>(m.m03), static_cast<float>(m.m13), static_cast<float>(m.m23) };
            jd.restLocalRot = Quat::fromMat3ColMajor(
                static_cast<float>(m.m00), static_cast<float>(m.m10), static_cast<float>(m.m20),
                static_cast<float>(m.m01), static_cast<float>(m.m11), static_cast<float>(m.m21),
                static_cast<float>(m.m02), static_cast<float>(m.m12), static_cast<float>(m.m22));

            myIdx = static_cast<int>(outClip.joints.size());
            outClip.joints.push_back(jd);
            skelNodes.push_back(node);
            nodeToIdx[node] = myIdx;
        }
        for (size_t i = 0; i < node->children.count; ++i) {
            self(self, node->children.data[i], myIdx, includeAll);
        }
    };

    addNodeRec(addNodeRec, scene->root_node, -1, false);
    if (outClip.joints.size() < 5) {
        outClip.joints.clear();
        skelNodes.clear();
        nodeToIdx.clear();
        addNodeRec(addNodeRec, scene->root_node, -1, true);
    }

    if (outClip.joints.empty()) {
        ufbx_free_scene(scene);
        return false;
    }

    // Pick best animation stack (first stack with non-zero duration)
    const ufbx_anim_stack* stack = nullptr;
    for (size_t i = 0; i < scene->anim_stacks.count; ++i) {
        const ufbx_anim_stack* st = scene->anim_stacks.data[i];
        if (!stack || (st->time_end - st->time_begin) > (stack->time_end - stack->time_begin)) {
            stack = st;
        }
    }

    double tBegin = stack ? stack->time_begin : 0.0;
    double tEnd   = stack ? stack->time_end   : 0.0;
    double fps    = (scene->settings.frames_per_second > 1.0 && scene->settings.frames_per_second <= 240.0)
                    ? scene->settings.frames_per_second : 30.0;
    double dt     = 1.0 / fps;
    size_t nFrames = (tEnd > tBegin) ? (static_cast<size_t>(floor((tEnd - tBegin) * fps + 0.5)) + 1) : 1;
    if (nFrames > 36000) nFrames = 36000; // Cap at 20 minutes @ 30fps

    const ufbx_anim* anim = stack ? stack->anim : scene->anim;
    const size_t nj = outClip.joints.size();
    outClip.frameTime = static_cast<float>(dt);
    outClip.frameCount = nFrames;
    outClip.localPos.resize(nFrames * nj);
    outClip.localRot.resize(nFrames * nj, Quat::identity());

    // Sample world transforms at each frame via ufbx_evaluate_transform / ufbx_evaluate_scene
    std::vector<Vec3> frameWPos(nj);
    std::vector<Quat> frameWRot(nj);
    for (size_t f = 0; f < nFrames; ++f) {
        double t = tBegin + static_cast<double>(f) * dt;
        ufbx_evaluate_opts evalOpts = {};
        evalOpts.evaluate_skinning = false;
        evalOpts.evaluate_caches = false;
        ufbx_scene* evalScene = ufbx_evaluate_scene(scene, anim, t, &evalOpts, nullptr);
        if (!evalScene) {
            for (size_t j = 0; j < nj; ++j) {
                outClip.localPos[f * nj + j] = outClip.joints[j].restOffset;
                outClip.localRot[f * nj + j] = outClip.joints[j].restLocalRot;
            }
            continue;
        }
        for (size_t j = 0; j < nj; ++j) {
            uint32_t elemId = skelNodes[j]->element_id;
            const ufbx_node* en = (elemId < evalScene->elements.count)
                                  ? ufbx_as_node(evalScene->elements.data[elemId]) : nullptr;
            if (en) {
                const ufbx_matrix& m = en->node_to_world;
                frameWPos[j] = { static_cast<float>(m.m03), static_cast<float>(m.m13), static_cast<float>(m.m23) };
                frameWRot[j] = Quat::fromMat3ColMajor(
                    static_cast<float>(m.m00), static_cast<float>(m.m10), static_cast<float>(m.m20),
                    static_cast<float>(m.m01), static_cast<float>(m.m11), static_cast<float>(m.m21),
                    static_cast<float>(m.m02), static_cast<float>(m.m12), static_cast<float>(m.m22));
            } else {
                frameWPos[j] = { 0, 0, 0 };
                frameWRot[j] = Quat::identity();
            }
        }
        for (size_t j = 0; j < nj; ++j) {
            int p = outClip.joints[j].parent;
            if (p < 0) {
                outClip.localPos[f * nj + j] = frameWPos[j];
                outClip.localRot[f * nj + j] = frameWRot[j];
            } else {
                Quat invP = frameWRot[p].conjugate();
                outClip.localPos[f * nj + j] = invP.rotate(frameWPos[j] - frameWPos[p]);
                outClip.localRot[f * nj + j] = (invP * frameWRot[j]).normalized();
            }
        }
        ufbx_free_scene(evalScene);
    }

    ufbx_free_scene(scene);
    return true;
}

// ============================================================================
// World-Space Quaternion Rest-Pose Delta Retargeter -> Endorphin Native BVH
// ============================================================================
struct RetargetReport {
    bool   success = false;
    int    mappedBones = 0;
    size_t frameCount = 0;
    float  scaleFactor = 1.0f;
    bool   wasZUp = false;
    bool   wasFlippedZ = false;
};

// Check if a source clip already matches the target Endorphin skeleton natively (exact bone names)
static inline bool isAlreadyMatchingTargetSkeleton(const AnimClip& src, const TargetSkeleton& dst) {
    if (src.joints.empty() || dst.joints.empty()) return false;
    int dstReal = 0, exactMatches = 0;
    for (const auto& dj : dst.joints) {
        if (dj.isEndSite) continue;
        dstReal++;
        for (const auto& sj : src.joints) {
            if (!sj.isEndSite && _stricmp(sj.name.c_str(), dj.name.c_str()) == 0) {
                exactMatches++;
                break;
            }
        }
    }
    return (dstReal >= 5) && (exactMatches * 10 >= dstReal * 7);
}

// Helper: find primary bone direction vector (joint -> child joint) in rest pose
static inline Vec3 computeBoneRestDir(const std::vector<JointDef>& joints,
                                      const std::vector<Vec3>& wPos,
                                      int jointIdx,
                                      int preferredChildIdx) {
    if (jointIdx < 0 || static_cast<size_t>(jointIdx) >= joints.size()) return { 0, 0, 0 };
    if (preferredChildIdx >= 0 && static_cast<size_t>(preferredChildIdx) < joints.size()) {
        Vec3 d = wPos[preferredChildIdx] - wPos[jointIdx];
        if (d.lenSq() > 1e-6f) return d.normalized();
    }
    // Otherwise average direct children
    Vec3 sum = { 0, 0, 0 };
    int cnt = 0;
    for (size_t i = 0; i < joints.size(); ++i) {
        if (joints[i].parent == jointIdx) {
            Vec3 d = wPos[i] - wPos[jointIdx];
            if (d.lenSq() > 1e-6f) {
                sum = sum + d;
                cnt++;
            }
        }
    }
    return (cnt > 0) ? sum.normalized() : Vec3{ 0, 0, 0 };
}

static inline bool retargetAndWriteBvh(const AnimClip& srcIn,
                                       const TargetSkeleton& dst,
                                       const std::string& outBvhPath,
                                       RetargetReport* outReport = nullptr) {
    RetargetReport rep = {};
    if (srcIn.joints.empty() || srcIn.frameCount == 0 || dst.joints.empty()) {
        if (outReport) *outReport = rep;
        return false;
    }

    int srcRole[static_cast<int>(HumanBone::Count)];
    int dstRole[static_cast<int>(HumanBone::Count)];
    mapSkeletonToHumanoid(srcIn.joints, srcRole);
    mapSkeletonToHumanoid(dst.joints, dstRole);

    // Spine fallback mapping: if one side has fewer spine bones than the other, share the nearest spine bone
    auto fillSpineFallbacks = [](int role[static_cast<int>(HumanBone::Count)]) {
        int s0 = role[static_cast<int>(HumanBone::Spine)];
        int s1 = role[static_cast<int>(HumanBone::Spine1)];
        int s2 = role[static_cast<int>(HumanBone::Spine2)];
        if (s0 < 0 && s1 >= 0) s0 = s1;
        if (s0 < 0 && s2 >= 0) s0 = s2;
        if (s1 < 0 && s2 >= 0) s1 = s2;
        if (s1 < 0 && s0 >= 0) s1 = s0;
        if (s2 < 0 && s1 >= 0) s2 = s1;
        role[static_cast<int>(HumanBone::Spine)]  = s0;
        role[static_cast<int>(HumanBone::Spine1)] = s1;
        role[static_cast<int>(HumanBone::Spine2)] = s2;
    };
    fillSpineFallbacks(srcRole);

    // Map each target joint index -> source joint index (-1 if unmapped) & role
    const size_t nSrc = srcIn.joints.size();
    const size_t nDst = dst.joints.size();
    std::vector<int> dstToSrc(nDst, -1);
    std::vector<HumanBone> dstJointRole(nDst, HumanBone::Unknown);

    for (int r = 0; r < static_cast<int>(HumanBone::Count); ++r) {
        if (dstRole[r] >= 0 && srcRole[r] >= 0) {
            dstToSrc[dstRole[r]] = srcRole[r];
            dstJointRole[dstRole[r]] = static_cast<HumanBone>(r);
            rep.mappedBones++;
        }
    }
    if (rep.mappedBones < 3) {
        if (outReport) *outReport = rep;
        return false;
    }

    // 1. Compute rest-pose world transforms for source & target
    std::vector<Vec3> srcRestWPos, dstRestWPos;
    std::vector<Quat> srcRestWRot, dstRestWRot;
    computeRestWorldPositions(srcIn.joints, srcRestWPos, srcRestWRot);
    computeRestWorldPositions(dst.joints,   dstRestWPos, dstRestWRot);

    // Detect Z-up in source BVH rest pose (if Z span > 1.4x Y span)
    Vec3 sMin = { 1e30f, 1e30f, 1e30f }, sMax = { -1e30f, -1e30f, -1e30f };
    for (const auto& p : srcRestWPos) {
        if (p.x < sMin.x) sMin.x = p.x; if (p.x > sMax.x) sMax.x = p.x;
        if (p.y < sMin.y) sMin.y = p.y; if (p.y > sMax.y) sMax.y = p.y;
        if (p.z < sMin.z) sMin.z = p.z; if (p.z > sMax.z) sMax.z = p.z;
    }
    Quat worldFix = Quat::identity();
    if ((sMax.z - sMin.z) > (sMax.y - sMin.y) * 1.4f && (sMax.z - sMin.z) > 0.1f) {
        rep.wasZUp = true;
        worldFix = Quat::fromAxisAngle({ 1, 0, 0 }, -1.57079632679f); // -90 deg X: +Z -> +Y
    }

    // Apply worldFix to rest positions/rotations and check Left vs Right X sign (Endorphin faces +Z -> Left=+X, Right=-X)
    for (size_t i = 0; i < nSrc; ++i) {
        srcRestWPos[i] = worldFix.rotate(srcRestWPos[i]);
        srcRestWRot[i] = (worldFix * srcRestWRot[i]).normalized();
    }
    int sL = srcRole[static_cast<int>(HumanBone::LeftUpperLeg)];
    int sR = srcRole[static_cast<int>(HumanBone::RightUpperLeg)];
    int dL = dstRole[static_cast<int>(HumanBone::LeftUpperLeg)];
    int dR = dstRole[static_cast<int>(HumanBone::RightUpperLeg)];
    if (sL >= 0 && sR >= 0 && dL >= 0 && dR >= 0) {
        float srcLR = srcRestWPos[sL].x - srcRestWPos[sR].x;
        float dstLR = dstRestWPos[dL].x - dstRestWPos[dR].x;
        if (srcLR * dstLR < -1e-4f) {
            rep.wasFlippedZ = true;
            Quat flipY = Quat::fromAxisAngle({ 0, 1, 0 }, 3.14159265359f);
            worldFix = (flipY * worldFix).normalized();
            for (size_t i = 0; i < nSrc; ++i) {
                srcRestWPos[i] = flipY.rotate(srcRestWPos[i]);
                srcRestWRot[i] = (flipY * srcRestWRot[i]).normalized();
            }
        }
    }

    // Compute hip-height scale ratio (source -> target)
    auto estimateHipHeight = [](const std::vector<Vec3>& wPos, const int role[static_cast<int>(HumanBone::Count)]) -> float {
        int h = role[static_cast<int>(HumanBone::Hips)];
        int lf = role[static_cast<int>(HumanBone::LeftFoot)];
        int rf = role[static_cast<int>(HumanBone::RightFoot)];
        if (h >= 0 && lf >= 0 && rf >= 0) {
            float footY = 0.5f * (wPos[lf].y + wPos[rf].y);
            float d = fabsf(wPos[h].y - footY);
            if (d > 1e-3f) return d;
        }
        float minY = 1e30f, maxY = -1e30f;
        for (const auto& p : wPos) {
            if (p.y < minY) minY = p.y;
            if (p.y > maxY) maxY = p.y;
        }
        float span = maxY - minY;
        return (span > 1e-3f) ? (span * 0.53f) : 1.0f;
    };
    float srcHipH = estimateHipHeight(srcRestWPos, srcRole);
    float dstHipH = estimateHipHeight(dstRestWPos, dstRole);
    float posScale = (srcHipH > 1e-4f) ? (dstHipH / srcHipH) : 1.0f;
    rep.scaleFactor = posScale;

    // 2. Compute per-bone rest-pose alignment correction Q_align (aligns A-pose / arms-down -> Target T-pose)
    auto preferredChildRole = [](HumanBone r) -> HumanBone {
        switch (r) {
            case HumanBone::LeftUpperArm:  return HumanBone::LeftLowerArm;
            case HumanBone::LeftLowerArm:  return HumanBone::LeftHand;
            case HumanBone::RightUpperArm: return HumanBone::RightLowerArm;
            case HumanBone::RightLowerArm: return HumanBone::RightHand;
            case HumanBone::LeftUpperLeg:  return HumanBone::LeftLowerLeg;
            case HumanBone::LeftLowerLeg:  return HumanBone::LeftFoot;
            case HumanBone::RightUpperLeg: return HumanBone::RightLowerLeg;
            case HumanBone::RightLowerLeg: return HumanBone::RightFoot;
            case HumanBone::LeftShoulder:  return HumanBone::LeftUpperArm;
            case HumanBone::RightShoulder: return HumanBone::RightUpperArm;
            case HumanBone::Neck:          return HumanBone::Head;
            default: return HumanBone::Unknown;
        }
    };

    // Precompute combined static transfer quaternion per mapped target joint:
    //   R_dst_world(t) = R_src_world(t) * transferQ[j]
    // where transferQ[j] = R_src_rest^-1 * Q_align^-1 * R_dst_rest
    std::vector<Quat> transferQ(nDst, Quat::identity());
    for (size_t j = 0; j < nDst; ++j) {
        int si = dstToSrc[j];
        if (si < 0) continue;
        HumanBone role = dstJointRole[j];
        HumanBone childRole = preferredChildRole(role);
        Quat qAlign = Quat::identity();
        if (childRole != HumanBone::Unknown) {
            int sChild = srcRole[static_cast<int>(childRole)];
            int dChild = dstRole[static_cast<int>(childRole)];
            Vec3 sDir = computeBoneRestDir(srcIn.joints, srcRestWPos, si, sChild);
            Vec3 dDir = computeBoneRestDir(dst.joints,   dstRestWPos, static_cast<int>(j), dChild);
            if (sDir.lenSq() > 0.5f && dDir.lenSq() > 0.5f) {
                qAlign = Quat::fromTo(sDir, dDir);
            }
        }
        transferQ[j] = (srcRestWRot[si].conjugate() * qAlign.conjugate() * dstRestWRot[j]).normalized();
    }

    // 3. Write Endorphin-native BVH header (exact target skeleton names, hierarchy, offsets & XYZ channels)
    FILE* fp = nullptr;
    if (fopen_s(&fp, outBvhPath.c_str(), "wb") != 0 || !fp) {
        if (outReport) *outReport = rep;
        return false;
    }

    // Build target children lists
    std::vector<std::vector<int>> dstChildren(nDst);
    int dstRoot = -1;
    for (size_t i = 0; i < nDst; ++i) {
        if (dst.joints[i].parent < 0) {
            if (dstRoot < 0) dstRoot = static_cast<int>(i);
        } else {
            dstChildren[dst.joints[i].parent].push_back(static_cast<int>(i));
        }
    }
    if (dstRoot < 0) {
        fclose(fp);
        return false;
    }

    // Ordered list of animated target joints (matching BVH MOTION column order)
    std::vector<int> writeOrder;
    writeOrder.reserve(nDst);

    auto writeIndent = [&](int depth) {
        for (int i = 0; i < depth; ++i) fputs("   ", fp);
    };

    fputs("HIERARCHY\n", fp);
    auto writeNodeRec = [&](auto&& self, int idx, int depth) -> void {
        const JointDef& jd = dst.joints[idx];
        bool isLeaf = jd.isEndSite || dstChildren[idx].empty();
        writeIndent(depth);
        if (idx == dstRoot) {
            fprintf(fp, "ROOT %s\n", jd.name.c_str());
        } else if (isLeaf) {
            fputs("End Site\n", fp);
        } else {
            fprintf(fp, "JOINT %s\n", jd.name.c_str());
        }
        writeIndent(depth);
        fputs("{\n", fp);
        writeIndent(depth + 1);
        fprintf(fp, "OFFSET %.6f %.6f %.6f\n", jd.restOffset.x, jd.restOffset.y, jd.restOffset.z);
        if (!isLeaf) {
            writeOrder.push_back(idx);
            writeIndent(depth + 1);
            if (idx == dstRoot) {
                fputs("CHANNELS 6 Xposition Yposition Zposition Xrotation Yrotation Zrotation\n", fp);
            } else {
                fputs("CHANNELS 3 Xrotation Yrotation Zrotation\n", fp);
            }
            for (int ch : dstChildren[idx]) {
                self(self, ch, depth + 1);
            }
        }
        writeIndent(depth);
        fputs("}\n", fp);
    };
    writeNodeRec(writeNodeRec, dstRoot, 0);

    // 4. Retarget and write every MOTION frame
    fprintf(fp, "MOTION\nFrames: %zu\nFrame Time: %.7f\n", srcIn.frameCount, srcIn.frameTime);

    int srcHipsIdx = srcRole[static_cast<int>(HumanBone::Hips)];
    if (srcHipsIdx < 0) srcHipsIdx = 0;
    Vec3 srcHipsRestPos = srcRestWPos[srcHipsIdx];
    Vec3 dstHipsRestPos = dstRestWPos[dstRoot];

    std::vector<Vec3> srcWPos(nSrc);
    std::vector<Quat> srcWRot(nSrc);
    std::vector<Quat> dstWRot(nDst);

    for (size_t f = 0; f < srcIn.frameCount; ++f) {
        // Forward kinematics on source frame -> Endorphin world space
        for (size_t i = 0; i < nSrc; ++i) {
            int p = srcIn.joints[i].parent;
            const Vec3& lp = srcIn.localPos[f * nSrc + i];
            const Quat& lr = srcIn.localRot[f * nSrc + i];
            if (p < 0 || static_cast<size_t>(p) >= i) {
                srcWPos[i] = worldFix.rotate(lp);
                srcWRot[i] = (worldFix * lr).normalized();
            } else {
                srcWPos[i] = srcWPos[p] + srcWRot[p].rotate(lp);
                srcWRot[i] = (srcWRot[p] * lr).normalized();
            }
        }

        // Compute retargeted world rotation for every target joint (in parent-before-child order)
        for (size_t j = 0; j < nDst; ++j) {
            int p = dst.joints[j].parent;
            if (dstToSrc[j] >= 0) {
                dstWRot[j] = (srcWRot[dstToSrc[j]] * transferQ[j]).normalized();
            } else if (p >= 0 && static_cast<size_t>(p) < j) {
                dstWRot[j] = (dstWRot[p] * dst.joints[j].restLocalRot).normalized();
            } else {
                dstWRot[j] = dst.joints[j].restLocalRot;
            }
        }

        // Compute scaled root position relative to rest hips
        Vec3 hipsDelta = (srcWPos[srcHipsIdx] - srcHipsRestPos) * posScale;
        Vec3 rootPos = dstHipsRestPos + hipsDelta;

        // Emit channels in exact BVH writeOrder
        for (size_t wi = 0; wi < writeOrder.size(); ++wi) {
            int j = writeOrder[wi];
            int p = dst.joints[j].parent;
            Quat localQ = (p >= 0) ? (dstWRot[p].conjugate() * dstWRot[j]).normalized() : dstWRot[j];
            // Strip target joint's static rest local rotation if non-identity so BVH channels are pure delta
            localQ = (dst.joints[j].restLocalRot.conjugate() * localQ).normalized();

            float rx = 0, ry = 0, rz = 0;
            localQ.toEulerXYZDeg(rx, ry, rz);

            if (j == dstRoot) {
                fprintf(fp, "%.5f %.5f %.5f %.4f %.4f %.4f", rootPos.x, rootPos.y, rootPos.z, rx, ry, rz);
            } else {
                fprintf(fp, " %.4f %.4f %.4f", rx, ry, rz);
            }
        }
        fputc('\n', fp);
    }

    fclose(fp);
    rep.success = true;
    rep.frameCount = srcIn.frameCount;
    if (outReport) *outReport = rep;
    return true;
}

// High-level entry: auto-detect BVH vs FBX, load, check if retarget needed, and write Endorphin-native BVH
static inline bool retargetAnimationFileToBvh(const std::string& inputPath,
                                              const TargetSkeleton& dst,
                                              const std::string& outBvhPath,
                                              bool* outSkippedAlreadyMatching,
                                              RetargetReport* outReport = nullptr) {
    if (outSkippedAlreadyMatching) *outSkippedAlreadyMatching = false;

    size_t dot = inputPath.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = inputPath.substr(dot);

    AnimClip src;
    bool loaded = false;
    bool isBvh = (_stricmp(ext.c_str(), ".bvh") == 0);
    bool isFbx = (_stricmp(ext.c_str(), ".fbx") == 0);

    if (isBvh) {
        loaded = loadBvhFile(inputPath, src);
        if (loaded && isAlreadyMatchingTargetSkeleton(src, dst)) {
            if (outSkippedAlreadyMatching) *outSkippedAlreadyMatching = true;
            return true;
        }
    } else if (isFbx) {
        loaded = loadFbxFile(inputPath, src);
    } else {
        return false;
    }

    if (!loaded) return false;
    return retargetAndWriteBvh(src, dst, outBvhPath, outReport);
}

} // namespace EndorphinAnimRetarget
