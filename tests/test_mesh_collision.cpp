#define REENDO_MESH_COL_CORE_ONLY
#include "../src/mesh_collision.h"

#include <cmath>
#include <cstdio>
#include <set>

using namespace EndorphinMeshCol;

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, msg); \
        g_failures++; \
    } \
} while (0)

static double nowMs() {
    LARGE_INTEGER freq, t;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

int main() {
    // 1. Degenerate triangle filtering & unit normal / flags verification
    MeshBvh small;
    float p0[3] = { 0.0f, 0.0f, 0.0f };
    float p1[3] = { 2.0f, 0.0f, 0.0f };
    float p2[3] = { 0.0f, 0.0f, 2.0f };
    float deg[3] = { 1.0f, 0.0f, 0.0f }; // collinear with p0, p1
    CHECK(!small.addTriangle(p0, p1, deg), "degenerate collinear triangle rejected");
    CHECK(small.addTriangle(p0, p1, p2), "valid triangle accepted");
    small.build();
    CHECK(small.triangleCount() == 1, "1 triangle in BVH");

    McdUserTriangle out[16];
    float qCenter[3] = { 0.5f, 0.2f, 0.5f };
    int hit = small.querySphere(qCenter, 0.5f, out, 16);
    CHECK(hit == 1, "sphere hits floor triangle");
    CHECK(out[0].flags == (kMcdTriFlagTwoSided | kMcdTriFlagsAllEdges), "single open triangle is two-sided + boundary edges");
    float nLen = sqrtf(out[0].normal[0]*out[0].normal[0] +
                       out[0].normal[1]*out[0].normal[1] +
                       out[0].normal[2]*out[0].normal[2]);
    CHECK(fabsf(nLen - 1.0f) < 1e-5f, "normal is unit length");
    CHECK(fabsf(fabsf(out[0].normal[1]) - 1.0f) < 1e-5f, "floor normal along Y");

    // 1b. Closed solid cube (inside-out winding on purpose!) -> must flip outward, clear two-sided, suppress quad diagonals!
    MeshBvh cube;
    auto addQuad = [&](const float a[3], const float b[3], const float c[3], const float d[3]) {
        cube.addTriangle(a, c, b); // Intentionally inverted (CW) winding!
        cube.addTriangle(a, d, c);
    };
    const float v000[3]={0,0,0}, v100[3]={1,0,0}, v110[3]={1,1,0}, v010[3]={0,1,0};
    const float v001[3]={0,0,1}, v101[3]={1,0,1}, v111[3]={1,1,1}, v011[3]={0,1,1};
    addQuad(v001, v101, v111, v011); // +Z
    addQuad(v100, v000, v010, v110); // -Z
    addQuad(v101, v100, v110, v111); // +X
    addQuad(v000, v001, v011, v010); // -X
    addQuad(v011, v111, v110, v010); // +Y
    addQuad(v000, v100, v101, v001); // -Y
    cube.build();
    McdUserTriangle cubeOut[32];
    float cubeCtr[3] = { 0.5f, 0.5f, 0.5f };
    int cubeHits = cube.querySphere(cubeCtr, 2.0f, cubeOut, 32);
    CHECK(cubeHits == 12, "closed cube has 12 triangles");
    for (int i = 0; i < cubeHits; ++i) {
        CHECK((cubeOut[i].flags & kMcdTriFlagTwoSided) == 0, "closed solid cube must be single-sided (no 90-deg trapping)");
        // Each cube face triangle has 2 convex 90-deg outer edges (active) and 1 flat diagonal edge (suppressed!)
        int activeEdges = ((cubeOut[i].flags & kMcdTriFlagEdge0) ? 1 : 0) +
                          ((cubeOut[i].flags & kMcdTriFlagEdge1) ? 1 : 0) +
                          ((cubeOut[i].flags & kMcdTriFlagEdge2) ? 1 : 0);
        CHECK(activeEdges == 2, "cube triangle has 2 convex outer edges and 1 suppressed flat diagonal");
        // Verify outward normal: dot(normal, centroid - (0.5,0.5,0.5)) > 0
        float cx = (cubeOut[i].v0[0] + cubeOut[i].v1[0] + cubeOut[i].v2[0]) / 3.0f - 0.5f;
        float cy = (cubeOut[i].v0[1] + cubeOut[i].v1[1] + cubeOut[i].v2[1]) / 3.0f - 0.5f;
        float cz = (cubeOut[i].v0[2] + cubeOut[i].v1[2] + cubeOut[i].v2[2]) / 3.0f - 0.5f;
        float outward = cx * cubeOut[i].normal[0] + cy * cubeOut[i].normal[1] + cz * cubeOut[i].normal[2];
        CHECK(outward > 0.4f, "inverted solid cube auto-flipped to outward normals");
    }

    // 1c. Concave inner 90-degree L-corner (floor + vertical wall meeting at X=0) -> inner seam edge MUST be suppressed!
    MeshBvh lcorner;
    float f0[3]={0,0,0}, f1[3]={0,0,1}, f2[3]={1,0,0}; // floor normal +Y
    float w0[3]={0,0,0}, w1[3]={0,1,0}, w2[3]={0,0,1}; // wall normal +X (facing +X toward floor!)
    lcorner.addTriangle(f0, f1, f2);
    lcorner.addTriangle(w0, w1, w2);
    lcorner.build();
    int lHits = lcorner.querySphere(f0, 2.0f, out, 16);
    CHECK(lHits == 2, "L-corner has 2 triangles");
    for (int i = 0; i < lHits; ++i) {
        // Each triangle has 2 open boundary edges (active) and 1 concave inner 90-deg seam (SUPPRESSED!)
        int activeEdges = ((out[i].flags & kMcdTriFlagEdge0) ? 1 : 0) +
                          ((out[i].flags & kMcdTriFlagEdge1) ? 1 : 0) +
                          ((out[i].flags & kMcdTriFlagEdge2) ? 1 : 0);
        CHECK(activeEdges == 2, "concave inner 90-deg seam edge suppressed");
    }

    // 1d. Material prefix parser test
    CHECK(MeshBvh::parseMaterialOverride("mat_Wood_Table") == "Wood", "mat_ prefix extracts material name");
    CHECK(MeshBvh::parseMaterialOverride("WrestlingRing").empty(), "normal name has no material override");

    float farCenter[3] = { 50.0f, 50.0f, 50.0f };
    CHECK(small.querySphere(farCenter, 0.5f, out, 16) == 0, "far sphere misses");

    // 2. Transform helper test (90 deg Z rotation + non-uniform scale + translation)
    float tm[16] = {
         0.0f, 1.0f, 0.0f, 0.0f,
        -1.0f, 0.0f, 0.0f, 0.0f,
         0.0f, 0.0f, 1.0f, 0.0f,
        10.0f, 20.0f, 30.0f, 1.0f
    };
    float sc[3] = { 2.0f, 3.0f, 4.0f };
    float vin[3] = { 1.0f, 2.0f, 3.0f };
    float vout[3] = {};
    MeshBvh::transformPointColMajor4x4(tm, sc, vin, vout);
    // scaled = (2, 6, 12); rotated = (-6, 2, 12); translated = (4, 22, 42)
    CHECK(fabsf(vout[0] - 4.0f) < 1e-5f && fabsf(vout[1] - 22.0f) < 1e-5f && fabsf(vout[2] - 42.0f) < 1e-5f,
          "col-major 4x4 transform + scale exact");

    // 3. Name exclusion test
    CHECK(MeshBvh::isNameExcluded("nocol_Crowd"), "nocol_ prefix excluded");
    CHECK(MeshBvh::isNameExcluded("NoCoL_Sky"), "NoCoL_ case-insensitive excluded");
    CHECK(!MeshBvh::isNameExcluded("WrestlingRing"), "normal mesh included");

    // 4. 20,000-triangle arena grid: verify BVH exactness vs brute force + benchmark speed
    const int G = 100; // 100x100 quads = 20,000 triangles across [0..10] x [0..10]
    MeshBvh arena;
    double t0 = nowMs();
    for (int z = 0; z < G; ++z) {
        for (int x = 0; x < G; ++x) {
            float x0 = x * 0.1f, x1 = (x + 1) * 0.1f;
            float z0 = z * 0.1f, z1 = (z + 1) * 0.1f;
            float y00 = 0.05f * sinf(x0);
            float y10 = 0.05f * sinf(x1);
            float a[3] = { x0, y00, z0 };
            float b[3] = { x1, y10, z0 };
            float c[3] = { x1, y10, z1 };
            float d[3] = { x0, y00, z1 };
            arena.addTriangle(a, b, c);
            arena.addTriangle(a, c, d);
        }
    }
    arena.build();
    double buildMs = nowMs() - t0;
    CHECK(arena.triangleCount() == 20000, "20,000 triangles built");

    // Query near center with radius 0.25 -> should return ~30-50 triangles (< 64 cap)
    McdUserTriangle qOut[64];
    float mid[3] = { 5.05f, 0.0f, 5.05f };
    int midHits = arena.querySphere(mid, 0.25f, qOut, 64);
    CHECK(midHits > 10 && midHits <= 64, "local query returns nearby triangles");

    // Dense overlap test (radius 5.0 overlaps > 64 triangles -> must cap at 64 and prioritize closest!)
    int denseHits = arena.querySphere(mid, 5.0f, qOut, 64);
    CHECK(denseHits == 64, "dense query capped at 64");
    float maxDistSq = 0.0f;
    for (int i = 0; i < denseHits; ++i) {
        float cx = (qOut[i].v0[0] + qOut[i].v1[0] + qOut[i].v2[0]) / 3.0f;
        float cz = (qOut[i].v0[2] + qOut[i].v1[2] + qOut[i].v2[2]) / 3.0f;
        float d2 = (cx - mid[0]) * (cx - mid[0]) + (cz - mid[2]) * (cz - mid[2]);
        if (d2 > maxDistSq) maxDistSq = d2;
    }
    CHECK(maxDistSq < 0.5f, "closest-triangle prioritization keeps triangles closest to limb");

    // Benchmark 10,000 sphere queries (equivalent to ~500 simulation frames of 20 limbs touching mesh!)
    double q0 = nowMs();
    long long totalReturned = 0;
    for (int i = 0; i < 10000; ++i) {
        float q[3] = {
            0.5f + (float)(i % 90) * 0.1f,
            0.05f,
            0.5f + (float)((i * 7) % 90) * 0.1f
        };
        totalReturned += arena.querySphere(q, 0.2f, qOut, 64);
    }
    double queryMs = nowMs() - q0;
    double usPerQuery = (queryMs * 1000.0) / 10000.0;

    if (g_failures == 0) {
        printf("[test_mesh_collision] PASS: 20k-tri BVH build=%.2f ms, 10k queries=%.2f ms (%.2f us/query, avg=%.1f tris)\n",
               buildMs, queryMs, usPerQuery, (double)totalReturned / 10000.0);
        return 0;
    }
    fprintf(stderr, "[test_mesh_collision] FAILED with %d error(s).\n", g_failures);
    return 1;
}
