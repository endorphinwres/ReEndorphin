#define REENDO_FAST_OBJ_CORE_ONLY
#include "../src/mesh_fast_opt.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace EndorphinMeshFast;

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
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

int main() {
    // 1. Complete feature test: v, vt (2 & 3 floats), vn, comments, CRLF, scientific notation,
    //    all face tuple forms, quads, n-gons, negative relative indices, and '\' continuations
    const char* sampleObj =
        "# Sample Wavefront OBJ\r\n"
        "o TestMesh\r\n"
        "v 0.0 0.0 0.0\r\n"
        "v 1.5e+1 -2.5e-2 +3.0\r\n"
        "v 2.0 3.0 4.0\r\n"
        "v -1.0 0.5 1.25\r\n"
        "v 0.25 0.75 -0.5\r\n"
        "vt 0.0 1.0\r\n"
        "vt 0.5 0.5 0.25\r\n"
        "vn 0.0 1.0 0.0\r\n"
        "vn 0.0 0.0 -1.0\r\n"
        "f 1/1/1 2/2/1 3/1/2 # inline comment\r\n"
        "f 1//2 2//2 3//2 4//2\r\n"
        "f 1/1 2/2 3/1\r\n"
        "f -5 -4 -3 \\\r\n"
        "  -2 -1\r\n";

    FastObjData d;
    CHECK(parseObjBuffer(sampleObj, strlen(sampleObj), d), "sample OBJ parses cleanly");
    CHECK(d.vertices.size() == 5 * 3, "5 vertices parsed");
    CHECK(d.texCoords.size() == 2 * 3, "2 texCoords parsed");
    CHECK(d.normals.size() == 2 * 3, "2 normals parsed");
    CHECK(d.faces.size() == 4, "4 faces parsed");

    CHECK(fabsf(d.vertices[3] - 15.0f) < 1e-5f, "scientific +1.5e+1 exact");
    CHECK(fabsf(d.vertices[4] - (-0.025f)) < 1e-6f, "scientific -2.5e-2 exact");
    CHECK(fabsf(d.vertices[5] - 3.0f) < 1e-5f, "leading +3.0 exact");
    CHECK(fabsf(d.texCoords[2] - 0.0f) < 1e-6f, "2-float vt pads w=0");
    CHECK(fabsf(d.texCoords[5] - 0.25f) < 1e-6f, "3-float vt preserves w=0.25");

    // Face 0: 1/1/1 2/2/1 3/1/2
    CHECK(d.faces[0].vCnt == 3 && d.faces[0].vtCnt == 3 && d.faces[0].vnCnt == 3, "face 0 has 3 v/vt/vn");
    CHECK(d.vIdxPool[d.faces[0].vOff + 0] == 0 && d.vIdxPool[d.faces[0].vOff + 2] == 2, "face 0 v indices");
    CHECK(d.vtIdxPool[d.faces[0].vtOff + 1] == 1, "face 0 vt index");
    CHECK(d.vnIdxPool[d.faces[0].vnOff + 2] == 1, "face 0 vn index");

    // Face 1: quad v//vn
    CHECK(d.faces[1].vCnt == 4 && d.faces[1].vtCnt == 0 && d.faces[1].vnCnt == 4, "face 1 quad v//vn");
    CHECK(d.vnIdxPool[d.faces[1].vnOff + 3] == 1, "face 1 vn index");

    // Face 2: tri v/vt
    CHECK(d.faces[2].vCnt == 3 && d.faces[2].vtCnt == 3 && d.faces[2].vnCnt == 0, "face 2 tri v/vt");

    // Face 3: 5-gon with negative indices & line continuation
    CHECK(d.faces[3].vCnt == 5 && d.faces[3].vtCnt == 0 && d.faces[3].vnCnt == 0, "face 3 5-gon continuation");
    CHECK(d.vIdxPool[d.faces[3].vOff + 0] == 0 && d.vIdxPool[d.faces[3].vOff + 4] == 4, "face 3 negative indices resolved");

    // 2. Malformed / out-of-bounds rejection (ensures safe fallback to Endorphin's original parser)
    const char* badOob = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 99\n";
    CHECK(!parseObjBuffer(badOob, strlen(badOob), d), "out-of-bounds vertex index rejected");

    const char* badZero = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 0 1 2\n";
    CHECK(!parseObjBuffer(badZero, strlen(badZero), d), "zero OBJ index rejected");

    const char* badSlashes = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/1/1/1 2 3\n";
    CHECK(!parseObjBuffer(badSlashes, strlen(badSlashes), d), "triple-slash malformed tuple rejected");

    // 3. Synthetic 200,000-face benchmark
    std::string synth;
    synth.reserve(10 * 1024 * 1024);
    char line[96];
    for (int i = 0; i < 100000; ++i) {
        int n = snprintf(line, sizeof(line), "v %.4f %.4f %.4f\n",
                         static_cast<float>(i % 1000) * 0.01f,
                         static_cast<float>(i / 1000) * 0.01f,
                         0.0f);
        synth.append(line, static_cast<size_t>(n));
    }
    for (int i = 0; i < 200000; ++i) {
        int a = (i % 99990) + 1;
        int n = snprintf(line, sizeof(line), "f %d %d %d\n", a, a + 1, a + 2);
        synth.append(line, static_cast<size_t>(n));
    }
    double t0 = nowMs();
    bool okSynth = parseObjBuffer(synth.data(), synth.size(), d);
    double synthMs = nowMs() - t0;
    CHECK(okSynth, "synthetic 200k-face OBJ parses");
    CHECK(d.vertices.size() == 100000 * 3, "synthetic 100k vertices");
    CHECK(d.faces.size() == 200000, "synthetic 200k faces");

    // 4. Optional real-world benchmark on user's 28.2 MB cell mesh if present
    const char* cellPath = "L:\\Endorphin resources\\cell frame. with mesh.obj";
    HANDLE h = CreateFileA(cellPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    double cellReadMs = -1.0, cellParseMs = -1.0;
    size_t cellVerts = 0, cellFaces = 0;
    if (h != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER szLi = {};
        if (GetFileSizeEx(h, &szLi) && szLi.QuadPart > 0) {
            double r0 = nowMs();
            std::string buf(static_cast<size_t>(szLi.QuadPart), '\0');
            DWORD got = 0;
            BOOL okRead = ReadFile(h, &buf[0], static_cast<DWORD>(buf.size()), &got, nullptr);
            cellReadMs = nowMs() - r0;
            CloseHandle(h);
            CHECK(okRead && got == buf.size(), "read cell OBJ completely");
            double p0 = nowMs();
            bool okCell = parseObjBuffer(buf.data(), buf.size(), d);
            cellParseMs = nowMs() - p0;
            CHECK(okCell, "cell OBJ parses cleanly");
            cellVerts = d.vertices.size() / 3;
            cellFaces = d.faces.size();
            CHECK(cellVerts == 237608, "cell OBJ vertex count == 237608");
            CHECK(d.texCoords.size() / 3 == 2686, "cell OBJ vt count == 2686");
            CHECK(d.normals.size() / 3 == 14249, "cell OBJ vn count == 14249");
            CHECK(cellFaces == 372256, "cell OBJ face count == 372256");
        } else {
            CloseHandle(h);
        }
    }

    if (g_failures == 0) {
        if (cellParseMs >= 0.0) {
            printf("[test_fast_obj] PASS: synth(200k f)=%.2f ms | cell(28.2 MB, %zu v, %zu f): read=%.2f ms, parse=%.2f ms\n",
                   synthMs, cellVerts, cellFaces, cellReadMs, cellParseMs);
        } else {
            printf("[test_fast_obj] PASS: synth(100k v, 200k f, %.1f MB)=%.2f ms\n",
                   static_cast<double>(synth.size()) / (1024.0 * 1024.0), synthMs);
        }
        return 0;
    }
    fprintf(stderr, "[test_fast_obj] FAILED with %d error(s).\n", g_failures);
    return 1;
}
