#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>
#include <QtGlobal>

namespace janus::base {

struct BinarySizeFormatOptions {
    int kbDecimals = 1;
    int mbDecimals = 1;
    int gbDecimals = 2;
    bool minUnitKb = false;
    bool clampMinOneKb = false;
    bool minUnitMb = false;
    bool emptyOnNegative = false;
    bool emptyOnNonPositive = false;
    QString negativeText;
    bool capAtMegabytes = false;
    bool compactOver100Mb = false;
    bool useLocale = false;
};

JANUS_BASE_API QString formatBinaryDataSize(qint64 bytes, const BinarySizeFormatOptions& opts = {});
JANUS_BASE_API QString humanReadableBytes(qint64 bytes, const BinarySizeFormatOptions& opts = {});

JANUS_BASE_API qint64 ceilMegabytes(qint64 bytes) noexcept;
JANUS_BASE_API QString ceilMegabytesText(qint64 bytes);
JANUS_BASE_API QString formatMegabytes(qint64 bytes, int decimals = 1, bool useLocale = true);
JANUS_BASE_API QString formatGigabytes(qint64 bytes, int decimals = 0, bool useLocale = true);

}  // namespace janus::base
