#include <windows.h>
#include <objidl.h>
#include <shobjidl_core.h>
#include <thumbcache.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>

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
    // The provider target has no link edge to the app runtime.  Lock this at
    // execution time as well: a future accidental dependency must not inject
    // JanusPic or Qt into the shell surrogate.
    CHECK(GetModuleHandleW(L"Qt6Core.dll") == nullptr);
    CHECK(GetModuleHandleW(L"janus-base.dll") == nullptr);
    CHECK(GetModuleHandleW(L"janus-core.dll") == nullptr);
    CHECK(GetModuleHandleW(L"janus-ui.dll") == nullptr);

    provider.Reset();
    initializer.Reset();
    stream.Reset();
    factory.Reset();
    CHECK(canUnloadNow() == S_OK);
    CHECK(FreeLibrary(module));
    CoUninitialize();
    return 0;
}
