#include "janus/core/ImageAttributes.h"

#include <QColorSpace>
#include <QDir>
#include <QFileInfo>

namespace janus::core {

void copyImageAttributes(const QImage& source, QImage& target) {
    target.setColorSpace(source.colorSpace());
    target.setDotsPerMeterX(source.dotsPerMeterX());
    target.setDotsPerMeterY(source.dotsPerMeterY());
    target.setDevicePixelRatio(source.devicePixelRatio());
    for (const auto& key : source.textKeys()) target.setText(key, source.text(key));
}

const QStringList& rawExtensions() {
    static const QStringList kList = {
        QStringLiteral("3fr"),
        QStringLiteral("ari"),
        QStringLiteral("arw"),
        QStringLiteral("bay"),
        QStringLiteral("cr2"),
        QStringLiteral("cr3"),
        QStringLiteral("crw"),
        QStringLiteral("dcr"),
        QStringLiteral("dng"),
        QStringLiteral("erf"),
        QStringLiteral("fff"),
        QStringLiteral("iiq"),
        QStringLiteral("k25"),
        QStringLiteral("kdc"),
        QStringLiteral("mef"),
        QStringLiteral("mos"),
        QStringLiteral("mrw"),
        QStringLiteral("nef"),
        QStringLiteral("nrw"),
        QStringLiteral("orf"),
        QStringLiteral("pef"),
        QStringLiteral("raf"),
        QStringLiteral("raw"),
        QStringLiteral("rwl"),
        QStringLiteral("rw2"),
        QStringLiteral("sr2"),
        QStringLiteral("srf"),
        QStringLiteral("srw"),
        QStringLiteral("x3f"),
    };
    return kList;
}

const QStringList& rawExtensionsUpper() {
    static const QStringList kUpper = [] {
        QStringList out;
        out.reserve(rawExtensions().size());
        for (const QString& ext : rawExtensions()) out.push_back(ext.toUpper());
        return out;
    }();
    return kUpper;
}

const QSet<QString>& rawExtensionSet() {
    static const QSet<QString> kSet = [] {
        const QStringList& list = rawExtensions();
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    return kSet;
}

bool isRawExtension(const QString& ext) {
    QString clean = ext.trimmed();
    if (clean.startsWith(QLatin1Char('.'))) clean.remove(0, 1);
    return !clean.isEmpty() && rawExtensionSet().contains(clean.toLower());
}

const QSet<QString>& defaultImageExtensionsUpper() {
    static const QSet<QString> kSet = [] {
        QSet<QString> s = {
            QStringLiteral("JPG"),  QStringLiteral("JPEG"), QStringLiteral("PNG"),
            QStringLiteral("APNG"), QStringLiteral("BMP"),  QStringLiteral("GIF"),
            QStringLiteral("WEBP"), QStringLiteral("TIF"),  QStringLiteral("TIFF"),
            QStringLiteral("TGA"),  QStringLiteral("DDS"),  QStringLiteral("JXR"),
            QStringLiteral("WDP"),  QStringLiteral("HDP"),  QStringLiteral("AVIF"),
            QStringLiteral("HEIC"), QStringLiteral("HEIF"), QStringLiteral("JXL"),
            QStringLiteral("PSD"),  QStringLiteral("PSB"),  QStringLiteral("EXR"),
            QStringLiteral("SVG"),  QStringLiteral("SVGZ"), QStringLiteral("ICO"),
        };
        for (const QString& raw : rawExtensionsUpper()) s.insert(raw);
        return s;
    }();
    return kSet;
}

const QSet<QString>& commonBrowseImageExtensionsUpper() {
    return defaultImageExtensionsUpper();
}

const QSet<QString>& defaultFallbackExtensionsLower() {
    static const QSet<QString> kSet = [] {
        QSet<QString> s;
        for (const QString& upper : defaultImageExtensionsUpper()) {
            s.insert(upper.toLower());
        }
        return s;
    }();
    return kSet;
}

QString normalizePathKey(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};
    const QString cleaned = QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
#ifdef Q_OS_WIN
    return cleaned.toCaseFolded();
#else
    return cleaned;
#endif
}

} // namespace janus::core
