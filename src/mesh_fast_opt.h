#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace EndorphinMeshFast {

// ============================================================================
// Pure Testable Core: Fast Zero-Allocation Wavefront OBJ Parser
// ============================================================================
struct FastObjFaceSpan {
    uint32_t vOff,  vCnt;
    uint32_t vtOff, vtCnt;
    uint32_t vnOff, vnCnt;
};

struct FastObjData {
    std::vector<float>           vertices;  // 3 floats per vertex
    std::vector<float>           normals;   // 3 floats per normal
    std::vector<float>           texCoords; // 3 floats per texcoord (u, v, w=0)
    std::vector<int32_t>         vIdxPool;
    std::vector<int32_t>         vtIdxPool;
    std::vector<int32_t>         vnIdxPool;
    std::vector<FastObjFaceSpan> faces;

    void clear() {
        vertices.clear();
        normals.clear();
        texCoords.clear();
        vIdxPool.clear();
        vtIdxPool.clear();
        vnIdxPool.clear();
        faces.clear();
    }
};

static inline bool isWs(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static inline const char* skipWs(const char* p, const char* end) {
    while (p < end && isWs(*p)) ++p;
    return p;
}

static inline const char* skipToNextLine(const char* p, const char* end) {
    while (p < end && *p != '\n') ++p;
    if (p < end && *p == '\n') ++p;
    return p;
}

// Fast locale-independent ASCII float parser (handles sign, integer, fraction, and scientific e/E exponent)
static inline bool parseFastFloat(const char*& p, const char* end, float& outVal) {
    p = skipWs(p, end);
    if (p >= end) return false;
    const char* start = p;

    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    else if (*p == '+') { ++p; }

    uint64_t mant = 0;
    int digits = 0;
    int fracDigits = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (digits < 18) {
            mant = mant * 10u + static_cast<uint64_t>(*p - '0');
            ++digits;
        } else {
            // Excess integer digits beyond 18 -> scale exponent up
            --fracDigits;
        }
        ++p;
    }

    if (p < end && *p == '.') {
        ++p;
        while (p < end && *p >= '0' && *p <= '9') {
            if (digits < 18) {
                mant = mant * 10u + static_cast<uint64_t>(*p - '0');
                ++digits;
                ++fracDigits;
            }
            ++p;
        }
    }

    if (digits == 0) {
        p = start;
        return false;
    }

    int exp10 = -fracDigits;
    if (p < end && (*p == 'e' || *p == 'E')) {
        const char* expStart = p;
        ++p;
        bool expNeg = false;
        if (p < end && (*p == '-' || *p == '+')) {
            expNeg = (*p == '-');
            ++p;
        }
        int eVal = 0;
        int eDigits = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            if (eVal < 1000) eVal = eVal * 10 + (*p - '0');
            ++eDigits;
            ++p;
        }
        if (eDigits > 0) {
            exp10 += expNeg ? -eVal : eVal;
        } else {
            p = expStart;
        }
    }

    static const double kPow10Pos[23] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10,
        1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
    };
    double d = static_cast<double>(mant);
    if (exp10 > 0) {
        if (exp10 <= 22) d *= kPow10Pos[exp10];
        else d *= pow(10.0, static_cast<double>(exp10));
    } else if (exp10 < 0) {
        int ne = -exp10;
        if (ne <= 22) d /= kPow10Pos[ne];
        else d *= pow(10.0, static_cast<double>(exp10));
    }
    outVal = static_cast<float>(neg ? -d : d);
    return true;
}

static inline bool parseFastInt(const char*& p, const char* end, int32_t& outVal) {
    if (p >= end) return false;
    const char* start = p;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    else if (*p == '+') { ++p; }
    if (p >= end || *p < '0' || *p > '9') {
        p = start;
        return false;
    }
    int64_t val = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        val = val * 10 + (*p - '0');
        ++p;
    }
    outVal = static_cast<int32_t>(neg ? -val : val);
    return true;
}

static inline int32_t resolveObjIndex(int32_t rawIdx, size_t currentCount) {
    if (rawIdx > 0) return rawIdx - 1;
    if (rawIdx < 0) return static_cast<int32_t>(currentCount) + rawIdx;
    return -1;
}

// Parse an entire Wavefront OBJ buffer into flat pools (zero std::stringstream / zero per-token allocs)
static bool parseObjBuffer(const char* data, size_t len, FastObjData& out) {
    out.clear();
    if (!data || len == 0) return false;

    const char* p = data;
    const char* end = data + len;

    // Pass 1: quick line count estimate for single-shot reserves (~10 ms on 28 MB)
    size_t estV = 0, estVt = 0, estVn = 0, estF = 0;
    {
        const char* q = data;
        while (q < end) {
            while (q < end && isWs(*q)) ++q;
            if (q < end) {
                char c0 = q[0];
                if (c0 == 'v' && q + 1 < end) {
                    char c1 = q[1];
                    if (isWs(c1)) ++estV;
                    else if (c1 == 't' && q + 2 < end && isWs(q[2])) ++estVt;
                    else if (c1 == 'n' && q + 2 < end && isWs(q[2])) ++estVn;
                } else if (c0 == 'f' && q + 1 < end && isWs(q[1])) {
                    ++estF;
                }
            }
            q = skipToNextLine(q, end);
        }
    }

    if (estV == 0 || estF == 0) return false;

    out.vertices.reserve(estV * 3);
    out.normals.reserve(estVn * 3);
    out.texCoords.reserve(estVt * 3);
    out.faces.reserve(estF);
    out.vIdxPool.reserve(estF * 4);
    if (estVt > 0) out.vtIdxPool.reserve(estF * 4);
    if (estVn > 0) out.vnIdxPool.reserve(estF * 4);

    while (p < end) {
        p = skipWs(p, end);
        if (p >= end) break;
        if (*p == '\n') { ++p; continue; }
        if (*p == '#') { p = skipToNextLine(p, end); continue; }

        char c0 = *p;
        if (c0 == 'v' && p + 1 < end) {
            char c1 = p[1];
            if (isWs(c1)) {
                p += 2;
                float x = 0.0f, y = 0.0f, z = 0.0f;
                if (!parseFastFloat(p, end, x) || !parseFastFloat(p, end, y) || !parseFastFloat(p, end, z)) {
                    return false;
                }
                out.vertices.push_back(x);
                out.vertices.push_back(y);
                out.vertices.push_back(z);
                p = skipToNextLine(p, end);
                continue;
            }
            if (c1 == 't' && p + 2 < end && isWs(p[2])) {
                p += 3;
                float u = 0.0f, v = 0.0f, w = 0.0f;
                if (!parseFastFloat(p, end, u) || !parseFastFloat(p, end, v)) {
                    return false;
                }
                const char* lineEnd = p;
                while (lineEnd < end && *lineEnd != '\n') ++lineEnd;
                if (!parseFastFloat(p, lineEnd, w)) w = 0.0f;
                out.texCoords.push_back(u);
                out.texCoords.push_back(v);
                out.texCoords.push_back(w);
                p = (lineEnd < end && *lineEnd == '\n') ? (lineEnd + 1) : lineEnd;
                continue;
            }
            if (c1 == 'n' && p + 2 < end && isWs(p[2])) {
                p += 3;
                float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                const char* lineEnd = p;
                while (lineEnd < end && *lineEnd != '\n') ++lineEnd;
                parseFastFloat(p, lineEnd, nx);
                parseFastFloat(p, lineEnd, ny);
                parseFastFloat(p, lineEnd, nz);
                out.normals.push_back(nx);
                out.normals.push_back(ny);
                out.normals.push_back(nz);
                p = (lineEnd < end && *lineEnd == '\n') ? (lineEnd + 1) : lineEnd;
                continue;
            }
        } else if (c0 == 'f' && p + 1 < end && isWs(p[1])) {
            p += 2;
            const size_t curV  = out.vertices.size() / 3;
            const size_t curVt = out.texCoords.size() / 3;
            const size_t curVn = out.normals.size() / 3;

            FastObjFaceSpan span = {};
            span.vOff  = static_cast<uint32_t>(out.vIdxPool.size());
            span.vtOff = static_cast<uint32_t>(out.vtIdxPool.size());
            span.vnOff = static_cast<uint32_t>(out.vnIdxPool.size());

            while (p < end) {
                p = skipWs(p, end);
                if (p >= end || *p == '\n') {
                    if (p < end && *p == '\n') ++p;
                    break;
                }
                // Handle Wavefront OBJ '\' line continuation
                if (*p == '\\') {
                    p = skipToNextLine(p, end);
                    continue;
                }
                if (*p == '#') {
                    p = skipToNextLine(p, end);
                    break;
                }

                // Parse vertex tuple: v | v/vt | v//vn | v/vt/vn
                int32_t rawV = 0;
                if (!parseFastInt(p, end, rawV)) {
                    return false;
                }
                int32_t vi = resolveObjIndex(rawV, curV);
                if (vi < 0 || static_cast<size_t>(vi) >= curV) return false;
                out.vIdxPool.push_back(vi);
                span.vCnt++;

                if (p < end && *p == '/') {
                    ++p;
                    if (p < end && *p != '/' && !isWs(*p) && *p != '\n') {
                        int32_t rawVt = 0;
                        if (!parseFastInt(p, end, rawVt)) return false;
                        int32_t vti = resolveObjIndex(rawVt, curVt);
                        if (vti < 0 || static_cast<size_t>(vti) >= curVt) return false;
                        out.vtIdxPool.push_back(vti);
                        span.vtCnt++;
                    }
                    if (p < end && *p == '/') {
                        ++p;
                        if (p < end && !isWs(*p) && *p != '\n') {
                            int32_t rawVn = 0;
                            if (!parseFastInt(p, end, rawVn)) return false;
                            int32_t vni = resolveObjIndex(rawVn, curVn);
                            if (vni < 0 || static_cast<size_t>(vni) >= curVn) return false;
                            out.vnIdxPool.push_back(vni);
                            span.vnCnt++;
                        }
                    }
                    // Reject malformed >2 slashes
                    if (p < end && *p == '/') return false;
                }
            }

            if (span.vCnt > 0) {
                out.faces.push_back(span);
            }
            continue;
        }

        // Ignore other OBJ directives (o, g, s, mtllib, usemtl, etc.)
        p = skipToNextLine(p, end);
    }

    return !out.vertices.empty() && !out.faces.empty();
}

// ============================================================================
// Diagnostics
// ============================================================================
struct FastMeshStats {
    bool active = false;
    bool objHooksActive = false;
    bool drawHookActive = false;
    bool saveHooksActive = false;
    volatile LONG objFastLoads = 0;
    volatile LONG objFallbacks = 0;
    volatile LONG lastObjLoadMs = 0;
    volatile LONG directBakes = 0;
    volatile LONG directBakeTris = 0;
    volatile LONG lastDirectBakeMs = 0;
    volatile LONG fastVecSaves = 0;
    volatile LONG fastFaceSaves = 0;
    volatile LONG extObjSaves = 0;
    volatile LONG extObjLoads = 0;
};

static FastMeshStats g_stats;

#ifndef REENDO_FAST_OBJ_CORE_ONLY
// ============================================================================
// Endorphin 2.7.1.7332 Fast OBJ Importer & Direct Vulkan Mesh::draw Hooks
// ============================================================================
static constexpr uintptr_t kAddrObjLoadFromFile  = 0x005746E0; // __thiscall void(OBJIO*, const msvc8_str*) [RET 4]
static constexpr uintptr_t kAddrObjParseStream   = 0x00573EB0; // __thiscall uint8_t(OBJIO*, void* geom, void* istream) [RET 8]
static constexpr uintptr_t kAddrPrimMeshDraw     = 0x0053E2E0; // __thiscall void(Primitives::Mesh*, uint32_t drawMode) [RET 4]
static constexpr uintptr_t kVtblMeshType         = 0x0096085C; // Geometry::MeshType::vftable
static constexpr uintptr_t kAddrExeNew           = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kAddrExeDelete        = 0x006A5C5C; // __cdecl void(void*)
static constexpr uintptr_t kIatMsvc8StrCStr      = 0x00924FF0; // __thiscall const char*(const void*)

typedef void    (__fastcall *FnObjLoadFile)(void* objio, void* edx, const void* pathStr);
typedef uint8_t (__fastcall *FnObjParseStream)(void* objio, void* edx, void* geomObj, void* istream);
typedef void    (__fastcall *FnPrimMeshDraw)(void* primMesh, void* edx, uint32_t drawMode);
typedef void*   (__cdecl    *FnExeNew)(size_t);
typedef void    (__cdecl    *FnExeDelete)(void*);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* strObj, void* edx);

// Direct Vulkan display-list bake bridge provided by gl_frontend.cpp
typedef bool (*FnDirectBakeMeshCb)(const float* verts, size_t vCount,
                                   const float* norms, size_t nCount,
                                   const float* uvs,   size_t uvCount,
                                   const uint8_t* facesBegin, size_t fCount,
                                   const float scale[3],
                                   size_t* outTriCount);

static FnObjLoadFile       g_origObjLoadFile  = nullptr;
static FnObjParseStream    g_origObjParse     = nullptr;
static FnPrimMeshDraw      g_origPrimMeshDraw = nullptr;
static FnDirectBakeMeshCb  g_directBakeCb     = nullptr;
typedef void (*FnHeavyObjCb)();
static FnHeavyObjCb        g_onHeavyObjCb     = nullptr;
static thread_local const char* g_tlsObjPath  = nullptr;

static void setDirectBakeCallback(FnDirectBakeMeshCb cb) {
    g_directBakeCb = cb;
}

static void setHeavyObjCallback(FnHeavyObjCb cb) {
    g_onHeavyObjCb = cb;
}

// Verified MSVC 2005 (_SECURE_SCL=1) 16-byte std::vector layout in endorphin.exe
struct Msvc8VecRaw {
    uint32_t myaux;
    void*    first;
    void*    last;
    void*    end;
};
static_assert(sizeof(Msvc8VecRaw) == 16, "Msvc8VecRaw must be 16 bytes");

struct Msvc8FaceRaw {
    Msvc8VecRaw vIdx;   // +0x00
    Msvc8VecRaw vtIdx;  // +0x10
    Msvc8VecRaw vnIdx;  // +0x20
};
static_assert(sizeof(Msvc8FaceRaw) == 48, "Msvc8FaceRaw must be 48 bytes");

static void freeMsvc8VecRaw(Msvc8VecRaw& v, FnExeDelete exeDel) {
    if (v.first) {
        exeDel(v.first);
    }
    v.first = v.last = v.end = nullptr;
}

static void freeMeshTypeVectors(uint8_t* mt, FnExeDelete exeDel) {
    auto* vVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x04);
    auto* nVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x14);
    auto* uvVec = reinterpret_cast<Msvc8VecRaw*>(mt + 0x24);
    auto* fVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x34);

    if (fVec->first && fVec->last > fVec->first) {
        auto* fb = reinterpret_cast<Msvc8FaceRaw*>(fVec->first);
        auto* fe = reinterpret_cast<Msvc8FaceRaw*>(fVec->last);
        for (auto* f = fb; f < fe; ++f) {
            freeMsvc8VecRaw(f->vIdx, exeDel);
            freeMsvc8VecRaw(f->vtIdx, exeDel);
            freeMsvc8VecRaw(f->vnIdx, exeDel);
        }
    }
    freeMsvc8VecRaw(*fVec, exeDel);
    freeMsvc8VecRaw(*uvVec, exeDel);
    freeMsvc8VecRaw(*nVec, exeDel);
    freeMsvc8VecRaw(*vVec, exeDel);
}

static bool allocAndFillVec3(Msvc8VecRaw& dst, const std::vector<float>& src, FnExeNew exeNew) {
    dst.myaux = 0;
    dst.first = dst.last = dst.end = nullptr;
    if (src.empty()) return true;
    size_t bytes = src.size() * sizeof(float);
    void* mem = exeNew(bytes);
    if (!mem) return false;
    memcpy(mem, src.data(), bytes);
    dst.first = mem;
    dst.last  = reinterpret_cast<uint8_t*>(mem) + bytes;
    dst.end   = dst.last;
    return true;
}

static bool allocAndFillIntVec(Msvc8VecRaw& dst, const int32_t* src, uint32_t cnt, FnExeNew exeNew) {
    dst.myaux = 0;
    dst.first = dst.last = dst.end = nullptr;
    if (cnt == 0) return true;
    size_t bytes = static_cast<size_t>(cnt) * sizeof(int32_t);
    void* mem = exeNew(bytes);
    if (!mem) return false;
    memcpy(mem, src, bytes);
    dst.first = mem;
    dst.last  = reinterpret_cast<uint8_t*>(mem) + bytes;
    dst.end   = dst.last;
    return true;
}

static bool populateMeshTypeFromFastObj(void* geomObj, const FastObjData& parsed) {
    if (!geomObj) return false;
    void* meshType = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(geomObj) + 0x0C);
    if (!meshType || *reinterpret_cast<const uintptr_t*>(meshType) != kVtblMeshType) return false;

    auto exeNew = reinterpret_cast<FnExeNew>(kAddrExeNew);
    auto exeDel = reinterpret_cast<FnExeDelete>(kAddrExeDelete);
    uint8_t* mt = reinterpret_cast<uint8_t*>(meshType);

    freeMeshTypeVectors(mt, exeDel);

    auto* vVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x04);
    auto* nVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x14);
    auto* uvVec = reinterpret_cast<Msvc8VecRaw*>(mt + 0x24);
    auto* fVec  = reinterpret_cast<Msvc8VecRaw*>(mt + 0x34);

    if (!allocAndFillVec3(*vVec, parsed.vertices, exeNew) ||
        !allocAndFillVec3(*nVec, parsed.normals, exeNew) ||
        !allocAndFillVec3(*uvVec, parsed.texCoords, exeNew)) {
        freeMeshTypeVectors(mt, exeDel);
        return false;
    }

    const size_t fCount = parsed.faces.size();
    const size_t fBytes = fCount * sizeof(Msvc8FaceRaw);
    auto* fMem = reinterpret_cast<Msvc8FaceRaw*>(exeNew(fBytes));
    if (!fMem) {
        freeMeshTypeVectors(mt, exeDel);
        return false;
    }
    memset(fMem, 0, fBytes);
    fVec->myaux = 0;
    fVec->first = fMem;
    fVec->last  = fMem + fCount;
    fVec->end   = fMem + fCount;

    for (size_t i = 0; i < fCount; ++i) {
        const FastObjFaceSpan& sp = parsed.faces[i];
        Msvc8FaceRaw& dst = fMem[i];
        if ((sp.vCnt  > 0 && !allocAndFillIntVec(dst.vIdx,  &parsed.vIdxPool[sp.vOff],   sp.vCnt,  exeNew)) ||
            (sp.vtCnt > 0 && !allocAndFillIntVec(dst.vtIdx, &parsed.vtIdxPool[sp.vtOff], sp.vtCnt, exeNew)) ||
            (sp.vnCnt > 0 && !allocAndFillIntVec(dst.vnIdx, &parsed.vnIdxPool[sp.vnOff], sp.vnCnt, exeNew))) {
            freeMeshTypeVectors(mt, exeDel);
            return false;
        }
    }
    return true;
}

static SRWLOCK g_meshPathLock = SRWLOCK_INIT;
static std::unordered_map<void*, std::string> g_meshSourcePath;

static void recordMeshSourcePath(void* geomObj, const char* path) {
    if (!geomObj || !path || !path[0]) return;
    void* meshType = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(geomObj) + 0x0C);
    if (!meshType) return;
    AcquireSRWLockExclusive(&g_meshPathLock);
    g_meshSourcePath[meshType] = path;
    ReleaseSRWLockExclusive(&g_meshPathLock);
}

static std::string lookupMeshSourcePath(void* meshType) {
    if (!meshType) return {};
    std::string out;
    AcquireSRWLockShared(&g_meshPathLock);
    auto it = g_meshSourcePath.find(meshType);
    if (it != g_meshSourcePath.end()) out = it->second;
    ReleaseSRWLockShared(&g_meshPathLock);
    return out;
}

static void copyMeshSourcePath(void* dstMeshType, void* srcMeshType) {
    if (!dstMeshType || !srcMeshType) return;
    std::string p = lookupMeshSourcePath(srcMeshType);
    if (!p.empty()) {
        AcquireSRWLockExclusive(&g_meshPathLock);
        g_meshSourcePath[dstMeshType] = p;
        ReleaseSRWLockExclusive(&g_meshPathLock);
    }
}

static bool fastLoadObjFromFilePath(void* geomObj, const char* path) {
    if (!geomObj || !path || !path[0]) return false;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER szLi = {};
    if (!GetFileSizeEx(h, &szLi) || szLi.QuadPart <= 0 || szLi.QuadPart > 512LL * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }

    try {
        std::string buf(static_cast<size_t>(szLi.QuadPart), '\0');
        size_t totalRead = 0;
        const size_t target = buf.size();
        while (totalRead < target) {
            DWORD chunk = static_cast<DWORD>((target - totalRead > (32u << 20)) ? (32u << 20) : (target - totalRead));
            DWORD got = 0;
            if (!ReadFile(h, &buf[totalRead], chunk, &got, nullptr) || got == 0) {
                CloseHandle(h);
                return false;
            }
            totalRead += got;
        }
        CloseHandle(h);

        FastObjData parsed;
        if (!parseObjBuffer(buf.data(), buf.size(), parsed)) {
            return false;
        }
        // Release raw file buffer before populating Endorphin's heap to minimize 32-bit peak VA!
        bool isHeavyObj = (szLi.QuadPart >= 4LL * 1024 * 1024) || (parsed.faces.size() >= 50000u);
        buf.clear();
        buf.shrink_to_fit();

        bool ok = populateMeshTypeFromFastObj(geomObj, parsed);
        if (ok) {
            recordMeshSourcePath(geomObj, path);
            if (isHeavyObj && g_onHeavyObjCb) {
                g_onHeavyObjCb();
            }
        }
        return ok;
    } catch (...) {
        CloseHandle(h);
        return false;
    }
}

// ---- Hook 1: OBJIO::loadGeometryFromFile (0x005746E0) ----
static void __fastcall hook_ObjLoadFromFile(void* objio, void* /*edx*/, const void* pathStr) {
    const char* prev = g_tlsObjPath;
    if (pathStr) {
        auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        g_tlsObjPath = cstrFn ? cstrFn(pathStr, nullptr) : nullptr;
    }
    struct PathGuard {
        const char* saved;
        ~PathGuard() { g_tlsObjPath = saved; }
    } guard { prev };

    g_origObjLoadFile(objio, nullptr, pathStr);
}

// ---- Hook 2: OBJIO::parseObjStream (0x00573EB0) ----
static uint8_t __fastcall hook_ObjParseStream(void* objio, void* /*edx*/, void* geomObj, void* istream) {
    if (g_tlsObjPath && g_tlsObjPath[0]) {
        uint64_t t0 = GetTickCount64();
        if (fastLoadObjFromFilePath(geomObj, g_tlsObjPath)) {
            g_stats.lastObjLoadMs = static_cast<LONG>(GetTickCount64() - t0);
            InterlockedIncrement(&g_stats.objFastLoads);
            return 1;
        }
        InterlockedIncrement(&g_stats.objFallbacks);
    }
    return g_origObjParse(objio, nullptr, geomObj, istream);
}

// ---- Hook 3: Primitives::Mesh::draw (0x0053E2E0) ----
static void __fastcall hook_PrimMeshDraw(void* primMesh, void* /*edx*/, uint32_t drawMode) {
    if (primMesh && g_directBakeCb) {
        uint8_t* pm = reinterpret_cast<uint8_t*>(primMesh);
        uint8_t* geom = *reinterpret_cast<uint8_t* const*>(pm + 0x20);
        if (geom) {
            void* meshType = *reinterpret_cast<void* const*>(geom + 0x0C);
            if (meshType && *reinterpret_cast<const uintptr_t*>(meshType) == kVtblMeshType) {
                const uint8_t* mt = reinterpret_cast<const uint8_t*>(meshType);
                const float* vBeg  = *reinterpret_cast<const float* const*>(mt + 0x08);
                const float* vEnd  = *reinterpret_cast<const float* const*>(mt + 0x0C);
                const float* nBeg  = *reinterpret_cast<const float* const*>(mt + 0x18);
                const float* nEnd  = *reinterpret_cast<const float* const*>(mt + 0x1C);
                const float* uvBeg = *reinterpret_cast<const float* const*>(mt + 0x28);
                const float* uvEnd = *reinterpret_cast<const float* const*>(mt + 0x2C);
                const uint8_t* fBeg = *reinterpret_cast<const uint8_t* const*>(mt + 0x38);
                const uint8_t* fEnd = *reinterpret_cast<const uint8_t* const*>(mt + 0x3C);

                size_t vCount  = (vBeg && vEnd > vBeg)   ? static_cast<size_t>(vEnd - vBeg) / 3 : 0;
                size_t nCount  = (nBeg && nEnd > nBeg)   ? static_cast<size_t>(nEnd - nBeg) / 3 : 0;
                size_t uvCount = (uvBeg && uvEnd > uvBeg)? static_cast<size_t>(uvEnd - uvBeg) / 3 : 0;
                size_t fCount  = (fBeg && fEnd > fBeg)   ? static_cast<size_t>(fEnd - fBeg) / 0x30 : 0;

                if (vCount >= 3 && fCount >= 64) {
                    const float* scale = reinterpret_cast<const float*>(geom + 0x10);
                    uint64_t t0 = GetTickCount64();
                    size_t tris = 0;
                    if (g_directBakeCb(vBeg, vCount, nBeg, nCount, uvBeg, uvCount, fBeg, fCount, scale, &tris)) {
                        g_stats.lastDirectBakeMs = static_cast<LONG>(GetTickCount64() - t0);
                        InterlockedIncrement(&g_stats.directBakes);
                        InterlockedExchangeAdd(&g_stats.directBakeTris, static_cast<LONG>(tris));
                        return;
                    }
                }
            }
        }
    }
    g_origPrimMeshDraw(primMesh, nullptr, drawMode);
}

// ============================================================================
// Fast Mesh XML Serialization (0x0067F130 Vec3 arrays + 0x005B3E90 Faces)
// ============================================================================
// Replaces Endorphin's O(N) unreserved std::string::operator+= + _snprintf +
// ostringstream loops with single-allocation LUT hex & stack decimal formatting.
static constexpr uintptr_t kAddrWriteVec3ArrayXml = 0x0067F130; // __cdecl void(const vec*, void* xml, const char* tag, const char* attr)
static constexpr uintptr_t kAddrFaceSaveToXml     = 0x005B3E90; // __thiscall void*(const Face*, void* faceXml) [RET 4]
static constexpr uintptr_t kAddrGeomSaveToXml     = 0x005B44B0; // __thiscall void*(void* geom, void* parentXml) [RET 4]
static constexpr uintptr_t kAddrGeomLoadFromXml   = 0x005B5E50; // __thiscall void(void* geom, void* xmlNode) [RET 4]
static constexpr uintptr_t kAddrXmlAppendChild    = 0x006404E0; // __thiscall void*(void* xml, const char* tag) [RET 4]
static constexpr uintptr_t kAddrXmlGetOrCreateAt  = 0x00640110; // __thiscall void*(void* xml, const char* attrName) [RET 4]
static constexpr uintptr_t kAddrXmlAttrSetCStr    = 0x00427550; // __thiscall void(void** attrSlot, const char* val) [RET 4]
static constexpr uintptr_t kPtrFaceAttrNames      = 0x00B43C44; // const char*[3]
static constexpr uintptr_t kIatMsvc8StrDtor       = 0x00924FF4; // msvcp80!std::string::~string()
static constexpr size_t    kHugeMeshExtRefFaces   = 120000u;    // Above 120k faces, embed external .obj ref to avoid 2 GB XML DOM OOM

typedef void* (__fastcall *FnGeomSaveToXml)(void* geom, void* edx, void* parentXml);
typedef void  (__fastcall *FnGeomLoadFromXml)(void* geom, void* edx, void* xmlNode);
typedef void* (__fastcall *FnXmlAttrGetVal)(void* attrObj, void* edx, void* outMsvc8Str);
typedef void  (__fastcall *FnMsvc8StrDtor)(void* str, void* edx);
typedef void* (__fastcall *FnXmlAppendChild)(void* xml, void* edx, const char* tag);
typedef void* (__fastcall *FnXmlGetOrCreateAt)(void* xml, void* edx, const char* attrName);
typedef void  (__fastcall *FnXmlAttrSetCStr)(void** attrSlot, void* edx, const char* val);

static FnGeomSaveToXml   g_origGeomSaveToXml   = nullptr;
static FnGeomLoadFromXml g_origGeomLoadFromXml = nullptr;

static inline char* writeU32DecSpace(char* dst, uint32_t v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (n > 0) {
        *dst++ = tmp[--n];
    }
    *dst++ = ' ';
    return dst;
}

static void __cdecl hook_WriteVec3ArrayToXml(const uint8_t* vec, void* parentXml,
                                             const char* elemTag, const char* attrName) {
    if (!vec || !parentXml || !elemTag || !attrName) return;
    const uint32_t* first = *reinterpret_cast<const uint32_t* const*>(vec + 4);
    const uint32_t* last  = *reinterpret_cast<const uint32_t* const*>(vec + 8);
    if (!first || last <= first) return;

    size_t numBytes = static_cast<size_t>(reinterpret_cast<const uint8_t*>(last) -
                                          reinterpret_cast<const uint8_t*>(first));
    size_t numVecs = numBytes / 12u;
    if (numVecs == 0) return;

    void* childXml = reinterpret_cast<FnXmlAppendChild>(kAddrXmlAppendChild)(parentXml, nullptr, elemTag);
    if (!childXml) return;

    static constexpr char kHex[16] = {
        '0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f'
    };

    const size_t nFloats = numVecs * 3u;
    std::string buf;
    buf.resize(nFloats * 9u);
    char* dst = &buf[0];
    for (size_t i = 0; i < nFloats; ++i) {
        uint32_t v = first[i];
        dst[0] = kHex[(v >> 28) & 0xFu];
        dst[1] = kHex[(v >> 24) & 0xFu];
        dst[2] = kHex[(v >> 20) & 0xFu];
        dst[3] = kHex[(v >> 16) & 0xFu];
        dst[4] = kHex[(v >> 12) & 0xFu];
        dst[5] = kHex[(v >>  8) & 0xFu];
        dst[6] = kHex[(v >>  4) & 0xFu];
        dst[7] = kHex[ v        & 0xFu];
        dst[8] = ' ';
        dst += 9;
    }

    void* attr = reinterpret_cast<FnXmlGetOrCreateAt>(kAddrXmlGetOrCreateAt)(childXml, nullptr, attrName);
    reinterpret_cast<FnXmlAttrSetCStr>(kAddrXmlAttrSetCStr)(&attr, nullptr, buf.c_str());
    InterlockedIncrement(&g_stats.fastVecSaves);
}

static void* __fastcall hook_FaceSaveToXml(const uint8_t* face, void* /*edx*/, void* faceXml) {
    if (!face || !faceXml) return faceXml;

    const char* const* attrNames = reinterpret_cast<const char* const*>(kPtrFaceAttrNames);
    bool anyAttr = false;
    for (int k = 0; k < 3; ++k) {
        const uint32_t* beg = *reinterpret_cast<const uint32_t* const*>(face + k * 0x10 + 4);
        const uint32_t* end = *reinterpret_cast<const uint32_t* const*>(face + k * 0x10 + 8);
        if (!beg || end <= beg) continue;
        anyAttr = true;

        size_t cnt = static_cast<size_t>(end - beg);
        char stackBuf[256];
        std::string heapBuf;
        char* outStart = stackBuf;
        if (cnt > 20) {
            heapBuf.resize(cnt * 12u + 1u);
            outStart = &heapBuf[0];
        }
        char* p = outStart;
        for (size_t i = 0; i < cnt; ++i) {
            p = writeU32DecSpace(p, beg[i]);
        }
        *p = '\0';

        void* attr = reinterpret_cast<FnXmlGetOrCreateAt>(kAddrXmlGetOrCreateAt)(faceXml, nullptr, attrNames[k]);
        reinterpret_cast<FnXmlAttrSetCStr>(kAddrXmlAttrSetCStr)(&attr, nullptr, outStart);
    }
    if (anyAttr) {
        InterlockedIncrement(&g_stats.fastFaceSaves);
    }
    return faceXml;
}

static bool sehReadXmlAttrBuf(void* xmlNode, const char* targetAttrName, char* outBuf, size_t cap) {
    if (!xmlNode || !targetAttrName || !outBuf || cap == 0) return false;
    outBuf[0] = '\0';
    __try {
        auto fnCStr = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
        auto fnDtor = *reinterpret_cast<FnMsvc8StrDtor const*>(kIatMsvc8StrDtor);
        if (!fnCStr || !fnDtor) return false;

        void* const* beg = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(xmlNode) + 0x40);
        void* const* end = *reinterpret_cast<void* const* const*>(reinterpret_cast<const uint8_t*>(xmlNode) + 0x44);
        if (!beg || end <= beg) return false;

        for (void* const* it = beg; it < end; ++it) {
            void* attrObj = *it;
            if (!attrObj) continue;
            const char* name = fnCStr(reinterpret_cast<const uint8_t*>(attrObj) + 0x04, nullptr);
            if (name && strcmp(name, targetAttrName) == 0) {
                void** vtbl = *reinterpret_cast<void***>(attrObj);
                if (vtbl && vtbl[2]) {
                    alignas(8) uint8_t valStr[32] = {};
                    reinterpret_cast<FnXmlAttrGetVal>(vtbl[2])(attrObj, nullptr, valStr);
                    const char* val = fnCStr(valStr, nullptr);
                    if (val && val[0]) {
                        strncpy_s(outBuf, cap, val, _TRUNCATE);
                    }
                    fnDtor(valStr, nullptr);
                }
                return outBuf[0] != '\0';
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

static std::string readXmlAttrString(void* xmlNode, const char* targetAttrName) {
    char buf[MAX_PATH * 4] = {};
    if (sehReadXmlAttrBuf(xmlNode, targetAttrName, buf, sizeof(buf))) {
        return std::string(buf);
    }
    return {};
}

static void* __fastcall hook_GeomSaveToXml(void* geom, void* /*edx*/, void* parentXml) {
    if (geom && *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(geom) + 0x08) == 0x0F) {
        void* meshType = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(geom) + 0x0C);
        if (meshType && *reinterpret_cast<const uintptr_t*>(meshType) == kVtblMeshType) {
            uint8_t* mt = reinterpret_cast<uint8_t*>(meshType);
            const uint8_t* fBeg = *reinterpret_cast<const uint8_t* const*>(mt + 0x38);
            const uint8_t* fEnd = *reinterpret_cast<const uint8_t* const*>(mt + 0x3C);
            size_t faceCount = (fBeg && fEnd > fBeg) ? static_cast<size_t>(fEnd - fBeg) / 0x30u : 0u;
            if (faceCount >= kHugeMeshExtRefFaces) {
                std::string srcPath = lookupMeshSourcePath(meshType);
                if (!srcPath.empty() && GetFileAttributesA(srcPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    // Temporarily hide the 4 vectors while Geometry::saveToXml runs so Endorphin doesn't
                    // allocate millions of <Face> XML DOM nodes and OOM the 2 GB 32-bit process!
                    uint8_t savedVecs[0x40];
                    memcpy(savedVecs, mt + 0x04, sizeof(savedVecs));
                    *reinterpret_cast<void**>(mt + 0x08) = nullptr; *reinterpret_cast<void**>(mt + 0x0C) = nullptr;
                    *reinterpret_cast<void**>(mt + 0x18) = nullptr; *reinterpret_cast<void**>(mt + 0x1C) = nullptr;
                    *reinterpret_cast<void**>(mt + 0x28) = nullptr; *reinterpret_cast<void**>(mt + 0x2C) = nullptr;
                    *reinterpret_cast<void**>(mt + 0x38) = nullptr; *reinterpret_cast<void**>(mt + 0x3C) = nullptr;

                    void* geomXml = g_origGeomSaveToXml(geom, nullptr, parentXml);

                    memcpy(mt + 0x04, savedVecs, sizeof(savedVecs));
                    if (geomXml) {
                        void* attr = reinterpret_cast<FnXmlGetOrCreateAt>(kAddrXmlGetOrCreateAt)(geomXml, nullptr, "reendoObjPath");
                        reinterpret_cast<FnXmlAttrSetCStr>(kAddrXmlAttrSetCStr)(&attr, nullptr, srcPath.c_str());
                        InterlockedIncrement(&g_stats.extObjSaves);
                    }
                    return geomXml;
                }
            }
        }
    }
    return g_origGeomSaveToXml(geom, nullptr, parentXml);
}

static void __fastcall hook_GeomLoadFromXml(void* geom, void* /*edx*/, void* xmlNode) {
    g_origGeomLoadFromXml(geom, nullptr, xmlNode);
    if (!geom || !xmlNode) return;
    if (*reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(geom) + 0x08) != 0x0F) return;

    void* meshType = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(geom) + 0x0C);
    if (!meshType || *reinterpret_cast<const uintptr_t*>(meshType) != kVtblMeshType) return;
    const uint8_t* mt = reinterpret_cast<const uint8_t*>(meshType);
    const uint8_t* fBeg = *reinterpret_cast<const uint8_t* const*>(mt + 0x38);
    const uint8_t* fEnd = *reinterpret_cast<const uint8_t* const*>(mt + 0x3C);
    if (fBeg && fEnd > fBeg) return; // Already loaded embedded faces

    std::string objPath = readXmlAttrString(xmlNode, "reendoObjPath");
    if (!objPath.empty() && GetFileAttributesA(objPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (fastLoadObjFromFilePath(geom, objPath.c_str())) {
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(geom) + 0x04) = 1; // dirty
            InterlockedIncrement(&g_stats.extObjLoads);
        }
    }
}

template <typename MatchFn, typename DetourFn>
static void install(MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_FAST_MESH", nullptr, 0) > 0) {
        return;
    }

    static const uint8_t kSigObjLoad[7]  = { 0x6A, 0xFF, 0x68, 0xDD, 0xD8, 0x89, 0x00 };
    static const uint8_t kSigObjParse[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
    static const uint8_t kSigMeshDraw[6] = { 0x83, 0xEC, 0x28, 0x53, 0x55, 0x56 };
    static const uint8_t kSigSehProl[6]  = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t kSigGeomSave[7] = { 0x6A, 0xFF, 0x68, 0x80, 0x35, 0x8A, 0x00 };
    static const uint8_t kSigGeomLoad[7] = { 0x6A, 0xFF, 0x68, 0x74, 0x37, 0x8A, 0x00 };

    if (matchBytes(kAddrObjLoadFromFile, kSigObjLoad, sizeof(kSigObjLoad)) &&
        matchBytes(kAddrObjParseStream, kSigObjParse, sizeof(kSigObjParse))) {
        void* trLoad  = nullptr;
        void* trParse = nullptr;
        bool ok1 = writeJumpDetour(kAddrObjLoadFromFile, reinterpret_cast<void*>(&hook_ObjLoadFromFile), 7, &trLoad);
        bool ok2 = writeJumpDetour(kAddrObjParseStream,  reinterpret_cast<void*>(&hook_ObjParseStream),  6, &trParse);
        g_origObjLoadFile = reinterpret_cast<FnObjLoadFile>(trLoad);
        g_origObjParse    = reinterpret_cast<FnObjParseStream>(trParse);
        g_stats.objHooksActive = (ok1 && ok2);
    }

    if (matchBytes(kAddrPrimMeshDraw, kSigMeshDraw, sizeof(kSigMeshDraw))) {
        void* trDraw = nullptr;
        bool ok3 = writeJumpDetour(kAddrPrimMeshDraw, reinterpret_cast<void*>(&hook_PrimMeshDraw), 6, &trDraw);
        g_origPrimMeshDraw = reinterpret_cast<FnPrimMeshDraw>(trDraw);
        g_stats.drawHookActive = ok3;
    }

    if (matchBytes(kAddrWriteVec3ArrayXml, kSigSehProl, sizeof(kSigSehProl)) &&
        matchBytes(kAddrFaceSaveToXml,     kSigSehProl, sizeof(kSigSehProl))) {
        void* trVec  = nullptr;
        void* trFace = nullptr;
        bool ok4 = writeJumpDetour(kAddrWriteVec3ArrayXml, reinterpret_cast<void*>(&hook_WriteVec3ArrayToXml), 6, &trVec);
        bool ok5 = writeJumpDetour(kAddrFaceSaveToXml,     reinterpret_cast<void*>(&hook_FaceSaveToXml),       6, &trFace);
        g_stats.saveHooksActive = (ok4 && ok5);
    }

    if (matchBytes(kAddrGeomSaveToXml,   kSigGeomSave, sizeof(kSigGeomSave)) &&
        matchBytes(kAddrGeomLoadFromXml, kSigGeomLoad, sizeof(kSigGeomLoad))) {
        void* trGS = nullptr;
        void* trGL = nullptr;
        if (writeJumpDetour(kAddrGeomSaveToXml,   reinterpret_cast<void*>(&hook_GeomSaveToXml),   7, &trGS) &&
            writeJumpDetour(kAddrGeomLoadFromXml, reinterpret_cast<void*>(&hook_GeomLoadFromXml), 7, &trGL)) {
            g_origGeomSaveToXml   = reinterpret_cast<FnGeomSaveToXml>(trGS);
            g_origGeomLoadFromXml = reinterpret_cast<FnGeomLoadFromXml>(trGL);
        }
    }

    g_stats.active = (g_stats.objHooksActive || g_stats.drawHookActive || g_stats.saveHooksActive);
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "fastMeshActive=%d objHooks=%d drawHook=%d saveHooks=%d objFast=%ld objFallback=%ld objMs=%ld "
             "directBakes=%ld directTris=%ld bakeMs=%ld fastVecSaves=%ld fastFaceSaves=%ld extObjSaves=%ld extObjLoads=%ld",
             g_stats.active ? 1 : 0,
             g_stats.objHooksActive ? 1 : 0,
             g_stats.drawHookActive ? 1 : 0,
             g_stats.saveHooksActive ? 1 : 0,
             g_stats.objFastLoads,
             g_stats.objFallbacks,
             g_stats.lastObjLoadMs,
             g_stats.directBakes,
             g_stats.directBakeTris,
             g_stats.lastDirectBakeMs,
             g_stats.fastVecSaves,
             g_stats.fastFaceSaves,
             g_stats.extObjSaves,
             g_stats.extObjLoads);
}
#endif // !REENDO_FAST_OBJ_CORE_ONLY

} // namespace EndorphinMeshFast
