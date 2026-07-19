// F27 design probe: IShellItemImageFactory::GetImage on an MTA worker thread
// (the exact threading model our thumbnail pool will use). Not part of build.
// cl /nologo /utf-8 /EHsc /O2 probe-shellthumb.cpp /link shell32.lib ole32.lib gdi32.lib propsys.lib
#include <windows.h>
#include <shobjidl_core.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <cstdio>
#include <thread>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "propsys.lib")

using Microsoft::WRL::ComPtr;

int wmain(int argc, wchar_t** argv) {
    const wchar_t* path = argc > 1 ? argv[1] : L"tiny.mp4";
    wchar_t full[MAX_PATH];
    GetFullPathNameW(path, MAX_PATH, full, nullptr);
    int rc = 1;
    std::thread worker([&]() {   // simulate QThreadPool worker
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::printf("CoInitializeEx(MTA) hr=0x%08lx\n", hr);
        {
            ComPtr<IShellItemImageFactory> factory;
            hr = SHCreateItemFromParsingName(full, nullptr,
                                             IID_PPV_ARGS(&factory));
            std::printf("SHCreateItemFromParsingName hr=0x%08lx\n", hr);
            if (SUCCEEDED(hr)) {
                HBITMAP bmp = nullptr;
                SIZE sz{256, 256};
                hr = factory->GetImage(sz,
                                       SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK,
                                       &bmp);
                std::printf("GetImage hr=0x%08lx bmp=%p\n", hr, (void*)bmp);
                if (SUCCEEDED(hr) && bmp) {
                    BITMAP info{};
                    GetObjectW(bmp, sizeof(info), &info);
                    std::printf("bitmap %ldx%ld bpp=%d\n", info.bmWidth,
                                info.bmHeight, info.bmBitsPixel);
                    DeleteObject(bmp);
                    rc = 0;
                }
            }
            ComPtr<IPropertyStore> store;
            hr = SHGetPropertyStoreFromParsingName(full, nullptr, GPS_DEFAULT,
                                                   IID_PPV_ARGS(&store));
            std::printf("SHGetPropertyStore hr=0x%08lx\n", hr);
            if (SUCCEEDED(hr)) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(store->GetValue(PKEY_Media_Duration, &v))) {
                    ULONGLONG d = 0;
                    PropVariantToUInt64(v, &d);
                    std::printf("duration=%llu (100ns) = %llu ms\n", d,
                                d / 10000);
                }
                PropVariantClear(&v);
                PROPVARIANT w, h;
                PropVariantInit(&w); PropVariantInit(&h);
                store->GetValue(PKEY_Video_FrameWidth, &w);
                store->GetValue(PKEY_Video_FrameHeight, &h);
                UINT ww = 0, hh = 0;
                PropVariantToUInt32(w, &ww);
                PropVariantToUInt32(h, &hh);
                std::printf("dimensions=%ux%u\n", ww, hh);
                PropVariantClear(&w); PropVariantClear(&h);
            }
        }
        CoUninitialize();
    });
    worker.join();
    std::printf(rc == 0 ? "PROBE OK\n" : "PROBE FAILED\n");
    return rc;
}
