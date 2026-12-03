#include "janus/base/Win32ComScope.h"

#ifdef Q_OS_WIN
#include <objbase.h>
#include <qt_windows.h>

#include <array>

namespace janus::base {

ComApartmentScope::ComApartmentScope(ComApartmentModel model) noexcept
    : m_hr(static_cast<long>(::CoInitializeEx(
          nullptr,
          model == ComApartmentModel::Mta ? COINIT_MULTITHREADED
                                          : COINIT_APARTMENTTHREADED))) {}

ComApartmentScope::~ComApartmentScope() {
    if (m_hr == S_OK || m_hr == S_FALSE) {
        ::CoUninitialize();
    }
}

bool ComApartmentScope::usable() const noexcept {
    return m_hr == S_OK || m_hr == S_FALSE || m_hr == RPC_E_CHANGED_MODE;
}

QString hresultCode(long hr, bool uppercase) {
    QString hex = QStringLiteral("0x%1")
                      .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
    return uppercase ? QStringLiteral("0x") + hex.mid(2).toUpper() : hex;
}

QString hresultMessage(long hr) {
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

}  // namespace janus::base
#endif
