#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <xmmintrin.h>
#include <emmintrin.h>
#include <malloc.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace EndorphinKarmaOpt {

struct SparseBlkEntry {
    int    idx;
    float* ptr;
};

typedef void (*FnParallelFor)(int totalItems, int minChunk, void* userCtx,
                              void (*workFn)(void* userCtx, int begin, int end));

// Implemented in karma_solver_avx2.cpp (compiled with /arch:AVX2)
void factorizeSparse_AVX2(int nBlocks,
                          float* invDiag,
                          float** blocks,
                          float*& poolCursor,
                          const int* colMaxRow,
                          const int* rowMinCol,
                          std::vector<SparseBlkEntry>& rowNzPool,
                          std::vector<int>& rowNzOff,
                          std::vector<int>& rowNzCnt,
                          uint64_t& outZeroFillSkipped,
                          FnParallelFor parallelFor);

void solveUnitSlice_AVX2(int nBlocks,
                         const float* invDiag,
                         float* const* blocks,
                         const int* colMaxRow,
                         const int* rowMinCol,
                         float* Ainv,
                         int AinvStride,
                         const int* todoSorted,
                         int m,
                         float* workSoA,
                         int mPad8);

void solveUnitSparse_AVX2(int nBlocks,
                          const float* invDiag,
                          float* const* blocks,
                          const int* colMaxRow,
                          const int* rowMinCol,
                          float* Ainv,
                          int AinvStride,
                          const int* todoSorted,
                          int m,
                          float* workSoA,
                          int mPad8);

struct KarmaOptStats {
    bool active = false;
    bool useAvx2 = false;
    int  poolThreads = 0;
    volatile LONG factorCalls = 0;
    volatile LONG solveUnitCalls = 0;
    volatile LONG solveUnitRhsTotal = 0;
    volatile LONG parallelFactorCalls = 0;
    volatile LONG parallelSolveCalls = 0;
    volatile LONG maxBlocks = 0;
    volatile LONG maxRhs = 0;
    volatile LONG zeroFillSkipped = 0;
    bool chunkGuardActive = false;
    bool poolSpillActive = false;
    volatile LONG oomHits = 0;
    volatile LONG oomRecoveredHeap = 0;
    volatile LONG oomRecoveredVa = 0;
    volatile LONG oomVaTrimmed = 0;
    volatile LONG poolCapHits = 0;
    volatile LONG poolSpills = 0;
    volatile LONG poolSpillFrees = 0;
    volatile LONG poolSpillPeakKB = 0;
};

static KarmaOptStats g_stats;

// Verified Endorphin 2.7.1.7332 keaMatrix_pcSparse_SSE vtable (0x0099ED0C)
static constexpr uintptr_t kVtblSlotFactorize = 0x0099ED18; // [0x0C] -> 0x00801C70
static constexpr uintptr_t kAddrOrigFactorize = 0x00801C70; // __thiscall void(keaMatrix_pcSparse_SSE*)
static constexpr uintptr_t kVtblSlotSolveUnit = 0x0099ED24; // [0x18] -> 0x00801840
static constexpr uintptr_t kAddrOrigSolveUnit = 0x00801840; // __thiscall void(keaMatrix_pcSparse_SSE*, float* Ainv, int* cached, const int* clamped, int numClamped, int AinvStride) [RET 0x14]

struct KeaMatrixPcSparse {
    void*   vftable;     // +0x00
    int     numRows;     // +0x04
    int     numRowsPad;  // +0x08
    int     unk0C;       // +0x0C
    int     unk10;       // +0x10
    int     nBlocks;     // +0x14
    float*  invDiag;     // +0x18
    int     unk1C;       // +0x1C
    float** blocks;      // +0x20
    int     unk24;       // +0x24
    float*  poolCursor;  // +0x28
    int*    colMaxRow;   // +0x2C
    int*    rowMinCol;   // +0x30
};

struct AlignedFloatBuf {
    float* ptr = nullptr;
    size_t cap = 0;

    ~AlignedFloatBuf() {
        if (ptr) _aligned_free(ptr);
    }

    float* ensure(size_t count) {
        if (count > cap) {
            if (ptr) _aligned_free(ptr);
            size_t newCap = (count + 255u) & ~size_t(255u);
            ptr = reinterpret_cast<float*>(_aligned_malloc(newCap * sizeof(float), 32));
            cap = ptr ? newCap : 0;
        }
        return ptr;
    }
};

struct ThreadScratch {
    std::vector<SparseBlkEntry> rowNzPool;
    std::vector<int>            rowNzOff;
    std::vector<int>            rowNzCnt;
    std::vector<int>            todo;
    AlignedFloatBuf             workSoA;
};

static inline ThreadScratch& getThreadScratch() {
    thread_local ThreadScratch s;
    return s;
}

// ============================================================================
// Low-Latency Persistent Spin-Then-Park Thread Pool for Large Karma Islands
//   - Only one caller holds the pool at a time (TryAcquirePool), so parallel
//     small-island solves never oversubscribe.
//   - When bodies collide into a single giant 300+ block island, this splits
//     both factorize panels and solveUnit RHS strips across up to 6 CPU cores!
// ============================================================================
class KarmaThreadPool {
public:
    static constexpr int kMaxWorkers = 5; // + caller thread = up to 6 active cores

    bool init(int desiredExtraWorkers) {
        if (m_initialized) return true;
        if (desiredExtraWorkers <= 0) return false;
        if (desiredExtraWorkers > kMaxWorkers) desiredExtraWorkers = kMaxWorkers;

        m_stop = 0;
        m_numWorkers = 0;

        for (int i = 0; i < desiredExtraWorkers; ++i) {
            WorkerSlot& w = m_slots[i];
            w.pool = this;
            w.slotIdx = i + 1;
            w.targetGen = 0;
            w.doneGen = 0;
            w.sleeping = 0;
            w.wakeEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr); // auto-reset per worker
            if (!w.wakeEvent) break;
            HANDLE h = CreateThread(nullptr, 256 * 1024, &workerEntry, &w, 0, nullptr);
            if (!h) {
                CloseHandle(w.wakeEvent);
                w.wakeEvent = nullptr;
                break;
            }
            m_workers[m_numWorkers++] = h;
        }
        if (m_numWorkers == 0) {
            return false;
        }
        m_initialized = true;
        return true;
    }

    void shutdown(bool processTerminating) {
        if (!m_initialized) return;
        InterlockedExchange(&m_stop, 1);
        for (int i = 0; i < m_numWorkers; ++i) {
            if (m_slots[i].wakeEvent) SetEvent(m_slots[i].wakeEvent);
        }
        if (!processTerminating) {
            WaitForMultipleObjects(static_cast<DWORD>(m_numWorkers), m_workers, TRUE, 1000);
        }
        for (int i = 0; i < m_numWorkers; ++i) {
            if (m_workers[i]) CloseHandle(m_workers[i]);
            m_workers[i] = nullptr;
            if (m_slots[i].wakeEvent) CloseHandle(m_slots[i].wakeEvent);
            m_slots[i].wakeEvent = nullptr;
        }
        m_numWorkers = 0;
        m_initialized = false;
    }

    bool tryAcquire() {
        if (!m_initialized) return false;
        return InterlockedCompareExchange(&m_busy, 1, 0) == 0;
    }

    void release() {
        InterlockedExchange(&m_busy, 0);
    }

    int totalThreads() const { return m_initialized ? (m_numWorkers + 1) : 1; }

    void dispatch(int totalItems, int minChunk, void* userCtx,
                  void (*workFn)(void* userCtx, int begin, int end)) {
        if (!m_initialized || totalItems <= minChunk) {
            workFn(userCtx, 0, totalItems);
            return;
        }
        int maxChunks = (totalItems + minChunk - 1) / minChunk;
        int activeThreads = totalThreads();
        if (activeThreads > maxChunks) activeThreads = maxChunks;
        if (activeThreads <= 1) {
            workFn(userCtx, 0, totalItems);
            return;
        }

        m_jobFn      = workFn;
        m_jobCtx     = userCtx;
        m_jobTotal   = totalItems;
        m_jobThreads = activeThreads;

        const int workersNeeded = activeThreads - 1;
        // Release-publish job ONLY to the exact workers needed (zero race with idle workers,
        // and zero kernel syscalls when workers are warm-spinning between back-to-back panels!)
        LONG expectedGens[kMaxWorkers];
        for (int i = 0; i < workersNeeded; ++i) {
            WorkerSlot& w = m_slots[i];
            LONG g = InterlockedIncrement(&w.targetGen);
            expectedGens[i] = g;
            if (w.sleeping != 0) {
                SetEvent(w.wakeEvent);
            }
        }

        // Caller runs chunk 0
        runSlot(0);

        // Wait strictly for every dispatched worker to complete its exact generation
        // (plain volatile read on x86 TSO avoids bus-locking cacheline ping-pong!)
        for (int i = 0; i < workersNeeded; ++i) {
            WorkerSlot& w = m_slots[i];
            while (w.doneGen != expectedGens[i]) {
                _mm_pause();
            }
        }
    }

private:
    struct alignas(64) WorkerSlot {
        KarmaThreadPool* pool = nullptr;
        int    slotIdx = 0;
        HANDLE wakeEvent = nullptr;
        volatile LONG targetGen = 0;
        volatile LONG doneGen = 0;
        volatile LONG sleeping = 0;
    };

    void runSlot(int slot) {
        int n = m_jobTotal;
        int t = m_jobThreads;
        int begin = (n * slot) / t;
        int end   = (n * (slot + 1)) / t;
        if (begin < end) {
            m_jobFn(m_jobCtx, begin, end);
        }
    }

    static DWORD WINAPI workerEntry(LPVOID param) {
        auto* w = reinterpret_cast<WorkerSlot*>(param);
        KarmaThreadPool* self = w->pool;
        LONG seenGen = 0;
        while (self->m_stop == 0) {
            LONG curGen = w->targetGen;
            if (curGen == seenGen) {
                // Warm spin (~100 us) using read-only TSO loads (zero bus-locking atomics!)
                for (int spin = 0; spin < 4000; ++spin) {
                    _mm_pause();
                    curGen = w->targetGen;
                    if (curGen != seenGen || self->m_stop != 0) break;
                }
            }
            if (self->m_stop != 0) break;
            if (curGen == seenGen) {
                // Park cleanly: publish sleeping=1 with full fence, then re-check targetGen
                InterlockedExchange(&w->sleeping, 1);
                curGen = w->targetGen;
                if (curGen == seenGen && self->m_stop == 0) {
                    WaitForSingleObject(w->wakeEvent, 50);
                }
                InterlockedExchange(&w->sleeping, 0);
                continue;
            }
            seenGen = curGen;
            self->runSlot(w->slotIdx);
            InterlockedExchange(&w->doneGen, seenGen);
        }
        return 0;
    }

    bool   m_initialized = false;
    int    m_numWorkers = 0;
    HANDLE m_workers[kMaxWorkers] = {};
    WorkerSlot m_slots[kMaxWorkers];
    volatile LONG m_stop = 0;
    volatile LONG m_busy = 0;

    void (*m_jobFn)(void*, int, int) = nullptr;
    void*  m_jobCtx = nullptr;
    int    m_jobTotal = 0;
    int    m_jobThreads = 1;
};

static KarmaThreadPool g_pool;

static void poolParallelForBridge(int totalItems, int minChunk, void* userCtx,
                                  void (*workFn)(void* userCtx, int begin, int end)) {
    g_pool.dispatch(totalItems, minChunk, userCtx, workFn);
}

static bool detectAvx2FmaSupport() {
    int info[4] = {};
    __cpuid(info, 0);
    if (info[0] < 7) return false;
    __cpuid(info, 1);
    bool hasOsXsave = (info[2] & (1 << 27)) != 0;
    bool hasAvx     = (info[2] & (1 << 28)) != 0;
    bool hasFma     = (info[2] & (1 << 12)) != 0;
    if (!hasOsXsave || !hasAvx || !hasFma) return false;
    unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ull) != 0x6ull) return false;
    __cpuidex(info, 7, 0);
    bool hasAvx2 = (info[1] & (1 << 5)) != 0;
    return hasAvx2;
}

static inline float invSqrtOrQNaN_SSE2(float v) {
    if (v > 0.0f) {
        __m128 x = _mm_set_ss(v);
        __m128 r = _mm_div_ss(_mm_set_ss(1.0f), _mm_sqrt_ss(x));
        return _mm_cvtss_f32(r);
    }
    uint32_t qnan = 0xFFC00000u;
    float f = 0.0f;
    memcpy(&f, &qnan, sizeof(f));
    return f;
}

// ============================================================================
// SSE2 Fallback (for CPUs without AVX2+FMA3) — still has true sparsity + SoA!
// ============================================================================
static void factorizeSparse_SSE2(int nBlocks,
                                 float* invDiag,
                                 float** blocks,
                                 float*& poolCursor,
                                 const int* colMaxRow,
                                 const int* rowMinCol,
                                 std::vector<SparseBlkEntry>& rowNzPool,
                                 std::vector<int>& rowNzOff,
                                 std::vector<int>& rowNzCnt,
                                 uint64_t& outZeroFillSkipped) {
    if (nBlocks <= 0) return;

    const size_t maxRowCap = static_cast<size_t>(nBlocks);
    if (rowNzPool.size() < maxRowCap * maxRowCap) {
        rowNzPool.resize(maxRowCap * maxRowCap);
    }
    rowNzOff.resize(maxRowCap);
    rowNzCnt.assign(maxRowCap, 0);
    for (int r = 0; r < nBlocks; ++r) {
        rowNzOff[r] = r * nBlocks;
    }

    uint64_t zeroSkipped = 0;

    for (int c = 0; c < nBlocks; ++c) {
        const int cOff = rowNzOff[c];
        const int cCnt = rowNzCnt[c];
        const SparseBlkEntry* cList = rowNzPool.data() + cOff;

        __m128 s0 = _mm_setzero_ps();
        __m128 s1 = _mm_setzero_ps();
        __m128 s2 = _mm_setzero_ps();
        __m128 s3 = _mm_setzero_ps();

        for (int i = 0; i < cCnt; ++i) {
            const float* Lck = cList[i].ptr;
            for (int j = 0; j < 4; ++j) {
                __m128 v = _mm_load_ps(Lck + j * 4);
                s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_shuffle_ps(v, v, 0x00), v));
                s1 = _mm_add_ps(s1, _mm_mul_ps(_mm_shuffle_ps(v, v, 0x55), v));
                s2 = _mm_add_ps(s2, _mm_mul_ps(_mm_shuffle_ps(v, v, 0xAA), v));
                s3 = _mm_add_ps(s3, _mm_mul_ps(_mm_shuffle_ps(v, v, 0xFF), v));
            }
        }

        float* D = blocks[c * nBlocks + c];
        __m128 a0 = _mm_sub_ps(_mm_load_ps(D + 0), s0);
        float d0 = invSqrtOrQNaN_SSE2(_mm_cvtss_f32(a0));
        __m128 vd0 = _mm_set1_ps(d0);
        __m128 l0 = _mm_mul_ps(a0, vd0);
        _mm_store_ps(D + 0, l0);

        s1 = _mm_add_ps(s1, _mm_mul_ps(_mm_shuffle_ps(l0, l0, 0x55), l0));
        s2 = _mm_add_ps(s2, _mm_mul_ps(_mm_shuffle_ps(l0, l0, 0xAA), l0));
        s3 = _mm_add_ps(s3, _mm_mul_ps(_mm_shuffle_ps(l0, l0, 0xFF), l0));

        __m128 a1 = _mm_sub_ps(_mm_load_ps(D + 4), s1);
        float d1 = invSqrtOrQNaN_SSE2(_mm_cvtss_f32(_mm_shuffle_ps(a1, a1, 0x55)));
        __m128 vd1 = _mm_set1_ps(d1);
        alignas(16) float f0[4], f1[4], f2[4], f3[4];
        _mm_store_ps(f0, l0);
        _mm_store_ps(f1, _mm_mul_ps(a1, vd1));
        f1[0] = f0[1];
        __m128 l1 = _mm_load_ps(f1);
        _mm_store_ps(D + 4, l1);

        s2 = _mm_add_ps(s2, _mm_mul_ps(_mm_set1_ps(f1[2]), l1));
        s3 = _mm_add_ps(s3, _mm_mul_ps(_mm_set1_ps(f1[3]), l1));

        __m128 a2 = _mm_sub_ps(_mm_load_ps(D + 8), s2);
        float d2 = invSqrtOrQNaN_SSE2(_mm_cvtss_f32(_mm_shuffle_ps(a2, a2, 0xAA)));
        __m128 vd2 = _mm_set1_ps(d2);
        _mm_store_ps(f2, _mm_mul_ps(a2, vd2));
        f2[0] = f0[2];
        f2[1] = f1[2];
        __m128 l2 = _mm_load_ps(f2);
        _mm_store_ps(D + 8, l2);

        s3 = _mm_add_ps(s3, _mm_mul_ps(_mm_set1_ps(f2[3]), l2));

        __m128 a3 = _mm_sub_ps(_mm_load_ps(D + 12), s3);
        float d3 = invSqrtOrQNaN_SSE2(_mm_cvtss_f32(_mm_shuffle_ps(a3, a3, 0xFF)));
        __m128 vd3 = _mm_set1_ps(d3);
        _mm_store_ps(f3, _mm_mul_ps(a3, vd3));
        f3[0] = f0[3];
        f3[1] = f1[3];
        f3[2] = f2[3];
        _mm_store_ps(D + 12, _mm_load_ps(f3));

        invDiag[c * 4 + 0] = d0;
        invDiag[c * 4 + 1] = d1;
        invDiag[c * 4 + 2] = d2;
        invDiag[c * 4 + 3] = d3;

        __m128 m10 = _mm_set1_ps(f0[1]);
        __m128 m20 = _mm_set1_ps(f0[2]);
        __m128 m30 = _mm_set1_ps(f0[3]);
        __m128 m21 = _mm_set1_ps(f1[2]);
        __m128 m31 = _mm_set1_ps(f1[3]);
        __m128 m32 = _mm_set1_ps(f2[3]);

        int rMax = colMaxRow[c];
        if (rMax >= nBlocks) rMax = nBlocks - 1;

        for (int r = c + 1; r <= rMax; ++r) {
            if (rowMinCol[r] > c) continue;
            float** slot = &blocks[r * nBlocks + c];
            float* Arc = *slot;

            __m128 t0 = _mm_setzero_ps();
            __m128 t1 = _mm_setzero_ps();
            __m128 t2 = _mm_setzero_ps();
            __m128 t3 = _mm_setzero_ps();
            bool anyContrib = false;

            const int rCnt = rowNzCnt[r];
            if (cCnt > 0 && rCnt > 0) {
                const SparseBlkEntry* rList = rowNzPool.data() + rowNzOff[r];
                int ic = 0, ir = 0;
                while (ic < cCnt && ir < rCnt) {
                    int kc = cList[ic].idx;
                    int kr = rList[ir].idx;
                    if (kc < kr) { ++ic; }
                    else if (kr < kc) { ++ir; }
                    else {
                        anyContrib = true;
                        const float* Lck = cList[ic].ptr;
                        const float* Lrk = rList[ir].ptr;
                        for (int j = 0; j < 4; ++j) {
                            __m128 vc = _mm_load_ps(Lck + j * 4);
                            __m128 vr = _mm_load_ps(Lrk + j * 4);
                            t0 = _mm_add_ps(t0, _mm_mul_ps(_mm_shuffle_ps(vc, vc, 0x00), vr));
                            t1 = _mm_add_ps(t1, _mm_mul_ps(_mm_shuffle_ps(vc, vc, 0x55), vr));
                            t2 = _mm_add_ps(t2, _mm_mul_ps(_mm_shuffle_ps(vc, vc, 0xAA), vr));
                            t3 = _mm_add_ps(t3, _mm_mul_ps(_mm_shuffle_ps(vc, vc, 0xFF), vr));
                        }
                        ++ic;
                        ++ir;
                    }
                }
            }

            if (!Arc && !anyContrib) {
                ++zeroSkipped;
                continue;
            }

            __m128 c0, c1, c2, c3;
            if (Arc) {
                c0 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 0), t0), vd0);
                t1 = _mm_add_ps(t1, _mm_mul_ps(m10, c0));
                c1 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 4), t1), vd1);
                t2 = _mm_add_ps(t2, _mm_add_ps(_mm_mul_ps(m20, c0), _mm_mul_ps(m21, c1)));
                c2 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 8), t2), vd2);
                t3 = _mm_add_ps(t3, _mm_add_ps(_mm_mul_ps(m30, c0), _mm_add_ps(_mm_mul_ps(m31, c1), _mm_mul_ps(m32, c2))));
                c3 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 12), t3), vd3);
            } else {
                Arc = poolCursor;
                poolCursor += 16;
                *slot = Arc;
                __m128 z = _mm_setzero_ps();
                c0 = _mm_mul_ps(_mm_sub_ps(z, t0), vd0);
                t1 = _mm_add_ps(t1, _mm_mul_ps(m10, c0));
                c1 = _mm_mul_ps(_mm_sub_ps(z, t1), vd1);
                t2 = _mm_add_ps(t2, _mm_add_ps(_mm_mul_ps(m20, c0), _mm_mul_ps(m21, c1)));
                c2 = _mm_mul_ps(_mm_sub_ps(z, t2), vd2);
                t3 = _mm_add_ps(t3, _mm_add_ps(_mm_mul_ps(m30, c0), _mm_add_ps(_mm_mul_ps(m31, c1), _mm_mul_ps(m32, c2))));
                c3 = _mm_mul_ps(_mm_sub_ps(z, t3), vd3);
            }
            _mm_store_ps(Arc + 0,  c0);
            _mm_store_ps(Arc + 4,  c1);
            _mm_store_ps(Arc + 8,  c2);
            _mm_store_ps(Arc + 12, c3);

            int pos = rowNzOff[r] + rowNzCnt[r]++;
            rowNzPool[pos].idx = c;
            rowNzPool[pos].ptr = Arc;
        }
    }

    outZeroFillSkipped += zeroSkipped;
}

static void solveUnitSparse_SSE2(int nBlocks,
                                 const float* invDiag,
                                 float* const* blocks,
                                 const int* colMaxRow,
                                 const int* rowMinCol,
                                 float* Ainv,
                                 int AinvStride,
                                 const int* todoSorted,
                                 int m,
                                 float* workSoA,
                                 int mPad4) {
    const size_t blkStride = static_cast<size_t>(mPad4) * 4u;
    const size_t totalFloats = static_cast<size_t>(nBlocks) * blkStride;
    memset(workSoA, 0, totalFloats * sizeof(float));

    for (int k = 0; k < m; ++k) {
        int row = todoSorted[k];
        int rb = row >> 2;
        int rl = row & 3;
        if (rb >= 0 && rb < nBlocks) {
            workSoA[static_cast<size_t>(rb) * blkStride + static_cast<size_t>(rl) * mPad4 + k] = 1.0f;
        }
    }

    int activeForRow = 0;
    for (int r = 0; r < nBlocks; ++r) {
        while (activeForRow < m && (todoSorted[activeForRow] >> 2) <= r) ++activeForRow;
        if (activeForRow == 0) continue;

        float* yr0 = workSoA + static_cast<size_t>(r) * blkStride;
        float* yr1 = yr0 + mPad4;
        float* yr2 = yr1 + mPad4;
        float* yr3 = yr2 + mPad4;

        int cStart = rowMinCol ? rowMinCol[r] : 0;
        if (cStart < 0) cStart = 0;

        int activeForCol = 0;
        for (int c = cStart; c < r; ++c) {
            while (activeForCol < activeForRow && (todoSorted[activeForCol] >> 2) <= c) ++activeForCol;
            if (activeForCol == 0) continue;

            const float* Lrc = blocks[r * nBlocks + c];
            if (!Lrc) continue;

            const float* xc0 = workSoA + static_cast<size_t>(c) * blkStride;
            const float* xc1 = xc0 + mPad4;
            const float* xc2 = xc1 + mPad4;
            const float* xc3 = xc2 + mPad4;

            const int kEnd = (activeForCol + 3) & ~3;
            for (int k = 0; k < kEnd; k += 4) {
                __m128 x0 = _mm_load_ps(xc0 + k);
                __m128 x1 = _mm_load_ps(xc1 + k);
                __m128 x2 = _mm_load_ps(xc2 + k);
                __m128 x3 = _mm_load_ps(xc3 + k);

                __m128 y0 = _mm_load_ps(yr0 + k);
                y0 = _mm_sub_ps(y0, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[0]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[4]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[8]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[12]), x3))));
                _mm_store_ps(yr0 + k, y0);

                __m128 y1 = _mm_load_ps(yr1 + k);
                y1 = _mm_sub_ps(y1, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[1]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[5]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[9]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[13]), x3))));
                _mm_store_ps(yr1 + k, y1);

                __m128 y2 = _mm_load_ps(yr2 + k);
                y2 = _mm_sub_ps(y2, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[2]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[6]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[10]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[14]), x3))));
                _mm_store_ps(yr2 + k, y2);

                __m128 y3 = _mm_load_ps(yr3 + k);
                y3 = _mm_sub_ps(y3, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[3]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[7]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[11]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[15]), x3))));
                _mm_store_ps(yr3 + k, y3);
            }
        }

        const float* Lrr = blocks[r * nBlocks + r];
        const float* dPtr = invDiag + r * 4;
        const int kEnd = (activeForRow + 3) & ~3;
        for (int k = 0; k < kEnd; k += 4) {
            __m128 y0 = _mm_mul_ps(_mm_load_ps(yr0 + k), _mm_set1_ps(dPtr[0]));
            __m128 y1 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yr1 + k), _mm_mul_ps(_mm_set1_ps(Lrr[1]), y0)), _mm_set1_ps(dPtr[1]));
            __m128 y2 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yr2 + k), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrr[2]), y0), _mm_mul_ps(_mm_set1_ps(Lrr[6]), y1))), _mm_set1_ps(dPtr[2]));
            __m128 y3 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yr3 + k), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrr[3]), y0), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrr[7]), y1), _mm_mul_ps(_mm_set1_ps(Lrr[11]), y2)))), _mm_set1_ps(dPtr[3]));
            _mm_store_ps(yr0 + k, y0);
            _mm_store_ps(yr1 + k, y1);
            _mm_store_ps(yr2 + k, y2);
            _mm_store_ps(yr3 + k, y3);
        }
        for (int k = activeForRow; k < kEnd; ++k) {
            yr0[k] = 0.0f; yr1[k] = 0.0f; yr2[k] = 0.0f; yr3[k] = 0.0f;
        }
    }

    for (int c = nBlocks - 1; c >= 0; --c) {
        float* yc0 = workSoA + static_cast<size_t>(c) * blkStride;
        float* yc1 = yc0 + mPad4;
        float* yc2 = yc1 + mPad4;
        float* yc3 = yc2 + mPad4;

        int rMax = colMaxRow ? colMaxRow[c] : (nBlocks - 1);
        if (rMax >= nBlocks) rMax = nBlocks - 1;

        for (int r = rMax; r > c; --r) {
            const float* Lrc = blocks[r * nBlocks + c];
            if (!Lrc) continue;

            const float* xr0 = workSoA + static_cast<size_t>(r) * blkStride;
            const float* xr1 = xr0 + mPad4;
            const float* xr2 = xr1 + mPad4;
            const float* xr3 = xr2 + mPad4;

            for (int k = 0; k < mPad4; k += 4) {
                __m128 x0 = _mm_load_ps(xr0 + k);
                __m128 x1 = _mm_load_ps(xr1 + k);
                __m128 x2 = _mm_load_ps(xr2 + k);
                __m128 x3 = _mm_load_ps(xr3 + k);

                __m128 y0 = _mm_load_ps(yc0 + k);
                y0 = _mm_sub_ps(y0, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[0]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[1]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[2]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[3]), x3))));
                _mm_store_ps(yc0 + k, y0);

                __m128 y1 = _mm_load_ps(yc1 + k);
                y1 = _mm_sub_ps(y1, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[4]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[5]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[6]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[7]), x3))));
                _mm_store_ps(yc1 + k, y1);

                __m128 y2 = _mm_load_ps(yc2 + k);
                y2 = _mm_sub_ps(y2, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[8]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[9]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[10]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[11]), x3))));
                _mm_store_ps(yc2 + k, y2);

                __m128 y3 = _mm_load_ps(yc3 + k);
                y3 = _mm_sub_ps(y3, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[12]), x0), _mm_mul_ps(_mm_set1_ps(Lrc[13]), x1)),
                                               _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lrc[14]), x2), _mm_mul_ps(_mm_set1_ps(Lrc[15]), x3))));
                _mm_store_ps(yc3 + k, y3);
            }
        }

        const float* Lcc = blocks[c * nBlocks + c];
        const float* dPtr = invDiag + c * 4;
        for (int k = 0; k < mPad4; k += 4) {
            __m128 x3 = _mm_mul_ps(_mm_load_ps(yc3 + k), _mm_set1_ps(dPtr[3]));
            __m128 x2 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yc2 + k), _mm_mul_ps(_mm_set1_ps(Lcc[14]), x3)), _mm_set1_ps(dPtr[2]));
            __m128 x1 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yc1 + k), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lcc[13]), x3), _mm_mul_ps(_mm_set1_ps(Lcc[9]), x2))), _mm_set1_ps(dPtr[1]));
            __m128 x0 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(yc0 + k), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lcc[12]), x3), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(Lcc[8]), x2), _mm_mul_ps(_mm_set1_ps(Lcc[4]), x1)))), _mm_set1_ps(dPtr[0]));
            _mm_store_ps(yc0 + k, x0);
            _mm_store_ps(yc1 + k, x1);
            _mm_store_ps(yc2 + k, x2);
            _mm_store_ps(yc3 + k, x3);
        }
    }

    const int nRows = nBlocks * 4;
    for (int k = 0; k < m; ++k) {
        float* dst = Ainv + static_cast<size_t>(todoSorted[k]) * static_cast<size_t>(AinvStride);
        for (int r = 0; r < nBlocks; ++r) {
            const float* src = workSoA + static_cast<size_t>(r) * blkStride + k;
            dst[r * 4 + 0] = src[0];
            dst[r * 4 + 1] = src[mPad4];
            dst[r * 4 + 2] = src[mPad4 * 2];
            dst[r * 4 + 3] = src[mPad4 * 3];
        }
        if (AinvStride > nRows) {
            memset(dst + nRows, 0, static_cast<size_t>(AinvStride - nRows) * sizeof(float));
        }
    }
}

static void updateAtomicMax(volatile LONG* target, LONG val) {
    LONG cur = *target;
    while (val > cur) {
        LONG prev = InterlockedCompareExchange(target, val, cur);
        if (prev == cur) break;
        cur = prev;
    }
}

struct ParallelSolveCtx {
    int nBlocks;
    const float* invDiag;
    float* const* blocks;
    const int* colMaxRow;
    const int* rowMinCol;
    float* Ainv;
    int AinvStride;
    const int* todoSorted;
};

static void parallelSolveWorker_AVX2(void* userCtx, int begin, int end) {
    auto* c = reinterpret_cast<const ParallelSolveCtx*>(userCtx);
    int chunk = end - begin;
    if (chunk <= 0) return;
    ThreadScratch& sc = getThreadScratch();
    // Each worker tiles its own RHS slice into L2-resident <=64-column strips
    int tile = (chunk < 64) ? chunk : 64;
    int tilePad8 = (tile + 7) & ~7;
    float* work = sc.workSoA.ensure(static_cast<size_t>(c->nBlocks) * 4u * static_cast<size_t>(tilePad8));
    if (!work) return;
    solveUnitSparse_AVX2(c->nBlocks, c->invDiag, c->blocks, c->colMaxRow, c->rowMinCol,
                         c->Ainv, c->AinvStride, c->todoSorted + begin, chunk, work, tilePad8);
}

// ---- Hook 1: keaMatrix_pcSparse_SSE::factorize (vtable slot 0x0099ED18) ----
static void __fastcall hook_Factorize(KeaMatrixPcSparse* self, void* /*edx*/) {
    if (!self || self->nBlocks <= 0) return;
    InterlockedIncrement(&g_stats.factorCalls);
    updateAtomicMax(&g_stats.maxBlocks, self->nBlocks);

    ThreadScratch& sc = getThreadScratch();
    uint64_t zeroSkipped = 0;
    if (g_stats.useAvx2) {
        bool acquiredPool = (self->nBlocks >= 48) && g_pool.tryAcquire();
        if (acquiredPool) {
            InterlockedIncrement(&g_stats.parallelFactorCalls);
        }
        factorizeSparse_AVX2(self->nBlocks, self->invDiag, self->blocks, self->poolCursor,
                             self->colMaxRow, self->rowMinCol,
                             sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, zeroSkipped,
                             acquiredPool ? &poolParallelForBridge : nullptr);
        if (acquiredPool) {
            g_pool.release();
        }
    } else {
        factorizeSparse_SSE2(self->nBlocks, self->invDiag, self->blocks, self->poolCursor,
                             self->colMaxRow, self->rowMinCol,
                             sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, zeroSkipped);
    }
    if (zeroSkipped > 0) {
        InterlockedExchangeAdd(&g_stats.zeroFillSkipped, static_cast<LONG>(zeroSkipped));
    }
}

// ---- Hook 2: keaMatrix_pcSparse_SSE::solveUnit (vtable slot 0x0099ED24) ----
static void __fastcall hook_SolveUnit(KeaMatrixPcSparse* self, void* /*edx*/,
                                      float* Ainv, int* cached, const int* clamped,
                                      int numClamped, int AinvStride) {
    if (!self || self->nBlocks <= 0 || numClamped <= 0) return;
    InterlockedIncrement(&g_stats.solveUnitCalls);

    ThreadScratch& sc = getThreadScratch();
    sc.todo.clear();
    sc.todo.reserve(static_cast<size_t>(numClamped));
    for (int i = 0; i < numClamped; ++i) {
        int colIdx = clamped[i];
        if (cached[colIdx] == 0) {
            cached[colIdx] = 1;
            sc.todo.push_back(colIdx);
        }
    }
    const int m = static_cast<int>(sc.todo.size());
    if (m == 0) return;

    InterlockedExchangeAdd(&g_stats.solveUnitRhsTotal, m);
    updateAtomicMax(&g_stats.maxRhs, m);

    if (m > 1) {
        std::sort(sc.todo.begin(), sc.todo.end());
    }

    const int nBlocks = self->nBlocks;
    if (g_stats.useAvx2 && m > 4) {
        // Multi-core dispatch on large islands (m >= 24 RHS columns and nBlocks >= 32)!
        if (m >= 24 && nBlocks >= 32 && g_pool.tryAcquire()) {
            InterlockedIncrement(&g_stats.parallelSolveCalls);
            ParallelSolveCtx pctx = {
                nBlocks, self->invDiag, self->blocks, self->colMaxRow, self->rowMinCol,
                Ainv, AinvStride, sc.todo.data()
            };
            g_pool.dispatch(m, 16, &pctx, &parallelSolveWorker_AVX2);
            g_pool.release();
            return;
        }
        const int tile = (m < 64) ? m : 64;
        const int tilePad8 = (tile + 7) & ~7;
        float* work = sc.workSoA.ensure(static_cast<size_t>(nBlocks) * 4u * static_cast<size_t>(tilePad8));
        if (work) {
            solveUnitSparse_AVX2(nBlocks, self->invDiag, self->blocks,
                                 self->colMaxRow, self->rowMinCol,
                                 Ainv, AinvStride, sc.todo.data(), m, work, tilePad8);
            return;
        }
    }

    const int mPad4 = (m + 3) & ~3;
    float* work = sc.workSoA.ensure(static_cast<size_t>(nBlocks) * 4u * static_cast<size_t>(mPad4));
    if (work) {
        solveUnitSparse_SSE2(nBlocks, self->invDiag, self->blocks,
                             self->colMaxRow, self->rowMinCol,
                             Ainv, AinvStride, sc.todo.data(), m, work, mPad4);
    }
}

// ============================================================================
// Karma MeChunk OOM Guard + Spill-Capable KeaPool (High-Impact Crash Fix)
// ============================================================================
// Fixes 0x007F2718 / 0x007F26AF (WRITE at 0x00000000) crashes on high-impact
// collisions in Endorphin's 2 GB 32-bit address space:
//   1. MdtKeaMemoryRequired (0x007DA220) computes ~21*N^2 bytes per thread and
//      can ask for 150-500+ MB contiguous (or overflow signed 32-bit int at
//      N >= 10,362), causing MeChunkGetMemory to return NULL and FUN_007F2660
//      to write to Jstore = 0x00000000.
//   2. We cap the contiguous MeChunk request at 32 MB (zero overhead on normal
//      frames) and hook keaPoolAlloc (0x007D9680) / keaPoolPop (0x007D9610) /
//      keaPoolInit (0x007D9630) so any giant per-partition matrix (A, Achol,
//      Ainv) that doesn't fit in the contiguous pool spills cleanly to its own
//      independent VirtualAlloc block and is VirtualFree'd immediately on
//      keaPoolPop / step end.
static constexpr uintptr_t kAddrMeChunkTerm          = 0x007D6260; // __cdecl void(int* chunk)
static constexpr uintptr_t kAddrMeChunkSetMode       = 0x007D6290; // __cdecl void(int* chunk, int mode)
static constexpr uintptr_t kAddrMeChunkGetMemory     = 0x007D62D0; // __cdecl void*(int* chunk, int size)
static constexpr uintptr_t kAddrMeChunkPutMemory     = 0x007D6360; // __cdecl void(int* chunk, void* ptr)
static constexpr uintptr_t kAddrKeaPoolPop           = 0x007D9610; // __cdecl void(uint32_t* pool)
static constexpr uintptr_t kAddrKeaPoolInit          = 0x007D9630; // __stdcall void(uint32_t* pools, void* memPool, int totalSize, int numThreads)
static constexpr uintptr_t kAddrKeaPoolAlloc         = 0x007D9680; // __cdecl void*(uint32_t* pool, int size, const char* name, void* ctx)
static constexpr uintptr_t kAddrMdtKeaMemoryRequired = 0x007DA220; // __cdecl int(const uint32_t*, int, int, int, int, int)

static constexpr int kMaxContiguousKeaPoolBytes = 32 * 1024 * 1024; // 32 MB

typedef void  (__cdecl *FnMeChunkTerm)(int* chunk);
typedef void  (__cdecl *FnMeChunkSetMode)(int* chunk, int mode);
typedef void* (__cdecl *FnMeChunkGetMemory)(int* chunk, int size);
typedef void  (__cdecl *FnMeChunkPutMemory)(int* chunk, void* ptr);
typedef int   (__cdecl *FnMdtKeaMemoryRequired)(const uint32_t* rowsPerPart, int numParts,
                                                int maxRows, int maxRowsExcPad,
                                                int maxBodies, int numThreads);

static FnMeChunkTerm          g_origMeChunkTerm          = nullptr;
static FnMeChunkSetMode       g_origMeChunkSetMode       = nullptr;
static FnMeChunkGetMemory     g_origMeChunkGetMemory     = nullptr;
static FnMeChunkPutMemory     g_origMeChunkPutMemory     = nullptr;
static FnMdtKeaMemoryRequired g_origMdtKeaMemoryRequired = nullptr;

struct VaBlock {
    void* ptr;
    int   size;
};

struct PoolSpillEntry {
    uint32_t* pool;
    int       depth;
    void*     ptr;
    size_t    size;
};

static void (*g_oomEvictCb)() = nullptr;
static CRITICAL_SECTION g_vaLock;
static bool             g_vaLockInit = false;
static volatile LONG    g_vaActiveCount = 0;
static std::vector<VaBlock> g_vaPtrs;

static CRITICAL_SECTION g_spillLock;
static bool             g_spillLockInit = false;
static volatile LONG    g_poolSpillCount = 0;
static std::vector<PoolSpillEntry> g_poolSpills;
struct SpillCacheEntry {
    void*  ptr;
    size_t size;
};
static std::vector<SpillCacheEntry> g_spillCache;
static size_t g_spillCacheBytes = 0;
static constexpr size_t kMaxSpillCacheBlocks = 12;
static constexpr size_t kMaxSpillCacheBytes  = 96u * 1024u * 1024u;
static void* volatile   g_activeKeaPoolBase = nullptr;
alignas(64) static uint8_t g_keaDummyZeroBuf[64] = {};

static void setOomEvictCallback(void (*fn)()) {
    g_oomEvictCb = fn;
}

static void recordVaPtr(void* p, int sz) {
    if (!p || !g_vaLockInit) return;
    EnterCriticalSection(&g_vaLock);
    g_vaPtrs.push_back({ p, sz });
    InterlockedIncrement(&g_vaActiveCount);
    LeaveCriticalSection(&g_vaLock);
}

static bool takeVaPtr(void* p) {
    if (!p || g_vaActiveCount == 0 || !g_vaLockInit) return false;
    bool found = false;
    EnterCriticalSection(&g_vaLock);
    for (size_t i = 0; i < g_vaPtrs.size(); ++i) {
        if (g_vaPtrs[i].ptr == p) {
            g_vaPtrs[i] = g_vaPtrs.back();
            g_vaPtrs.pop_back();
            InterlockedDecrement(&g_vaActiveCount);
            found = true;
            break;
        }
    }
    LeaveCriticalSection(&g_vaLock);
    return found;
}

static bool hasVaPtr(void* p) {
    if (!p || g_vaActiveCount == 0 || !g_vaLockInit) return false;
    bool found = false;
    EnterCriticalSection(&g_vaLock);
    for (const VaBlock& b : g_vaPtrs) {
        if (b.ptr == p) { found = true; break; }
    }
    LeaveCriticalSection(&g_vaLock);
    return found;
}

static int lookupVaSize(void* p) {
    if (!p || g_vaActiveCount == 0 || !g_vaLockInit) return 0;
    int sz = 0;
    EnterCriticalSection(&g_vaLock);
    for (const VaBlock& b : g_vaPtrs) {
        if (b.ptr == p) { sz = b.size; break; }
    }
    LeaveCriticalSection(&g_vaLock);
    return sz;
}

static void drainSpillCache() {
    if (!g_spillLockInit) return;
    EnterCriticalSection(&g_spillLock);
    for (const SpillCacheEntry& c : g_spillCache) {
        if (c.ptr) VirtualFree(c.ptr, 0, MEM_RELEASE);
    }
    g_spillCache.clear();
    g_spillCacheBytes = 0;
    LeaveCriticalSection(&g_spillLock);
}

static void recycleOrFreeSpillLocked(void* p, size_t sz) {
    if (!p) return;
    if (g_spillCache.size() < kMaxSpillCacheBlocks && (g_spillCacheBytes + sz) <= kMaxSpillCacheBytes) {
        g_spillCache.push_back({ p, sz });
        g_spillCacheBytes += sz;
    } else {
        VirtualFree(p, 0, MEM_RELEASE);
    }
}

static void freePoolSpillsForPool(uint32_t* pool, int newDepth) {
    if (g_poolSpillCount == 0 || !g_spillLockInit) return;
    EnterCriticalSection(&g_spillLock);
    size_t i = 0;
    while (i < g_poolSpills.size()) {
        if (g_poolSpills[i].pool == pool && g_poolSpills[i].depth > newDepth) {
            void*  p  = g_poolSpills[i].ptr;
            size_t sz = g_poolSpills[i].size;
            g_poolSpills[i] = g_poolSpills.back();
            g_poolSpills.pop_back();
            InterlockedDecrement(&g_poolSpillCount);
            InterlockedIncrement(&g_stats.poolSpillFrees);
            recycleOrFreeSpillLocked(p, sz);
        } else {
            ++i;
        }
    }
    LeaveCriticalSection(&g_spillLock);
}

static void flushAllPoolSpills() {
    if (g_poolSpillCount == 0 || !g_spillLockInit) return;
    EnterCriticalSection(&g_spillLock);
    for (const PoolSpillEntry& e : g_poolSpills) {
        recycleOrFreeSpillLocked(e.ptr, e.size);
        InterlockedIncrement(&g_stats.poolSpillFrees);
    }
    g_poolSpills.clear();
    InterlockedExchange(&g_poolSpillCount, 0);
    LeaveCriticalSection(&g_spillLock);
}

static void* __cdecl hook_KeaPoolAlloc(uint32_t* pool, int size, const char* /*name*/, void* /*ctx*/) {
    if (size <= 0) {
        if (pool && pool[0] != 0) {
            return reinterpret_cast<void*>(static_cast<uintptr_t>(pool[0]));
        }
        return g_keaDummyZeroBuf;
    }

    const uint32_t uSize = static_cast<uint32_t>(size);
    if (pool && pool[0] != 0) {
        const uint64_t cur  = static_cast<uint64_t>(pool[0]);
        const uint64_t end  = static_cast<uint64_t>(pool[1]);
        const uint64_t next = cur + static_cast<uint64_t>(uSize);
        if (next <= end) {
            pool[0] = static_cast<uint32_t>(next);
            return reinterpret_cast<void*>(static_cast<uintptr_t>(cur));
        }
    }

    // Fast path: reuse a warm cached spill VA block (zero syscalls, zero page-fault zero-fills!)
    void* va = nullptr;
    size_t allocSz = static_cast<size_t>(uSize);
    if (g_spillLockInit) {
        EnterCriticalSection(&g_spillLock);
        size_t bestIdx = static_cast<size_t>(-1);
        size_t bestSz  = static_cast<size_t>(-1);
        const size_t maxFit = static_cast<size_t>(uSize) * 2u + 65536u;
        for (size_t i = 0; i < g_spillCache.size(); ++i) {
            size_t csz = g_spillCache[i].size;
            if (csz >= uSize && csz <= maxFit && csz < bestSz) {
                bestSz  = csz;
                bestIdx = i;
            }
        }
        if (bestIdx != static_cast<size_t>(-1)) {
            va = g_spillCache[bestIdx].ptr;
            allocSz = g_spillCache[bestIdx].size;
            g_spillCacheBytes -= allocSz;
            g_spillCache[bestIdx] = g_spillCache.back();
            g_spillCache.pop_back();
            g_poolSpills.push_back({ pool, pool ? static_cast<int>(pool[2]) : 0, va, allocSz });
            InterlockedIncrement(&g_poolSpillCount);
        }
        LeaveCriticalSection(&g_spillLock);
    }
    if (va) {
        InterlockedIncrement(&g_stats.poolSpills);
        updateAtomicMax(&g_stats.poolSpillPeakKB, static_cast<LONG>((allocSz + 1023u) >> 10));
        return va;
    }

    // Cold spill path: allocate via VirtualAlloc (drain spill cache on OOM before retrying)
    va = VirtualAlloc(nullptr, allocSz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!va) {
        drainSpillCache();
        if (g_oomEvictCb) g_oomEvictCb();
        va = VirtualAlloc(nullptr, allocSz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    if (va) {
        if (g_spillLockInit) {
            EnterCriticalSection(&g_spillLock);
            g_poolSpills.push_back({ pool, pool ? static_cast<int>(pool[2]) : 0, va, allocSz });
            InterlockedIncrement(&g_poolSpillCount);
            LeaveCriticalSection(&g_spillLock);
        }
        InterlockedIncrement(&g_stats.poolSpills);
        updateAtomicMax(&g_stats.poolSpillPeakKB, static_cast<LONG>((allocSz + 1023u) >> 10));
        return va;
    }
    return nullptr;
}

static void __cdecl hook_KeaPoolPop(uint32_t* pool) {
    if (!pool) return;
    int depth = static_cast<int>(pool[2]);
    if (depth > 0) {
        int newDepth = depth - 1;
        pool[0] = pool[3 + newDepth];
        pool[2] = static_cast<uint32_t>(newDepth);
        if (g_poolSpillCount > 0) {
            freePoolSpillsForPool(pool, newDepth);
        }
    }
}

static void __stdcall hook_KeaPoolInit(uint32_t* pools, void* memPool, int totalSize, int numThreads) {
    if (!pools || numThreads <= 0) return;
    g_activeKeaPoolBase = memPool;

    if (!memPool || totalSize <= 0) {
        for (int i = 0; i < numThreads; ++i) {
            pools[i * 6 + 0] = 0;
            pools[i * 6 + 1] = 0;
            pools[i * 6 + 2] = 0;
        }
        return;
    }

    int vaSz = lookupVaSize(memPool);
    if (vaSz > 0 && vaSz < totalSize) {
        totalSize = vaSz;
    }

    int perThread = totalSize / numThreads;
    uintptr_t cur = reinterpret_cast<uintptr_t>(memPool);
    for (int i = 0; i < numThreads; ++i) {
        pools[i * 6 + 0] = static_cast<uint32_t>(cur);
        pools[i * 6 + 1] = static_cast<uint32_t>(cur + static_cast<uintptr_t>(perThread));
        pools[i * 6 + 2] = 0;
        cur += static_cast<uintptr_t>(perThread);
    }
}

static int __cdecl hook_MdtKeaMemoryRequired(const uint32_t* rowsPerPart, int numParts,
                                             int maxRows, int maxRowsExcPad,
                                             int maxBodies, int numThreads) {
    // At maxRowsExcPad >= 1200, FUN_007D9C60 (~21*N^2) already exceeds 32 MB
    // (and overflows signed 32-bit int at N >= 10,362). Cap contiguous MeChunk
    // at 32 MB so giant matrices spill independently via hook_KeaPoolAlloc!
    if (maxRowsExcPad >= 1200 || numThreads <= 0 || numThreads > 64) {
        InterlockedIncrement(&g_stats.poolCapHits);
        return kMaxContiguousKeaPoolBytes;
    }
    int orig = g_origMdtKeaMemoryRequired(rowsPerPart, numParts, maxRows, maxRowsExcPad, maxBodies, numThreads);
    if (orig <= 0 || orig > kMaxContiguousKeaPoolBytes) {
        InterlockedIncrement(&g_stats.poolCapHits);
        return kMaxContiguousKeaPoolBytes;
    }
    return orig;
}

static void __cdecl hook_MeChunkTerm(int* chunk) {
    if (g_vaActiveCount > 0 && chunk && chunk[0] != 0) {
        void* p = reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(chunk[0])));
        if (takeVaPtr(p)) {
            VirtualFree(p, 0, MEM_RELEASE);
            chunk[0] = 0;
            chunk[1] = 0;
            return;
        }
    }
    g_origMeChunkTerm(chunk);
}

static void __cdecl hook_MeChunkSetMode(int* chunk, int mode) {
    if (g_vaActiveCount > 0 && chunk && chunk[4] != mode && chunk[5] == 0 && chunk[4] == 1 && chunk[0] != 0) {
        void* p = reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(chunk[0])));
        if (takeVaPtr(p)) {
            VirtualFree(p, 0, MEM_RELEASE);
            chunk[0] = 0;
            chunk[1] = 0;
            chunk[4] = mode;
            return;
        }
    }
    g_origMeChunkSetMode(chunk, mode);
}

static void* __cdecl hook_MeChunkGetMemory(int* chunk, int size) {
    // Guard against signed 32-bit overflow from callers
    if (size <= 0) {
        size = 4 * 1024 * 1024;
    }

    // If growing a VirtualAlloc-backed chunk, release it via VirtualFree before native resize
    if (g_vaActiveCount > 0 && chunk && chunk[1] < size && chunk[0] != 0) {
        void* oldP = reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(chunk[0])));
        if (takeVaPtr(oldP)) {
            VirtualFree(oldP, 0, MEM_RELEASE);
            chunk[0] = 0;
            chunk[1] = 0;
        }
    }

    void* mem = g_origMeChunkGetMemory(chunk, size);
    if (mem || !chunk) {
        return mem;
    }

    // OOM Recovery Path (native CRT allocator returned NULL!)
    InterlockedIncrement(&g_stats.oomHits);

    // Step 1: Drain spill cache + evict unused BVH cache and retry Karma's native allocator
    drainSpillCache();
    if (g_oomEvictCb) {
        g_oomEvictCb();
        mem = g_origMeChunkGetMemory(chunk, size);
        if (mem) {
            InterlockedIncrement(&g_stats.oomRecoveredHeap);
            return mem;
        }
    }

    // Step 2: Fall back to page-aligned VirtualAlloc (bypasses CRT heap fragmentation!)
    void* va = VirtualAlloc(nullptr, static_cast<size_t>(size), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    int actualSz = size;
    if (!va && g_stats.poolSpillActive && size > (4 * 1024 * 1024)) {
        // Under severe 2 GB fragmentation, step down pool size so hook_KeaPoolAlloc can spill matrices
        static const int kFallbacks[] = { 16 * 1024 * 1024, 8 * 1024 * 1024, 4 * 1024 * 1024, 1 * 1024 * 1024 };
        for (int fb : kFallbacks) {
            if (fb >= size) continue;
            va = VirtualAlloc(nullptr, static_cast<size_t>(fb), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (va) {
                actualSz = fb;
                break;
            }
        }
    }
    if (va) {
        recordVaPtr(va, actualSz);
        chunk[0] = static_cast<int>(reinterpret_cast<uintptr_t>(va));
        chunk[1] = actualSz;
        chunk[5] = 1;
        if (chunk[2] < actualSz) chunk[2] = actualSz;
        InterlockedIncrement(&g_stats.oomRecoveredVa);
        return va;
    }

    return nullptr;
}

static void __cdecl hook_MeChunkPutMemory(int* chunk, void* ptr) {
    if (g_poolSpillCount > 0) {
        void* p = ptr ? ptr : (chunk ? reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(chunk[0]))) : nullptr);
        if (p == g_activeKeaPoolBase) {
            flushAllPoolSpills();
            g_activeKeaPoolBase = nullptr;
        }
    }

    if (g_vaActiveCount > 0 && chunk && chunk[5] != 0) {
        void* p = ptr ? ptr : reinterpret_cast<void*>(static_cast<uintptr_t>(static_cast<uint32_t>(chunk[0])));
        if (p && hasVaPtr(p)) {
            // Release immediately if mode==2 OR if this was a large (>16 MB) spike allocation
            if (chunk[4] == 2 || chunk[1] > (16 * 1024 * 1024)) {
                if (takeVaPtr(p)) {
                    VirtualFree(p, 0, MEM_RELEASE);
                    chunk[0] = 0;
                    chunk[1] = 0;
                    chunk[5] = 0;
                    InterlockedIncrement(&g_stats.oomVaTrimmed);
                    return;
                }
            }
            chunk[5] = 0;
            return;
        }
    }
    g_origMeChunkPutMemory(chunk, ptr);
}

static bool patchDirectJump5(uintptr_t target, void* detour, const uint8_t* expectedSig, size_t sigLen) {
    if (expectedSig && sigLen > 0 && memcmp(reinterpret_cast<const void*>(target), expectedSig, sigLen) != 0) {
        return false;
    }
    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(target), 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    uint8_t jmp[5];
    jmp[0] = 0xE9;
    int32_t fwdRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(detour) - (target + 5));
    memcpy(jmp + 1, &fwdRel, 4);
    memcpy(reinterpret_cast<void*>(target), jmp, 5);
    VirtualProtect(reinterpret_cast<void*>(target), 5, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(target), 5);
    return true;
}

static void* installTrampolineN(uintptr_t target, void* detour, uint8_t* trampSlot,
                                const uint8_t* expectedSig, size_t stealBytes) {
    if (stealBytes < 5 || stealBytes > 10) return nullptr;
    if (memcmp(reinterpret_cast<const void*>(target), expectedSig, stealBytes) != 0) return nullptr;
    memcpy(trampSlot, expectedSig, stealBytes);
    trampSlot[stealBytes] = 0xE9;
    int32_t backRel = static_cast<int32_t>((target + stealBytes) - (reinterpret_cast<uintptr_t>(trampSlot) + stealBytes + 5));
    memcpy(trampSlot + stealBytes + 1, &backRel, 4);

    DWORD oldProt = 0, dummy = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(target), stealBytes, PAGE_EXECUTE_READWRITE, &oldProt)) return nullptr;
    uint8_t jmp[10];
    jmp[0] = 0xE9;
    int32_t fwdRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(detour) - (target + 5));
    memcpy(jmp + 1, &fwdRel, 4);
    for (size_t i = 5; i < stealBytes; ++i) jmp[i] = 0x90;
    memcpy(reinterpret_cast<void*>(target), jmp, stealBytes);
    VirtualProtect(reinterpret_cast<void*>(target), stealBytes, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(target), stealBytes);
    return trampSlot;
}

static void* installMeChunkTrampoline(uintptr_t target, void* detour, uint8_t* trampSlot) {
    static const uint8_t kSig[5] = { 0x56, 0x8B, 0x74, 0x24, 0x08 }; // PUSH ESI; MOV ESI, [ESP+8]
    return installTrampolineN(target, detour, trampSlot, kSig, 5);
}

static void install() {
    if (GetEnvironmentVariableA("ENDORPHIN_NO_KARMA_OPT", nullptr, 0) > 0) {
        return;
    }

    // Install Karma MeChunk OOM recovery guard + Spill-Capable KeaPool
    if (GetEnvironmentVariableA("ENDORPHIN_NO_KARMA_OOM_GUARD", nullptr, 0) == 0) {
        InitializeCriticalSection(&g_vaLock);
        g_vaLockInit = true;
        InitializeCriticalSection(&g_spillLock);
        g_spillLockInit = true;
        uint8_t* page = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (page) {
            void* t0 = installMeChunkTrampoline(kAddrMeChunkTerm,      reinterpret_cast<void*>(&hook_MeChunkTerm),      page + 0);
            void* t1 = installMeChunkTrampoline(kAddrMeChunkSetMode,   reinterpret_cast<void*>(&hook_MeChunkSetMode),   page + 16);
            void* t2 = installMeChunkTrampoline(kAddrMeChunkGetMemory, reinterpret_cast<void*>(&hook_MeChunkGetMemory), page + 32);
            void* t3 = installMeChunkTrampoline(kAddrMeChunkPutMemory, reinterpret_cast<void*>(&hook_MeChunkPutMemory), page + 48);
            g_origMeChunkTerm      = reinterpret_cast<FnMeChunkTerm>(t0);
            g_origMeChunkSetMode   = reinterpret_cast<FnMeChunkSetMode>(t1);
            g_origMeChunkGetMemory = reinterpret_cast<FnMeChunkGetMemory>(t2);
            g_origMeChunkPutMemory = reinterpret_cast<FnMeChunkPutMemory>(t3);
            g_stats.chunkGuardActive = (t0 && t1 && t2 && t3);

            // Install Spill-Capable KeaPool hooks (0x007D9680 / 0x007D9610 / 0x007D9630 / 0x007DA220)
            static const uint8_t kSigPoolAlloc[5] = { 0x56, 0x8B, 0x74, 0x24, 0x08 };
            static const uint8_t kSigPoolPop[5]   = { 0x8B, 0x44, 0x24, 0x04, 0x8B };
            static const uint8_t kSigPoolInit[5]  = { 0x8B, 0x44, 0x24, 0x0C, 0x56 };
            static const uint8_t kSigMemReq[6]    = { 0x51, 0x53, 0x8B, 0x5C, 0x24, 0x10 };
            bool pAlloc = patchDirectJump5(kAddrKeaPoolAlloc, reinterpret_cast<void*>(&hook_KeaPoolAlloc), kSigPoolAlloc, 5);
            bool pPop   = patchDirectJump5(kAddrKeaPoolPop,   reinterpret_cast<void*>(&hook_KeaPoolPop),   kSigPoolPop,   5);
            bool pInit  = patchDirectJump5(kAddrKeaPoolInit,  reinterpret_cast<void*>(&hook_KeaPoolInit),  kSigPoolInit,  5);
            void* tReq  = nullptr;
            if (pAlloc && pPop && pInit) {
                tReq = installTrampolineN(kAddrMdtKeaMemoryRequired,
                                          reinterpret_cast<void*>(&hook_MdtKeaMemoryRequired),
                                          page + 64, kSigMemReq, 6);
                g_origMdtKeaMemoryRequired = reinterpret_cast<FnMdtKeaMemoryRequired>(tReq);
            }
            g_stats.poolSpillActive = (pAlloc && pPop && pInit && tReq != nullptr);
        }
    }

    g_stats.useAvx2 = detectAvx2FmaSupport();
    if (GetEnvironmentVariableA("ENDORPHIN_KARMA_SSE2_ONLY", nullptr, 0) > 0) {
        g_stats.useAvx2 = false;
    }

    auto* slotFact  = reinterpret_cast<uintptr_t*>(kVtblSlotFactorize);
    auto* slotSolve = reinterpret_cast<uintptr_t*>(kVtblSlotSolveUnit);
    if (*slotFact == kAddrOrigFactorize && *slotSolve == kAddrOrigSolveUnit) {
        DWORD old1 = 0, old2 = 0, dummy = 0;
        if (VirtualProtect(slotFact, sizeof(uintptr_t), PAGE_READWRITE, &old1)) {
            if (VirtualProtect(slotSolve, sizeof(uintptr_t), PAGE_READWRITE, &old2)) {
                *slotFact  = reinterpret_cast<uintptr_t>(&hook_Factorize);
                *slotSolve = reinterpret_cast<uintptr_t>(&hook_SolveUnit);
                VirtualProtect(slotSolve, sizeof(uintptr_t), old2, &dummy);
                g_stats.active = true;
            }
            VirtualProtect(slotFact, sizeof(uintptr_t), old1, &dummy);
        }
    }

    if (g_stats.active && g_stats.useAvx2 && GetEnvironmentVariableA("ENDORPHIN_NO_KARMA_MT", nullptr, 0) == 0) {
        SYSTEM_INFO si = {};
        GetSystemInfo(&si);
        int cores = static_cast<int>(si.dwNumberOfProcessors);
        int extra = (cores >= 4) ? std::min(cores / 2, KarmaThreadPool::kMaxWorkers) : 0;
        if (extra > 0 && g_pool.init(extra)) {
            g_stats.poolThreads = g_pool.totalThreads();
        }
    }
}

static void shutdown(bool processTerminating) {
    g_pool.shutdown(processTerminating);
}

static inline void formatDiagSummary(char* buf, size_t cap) {
    snprintf(buf, cap,
             "karmaOptActive=%d avx2=%d poolThreads=%d factorCalls=%ld parFactor=%ld "
             "solveUnitCalls=%ld parSolve=%ld rhsTotal=%ld maxBlocks=%ld maxRhs=%ld zeroFillSkipped=%ld "
             "oomGuard=%d oomHits=%ld oomHeap=%ld oomVa=%ld oomTrim=%ld "
             "poolSpill=%d capHits=%ld spills=%ld spillFrees=%ld spillPeakKB=%ld",
             g_stats.active ? 1 : 0,
             g_stats.useAvx2 ? 1 : 0,
             g_stats.poolThreads,
             g_stats.factorCalls,
             g_stats.parallelFactorCalls,
             g_stats.solveUnitCalls,
             g_stats.parallelSolveCalls,
             g_stats.solveUnitRhsTotal,
             g_stats.maxBlocks,
             g_stats.maxRhs,
             g_stats.zeroFillSkipped,
             g_stats.chunkGuardActive ? 1 : 0,
             g_stats.oomHits,
             g_stats.oomRecoveredHeap,
             g_stats.oomRecoveredVa,
             g_stats.oomVaTrimmed,
             g_stats.poolSpillActive ? 1 : 0,
             g_stats.poolCapHits,
             g_stats.poolSpills,
             g_stats.poolSpillFrees,
             g_stats.poolSpillPeakKB);
}

} // namespace EndorphinKarmaOpt
