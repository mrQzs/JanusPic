#pragma once

#include <QImage>
#include <QWidget>

#include <cstring>

#ifdef Q_OS_WIN
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  ifndef PW_CLIENTONLY
#    define PW_CLIENTONLY 0x00000001u
#  endif
#  ifndef PW_RENDERFULLCONTENT
#    define PW_RENDERFULLCONTENT 0x00000002u
#  endif
#endif

namespace janus::test {

// Capture the OS-composited client area of a visible top-level window
// (including DXGI swapchains + child QWidget overlays) without relying on
// GetDC(0) BitBlt, which fails on non-input Windows desktops.
inline QImage captureNativeWindowClient(QWidget& window) {
#ifdef Q_OS_WIN
    if (!window.isVisible()) return {};
    HWND hwnd = reinterpret_cast<HWND>(window.winId());
    if (!hwnd) return {};

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return {};
    const int pw = rc.right - rc.left;
    const int ph = rc.bottom - rc.top;
    if (pw <= 0 || ph <= 0) return {};

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) return {};
    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return {};
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = pw;
    bmi.bmiHeader.biHeight = -ph;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return {};
    }

    HGDIOBJ prevObj = SelectObject(memDc, dib);
    const BOOL ok = PrintWindow(hwnd, memDc, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    GdiFlush();

    QImage out;
    if (ok && bits) {
        out = QImage(pw, ph, QImage::Format_RGB32);
        if (!out.isNull()) {
            std::memcpy(out.bits(), bits, size_t(pw) * size_t(ph) * 4);
            out.setDevicePixelRatio(window.devicePixelRatioF());
        }
    }

    if (prevObj) SelectObject(memDc, prevObj);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return out;
#else
    return window.grab().toImage();
#endif
}

}  // namespace janus::test
