#include "../src/anim_retarget.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace EndorphinAnimRetarget;

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, msg); \
        g_failures++; \
    } \
} while (0)

// Build a canonical Endorphin-style T-pose target skeleton in meters (Y-up, +Z fwd, Left=+X, Right=-X)
static TargetSkeleton makeEndorphinTargetSkeleton() {
    TargetSkeleton sk;
    auto add = [&](const char* name, int parent, float ox, float oy, float oz, bool endSite = false) -> int {
        JointDef j;
        j.name = name;
        j.parent = parent;
        j.restOffset = { ox, oy, oz };
        j.isEndSite = endSite;
        j.hasPosition = (parent < 0);
        int idx = static_cast<int>(sk.joints.size());
        sk.joints.push_back(j);
        return idx;
    };

    int pelvis = add("Pelvis", -1, 0.0f, 0.95f, 0.0f);
    int sp1    = add("LowerSpine", pelvis, 0.0f, 0.12f, 0.0f);
    int sp2    = add("UpperSpine", sp1, 0.0f, 0.15f, 0.0f);
    int chest  = add("Chest", sp2, 0.0f, 0.16f, 0.0f);
    int neck   = add("Neck", chest, 0.0f, 0.12f, 0.0f);
    int head   = add("Head", neck, 0.0f, 0.10f, 0.0f);
    add("HeadEnd", head, 0.0f, 0.18f, 0.0f, true);

    int lClav  = add("LeftClavicle", chest, 0.05f, 0.10f, 0.0f);
    int lUArm  = add("LeftUpperArm", lClav, 0.13f, 0.0f, 0.0f);
    int lLArm  = add("LeftLowerArm", lUArm, 0.28f, 0.0f, 0.0f);
    int lHand  = add("LeftHand", lLArm, 0.25f, 0.0f, 0.0f);
    add("LeftHandEnd", lHand, 0.12f, 0.0f, 0.0f, true);

    int rClav  = add("RightClavicle", chest, -0.05f, 0.10f, 0.0f);
    int rUArm  = add("RightUpperArm", rClav, -0.13f, 0.0f, 0.0f);
    int rLArm  = add("RightLowerArm", rUArm, -0.28f, 0.0f, 0.0f);
    int rHand  = add("RightHand", rLArm, -0.25f, 0.0f, 0.0f);
    add("RightHandEnd", rHand, -0.12f, 0.0f, 0.0f, true);

    int lULeg  = add("LeftUpperLeg", pelvis, 0.10f, -0.04f, 0.0f);
    int lLLeg  = add("LeftLowerLeg", lULeg, 0.0f, -0.44f, 0.0f);
    int lFoot  = add("LeftFoot", lLLeg, 0.0f, -0.42f, 0.0f);
    add("LeftFootEnd", lFoot, 0.0f, -0.05f, 0.14f, true);

    int rULeg  = add("RightUpperLeg", pelvis, -0.10f, -0.04f, 0.0f);
    int rLLeg  = add("RightLowerLeg", rULeg, 0.0f, -0.44f, 0.0f);
    int rFoot  = add("RightFoot", rLLeg, 0.0f, -0.42f, 0.0f);
    add("RightFootEnd", rFoot, 0.0f, -0.05f, 0.14f, true);

    return sk;
}

int main() {
    // 1. Bone classifier coverage across Mixamo, UE4/UE5, Rigify, EyesJapan
    CHECK(classifyBoneName("mixamorig:Hips", false) == HumanBone::Hips, "Mixamo Hips");
    CHECK(classifyBoneName("mixamorig:LeftUpLeg", false) == HumanBone::LeftUpperLeg, "Mixamo LeftUpLeg");
    CHECK(classifyBoneName("mixamorig:RightForeArm", false) == HumanBone::RightLowerArm, "Mixamo RightForeArm");
    CHECK(classifyBoneName("thigh_l", false) == HumanBone::LeftUpperLeg, "UE5 thigh_l");
    CHECK(classifyBoneName("upperarm_r", false) == HumanBone::RightUpperArm, "UE5 upperarm_r");
    CHECK(classifyBoneName("DEF-forearm.L", false) == HumanBone::LeftLowerArm, "Rigify DEF-forearm.L");
    CHECK(classifyBoneName("Bip01 L Calf", false) == HumanBone::LeftLowerLeg, "3dsMax Biped L Calf");
    CHECK(classifyBoneName("LeftCollar", true) == HumanBone::LeftShoulder, "EyesJapan LeftCollar");
    CHECK(classifyBoneName("LeftShoulder", true) == HumanBone::LeftUpperArm, "EyesJapan LeftShoulder -> UpperArm");
    CHECK(classifyBoneName("mixamorig:LeftHandIndex1", false) == HumanBone::Unknown, "Ignore finger bones");

    TargetSkeleton endoSkel = makeEndorphinTargetSkeleton();

    // 2. Arms-down rest pose -> T-pose alignment math check
    {
        AnimClip src;
        auto addSrc = [&](const char* name, int parent, float ox, float oy, float oz) -> int {
            JointDef j;
            j.name = name; j.parent = parent; j.restOffset = { ox, oy, oz };
            int idx = static_cast<int>(src.joints.size());
            src.joints.push_back(j);
            return idx;
        };
        int h   = addSrc("Hips", -1, 0, 1.0f, 0);
        int sp  = addSrc("Spine", h, 0, 0.3f, 0);
        int lua = addSrc("LeftUpperArm", sp, 0.2f, 0.1f, 0);
        int lla = addSrc("LeftLowerArm", lua, 0.0f, -0.3f, 0.0f); // Arms hanging straight DOWN (-Y)!
        int lhd = addSrc("LeftHand", lla, 0.0f, -0.25f, 0.0f);
        (void)lhd;

        src.frameCount = 2;
        src.frameTime = 1.0f / 30.0f;
        size_t nj = src.joints.size();
        src.localPos.resize(2 * nj);
        src.localRot.resize(2 * nj, Quat::identity());
        for (size_t f = 0; f < 2; ++f) {
            for (size_t j = 0; j < nj; ++j) src.localPos[f * nj + j] = src.joints[j].restOffset;
        }
        // Frame 0: arms hanging straight down (rest)
        // Frame 1: left upper arm rotated +90 deg around Z -> horizontal (+X)!
        src.localRot[1 * nj + lua] = Quat::fromAxisAngle({ 0, 0, 1 }, 1.57079632679f);

        char tmpDir[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, tmpDir);
        std::string outPath = std::string(tmpDir) + "test_retarget_armsdown.bvh";
        RetargetReport rep = {};
        CHECK(retargetAndWriteBvh(src, endoSkel, outPath, &rep), "arms-down retarget writes BVH");
        CHECK(rep.success && rep.mappedBones >= 4, "arms-down mapped >= 4 bones");

        AnimClip reloaded;
        CHECK(loadBvhFile(outPath, reloaded), "retargeted BVH reloads cleanly");
        CHECK(reloaded.frameCount == 2, "reloaded has 2 frames");

        // Verify LeftUpperArm world direction on Frame 0 (should be -Y) and Frame 1 (should be +X)!
        int dstLua = -1;
        for (size_t i = 0; i < reloaded.joints.size(); ++i) {
            if (reloaded.joints[i].name == "LeftUpperArm") dstLua = static_cast<int>(i);
        }
        CHECK(dstLua >= 0, "found LeftUpperArm in retargeted BVH");
        if (dstLua >= 0) {
            // In target T-pose, LeftUpperArm points along +X.
            // Frame 0: rotated by localRot should point along -Y!
            Vec3 d0 = reloaded.localRot[0 * reloaded.joints.size() + dstLua].rotate({ 1, 0, 0 });
            Vec3 d1 = reloaded.localRot[1 * reloaded.joints.size() + dstLua].rotate({ 1, 0, 0 });
            CHECK(d0.y < -0.95f, "Frame 0 arms-down stays pointing down (-Y)");
            CHECK(d1.x > 0.95f,  "Frame 1 raised arm points horizontal (+X)");
        }
        DeleteFileA(outPath.c_str());
    }

    // 3. Real EyesJapan BVH test (if present on disk)
    const char* eyesBvh = "L:\\james\\Resources\\Animation\\EyesJapan\\BVH\\Jump.bvh";
    if (GetFileAttributesA(eyesBvh) != INVALID_FILE_ATTRIBUTES) {
        char tmpDir[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, tmpDir);
        std::string outPath = std::string(tmpDir) + "test_retarget_eyesjapan.bvh";
        bool skipped = false;
        RetargetReport rep = {};
        CHECK(retargetAnimationFileToBvh(eyesBvh, endoSkel, outPath, &skipped, &rep), "EyesJapan BVH retarget succeeded");
        CHECK(!skipped, "EyesJapan BVH was not skipped");
        CHECK(rep.mappedBones >= 16, "EyesJapan mapped >= 16 humanoid bones");
        CHECK(rep.frameCount == 225, "EyesJapan preserved all 225 frames");
        AnimClip checkReload;
        CHECK(loadBvhFile(outPath, checkReload) && checkReload.frameCount == 225, "EyesJapan output BVH re-parses cleanly");
        printf("[test_anim_retarget] EyesJapan Jump.bvh -> mapped=%d bones, frames=%zu, scale=%.4f\n",
               rep.mappedBones, rep.frameCount, rep.scaleFactor);
        DeleteFileA(outPath.c_str());
    }

    // 4. Real Audiomotion FBX test via ufbx (if present on disk)
    const char* audioFbx = "L:\\james\\Resources\\Animation\\Audiomotion1\\FBX\\Walk.fbx";
    if (GetFileAttributesA(audioFbx) != INVALID_FILE_ATTRIBUTES) {
        char tmpDir[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, tmpDir);
        std::string outPath = std::string(tmpDir) + "test_retarget_audiomotion.bvh";
        bool skipped = false;
        RetargetReport rep = {};
        CHECK(retargetAnimationFileToBvh(audioFbx, endoSkel, outPath, &skipped, &rep), "Audiomotion FBX retarget succeeded");
        CHECK(rep.mappedBones >= 14, "Audiomotion FBX mapped >= 14 humanoid bones");
        CHECK(rep.frameCount > 10, "Audiomotion FBX extracted animation frames");
        AnimClip checkReload;
        CHECK(loadBvhFile(outPath, checkReload) && checkReload.frameCount == rep.frameCount, "Audiomotion output BVH re-parses cleanly");
        printf("[test_anim_retarget] Audiomotion Walk.fbx -> mapped=%d bones, frames=%zu, scale=%.4f\n",
               rep.mappedBones, rep.frameCount, rep.scaleFactor);
        DeleteFileA(outPath.c_str());
    }

    if (g_failures == 0) {
        printf("[test_anim_retarget] PASS: BVH/FBX universal humanoid retargeter verified!\n");
        return 0;
    }
    return 1;
}
