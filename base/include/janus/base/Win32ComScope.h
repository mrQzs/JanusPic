#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>
#include <QtGlobal>

namespace janus::base {

#ifdef Q_OS_WIN

enum class ComApartmentModel { Sta, Mta };

class JANUS_BASE_API ComApartmentScope final {
public:
    explicit ComApartmentScope(ComApartmentModel model = ComApartmentModel::Sta) noexcept;
    ~ComApartmentScope();

    ComApartmentScope(const ComApartmentScope&) = delete;
    ComApartmentScope& operator=(const ComApartmentScope&) = delete;
    ComApartmentScope(ComApartmentScope&&) = delete;
    ComApartmentScope& operator=(ComApartmentScope&&) = delete;

    long result() const noexcept { return m_hr; }
    bool usable() const noexcept;
    explicit operator bool() const noexcept { return usable(); }

private:
    long m_hr = 0;
};

JANUS_BASE_API QString hresultCode(long hr, bool uppercase = false);
JANUS_BASE_API QString hresultMessage(long hr);

#endif  // Q_OS_WIN

}  // namespace janus::base
