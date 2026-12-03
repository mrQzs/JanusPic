#include <windows.h>
#include <objidl.h>
#include <shobjidl_core.h>
#include <thumbcache.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "ThumbnailProviderGuids.h"

using Microsoft::WRL::ComPtr;

namespace {

using GetClassObjectFn = HRESULT(__stdcall*)(REFCLSID, REFIID, void**);
using CanUnloadNowFn = HRESULT(__stdcall*)();

int fail(const char* expression, int line, HRESULT hr = S_OK) {
    std::fprintf(stderr, "line %d: %s failed (0x%08lx)\n", line, expression,
                 static_cast<unsigned long>(hr));
    return 1;
}

#define CHECK(expr) do { if (!(expr)) return fail(#expr, __LINE__); } while (false)
#define CHECK_HR(expr) do { const HRESULT checkHr = (expr); \
    if (FAILED(checkHr)) return fail(#expr, __LINE__, checkHr); } while (false)

// 2x1, 24-bit BMP: red then green.  WIC reads it directly from an HGLOBAL
// stream, exercising the exact IInitializeWithStream boundary used by Explorer.
constexpr std::array<std::uint8_t, 62> kBmp = {
    0x42,0x4d,0x3e,0,0,0,0,0,0,0,0x36,0,0,0,0x28,0,0,0,
    2,0,0,0,1,0,0,0,1,0,0x18,0,0,0,0,0,8,0,0,0,
    0x13,0x0b,0,0,0x13,0x0b,0,0,0,0,0,0,0,0,0,0,
    0,0,0xff,0,0xff,0,0,0
};

// Lightweight pure-Win32 COM stream for boundary, zero-alloc oversized image,
// and Stat/Seek failure injection tests.
class MemoryViewStream final : public IStream {
public:
    struct Options {
        std::uint64_t virtualSize = 0;
        std::uint64_t statSizeOverride = (std::numeric_limits<std::uint64_t>::max)();
        HRESULT statHr = S_OK;
        int statFailAfter = -1;
        HRESULT seekHr = S_OK;
    };

    MemoryViewStream(const std::uint8_t* data, std::size_t dataSize, Options opts = {})
        : data_(data),
          dataSize_(dataSize),
          virtualSize_(opts.virtualSize == 0 ? static_cast<std::uint64_t>(dataSize)
                                             : opts.virtualSize),
          statSizeOverride_(opts.statSizeOverride),
          statHr_(opts.statHr),
          statFailAfter_(opts.statFailAfter),
          seekHr_(opts.seekHr) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == IID_ISequentialStream || iid == IID_IStream) {
            *out = static_cast<IStream*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --refs_;
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE Read(void* pv, ULONG cb, ULONG* pcbRead) override {
        if (pcbRead) *pcbRead = 0;
        if (!pv) return STG_E_INVALIDPOINTER;
        const std::uint64_t avail = pos_ < virtualSize_ ? (virtualSize_ - pos_) : 0ULL;
        const ULONG toRead = static_cast<ULONG>(
            std::min<std::uint64_t>(cb, avail));
        if (toRead > 0) {
            auto* dst = static_cast<std::uint8_t*>(pv);
            ULONG copied = 0;
            if (pos_ < dataSize_) {
                const std::size_t realAvail = dataSize_ - static_cast<std::size_t>(pos_);
                copied = static_cast<ULONG>(std::min<std::size_t>(toRead, realAvail));
                std::memcpy(dst, data_ + pos_, copied);
            }
            if (copied < toRead) {
                std::memset(dst + copied, 0, toRead - copied);
            }
            pos_ += toRead;
        }
        if (pcbRead) *pcbRead = toRead;
        return toRead < cb ? S_FALSE : S_OK;
    }

    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG* pcbWritten) override {
        if (pcbWritten) *pcbWritten = 0;
        return STG_E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER dlibMove, DWORD dwOrigin,
                                   ULARGE_INTEGER* plibNewPosition) override {
        if (FAILED(seekHr_)) return seekHr_;
        std::int64_t base = 0;
        switch (dwOrigin) {
        case STREAM_SEEK_SET:
            base = 0;
            break;
        case STREAM_SEEK_CUR:
            base = static_cast<std::int64_t>(pos_);
            break;
        case STREAM_SEEK_END:
            base = static_cast<std::int64_t>(virtualSize_);
            break;
        default:
            return STG_E_INVALIDFUNCTION;
        }
        const std::int64_t next = base + dlibMove.QuadPart;
        if (next < 0) return STG_E_SEEKERROR;
        pos_ = static_cast<std::uint64_t>(next);
        if (plibNewPosition) plibNewPosition->QuadPart = pos_;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*,
                                     ULARGE_INTEGER*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE Stat(STATSTG* pstatstg, DWORD) override {
        if (!pstatstg) return STG_E_INVALIDPOINTER;
        const int callIndex = statCalls_++;
        if (statFailAfter_ >= 0 && callIndex >= statFailAfter_) return statHr_;
        if (statFailAfter_ < 0 && FAILED(statHr_)) return statHr_;
        std::memset(pstatstg, 0, sizeof(*pstatstg));
        pstatstg->type = STGTY_STREAM;
        pstatstg->cbSize.QuadPart =
            statSizeOverride_ != (std::numeric_limits<std::uint64_t>::max)()
                ? statSizeOverride_
                : virtualSize_;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(IStream** out) override {
        if (out) *out = nullptr;
        return E_NOTIMPL;
    }

private:
    ~MemoryViewStream() = default;

    std::atomic_ulong refs_{1};
    const std::uint8_t* data_;
    std::size_t dataSize_;
    std::uint64_t virtualSize_;
    std::uint64_t statSizeOverride_;
    HRESULT statHr_;
    int statFailAfter_;
    int statCalls_ = 0;
    HRESULT seekHr_;
    std::uint64_t pos_ = 0;
};

template <typename T>
void writeLe16(std::uint8_t* p, T v) {
    const auto u = static_cast<std::uint16_t>(v);
    p[0] = static_cast<std::uint8_t>(u & 0xFFu);
    p[1] = static_cast<std::uint8_t>((u >> 8) & 0xFFu);
}

template <typename T>
void writeLe32(std::uint8_t* p, T v) {
    const auto u = static_cast<std::uint32_t>(v);
    p[0] = static_cast<std::uint8_t>(u & 0xFFu);
    p[1] = static_cast<std::uint8_t>((u >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((u >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((u >> 24) & 0xFFu);
}

std::vector<std::uint8_t> make24bppBmp(std::uint32_t width, std::uint32_t height) {
    const std::uint32_t stride = ((width * 3u + 3u) / 4u) * 4u;
    const std::uint32_t imageBytes = stride * height;
    const std::uint32_t totalBytes = 54u + imageBytes;
    std::vector<std::uint8_t> buf(totalBytes, 0);
    buf[0] = 'B';
    buf[1] = 'M';
    writeLe32(&buf[2], totalBytes);
    writeLe32(&buf[10], 54u);
    writeLe32(&buf[14], 40u);
    writeLe32(&buf[18], width);
    writeLe32(&buf[22], height);
    writeLe16(&buf[26], 1u);
    writeLe16(&buf[28], 24u);
    writeLe32(&buf[34], imageBytes);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t off = 54u + std::size_t(y) * stride + std::size_t(x) * 3u;
            buf[off + 0] = static_cast<std::uint8_t>((x * 29u) & 0xFFu);
            buf[off + 1] = static_cast<std::uint8_t>((y * 53u) & 0xFFu);
            buf[off + 2] = 0x80u;
        }
    }
    return buf;
}

std::vector<std::uint8_t> make1bppBmpHeader(std::uint32_t width, std::uint32_t height,
                                            std::uint64_t& outVirtualSize) {
    const std::uint64_t stride = ((std::uint64_t(width) + 31ULL) / 32ULL) * 4ULL;
    const std::uint64_t imageBytes = stride * height;
    outVirtualSize = 62ULL + imageBytes;
    std::vector<std::uint8_t> buf(62u, 0);
    buf[0] = 'B';
    buf[1] = 'M';
    writeLe32(&buf[2], static_cast<std::uint32_t>(outVirtualSize));
    writeLe32(&buf[10], 62u);
    writeLe32(&buf[14], 40u);
    writeLe32(&buf[18], width);
    writeLe32(&buf[22], height);
    writeLe16(&buf[26], 1u);
    writeLe16(&buf[28], 1u);
    writeLe32(&buf[34], static_cast<std::uint32_t>(imageBytes));
    // Palette entry 1 = white.
    writeLe32(&buf[58], 0x00FFFFFFu);
    return buf;
}

std::vector<std::uint8_t> make32bppBgraBmp(std::uint8_t alpha0, std::uint8_t alpha1) {
    // BITMAPFILEHEADER (14) + BITMAPV4HEADER (108) + 2 BGRA pixels (8) = 130 bytes.
    std::vector<std::uint8_t> buf(130u, 0);
    buf[0] = 'B';
    buf[1] = 'M';
    writeLe32(&buf[2], 130u);
    writeLe32(&buf[10], 122u);
    writeLe32(&buf[14], 108u);  // bV4Size
    writeLe32(&buf[18], 2u);    // bV4Width
    writeLe32(&buf[22], 1u);    // bV4Height
    writeLe16(&buf[26], 1u);    // bV4Planes
    writeLe16(&buf[28], 32u);   // bV4BitCount
    writeLe32(&buf[30], BI_BITFIELDS);
    writeLe32(&buf[34], 8u);    // bV4SizeImage
    writeLe32(&buf[54], 0x00FF0000u);  // bV4RedMask
    writeLe32(&buf[58], 0x0000FF00u);  // bV4GreenMask
    writeLe32(&buf[62], 0x000000FFu);  // bV4BlueMask
    writeLe32(&buf[66], 0xFF000000u);  // bV4AlphaMask
    writeLe32(&buf[70], 0x73524742u);  // LCS_sRGB
    // Pixel 0: BGRA
    buf[122] = 0x20u; buf[123] = 0x40u; buf[124] = 0x80u; buf[125] = alpha0;
    // Pixel 1: BGRA
    buf[126] = 0x10u; buf[127] = 0x90u; buf[128] = 0x50u; buf[129] = alpha1;
    return buf;
}

ComPtr<IStream> makeMemoryStream(const std::uint8_t* data, std::size_t size,
                                 MemoryViewStream::Options opts = {}) {
    ComPtr<IStream> stream;
    stream.Attach(new MemoryViewStream(data, size, opts));
    return stream;
}

int createProvider(IClassFactory* factory,
                   ComPtr<IInitializeWithStream>& initOut,
                   ComPtr<IThumbnailProvider>& provOut) {
    initOut.Reset();
    provOut.Reset();
    CHECK_HR(factory->CreateInstance(nullptr, IID_PPV_ARGS(&initOut)));
    CHECK_HR(initOut.As(&provOut));
    return 0;
}

int testComLifecycleAndErrorPaths(GetClassObjectFn getClassObject,
                                  CanUnloadNowFn canUnloadNow,
                                  IClassFactory* factory) {
    void* unsupported = reinterpret_cast<void*>(1);
    CHECK(getClassObject(janus::shell::kThumbnailProviderClsid, IID_IStream, &unsupported)
          == E_NOINTERFACE);
    CHECK(unsupported == nullptr);

    CHECK(canUnloadNow() == S_FALSE);

    CHECK(factory->CreateInstance(nullptr, IID_IThumbnailProvider, nullptr) == E_POINTER);
    unsupported = reinterpret_cast<void*>(1);
    CHECK(factory->CreateInstance(nullptr, IID_IStream, &unsupported) == E_NOINTERFACE);
    CHECK(unsupported == nullptr);

    CHECK_HR(factory->LockServer(TRUE));
    CHECK(canUnloadNow() == S_FALSE);
    CHECK_HR(factory->LockServer(FALSE));

    ComPtr<IInitializeWithStream> init;
    ComPtr<IThumbnailProvider> prov;
    CHECK(createProvider(factory, init, prov) == 0);

    CHECK(prov->QueryInterface(IID_IThumbnailProvider, nullptr) == E_POINTER);
    unsupported = reinterpret_cast<void*>(1);
    CHECK(prov->QueryInterface(IID_IClassFactory, &unsupported) == E_NOINTERFACE);
    CHECK(unsupported == nullptr);

    // GetThumbnail before Initialize -> E_UNEXPECTED.
    HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
    WTS_ALPHATYPE alpha = WTSAT_RGB;
    CHECK(prov->GetThumbnail(64, &bitmap, &alpha) == E_UNEXPECTED);
    CHECK(bitmap == nullptr);
    CHECK(alpha == WTSAT_UNKNOWN);

    // Initialize(nullptr, STGM_READ) -> E_INVALIDARG.
    CHECK(init->Initialize(nullptr, STGM_READ) == E_INVALIDARG);

    // Initialize with STGM_READWRITE -> STG_E_ACCESSDENIED.
    ComPtr<IStream> validStream = makeMemoryStream(kBmp.data(), kBmp.size());
    CHECK(init->Initialize(validStream.Get(), STGM_READWRITE) == STG_E_ACCESSDENIED);

    return 0;
}

int testStreamBoundariesAndDecode(IClassFactory* factory) {
    // 1. Empty (0-byte) stream.
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        const std::uint8_t dummy = 0;
        ComPtr<IStream> emptyStream = makeMemoryStream(&dummy, 0);
        CHECK(init->Initialize(emptyStream.Get(), STGM_READ)
              == HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
    }

    // 2. Oversized (> 256 MiB) stream.
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        MemoryViewStream::Options opts;
        opts.statSizeOverride = (256ULL * 1024ULL * 1024ULL) + 1ULL;
        ComPtr<IStream> bigStream = makeMemoryStream(kBmp.data(), kBmp.size(), opts);
        CHECK(init->Initialize(bigStream.Get(), STGM_READ)
              == HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
    }

    // 3. Failing IStream::Stat() on Initialize and on GetThumbnail.
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        MemoryViewStream::Options opts;
        opts.statHr = E_FAIL;
        opts.statFailAfter = 0;
        ComPtr<IStream> badStat = makeMemoryStream(kBmp.data(), kBmp.size(), opts);
        CHECK(init->Initialize(badStat.Get(), STGM_READ) == E_FAIL);
    }
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        MemoryViewStream::Options opts;
        opts.statHr = E_FAIL;
        opts.statFailAfter = 1;
        ComPtr<IStream> lateBadStat = makeMemoryStream(kBmp.data(), kBmp.size(), opts);
        CHECK_HR(init->Initialize(lateBadStat.Get(), STGM_READ));
        HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
        WTS_ALPHATYPE alpha = WTSAT_RGB;
        CHECK(prov->GetThumbnail(64, &bitmap, &alpha) == E_FAIL);
        CHECK(bitmap == nullptr);
        CHECK(alpha == WTSAT_UNKNOWN);
    }

    // 4. Non-zero seek position rewind succeeds, and failing Seek() propagates.
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> stream = makeMemoryStream(kBmp.data(), kBmp.size());
        CHECK_HR(init->Initialize(stream.Get(), STGM_READ));
        LARGE_INTEGER zero{};
        CHECK_HR(stream->Seek(zero, STREAM_SEEK_END, nullptr));
        HBITMAP bitmap = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        CHECK_HR(prov->GetThumbnail(64, &bitmap, &alpha));
        CHECK(bitmap != nullptr);
        CHECK(alpha == WTSAT_RGB);
        DeleteObject(bitmap);
    }
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        MemoryViewStream::Options opts;
        opts.seekHr = E_FAIL;
        ComPtr<IStream> badSeek = makeMemoryStream(kBmp.data(), kBmp.size(), opts);
        CHECK_HR(init->Initialize(badSeek.Get(), STGM_READ));
        HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
        WTS_ALPHATYPE alpha = WTSAT_RGB;
        CHECK(prov->GetThumbnail(64, &bitmap, &alpha) == E_FAIL);
        CHECK(bitmap == nullptr);
        CHECK(alpha == WTSAT_UNKNOWN);
    }

    // 5. Malformed bytes and truncated 20-byte BMP.
    {
        static constexpr std::array<std::uint8_t, 16> kGarbage = {
            'N','O','T','A','N','I','M','A','G','E',0,1,2,3,4,5
        };
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> garbage = makeMemoryStream(kGarbage.data(), kGarbage.size());
        CHECK_HR(init->Initialize(garbage.Get(), STGM_READ));
        HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
        WTS_ALPHATYPE alpha = WTSAT_RGB;
        CHECK(FAILED(prov->GetThumbnail(64, &bitmap, &alpha)));
        CHECK(bitmap == nullptr);
        CHECK(alpha == WTSAT_UNKNOWN);
    }
    {
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> truncated = makeMemoryStream(kBmp.data(), 20);
        CHECK_HR(init->Initialize(truncated.Get(), STGM_READ));
        HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
        WTS_ALPHATYPE alpha = WTSAT_RGB;
        CHECK(FAILED(prov->GetThumbnail(64, &bitmap, &alpha)));
        CHECK(bitmap == nullptr);
        CHECK(alpha == WTSAT_UNKNOWN);
    }

    // 6. Oversized / invalid BMP dimensions (100001x1, 20000x20000, 0x1).
    {
        struct BadDims { std::uint32_t w; std::uint32_t h; };
        for (const BadDims dims : {BadDims{100001u, 1u}, BadDims{20000u, 20000u}, BadDims{0u, 1u}}) {
            std::uint64_t virtualSize = 0;
            const auto header = make1bppBmpHeader(dims.w, dims.h, virtualSize);
            MemoryViewStream::Options opts;
            opts.virtualSize = virtualSize;
            ComPtr<IInitializeWithStream> init;
            ComPtr<IThumbnailProvider> prov;
            CHECK(createProvider(factory, init, prov) == 0);
            ComPtr<IStream> stream = makeMemoryStream(header.data(), header.size(), opts);
            CHECK_HR(init->Initialize(stream.Get(), STGM_READ));
            HBITMAP bitmap = reinterpret_cast<HBITMAP>(1);
            WTS_ALPHATYPE alpha = WTSAT_RGB;
            CHECK(FAILED(prov->GetThumbnail(64, &bitmap, &alpha)));
            CHECK(bitmap == nullptr);
            CHECK(alpha == WTSAT_UNKNOWN);
        }
    }

    // 7. Aspect-preserving downscale (8x4 @ edge=4 -> 4x2; edge=2049 -> 8x4).
    {
        const auto bmp8x4 = make24bppBmp(8, 4);
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> stream = makeMemoryStream(bmp8x4.data(), bmp8x4.size());
        CHECK_HR(init->Initialize(stream.Get(), STGM_READ));

        HBITMAP bitmap = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        CHECK_HR(prov->GetThumbnail(4, &bitmap, &alpha));
        CHECK(bitmap != nullptr);
        CHECK(alpha == WTSAT_RGB);
        BITMAP info{};
        CHECK(GetObjectW(bitmap, sizeof(info), &info) == sizeof(info));
        CHECK(info.bmWidth == 4 && info.bmHeight == 2);
        DeleteObject(bitmap);

        bitmap = nullptr;
        alpha = WTSAT_UNKNOWN;
        CHECK_HR(prov->GetThumbnail(2049, &bitmap, &alpha));
        CHECK(bitmap != nullptr);
        CHECK(alpha == WTSAT_RGB);
        std::memset(&info, 0, sizeof(info));
        CHECK(GetObjectW(bitmap, sizeof(info), &info) == sizeof(info));
        CHECK(info.bmWidth == 8 && info.bmHeight == 4);
        DeleteObject(bitmap);
    }

    // 8. 32-bit BGRA BMP alpha detection: alpha=128 -> WTSAT_ARGB, alpha=255 -> WTSAT_RGB.
    {
        const auto semi = make32bppBgraBmp(128, 255);
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> stream = makeMemoryStream(semi.data(), semi.size());
        CHECK_HR(init->Initialize(stream.Get(), STGM_READ));
        HBITMAP bitmap = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        CHECK_HR(prov->GetThumbnail(64, &bitmap, &alpha));
        CHECK(bitmap != nullptr);
        CHECK(alpha == WTSAT_ARGB);
        DeleteObject(bitmap);
    }
    {
        const auto opaque = make32bppBgraBmp(255, 255);
        ComPtr<IInitializeWithStream> init;
        ComPtr<IThumbnailProvider> prov;
        CHECK(createProvider(factory, init, prov) == 0);
        ComPtr<IStream> stream = makeMemoryStream(opaque.data(), opaque.size());
        CHECK_HR(init->Initialize(stream.Get(), STGM_READ));
        HBITMAP bitmap = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        CHECK_HR(prov->GetThumbnail(64, &bitmap, &alpha));
        CHECK(bitmap != nullptr);
        CHECK(alpha == WTSAT_RGB);
        DeleteObject(bitmap);
    }

    return 0;
}

}  // namespace

int main() {
    CHECK_HR(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

    HMODULE module = LoadLibraryA(JANUS_THUMBNAIL_PROVIDER_FILE);
    CHECK(module != nullptr);
    const auto getClassObject = reinterpret_cast<GetClassObjectFn>(
        GetProcAddress(module, "DllGetClassObject"));
    const auto canUnloadNow = reinterpret_cast<CanUnloadNowFn>(
        GetProcAddress(module, "DllCanUnloadNow"));
    CHECK(getClassObject != nullptr && canUnloadNow != nullptr);
    CHECK(getClassObject(janus::shell::kThumbnailProviderClsid,
                         IID_IClassFactory, nullptr) == E_POINTER);

    CLSID unknown = janus::shell::kThumbnailProviderClsid;
    ++unknown.Data1;
    void* none = reinterpret_cast<void*>(1);
    CHECK(getClassObject(unknown, IID_IClassFactory, &none)
          == CLASS_E_CLASSNOTAVAILABLE);
    CHECK(none == nullptr);

    ComPtr<IClassFactory> factory;
    CHECK_HR(getClassObject(janus::shell::kThumbnailProviderClsid,
                            IID_PPV_ARGS(&factory)));
    CHECK(factory->LockServer(FALSE) == E_UNEXPECTED);
    CHECK_HR(factory->LockServer(TRUE));
    CHECK_HR(factory->LockServer(FALSE));
    void* aggregated = nullptr;
    CHECK(factory->CreateInstance(factory.Get(), IID_IUnknown, &aggregated)
          == CLASS_E_NOAGGREGATION);

    ComPtr<IInitializeWithStream> initializer;
    CHECK_HR(factory->CreateInstance(nullptr, IID_PPV_ARGS(&initializer)));
    ComPtr<IThumbnailProvider> provider;
    CHECK_HR(initializer.As(&provider));

    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, kBmp.size());
    CHECK(memory != nullptr);
    void* bytes = GlobalLock(memory);
    CHECK(bytes != nullptr);
    std::memcpy(bytes, kBmp.data(), kBmp.size());
    GlobalUnlock(memory);
    ComPtr<IStream> stream;
    CHECK_HR(CreateStreamOnHGlobal(memory, TRUE, &stream));

    CHECK(initializer->Initialize(stream.Get(), STGM_WRITE) == STG_E_ACCESSDENIED);
    CHECK_HR(initializer->Initialize(stream.Get(), STGM_READ));
    CHECK(initializer->Initialize(stream.Get(), STGM_READ)
          == HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED));

    HBITMAP bitmap = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    CHECK(provider->GetThumbnail(64, nullptr, &alpha) == E_POINTER);
    CHECK(provider->GetThumbnail(64, &bitmap, nullptr) == E_POINTER);
    CHECK(provider->GetThumbnail(0, &bitmap, &alpha) == E_INVALIDARG);
    CHECK_HR(provider->GetThumbnail(UINT_MAX, &bitmap, &alpha));
    CHECK(bitmap != nullptr);
    DeleteObject(bitmap);
    bitmap = nullptr;
    CHECK_HR(provider->GetThumbnail(64, &bitmap, &alpha));
    CHECK(bitmap != nullptr);
    CHECK(alpha == WTSAT_RGB);
    BITMAP info{};
    CHECK(GetObjectW(bitmap, sizeof(info), &info) == sizeof(info));
    CHECK(info.bmWidth == 2 && info.bmHeight == 1);
    DeleteObject(bitmap);

    CHECK(testComLifecycleAndErrorPaths(getClassObject, canUnloadNow, factory.Get()) == 0);
    CHECK(testStreamBoundariesAndDecode(factory.Get()) == 0);

    // Hold provider alive while dropping factory to verify DllCanUnloadNow() == S_FALSE.
    factory.Reset();
    CHECK(canUnloadNow() == S_FALSE);

    // The provider target has no link edge to the app runtime.  Lock this at
    // execution time as well: a future accidental dependency must not inject
    // JanusPic or Qt into the shell surrogate.
    for (const wchar_t* forbidden : {
             L"Qt6Core.dll", L"Qt6Cored.dll",
             L"Qt6Gui.dll", L"Qt6Guid.dll",
             L"Qt6Widgets.dll", L"Qt6Widgetsd.dll",
             L"janus-base.dll", L"janus-based.dll",
             L"janus-plugin-sdk.dll", L"janus-plugin-sdkd.dll",
             L"janus-core.dll", L"janus-cored.dll",
             L"janus-ui-kit.dll", L"janus-ui-kitd.dll",
             L"janus-ui.dll", L"janus-uid.dll"}) {
        CHECK(GetModuleHandleW(forbidden) == nullptr);
    }

    provider.Reset();
    initializer.Reset();
    stream.Reset();
    CHECK(canUnloadNow() == S_OK);
    CHECK(FreeLibrary(module));
    CoUninitialize();
    return 0;
}
