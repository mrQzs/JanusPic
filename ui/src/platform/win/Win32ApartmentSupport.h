#pragma once

#include <QString>
#include <QtGlobal>

#ifdef Q_OS_WIN
#include <objbase.h>
#include <qt_windows.h>
#include <roapi.h>

#include <array>

namespace janus::ui::win32 {

enum class ComApartmentModel { Sta, Mta };

class ComApartmentScope final {
public:
    explicit ComApartmentScope(ComApartmentModel model = ComApartmentModel::Sta) noexcept
        : m_hr(static_cast<long>(::CoInitializeEx(
              nullptr,
              model == ComApartmentModel::Mta ? COINIT_MULTITHREADED
                                              : COINIT_APARTMENTTHREADED))) {}

    ~ComApartmentScope() {
        if (m_hr == S_OK || m_hr == S_FALSE) {
            ::CoUninitialize();
        }
    }

    ComApartmentScope(const ComApartmentScope&) = delete;
    ComApartmentScope& operator=(const ComApartmentScope&) = delete;
    ComApartmentScope(ComApartmentScope&&) = delete;
    ComApartmentScope& operator=(ComApartmentScope&&) = delete;

    long result() const noexcept { return m_hr; }
    bool usable() const noexcept {
        return m_hr == S_OK || m_hr == S_FALSE || m_hr == RPC_E_CHANGED_MODE;
    }
    explicit operator bool() const noexcept { return usable(); }

private:
    long m_hr = 0;
};

enum class WinRtApartmentModel { Sta, Mta };

class WinRtApartmentScope final {
public:
    explicit WinRtApartmentScope(WinRtApartmentModel model = WinRtApartmentModel::Mta) noexcept
        : m_hr(static_cast<long>(::RoInitialize(
              model == WinRtApartmentModel::Mta ? RO_INIT_MULTITHREADED
                                                : RO_INIT_SINGLETHREADED))) {}

    ~WinRtApartmentScope() {
        if (m_hr == S_OK || m_hr == S_FALSE) {
            ::RoUninitialize();
        }
    }

    WinRtApartmentScope(const WinRtApartmentScope&) = delete;
    WinRtApartmentScope& operator=(const WinRtApartmentScope&) = delete;
    WinRtApartmentScope(WinRtApartmentScope&&) = delete;
    WinRtApartmentScope& operator=(WinRtApartmentScope&&) = delete;

    long result() const noexcept { return m_hr; }
    bool usable() const noexcept {
        return m_hr == S_OK || m_hr == S_FALSE || m_hr == RPC_E_CHANGED_MODE;
    }
    explicit operator bool() const noexcept { return usable(); }

private:
    long m_hr = E_UNEXPECTED;
};

inline QString hresultCode(long hr, bool uppercase = false) {
    const QString hex = QStringLiteral("0x%1")
                            .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
    return uppercase ? QStringLiteral("0x") + hex.mid(2).toUpper() : hex;
}

inline QString hresultMessage(long hr) {
    std::array<wchar_t, 512> buffer{};
    DWORD messageId = static_cast<DWORD>(hr);
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        messageId = HRESULT_CODE(hr);
    }
    const DWORD length = ::FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        messageId,
        0,
        buffer.data(),
        static_cast<DWORD>(buffer.size()),
        nullptr);
    return length == 0
        ? QString()
        : QString::fromWCharArray(buffer.data(), static_cast<int>(length)).trimmed();
}

}  // namespace janus::ui::win32
#endif  // Q_OS_WIN
