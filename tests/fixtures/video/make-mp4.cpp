// F27 片0:测试夹具自举——Media Foundation SinkWriter 生成微型 H.264 mp4
// (128×96 @30fps,8 帧渐变纯色,≈2KB)。产物 tiny.mp4 提交入库;本工具
// 同仓存档可再生,不入构建图(一次性手跑)。
//
// 编译(VS x64 开发者环境):
//   cl /nologo /EHsc /O2 make-mp4.cpp /link mfplat.lib mfreadwrite.lib mfuuid.lib ole32.lib
// 运行:
//   make-mp4.exe tiny.mp4
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>
#include <cstdio>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

static const UINT32 kW = 128, kH = 96, kFps = 30, kFrames = 8;
static const UINT32 kBitrate = 200000;
static const LONGLONG kFrameDur = 10'000'000 / kFps;   // 100ns

#define CHECK(hr, what)                                            \
    if (FAILED(hr)) {                                              \
        std::fprintf(stderr, "FAIL %s hr=0x%08lx\n", what, hr);    \
        return 1;                                                  \
    }

int wmain(int argc, wchar_t** argv) {
    const wchar_t* out = argc > 1 ? argv[1] : L"tiny.mp4";
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(hr, "CoInitializeEx");
    hr = MFStartup(MF_VERSION);
    CHECK(hr, "MFStartup");
    {
        ComPtr<IMFSinkWriter> writer;
        hr = MFCreateSinkWriterFromURL(out, nullptr, nullptr, &writer);
        CHECK(hr, "MFCreateSinkWriterFromURL");

        ComPtr<IMFMediaType> outType;
        MFCreateMediaType(&outType);
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, kBitrate);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, kW, kH);
        MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, kFps, 1);
        MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        DWORD stream = 0;
        hr = writer->AddStream(outType.Get(), &stream);
        CHECK(hr, "AddStream(H264)");

        ComPtr<IMFMediaType> inType;
        MFCreateMediaType(&inType);
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, kW, kH);
        MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, kFps, 1);
        MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = writer->SetInputMediaType(stream, inType.Get(), nullptr);
        CHECK(hr, "SetInputMediaType(RGB32)");

        hr = writer->BeginWriting();
        CHECK(hr, "BeginWriting");

        const DWORD cbFrame = kW * kH * 4;
        for (UINT32 i = 0; i < kFrames; ++i) {
            ComPtr<IMFSample> sample;
            ComPtr<IMFMediaBuffer> buffer;
            hr = MFCreateMemoryBuffer(cbFrame, &buffer);
            CHECK(hr, "MFCreateMemoryBuffer");
            BYTE* data = nullptr;
            buffer->Lock(&data, nullptr, nullptr);
            // 渐变纯色(帧间变化,防编码器整段跳过):青→品红过渡。
            const BYTE r = BYTE(60 + i * 20), g = BYTE(170 - i * 15),
                       b = BYTE(200 - i * 8);
            for (DWORD px = 0; px < kW * kH; ++px) {
                data[px * 4 + 0] = b;
                data[px * 4 + 1] = g;
                data[px * 4 + 2] = r;
                data[px * 4 + 3] = 0xFF;
            }
            buffer->Unlock();
            buffer->SetCurrentLength(cbFrame);
            MFCreateSample(&sample);
            sample->AddBuffer(buffer.Get());
            sample->SetSampleTime(LONGLONG(i) * kFrameDur);
            sample->SetSampleDuration(kFrameDur);
            hr = writer->WriteSample(stream, sample.Get());
            CHECK(hr, "WriteSample");
        }
        hr = writer->Finalize();
        CHECK(hr, "Finalize");
    }
    MFShutdown();
    CoUninitialize();
    std::wprintf(L"OK %s (%u frames %ux%u @%ufps)\n", out, kFrames, kW, kH, kFps);
    return 0;
}
