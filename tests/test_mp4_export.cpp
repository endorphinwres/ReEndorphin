#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <vector>
#include "../src/mp4_writer.h"

static bool verifyMp4Decode(const wchar_t* path, uint32_t expectedW, uint32_t expectedH) {
    HMODULE hOle32  = LoadLibraryA("ole32.dll");
    HMODULE hMfPlat = LoadLibraryA("mfplat.dll");
    HMODULE hMfRW   = LoadLibraryA("mfreadwrite.dll");
    if (!hOle32 || !hMfPlat || !hMfRW) return false;

    typedef HRESULT (WINAPI *FnCoInitEx)(LPVOID, DWORD);
    typedef void    (WINAPI *FnCoUninit)();
    typedef HRESULT (STDAPICALLTYPE *FnMFStartup)(ULONG, DWORD);
    typedef HRESULT (STDAPICALLTYPE *FnMFShutdown)();
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateMediaType)(IMFMediaType**);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateAttributes)(IMFAttributes**, UINT32);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateSourceReaderFromURL)(LPCWSTR, IMFAttributes*, IMFSourceReader**);

    auto coInit = reinterpret_cast<FnCoInitEx>(GetProcAddress(hOle32, "CoInitializeEx"));
    auto coUninit = reinterpret_cast<FnCoUninit>(GetProcAddress(hOle32, "CoUninitialize"));
    auto mfStart = reinterpret_cast<FnMFStartup>(GetProcAddress(hMfPlat, "MFStartup"));
    auto mfStop = reinterpret_cast<FnMFShutdown>(GetProcAddress(hMfPlat, "MFShutdown"));
    auto createMT = reinterpret_cast<FnMFCreateMediaType>(GetProcAddress(hMfPlat, "MFCreateMediaType"));
    auto createAttrs = reinterpret_cast<FnMFCreateAttributes>(GetProcAddress(hMfPlat, "MFCreateAttributes"));
    auto createReader = reinterpret_cast<FnMFCreateSourceReaderFromURL>(GetProcAddress(hMfRW, "MFCreateSourceReaderFromURL"));

    static const GUID kMF_SR_ENABLE_VIDEO_PROC = { 0xfb394f3d, 0xccf1, 0x42ee, { 0xbb, 0xb3, 0xf9, 0xb8, 0x45, 0xd5, 0x68, 0x1d } };

    HRESULT hrCo = coInit(nullptr, COINIT_APARTMENTTHREADED);
    bool comOwned = (hrCo == S_OK || hrCo == S_FALSE);
    if (FAILED(mfStart(MF_VERSION, MFSTARTUP_NOSOCKET))) return false;

    IMFAttributes* srAttrs = nullptr;
    IMFSourceReader* reader = nullptr;
    IMFMediaType* outMt = nullptr;
    IMFMediaType* curMt = nullptr;
    IMFSample* sample = nullptr;
    IMFMediaBuffer* buf = nullptr;
    bool ok = false;

    do {
        createAttrs(&srAttrs, 1);
        if (srAttrs) srAttrs->SetUINT32(kMF_SR_ENABLE_VIDEO_PROC, TRUE);
        HRESULT hr = createReader(path, srAttrs, &reader);
        if (FAILED(hr) || !reader) { printf("FAIL: createReader hr=0x%08lX\n", (unsigned long)hr); break; }
        hr = createMT(&outMt);
        if (FAILED(hr) || !outMt) { printf("FAIL: createMT hr=0x%08lX\n", (unsigned long)hr); break; }
        outMt->SetGUID(EndorphinMp4::kMF_MT_MAJOR_TYPE, EndorphinMp4::kMFMediaType_Video);
        outMt->SetGUID(EndorphinMp4::kMF_MT_SUBTYPE, EndorphinMp4::kMFVideoFormat_RGB32);
        hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, outMt);
        if (FAILED(hr)) { printf("FAIL: SetCurrentMediaType hr=0x%08lX\n", (unsigned long)hr); break; }

        if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &curMt)) || !curMt) break;
        UINT64 frameSz = 0;
        if (FAILED(curMt->GetUINT64(EndorphinMp4::kMF_MT_FRAME_SIZE, &frameSz))) break;
        uint32_t decW = static_cast<uint32_t>(frameSz >> 32);
        uint32_t decH = static_cast<uint32_t>(frameSz & 0xFFFFFFFFu);
        if (decW != expectedW || decH != expectedH) {
            printf("FAIL: decoded size %ux%u != expected %ux%u\n", decW, decH, expectedW, expectedH);
            break;
        }
        UINT32 strideU = decW * 4u;
        curMt->GetUINT32(EndorphinMp4::kMF_MT_DEFAULT_STRIDE, &strideU);
        int32_t stride = static_cast<int32_t>(strideU);

        DWORD flags = 0;
        LONGLONG ts = 0;
        for (int tries = 0; tries < 5 && !sample; ++tries) {
            if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts, &sample))) break;
        }
        if (!sample) {
            printf("FAIL: could not decode frame 0\n");
            break;
        }
        if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || !buf) break;

        BYTE* data = nullptr;
        DWORD curLen = 0;
        if (FAILED(buf->Lock(&data, nullptr, &curLen)) || !data) break;

        bool bottomUp = (stride < 0);
        size_t absStride = static_cast<size_t>(bottomUp ? -stride : stride);
        auto samplePixel = [&](uint32_t x, uint32_t y, uint8_t& r, uint8_t& g, uint8_t& b) {
            uint32_t row = bottomUp ? (decH - 1u - y) : y;
            const uint8_t* p = data + static_cast<size_t>(row) * absStride + static_cast<size_t>(x) * 4u;
            b = p[0]; g = p[1]; r = p[2];
        };

        uint8_t topR = 0, topG = 0, topB = 0;
        uint8_t botR = 0, botG = 0, botB = 0;
        samplePixel(decW / 2, decH / 4, topR, topG, topB);
        samplePixel(decW / 2, (decH * 3) / 4, botR, botG, botB);
        buf->Unlock();

        printf("Decoded %ux%u (stride=%d): topRGB=(%u,%u,%u) botRGB=(%u,%u,%u)\n",
               decW, decH, stride, topR, topG, topB, botR, botG, botB);

        if (topR > 180 && topB < 80 && botB > 180 && botR < 80) {
            ok = true;
        } else {
            printf("FAIL: color/orientation mismatch!\n");
        }
    } while (false);

    if (buf) buf->Release();
    if (sample) sample->Release();
    if (curMt) curMt->Release();
    if (outMt) outMt->Release();
    if (reader) reader->Release();
    if (srAttrs) srAttrs->Release();
    mfStop();
    if (comOwned) coUninit();
    return ok;
}

int main() {
    const uint32_t W = 1280;
    const uint32_t H = 720;
    const char* outPath = "test_reendo_h264.mp4";
    DeleteFileA(outPath);

    // Build a 24-bit bottom-up DIB identical to Endorphin's captureDIB output:
    // Top half = RED (R=240,G=20,B=20), Bottom half = BLUE (R=20,G=40,B=240)
    const size_t stride = (W * 3u + 3u) & ~size_t(3u);
    std::vector<uint8_t> dib(sizeof(BITMAPINFOHEADER) + stride * H, 0);
    auto* bih = reinterpret_cast<BITMAPINFOHEADER*>(dib.data());
    bih->biSize = sizeof(BITMAPINFOHEADER);
    bih->biWidth = static_cast<LONG>(W);
    bih->biHeight = static_cast<LONG>(H); // positive = bottom-up
    bih->biPlanes = 1;
    bih->biBitCount = 24;
    bih->biCompression = BI_RGB;

    uint8_t* px = dib.data() + sizeof(BITMAPINFOHEADER);
    for (uint32_t dibRow = 0; dibRow < H; ++dibRow) {
        // dibRow 0 is bottom of image, dibRow H-1 is top of image
        bool isTopHalf = (dibRow >= H / 2);
        uint8_t b = isTopHalf ? 20 : 240;
        uint8_t g = isTopHalf ? 20 : 40;
        uint8_t r = isTopHalf ? 240 : 20;
        uint8_t* row = px + static_cast<size_t>(dibRow) * stride;
        for (uint32_t x = 0; x < W; ++x) {
            row[x * 3 + 0] = b;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = r;
        }
    }

    EndorphinMp4::Mp4Writer writer;
    if (!writer.open(outPath, W, H, 30.0f)) {
        printf("FAIL: Mp4Writer::open failed (step=%d hr=0x%08lX)\n", writer.lastStep(), (unsigned long)writer.lastHr());
        return 1;
    }
    for (int f = 0; f < 30; ++f) {
        if (!writer.writeFrameFromDib(dib.data())) {
            printf("FAIL: writeFrameFromDib failed on frame %d\n", f);
            return 1;
        }
    }
    if (!writer.finalize()) {
        printf("FAIL: Mp4Writer::finalize failed\n");
        return 1;
    }

    // Verify valid MP4 header ("ftyp" at offset 4) and non-zero size
    FILE* fp = nullptr;
    if (fopen_s(&fp, outPath, "rb") != 0 || !fp) {
        printf("FAIL: output file not found\n");
        return 1;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t hdr[12] = {};
    fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);

    bool hasFtyp = (hdr[4] == 'f' && hdr[5] == 't' && hdr[6] == 'y' && hdr[7] == 'p');
    if (sz < 1024 || !hasFtyp) {
        printf("FAIL: invalid MP4 file (size=%ld hasFtyp=%d)\n", sz, hasFtyp ? 1 : 0);
        DeleteFileA(outPath);
        return 1;
    }

    bool decOk = verifyMp4Decode(L"test_reendo_h264.mp4", W, H);
    DeleteFileA(outPath);
    if (!decOk) return 1;

    printf("[test_mp4_export] PASS: 30x %ux%u@30fps H.264 MP4 (%ld bytes, hw=%d) encoded & decoded with exact orientation & colors!\n",
           W, H, sz, writer.usedHardware() ? 1 : 0);
    return 0;
}
