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
#include <memory>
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
        30, &dummy);
    return ok != 0;
}

bool isAccessibilityResponsive(HWND hwnd) noexcept {
    if (!hwnd || !IsWindow(hwnd) || IsHungAppWindow(hwnd))
        return false;
    DWORD_PTR accRes = 0;
    SetLastError(ERROR_SUCCESS);
    const LRESULT ok = SendMessageTimeoutW(
        hwnd, WM_GETOBJECT, 0, static_cast<LPARAM>(OBJID_CLIENT),
        SMTO_ABORTIFHUNG | SMTO_BLOCK,
        30, &accRes);
    if (ok == 0) {
        const DWORD err = GetLastError();
        if (err == ERROR_TIMEOUT || IsHungAppWindow(hwnd))
            return false;
        return true;
    }
    if (static_cast<LONG_PTR>(accRes) > 0) {
        ComPtr<IAccessible> releaseToken;
        (void)ObjectFromLresult(accRes, IID_IAccessible, 0,
                                reinterpret_cast<void**>(releaseToken.GetAddressOf()));
    }
    return true;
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

bool isCloakedWindow(HWND hwnd) noexcept {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))
        && cloaked != 0;
}

HWND findForeignTopLevelWindowAtPoint(POINT pt, uintptr_t excludeHwnd) noexcept {
    struct SearchCtx {
        POINT pt;
        HWND exclude = nullptr;
        DWORD selfPid = 0;
        HWND found = nullptr;
    } ctx{pt, reinterpret_cast<HWND>(excludeHwnd), GetCurrentProcessId(), nullptr};

    EnumWindows(
        [](HWND hwnd, LPARAM lparam) -> BOOL {
            auto* c = reinterpret_cast<SearchCtx*>(lparam);
            if (hwnd == c->exclude || !IsWindowVisible(hwnd) || IsIconic(hwnd))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == c->selfPid || isCloakedWindow(hwnd))
                return TRUE;
            RECT r{};
            if (!getWindowExtendedRect(hwnd, r) || !PtInRect(&r, c->pt))
                return TRUE;
            c->found = hwnd;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

HWND descendChildWindowAtPoint(HWND rootHwnd, POINT screenPt) noexcept {
    HWND cur = rootHwnd;
    for (int depth = 0; depth < 16 && cur; ++depth) {
        POINT clientPt = screenPt;
        if (!ScreenToClient(cur, &clientPt))
            break;
        HWND child = ChildWindowFromPointEx(
            cur, clientPt, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!child || child == cur)
            break;
        cur = child;
    }
    return cur ? cur : rootHwnd;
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
    struct SharedWorkerState {
        std::mutex mutex;
        std::condition_variable reqCv;
        std::condition_variable doneCv;
        bool stopping = false;
        bool exited   = false;

        uint64_t reqSeq = 0;
        uint64_t doneSeq = 0;
        POINT reqPt{0, 0};
        uintptr_t reqExclude = 0;
        uintptr_t inFlightRootHwnd = 0;

        bool lastValid = false;
        NativeElementRectWin lastResult;
        std::unordered_map<uintptr_t, uint64_t> hungBlacklistUntilMs;
    };

    std::shared_ptr<SharedWorkerState> state = std::make_shared<SharedWorkerState>();
    std::thread worker;

    Impl() {
        auto shared = state;
        worker = std::thread([shared] { workerLoop(shared); });
    }

    ~Impl() {
        bool exitedCleanly = false;
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            state->stopping = true;
            state->reqCv.notify_all();
            exitedCleanly = state->doneCv.wait_for(
                lock, std::chrono::milliseconds(45),
                [&] { return state->exited; });
        }
        if (worker.joinable()) {
            if (exitedCleanly)
                worker.join();
            else
                worker.detach();
        }
    }

    static void workerLoop(const std::shared_ptr<SharedWorkerState>& st) {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninitCom = SUCCEEDED(comHr);

        ComPtr<IUIAutomation> uia;
        bool uiaAttempted = false;
        const auto ensureUia = [&]() -> IUIAutomation* {
            if (!uiaAttempted) {
                uiaAttempted = true;
                if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia)))
                    || SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia)))) {
                    ComPtr<IUIAutomation2> uia2;
                    if (SUCCEEDED(uia.As(&uia2)) && uia2) {
                        (void)uia2->put_ConnectionTimeout(35);
                        (void)uia2->put_TransactionTimeout(40);
                    }
                }
            }
            return uia.Get();
        };

        uint64_t seenSeq = 0;
        for (;;) {
            POINT pt{};
            uintptr_t excludeHwnd = 0;
            uint64_t mySeq = 0;
            {
                std::unique_lock<std::mutex> lock(st->mutex);
                st->reqCv.wait(lock, [&] { return st->stopping || st->reqSeq != seenSeq; });
                if (st->stopping)
                    break;
                seenSeq = st->reqSeq;
                mySeq = seenSeq;
                pt = st->reqPt;
                excludeHwnd = st->reqExclude;
            }

            NativeElementRectWin resolved{};
            const bool ok = probePoint(st, ensureUia, pt, excludeHwnd, resolved);

            {
                std::lock_guard<std::mutex> lock(st->mutex);
                st->inFlightRootHwnd = 0;
                if (mySeq == st->reqSeq) {
                    st->lastValid = ok;
                    st->lastResult = std::move(resolved);
                }
                st->doneSeq = mySeq;
                st->doneCv.notify_all();
                if (st->stopping)
                    break;
            }
        }

        uia.Reset();
        if (uninitCom)
            CoUninitialize();

        {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->exited = true;
            st->doneCv.notify_all();
        }
    }

    template <typename EnsureUiaFn>
    static bool probePoint(const std::shared_ptr<SharedWorkerState>& st,
                           EnsureUiaFn&& ensureUia,
                           POINT pt,
                           uintptr_t excludeHwnd,
                           NativeElementRectWin& out) {
        const DWORD selfPid = GetCurrentProcessId();
        HWND hwnd = WindowFromPoint(pt);
        HWND rootHwnd = hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
        if (!rootHwnd)
            rootHwnd = hwnd;

        DWORD pid = 0;
        if (rootHwnd)
            GetWindowThreadProcessId(rootHwnd, &pid);

        bool obscuredByOwnWindow = false;
        if (!rootHwnd
            || pid == selfPid
            || reinterpret_cast<uintptr_t>(rootHwnd) == excludeHwnd
            || !IsWindowVisible(rootHwnd)
            || IsIconic(rootHwnd)
            || isCloakedWindow(rootHwnd)) {
            obscuredByOwnWindow = true;
            rootHwnd = findForeignTopLevelWindowAtPoint(pt, excludeHwnd);
            if (!rootHwnd)
                return false;
            hwnd = rootHwnd;
        }

        const uint64_t nowMs = GetTickCount64();
        const uintptr_t rootKey = reinterpret_cast<uintptr_t>(rootHwnd);
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            const auto blIt = st->hungBlacklistUntilMs.find(rootKey);
            if (blIt != st->hungBlacklistUntilMs.end() && nowMs < blIt->second)
                return false;
            st->inFlightRootHwnd = rootKey;
        }

        if (!isWindowResponsive(rootHwnd)) {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->hungBlacklistUntilMs[rootKey] = GetTickCount64() + 2000ULL;
            return false;
        }

        if (obscuredByOwnWindow)
            hwnd = descendChildWindowAtPoint(rootHwnd, pt);

        RECT winRect{};
        if (!getWindowExtendedRect(rootHwnd, winRect))
            return false;

        // Guard specifically against targets that answer WM_NULL yet deadlock inside WM_GETOBJECT.
        const bool accOk = isAccessibilityResponsive(rootHwnd)
            && (hwnd == rootHwnd || isAccessibilityResponsive(hwnd));
        if (!accOk) {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->hungBlacklistUntilMs[rootKey] = GetTickCount64() + 2000ULL;
            out.left = winRect.left;
            out.top = winRect.top;
            out.right = winRect.right;
            out.bottom = winRect.bottom;
            out.hwnd = rootKey;
            out.title = hwndTitleUtf8(rootHwnd);
            out.ownerApp = UiElementDetectorWin::queryWindowProcessName(rootKey);
            out.isSubElement = false;
            return true;
        }

        RECT subRect{};
        bool haveSub = false;

        if (!obscuredByOwnWindow) {
            if (IUIAutomation* uia = ensureUia()) {
                ComPtr<IUIAutomationElement> elem;
                if (SUCCEEDED(uia->ElementFromPoint(pt, &elem)) && elem) {
                    int elemPid = 0;
                    const bool foreignElem = FAILED(elem->get_CurrentProcessId(&elemPid))
                        || static_cast<DWORD>(elemPid) != selfPid;
                    RECT r{};
                    if (foreignElem
                        && SUCCEEDED(elem->get_CurrentBoundingRectangle(&r))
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
        }

        // Fall back to MSAA accHitTest (works even when our topmost capture overlay covers pt)
        // or distinct child HWND bounds when UIA returned the entire top-level window or was obscured.
        const auto sameAsWin = [&](const RECT& r) {
            return std::abs(r.left - winRect.left) <= 2
                && std::abs(r.top - winRect.top) <= 2
                && std::abs(r.right - winRect.right) <= 2
                && std::abs(r.bottom - winRect.bottom) <= 2;
        };
        if (!haveSub || sameAsWin(subRect)) {
            RECT msaaRect{};
            if (tryMsaaHitTest(hwnd, pt, msaaRect)
                || (hwnd != rootHwnd && tryMsaaHitTest(rootHwnd, pt, msaaRect))) {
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
            } else if (hwnd != rootHwnd) {
                RECT childRect{};
                if (GetWindowRect(hwnd, &childRect) && PtInRect(&childRect, pt)) {
                    const RECT clipped{
                        std::max(childRect.left, winRect.left),
                        std::max(childRect.top, winRect.top),
                        std::min(childRect.right, winRect.right),
                        std::min(childRect.bottom, winRect.bottom),
                    };
                    if (clipped.right - clipped.left >= 4 && clipped.bottom - clipped.top >= 4
                        && !sameAsWin(clipped)) {
                        subRect = clipped;
                        haveSub = true;
                    }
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
    auto& st = *m_impl->state;
    std::unique_lock<std::mutex> lock(st.mutex);
    const uint64_t targetSeq = ++st.reqSeq;
    st.reqPt = POINT{physX, physY};
    st.reqExclude = excludeHwnd;
    st.reqCv.notify_one();

    const int clampedWait = std::clamp(timeoutMs, 1, 60);
    const bool finished = st.doneCv.wait_for(
        lock, std::chrono::milliseconds(clampedWait),
        [&] { return st.doneSeq >= targetSeq; });
    if (!finished) {
        if (st.inFlightRootHwnd != 0)
            st.hungBlacklistUntilMs[st.inFlightRootHwnd] = GetTickCount64() + 2000ULL;
        return false;
    }
    if (!st.lastValid)
        return false;

    outElement = st.lastResult;
    return true;
}

}  // namespace janus::uikit::platform
