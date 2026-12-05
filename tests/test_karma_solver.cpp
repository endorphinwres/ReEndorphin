#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <algorithm>
#include "../src/karma_solver_opt.h"

struct SparseTestMat {
    int nBlocks = 0;
    std::vector<float> denseA; // (nBlocks*4) x (nBlocks*4) reference symmetric SPD matrix
    std::vector<float*> blocks;
    std::vector<int> colMaxRow;
    std::vector<int> rowMinCol;
    float* blockPool = nullptr;
    float* invDiag = nullptr;
    float* poolCursor = nullptr;
    size_t poolCapFloats = 0;

    ~SparseTestMat() {
        if (blockPool) _aligned_free(blockPool);
        if (invDiag) _aligned_free(invDiag);
    }

    void build(int nb, uint32_t seed) {
        nBlocks = nb;
        int N = nb * 4;
        denseA.assign(static_cast<size_t>(N) * N, 0.0f);
        blocks.assign(static_cast<size_t>(nb) * nb, nullptr);
        colMaxRow.assign(nb, 0);
        rowMinCol.assign(nb, nb - 1);

        poolCapFloats = static_cast<size_t>(nb) * nb * 16u + 256u;
        blockPool = reinterpret_cast<float*>(_aligned_malloc(poolCapFloats * sizeof(float), 32));
        invDiag   = reinterpret_cast<float*>(_aligned_malloc(static_cast<size_t>(N) * sizeof(float), 32));
        memset(blockPool, 0, poolCapFloats * sizeof(float));
        memset(invDiag, 0, static_cast<size_t>(N) * sizeof(float));
        poolCursor = blockPool;

        auto rng = [&seed]() -> float {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(static_cast<int>((seed >> 8) & 0xFFFF) - 32768) / 32768.0f;
        };

        // Construct realistic sparse articulated-body + contact SPD matrix:
        //   - strong diagonal blocks + chain couplings (r, r-1), (r, r-2) + occasional sparse long-range contacts
        std::vector<uint8_t> hasBlock(static_cast<size_t>(nb) * nb, 0);
        for (int r = 0; r < nb; ++r) {
            hasBlock[r * nb + r] = 1;
            if (r >= 1) hasBlock[r * nb + (r - 1)] = 1;
            if (r >= 2 && (r % 3 == 0)) hasBlock[r * nb + (r - 2)] = 1;
            // Sparse long-range contact coupling (leaves wide zero gaps inside skyline!)
            if (r >= 10 && (r % 11 == 0)) {
                int c = r - 9;
                hasBlock[r * nb + c] = 1;
            }
        }

        // Fill symmetric blocks in denseA and allocate 16-float column-major blocks
        for (int r = 0; r < nb; ++r) {
            for (int c = 0; c <= r; ++c) {
                if (!hasBlock[r * nb + c]) continue;
                float* blk = poolCursor;
                poolCursor += 16;
                blocks[r * nb + c] = blk;
                if (r > colMaxRow[c]) colMaxRow[c] = r;
                if (c < rowMinCol[r]) rowMinCol[r] = c;

                if (r == c) {
                    // SPD diagonal block: diag = 8..10, off-diag small symmetric
                    for (int i = 0; i < 4; ++i) {
                        for (int j = 0; j <= i; ++j) {
                            float v = (i == j) ? (8.0f + fabsf(rng()) * 2.0f) : (rng() * 0.25f);
                            blk[j * 4 + i] = v;
                            blk[i * 4 + j] = v;
                            denseA[(r * 4 + i) * N + (c * 4 + j)] = v;
                            denseA[(r * 4 + j) * N + (c * 4 + i)] = v;
                        }
                    }
                } else {
                    for (int j = 0; j < 4; ++j) {
                        for (int i = 0; i < 4; ++i) {
                            float v = rng() * 0.15f;
                            blk[j * 4 + i] = v;
                            denseA[(r * 4 + i) * N + (c * 4 + j)] = v;
                            denseA[(c * 4 + j) * N + (r * 4 + i)] = v;
                        }
                    }
                }
            }
        }
        // Maintain Karma's exact skyline invariant: colMaxRow[c] = max { r >= c : rowMinCol[r] <= c }
        for (int r = 0; r < nb; ++r) {
            for (int c = rowMinCol[r]; c <= r; ++c) {
                if (r > colMaxRow[c]) colMaxRow[c] = r;
            }
        }
    }
};

// Exact Endorphin-style baseline (mimicking 0x00801C70 + 0x00801840 behavior including dense skyline fill)
static void factorizeReference(SparseTestMat& m) {
    int nb = m.nBlocks;
    for (int c = 0; c < nb; ++c) {
        float s[16] = {};
        for (int k = m.rowMinCol[c]; k < c; ++k) {
            const float* Lck = m.blocks[c * nb + k];
            if (!Lck) continue;
            for (int col = 0; col < 4; ++col) {
                for (int row = 0; row < 4; ++row) {
                    float acc = 0.0f;
                    for (int j = 0; j < 4; ++j) acc += Lck[j * 4 + row] * Lck[j * 4 + col];
                    s[col * 4 + row] += acc;
                }
            }
        }
        float* D = m.blocks[c * nb + c];
        float L[16] = {};
        for (int j = 0; j < 4; ++j) {
            float sum = D[j * 4 + j] - s[j * 4 + j];
            for (int p = 0; p < j; ++p) sum -= L[p * 4 + j] * L[p * 4 + j];
            float inv = 1.0f / sqrtf(sum);
            m.invDiag[c * 4 + j] = inv;
            L[j * 4 + j] = sum * inv;
            for (int i = j + 1; i < 4; ++i) {
                float off = D[j * 4 + i] - s[j * 4 + i];
                for (int p = 0; p < j; ++p) off -= L[p * 4 + i] * L[p * 4 + j];
                float v = off * inv;
                L[j * 4 + i] = v;
                L[i * 4 + j] = v; // mirror to upper triangle like Karma
            }
        }
        memcpy(D, L, 16 * sizeof(float));

        for (int r = c + 1; r <= m.colMaxRow[c]; ++r) {
            if (m.rowMinCol[r] > c) continue;
            float t[16] = {};
            for (int k = m.rowMinCol[r]; k < c; ++k) {
                const float* Lck = m.blocks[c * nb + k];
                const float* Lrk = m.blocks[r * nb + k];
                if (!Lck || !Lrk) continue;
                for (int col = 0; col < 4; ++col) {
                    for (int row = 0; row < 4; ++row) {
                        float acc = 0.0f;
                        for (int j = 0; j < 4; ++j) acc += Lrk[j * 4 + row] * Lck[j * 4 + col];
                        t[col * 4 + row] += acc;
                    }
                }
            }
            float* Arc = m.blocks[r * nb + c];
            if (!Arc) {
                Arc = m.poolCursor;
                m.poolCursor += 16;
                m.blocks[r * nb + c] = Arc;
                memset(Arc, 0, 16 * sizeof(float));
            }
            for (int j = 0; j < 4; ++j) {
                for (int i = 0; i < 4; ++i) {
                    float v = Arc[j * 4 + i] - t[j * 4 + i];
                    for (int p = 0; p < j; ++p) v -= L[p * 4 + j] * Arc[p * 4 + i];
                    Arc[j * 4 + i] = v * m.invDiag[c * 4 + j];
                }
            }
        }
    }
}

static void solveUnitReference(const SparseTestMat& m, float* Ainv, const std::vector<int>& todo, int stride) {
    int nb = m.nBlocks;
    int cnt = static_cast<int>(todo.size());
    for (int colIdx : todo) {
        float* col = Ainv + static_cast<size_t>(colIdx) * stride;
        memset(col, 0, static_cast<size_t>(stride) * sizeof(float));
        col[colIdx] = 1.0f;
    }
    for (int r = 0; r < nb; ++r) {
        for (int c = 0; c < r; ++c) {
            const float* Lrc = m.blocks[r * nb + c];
            if (!Lrc) continue;
            for (int k = 0; k < cnt; ++k) {
                int colIdx = todo[k];
                if ((colIdx >> 2) > c) continue;
                float* x = Ainv + static_cast<size_t>(colIdx) * stride + c * 4;
                float* y = Ainv + static_cast<size_t>(colIdx) * stride + r * 4;
                for (int i = 0; i < 4; ++i) {
                    float s = Lrc[0 * 4 + i] * x[0] + Lrc[1 * 4 + i] * x[1] + Lrc[2 * 4 + i] * x[2] + Lrc[3 * 4 + i] * x[3];
                    y[i] -= s;
                }
            }
        }
        const float* Lrr = m.blocks[r * nb + r];
        const float* d = m.invDiag + r * 4;
        for (int k = 0; k < cnt; ++k) {
            int colIdx = todo[k];
            if ((colIdx >> 2) > r) continue;
            float* y = Ainv + static_cast<size_t>(colIdx) * stride + r * 4;
            float y0 = y[0] * d[0];
            float y1 = (y[1] - Lrr[1] * y0) * d[1];
            float y2 = (y[2] - Lrr[2] * y0 - Lrr[6] * y1) * d[2];
            float y3 = (y[3] - Lrr[3] * y0 - Lrr[7] * y1 - Lrr[11] * y2) * d[3];
            y[0] = y0; y[1] = y1; y[2] = y2; y[3] = y3;
        }
    }
    for (int c = nb - 1; c >= 0; --c) {
        for (int r = nb - 1; r > c; --r) {
            const float* Lrc = m.blocks[r * nb + c];
            if (!Lrc) continue;
            for (int k = 0; k < cnt; ++k) {
                int colIdx = todo[k];
                float* x = Ainv + static_cast<size_t>(colIdx) * stride + r * 4;
                float* y = Ainv + static_cast<size_t>(colIdx) * stride + c * 4;
                for (int j = 0; j < 4; ++j) {
                    float s = Lrc[j * 4 + 0] * x[0] + Lrc[j * 4 + 1] * x[1] + Lrc[j * 4 + 2] * x[2] + Lrc[j * 4 + 3] * x[3];
                    y[j] -= s;
                }
            }
        }
        const float* Lcc = m.blocks[c * nb + c];
        const float* d = m.invDiag + c * 4;
        for (int k = 0; k < cnt; ++k) {
            int colIdx = todo[k];
            float* y = Ainv + static_cast<size_t>(colIdx) * stride + c * 4;
            float x3 = y[3] * d[3];
            float x2 = (y[2] - Lcc[14] * x3) * d[2];
            float x1 = (y[1] - Lcc[13] * x3 - Lcc[9] * x2) * d[1];
            float x0 = (y[0] - Lcc[12] * x3 - Lcc[8] * x2 - Lcc[4] * x1) * d[0];
            y[0] = x0; y[1] = x1; y[2] = x2; y[3] = x3;
        }
    }
}

static float computeMaxResidual(const std::vector<float>& denseA, int N, const float* Ainv, int stride, const std::vector<int>& todo) {
    float maxErr = 0.0f;
    for (int colIdx : todo) {
        const float* x = Ainv + static_cast<size_t>(colIdx) * stride;
        for (int r = 0; r < N; ++r) {
            double dot = 0.0;
            const float* aRow = denseA.data() + static_cast<size_t>(r) * N;
            for (int c = 0; c < N; ++c) dot += static_cast<double>(aRow[c]) * static_cast<double>(x[c]);
            float expected = (r == colIdx) ? 1.0f : 0.0f;
            float err = fabsf(static_cast<float>(dot) - expected);
            if (err > maxErr) maxErr = err;
        }
    }
    return maxErr;
}

int main() {
    const bool hasAvx2 = EndorphinKarmaOpt::detectAvx2FmaSupport();
    const int nb = 80; // 320 constraint rows (typical big Endorphin multi-character impact island)
    const int N = nb * 4;
    const int stride = N;

    // 1. Accuracy check: Reference vs SSE2 vs AVX2+FMA3
    SparseTestMat matRef, matSse, matAvx;
    matRef.build(nb, 0x1337CAFEu);
    matSse.build(nb, 0x1337CAFEu);
    matAvx.build(nb, 0x1337CAFEu);

    std::vector<int> todo;
    for (int i = 0; i < N; i += 3) todo.push_back(i); // 107 unsorted/strided RHS columns
    std::reverse(todo.begin(), todo.end());

    std::vector<float> ainvRef(static_cast<size_t>(N) * stride, 0.0f);
    std::vector<float> ainvSse(static_cast<size_t>(N) * stride, 0.0f);
    std::vector<float> ainvAvx(static_cast<size_t>(N) * stride, 0.0f);

    factorizeReference(matRef);
    solveUnitReference(matRef, ainvRef.data(), todo, stride);

    EndorphinKarmaOpt::ThreadScratch sc;
    uint64_t zeroSkipSse = 0, zeroSkipAvx = 0;
    EndorphinKarmaOpt::factorizeSparse_SSE2(nb, matSse.invDiag, matSse.blocks.data(), matSse.poolCursor,
                                            matSse.colMaxRow.data(), matSse.rowMinCol.data(),
                                            sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, zeroSkipSse);
    std::vector<int> todoSorted = todo;
    std::sort(todoSorted.begin(), todoSorted.end());
    int m = static_cast<int>(todoSorted.size());
    int mPad4 = (m + 3) & ~3;
    float* work4 = sc.workSoA.ensure(static_cast<size_t>(nb) * 4u * mPad4);
    EndorphinKarmaOpt::solveUnitSparse_SSE2(nb, matSse.invDiag, matSse.blocks.data(),
                                            matSse.colMaxRow.data(), matSse.rowMinCol.data(),
                                            ainvSse.data(), stride, todoSorted.data(), m, work4, mPad4);

    float resRef = computeMaxResidual(matRef.denseA, N, ainvRef.data(), stride, todo);
    float resSse = computeMaxResidual(matSse.denseA, N, ainvSse.data(), stride, todo);

    float diffSse = 0.0f;
    for (size_t i = 0; i < ainvRef.size(); ++i) {
        diffSse = std::max(diffSse, fabsf(ainvRef[i] - ainvSse[i]));
    }

    float resAvx = 0.0f, diffAvx = 0.0f;
    if (hasAvx2) {
        EndorphinKarmaOpt::factorizeSparse_AVX2(nb, matAvx.invDiag, matAvx.blocks.data(), matAvx.poolCursor,
                                                matAvx.colMaxRow.data(), matAvx.rowMinCol.data(),
                                                sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, zeroSkipAvx, nullptr);
        int mPad8 = (m + 7) & ~7;
        float* work8 = sc.workSoA.ensure(static_cast<size_t>(nb) * 4u * mPad8);
        EndorphinKarmaOpt::solveUnitSparse_AVX2(nb, matAvx.invDiag, matAvx.blocks.data(),
                                                matAvx.colMaxRow.data(), matAvx.rowMinCol.data(),
                                                ainvAvx.data(), stride, todoSorted.data(), m, work8, mPad8);
        resAvx = computeMaxResidual(matAvx.denseA, N, ainvAvx.data(), stride, todo);
        for (size_t i = 0; i < ainvRef.size(); ++i) {
            diffAvx = std::max(diffAvx, fabsf(ainvRef[i] - ainvAvx[i]));
        }
    }

    if (resSse > 1e-4f || diffSse > 1e-4f || (hasAvx2 && (resAvx > 1e-4f || diffAvx > 1e-4f))) {
        printf("FAIL: accuracy check failed! resRef=%.2e resSse=%.2e diffSse=%.2e resAvx=%.2e diffAvx=%.2e\n",
               resRef, resSse, diffSse, resAvx, diffAvx);
        return 1;
    }

    // 2. Benchmark: 40 solves on 320x320 sparse island x 107 RHS
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    const int iters = 40;

    QueryPerformanceCounter(&t0);
    for (int it = 0; it < iters; ++it) {
        solveUnitReference(matRef, ainvRef.data(), todo, stride);
    }
    QueryPerformanceCounter(&t1);
    double refMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

    QueryPerformanceCounter(&t0);
    for (int it = 0; it < iters; ++it) {
        EndorphinKarmaOpt::solveUnitSparse_SSE2(nb, matSse.invDiag, matSse.blocks.data(),
                                                matSse.colMaxRow.data(), matSse.rowMinCol.data(),
                                                ainvSse.data(), stride, todoSorted.data(), m, work4, mPad4);
    }
    QueryPerformanceCounter(&t1);
    double sseMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

    double avxMs = sseMs;
    if (hasAvx2) {
        int mPad8 = (m + 7) & ~7;
        float* work8 = sc.workSoA.ensure(static_cast<size_t>(nb) * 4u * mPad8);
        QueryPerformanceCounter(&t0);
        for (int it = 0; it < iters; ++it) {
            EndorphinKarmaOpt::solveUnitSparse_AVX2(nb, matAvx.invDiag, matAvx.blocks.data(),
                                                    matAvx.colMaxRow.data(), matAvx.rowMinCol.data(),
                                                    ainvAvx.data(), stride, todoSorted.data(), m, work8, mPad8);
        }
        QueryPerformanceCounter(&t1);
        avxMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    }

    printf("[test_karma_solver] PASS (nb=%d, N=%d, rhs=%d, avx2=%d): zeroFillSkipped=%llu | "
           "resRef=%.1e resSse=%.1e resAvx=%.1e | 40x solveUnit: ref=%.2fms sse2=%.2fms (%.1fx) avx2=%.2fms (%.1fx)\n",
           nb, N, m, hasAvx2 ? 1 : 0, (unsigned long long)zeroSkipAvx,
           resRef, resSse, resAvx, refMs, sseMs, refMs / sseMs, avxMs, refMs / avxMs);

    // 3. Multi-threaded KarmaThreadPool accuracy & speedup test on a giant 200-block (800x800, 160 RHS) island!
    if (hasAvx2) {
        EndorphinKarmaOpt::g_pool.init(5);
        const int gnb = 200;
        const int gN = gnb * 4;
        SparseTestMat matG1, matG2;
        matG1.build(gnb, 0xCAFEBEEFu);
        matG2.build(gnb, 0xCAFEBEEFu);

        std::vector<int> gTodo;
        for (int i = 0; i < gN; i += 5) gTodo.push_back(i); // 160 RHS
        int gm = static_cast<int>(gTodo.size());
        std::vector<float> gAinv1(static_cast<size_t>(gN) * gN, 0.0f);
        std::vector<float> gAinv2(static_cast<size_t>(gN) * gN, 0.0f);

        uint64_t z1 = 0, z2 = 0;
        QueryPerformanceCounter(&t0);
        EndorphinKarmaOpt::factorizeSparse_AVX2(gnb, matG1.invDiag, matG1.blocks.data(), matG1.poolCursor,
                                                matG1.colMaxRow.data(), matG1.rowMinCol.data(),
                                                sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, z1, nullptr);
        int tilePad8 = 64;
        float* gWork = sc.workSoA.ensure(static_cast<size_t>(gnb) * 4u * tilePad8);
        EndorphinKarmaOpt::solveUnitSparse_AVX2(gnb, matG1.invDiag, matG1.blocks.data(),
                                                matG1.colMaxRow.data(), matG1.rowMinCol.data(),
                                                gAinv1.data(), gN, gTodo.data(), gm, gWork, tilePad8);
        QueryPerformanceCounter(&t1);
        double stMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

        QueryPerformanceCounter(&t0);
        EndorphinKarmaOpt::factorizeSparse_AVX2(gnb, matG2.invDiag, matG2.blocks.data(), matG2.poolCursor,
                                                matG2.colMaxRow.data(), matG2.rowMinCol.data(),
                                                sc.rowNzPool, sc.rowNzOff, sc.rowNzCnt, z2, &EndorphinKarmaOpt::poolParallelForBridge);
        EndorphinKarmaOpt::ParallelSolveCtx pctx = {
            gnb, matG2.invDiag, matG2.blocks.data(), matG2.colMaxRow.data(), matG2.rowMinCol.data(),
            gAinv2.data(), gN, gTodo.data()
        };
        EndorphinKarmaOpt::g_pool.dispatch(gm, 16, &pctx, &EndorphinKarmaOpt::parallelSolveWorker_AVX2);
        QueryPerformanceCounter(&t1);
        double mtMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;

        float maxMtDiff = 0.0f;
        for (size_t i = 0; i < gAinv1.size(); ++i) {
            maxMtDiff = std::max(maxMtDiff, fabsf(gAinv1[i] - gAinv2[i]));
        }
        EndorphinKarmaOpt::g_pool.shutdown(false);

        if (maxMtDiff > 1e-5f) {
            printf("FAIL: MT vs ST mismatch: maxMtDiff=%.2e\n", maxMtDiff);
            return 1;
        }
        printf("[test_karma_solver] MT PASS (nb=%d, N=%d, rhs=%d, threads=6): maxDiff=%.1e | ST=%.2fms MT=%.2fms (%.2fx)\n",
               gnb, gN, gm, maxMtDiff, stMs, mtMs, stMs / mtMs);
    }
    return 0;
}
