#pragma once

#include "janus/base/janus_base_export.h"
#include <QLocale>
#include <QString>
#include <QTranslator>
#include <optional>

class QCoreApplication;

namespace janus::base {

// Application-wide language loader.  Chinese is the source language; the
// English catalog is embedded in the executable at :/i18n.  Qt's own Chinese
// catalog is loaded from the deployed translations/ directory so standard
// dialogs and buttons follow the same preference.
class JANUS_BASE_API TranslationManager final {
public:
    static std::optional<QString> tryNormalizePreference(const QString& preference);
    static QString normalizePreference(const QString& preference);
    static QString resolveLanguage(const QString& preference,
                                   const QLocale& systemLocale = QLocale::system());

    // Installs the selected translators and returns false only when an
    // explicitly requested application catalog is missing/corrupt.
    bool install(QCoreApplication& app, const QString& preference);

    QString activeLanguage() const { return m_activeLanguage; }

private:
    QTranslator m_applicationTranslator;
    QTranslator m_qtTranslator;
    QString m_activeLanguage = QStringLiteral("zh_CN");
};

}  // namespace janus::base
