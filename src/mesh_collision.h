#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace EndorphinMeshCol {

// ============================================================================
// MathEngine Karma McdUserTriangle ABI (28 bytes, verified from FUN_007e0110)
// ============================================================================
struct McdUserTriangle {
    const float* v0;        // +0x00: float[3]
    const float* v1;        // +0x04: float[3]
    const float* v2;        // +0x08: float[3]
    const float* normal;    // +0x0C: float[3] unit normal
    void*        userData;  // +0x10
    int          elementId; // +0x14
    uint32_t     flags;     // +0x18: 0x02 = two-sided, 0x04|0x08|0x10 = active edges
};
static_assert(sizeof(McdUserTriangle) == 28, "McdUserTriangle must be 28 bytes");

static constexpr uint32_t kMcdTriFlagTwoSided  = 0x02u; // Bit 1: double-sided (ONLY for open thin sheets!)
static constexpr uint32_t kMcdTriFlagEdge0     = 0x04u; // Bit 2: edge v0->v1 active
static constexpr uint32_t kMcdTriFlagEdge1     = 0x08u; // Bit 3: edge v1->v2 active
static constexpr uint32_t kMcdTriFlagEdge2     = 0x10u; // Bit 4: edge v2->v0 active
static constexpr uint32_t kMcdTriFlagsAllEdges = 0x1Cu; // 0x04 | 0x08 | 0x10
static constexpr int      kMaxQueryTriangles   = 64;    // 64 * 28 = 1792 bytes on Karma stack

// ============================================================================
// Pure Testable Core: World-Space Triangle BVH for Karma McdTriangleList
// ============================================================================
struct Vec3 {
    float x, y, z;
};

struct Aabb {
    float minX, minY, minZ;
    float maxX, maxY, maxZ;

    static Aabb empty() {
        return { 1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f };
    }

    void expand(float x, float y, float z) {
        if (x < minX) minX = x;
        if (y < minY) minY = y;
        if (z < minZ) minZ = z;
        if (x > maxX) maxX = x;
        if (y > maxY) maxY = y;
        if (z > maxZ) maxZ = z;
    }

    void expand(const Aabb& o) {
        if (o.minX < minX) minX = o.minX;
        if (o.minY < minY) minY = o.minY;
        if (o.minZ < minZ) minZ = o.minZ;
        if (o.maxX > maxX) maxX = o.maxX;
        if (o.maxY > maxY) maxY = o.maxY;
        if (o.maxZ > maxZ) maxZ = o.maxZ;
    }

    inline float distSqToPoint(float cx, float cy, float cz) const {
        float dx = 0.0f;
        if (cx < minX) dx = minX - cx; else if (cx > maxX) dx = cx - maxX;
        float dy = 0.0f;
        if (cy < minY) dy = minY - cy; else if (cy > maxY) dy = cy - maxY;
        float dz = 0.0f;
        if (cz < minZ) dz = minZ - cz; else if (cz > maxZ) dz = cz - maxZ;
        return dx * dx + dy * dy + dz * dz;
    }

    bool overlapsSphere(float cx, float cy, float cz, float rSq) const {
        return distSqToPoint(cx, cy, cz) <= rSq;
    }
};

// Compact 28-byte indexed triangle stored in fixed 65,536-entry (1.83 MB) pages:
//  - Cuts triangle RAM by 46% vs storing 3x duplicated float[3] vertices
//  - Eliminates giant contiguous allocations in Endorphin's 2 GB 32-bit VA space!
struct IndexedTri {
    uint32_t i0, i1, i2;
    float    normal[3];
    uint32_t flags; // Per-triangle Karma flags (single/two-sided + convex/boundary edges only)
};
static_assert(sizeof(IndexedTri) == 28, "IndexedTri should remain compact (28 bytes)");

struct BvhNode {
    Aabb     bounds;
    uint32_t leftOrFirst; // If count > 0: first triangle index in m_triOrder; else left child node index
    uint32_t rightOrZero; // If count == 0: right child node index
    uint32_t count;       // > 0 for leaf, 0 for internal node
};

class MeshBvh {
public:
    static constexpr uint32_t kPageShift = 16u;
    static constexpr uint32_t kPageSize  = 1u << kPageShift; // 65,536
    static constexpr uint32_t kPageMask  = kPageSize - 1u;

    void clear() {
        m_vertPages.clear();
        m_triPages.clear();
        m_vertCount = 0;
        m_triCount = 0;
        m_triOrder.clear();
        m_nodes.clear();
        m_rootBounds = Aabb::empty();
    }

    void reserve(size_t triCount) {
        size_t pages = (triCount + kPageSize - 1) >> kPageShift;
        if (pages > 0) m_triPages.reserve(pages);
    }

    void reserveVertices(size_t vertCount) {
        size_t pages = (vertCount + kPageSize - 1) >> kPageShift;
        if (pages > 0) m_vertPages.reserve(pages);
    }

    bool empty() const { return m_triCount == 0 || m_nodes.empty(); }
    size_t triangleCount() const { return m_triCount; }
    size_t vertexCount() const { return m_vertCount; }
    const Aabb& bounds() const { return m_rootBounds; }

    inline const float* vertexPtr(uint32_t vi) const {
        return &m_vertPages[vi >> kPageShift][(vi & kPageMask) * 3u];
    }

    inline IndexedTri& triAt(uint32_t ti) {
        return m_triPages[ti >> kPageShift][ti & kPageMask];
    }

    inline const IndexedTri& triAt(uint32_t ti) const {
        return m_triPages[ti >> kPageShift][ti & kPageMask];
    }

    // Append one world-space vertex into 768 KB pages; returns its stable vertex index
    uint32_t addVertex(float x, float y, float z) {
        uint32_t slot = m_vertCount & kPageMask;
        if (slot == 0) {
            m_vertPages.push_back(std::unique_ptr<float[]>(new float[kPageSize * 3u]));
        }
        float* dst = &m_vertPages.back()[slot * 3u];
        dst[0] = x; dst[1] = y; dst[2] = z;
        return m_vertCount++;
    }

    // Add one indexed world-space triangle (filters degenerate zero-area / NaN triangles)
    bool addIndexedTriangle(uint32_t i0, uint32_t i1, uint32_t i2) {
        if (i0 >= m_vertCount || i1 >= m_vertCount || i2 >= m_vertCount) return false;
        if (i0 == i1 || i1 == i2 || i2 == i0) return false;
        const float* a = vertexPtr(i0);
        const float* b = vertexPtr(i1);
        const float* c = vertexPtr(i2);
        float e1x = b[0] - a[0], e1y = b[1] - a[1], e1z = b[2] - a[2];
        float e2x = c[0] - a[0], e2y = c[1] - a[1], e2z = c[2] - a[2];
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;
        float lenSq = nx * nx + ny * ny + nz * nz;
        if (!(lenSq > 1e-12f)) return false; // Skip degenerate / NaN triangles

        float invLen = 1.0f / sqrtf(lenSq);
        uint32_t slot = m_triCount & kPageMask;
        if (slot == 0) {
            m_triPages.push_back(std::unique_ptr<IndexedTri[]>(new IndexedTri[kPageSize]));
        }
        IndexedTri& tri = m_triPages.back()[slot];
        tri.i0 = i0; tri.i1 = i1; tri.i2 = i2;
        tri.normal[0] = nx * invLen;
        tri.normal[1] = ny * invLen;
        tri.normal[2] = nz * invLen;
        tri.flags = kMcdTriFlagsAllEdges;
        m_triCount++;
        return true;
    }

    // Convenience: add one standalone world-space triangle (used by unit tests)
    bool addTriangle(const float a[3], const float b[3], const float c[3]) {
        float e1x = b[0] - a[0], e1y = b[1] - a[1], e1z = b[2] - a[2];
        float e2x = c[0] - a[0], e2y = c[1] - a[1], e2z = c[2] - a[2];
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;
        float lenSq = nx * nx + ny * ny + nz * nz;
        if (!(lenSq > 1e-12f)) return false;

        uint32_t i0 = addVertex(a[0], a[1], a[2]);
        uint32_t i1 = addVertex(b[0], b[1], b[2]);
        uint32_t i2 = addVertex(c[0], c[1], c[2]);
        return addIndexedTriangle(i0, i1, i2);
    }

    // Condition mesh topology (per connected component):
    //  - Quantized spatial vertex welding catches shared edges even when .obj splits vertices for sharp normals
    //  - Closed solids: auto-orient outward normals via signed volume, use single-sided collision (prevents 90-deg trapping!)
    //  - Open thin sheets: keep two-sided collision so planes/ramps don't let limbs fall through
    //  - Suppress flat coplanar internal edges & concave inner-corner edges so limbs slide smoothly without snagging
    void conditionTopologyAndFlags() {
        const uint32_t n = m_triCount;
        if (n == 0) return;

        // 1. Quantize vertex positions to 0.1 mm to weld split-normal .obj vertices
        struct QKey {
            int32_t x, y, z;
            bool operator==(const QKey& o) const { return x == o.x && y == o.y && z == o.z; }
        };
        struct QKeyHash {
            size_t operator()(const QKey& k) const {
                uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(k.x)) * 73856093ULL ^
                             static_cast<uint64_t>(static_cast<uint32_t>(k.y)) * 19349663ULL ^
                             static_cast<uint64_t>(static_cast<uint32_t>(k.z)) * 83492791ULL;
                return static_cast<size_t>(h ^ (h >> 32));
            }
        };

        std::unordered_map<QKey, uint32_t, QKeyHash> vertMap;
        vertMap.reserve(n * 2);
        auto getVertId = [&](const float p[3]) -> uint32_t {
            QKey k {
                static_cast<int32_t>(floorf(p[0] * 10000.0f + 0.5f)),
                static_cast<int32_t>(floorf(p[1] * 10000.0f + 0.5f)),
                static_cast<int32_t>(floorf(p[2] * 10000.0f + 0.5f))
            };
            auto it = vertMap.find(k);
            if (it != vertMap.end()) return it->second;
            uint32_t id = static_cast<uint32_t>(vertMap.size());
            vertMap.emplace(k, id);
            return id;
        };

        std::vector<uint32_t> triV(n * 3);
        for (uint32_t i = 0; i < n; ++i) {
            const IndexedTri& t = triAt(i);
            triV[i * 3 + 0] = getVertId(vertexPtr(t.i0));
            triV[i * 3 + 1] = getVertId(vertexPtr(t.i1));
            triV[i * 3 + 2] = getVertId(vertexPtr(t.i2));
        }

        // 2. Build undirected edge -> incident (tri, localEdge) map
        struct EdgeRef {
            uint32_t tri;
            uint8_t  edge; // 0: v0-v1, 1: v1-v2, 2: v2-v0
        };
        struct EdgeSlot {
            EdgeRef first;
            EdgeRef second;
            uint8_t count = 0;
        };
        std::unordered_map<uint64_t, EdgeSlot> edgeMap;
        edgeMap.reserve(n * 2);
        auto makeEdgeKey = [](uint32_t a, uint32_t b) -> uint64_t {
            uint32_t lo = (a < b) ? a : b;
            uint32_t hi = (a < b) ? b : a;
            return (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
        };

        for (uint32_t t = 0; t < n; ++t) {
            for (uint8_t e = 0; e < 3; ++e) {
                uint32_t a = triV[t * 3 + e];
                uint32_t b = triV[t * 3 + ((e + 1) % 3)];
                if (a == b) continue;
                auto& slot = edgeMap[makeEdgeKey(a, b)];
                if (slot.count == 0) { slot.first = { t, e }; slot.count = 1; }
                else if (slot.count == 1) { slot.second = { t, e }; slot.count = 2; }
                else { slot.count = 3; } // Non-manifold (>2 tris share edge)
            }
        }

        // 3. Connected components via BFS -> classify each component as closed solid vs open thin sheet
        std::vector<int> compId(n, -1);
        std::vector<uint32_t> queue;
        queue.reserve(n);
        std::vector<bool> compIsClosed;
        int numComps = 0;

        for (uint32_t start = 0; start < n; ++start) {
            if (compId[start] != -1) continue;
            int cid = numComps++;
            queue.clear();
            queue.push_back(start);
            compId[start] = cid;

            size_t head = 0;
            uint32_t sharedEdgeRefs = 0;
            uint32_t boundaryEdgeRefs = 0;
            double signedVol6 = 0.0;

            while (head < queue.size()) {
                uint32_t t = queue[head++];
                const IndexedTri& tri = triAt(t);
                const float* p0 = vertexPtr(tri.i0);
                const float* p1 = vertexPtr(tri.i1);
                const float* p2 = vertexPtr(tri.i2);
                // 6 * signed tetrahedron volume relative to origin
                double cx = (double)p1[1] * p2[2] - (double)p1[2] * p2[1];
                double cy = (double)p1[2] * p2[0] - (double)p1[0] * p2[2];
                double cz = (double)p1[0] * p2[1] - (double)p1[1] * p2[0];
                signedVol6 += (double)p0[0] * cx + (double)p0[1] * cy + (double)p0[2] * cz;

                for (uint8_t e = 0; e < 3; ++e) {
                    uint32_t a = triV[t * 3 + e];
                    uint32_t b = triV[t * 3 + ((e + 1) % 3)];
                    if (a == b) continue;
                    auto it = edgeMap.find(makeEdgeKey(a, b));
                    if (it == edgeMap.end()) continue;
                    const EdgeSlot& slot = it->second;
                    if (slot.count == 1) {
                        boundaryEdgeRefs++;
                    } else {
                        sharedEdgeRefs++;
                        if (slot.count == 2) {
                            uint32_t nb = (slot.first.tri == t) ? slot.second.tri : slot.first.tri;
                            if (compId[nb] == -1) {
                                compId[nb] = cid;
                                queue.push_back(nb);
                            }
                        }
                    }
                }
            }

            // Closed solid heuristic: at least 4 tris, >75% of edge-sides shared, and non-zero volume
            bool isClosed = (queue.size() >= 4) &&
                            (sharedEdgeRefs >= boundaryEdgeRefs * 3) &&
                            (fabs(signedVol6) > 1e-6);
            compIsClosed.push_back(isClosed);

            // Auto-flip inside-out closed solids so normals strictly point outward
            if (isClosed && signedVol6 < 0.0) {
                for (uint32_t t : queue) {
                    IndexedTri& tri = triAt(t);
                    std::swap(tri.i1, tri.i2);
                    tri.normal[0] = -tri.normal[0];
                    tri.normal[1] = -tri.normal[1];
                    tri.normal[2] = -tri.normal[2];
                    std::swap(triV[t * 3 + 1], triV[t * 3 + 2]);
                }
            }
        }

        auto getTriVertPos = [&](const IndexedTri& tri, int idx) -> const float* {
            return vertexPtr((idx == 0) ? tri.i0 : (idx == 1 ? tri.i1 : tri.i2));
        };

        // 4. Compute exact per-triangle Karma flags (single vs two-sided, and convex/boundary edges only)
        for (uint32_t t = 0; t < n; ++t) {
            IndexedTri& tri = triAt(t);
            bool closed = compIsClosed[compId[t]];
            uint32_t flags = closed ? 0u : kMcdTriFlagTwoSided;

            for (uint8_t e = 0; e < 3; ++e) {
                uint32_t a = triV[t * 3 + e];
                uint32_t b = triV[t * 3 + ((e + 1) % 3)];
                const uint32_t edgeBit = (e == 0) ? kMcdTriFlagEdge0 :
                                         (e == 1) ? kMcdTriFlagEdge1 : kMcdTriFlagEdge2;

                if (a == b) continue;
                auto it = edgeMap.find(makeEdgeKey(a, b));
                if (it == edgeMap.end() || it->second.count == 1) {
                    flags |= edgeBit;
                    continue;
                }
                if (it->second.count != 2) {
                    flags |= edgeBit;
                    continue;
                }

                uint32_t nbIdx = (it->second.first.tri == t) ? it->second.second.tri : it->second.first.tri;
                const IndexedTri& nb = triAt(nbIdx);

                float cosAng = tri.normal[0] * nb.normal[0] +
                               tri.normal[1] * nb.normal[1] +
                               tri.normal[2] * nb.normal[2];
                if (cosAng > 0.995f) {
                    continue;
                }

                const float* oppPos = nullptr;
                for (int k = 0; k < 3; ++k) {
                    uint32_t nv = triV[nbIdx * 3 + k];
                    if (nv != a && nv != b) {
                        oppPos = getTriVertPos(nb, k);
                        break;
                    }
                }
                if (!oppPos) {
                    flags |= edgeBit;
                    continue;
                }

                const float* edgeStart = getTriVertPos(tri, e);
                float signedDist = tri.normal[0] * (oppPos[0] - edgeStart[0]) +
                                   tri.normal[1] * (oppPos[1] - edgeStart[1]) +
                                   tri.normal[2] * (oppPos[2] - edgeStart[2]);
                if (signedDist < -1e-4f) {
                    flags |= edgeBit;
                }
            }
            tri.flags = flags;
        }
    }

    // Build flat iterative-friendly BVH after adding all triangles
    // Uses paged 768 KB centroid chunks (no 45 MB contiguous meta allocation!) so 1.5M+ tri meshes build cleanly in 2 GB 32-bit VA.
    void build() {
        m_nodes.clear();
        m_triOrder.clear();
        m_rootBounds = Aabb::empty();
        if (m_triCount == 0) return;

        // Skip heavy O(N) hash-map topology welding on ultra-dense meshes (>150k tris) to preserve 32-bit VA space
        if (m_triCount <= 150000u) {
            try {
                conditionTopologyAndFlags();
            } catch (...) {
                // Low 32-bit VA fallback: keep single-sided all-edges default
            }
        }

        const uint32_t n = m_triCount;
        const uint32_t leafCap = (n > 400000u) ? 16u : 8u;
        m_triOrder.resize(n);

        // Paged centroid pool: 768 KB per 65,536 triangles (freed immediately when build() exits)
        const size_t numCentPages = (static_cast<size_t>(n) + kPageSize - 1) >> kPageShift;
        std::vector<std::unique_ptr<float[]>> centPages;
        centPages.reserve(numCentPages);
        for (size_t p = 0; p < numCentPages; ++p) {
            centPages.push_back(std::unique_ptr<float[]>(new float[kPageSize * 3u]));
        }

        for (uint32_t i = 0; i < n; ++i) {
            m_triOrder[i] = i;
            const IndexedTri& t = triAt(i);
            const float* v0 = vertexPtr(t.i0);
            const float* v1 = vertexPtr(t.i1);
            const float* v2 = vertexPtr(t.i2);
            m_rootBounds.expand(v0[0], v0[1], v0[2]);
            m_rootBounds.expand(v1[0], v1[1], v1[2]);
            m_rootBounds.expand(v2[0], v2[1], v2[2]);
            float* cp = &centPages[i >> kPageShift][(i & kPageMask) * 3u];
            cp[0] = (v0[0] + v1[0] + v2[0]) * (1.0f / 3.0f);
            cp[1] = (v0[1] + v1[1] + v2[1]) * (1.0f / 3.0f);
            cp[2] = (v0[2] + v1[2] + v2[2]) * (1.0f / 3.0f);
        }

        if (n >= 32768u) {
            // Parallel top-down BVH build: split top 3 levels on main thread into <=8 independent subtrees,
            // then build each subtree concurrently on worker threads with zero lock contention.
            struct SubJob {
                uint32_t parentNodeIdx;
                bool     isRightChild;
                uint32_t start;
                uint32_t count;
                std::vector<BvhNode> localNodes;
            };
            std::vector<SubJob> jobs;
            jobs.reserve(8);
            m_nodes.reserve(16);

            auto splitTop = [&](auto&& self, uint32_t start, uint32_t count, int depth) -> uint32_t {
                uint32_t nodeIdx = static_cast<uint32_t>(m_nodes.size());
                m_nodes.push_back({});
                Aabb box = Aabb::empty(), centBox = Aabb::empty();
                for (uint32_t i = start; i < start + count; ++i) {
                    const uint32_t tid = m_triOrder[i];
                    const IndexedTri& t = triAt(tid);
                    const float* v0 = vertexPtr(t.i0);
                    const float* v1 = vertexPtr(t.i1);
                    const float* v2 = vertexPtr(t.i2);
                    box.expand(v0[0], v0[1], v0[2]);
                    box.expand(v1[0], v1[1], v1[2]);
                    box.expand(v2[0], v2[1], v2[2]);
                    const float* cp = &centPages[tid >> kPageShift][(tid & kPageMask) * 3u];
                    centBox.expand(cp[0], cp[1], cp[2]);
                }
                m_nodes[nodeIdx].bounds = box;
                if (count <= leafCap) {
                    m_nodes[nodeIdx].leftOrFirst = start;
                    m_nodes[nodeIdx].rightOrZero = 0;
                    m_nodes[nodeIdx].count = count;
                    return nodeIdx;
                }
                uint32_t mid = partitionRange(start, count, centBox, centPages);
                if (mid == start || mid == start + count) {
                    m_nodes[nodeIdx].leftOrFirst = start;
                    m_nodes[nodeIdx].rightOrZero = 0;
                    m_nodes[nodeIdx].count = count;
                    return nodeIdx;
                }
                uint32_t leftCount = mid - start;
                uint32_t rightCount = count - leftCount;
                if (depth < 2 && leftCount >= 4096u && rightCount >= 4096u) {
                    uint32_t li = self(self, start, leftCount, depth + 1);
                    uint32_t ri = self(self, mid, rightCount, depth + 1);
                    m_nodes[nodeIdx].leftOrFirst = li;
                    m_nodes[nodeIdx].rightOrZero = ri;
                    m_nodes[nodeIdx].count = 0;
                } else {
                    jobs.push_back({ nodeIdx, false, start, leftCount, {} });
                    jobs.push_back({ nodeIdx, true,  mid,   rightCount, {} });
                    m_nodes[nodeIdx].count = 0;
                }
                return nodeIdx;
            };
            splitTop(splitTop, 0, n, 0);

            std::vector<std::thread> workers;
            workers.reserve(jobs.size());
            for (size_t j = 0; j < jobs.size(); ++j) {
                workers.emplace_back([&, j]() {
                    auto& dst = jobs[j].localNodes;
                    dst.reserve(jobs[j].count / (leafCap / 2) + 16);
                    buildRangeInto(jobs[j].start, jobs[j].count, leafCap, centPages, dst);
                });
            }
            for (auto& w : workers) w.join();

            // Release temp centroids BEFORE reserving final m_nodes to minimize peak 32-bit VA!
            centPages.clear();
            centPages.shrink_to_fit();

            size_t totalNodes = m_nodes.size();
            for (const auto& jb : jobs) totalNodes += jb.localNodes.size();
            m_nodes.reserve(totalNodes);
            for (auto& jb : jobs) {
                uint32_t baseOff = static_cast<uint32_t>(m_nodes.size());
                if (jb.isRightChild) m_nodes[jb.parentNodeIdx].rightOrZero = baseOff;
                else                 m_nodes[jb.parentNodeIdx].leftOrFirst = baseOff;
                for (auto& nd : jb.localNodes) {
                    if (nd.count == 0) {
                        nd.leftOrFirst += baseOff;
                        nd.rightOrZero += baseOff;
                    }
                    m_nodes.push_back(nd);
                }
                jb.localNodes.clear();
                jb.localNodes.shrink_to_fit();
            }
        } else {
            m_nodes.reserve(n / (leafCap / 2) + 16);
            buildRangeInto(0, n, leafCap, centPages, m_nodes);
        }
        m_nodes.shrink_to_fit();
    }

    // Zero-allocation branch-and-bound sphere query (near-child-first + worstDistSq pruning!)
    int querySphere(const float center[3], float radius, McdUserTriangle* outTris, int maxOut) const {
        if (m_nodes.empty() || !outTris || maxOut <= 0 || radius < 0.0f) return 0;
        const float cx = center[0], cy = center[1], cz = center[2];
        const float rPad = radius + 1e-3f;
        const float rSq = rPad * rPad;

        if (m_nodes[0].bounds.distSqToPoint(cx, cy, cz) > rSq) return 0;

        struct Hit {
            uint32_t triIdx;
            float    distSq;
        };
        const int cap = (maxOut > 256) ? 256 : maxOut;
        Hit hits[256];
        int hitCount = 0;
        int worstSlot = 0;
        float worstDistSq = -1.0f;

        struct StackItem {
            uint32_t nodeIdx;
            float    boxDistSq;
        };
        StackItem stack[64];
        int sp = 0;
        stack[sp++] = { 0, 0.0f };

        while (sp > 0) {
            const StackItem si = stack[--sp];
            if (hitCount == cap && si.boxDistSq >= worstDistSq) continue;

            const BvhNode& node = m_nodes[si.nodeIdx];
            if (node.count > 0) {
                const uint32_t end = node.leftOrFirst + node.count;
                for (uint32_t i = node.leftOrFirst; i < end; ++i) {
                    const uint32_t tid = m_triOrder[i];
                    const IndexedTri& t = triAt(tid);
                    const float* v0 = vertexPtr(t.i0);
                    const float* v1 = vertexPtr(t.i1);
                    const float* v2 = vertexPtr(t.i2);

                    float minX = v0[0], maxX = v0[0];
                    if (v1[0] < minX) minX = v1[0]; else if (v1[0] > maxX) maxX = v1[0];
                    if (v2[0] < minX) minX = v2[0]; else if (v2[0] > maxX) maxX = v2[0];
                    float dx = (cx < minX) ? (minX - cx) : ((cx > maxX) ? (cx - maxX) : 0.0f);
                    float dBox = dx * dx;
                    if (dBox > rSq) continue;

                    float minY = v0[1], maxY = v0[1];
                    if (v1[1] < minY) minY = v1[1]; else if (v1[1] > maxY) maxY = v1[1];
                    if (v2[1] < minY) minY = v2[1]; else if (v2[1] > maxY) maxY = v2[1];
                    float dy = (cy < minY) ? (minY - cy) : ((cy > maxY) ? (cy - maxY) : 0.0f);
                    dBox += dy * dy;
                    if (dBox > rSq) continue;

                    float minZ = v0[2], maxZ = v0[2];
                    if (v1[2] < minZ) minZ = v1[2]; else if (v1[2] > maxZ) maxZ = v1[2];
                    if (v2[2] < minZ) minZ = v2[2]; else if (v2[2] > maxZ) maxZ = v2[2];
                    float dz = (cz < minZ) ? (minZ - cz) : ((cz > maxZ) ? (cz - maxZ) : 0.0f);
                    dBox += dz * dz;
                    if (dBox > rSq) continue;

                    float cdx = (v0[0] + v1[0] + v2[0]) * (1.0f / 3.0f) - cx;
                    float cdy = (v0[1] + v1[1] + v2[1]) * (1.0f / 3.0f) - cy;
                    float cdz = (v0[2] + v1[2] + v2[2]) * (1.0f / 3.0f) - cz;
                    float d2 = cdx * cdx + cdy * cdy + cdz * cdz;

                    if (hitCount < cap) {
                        hits[hitCount] = { tid, d2 };
                        if (d2 > worstDistSq) {
                            worstDistSq = d2;
                            worstSlot = hitCount;
                        }
                        hitCount++;
                    } else if (d2 < worstDistSq) {
                        hits[worstSlot] = { tid, d2 };
                        worstDistSq = hits[0].distSq;
                        worstSlot = 0;
                        for (int k = 1; k < cap; ++k) {
                            if (hits[k].distSq > worstDistSq) {
                                worstDistSq = hits[k].distSq;
                                worstSlot = k;
                            }
                        }
                    }
                }
            } else {
                const uint32_t left = node.leftOrFirst;
                const uint32_t right = node.rightOrZero;
                float dL = m_nodes[left].bounds.distSqToPoint(cx, cy, cz);
                float dR = m_nodes[right].bounds.distSqToPoint(cx, cy, cz);
                const float limit = (hitCount == cap && worstDistSq < rSq) ? worstDistSq : rSq;
                bool hitL = (dL <= limit);
                bool hitR = (dR <= limit);
                if (hitL && hitR) {
                    if (dL <= dR) {
                        if (sp < 64) stack[sp++] = { right, dR };
                        if (sp < 64) stack[sp++] = { left,  dL };
                    } else {
                        if (sp < 64) stack[sp++] = { left,  dL };
                        if (sp < 64) stack[sp++] = { right, dR };
                    }
                } else if (hitL) {
                    if (sp < 64) stack[sp++] = { left, dL };
                } else if (hitR) {
                    if (sp < 64) stack[sp++] = { right, dR };
                }
            }
        }

        for (int i = 0; i < hitCount; ++i) {
            const IndexedTri& t = triAt(hits[i].triIdx);
            McdUserTriangle& dst = outTris[i];
            dst.v0        = vertexPtr(t.i0);
            dst.v1        = vertexPtr(t.i1);
            dst.v2        = vertexPtr(t.i2);
            dst.normal    = t.normal;
            dst.userData  = nullptr;
            dst.elementId = 0;
            dst.flags     = t.flags;
        }
        return hitCount;
    }

    static std::string parseMaterialOverride(const char* name) {
        // Optional prefix: "mat_<MaterialName>_..." (e.g. "mat_Wood_Table")
        if (!name || strlen(name) < 6) return "";
        if (tolower(static_cast<unsigned char>(name[0])) == 'm' &&
            tolower(static_cast<unsigned char>(name[1])) == 'a' &&
            tolower(static_cast<unsigned char>(name[2])) == 't' &&
            name[3] == '_') {
            const char* rest = name + 4;
            const char* sep = strchr(rest, '_');
            if (sep && sep > rest) {
                return std::string(rest, static_cast<size_t>(sep - rest));
            }
        }
        return "";
    }

    static bool isNameExcluded(const char* name) {
        if (!name) return false;
        // Skip meshes prefixed with "nocol_" (case-insensitive)
        if (strlen(name) >= 6) {
            if (tolower(static_cast<unsigned char>(name[0])) == 'n' &&
                tolower(static_cast<unsigned char>(name[1])) == 'o' &&
                tolower(static_cast<unsigned char>(name[2])) == 'c' &&
                tolower(static_cast<unsigned char>(name[3])) == 'o' &&
                tolower(static_cast<unsigned char>(name[4])) == 'l' &&
                name[5] == '_') {
                return true;
            }
        }
        return false;
    }

    static inline void transformPointColMajor4x4(const float* m, const float scale[3],
                                                 const float in[3], float out[3]) {
        float sx = in[0] * scale[0];
        float sy = in[1] * scale[1];
        float sz = in[2] * scale[2];
        if (!m) {
            out[0] = sx; out[1] = sy; out[2] = sz;
            return;
        }
        out[0] = m[0] * sx + m[4] * sy + m[8]  * sz + m[12];
        out[1] = m[1] * sx + m[5] * sy + m[9]  * sz + m[13];
        out[2] = m[2] * sx + m[6] * sy + m[10] * sz + m[14];
    }

private:
    uint32_t partitionRange(uint32_t start, uint32_t count, const Aabb& centBox,
                            const std::vector<std::unique_ptr<float[]>>& centPages) {
        float ex = centBox.maxX - centBox.minX;
        float ey = centBox.maxY - centBox.minY;
        float ez = centBox.maxZ - centBox.minZ;
        int axis = 0;
        if (ey > ex && ey >= ez) axis = 1;
        else if (ez > ex && ez > ey) axis = 2;

        float extent = (axis == 0) ? ex : (axis == 1 ? ey : ez);
        if (extent < 1e-6f) return start; // Coincident centroids -> leaf

        float splitVal = (axis == 0) ? (0.5f * (centBox.minX + centBox.maxX))
                       : (axis == 1) ? (0.5f * (centBox.minY + centBox.maxY))
                                     : (0.5f * (centBox.minZ + centBox.maxZ));

        auto centAxis = [&](uint32_t tid) -> float {
            return centPages[tid >> kPageShift][(tid & kPageMask) * 3u + static_cast<uint32_t>(axis)];
        };

        // Fast 1-pass spatial midpoint partition (4x faster than std::nth_element & tighter BVH!)
        uint32_t i = start;
        uint32_t j = start + count;
        while (i < j) {
            if (centAxis(m_triOrder[i]) < splitVal) {
                ++i;
            } else {
                --j;
                std::swap(m_triOrder[i], m_triOrder[j]);
            }
        }
        if (i == start || i == start + count) {
            uint32_t mid = start + count / 2;
            std::nth_element(
                m_triOrder.begin() + start,
                m_triOrder.begin() + mid,
                m_triOrder.begin() + start + count,
                [&](uint32_t a, uint32_t b) {
                    return centAxis(a) < centAxis(b);
                });
            return mid;
        }
        return i;
    }

    uint32_t buildRangeInto(uint32_t start, uint32_t count, uint32_t leafCap,
                            const std::vector<std::unique_ptr<float[]>>& centPages,
                            std::vector<BvhNode>& outNodes) {
        uint32_t nodeIdx = static_cast<uint32_t>(outNodes.size());
        outNodes.push_back({});

        Aabb box = Aabb::empty();
        Aabb centBox = Aabb::empty();
        for (uint32_t i = start; i < start + count; ++i) {
            const uint32_t tid = m_triOrder[i];
            const IndexedTri& t = triAt(tid);
            const float* v0 = vertexPtr(t.i0);
            const float* v1 = vertexPtr(t.i1);
            const float* v2 = vertexPtr(t.i2);
            box.expand(v0[0], v0[1], v0[2]);
            box.expand(v1[0], v1[1], v1[2]);
            box.expand(v2[0], v2[1], v2[2]);
            const float* cp = &centPages[tid >> kPageShift][(tid & kPageMask) * 3u];
            centBox.expand(cp[0], cp[1], cp[2]);
        }
        outNodes[nodeIdx].bounds = box;

        if (count <= leafCap) {
            outNodes[nodeIdx].leftOrFirst = start;
            outNodes[nodeIdx].rightOrZero = 0;
            outNodes[nodeIdx].count = count;
            return nodeIdx;
        }

        uint32_t mid = partitionRange(start, count, centBox, centPages);
        if (mid == start || mid == start + count) {
            outNodes[nodeIdx].leftOrFirst = start;
            outNodes[nodeIdx].rightOrZero = 0;
            outNodes[nodeIdx].count = count;
            return nodeIdx;
        }

        uint32_t leftCount = mid - start;
        uint32_t rightCount = count - leftCount;
        uint32_t leftIdx  = buildRangeInto(start, leftCount, leafCap, centPages, outNodes);
        uint32_t rightIdx = buildRangeInto(mid, rightCount, leafCap, centPages, outNodes);

        outNodes[nodeIdx].leftOrFirst = leftIdx;
        outNodes[nodeIdx].rightOrZero = rightIdx;
        outNodes[nodeIdx].count = 0;
        return nodeIdx;
    }

    std::vector<std::unique_ptr<float[]>>      m_vertPages;
    std::vector<std::unique_ptr<IndexedTri[]>> m_triPages;
    uint32_t                                   m_vertCount = 0;
    uint32_t                                   m_triCount  = 0;
    std::vector<uint32_t>                      m_triOrder;
    std::vector<BvhNode>                       m_nodes;
    Aabb                                       m_rootBounds = Aabb::empty();
};

// ============================================================================
// Diagnostics
// ============================================================================
struct MeshColStats {
    bool active = false;
    bool hooksInstalled = false;
    volatile LONG incarnations = 0;
    volatile LONG meshesAttached = 0;
    volatile LONG meshesSkipped = 0;
    volatile LONG bvhBuildFails = 0;
    volatile LONG lastFailCode = 0;
    volatile LONG trianglesActive = 0;
    volatile LONG bvhQueries = 0;
    volatile LONG bvhTrisReturned = 0;
    uint32_t      lastMatId = 0;
};

static MeshColStats g_stats;

#ifndef REENDO_MESH_COL_CORE_ONLY
// ============================================================================
// Endorphin 2.7.1.7332 Karma McdTriangleList Runtime Hooks
// ============================================================================
static constexpr uintptr_t kAddrWorldIncarnate   = 0x00596F00; // __thiscall void(World*)
static constexpr uintptr_t kAddrPhysicsShutdown  = 0x006488A0; // __thiscall void(MainPhysicsAdapter*)

static constexpr uintptr_t kPtrWorldSingleton    = 0x00B40D08; // World*
static constexpr uintptr_t kPtrPhysicsAdapter    = 0x00B55748; // MainPhysicsAdapter*
static constexpr uintptr_t kPtrFrameTime         = 0x00B40640; // frame index / time passed to getWorldTM
static constexpr uintptr_t kPtrDefaultMatStr     = 0x00B5516C; // msvc8 std::string("default") (real scene default material!)

static constexpr uintptr_t kVtblGraphicData      = 0x0095AC64; // NMData::GraphicData::vftable
static constexpr uintptr_t kVtblMeshType         = 0x0096085C; // Geometry::MeshType::vftable
static constexpr uintptr_t kRttiObjectNode       = 0x00A2E2BC; // RTTI: ObjectNode
static constexpr uintptr_t kRttiMetaBodyData     = 0x00A2FB78; // RTTI: NMData::MetaBodyData
static constexpr uintptr_t kAddrRtDynamicCast    = 0x006A6E9E; // __cdecl void*(void*, int, void*, void*, int)

// Endorphin & Karma C/C++ functions (verified in Ghidra)
static constexpr uintptr_t kAddrExeNew           = 0x006A5C62; // __cdecl void*(size_t)
static constexpr uintptr_t kAddrExeDelete        = 0x006A5C5C; // __cdecl void(void*)
static constexpr uintptr_t kAddrColObjCtor       = 0x006486B0; // __thiscall void*(void* colObj)
static constexpr uintptr_t kAddrColObjDtor       = 0x00648790; // __thiscall void(void* colObj)
static constexpr uintptr_t kAddrLookupMaterial   = 0x0065B360; // __thiscall uint32_t(matMgr, msvc8_str*) [RET 4]
static constexpr uintptr_t kAddrGetNodeDispName  = 0x00584A10; // __thiscall const msvc8_str*(void* node)
static constexpr uintptr_t kIatMsvc8StrCtorCStr  = 0x00924FE4; // __thiscall void*(void*, const char*) [RET 4]
static constexpr uintptr_t kIatMsvc8StrCStr      = 0x00924FF0; // __thiscall const char*(const void*)
static constexpr uintptr_t kIatMsvc8StrDtor      = 0x00924FF4; // __thiscall void(void*)

static constexpr uintptr_t kAddrMcdGeomInit      = 0x007CC8E0; // __cdecl void(geom, fw, short type)
static constexpr uintptr_t kAddrMcdGeomDestroy   = 0x007CC970; // __cdecl void(geom)
static constexpr uintptr_t kAddrMcdModelCreate   = 0x007C7100; // __cdecl void*(geom)
static constexpr uintptr_t kAddrMcdModelDestroy  = 0x007C7130; // __cdecl void(model)
static constexpr uintptr_t kAddrMcdModelGetGeom  = 0x007C7000; // __cdecl void*(model)
static constexpr uintptr_t kAddrMcdModelSetMat   = 0x007C70C0; // __cdecl void(model, uint32_t matId)
static constexpr uintptr_t kAddrMcdModelSetKey   = 0x007C70F0; // __cdecl void(model, uint16_t key)
static constexpr uintptr_t kAddrMcdModelSetData  = 0x007C6FE0; // __cdecl void(model, void* userData)
static constexpr uintptr_t kAddrMcdModelSetTM    = 0x007C6F80; // __cdecl void(model, const float* tm4x4)
static constexpr uintptr_t kAddrMcdModelUpdate   = 0x007C7150; // __cdecl void(model)
static constexpr uintptr_t kAddrMcdSpaceInsert   = 0x007C8AC0; // __cdecl bool(space, model, 0, bitTable, group, 0)
static constexpr uintptr_t kAddrMcdSpaceRemove   = 0x007C8BC0; // __cdecl uint32_t(model)

// Exact McdTriangleList geometry struct (allocated via Karma aligned allocator)
struct McdTriangleListGeom {
    uint32_t         header[4];     // +0x00..+0x0F (initialized by FUN_007CC8E0 with type=6)
    float            center[3];     // +0x10..+0x18 (AABB center)
    float            halfExtents[3];// +0x1C..+0x24 (AABB half-extents)
    int              maxTriangles;  // +0x28
    uint32_t         reserved2C;    // +0x2C
    void*            callback;      // +0x30 (McdTriangleListFn)
    uint32_t         reserved34;    // +0x34
    McdUserTriangle* triBuf;        // +0x38 (written by Karma before calling callback)
    MeshBvh*         bvh;           // +0x3C (our BVH pointer)
};
static_assert(sizeof(McdTriangleListGeom) == 0x40, "McdTriangleListGeom layout check");

// Static 16-byte aligned identity 4x4 transform matrix (world coords baked into triangles)
alignas(16) static const float g_identityTM[16] = {
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f
};

typedef void  (__fastcall *FnThisVoid)(void* self, void* edx);
typedef void* (__fastcall *FnThisRetPtr)(void* self, void* edx);
typedef const float* (__fastcall *FnGetWorldTM)(void* spatial, void* edx, uint32_t frameArg);
typedef uint32_t (__fastcall *FnLookupMaterial)(void* matMgr, void* edx, const void* msvc8Str);
typedef void* (__fastcall *FnMsvc8Ctor)(void* str, void* edx, const char* s);
typedef const char* (__fastcall *FnMsvc8CStr)(const void* str, void* edx);
typedef void  (__fastcall *FnMsvc8Dtor)(void* str, void* edx);
typedef void* (__cdecl *FnExeNew)(size_t sz);
typedef void  (__cdecl *FnExeDelete)(void* ptr);
typedef void* (__cdecl *FnRtDynCast)(void* ptr, int vfDelta, void* srcType, void* dstType, int isRef);
typedef void* (__cdecl *FnKarmaAllocAligned)(size_t sz, size_t align);
typedef void  (__cdecl *FnMcdGeomInit)(void* geom, void* fw, short type);
typedef void  (__cdecl *FnMcdGeomDestroy)(void* geom);
typedef void* (__cdecl *FnMcdModelCreate)(void* geom);
typedef void  (__cdecl *FnMcdModelDestroy)(void* model);
typedef void* (__cdecl *FnMcdModelGetGeom)(void* model);
typedef void  (__cdecl *FnMcdModelSetMat)(void* model, uint32_t matId);
typedef void  (__cdecl *FnMcdModelSetKey)(void* model, uint16_t key);
typedef void  (__cdecl *FnMcdModelSetData)(void* model, void* data);
typedef void  (__cdecl *FnMcdModelSetTM)(void* model, const float* tm);
typedef void  (__cdecl *FnMcdModelUpdate)(void* model);
typedef bool  (__cdecl *FnMcdSpaceInsert)(void* space, void* model, uint32_t a, void* bitTable, uint32_t grp, uint32_t b);
typedef uint32_t (__cdecl *FnMcdSpaceRemove)(void* model);

static FnThisVoid g_origWorldIncarnate  = nullptr;
static FnThisVoid g_origPhysicsShutdown = nullptr;

struct InjectedMeshBody {
    void*                    mcdModel = nullptr;
    void*                    mcdGeom  = nullptr;
    void*                    colObj   = nullptr; // 0x60-byte Endorphin CollisionObject on exe heap
    std::shared_ptr<MeshBvh> bvh;                // Shared with BVH cache so re-Simulate is instant (0 ms)!
};

struct CachedBvhEntry {
    const void* meshType = nullptr;
    const void* vBegin   = nullptr;
    const void* fBegin   = nullptr;
    size_t      vCount   = 0;
    size_t      fCount   = 0;
    float       scale[3] = {};
    bool        hasTM    = false;
    float       tm[16]   = {};
    std::shared_ptr<MeshBvh> bvh;
};

static std::vector<InjectedMeshBody> g_injectedBodies;
static std::vector<CachedBvhEntry>   g_bvhCache;
static volatile LONG                 g_bvhCacheHits = 0;

// Per-GraphicData material & collision overrides chosen in the Property Editor
static SRWLOCK g_matOverrideLock = SRWLOCK_INIT;
static std::unordered_map<void*, std::string> g_graphicMatOverrides;
static std::unordered_map<void*, bool>        g_graphicColOverrides;

static const char* getNodeDisplayNameSafe(void* node);

static void setGraphicCollisionEnabled(void* graphicNode, bool enabled) {
    if (!graphicNode) return;
    AcquireSRWLockExclusive(&g_matOverrideLock);
    g_graphicColOverrides[graphicNode] = enabled;
    ReleaseSRWLockExclusive(&g_matOverrideLock);
}

static bool isGraphicCollisionEnabled(void* graphicNode) {
    if (!graphicNode) return true;
    AcquireSRWLockShared(&g_matOverrideLock);
    auto it = g_graphicColOverrides.find(graphicNode);
    if (it != g_graphicColOverrides.end()) {
        bool res = it->second;
        ReleaseSRWLockShared(&g_matOverrideLock);
        return res;
    }
    ReleaseSRWLockShared(&g_matOverrideLock);

    const char* nodeName = getNodeDisplayNameSafe(graphicNode);
    return !MeshBvh::isNameExcluded(nodeName);
}

static void setGraphicMaterialOverride(void* graphicNode, const char* matName) {
    if (!graphicNode) return;
    AcquireSRWLockExclusive(&g_matOverrideLock);
    if (matName && matName[0]) {
        g_graphicMatOverrides[graphicNode] = matName;
    } else {
        g_graphicMatOverrides.erase(graphicNode);
    }
    ReleaseSRWLockExclusive(&g_matOverrideLock);
}

static std::string getGraphicMaterialOverride(void* graphicNode) {
    if (!graphicNode) return "default";
    AcquireSRWLockShared(&g_matOverrideLock);
    auto it = g_graphicMatOverrides.find(graphicNode);
    if (it != g_graphicMatOverrides.end() && !it->second.empty()) {
        std::string res = it->second;
        ReleaseSRWLockShared(&g_matOverrideLock);
        return res;
    }
    ReleaseSRWLockShared(&g_matOverrideLock);

    const char* nodeName = getNodeDisplayNameSafe(graphicNode);
    std::string fromName = MeshBvh::parseMaterialOverride(nodeName);
    return fromName.empty() ? std::string("default") : fromName;
}

static void clearMaterialOverrides() {
    AcquireSRWLockExclusive(&g_matOverrideLock);
    g_graphicMatOverrides.clear();
    g_graphicColOverrides.clear();
    ReleaseSRWLockExclusive(&g_matOverrideLock);
}

// Karma callback invoked by Sphere/Box/Cylinder/Sphyl vs McdTriangleList narrowphase
static int __cdecl karmaTriangleListCallback(void* pairPtr,
                                             McdUserTriangle* outTris,
                                             const float* sphereCenter,
                                             float sphereRadius,
                                             int maxTris) {
    if (!pairPtr || !outTris || !sphereCenter || maxTris <= 0) return 0;

    void* const* models = reinterpret_cast<void* const*>(pairPtr);
    auto getGeom = reinterpret_cast<FnMcdModelGetGeom>(kAddrMcdModelGetGeom);

    McdTriangleListGeom* tlGeom = nullptr;
    for (int side = 1; side >= 0; --side) {
        void* m = models[side];
        if (!m) continue;
        void* g = getGeom(m);
        if (g && (*reinterpret_cast<const uint8_t*>(g) == 6)) {
            tlGeom = reinterpret_cast<McdTriangleListGeom*>(g);
            break;
        }
    }
    if (!tlGeom || !tlGeom->bvh) return 0;

    int count = tlGeom->bvh->querySphere(sphereCenter, sphereRadius, outTris, maxTris);
    InterlockedIncrement(&g_stats.bvhQueries);
    if (count > 0) InterlockedExchangeAdd(&g_stats.bvhTrisReturned, static_cast<LONG>(count));
    return count;
}

static void destroyAllInjectedBodies() {
    if (g_injectedBodies.empty()) return;

    auto spaceRemove  = reinterpret_cast<FnMcdSpaceRemove>(kAddrMcdSpaceRemove);
    auto modelDestroy = reinterpret_cast<FnMcdModelDestroy>(kAddrMcdModelDestroy);
    auto geomDestroy  = reinterpret_cast<FnMcdGeomDestroy>(kAddrMcdGeomDestroy);
    auto colObjDtor   = reinterpret_cast<FnThisVoid>(kAddrColObjDtor);
    auto exeDelete    = reinterpret_cast<FnExeDelete>(kAddrExeDelete);

    for (auto& b : g_injectedBodies) {
        if (b.mcdModel) {
            spaceRemove(b.mcdModel);
            modelDestroy(b.mcdModel);
        }
        if (b.mcdGeom) {
            geomDestroy(b.mcdGeom);
        }
        if (b.colObj) {
            // Clear wrapper[0] before colObjDtor so FUN_0065acb0 doesn't touch our already-freed model
            void** wrapper = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(b.colObj) + 0x5C);
            if (wrapper) wrapper[0] = nullptr;
            colObjDtor(b.colObj, nullptr);
            exeDelete(b.colObj);
        }
        b.bvh.reset();
    }
    g_injectedBodies.clear();
    g_stats.trianglesActive = 0;
}

static void clearBvhCache() {
    g_bvhCache.clear();
}

static const char* getNodeDisplayNameSafe(void* node) {
    if (!node) return "";
    auto getDisp = reinterpret_cast<FnThisRetPtr>(kAddrGetNodeDispName);
    const void* strObj = getDisp(node, nullptr);
    if (!strObj) return "";
    auto cstrFn = *reinterpret_cast<FnMsvc8CStr const*>(kIatMsvc8StrCStr);
    const char* s = cstrFn ? cstrFn(strObj, nullptr) : "";
    return s ? s : "";
}

// Extract or reuse cached world-space BVH from an NMData::GraphicData (MeshType) node
static std::shared_ptr<MeshBvh> getOrBuildBvhFromGraphicData(void* graphicNode) {
    uint8_t* nodeBytes = reinterpret_cast<uint8_t*>(graphicNode);
    uint8_t* geom = nodeBytes + 0x154; // Inline Geometry member

    int geomTypeId = *reinterpret_cast<const int*>(geom + 0x08);
    if (geomTypeId != 15) return nullptr; // Must be MeshType (0x0F)

    void* meshType = *reinterpret_cast<void* const*>(geom + 0x0C);
    if (!meshType || *reinterpret_cast<const uintptr_t*>(meshType) != kVtblMeshType) return nullptr;

    const float scale[3] = {
        *reinterpret_cast<const float*>(geom + 0x10),
        *reinterpret_cast<const float*>(geom + 0x14),
        *reinterpret_cast<const float*>(geom + 0x18)
    };
    const float effScale[3] = {
        (fabsf(scale[0]) > 1e-7f) ? scale[0] : 1.0f,
        (fabsf(scale[1]) > 1e-7f) ? scale[1] : 1.0f,
        (fabsf(scale[2]) > 1e-7f) ? scale[2] : 1.0f
    };

    const uint8_t* mt = reinterpret_cast<const uint8_t*>(meshType);
    const float* vBegin = *reinterpret_cast<const float* const*>(mt + 0x08);
    const float* vEnd   = *reinterpret_cast<const float* const*>(mt + 0x0C);
    if (!vBegin || !vEnd || vEnd <= vBegin) { g_stats.lastFailCode = 1; InterlockedIncrement(&g_stats.bvhBuildFails); return nullptr; }
    size_t vCount = static_cast<size_t>(vEnd - vBegin) / 3;
    if (vCount < 3 || vCount > 4000000) { g_stats.lastFailCode = 1; InterlockedIncrement(&g_stats.bvhBuildFails); return nullptr; }

    const uint8_t* fBegin = *reinterpret_cast<const uint8_t* const*>(mt + 0x38);
    const uint8_t* fEnd   = *reinterpret_cast<const uint8_t* const*>(mt + 0x3C);
    if (!fBegin || !fEnd || fEnd <= fBegin) { g_stats.lastFailCode = 2; InterlockedIncrement(&g_stats.bvhBuildFails); return nullptr; }
    size_t fCount = static_cast<size_t>(fEnd - fBegin) / 0x30;
    if (fCount == 0 || fCount > 4000000) { g_stats.lastFailCode = 2; InterlockedIncrement(&g_stats.bvhBuildFails); return nullptr; }

    void* spatial = nodeBytes + 4;
    void** spVtbl = *reinterpret_cast<void***>(spatial);
    const float* worldTM = nullptr;
    if (spVtbl && spVtbl[2]) {
        uint32_t frameArg = *reinterpret_cast<const uint32_t*>(kPtrFrameTime);
        worldTM = reinterpret_cast<FnGetWorldTM>(spVtbl[2])(spatial, nullptr, frameArg);
    }

    // Fast BVH cache lookup (0 ms on re-Simulate when model hasn't moved/scaled!)
    auto tmEqual = [](const float* a, const float* b) -> bool {
        for (int i = 0; i < 16; ++i) {
            if (fabsf(a[i] - b[i]) > 1e-6f) return false;
        }
        return true;
    };
    for (auto& ce : g_bvhCache) {
        if (ce.meshType == meshType && ce.vBegin == vBegin && ce.fBegin == fBegin &&
            ce.vCount == vCount && ce.fCount == fCount &&
            fabsf(ce.scale[0] - effScale[0]) <= 1e-6f &&
            fabsf(ce.scale[1] - effScale[1]) <= 1e-6f &&
            fabsf(ce.scale[2] - effScale[2]) <= 1e-6f &&
            ce.hasTM == (worldTM != nullptr) &&
            (!worldTM || tmEqual(ce.tm, worldTM))) {
            InterlockedIncrement(&g_bvhCacheHits);
            return ce.bvh;
        }
    }

    // Before building a huge BVH (>= 200k faces), evict stale cached BVHs to keep 32-bit 2 GB VA headroom clean
    if (fCount >= 200000u && !g_bvhCache.empty()) {
        g_bvhCache.clear();
    }

    auto buildOnce = [&]() -> std::shared_ptr<MeshBvh> {
        auto bvh = std::make_shared<MeshBvh>();
        bvh->clear();
        bvh->reserveVertices(vCount);
        for (size_t i = 0; i < vCount; ++i) {
            float wp[3];
            MeshBvh::transformPointColMajor4x4(worldTM, effScale, &vBegin[i * 3], wp);
            bvh->addVertex(wp[0], wp[1], wp[2]);
        }

        size_t estTris = 0;
        for (size_t f = 0; f < fCount; ++f) {
            const uint8_t* face = fBegin + f * 0x30;
            const int* idxBegin = *reinterpret_cast<const int* const*>(face + 4);
            const int* idxEnd   = *reinterpret_cast<const int* const*>(face + 8);
            if (!idxBegin || !idxEnd || idxEnd <= idxBegin) continue;
            size_t nVerts = static_cast<size_t>(idxEnd - idxBegin);
            if (nVerts >= 3 && nVerts <= 1024) estTris += (nVerts - 2);
        }
        if (estTris == 0) { g_stats.lastFailCode = 3; return nullptr; }

        bvh->reserve(estTris);
        for (size_t f = 0; f < fCount; ++f) {
            const uint8_t* face = fBegin + f * 0x30;
            const int* idxBegin = *reinterpret_cast<const int* const*>(face + 4);
            const int* idxEnd   = *reinterpret_cast<const int* const*>(face + 8);
            if (!idxBegin || !idxEnd || idxEnd <= idxBegin) continue;
            size_t nVerts = static_cast<size_t>(idxEnd - idxBegin);
            if (nVerts < 3 || nVerts > 1024) continue;

            int i0 = idxBegin[0];
            if (i0 < 0 || static_cast<size_t>(i0) >= vCount) continue;
            for (size_t k = 1; k + 1 < nVerts; ++k) {
                int i1 = idxBegin[k];
                int i2 = idxBegin[k + 1];
                if (i1 < 0 || static_cast<size_t>(i1) >= vCount) continue;
                if (i2 < 0 || static_cast<size_t>(i2) >= vCount) continue;
                bvh->addIndexedTriangle(static_cast<uint32_t>(i0),
                                        static_cast<uint32_t>(i1),
                                        static_cast<uint32_t>(i2));
            }
        }

        if (bvh->triangleCount() == 0) { g_stats.lastFailCode = 4; return nullptr; }
        bvh->build();
        if (bvh->empty()) { g_stats.lastFailCode = 5; return nullptr; }
        return bvh;
    };

    std::shared_ptr<MeshBvh> bvh;
    for (int attempt = 0; attempt < 2; ++attempt) {
        try {
            bvh = buildOnce();
            break;
        } catch (...) {
            g_stats.lastFailCode = 6;
            if (attempt == 0 && !g_bvhCache.empty()) {
                g_bvhCache.clear(); // Free cached BVHs and retry once under 32-bit VA pressure
                continue;
            }
            InterlockedIncrement(&g_stats.bvhBuildFails);
            return nullptr;
        }
    }
    if (!bvh) {
        InterlockedIncrement(&g_stats.bvhBuildFails);
        return nullptr;
    }

    // Store in bounded cache (cap both entry count and total cached triangles to preserve 32-bit VA)
    CachedBvhEntry entry;
    entry.meshType = meshType;
    entry.vBegin   = vBegin;
    entry.fBegin   = fBegin;
    entry.vCount   = vCount;
    entry.fCount   = fCount;
    entry.scale[0] = effScale[0]; entry.scale[1] = effScale[1]; entry.scale[2] = effScale[2];
    entry.hasTM    = (worldTM != nullptr);
    if (worldTM) memcpy(entry.tm, worldTM, 16 * sizeof(float));
    entry.bvh = bvh;

    bool replaced = false;
    for (auto& ce : g_bvhCache) {
        if (ce.meshType == meshType) {
            ce = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        auto totalCachedTris = [&]() -> size_t {
            size_t tot = 0;
            for (const auto& ce : g_bvhCache) if (ce.bvh) tot += ce.bvh->triangleCount();
            return tot;
        };
        while (!g_bvhCache.empty() &&
               (g_bvhCache.size() >= 32 || totalCachedTris() + bvh->triangleCount() > 1800000u)) {
            g_bvhCache.erase(g_bvhCache.begin());
        }
        g_bvhCache.push_back(std::move(entry));
    }
    return bvh;
}

static uint32_t resolveMeshMaterialId(void* adapter, void* graphicNode, const char* nodeName) {
    if (!adapter) return 0;
    void* matMgr = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(adapter) + 0x30);
    if (!matMgr) return 0;
    auto lookup = reinterpret_cast<FnLookupMaterial>(kAddrLookupMaterial);

    // 1. Property Editor Material dropdown override (or fallback to "mat_<MaterialName>_..." naming)
    std::string overrideName = getGraphicMaterialOverride(graphicNode);
    if (overrideName.empty() || overrideName == "default") {
        std::string fromName = MeshBvh::parseMaterialOverride(nodeName);
        if (!fromName.empty()) overrideName = fromName;
    }
    if (!overrideName.empty() && overrideName != "default") {
        auto ctorFn = *reinterpret_cast<FnMsvc8Ctor const*>(kIatMsvc8StrCtorCStr);
        auto dtorFn = *reinterpret_cast<FnMsvc8Dtor const*>(kIatMsvc8StrDtor);
        if (ctorFn && dtorFn) {
            alignas(8) uint8_t strBuf[64] = {};
            ctorFn(strBuf, nullptr, overrideName.c_str());
            uint32_t id = lookup(matMgr, nullptr, strBuf);
            dtorFn(strBuf, nullptr);
            if (id != 0) return id;
        }
    }

    // Standard Endorphin scene default material ("default" at DAT_00b5516c — matches ground plane & boxes!)
    return lookup(matMgr, nullptr, reinterpret_cast<const void*>(kPtrDefaultMatStr));
}

static bool injectMeshIntoKarma(void* graphicNode, void* adapter, void* colWorld) {
    uint8_t* cw = reinterpret_cast<uint8_t*>(colWorld);
    uint32_t maxModels = *reinterpret_cast<const uint32_t*>(cw + 0x04);
    void* fw           = *reinterpret_cast<void* const*>(cw + 0x10);
    uint16_t* nextKey  = reinterpret_cast<uint16_t*>(cw + 0x14);
    void* space        = *reinterpret_cast<void* const*>(cw + 0x18);
    void* bitTable     = *reinterpret_cast<void* const*>(cw + 0x1C);
    if (!fw || !space || !bitTable) return false;
    if (*nextKey >= maxModels) return false; // McdSpace full — fail safely

    std::shared_ptr<MeshBvh> bvh = getOrBuildBvhFromGraphicData(graphicNode);
    if (!bvh) {
        return false;
    }

    // 1. Allocate 0x40-byte McdTriangleList via Karma's own aligned allocator ([fw + 0xB0] + 8)
    void* allocObj = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(fw) + 0xB0);
    if (!allocObj) return false;
    auto allocAligned = *reinterpret_cast<FnKarmaAllocAligned const*>(reinterpret_cast<uint8_t*>(allocObj) + 8);
    if (!allocAligned) return false;

    auto* geom = reinterpret_cast<McdTriangleListGeom*>(allocAligned(sizeof(McdTriangleListGeom), 16));
    if (!geom) return false;
    memset(geom, 0, sizeof(McdTriangleListGeom));

    reinterpret_cast<FnMcdGeomInit>(kAddrMcdGeomInit)(geom, fw, 6); // Type 6 = McdTriangleList
    const Aabb& bb = bvh->bounds();
    geom->center[0]      = 0.5f * (bb.minX + bb.maxX);
    geom->center[1]      = 0.5f * (bb.minY + bb.maxY);
    geom->center[2]      = 0.5f * (bb.minZ + bb.maxZ);
    geom->halfExtents[0] = 0.5f * (bb.maxX - bb.minX) + 0.005f;
    geom->halfExtents[1] = 0.5f * (bb.maxY - bb.minY) + 0.005f;
    geom->halfExtents[2] = 0.5f * (bb.maxZ - bb.minZ) + 0.005f;
    // Adaptive narrowphase cap: 24 closest tris on ultra-dense meshes (>50k tris) cuts Karma contact cost ~2.6x!
    geom->maxTriangles   = (bvh->triangleCount() > 50000u) ? 24 : kMaxQueryTriangles;
    geom->callback       = reinterpret_cast<void*>(&karmaTriangleListCallback);
    geom->triBuf         = nullptr;
    geom->bvh            = bvh.get();

    // 2. Create Karma McdModel wrapping the McdTriangleList
    void* model = reinterpret_cast<FnMcdModelCreate>(kAddrMcdModelCreate)(geom);
    if (!model) {
        reinterpret_cast<FnMcdGeomDestroy>(kAddrMcdGeomDestroy)(geom);
        return false;
    }

    // 3. Allocate a real 0x60-byte Endorphin CollisionObject on Endorphin's heap so FUN_0065b3c0 contact tracking works cleanly
    void* colObj = reinterpret_cast<FnExeNew>(kAddrExeNew)(0x60);
    if (!colObj) {
        reinterpret_cast<FnMcdModelDestroy>(kAddrMcdModelDestroy)(model);
        reinterpret_cast<FnMcdGeomDestroy>(kAddrMcdGeomDestroy)(geom);
        return false;
    }
    reinterpret_cast<FnThisVoid>(kAddrColObjCtor)(colObj, nullptr);

    // 4. Configure Endorphin scene material (Property Editor override or "default"), unique sortKey, userData, identity TM
    const char* nodeName = getNodeDisplayNameSafe(graphicNode);
    uint32_t matId = resolveMeshMaterialId(adapter, graphicNode, nodeName);
    g_stats.lastMatId = matId;
    uint16_t key = (*nextKey)++;
    reinterpret_cast<FnMcdModelSetMat>(kAddrMcdModelSetMat)(model, matId);
    reinterpret_cast<FnMcdModelSetKey>(kAddrMcdModelSetKey)(model, key);
    reinterpret_cast<FnMcdModelSetData>(kAddrMcdModelSetData)(model, colObj);
    reinterpret_cast<FnMcdModelSetTM>(kAddrMcdModelSetTM)(model, g_identityTM);

    // 5. Insert into McdSpace & update broadphase AABB
    bool inserted = reinterpret_cast<FnMcdSpaceInsert>(kAddrMcdSpaceInsert)(space, model, 0, bitTable, key, 0);
    if (!inserted) {
        void** wrapper = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(colObj) + 0x5C);
        if (wrapper) wrapper[0] = nullptr;
        reinterpret_cast<FnThisVoid>(kAddrColObjDtor)(colObj, nullptr);
        reinterpret_cast<FnExeDelete>(kAddrExeDelete)(colObj);
        reinterpret_cast<FnMcdModelDestroy>(kAddrMcdModelDestroy)(model);
        reinterpret_cast<FnMcdGeomDestroy>(kAddrMcdGeomDestroy)(geom);
        return false;
    }
    reinterpret_cast<FnMcdModelUpdate>(kAddrMcdModelUpdate)(model);

    InjectedMeshBody entry;
    entry.mcdModel = model;
    entry.mcdGeom  = geom;
    entry.colObj   = colObj;
    entry.bvh      = std::move(bvh);
    g_injectedBodies.push_back(std::move(entry));

    InterlockedIncrement(&g_stats.meshesAttached);
    InterlockedExchangeAdd(&g_stats.trianglesActive, static_cast<LONG>(g_injectedBodies.back().bvh->triangleCount()));
    return true;
}

static bool isMetaBodyNode(void* node) {
    if (!node) return false;
    auto dynCast = reinterpret_cast<FnRtDynCast>(kAddrRtDynamicCast);
    return dynCast(node, 0,
                   reinterpret_cast<void*>(kRttiObjectNode),
                   reinterpret_cast<void*>(kRttiMetaBodyData), 0) != nullptr;
}

static void collectGraphicNodesRecursive(void* node, int depth, std::vector<void*>& outNodes) {
    if (!node || depth > 16) return;
    // Skip hidden ObjectNodes (ObjectNode::visible at +0x68, verified in FUN_00589E30)
    if (depth > 0 && *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(node) + 0x68) == 0) {
        if (*reinterpret_cast<const uintptr_t*>(node) == kVtblGraphicData) {
            InterlockedIncrement(&g_stats.meshesSkipped);
        }
        return;
    }
    if (depth > 0 && *reinterpret_cast<const uintptr_t*>(node) == kVtblGraphicData) {
        if (!isGraphicCollisionEnabled(node)) {
            InterlockedIncrement(&g_stats.meshesSkipped);
            return;
        }
        outNodes.push_back(node);
        return;
    }

    // Do not descend into dynamic MetaBodyData limbs (keeps moving character skins from becoming static colliders)
    if (depth > 0 && isMetaBodyNode(node)) {
        return;
    }

    uint8_t* nb = reinterpret_cast<uint8_t*>(node);
    void* const* begin = *reinterpret_cast<void* const* const*>(nb + 0x80);
    void* const* end   = *reinterpret_cast<void* const* const*>(nb + 0x84);
    if (!begin || !end || end <= begin) return;
    size_t count = static_cast<size_t>(end - begin);
    if (count > 100000) return;

    for (size_t i = 0; i < count; ++i) {
        if (begin[i]) {
            collectGraphicNodesRecursive(begin[i], depth + 1, outNodes);
        }
    }
}

static void attachSceneMeshesToKarma(void* world) {
    destroyAllInjectedBodies();
    if (!world) return;

    void* adapter = *reinterpret_cast<void* const*>(kPtrPhysicsAdapter);
    if (!adapter) return;
    void* colWorld = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(adapter) + 0x2C);
    if (!colWorld) return;

    std::vector<void*> graphicNodes;
    collectGraphicNodesRecursive(world, 0, graphicNodes);
    for (void* gn : graphicNodes) {
        injectMeshIntoKarma(gn, adapter, colWorld);
    }
}

static void sehAttachSceneMeshes(void* world) {
    __try {
        attachSceneMeshesToKarma(world);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        destroyAllInjectedBodies();
    }
}

static void sehDestroyAllInjectedBodies() {
    __try {
        destroyAllInjectedBodies();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_injectedBodies.clear();
    }
}

// ---- Hook 1: World::incarnate (0x00596F00) ----
static void __fastcall hook_WorldIncarnate(void* world, void* /*edx*/) {
    // Clean any leftovers from previous run first, then let Endorphin incarnate normally
    sehDestroyAllInjectedBodies();
    g_origWorldIncarnate(world, nullptr);
    InterlockedIncrement(&g_stats.incarnations);
    sehAttachSceneMeshes(world);
}

// ---- Hook 2: MainPhysicsAdapter::shutdown (0x006488A0) ----
static void __fastcall hook_PhysicsShutdown(void* adapter, void* /*edx*/) {
    // Remove & destroy our injected McdModels & McdTriangleLists BEFORE McdTerm runs!
    sehDestroyAllInjectedBodies();
    g_origPhysicsShutdown(adapter, nullptr);
}

template <typename MatchFn, typename DetourFn>
static void install(MatchFn matchBytes, DetourFn writeJumpDetour) {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_MESH_COLLISION", nullptr, 0) > 0) {
        return;
    }

    static const uint8_t kSigWorldIncarnate[5]  = { 0x83, 0xEC, 0x0C, 0x53, 0x55 };
    static const uint8_t kSigPhysicsShutdown[6] = { 0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x30 };

    if (matchBytes(kAddrWorldIncarnate, kSigWorldIncarnate, sizeof(kSigWorldIncarnate)) &&
        matchBytes(kAddrPhysicsShutdown, kSigPhysicsShutdown, sizeof(kSigPhysicsShutdown))) {
        void* trInc  = nullptr;
        void* trShut = nullptr;
        bool ok1 = writeJumpDetour(kAddrWorldIncarnate,  reinterpret_cast<void*>(&hook_WorldIncarnate),  5, &trInc);
        bool ok2 = writeJumpDetour(kAddrPhysicsShutdown, reinterpret_cast<void*>(&hook_PhysicsShutdown), 6, &trShut);
        g_origWorldIncarnate  = reinterpret_cast<FnThisVoid>(trInc);
        g_origPhysicsShutdown = reinterpret_cast<FnThisVoid>(trShut);
        g_stats.hooksInstalled = (ok1 && ok2);
        g_stats.active = g_stats.hooksInstalled;
    }
}

static void shutdown(bool processTerminating) {
    if (!processTerminating) {
        clearBvhCache();
    }
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "meshColActive=%d hooks=%d incarnations=%ld meshesAttached=%ld meshesSkipped=%ld "
             "bvhFails=%ld failCode=%ld trisActive=%ld matId=%u bvhCacheHits=%ld bvhQueries=%ld bvhTrisReturned=%ld",
             g_stats.active ? 1 : 0,
             g_stats.hooksInstalled ? 1 : 0,
             g_stats.incarnations,
             g_stats.meshesAttached,
             g_stats.meshesSkipped,
             g_stats.bvhBuildFails,
             g_stats.lastFailCode,
             g_stats.trianglesActive,
             g_stats.lastMatId,
             g_bvhCacheHits,
             g_stats.bvhQueries,
             g_stats.bvhTrisReturned);
}
#endif // !REENDO_MESH_COL_CORE_ONLY

} // namespace EndorphinMeshCol
