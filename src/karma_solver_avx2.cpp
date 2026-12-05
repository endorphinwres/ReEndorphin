// Compiled with /arch:AVX2 and called ONLY after runtime CPUID confirms AVX2 + FMA3 + OS YMM support.
#include <immintrin.h>
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <vector>

namespace EndorphinKarmaOpt {

struct SparseBlkEntry {
    int    idx;
    float* ptr;
};

static inline float invSqrtOrQNaN(float v) {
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

// 256-bit AVX2+FMA3 4x4 block outer-product accumulate:
//   t01 (cols 0,1) += Lrk * [Lck_col0, Lck_col1]^T
//   t23 (cols 2,3) += Lrk * [Lck_col2, Lck_col3]^T
// Uses only 6 YMM registers (zero stack spills on 32-bit x86!) and halves FMA count vs 128-bit.
static inline void accum4x4Outer_AVX2(const float* Lrk, const float* Lck,
                                      __m256& t01, __m256& t23) {
    for (int j = 0; j < 4; ++j) {
        // Direct memory vbroadcastf128 (zero stack spill / zero store-forwarding stall!)
        __m256 vr = _mm256_broadcast_ps(reinterpret_cast<const __m128*>(Lrk + j * 4));
        const float* ccol = Lck + j * 4;
        // Pack [c0,c0,c0,c0 | c1,c1,c1,c1] and [c2,c2,c2,c2 | c3,c3,c3,c3]
        __m256 vc01 = _mm256_set_m128(_mm_broadcast_ss(ccol + 1), _mm_broadcast_ss(ccol + 0));
        __m256 vc23 = _mm256_set_m128(_mm_broadcast_ss(ccol + 3), _mm_broadcast_ss(ccol + 2));
        t01 = _mm256_fmadd_ps(vc01, vr, t01);
        t23 = _mm256_fmadd_ps(vc23, vr, t23);
    }
}

struct FactorPanelCtx {
    int nBlocks;
    int c;
    int cCnt;
    const SparseBlkEntry* cList;
    float** blocks;
    float* volatile* poolCursorPtr;
    const int* rowMinCol;
    SparseBlkEntry* rowNzPool;
    const int* rowNzOff;
    int* rowNzCnt;
    alignas(16) float diagF0[4];
    alignas(16) float diagF1[4];
    alignas(16) float diagF2[4];
    alignas(16) float invD[4];
};

// Processes an independent range of off-diagonal rows [rBegin, rEnd) for column c.
// Safe to run concurrently across multiple threads (disjoint r slots, atomic pool bump).
void factorizePanelRange_AVX2(const FactorPanelCtx& ctx, int rBegin, int rEnd, uint64_t& outZeroSkipped) {
    const int nBlocks = ctx.nBlocks;
    const int c       = ctx.c;
    const int cCnt    = ctx.cCnt;
    const SparseBlkEntry* cList = ctx.cList;

    __m128 vd0 = _mm_set1_ps(ctx.invD[0]);
    __m128 vd1 = _mm_set1_ps(ctx.invD[1]);
    __m128 vd2 = _mm_set1_ps(ctx.invD[2]);
    __m128 vd3 = _mm_set1_ps(ctx.invD[3]);
    __m128 m10 = _mm_set1_ps(ctx.diagF0[1]);
    __m128 m20 = _mm_set1_ps(ctx.diagF0[2]);
    __m128 m30 = _mm_set1_ps(ctx.diagF0[3]);
    __m128 m21 = _mm_set1_ps(ctx.diagF1[2]);
    __m128 m31 = _mm_set1_ps(ctx.diagF1[3]);
    __m128 m32 = _mm_set1_ps(ctx.diagF2[3]);

    uint64_t zeroSkipped = 0;

    for (int r = rBegin; r < rEnd; ++r) {
        if (ctx.rowMinCol[r] > c) continue;

        float** slot = &ctx.blocks[r * nBlocks + c];
        float* Arc = *slot;

        __m256 t01 = _mm256_setzero_ps();
        __m256 t23 = _mm256_setzero_ps();
        bool anyContrib = false;

        const int rCnt = ctx.rowNzCnt[r];
        if (cCnt > 0 && rCnt > 0) {
            const SparseBlkEntry* rList = ctx.rowNzPool + ctx.rowNzOff[r];
            int ic = 0, ir = 0;
            // Fast skip when row r starts later than cList[0]
            while (ic < cCnt && ir < rCnt) {
                int kc = cList[ic].idx;
                int kr = rList[ir].idx;
                if (kc < kr) {
                    ++ic;
                } else if (kr < kc) {
                    ++ir;
                } else {
                    anyContrib = true;
                    accum4x4Outer_AVX2(rList[ir].ptr, cList[ic].ptr, t01, t23);
                    ++ic;
                    ++ir;
                }
            }
        }

        if (!Arc && !anyContrib) {
            ++zeroSkipped;
            continue;
        }

        __m128 t0 = _mm256_castps256_ps128(t01);
        __m128 t1 = _mm256_extractf128_ps(t01, 1);
        __m128 t2 = _mm256_castps256_ps128(t23);
        __m128 t3 = _mm256_extractf128_ps(t23, 1);

        __m128 c0, c1, c2, c3;
        if (Arc) {
            c0 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 0), t0), vd0);
            t1 = _mm_fmadd_ps(m10, c0, t1);
            c1 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 4), t1), vd1);
            t2 = _mm_fmadd_ps(m20, c0, t2);
            t2 = _mm_fmadd_ps(m21, c1, t2);
            c2 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 8), t2), vd2);
            t3 = _mm_fmadd_ps(m30, c0, t3);
            t3 = _mm_fmadd_ps(m31, c1, t3);
            t3 = _mm_fmadd_ps(m32, c2, t3);
            c3 = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(Arc + 12), t3), vd3);
        } else {
            // Lock-free 64-byte bump allocation from Kea pool cursor (32-bit pointer)
            LONG prev = InterlockedExchangeAdd(reinterpret_cast<volatile LONG*>(ctx.poolCursorPtr), 64);
            Arc = reinterpret_cast<float*>(static_cast<uintptr_t>(static_cast<uint32_t>(prev)));
            *slot = Arc;
            __m128 z = _mm_setzero_ps();
            c0 = _mm_mul_ps(_mm_sub_ps(z, t0), vd0);
            t1 = _mm_fmadd_ps(m10, c0, t1);
            c1 = _mm_mul_ps(_mm_sub_ps(z, t1), vd1);
            t2 = _mm_fmadd_ps(m20, c0, t2);
            t2 = _mm_fmadd_ps(m21, c1, t2);
            c2 = _mm_mul_ps(_mm_sub_ps(z, t2), vd2);
            t3 = _mm_fmadd_ps(m30, c0, t3);
            t3 = _mm_fmadd_ps(m31, c1, t3);
            t3 = _mm_fmadd_ps(m32, c2, t3);
            c3 = _mm_mul_ps(_mm_sub_ps(z, t3), vd3);
        }
        _mm_store_ps(Arc + 0,  c0);
        _mm_store_ps(Arc + 4,  c1);
        _mm_store_ps(Arc + 8,  c2);
        _mm_store_ps(Arc + 12, c3);

        int pos = ctx.rowNzOff[r] + ctx.rowNzCnt[r]++;
        ctx.rowNzPool[pos].idx = c;
        ctx.rowNzPool[pos].ptr = Arc;
    }

    outZeroSkipped = zeroSkipped;
}

typedef void (*FnParallelFor)(int totalItems, int minChunk, void* userCtx,
                              void (*workFn)(void* userCtx, int begin, int end));

static void factorizePanelWorker(void* userCtx, int begin, int end) {
    struct PanelWrap {
        const FactorPanelCtx* ctx;
        int rBase;
        volatile LONG zeroSum;
    };
    auto* w = reinterpret_cast<PanelWrap*>(userCtx);
    uint64_t localZero = 0;
    factorizePanelRange_AVX2(*w->ctx, w->rBase + begin, w->rBase + end, localZero);
    if (localZero > 0) {
        InterlockedExchangeAdd(&w->zeroSum, static_cast<LONG>(localZero));
    }
}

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
                          FnParallelFor parallelFor) {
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
    float* volatile poolCur = poolCursor;

    for (int c = 0; c < nBlocks; ++c) {
        const int cOff = rowNzOff[c];
        const int cCnt = rowNzCnt[c];
        const SparseBlkEntry* cList = rowNzPool.data() + cOff;

        // 1. Diagonal block S = A[c, c] - sum_{k < c} L[c, k] * L[c, k]^T (256-bit paired columns!)
        __m256 s01 = _mm256_setzero_ps();
        __m256 s23 = _mm256_setzero_ps();
        for (int i = 0; i < cCnt; ++i) {
            const float* Lck = cList[i].ptr;
            accum4x4Outer_AVX2(Lck, Lck, s01, s23);
        }
        __m128 s0 = _mm256_castps256_ps128(s01);
        __m128 s1 = _mm256_extractf128_ps(s01, 1);
        __m128 s2 = _mm256_castps256_ps128(s23);
        __m128 s3 = _mm256_extractf128_ps(s23, 1);

        float* D = blocks[c * nBlocks + c];
        __m128 a0 = _mm_sub_ps(_mm_load_ps(D + 0), s0);
        float d0 = invSqrtOrQNaN(_mm_cvtss_f32(a0));
        __m128 vd0 = _mm_set1_ps(d0);
        __m128 l0 = _mm_mul_ps(a0, vd0);
        _mm_store_ps(D + 0, l0);

        s1 = _mm_fmadd_ps(_mm_shuffle_ps(l0, l0, 0x55), l0, s1);
        s2 = _mm_fmadd_ps(_mm_shuffle_ps(l0, l0, 0xAA), l0, s2);
        s3 = _mm_fmadd_ps(_mm_shuffle_ps(l0, l0, 0xFF), l0, s3);

        FactorPanelCtx ctx;
        _mm_store_ps(ctx.diagF0, l0);

        __m128 a1 = _mm_sub_ps(_mm_load_ps(D + 4), s1);
        float d1 = invSqrtOrQNaN(_mm_cvtss_f32(_mm_shuffle_ps(a1, a1, 0x55)));
        __m128 vd1 = _mm_set1_ps(d1);
        _mm_store_ps(ctx.diagF1, _mm_mul_ps(a1, vd1));
        ctx.diagF1[0] = ctx.diagF0[1];
        __m128 l1 = _mm_load_ps(ctx.diagF1);
        _mm_store_ps(D + 4, l1);

        s2 = _mm_fmadd_ps(_mm_set1_ps(ctx.diagF1[2]), l1, s2);
        s3 = _mm_fmadd_ps(_mm_set1_ps(ctx.diagF1[3]), l1, s3);

        __m128 a2 = _mm_sub_ps(_mm_load_ps(D + 8), s2);
        float d2 = invSqrtOrQNaN(_mm_cvtss_f32(_mm_shuffle_ps(a2, a2, 0xAA)));
        __m128 vd2 = _mm_set1_ps(d2);
        _mm_store_ps(ctx.diagF2, _mm_mul_ps(a2, vd2));
        ctx.diagF2[0] = ctx.diagF0[2];
        ctx.diagF2[1] = ctx.diagF1[2];
        __m128 l2 = _mm_load_ps(ctx.diagF2);
        _mm_store_ps(D + 8, l2);

        s3 = _mm_fmadd_ps(_mm_set1_ps(ctx.diagF2[3]), l2, s3);

        __m128 a3 = _mm_sub_ps(_mm_load_ps(D + 12), s3);
        float d3 = invSqrtOrQNaN(_mm_cvtss_f32(_mm_shuffle_ps(a3, a3, 0xFF)));
        __m128 vd3 = _mm_set1_ps(d3);
        alignas(16) float f3[4];
        _mm_store_ps(f3, _mm_mul_ps(a3, vd3));
        f3[0] = ctx.diagF0[3];
        f3[1] = ctx.diagF1[3];
        f3[2] = ctx.diagF2[3];
        _mm_store_ps(D + 12, _mm_load_ps(f3));

        invDiag[c * 4 + 0] = d0;
        invDiag[c * 4 + 1] = d1;
        invDiag[c * 4 + 2] = d2;
        invDiag[c * 4 + 3] = d3;

        int rMax = colMaxRow[c];
        if (rMax >= nBlocks) rMax = nBlocks - 1;
        int nRows = rMax - c;
        if (nRows <= 0) continue;

        ctx.nBlocks       = nBlocks;
        ctx.c             = c;
        ctx.cCnt          = cCnt;
        ctx.cList         = cList;
        ctx.blocks        = blocks;
        ctx.poolCursorPtr = &poolCur;
        ctx.rowMinCol     = rowMinCol;
        ctx.rowNzPool     = rowNzPool.data();
        ctx.rowNzOff      = rowNzOff.data();
        ctx.rowNzCnt      = rowNzCnt.data();
        ctx.invD[0]       = d0;
        ctx.invD[1]       = d1;
        ctx.invD[2]       = d2;
        ctx.invD[3]       = d3;

        // Dispatch across multiple cores when the panel has substantial work!
        if (parallelFor && nRows >= 20 && cCnt >= 8) {
            struct PanelWrap {
                const FactorPanelCtx* ctx;
                int rBase;
                volatile LONG zeroSum;
            } wrap = { &ctx, c + 1, 0 };
            parallelFor(nRows, 8, &wrap, &factorizePanelWorker);
            zeroSkipped += static_cast<uint64_t>(wrap.zeroSum);
        } else {
            uint64_t localZero = 0;
            factorizePanelRange_AVX2(ctx, c + 1, rMax + 1, localZero);
            zeroSkipped += localZero;
        }
    }

    poolCursor = poolCur;
    outZeroFillSkipped += zeroSkipped;
}

// ============================================================================
// Zero-Spill Register-Resident AVX2 + FMA3 SoA Multi-RHS Triangular Solve
// (replaces 0x00801840)
//   - Outer-k (8 RHS cols per YMM), inner-c/r over pre-gathered non-zero blocks!
//   - Keeps y0..y3 in ymm0..ymm3 across ALL c/r blocks -> ZERO loads/stores of y
//     in the inner loop, 4 independent FMA chains (hides 4-cycle FMA latency),
//     only 6 live YMM regs total (zero stack spills on 32-bit x86!), and fuses
//     the diagonal Lrr/Lcc solve directly in registers before storing ONCE!
//   - Tiles cleanly into L2-resident strips of <= 64 RHS columns!
// ============================================================================
struct NzBlockRef {
    const float* L;
    int          blkIdx;
};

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
                         int mPad8) {
    const size_t blkStride = static_cast<size_t>(mPad8) * 4u;
    const size_t totalFloats = static_cast<size_t>(nBlocks) * blkStride;
    memset(workSoA, 0, totalFloats * sizeof(float));

    for (int k = 0; k < m; ++k) {
        int row = todoSorted[k];
        int rb = row >> 2;
        int rl = row & 3;
        if (rb >= 0 && rb < nBlocks) {
            workSoA[static_cast<size_t>(rb) * blkStride + static_cast<size_t>(rl) * mPad8 + k] = 1.0f;
        }
    }

    // Stack buffer for compact non-zero block list per row/col (handles up to 1024 blocks = 4096 rows)
    NzBlockRef stackNz[1024];
    std::vector<NzBlockRef> heapNz;
    NzBlockRef* nzBuf = stackNz;
    if (nBlocks > 1024) {
        heapNz.resize(static_cast<size_t>(nBlocks));
        nzBuf = heapNz.data();
    }

    const int globalFirstBlk = (m > 0) ? (todoSorted[0] >> 2) : nBlocks;

    // ---- Phase 1: Forward substitution L * Y = E ----
    int activeForRow = 0;
    for (int r = globalFirstBlk; r < nBlocks; ++r) {
        while (activeForRow < m && (todoSorted[activeForRow] >> 2) <= r) {
            ++activeForRow;
        }
        if (activeForRow == 0) continue;

        float* yr0 = workSoA + static_cast<size_t>(r) * blkStride;
        float* yr1 = yr0 + mPad8;
        float* yr2 = yr1 + mPad8;
        float* yr3 = yr2 + mPad8;

        int cStart = rowMinCol ? rowMinCol[r] : 0;
        if (cStart < globalFirstBlk) cStart = globalFirstBlk;

        // Gather non-zero L[r, c] blocks once for this row
        int nNz = 0;
        float* const* rowBlocks = blocks + static_cast<size_t>(r) * nBlocks;
        for (int c = cStart; c < r; ++c) {
            const float* Lrc = rowBlocks[c];
            if (Lrc) {
                nzBuf[nNz].L = Lrc;
                nzBuf[nNz].blkIdx = c;
                ++nNz;
            }
        }

        const float* Lrr = rowBlocks[r];
        const float* dPtr = invDiag + r * 4;
        const int kEnd = (activeForRow + 7) & ~7;
        int nzStart = 0;

        for (int k = 0; k < kEnd; k += 8) {
            // Earliest block where any RHS in [k..k+7] can be non-zero (todoSorted is sorted!)
            const int chunkMinBlk = todoSorted[k] >> 2;
            while (nzStart < nNz && nzBuf[nzStart].blkIdx < chunkMinBlk) {
                ++nzStart;
            }

            // Load y0..y3 ONCE into ymm0..ymm3
            __m256 y0 = _mm256_load_ps(yr0 + k);
            __m256 y1 = _mm256_load_ps(yr1 + k);
            __m256 y2 = _mm256_load_ps(yr2 + k);
            __m256 y3 = _mm256_load_ps(yr3 + k);

            for (int j = nzStart; j < nNz; ++j) {
                const float* Lrc = nzBuf[j].L;
                const float* xcBase = workSoA + static_cast<size_t>(nzBuf[j].blkIdx) * blkStride + k;

                __m256 x = _mm256_load_ps(xcBase);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 0), x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 1), x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 2), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 3), x, y3);

                x = _mm256_load_ps(xcBase + mPad8);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 4), x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 5), x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 6), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 7), x, y3);

                x = _mm256_load_ps(xcBase + mPad8 * 2);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 8),  x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 9),  x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 10), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 11), x, y3);

                x = _mm256_load_ps(xcBase + mPad8 * 3);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 12), x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 13), x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 14), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 15), x, y3);
            }

            // Fused diagonal forward solve directly in registers, store ONCE!
            y0 = _mm256_mul_ps(y0, _mm256_broadcast_ss(dPtr + 0));
            y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 1), y0, y1);
            y1 = _mm256_mul_ps(y1, _mm256_broadcast_ss(dPtr + 1));
            y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 2), y0, y2);
            y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 6), y1, y2);
            y2 = _mm256_mul_ps(y2, _mm256_broadcast_ss(dPtr + 2));
            y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 3),  y0, y3);
            y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 7),  y1, y3);
            y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrr + 11), y2, y3);
            y3 = _mm256_mul_ps(y3, _mm256_broadcast_ss(dPtr + 3));

            _mm256_store_ps(yr0 + k, y0);
            _mm256_store_ps(yr1 + k, y1);
            _mm256_store_ps(yr2 + k, y2);
            _mm256_store_ps(yr3 + k, y3);
        }
        for (int k = activeForRow; k < kEnd; ++k) {
            yr0[k] = 0.0f; yr1[k] = 0.0f; yr2[k] = 0.0f; yr3[k] = 0.0f;
        }
    }

    // ---- Phase 2: Backward substitution L^T * X = Y ----
    for (int c = nBlocks - 1; c >= 0; --c) {
        float* yc0 = workSoA + static_cast<size_t>(c) * blkStride;
        float* yc1 = yc0 + mPad8;
        float* yc2 = yc1 + mPad8;
        float* yc3 = yc2 + mPad8;

        int rMax = colMaxRow ? colMaxRow[c] : (nBlocks - 1);
        if (rMax >= nBlocks) rMax = nBlocks - 1;

        // Gather non-zero L[r, c] blocks once for this column
        int nNz = 0;
        for (int r = rMax; r > c; --r) {
            const float* Lrc = blocks[static_cast<size_t>(r) * nBlocks + c];
            if (Lrc) {
                nzBuf[nNz].L = Lrc;
                nzBuf[nNz].blkIdx = r;
                ++nNz;
            }
        }

        const float* Lcc = blocks[static_cast<size_t>(c) * nBlocks + c];
        const float* dPtr = invDiag + c * 4;

        for (int k = 0; k < mPad8; k += 8) {
            __m256 y0 = _mm256_load_ps(yc0 + k);
            __m256 y1 = _mm256_load_ps(yc1 + k);
            __m256 y2 = _mm256_load_ps(yc2 + k);
            __m256 y3 = _mm256_load_ps(yc3 + k);

            for (int j = 0; j < nNz; ++j) {
                const float* Lrc = nzBuf[j].L;
                const float* xrBase = workSoA + static_cast<size_t>(nzBuf[j].blkIdx) * blkStride + k;

                __m256 x = _mm256_load_ps(xrBase);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 0),  x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 4),  x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 8),  x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 12), x, y3);

                x = _mm256_load_ps(xrBase + mPad8);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 1),  x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 5),  x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 9),  x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 13), x, y3);

                x = _mm256_load_ps(xrBase + mPad8 * 2);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 2),  x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 6),  x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 10), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 14), x, y3);

                x = _mm256_load_ps(xrBase + mPad8 * 3);
                y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 3),  x, y0);
                y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 7),  x, y1);
                y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 11), x, y2);
                y3 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lrc + 15), x, y3);
            }

            // Fused diagonal backward solve directly in registers, store ONCE!
            y3 = _mm256_mul_ps(y3, _mm256_broadcast_ss(dPtr + 3));
            y2 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 14), y3, y2);
            y2 = _mm256_mul_ps(y2, _mm256_broadcast_ss(dPtr + 2));
            y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 13), y3, y1);
            y1 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 9),  y2, y1);
            y1 = _mm256_mul_ps(y1, _mm256_broadcast_ss(dPtr + 1));
            y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 12), y3, y0);
            y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 8),  y2, y0);
            y0 = _mm256_fnmadd_ps(_mm256_broadcast_ss(Lcc + 4),  y1, y0);
            y0 = _mm256_mul_ps(y0, _mm256_broadcast_ss(dPtr + 0));

            _mm256_store_ps(yc0 + k, y0);
            _mm256_store_ps(yc1 + k, y1);
            _mm256_store_ps(yc2 + k, y2);
            _mm256_store_ps(yc3 + k, y3);
        }
    }

    const int nRows = nBlocks * 4;
    for (int k = 0; k < m; ++k) {
        float* dst = Ainv + static_cast<size_t>(todoSorted[k]) * static_cast<size_t>(AinvStride);
        for (int r = 0; r < nBlocks; ++r) {
            const float* src = workSoA + static_cast<size_t>(r) * blkStride + k;
            dst[r * 4 + 0] = src[0];
            dst[r * 4 + 1] = src[mPad8];
            dst[r * 4 + 2] = src[mPad8 * 2];
            dst[r * 4 + 3] = src[mPad8 * 3];
        }
        if (AinvStride > nRows) {
            memset(dst + nRows, 0, static_cast<size_t>(AinvStride - nRows) * sizeof(float));
        }
    }
}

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
                          int mPad8) {
    // Tile into L2-resident strips of at most 64 RHS columns when single-threaded
    constexpr int kTileRhs = 64;
    if (m <= kTileRhs) {
        solveUnitSlice_AVX2(nBlocks, invDiag, blocks, colMaxRow, rowMinCol,
                            Ainv, AinvStride, todoSorted, m, workSoA, mPad8);
        return;
    }
    for (int off = 0; off < m; off += kTileRhs) {
        int chunk = (m - off < kTileRhs) ? (m - off) : kTileRhs;
        int chunkPad8 = (chunk + 7) & ~7;
        solveUnitSlice_AVX2(nBlocks, invDiag, blocks, colMaxRow, rowMinCol,
                            Ainv, AinvStride, todoSorted + off, chunk, workSoA, chunkPad8);
    }
}

} // namespace EndorphinKarmaOpt
