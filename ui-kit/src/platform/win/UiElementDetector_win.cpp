#include "UiElementDetector_win.h"

#include <windows.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <UIAutomation.h>
#include <wrl/client.h>

#include <QByteArray>
#include <QString>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace janus::uikit::platform {

namespace {

using Microsoft::WRL::ComPtr;

bool isWindowResponsive(HWND hwnd) noexcept {
    if (!hwnd || !IsWindow(hwnd))
        return false;
    if (IsHungAppWindow(hwnd))
        return false;
    DWORD_PTR dummy = 0;
    const LRESULT ok = SendMessageTimeoutW(
        hwnd, WM_NULL, 0, 0,
        SMTO_ABORTIFHUNG | SMTO_BLOCK,
        40, &dummy);
    return ok != 0;
}

bool getWindowExtendedRect(HWND hwnd, RECT& outRect) noexcept {
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &outRect, sizeof(outRect)))) {
        if (outRect.right > outRect.left && outRect.bottom > outRect.top)
            return true;
    }
    return GetWindowRect(hwnd, &outRect) != FALSE
        && outRect.right > outRect.left
        && outRect.bottom > outRect.top;
}

std::string hwndTitleUtf8(HWND hwnd) {
    wchar_t buf[256] = {};
    const int len = GetWindowTextW(hwnd, buf, 256);
    if (len <= 0)
        return {};
    const QByteArray utf8 = QString::fromWCharArray(buf, len).toUtf8();
    return std::string(utf8.constData(), static_cast<size_t>(utf8.size()));
}

bool tryMsaaHitTest(HWND hwnd, POINT pt, RECT& outRect) noexcept {
    ComPtr<IAccessible> root;
    if (FAILED(AccessibleObjectFromWindow(hwnd, OBJID_WINDOW, IID_PPV_ARGS(&root))) || !root)
        return false;

    ComPtr<IAccessible> current = root;
    RECT bestRect{};
    bool haveBest = false;

    for (int depth = 0; depth < 10 && current; ++depth) {
        VARIANT varChild{};
        VariantInit(&varChild);
        const HRESULT hr = current->accHitTest(pt.x, pt.y, &varChild);
        if (FAILED(hr) || varChild.vt == VT_EMPTY) {
            VariantClear(&varChild);
            break;
        }

        if (varChild.vt == VT_I4) {
            long x = 0, y = 0, w = 0, h = 0;
            if (SUCCEEDED(current->accLocation(&x, &y, &w, &h, varChild)) && w > 2 && h > 2) {
                const RECT r{x, y, x + w, y + h};
                if (PtInRect(&r, pt)) {
                    bestRect = r;
                    haveBest = true;
                }
            }
            VariantClear(&varChild);
            break;
        }

        if (varChild.vt == VT_DISPATCH && varChild.pdispVal) {
            ComPtr<IAccessible> childAcc;
            const HRESULT qi = varChild.pdispVal->QueryInterface(IID_PPV_ARGS(&childAcc));
            VariantClear(&varChild);
            if (FAILED(qi) || !childAcc || childAcc.Get() == current.Get())
                break;

            VARIANT selfVar{};
            selfVar.vt = VT_I4;
            selfVar.lVal = CHILDID_SELF;
            VARIANT stateVar{};
            VariantInit(&stateVar);
            bool invisible = false;
            if (SUCCEEDED(childAcc->get_accState(selfVar, &stateVar)) && stateVar.vt == VT_I4) {
                invisible = (stateVar.lVal & STATE_SYSTEM_INVISIBLE) != 0;
            }
            VariantClear(&stateVar);
            if (invisible)
                break;

            long x = 0, y = 0, w = 0, h = 0;
            if (SUCCEEDED(childAcc->accLocation(&x, &y, &w, &h, selfVar)) && w > 2 && h > 2) {
                const RECT r{x, y, x + w, y + h};
                if (PtInRect(&r, pt)) {
                    bestRect = r;
                    haveBest = true;
                }
            }
            current = childAcc;
            continue;
        }
        VariantClear(&varChild);
        break;
    }

    if (haveBest)
        outRect = bestRect;
    return haveBest;
}

}  // namespace

std::string UiElementDetectorWin::queryWindowProcessName(uintptr_t hwndHandle) {
    const HWND hwnd = reinterpret_cast<HWND>(hwndHandle);
    if (!hwnd)
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0)
        return {};

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
        return {};
    wchar_t pathBuf[MAX_PATH * 2] = {};
    DWORD cap = ARRAYSIZE(pathBuf);
    std::string result;
    if (QueryFullProcessImageNameW(proc, 0, pathBuf, &cap) && cap > 0) {
        const QString full = QString::fromWCharArray(pathBuf, static_cast<int>(cap));
        const int slash = std::max(full.lastIndexOf(QLatin1Char('\\')),
                                   full.lastIndexOf(QLatin1Char('/')));
        const QString base = (slash >= 0) ? full.mid(slash + 1) : full;
        const QByteArray utf8 = base.toUtf8();
        result.assign(utf8.constData(), static_cast<size_t>(utf8.size()));
    }
    CloseHandle(proc);
    return result;
}

struct UiElementDetectorWin::Impl {
    std::mutex mutex;
    std::condition_variable reqCv;
    std::condition_variable doneCv;
    std::thread worker;
    bool stopping = false;

    uint64_t reqSeq = 0;
    uint64_t doneSeq = 0;
    POINT reqPt{0, 0};
    uintptr_t reqExclude = 0;

    bool lastValid = false;
    NativeElementRectWin lastResult;
    std::unordered_map<uintptr_t, uint64_t> hungBlacklistUntilMs;

    Impl() {
        worker = std::thread([this] { workerLoop(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            reqCv.notify_all();
        }
        if (worker.joinable())
            worker.join();
    }

    void workerLoop() {
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninitCom = SUCCEEDED(comHr);

        ComPtr<IUIAutomation> uia;
        CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia));

        uint64_t seenSeq = 0;
        for (;;) {
            POINT pt{};
            uintptr_t excludeHwnd = 0;
            uint64_t mySeq = 0;
            {
                std::unique_lock<std::mutex> lock(mutex);
                reqCv.wait(lock, [&] { return stopping || reqSeq != seenSeq; });
                if (stopping)
                    break;
                seenSeq = reqSeq;
                mySeq = seenSeq;
                pt = reqPt;
                excludeHwnd = reqExclude;
            }

            NativeElementRectWin resolved{};
            const bool ok = probePoint(uia.Get(), pt, excludeHwnd, resolved);

            {
                std::lock_guard<std::mutex> lock(mutex);
                if (mySeq == reqSeq) {
                    lastValid = ok;
                    lastResult = std::move(resolved);
                }
                doneSeq = mySeq;
                doneCv.notify_all();
            }
        }

        uia.Reset();
        if (uninitCom)
            CoUninitialize();
    }

    bool probePoint(IUIAutomation* uia,
                    POINT pt,
                    uintptr_t excludeHwnd,
                    NativeElementRectWin& out) {
        HWND hwnd = WindowFromPoint(pt);
        if (!hwnd)
            return false;
        HWND rootHwnd = GetAncestor(hwnd, GA_ROOT);
        if (!rootHwnd)
            rootHwnd = hwnd;

        DWORD pid = 0;
        GetWindowThreadProcessId(rootHwnd, &pid);
        if (pid == GetCurrentProcessId()
            || reinterpret_cast<uintptr_t>(rootHwnd) == excludeHwnd
            || !IsWindowVisible(rootHwnd)
            || IsIconic(rootHwnd)) {
            return false;
        }

        const uint64_t nowMs = GetTickCount64();
        const uintptr_t rootKey = reinterpret_cast<uintptr_t>(rootHwnd);
        const auto blIt = hungBlacklistUntilMs.find(rootKey);
        if (blIt != hungBlacklistUntilMs.end() && nowMs < blIt->second)
            return false;

        if (!isWindowResponsive(rootHwnd)) {
            hungBlacklistUntilMs[rootKey] = nowMs + 2000ULL;
            return false;
        }

        RECT winRect{};
        if (!getWindowExtendedRect(rootHwnd, winRect))
            return false;

        RECT subRect{};
        bool haveSub = false;

        if (uia) {
            ComPtr<IUIAutomationElement> elem;
            if (SUCCEEDED(uia->ElementFromPoint(pt, &elem)) && elem) {
                RECT r{};
                if (SUCCEEDED(elem->get_CurrentBoundingRectangle(&r))
                    && r.right - r.left >= 4 && r.bottom - r.top >= 4
                    && PtInRect(&r, pt)) {
                    const RECT clipped{
                        std::max(r.left, winRect.left),
                        std::max(r.top, winRect.top),
                        std::min(r.right, winRect.right),
                        std::min(r.bottom, winRect.bottom),
                    };
                    if (clipped.right - clipped.left >= 4 && clipped.bottom - clipped.top >= 4) {
                        subRect = clipped;
                        haveSub = true;
                    }
                }
            }
        }

        // Fall back to MSAA accHitTest when UIA returned the entire top-level window or failed.
        const auto sameAsWin = [&](const RECT& r) {
            return std::abs(r.left - winRect.left) <= 2
                && std::abs(r.top - winRect.top) <= 2
                && std::abs(r.right - winRect.right) <= 2
                && std::abs(r.bottom - winRect.bottom) <= 2;
        };
        if (!haveSub || sameAsWin(subRect)) {
            RECT msaaRect{};
            if (tryMsaaHitTest(hwnd, pt, msaaRect)) {
                const RECT clipped{
                    std::max(msaaRect.left, winRect.left),
                    std::max(msaaRect.top, winRect.top),
                    std::min(msaaRect.right, winRect.right),
                    std::min(msaaRect.bottom, winRect.bottom),
                };
                if (clipped.right - clipped.left >= 4 && clipped.bottom - clipped.top >= 4
                    && !sameAsWin(clipped)) {
                    subRect = clipped;
                    haveSub = true;
                }
            }
        }

        const RECT chosen = (haveSub && !sameAsWin(subRect)) ? subRect : winRect;
        out.left = chosen.left;
        out.top = chosen.top;
        out.right = chosen.right;
        out.bottom = chosen.bottom;
        out.hwnd = rootKey;
        out.title = hwndTitleUtf8(rootHwnd);
        out.ownerApp = UiElementDetectorWin::queryWindowProcessName(rootKey);
        out.isSubElement = (haveSub && !sameAsWin(subRect));
        return true;
    }
};

UiElementDetectorWin::UiElementDetectorWin()
    : m_impl(std::make_unique<Impl>()) {}

UiElementDetectorWin::~UiElementDetectorWin() = default;

bool UiElementDetectorWin::queryElementAtPhysicalPoint(int32_t physX,
                                                       int32_t physY,
                                                       uintptr_t excludeHwnd,
                                                       int timeoutMs,
                                                       NativeElementRectWin& outElement) {
    std::unique_lock<std::mutex> lock(m_impl->mutex);
    const uint64_t targetSeq = ++m_impl->reqSeq;
    m_impl->reqPt = POINT{physX, physY};
    m_impl->reqExclude = excludeHwnd;
    m_impl->reqCv.notify_one();

    const int clampedWait = std::clamp(timeoutMs, 1, 60);
    const bool finished = m_impl->doneCv.wait_for(
        lock, std::chrono::milliseconds(clampedWait),
        [&] { return m_impl->doneSeq >= targetSeq; });
    if (!finished || !m_impl->lastValid)
        return false;

    outElement = m_impl->lastResult;
    return true;
}

}  // namespace janus::uikit::platform
