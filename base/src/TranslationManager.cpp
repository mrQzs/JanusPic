#include <QCoreApplication>
#include "janus/base/TranslationManager.h"
#include <QDir>

namespace janus::base {

std::optional<QString> TranslationManager::tryNormalizePreference(
    const QString& preference) {
    const QString value = preference.trimmed().replace(QLatin1Char('-'),
                                                        QLatin1Char('_'));
    if (value.compare(QLatin1String("system"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("system");
    if (value.compare(QLatin1String("en"), Qt::CaseInsensitive) == 0
        || value.compare(QLatin1String("en_US"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("en_US");
    if (value.compare(QLatin1String("zh"), Qt::CaseInsensitive) == 0
        || value.compare(QLatin1String("zh_CN"), Qt::CaseInsensitive) == 0
        || value.compare(QLatin1String("zh_Hans"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("zh_CN");
    return std::nullopt;
}

QString TranslationManager::normalizePreference(const QString& preference) {
    return tryNormalizePreference(preference).value_or(QStringLiteral("system"));
}

QString TranslationManager::resolveLanguage(const QString& preference,
                                             const QLocale& systemLocale) {
    const QString normalized = normalizePreference(preference);
    if (normalized != QLatin1String("system")) return normalized;
    // Chinese is used for Chinese locales; English is the broadly readable
    // fallback for every other system locale supported by this two-language
    // build.
    return systemLocale.language() == QLocale::Chinese
        ? QStringLiteral("zh_CN") : QStringLiteral("en_US");
}

bool TranslationManager::install(QCoreApplication& app,
                                 const QString& preference) {
    app.removeTranslator(&m_applicationTranslator);
    app.removeTranslator(&m_qtTranslator);
    m_activeLanguage = resolveLanguage(preference);

    if (m_activeLanguage == QLatin1String("en_US")) {
        if (!m_applicationTranslator.load(
                QStringLiteral(":/i18n/januspic_en_US.qm")))
            return false;
        app.installTranslator(&m_applicationTranslator);
        return true;
    }

    // The application source language is Simplified Chinese.  Load Qt's own
    // catalog only for standard widgets; failure is harmless because native
    // dialogs still follow Windows' locale and app strings need no catalog.
    const QDir appDir(QCoreApplication::applicationDirPath());
    const QStringList searchDirs{
        appDir.absoluteFilePath(QStringLiteral("translations")),
        appDir.absoluteFilePath(QStringLiteral("../Resources/translations")),
    };
    for (const QString& translationsDir : searchDirs) {
        if (m_qtTranslator.load(QStringLiteral("qt_zh_CN"), translationsDir)
            || m_qtTranslator.load(QStringLiteral("qtbase_zh_CN"), translationsDir)) {
            app.installTranslator(&m_qtTranslator);
            break;
        }
    }
    return true;
}

}  // namespace janus::base
