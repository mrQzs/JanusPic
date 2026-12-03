#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <roapi.h>

namespace janus::base {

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

}  // namespace janus::base
#endif
