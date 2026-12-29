#include "janus/base/PathSemantics.h"

#include "BasePlatformHooks.h"
#include "janus/base/BasePlatformRegistry.h"

#include <QDir>
#include <QFileInfo>

namespace janus::base {

namespace {
bool hasWindowsDrivePrefix(const QString& s) {
    return s.size() >= 3
        && s.at(0).isLetter()
        && s.at(1) == QLatin1Char(':')
        && (s.at(2) == QLatin1Char('/') || s.at(2) == QLatin1Char('\\'));
}
}  // namespace

bool PathSemantics::isCaseSensitiveAt(const QString& path) {
    const QString cleaned = normalizeCleanPath(path);
    if (hasWindowsDrivePrefix(cleaned)) return false;
    const auto policy = BasePlatformRegistry::pathCasePolicy();
    if (!policy) return true;
    const QByteArray utf8 = cleaned.toUtf8();
    return policy->isCaseSensitiveAt(std::string_view(utf8.constData(), size_t(utf8.size())));
}

Qt::CaseSensitivity PathSemantics::qtCaseSensitivityAt(const QString& path) {
    return isCaseSensitiveAt(path) ? Qt::CaseSensitive : Qt::CaseInsensitive;
}

QString PathSemantics::normalizeCleanPath(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};
    if (hasWindowsDrivePrefix(trimmed) || trimmed.startsWith(QStringLiteral("\\\\"))) {
        QString unified = trimmed;
        unified.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return QDir::cleanPath(unified);
    }
    return QDir::cleanPath(QDir::fromNativeSeparators(trimmed));
}

QString PathSemantics::canonicalCompareKey(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};
    const QString cleaned = QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
    const auto policy = BasePlatformRegistry::pathCasePolicy();
    if (!policy) return cleaned;
    const QByteArray utf8 = cleaned.toUtf8();
    const std::string key = policy->normalizeCompareKey(
        std::string_view(utf8.constData(), size_t(utf8.size())));
    return QString::fromUtf8(key.data(), qsizetype(key.size()));
}

bool PathSemantics::samePath(const QString& a, const QString& b) {
    const QString ca = normalizeCleanPath(a);
    const QString cb = normalizeCleanPath(b);
    if (ca.isEmpty() || cb.isEmpty()) return ca == cb;
    const Qt::CaseSensitivity cs =
        (isCaseSensitiveAt(ca) || isCaseSensitiveAt(cb))
            ? Qt::CaseSensitive
            : Qt::CaseInsensitive;
    return QString::compare(ca, cb, cs) == 0;
}

bool PathSemantics::isSubpathOrEqual(const QString& root, const QString& candidate) {
    const QString r = normalizeCleanPath(root);
    const QString c = normalizeCleanPath(candidate);
    if (r.isEmpty() || c.isEmpty()) return false;
    const Qt::CaseSensitivity cs =
        (isCaseSensitiveAt(r) || isCaseSensitiveAt(c))
            ? Qt::CaseSensitive
            : Qt::CaseInsensitive;
    if (QString::compare(r, c, cs) == 0) return true;
    const QString pref = r.endsWith(QLatin1Char('/')) ? r : (r + QLatin1Char('/'));
    return c.startsWith(pref, cs);
}

bool PathSemantics::isVolumeReadOnly(const QString& dirPath) {
    return platform::isVolumeReadOnly(dirPath);
}

}  // namespace janus::base
