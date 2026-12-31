#include "WgcCaptureEngine_win.h"

#include "janus/base/ParallelStrips.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dwmapi.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace janus::uikit::platform {

namespace {

using Microsoft::WRL::ComPtr;

// IEEE-754 binary16 -> binary32 conversion without hardware F16C assumption in baseline TU.
float fp16ToFp32(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;

    if (exp == 0) {
        if (mant == 0) {
            float out = 0.0f;
            std::memcpy(&out, &sign, sizeof(float));
            return out;
        }
        while ((mant & 0x0400u) == 0) {
            mant <<= 1;
            --exp;
        }
        ++exp;
        mant &= ~0x0400u;
    } else if (exp == 31u) {
        const uint32_t bits = sign | 0x7F800000u | (mant << 13);
        float out = 0.0f;
        std::memcpy(&out, &bits, sizeof(float));
        return out;
    }

    const uint32_t exp32 = (exp + (127u - 15u)) << 23;
    const uint32_t bits = sign | exp32 | (mant << 13);
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(float));
    return out;
}

float acesHighlightRolloff(float x) noexcept {
    if (!(x > 0.0f))
        return 0.0f;
    if (!std::isfinite(x))
        return 1.0f;
    // Preserve linear SDR [0.0, 0.85] faithfully so normal desktop UI colors on HDR monitors
    // do not shift; smoothly roll off HDR highlights > 0.85 via rational shoulder curve.
    if (x <= 0.85f)
        return x;
    const float excess = x - 0.85f;
    return 0.85f + (0.15f * excess) / (excess + 0.15f);
}

uint8_t linearToSrgb8(float v) noexcept {
    v = std::clamp(v, 0.0f, 1.0f);
    const float encoded = (v <= 0.0031308f)
        ? (v * 12.92f)
        : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(int(encoded * 255.0f + 0.5f), 0, 255));
}

float querySdrWhiteMultiplierForMonitor(HMONITOR hmon) noexcept {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi))
        return 1.0f;

    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS
        || pathCount == 0) {
        return 1.0f;
    }

    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                           &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) {
        return 1.0f;
    }

    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
        srcName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        srcName.header.size = sizeof(srcName);
        srcName.header.adapterId = paths[i].sourceInfo.adapterId;
        srcName.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&srcName.header) != ERROR_SUCCESS)
            continue;
        if (_wcsicmp(srcName.viewGdiDeviceName, mi.szDevice) != 0)
            continue;

        DISPLAYCONFIG_SDR_WHITE_LEVEL whiteLevel{};
        whiteLevel.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
        whiteLevel.header.size = sizeof(whiteLevel);
        whiteLevel.header.adapterId = paths[i].targetInfo.adapterId;
        whiteLevel.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&whiteLevel.header) == ERROR_SUCCESS
            && whiteLevel.SDRWhiteLevel >= 1000) {
            return std::clamp(static_cast<float>(whiteLevel.SDRWhiteLevel) / 1000.0f, 1.0f, 6.0f);
        }
        break;
    }
    return 1.0f;
}

template <typename T>
ComPtr<T> winrtAsCom(const winrt::Windows::Foundation::IInspectable& obj) {
    ComPtr<T> out;
    auto unknown = winrt::get_unknown(obj);
    if (unknown)
        unknown->QueryInterface(IID_PPV_ARGS(&out));
    return out;
}

janus::spi::PixelBuffer readBackStagingTexture(ID3D11Device* device,
                                               ID3D11DeviceContext* context,
                                               ID3D11Texture2D* srcTex,
                                               float sdrWhiteMultiplier,
                                               ComPtr<ID3D11Texture2D>* cachedStaging = nullptr) {
    janus::spi::PixelBuffer out;
    if (!device || !context || !srcTex)
        return out;

    D3D11_TEXTURE2D_DESC desc{};
    srcTex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > 16384 || desc.Height > 16384)
        return out;
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM
        && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM
        && desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) {
        return out;
    }

    D3D11_TEXTURE2D_DESC stageDesc = desc;
    stageDesc.Usage = D3D11_USAGE_STAGING;
    stageDesc.BindFlags = 0;
    stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stageDesc.MiscFlags = 0;
    stageDesc.SampleDesc.Count = 1;
    stageDesc.SampleDesc.Quality = 0;

    ComPtr<ID3D11Texture2D> localStaging;
    ComPtr<ID3D11Texture2D>& staging = cachedStaging ? *cachedStaging : localStaging;
    if (staging) {
        D3D11_TEXTURE2D_DESC curDesc{};
        staging->GetDesc(&curDesc);
        if (curDesc.Width != stageDesc.Width
            || curDesc.Height != stageDesc.Height
            || curDesc.Format != stageDesc.Format) {
            staging.Reset();
        }
    }
    if (!staging) {
        if (FAILED(device->CreateTexture2D(&stageDesc, nullptr, &staging)) || !staging)
            return out;
    }

    context->CopyResource(staging.Get(), srcTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)) || !mapped.pData)
        return out;

    out.width = desc.Width;
    out.height = desc.Height;
    out.strideBytes = desc.Width * 4u;
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes.resize(static_cast<size_t>(out.strideBytes) * static_cast<size_t>(out.height));

    const auto* srcBase = static_cast<const uint8_t*>(mapped.pData);
    const size_t srcPitch = mapped.RowPitch;
    uint8_t* dstBase = out.bytes.data();
    const size_t dstPitch = out.strideBytes;
    const int w = static_cast<int>(desc.Width);
    const int h = static_cast<int>(desc.Height);

    if (desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM) {
        for (int y = 0; y < h; ++y) {
            std::memcpy(dstBase + static_cast<size_t>(y) * dstPitch,
                        srcBase + static_cast<size_t>(y) * srcPitch,
                        dstPitch);
        }
    } else if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
        janus::base::parallelForStrips(h, 64, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const uint8_t* s = srcBase + static_cast<size_t>(y) * srcPitch;
                uint8_t* d = dstBase + static_cast<size_t>(y) * dstPitch;
                for (int x = 0; x < w; ++x) {
                    d[x * 4 + 0] = s[x * 4 + 2];
                    d[x * 4 + 1] = s[x * 4 + 1];
                    d[x * 4 + 2] = s[x * 4 + 0];
                    d[x * 4 + 3] = s[x * 4 + 3];
                }
            }
        });
    } else if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        const float invWhite = 1.0f / std::max(1.0f, sdrWhiteMultiplier);
        janus::base::parallelForStrips(h, 32, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const auto* s = reinterpret_cast<const uint16_t*>(srcBase + static_cast<size_t>(y) * srcPitch);
                uint8_t* d = dstBase + static_cast<size_t>(y) * dstPitch;
                for (int x = 0; x < w; ++x) {
                    const float rLin = acesHighlightRolloff(fp16ToFp32(s[x * 4 + 0]) * invWhite);
                    const float gLin = acesHighlightRolloff(fp16ToFp32(s[x * 4 + 1]) * invWhite);
                    const float bLin = acesHighlightRolloff(fp16ToFp32(s[x * 4 + 2]) * invWhite);
                    const float aLin = std::clamp(fp16ToFp32(s[x * 4 + 3]), 0.0f, 1.0f);
                    d[x * 4 + 0] = linearToSrgb8(rLin);
                    d[x * 4 + 1] = linearToSrgb8(gLin);
                    d[x * 4 + 2] = linearToSrgb8(bLin);
                    d[x * 4 + 3] = static_cast<uint8_t>(std::clamp(int(aLin * 255.0f + 0.5f), 0, 255));
                }
            }
        });
    }

    context->Unmap(staging.Get(), 0);
    return out;
}

}  // namespace

struct WgcCaptureEngineWin::Impl {
    struct SharedFrameSlot {
        std::mutex frameMutex;
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame latestFrame{nullptr};
        uint64_t frameSeq = 0;
        HANDLE frameEvent = nullptr;
        bool closed = false;

        SharedFrameSlot() {
            frameEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        }

        ~SharedFrameSlot() {
            close();
        }

        void close() noexcept {
            winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame stale{nullptr};
            HANDLE ev = nullptr;
            {
                std::lock_guard<std::mutex> lk(frameMutex);
                closed = true;
                stale = std::exchange(latestFrame, nullptr);
                ev = std::exchange(frameEvent, nullptr);
            }
            try {
                if (stale)
                    stale.Close();
            } catch (...) {
            }
            if (ev)
                CloseHandle(ev);
        }
    };

    struct CachedMonitorSession {
        winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool{nullptr};
        winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::FrameArrived_revoker revoker;
        std::shared_ptr<SharedFrameSlot> sharedSlot;
        ComPtr<ID3D11Texture2D> stagingTex;
        int32_t width = 0;
        int32_t height = 0;
        bool isHdr = false;
        bool borderSuppressed = false;

        ~CachedMonitorSession() {
            shutdown();
        }

        void shutdown() noexcept {
            try {
                revoker.revoke();
                if (session) {
                    session.Close();
                    session = nullptr;
                }
                if (pool) {
                    pool.Close();
                    pool = nullptr;
                }
                item = nullptr;
            } catch (...) {
            }
            if (sharedSlot) {
                sharedSlot->close();
                sharedSlot.reset();
            }
            stagingTex.Reset();
        }
    };

    struct CachedHdrEntry {
        MonitorHdrInfo info;
        uint64_t       expiresTickMs = 0;
    };

    mutable std::mutex mutex;
    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID3D11DeviceContext> d3dContext;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{nullptr};
    std::unordered_map<uintptr_t, std::unique_ptr<CachedMonitorSession>> monitorSessions;
    std::unordered_map<uintptr_t, CachedHdrEntry> hdrCache;
    std::atomic<uint64_t> lastTouchTickMs{0};

    ~Impl() {
        releaseAllLocked();
    }

    void touch() noexcept {
        lastTouchTickMs.store(GetTickCount64(), std::memory_order_release);
    }

    void releaseAllLocked() noexcept {
        monitorSessions.clear();
        hdrCache.clear();
        winrtDevice = nullptr;
        d3dContext.Reset();
        d3dDevice.Reset();
        lastTouchTickMs.store(0, std::memory_order_release);
    }

    MonitorHdrInfo queryHdrCachedLocked(uintptr_t hmonitorHandle) noexcept {
        const uint64_t now = GetTickCount64();
        const auto it = hdrCache.find(hmonitorHandle);
        if (it != hdrCache.end() && now < it->second.expiresTickMs)
            return it->second.info;

        MonitorHdrInfo info;
        bool foundOnDeviceAdapter = false;
        if (d3dDevice && hmonitorHandle != 0) {
            const HMONITOR hmon = reinterpret_cast<HMONITOR>(hmonitorHandle);
            ComPtr<IDXGIDevice> dxgiDev;
            ComPtr<IDXGIAdapter> adapter;
            if (SUCCEEDED(d3dDevice.As(&dxgiDev)) && SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
                ComPtr<IDXGIOutput> output;
                for (UINT oIdx = 0; adapter->EnumOutputs(oIdx, &output) != DXGI_ERROR_NOT_FOUND; ++oIdx) {
                    DXGI_OUTPUT_DESC desc{};
                    if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == hmon) {
                        foundOnDeviceAdapter = true;
                        ComPtr<IDXGIOutput6> output6;
                        if (SUCCEEDED(output.As(&output6)) && output6) {
                            DXGI_OUTPUT_DESC1 desc1{};
                            if (SUCCEEDED(output6->GetDesc1(&desc1))) {
                                info.isHdr = (desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
                                if (info.isHdr)
                                    info.sdrWhiteMultiplier = querySdrWhiteMultiplierForMonitor(hmon);
                            }
                        }
                        break;
                    }
                    output.Reset();
                }
            }
        }
        if (!foundOnDeviceAdapter)
            info = WgcCaptureEngineWin::queryMonitorHdrInfo(hmonitorHandle);

        hdrCache[hmonitorHandle] = CachedHdrEntry{info, now + 3000ULL};
        return info;
    }

    bool ensureDeviceLocked() noexcept {
        if (d3dDevice && d3dContext && winrtDevice)
            return true;

        releaseAllLocked();
        static const D3D_FEATURE_LEVEL kLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0,
        };
        D3D_FEATURE_LEVEL actualLevel = D3D_FEATURE_LEVEL_11_0;
        constexpr UINT kFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, kFlags,
            kLevels, ARRAYSIZE(kLevels), D3D11_SDK_VERSION,
            &d3dDevice, &actualLevel, &d3dContext);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, kFlags,
                kLevels, ARRAYSIZE(kLevels), D3D11_SDK_VERSION,
                &d3dDevice, &actualLevel, &d3dContext);
        }
        if (FAILED(hr) || !d3dDevice || !d3dContext)
            return false;

        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(d3dDevice.As(&dxgiDevice)) || !dxgiDevice)
            return false;

        ComPtr<::IInspectable> inspectable;
        if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), &inspectable)) || !inspectable)
            return false;

        try {
            winrt::copy_from_abi(winrtDevice, inspectable.Get());
        } catch (...) {
            winrtDevice = nullptr;
        }
        return static_cast<bool>(winrtDevice);
    }

    static ComPtr<IGraphicsCaptureItemInterop> getCaptureItemInterop() noexcept {
        HSTRING classId = nullptr;
        static constexpr wchar_t kClassName[] = L"Windows.Graphics.Capture.GraphicsCaptureItem";
        if (FAILED(WindowsCreateString(kClassName, ARRAYSIZE(kClassName) - 1, &classId)))
            return nullptr;
        ComPtr<IGraphicsCaptureItemInterop> interop;
        const HRESULT hr = RoGetActivationFactory(classId, IID_PPV_ARGS(&interop));
        WindowsDeleteString(classId);
        if (FAILED(hr))
            return nullptr;
        return interop;
    }

    static void ensureBorderlessCaptureAccessRequested() noexcept {
        // Unpackaged Win32 desktop executables on Windows 11 must request the
        // GraphicsCaptureAccessKind::Borderless capability before GraphicsCaptureSession::IsBorderRequired(false)
        // is honored; without it, IsBorderRequired(false) throws E_ACCESSDENIED and DWM draws a yellow border.
        // Run once on an MTA worker thread with a shared_ptr-owned Win32 event so we never call WinRT .get()
        // on Qt's STA UI thread and never risk HANDLE use-after-close on timeout.
        static std::once_flag s_once;
        std::call_once(s_once, []() noexcept {
            try {
                if (!winrt::Windows::Foundation::Metadata::ApiInformation::IsEnumNamedValuePresent(
                        L"Windows.Graphics.Capture.GraphicsCaptureAccessKind",
                        L"Borderless")) {
                    return;
                }
            } catch (...) {
                return;
            }

            HANDLE rawEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!rawEv)
                return;
            auto doneEvent = std::shared_ptr<void>(rawEv, [](void* h) noexcept {
                if (h)
                    CloseHandle(static_cast<HANDLE>(h));
            });

            try {
                std::thread worker([doneEvent]() noexcept {
                    try {
                        winrt::init_apartment(winrt::apartment_type::multi_threaded);
                    } catch (...) {
                    }
                    try {
                        (void)winrt::Windows::Graphics::Capture::GraphicsCaptureAccess::RequestAccessAsync(
                            winrt::Windows::Graphics::Capture::GraphicsCaptureAccessKind::Borderless)
                            .get();
                    } catch (...) {
                    }
                    SetEvent(static_cast<HANDLE>(doneEvent.get()));
                });
                if (WaitForSingleObject(static_cast<HANDLE>(doneEvent.get()), 120) == WAIT_OBJECT_0) {
                    worker.join();
                } else {
                    worker.detach();
                }
            } catch (...) {
            }
        });
    }

    static bool suppressWgcBorderAndCursor(
        const winrt::Windows::Graphics::Capture::GraphicsCaptureSession& session) noexcept {
        ensureBorderlessCaptureAccessRequested();
        try {
            session.IsCursorCaptureEnabled(false);
        } catch (...) {
        }
        bool borderSuppressed = false;
        try {
            session.IsBorderRequired(false);
            borderSuppressed = !session.IsBorderRequired();
        } catch (...) {
            borderSuppressed = false;
        }
        return borderSuppressed;
    }

    janus::spi::PixelBuffer captureViaDxgiDuplicationLocked(HMONITOR hmon) noexcept {
        janus::spi::PixelBuffer out;
        if (!d3dDevice || !d3dContext)
            return out;

        ComPtr<IDXGIDevice> dxgiDev;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(d3dDevice.As(&dxgiDev)) || FAILED(dxgiDev->GetAdapter(&adapter)) || !adapter)
            return out;

        ComPtr<IDXGIOutput> matchedOutput;
        ComPtr<IDXGIOutput> curOutput;
        for (UINT idx = 0; adapter->EnumOutputs(idx, &curOutput) != DXGI_ERROR_NOT_FOUND; ++idx) {
            DXGI_OUTPUT_DESC outDesc{};
            if (SUCCEEDED(curOutput->GetDesc(&outDesc)) && outDesc.Monitor == hmon) {
                matchedOutput = curOutput;
                break;
            }
            curOutput.Reset();
        }
        if (!matchedOutput)
            return out;

        ComPtr<IDXGIOutput1> output1;
        if (FAILED(matchedOutput.As(&output1)) || !output1)
            return out;

        ComPtr<IDXGIOutputDuplication> dupl;
        if (FAILED(output1->DuplicateOutput(d3dDevice.Get(), &dupl)) || !dupl)
            return out;

        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        ComPtr<IDXGIResource> desktopRes;
        const HRESULT hr = dupl->AcquireNextFrame(80, &frameInfo, &desktopRes);
        if (FAILED(hr) || !desktopRes)
            return out;

        ComPtr<ID3D11Texture2D> tex;
        if (SUCCEEDED(desktopRes.As(&tex)) && tex) {
            out = readBackStagingTexture(d3dDevice.Get(), d3dContext.Get(), tex.Get(), 1.0f);
        }
        dupl->ReleaseFrame();
        return out;
    }
};

WgcCaptureEngineWin::WgcCaptureEngineWin()
    : m_impl(std::make_unique<Impl>()) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

WgcCaptureEngineWin::~WgcCaptureEngineWin() = default;

MonitorHdrInfo WgcCaptureEngineWin::queryMonitorHdrInfo(uintptr_t hmonitorHandle) noexcept {
    MonitorHdrInfo info;
    if (hmonitorHandle == 0)
        return info;
    const HMONITOR hmon = reinterpret_cast<HMONITOR>(hmonitorHandle);

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory)
        return info;

    ComPtr<IDXGIAdapter1> adapter;
    for (UINT aIdx = 0; factory->EnumAdapters1(aIdx, &adapter) != DXGI_ERROR_NOT_FOUND; ++aIdx) {
        ComPtr<IDXGIOutput> output;
        for (UINT oIdx = 0; adapter->EnumOutputs(oIdx, &output) != DXGI_ERROR_NOT_FOUND; ++oIdx) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == hmon) {
                ComPtr<IDXGIOutput6> output6;
                if (SUCCEEDED(output.As(&output6)) && output6) {
                    DXGI_OUTPUT_DESC1 desc1{};
                    if (SUCCEEDED(output6->GetDesc1(&desc1))) {
                        info.isHdr = (desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
                        if (info.isHdr)
                            info.sdrWhiteMultiplier = querySdrWhiteMultiplierForMonitor(hmon);
                    }
                }
                return info;
            }
            output.Reset();
        }
        adapter.Reset();
    }
    return info;
}

janus::spi::PixelBuffer WgcCaptureEngineWin::captureMonitor(uintptr_t hmonitorHandle) {
    janus::spi::PixelBuffer out;
    if (hmonitorHandle == 0)
        return out;

    const HMONITOR hmon = reinterpret_cast<HMONITOR>(hmonitorHandle);

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->ensureDeviceLocked())
        return out;
    m_impl->touch();
    const MonitorHdrInfo hdr = m_impl->queryHdrCachedLocked(hmonitorHandle);

    try {
        if (winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
            auto& slot = m_impl->monitorSessions[hmonitorHandle];
            if (slot) {
                const auto itemSz = slot->item ? slot->item.Size() : winrt::Windows::Graphics::SizeInt32{0, 0};
                if (!slot->pool || slot->isHdr != hdr.isHdr
                    || itemSz.Width != slot->width || itemSz.Height != slot->height) {
                    slot.reset();
                }
            }
            const bool isWarmSession = (slot != nullptr);

            if (!slot) {
                auto interop = Impl::getCaptureItemInterop();
                if (interop) {
                    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
                    const HRESULT hr = interop->CreateForMonitor(
                        hmon,
                        winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
                        winrt::put_abi(item));
                    if (SUCCEEDED(hr) && item) {
                        const auto sz = item.Size();
                        if (sz.Width > 0 && sz.Height > 0) {
                            auto sessionObj = std::make_unique<Impl::CachedMonitorSession>();
                            sessionObj->item = item;
                            sessionObj->width = sz.Width;
                            sessionObj->height = sz.Height;
                            sessionObj->isHdr = hdr.isHdr;
                            sessionObj->sharedSlot = std::make_shared<Impl::SharedFrameSlot>();

                            const auto pixFmt = hdr.isHdr
                                ? winrt::Windows::Graphics::DirectX::DirectXPixelFormat::R16G16B16A16Float
                                : winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;
                            // 4-buffer pool paired with immediate ring-of-1 draining in FrameArrived:
                            // 1 buffer holds the most recent DWM scanout while 3 swapchain slots remain
                            // available to DWM even while a FrameArrived callback is mid-flight on a
                            // high-refresh-rate (120-240 Hz) display, preventing full-pool frame drops.
                            sessionObj->pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
                                m_impl->winrtDevice, pixFmt, 4, sz);
                            auto sharedSlot = sessionObj->sharedSlot;
                            sessionObj->revoker = sessionObj->pool.FrameArrived(
                                winrt::auto_revoke,
                                [sharedSlot](winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& sender,
                                             winrt::Windows::Foundation::IInspectable const&) {
                                    try {
                                        winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame newest{nullptr};
                                        while (auto next = sender.TryGetNextFrame()) {
                                            if (newest)
                                                newest.Close();
                                            newest = std::move(next);
                                        }
                                        if (!newest)
                                            return;

                                        winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame old{nullptr};
                                        {
                                            std::lock_guard<std::mutex> lk(sharedSlot->frameMutex);
                                            if (sharedSlot->closed) {
                                                old = std::move(newest);
                                            } else {
                                                old = std::exchange(sharedSlot->latestFrame, std::move(newest));
                                                ++sharedSlot->frameSeq;
                                                if (sharedSlot->frameEvent)
                                                    SetEvent(sharedSlot->frameEvent);
                                            }
                                        }
                                        if (old)
                                            old.Close();
                                    } catch (...) {
                                    }
                                });
                            sessionObj->session = sessionObj->pool.CreateCaptureSession(item);
                            sessionObj->borderSuppressed = Impl::suppressWgcBorderAndCursor(sessionObj->session);
                            sessionObj->session.StartCapture();
                            slot = std::move(sessionObj);
                        }
                    }
                }
            }

            if (slot && slot->pool && slot->sharedSlot) {
                auto sharedSlot = slot->sharedSlot;
                auto drainPoolIntoLatest = [&]() {
                    winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame newest{nullptr};
                    while (auto next = slot->pool.TryGetNextFrame()) {
                        if (newest)
                            newest.Close();
                        newest = std::move(next);
                    }
                    if (!newest)
                        return;
                    winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame old{nullptr};
                    {
                        std::lock_guard<std::mutex> lk(sharedSlot->frameMutex);
                        if (!sharedSlot->closed) {
                            old = std::exchange(sharedSlot->latestFrame, std::move(newest));
                            ++sharedSlot->frameSeq;
                        } else {
                            old = std::move(newest);
                        }
                    }
                    if (old)
                        old.Close();
                };

                drainPoolIntoLatest();

                HANDLE ev = nullptr;
                bool haveFrame = false;
                uint64_t seqBefore = 0;
                {
                    std::lock_guard<std::mutex> lk(sharedSlot->frameMutex);
                    ev = sharedSlot->frameEvent;
                    haveFrame = static_cast<bool>(sharedSlot->latestFrame);
                    seqBefore = sharedSlot->frameSeq;
                }

                if (isWarmSession) {
                    // Wait up to 75 ms (~4.5 VSyncs @ 60Hz, covering 4K FP16 HDR DWM delivery jitter
                    // and 25 ms owner-window hide unmapping); wakes immediately as soon as FrameArrived
                    // fires, while falling back cleanly to sharedSlot->latestFrame on static PSR desktops.
                    if (ev) {
                        ResetEvent(ev);
                        drainPoolIntoLatest();
                        bool advanced = false;
                        {
                            std::lock_guard<std::mutex> lk(sharedSlot->frameMutex);
                            advanced = (sharedSlot->frameSeq != seqBefore);
                        }
                        if (!advanced) {
                            WaitForSingleObject(ev, 75);
                            drainPoolIntoLatest();
                        }
                    }
                } else if (!haveFrame && ev) {
                    if (WaitForSingleObject(ev, 250) == WAIT_OBJECT_0)
                        drainPoolIntoLatest();
                }

                {
                    std::lock_guard<std::mutex> lk(sharedSlot->frameMutex);
                    if (sharedSlot->latestFrame) {
                        const auto surface = sharedSlot->latestFrame.Surface();
                        auto access = winrtAsCom<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>(surface);
                        if (access) {
                            ComPtr<ID3D11Texture2D> tex;
                            if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&tex))) && tex) {
                                out = readBackStagingTexture(
                                    m_impl->d3dDevice.Get(),
                                    m_impl->d3dContext.Get(),
                                    tex.Get(),
                                    hdr.sdrWhiteMultiplier,
                                    &slot->stagingTex);
                            }
                        }
                    }
                }
                if (!out.empty()) {
                    if (!slot->borderSuppressed) {
                        // Host OS / privacy policy did not suppress the DWM yellow capture border
                        // (e.g. Windows 10 < 2104): close the live session immediately so no yellow
                        // border ever lingers after captureMonitor() returns.
                        slot.reset();
                    }
                    return out;
                }
                // Session timed out or failed (e.g. TDR/mode change): reset slot and fall through to DXGI/GDI.
                slot.reset();
            }
        }
    } catch (...) {
        m_impl->monitorSessions.erase(hmonitorHandle);
    }

    if (!hdr.isHdr) {
        out = m_impl->captureViaDxgiDuplicationLocked(hmon);
    }
    return out;
}

janus::spi::PixelBuffer WgcCaptureEngineWin::captureWindow(uintptr_t hwndHandle) {
    janus::spi::PixelBuffer out;
    const HWND hwnd = reinterpret_cast<HWND>(hwndHandle);
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd))
        return out;

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->ensureDeviceLocked())
        return out;
    m_impl->touch();

    try {
        if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported())
            return out;
        auto interop = Impl::getCaptureItemInterop();
        if (!interop)
            return out;

        winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
        const HRESULT hr = interop->CreateForWindow(
            hwnd,
            winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
            winrt::put_abi(item));
        if (FAILED(hr) || !item)
            return out;

        const auto sz = item.Size();
        if (sz.Width <= 0 || sz.Height <= 0)
            return out;

        const HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        const MonitorHdrInfo hdr = m_impl->queryHdrCachedLocked(reinterpret_cast<uintptr_t>(hmon));
        const auto pixFmt = hdr.isHdr
            ? winrt::Windows::Graphics::DirectX::DirectXPixelFormat::R16G16B16A16Float
            : winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;

        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        auto pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
            m_impl->winrtDevice, pixFmt, 1, sz);
        auto revoker = pool.FrameArrived(winrt::auto_revoke, [ev](auto&&, auto&&) {
            if (ev) SetEvent(ev);
        });
        auto session = pool.CreateCaptureSession(item);
        Impl::suppressWgcBorderAndCursor(session);
        session.StartCapture();

        if (ev && WaitForSingleObject(ev, 110) == WAIT_OBJECT_0) {
            if (auto frame = pool.TryGetNextFrame()) {
                auto access = winrtAsCom<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>(frame.Surface());
                if (access) {
                    ComPtr<ID3D11Texture2D> tex;
                    if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&tex))) && tex) {
                        out = readBackStagingTexture(
                            m_impl->d3dDevice.Get(),
                            m_impl->d3dContext.Get(),
                            tex.Get(),
                            hdr.sdrWhiteMultiplier);
                    }
                }
                frame.Close();
            }
        }

        revoker.revoke();
        session.Close();
        pool.Close();
        if (ev) CloseHandle(ev);
    } catch (...) {
    }
    return out;
}

void WgcCaptureEngineWin::closeActiveSessions() noexcept {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    m_impl->monitorSessions.clear();
}

void WgcCaptureEngineWin::releaseIdleResources() noexcept {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    m_impl->releaseAllLocked();
}

size_t WgcCaptureEngineWin::activeMonitorSessionCount() const noexcept {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->monitorSessions.size();
}

bool WgcCaptureEngineWin::hasCachedDevice() const noexcept {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->d3dDevice != nullptr;
}

uint64_t WgcCaptureEngineWin::idleElapsedMs() const noexcept {
    const uint64_t last = m_impl->lastTouchTickMs.load(std::memory_order_acquire);
    if (last == 0)
        return UINT64_MAX;
    const uint64_t now = GetTickCount64();
    return (now >= last) ? (now - last) : 0;
}

}  // namespace janus::uikit::platform
