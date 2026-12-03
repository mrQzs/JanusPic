#include "janus/base/ByteSizeFormat.h"

#include <QLocale>

#include <algorithm>
#include <limits>

namespace janus::base {
namespace {

constexpr qint64 kKib = 1024;
constexpr qint64 kMib = 1024LL * 1024;
constexpr qint64 kGib = 1024LL * 1024 * 1024;

QString formatReal(double value, int decimals, bool useLocale) {
    return useLocale ? QLocale().toString(value, 'f', decimals)
                     : QString::number(value, 'f', decimals);
}

QString formatInt(qint64 value, bool useLocale) {
    return useLocale ? QLocale().toString(value) : QString::number(value);
}

}  // namespace

QString formatBinaryDataSize(qint64 bytes, const BinarySizeFormatOptions& opts) {
    if (opts.emptyOnNonPositive && bytes <= 0) return {};
    if (bytes < 0) {
        if (!opts.negativeText.isEmpty()) return opts.negativeText;
        if (opts.emptyOnNegative) return {};
    }

    if (opts.compactOver100Mb) {
        const double mb = double(bytes) / double(kMib);
        if (mb >= 100.0) {
            return formatInt(qRound64(mb), opts.useLocale) + QStringLiteral(" MB");
        }
        if (mb >= 0.1) {
            return formatReal(mb, opts.mbDecimals, opts.useLocale) + QStringLiteral(" MB");
        }
        return formatReal(double(bytes) / double(kKib), 0, opts.useLocale) + QStringLiteral(" KB");
    }

    if (opts.minUnitMb) {
        if (!opts.capAtMegabytes && bytes >= kGib) {
            return formatReal(double(bytes) / double(kGib), opts.gbDecimals, opts.useLocale)
                + QStringLiteral(" GB");
        }
        return formatInt(qRound64(double(bytes) / double(kMib)), opts.useLocale)
            + QStringLiteral(" MB");
    }

    if (opts.minUnitKb) {
        if (bytes < kMib) {
            if (opts.clampMinOneKb) {
                return formatInt(std::max<qint64>(1, bytes / kKib), opts.useLocale)
                    + QStringLiteral(" KB");
            }
            return formatReal(double(bytes) / double(kKib), 0, opts.useLocale)
                + QStringLiteral(" KB");
        }
        if (opts.capAtMegabytes || bytes < kGib) {
            return formatReal(double(bytes) / double(kMib), opts.mbDecimals, opts.useLocale)
                + QStringLiteral(" MB");
        }
        return formatReal(double(bytes) / double(kGib), opts.gbDecimals, opts.useLocale)
            + QStringLiteral(" GB");
    }

    if (bytes < kKib) {
        return formatInt(bytes, opts.useLocale) + QStringLiteral(" B");
    }
    if (bytes < kMib) {
        return formatReal(double(bytes) / double(kKib), opts.kbDecimals, opts.useLocale)
            + QStringLiteral(" KB");
    }
    if (opts.capAtMegabytes || bytes < kGib) {
        return formatReal(double(bytes) / double(kMib), opts.mbDecimals, opts.useLocale)
            + QStringLiteral(" MB");
    }
    return formatReal(double(bytes) / double(kGib), opts.gbDecimals, opts.useLocale)
        + QStringLiteral(" GB");
}

QString humanReadableBytes(qint64 bytes, const BinarySizeFormatOptions& opts) {
    return formatBinaryDataSize(bytes, opts);
}

qint64 ceilMegabytes(qint64 bytes) noexcept {
    if (bytes <= 0) return 0;
    if (bytes > std::numeric_limits<qint64>::max() - 999999) {
        return (bytes / 1000000) + ((bytes % 1000000) != 0 ? 1 : 0);
    }
    return (bytes + 999999) / 1000000;
}

QString ceilMegabytesText(qint64 bytes) {
    return QString::number(ceilMegabytes(bytes));
}

QString formatMegabytes(qint64 bytes, int decimals, bool useLocale) {
    return formatReal(double(bytes) / double(kMib), decimals, useLocale) + QStringLiteral(" MB");
}

QString formatGigabytes(qint64 bytes, int decimals, bool useLocale) {
    return formatReal(double(bytes) / double(kGib), decimals, useLocale) + QStringLiteral(" GB");
}

}  // namespace janus::base
