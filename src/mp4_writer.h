#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#include <mferror.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace EndorphinMp4 {

// Standard Windows Media Foundation GUIDs (defined inline so opengl32.dll needs zero MF .lib imports)
static const GUID kMF_MT_MAJOR_TYPE          = { 0x48eba18e, 0xf8c9, 0x4687, { 0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f } };
static const GUID kMF_MT_SUBTYPE             = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } };
static const GUID kMF_MT_AVG_BITRATE         = { 0x20332624, 0xfb0d, 0x4d9e, { 0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e } };
static const GUID kMF_MT_INTERLACE_MODE      = { 0xe2724bb8, 0xe676, 0x4806, { 0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd } };
static const GUID kMF_MT_FRAME_SIZE          = { 0x1652c33d, 0xd6b2, 0x4012, { 0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d } };
static const GUID kMF_MT_FRAME_RATE          = { 0xc459a2e8, 0x3d2c, 0x4e44, { 0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0 } };
static const GUID kMF_MT_PIXEL_ASPECT_RATIO  = { 0xc6376a1e, 0x8d0a, 0x4027, { 0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6 } };
static const GUID kMF_MT_DEFAULT_STRIDE      = { 0x644b4e48, 0x1e02, 0x4516, { 0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6 } };
static const GUID kMF_MT_MPEG2_PROFILE       = { 0xad76a80b, 0x2d5c, 0x4e0b, { 0xb3, 0x75, 0x64, 0xe5, 0x20, 0x13, 0x70, 0x36 } };
static const GUID kMFMediaType_Video         = { 0x73646976, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID kMFVideoFormat_H264        = { 0x34363248, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID kMFVideoFormat_RGB32       = { 0x00000016, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID kMF_READWRITE_ENABLE_HW    = { 0xa634a91c, 0x822b, 0x41b9, { 0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0 } };
static const GUID kMF_SINK_DISABLE_THROTTLE  = { 0x08b845d8, 0x2b74, 0x4afe, { 0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f } };
static const GUID kMF_TRANSCODE_CONTAINER    = { 0x150ff23f, 0x4abc, 0x478b, { 0xac, 0x4f, 0xe1, 0x91, 0x6f, 0xba, 0x1c, 0xca } };
static const GUID kMFTranscodeContainer_MP4  = { 0xdc6cd05d, 0xb9d0, 0x40ef, { 0xbd, 0x35, 0xfa, 0x62, 0x2c, 0x1a, 0xb2, 0x8a } };

struct MfApi {
    HMODULE hOle32 = nullptr;
    HMODULE hMfPlat = nullptr;
    HMODULE hMfRW = nullptr;

    typedef HRESULT (WINAPI *FnCoInitEx)(LPVOID, DWORD);
    typedef void    (WINAPI *FnCoUninit)();
    typedef HRESULT (STDAPICALLTYPE *FnMFStartup)(ULONG, DWORD);
    typedef HRESULT (STDAPICALLTYPE *FnMFShutdown)();
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateMediaType)(IMFMediaType**);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateAttributes)(IMFAttributes**, UINT32);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateMemoryBuffer)(DWORD, IMFMediaBuffer**);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateSample)(IMFSample**);
    typedef HRESULT (STDAPICALLTYPE *FnMFCreateSinkWriterFromURL)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**);

    FnCoInitEx                  coInitEx          = nullptr;
    FnCoUninit                  coUninit          = nullptr;
    FnMFStartup                 mfStartup         = nullptr;
    FnMFShutdown                mfShutdown        = nullptr;
    FnMFCreateMediaType         createMediaType   = nullptr;
    FnMFCreateAttributes        createAttributes  = nullptr;
    FnMFCreateMemoryBuffer      createMemBuffer   = nullptr;
    FnMFCreateSample            createSample      = nullptr;
    FnMFCreateSinkWriterFromURL createSinkWriter  = nullptr;

    bool load() {
        if (createSinkWriter) return true;
        hOle32  = LoadLibraryA("ole32.dll");
        hMfPlat = LoadLibraryA("mfplat.dll");
        hMfRW   = LoadLibraryA("mfreadwrite.dll");
        if (!hOle32 || !hMfPlat || !hMfRW) return false;

        coInitEx         = reinterpret_cast<FnCoInitEx>(GetProcAddress(hOle32, "CoInitializeEx"));
        coUninit         = reinterpret_cast<FnCoUninit>(GetProcAddress(hOle32, "CoUninitialize"));
        mfStartup        = reinterpret_cast<FnMFStartup>(GetProcAddress(hMfPlat, "MFStartup"));
        mfShutdown       = reinterpret_cast<FnMFShutdown>(GetProcAddress(hMfPlat, "MFShutdown"));
        createMediaType  = reinterpret_cast<FnMFCreateMediaType>(GetProcAddress(hMfPlat, "MFCreateMediaType"));
        createAttributes = reinterpret_cast<FnMFCreateAttributes>(GetProcAddress(hMfPlat, "MFCreateAttributes"));
        createMemBuffer  = reinterpret_cast<FnMFCreateMemoryBuffer>(GetProcAddress(hMfPlat, "MFCreateMemoryBuffer"));
        createSample     = reinterpret_cast<FnMFCreateSample>(GetProcAddress(hMfPlat, "MFCreateSample"));
        createSinkWriter = reinterpret_cast<FnMFCreateSinkWriterFromURL>(GetProcAddress(hMfRW, "MFCreateSinkWriterFromURL"));

        return (coInitEx && coUninit && mfStartup && mfShutdown &&
                createMediaType && createAttributes && createMemBuffer &&
                createSample && createSinkWriter);
    }
};

static inline uint64_t pack2U32(uint32_t hi, uint32_t lo) {
    return (static_cast<uint64_t>(hi) << 32) | static_cast<uint64_t>(lo);
}

class Mp4Writer {
public:
    Mp4Writer() = default;
    ~Mp4Writer() { close(false); }

    bool open(const char* ansiPath, uint32_t width, uint32_t height, float fps) {
        if (!ansiPath || !ansiPath[0] || width < 16 || height < 16) return false;
        if ((width & 1u) != 0 || (height & 1u) != 0) return false; // H.264 requires even W & H

        int wlen = MultiByteToWideChar(CP_ACP, 0, ansiPath, -1, nullptr, 0);
        if (wlen <= 1) return false;
        std::wstring widePath(static_cast<size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_ACP, 0, ansiPath, -1, &widePath[0], wlen);
        widePath.resize(static_cast<size_t>(wlen - 1));
        return openW(widePath.c_str(), width, height, fps);
    }

    bool openW(const wchar_t* widePath, uint32_t width, uint32_t height, float fps) {
        close(false);
        if (!widePath || !widePath[0] || width < 16 || height < 16) return false;
        if ((width & 1u) != 0 || (height & 1u) != 0) return false;
        if (!m_api.load()) return false;

        HRESULT hrCo = m_api.coInitEx(nullptr, COINIT_APARTMENTTHREADED);
        m_comInit = (hrCo == S_OK || hrCo == S_FALSE);

        if (FAILED(m_api.mfStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
            close(false);
            return false;
        }
        m_mfInit = true;

        if (!(fps > 0.5f && fps <= 240.0f)) fps = 30.0f;
        uint32_t fpsNum = 30, fpsDen = 1;
        float rounded = floorf(fps + 0.5f);
        if (fabsf(fps - rounded) < 0.01f && rounded >= 1.0f) {
            fpsNum = static_cast<uint32_t>(rounded);
            fpsDen = 1;
        } else {
            fpsNum = static_cast<uint32_t>(floorf(fps * 1000.0f + 0.5f));
            fpsDen = 1000;
        }

        // High-quality adaptive H.264 bitrate (e.g. 1080p@30 = ~15.5 Mbps, 1080p@60 = ~31 Mbps, 4K@30 = 45 Mbps)
        double bps = static_cast<double>(width) * static_cast<double>(height) * static_cast<double>(fps) * 0.25;
        if (bps < 4000000.0)  bps = 4000000.0;
        if (bps > 45000000.0) bps = 45000000.0;
        uint32_t bitrate = static_cast<uint32_t>(bps);

        // Try hardware H.264 MFT first, then gracefully fall back to Microsoft's built-in software H.264 encoder
        m_usedHardware = false;
        if (tryCreateWriter(widePath, width, height, fpsNum, fpsDen, bitrate, true)) {
            m_usedHardware = true;
        } else if (!tryCreateWriter(widePath, width, height, fpsNum, fpsDen, bitrate, false)) {
            close(false);
            return false;
        }

        m_width = width;
        m_height = height;
        m_fpsNum = fpsNum;
        m_fpsDen = fpsDen;
        m_frameIndex = 0;
        m_open = true;
        return true;
    }

    bool writeFrameFromDib(const void* dibPtr) {
        if (!m_open || !m_writer || !dibPtr) return false;
        const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(dibPtr);
        if (bih->biSize < sizeof(BITMAPINFOHEADER)) return false;
        uint32_t srcW = static_cast<uint32_t>(bih->biWidth > 0 ? bih->biWidth : 0);
        bool bottomUp = (bih->biHeight > 0);
        uint32_t srcH = static_cast<uint32_t>(bottomUp ? bih->biHeight : -bih->biHeight);
        if (srcW == 0 || srcH == 0) return false;
        if (bih->biBitCount != 24 && bih->biBitCount != 32) return false;

        const uint8_t* srcBase = reinterpret_cast<const uint8_t*>(dibPtr) + bih->biSize +
                                 static_cast<size_t>(bih->biClrUsed) * 4u;
        const uint32_t srcBpp = bih->biBitCount / 8u;
        const size_t srcStride = (static_cast<size_t>(srcW) * srcBpp + 3u) & ~size_t(3u);

        const DWORD dstBytes = m_width * m_height * 4u;
        IMFMediaBuffer* buf = nullptr;
        if (FAILED(m_api.createMemBuffer(dstBytes, &buf)) || !buf) return false;

        BYTE* dst = nullptr;
        HRESULT hr = buf->Lock(&dst, nullptr, nullptr);
        if (FAILED(hr) || !dst) {
            buf->Release();
            return false;
        }

        const uint32_t copyW = (srcW < m_width) ? srcW : m_width;
        const uint32_t copyH = (srcH < m_height) ? srcH : m_height;
        const size_t dstStride = static_cast<size_t>(m_width) * 4u;
        if (copyW < m_width || copyH < m_height) {
            memset(dst, 0, dstBytes);
        }

        // Convert bottom-up BGR24/BGRA32 DIB -> top-down BGRX32 (MFVideoFormat_RGB32 with positive stride)
        for (uint32_t y = 0; y < copyH; ++y) {
            uint32_t srcY = bottomUp ? (srcH - 1u - y) : y;
            const uint8_t* s = srcBase + static_cast<size_t>(srcY) * srcStride;
            uint8_t* d = dst + static_cast<size_t>(y) * dstStride;
            if (srcBpp == 3u) {
                for (uint32_t x = 0; x < copyW; ++x) {
                    d[0] = s[0];
                    d[1] = s[1];
                    d[2] = s[2];
                    d[3] = 0xFF;
                    s += 3;
                    d += 4;
                }
            } else {
                memcpy(d, s, static_cast<size_t>(copyW) * 4u);
            }
        }

        buf->Unlock();
        buf->SetCurrentLength(dstBytes);
        bool ok = submitBuffer(buf);
        buf->Release();
        return ok;
    }

    bool writeFrameFromTopDownBGRA(const uint8_t* bgra, uint32_t srcStride) {
        if (!m_open || !m_writer || !bgra) return false;
        const DWORD dstBytes = m_width * m_height * 4u;
        IMFMediaBuffer* buf = nullptr;
        if (FAILED(m_api.createMemBuffer(dstBytes, &buf)) || !buf) return false;

        BYTE* dst = nullptr;
        if (FAILED(buf->Lock(&dst, nullptr, nullptr)) || !dst) {
            buf->Release();
            return false;
        }
        const size_t rowBytes = static_cast<size_t>(m_width) * 4u;
        for (uint32_t y = 0; y < m_height; ++y) {
            memcpy(dst + static_cast<size_t>(y) * rowBytes,
                   bgra + static_cast<size_t>(y) * srcStride,
                   rowBytes);
        }
        buf->Unlock();
        buf->SetCurrentLength(dstBytes);
        bool ok = submitBuffer(buf);
        buf->Release();
        return ok;
    }

    bool finalize() {
        return close(true);
    }

    void abort() {
        close(false);
    }

    bool isOpen() const { return m_open; }
    bool usedHardware() const { return m_usedHardware; }
    uint64_t framesWritten() const { return m_frameIndex; }
    HRESULT lastHr() const { return m_lastHr; }
    int lastStep() const { return m_lastStep; }

private:
    bool tryCreateWriter(const wchar_t* widePath, uint32_t w, uint32_t h,
                         uint32_t fpsNum, uint32_t fpsDen, uint32_t bitrate, bool enableHw) {
        IMFAttributes* attrs = nullptr;
        IMFSinkWriter* writer = nullptr;
        IMFMediaType* outType = nullptr;
        IMFMediaType* inType = nullptr;
        DWORD streamIdx = 0;
        bool ok = false;

        do {
            m_lastStep = 1;
            m_lastHr = m_api.createAttributes(&attrs, 4);
            if (FAILED(m_lastHr)) break;
            attrs->SetGUID(kMF_TRANSCODE_CONTAINER, kMFTranscodeContainer_MP4);
            attrs->SetUINT32(kMF_READWRITE_ENABLE_HW, enableHw ? TRUE : FALSE);
            attrs->SetUINT32(kMF_SINK_DISABLE_THROTTLE, TRUE);

            m_lastStep = 2;
            m_lastHr = m_api.createSinkWriter(widePath, nullptr, attrs, &writer);
            if (FAILED(m_lastHr) || !writer) break;

            m_lastStep = 3;
            m_lastHr = m_api.createMediaType(&outType);
            if (FAILED(m_lastHr) || !outType) break;
            outType->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Video);
            outType->SetGUID(kMF_MT_SUBTYPE, kMFVideoFormat_H264);
            outType->SetUINT32(kMF_MT_AVG_BITRATE, bitrate);
            outType->SetUINT32(kMF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            outType->SetUINT32(kMF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
            outType->SetUINT64(kMF_MT_FRAME_SIZE, pack2U32(w, h));
            outType->SetUINT64(kMF_MT_FRAME_RATE, pack2U32(fpsNum, fpsDen));
            outType->SetUINT64(kMF_MT_PIXEL_ASPECT_RATIO, pack2U32(1, 1));
            m_lastStep = 4;
            m_lastHr = writer->AddStream(outType, &streamIdx);
            if (FAILED(m_lastHr)) break;

            m_lastStep = 5;
            m_lastHr = m_api.createMediaType(&inType);
            if (FAILED(m_lastHr) || !inType) break;
            inType->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Video);
            inType->SetGUID(kMF_MT_SUBTYPE, kMFVideoFormat_RGB32);
            inType->SetUINT32(kMF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            inType->SetUINT32(kMF_MT_DEFAULT_STRIDE, w * 4u);
            inType->SetUINT64(kMF_MT_FRAME_SIZE, pack2U32(w, h));
            inType->SetUINT64(kMF_MT_FRAME_RATE, pack2U32(fpsNum, fpsDen));
            inType->SetUINT64(kMF_MT_PIXEL_ASPECT_RATIO, pack2U32(1, 1));
            m_lastStep = 6;
            m_lastHr = writer->SetInputMediaType(streamIdx, inType, nullptr);
            if (FAILED(m_lastHr)) break;

            m_lastStep = 7;
            m_lastHr = writer->BeginWriting();
            if (FAILED(m_lastHr)) break;

            m_writer = writer;
            m_streamIndex = streamIdx;
            writer = nullptr;
            ok = true;
        } while (false);

        if (inType)  inType->Release();
        if (outType) outType->Release();
        if (writer)  writer->Release();
        if (attrs)   attrs->Release();
        return ok;
    }

    bool submitBuffer(IMFMediaBuffer* buf) {
        IMFSample* sample = nullptr;
        if (FAILED(m_api.createSample(&sample)) || !sample) return false;
        sample->AddBuffer(buf);

        // Exact 100ns presentation timestamps without cumulative rounding drift
        const double ticksPerFrame = 10000000.0 * static_cast<double>(m_fpsDen) / static_cast<double>(m_fpsNum);
        LONGLONG rtStart = static_cast<LONGLONG>(static_cast<double>(m_frameIndex) * ticksPerFrame + 0.5);
        LONGLONG rtNext  = static_cast<LONGLONG>(static_cast<double>(m_frameIndex + 1) * ticksPerFrame + 0.5);
        LONGLONG rtDur   = (rtNext > rtStart) ? (rtNext - rtStart) : 1;
        sample->SetSampleTime(rtStart);
        sample->SetSampleDuration(rtDur);

        HRESULT hr = m_writer->WriteSample(m_streamIndex, sample);
        sample->Release();
        if (FAILED(hr)) return false;
        m_frameIndex++;
        return true;
    }

    bool close(bool doFinalize) {
        bool ok = true;
        if (m_writer) {
            if (doFinalize && m_open && m_frameIndex > 0) {
                ok = SUCCEEDED(m_writer->Finalize());
            }
            m_writer->Release();
            m_writer = nullptr;
        }
        m_open = false;
        if (m_mfInit) {
            m_api.mfShutdown();
            m_mfInit = false;
        }
        if (m_comInit) {
            m_api.coUninit();
            m_comInit = false;
        }
        return ok;
    }

    MfApi          m_api;
    IMFSinkWriter* m_writer = nullptr;
    DWORD          m_streamIndex = 0;
    uint32_t       m_width = 0;
    uint32_t       m_height = 0;
    uint32_t       m_fpsNum = 30;
    uint32_t       m_fpsDen = 1;
    uint64_t       m_frameIndex = 0;
    bool           m_open = false;
    bool           m_usedHardware = false;
    bool           m_mfInit = false;
    bool           m_comInit = false;
    HRESULT        m_lastHr = S_OK;
    int            m_lastStep = 0;
};

} // namespace EndorphinMp4
