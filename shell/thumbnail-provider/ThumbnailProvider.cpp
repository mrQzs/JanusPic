// JanusPic Explorer thumbnail provider.
//
// Security boundary: this binary is loaded by a Windows shell surrogate.  It
// intentionally has no Qt, JanusPic core, plugin, network, registry or process
// creation dependency.  The caller supplies an IStream and WIC performs a
// bounded, frame-zero decode into a fixed-size DIB owned by the shell.

#include <windows.h>
#include <objidl.h>
#include <shobjidl_core.h>
#include <thumbcache.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "ThumbnailProviderGuids.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <new>

using Microsoft::WRL::ComPtr;

namespace {

constexpr ULONGLONG kMaxEncodedBytes = 256ULL * 1024ULL * 1024ULL;
constexpr UINT kMaxSourceDimension = 100'000;
constexpr std::uint64_t kMaxSourcePixels = 100'000'000ULL;
constexpr UINT kMaxRequestedEdge = 2048;
constexpr std::uint64_t kMaxOutputPixels = 4ULL * 1024ULL * 1024ULL;

std::atomic_ulong g_objectCount{0};
std::atomic_ulong g_serverLocks{0};

template <typename T>
HRESULT assignInterface(T* object, void** out) noexcept {
    *out = object;
    object->AddRef();
    return S_OK;
}

HRESULT checkedStreamSize(IStream* stream) noexcept {
    STATSTG stat{};
    const HRESULT hr = stream->Stat(&stat, STATFLAG_NONAME);
    if (FAILED(hr)) return hr;
    if (stat.cbSize.QuadPart == 0 || stat.cbSize.QuadPart > kMaxEncodedBytes)
        return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
    return S_OK;
}

HRESULT rewindStream(IStream* stream) noexcept {
    LARGE_INTEGER zero{};
    return stream->Seek(zero, STREAM_SEEK_SET, nullptr);
}

HRESULT fitInside(UINT sourceWidth, UINT sourceHeight, UINT edge,
                  UINT* targetWidth, UINT* targetHeight) noexcept {
    if (!targetWidth || !targetHeight || sourceWidth == 0 || sourceHeight == 0
        || sourceWidth > kMaxSourceDimension || sourceHeight > kMaxSourceDimension
        || std::uint64_t(sourceWidth) * sourceHeight > kMaxSourcePixels
        || edge == 0 || edge > kMaxRequestedEdge)
        return E_INVALIDARG;

    if (sourceWidth <= edge && sourceHeight <= edge) {
        *targetWidth = sourceWidth;
        *targetHeight = sourceHeight;
        return S_OK;
    }

    if (sourceWidth >= sourceHeight) {
        *targetWidth = edge;
        *targetHeight = std::max<UINT>(
            1, static_cast<UINT>((std::uint64_t(sourceHeight) * edge)
                                 / sourceWidth));
    } else {
        *targetHeight = edge;
        *targetWidth = std::max<UINT>(
            1, static_cast<UINT>((std::uint64_t(sourceWidth) * edge)
                                 / sourceHeight));
    }
    if (std::uint64_t(*targetWidth) * *targetHeight > kMaxOutputPixels)
        return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
    return S_OK;
}

HRESULT makeTopDownDib(UINT width, UINT height, HBITMAP* bitmap,
                       BYTE** pixels, UINT* stride) noexcept {
    if (!bitmap || !pixels || !stride || width == 0 || height == 0
        || std::uint64_t(width) * height > kMaxOutputPixels
        || width > std::numeric_limits<UINT>::max() / 4)
        return E_INVALIDARG;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height);  // top-down BGRA
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP result = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits,
                                      nullptr, 0);
    if (!result || !bits) {
        const DWORD error = GetLastError();
        return error == ERROR_SUCCESS ? E_OUTOFMEMORY
                                      : HRESULT_FROM_WIN32(error);
    }
    *bitmap = result;
    *pixels = static_cast<BYTE*>(bits);
    *stride = width * 4;
    return S_OK;
}

class ThumbnailProvider final : public IInitializeWithStream,
                                public IThumbnailProvider {
public:
    ThumbnailProvider() noexcept { ++g_objectCount; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == IID_IInitializeWithStream)
            return assignInterface(static_cast<IInitializeWithStream*>(this), out);
        if (iid == IID_IThumbnailProvider)
            return assignInterface(static_cast<IThumbnailProvider*>(this), out);
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --references_;
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE Initialize(IStream* stream, DWORD mode) override {
        if (!stream) return E_INVALIDARG;
        // Thumbnail handlers are read-only.  Reject callers requesting a mode
        // that could mutate content rather than silently weakening the contract.
        if ((mode & (STGM_WRITE | STGM_READWRITE)) != 0) return STG_E_ACCESSDENIED;
        if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        const HRESULT sizeResult = checkedStreamSize(stream);
        if (FAILED(sizeResult)) return sizeResult;
        stream_ = stream;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetThumbnail(UINT edge, HBITMAP* bitmap,
                                           WTS_ALPHATYPE* alphaType) override {
        if (!bitmap || !alphaType) return E_POINTER;
        *bitmap = nullptr;
        *alphaType = WTSAT_UNKNOWN;
        if (!stream_) return E_UNEXPECTED;
        if (edge == 0) return E_INVALIDARG;
        // Windows' cache sizes are explicitly not a stable API.  A future
        // shell may ask for a larger edge; returning a bounded smaller bitmap
        // remains compliant and avoids turning that change into unbounded work.
        const UINT boundedEdge = std::min(edge, kMaxRequestedEdge);

        HRESULT hr = checkedStreamSize(stream_.Get());
        if (FAILED(hr)) return hr;
        hr = rewindStream(stream_.Get());
        if (FAILED(hr)) return hr;

        ComPtr<IWICImagingFactory> factory;
        hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return hr;

        ComPtr<IWICBitmapDecoder> decoder;
        hr = factory->CreateDecoderFromStream(stream_.Get(), nullptr,
                                               WICDecodeMetadataCacheOnDemand,
                                               &decoder);
        if (FAILED(hr)) return hr;

        ComPtr<IWICBitmapFrameDecode> frame;
        hr = decoder->GetFrame(0, &frame);
        if (FAILED(hr)) return hr;

        UINT sourceWidth = 0;
        UINT sourceHeight = 0;
        hr = frame->GetSize(&sourceWidth, &sourceHeight);
        if (FAILED(hr)) return hr;

        UINT targetWidth = 0;
        UINT targetHeight = 0;
        hr = fitInside(sourceWidth, sourceHeight, boundedEdge, &targetWidth,
                       &targetHeight);
        if (FAILED(hr)) return hr;

        ComPtr<IWICBitmapSource> source = frame;
        ComPtr<IWICBitmapScaler> scaler;
        if (targetWidth != sourceWidth || targetHeight != sourceHeight) {
            hr = factory->CreateBitmapScaler(&scaler);
            if (FAILED(hr)) return hr;
            hr = scaler->Initialize(frame.Get(), targetWidth, targetHeight,
                                    WICBitmapInterpolationModeFant);
            if (FAILED(hr)) return hr;
            source = scaler;
        }

        ComPtr<IWICFormatConverter> converter;
        hr = factory->CreateFormatConverter(&converter);
        if (FAILED(hr)) return hr;
        hr = converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) return hr;

        HBITMAP result = nullptr;
        BYTE* pixels = nullptr;
        UINT stride = 0;
        hr = makeTopDownDib(targetWidth, targetHeight, &result, &pixels, &stride);
        if (FAILED(hr)) return hr;

        const std::uint64_t byteCount64 = std::uint64_t(stride) * targetHeight;
        if (byteCount64 > std::numeric_limits<UINT>::max()) {
            DeleteObject(result);
            return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        }
        hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(byteCount64),
                                   pixels);
        if (FAILED(hr)) {
            DeleteObject(result);
            return hr;
        }

        bool hasTransparency = false;
        for (std::uint64_t i = 3; i < byteCount64; i += 4) {
            if (pixels[i] != 0xff) {
                hasTransparency = true;
                break;
            }
        }
        *alphaType = hasTransparency ? WTSAT_ARGB : WTSAT_RGB;
        *bitmap = result;
        return S_OK;
    }

private:
    ~ThumbnailProvider() { --g_objectCount; }

    std::atomic_ulong references_{1};
    ComPtr<IStream> stream_;
};

class ClassFactory final : public IClassFactory {
public:
    ClassFactory() noexcept { ++g_objectCount; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == IID_IClassFactory)
            return assignInterface(static_cast<IClassFactory*>(this), out);
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --references_;
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid,
                                             void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* instance = new (std::nothrow) ThumbnailProvider;
        if (!instance) return E_OUTOFMEMORY;
        const HRESULT hr = instance->QueryInterface(iid, out);
        instance->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock)
            ++g_serverLocks;
        else {
            ULONG current = g_serverLocks.load();
            do {
                if (current == 0) return E_UNEXPECTED;
            } while (!g_serverLocks.compare_exchange_weak(current, current - 1));
        }
        return S_OK;
    }

private:
    ~ClassFactory() { --g_objectCount; }
    std::atomic_ulong references_{1};
};

}  // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(instance);
    return TRUE;
}

_Check_return_
STDAPI DllGetClassObject(_In_ REFCLSID clsid, _In_ REFIID iid,
                         _Outptr_ LPVOID* out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!IsEqualCLSID(clsid, janus::shell::kThumbnailProviderClsid))
        return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) ClassFactory;
    if (!factory) return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(iid, out);
    factory->Release();
    return hr;
}

__control_entrypoint(DllExport)
STDAPI DllCanUnloadNow() {
    return g_objectCount.load() == 0 && g_serverLocks.load() == 0
               ? S_OK
               : S_FALSE;
}
