#pragma once

#include "janus/ai/ModelStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QtTest>

namespace janus::ai::test {

inline QString fixtureAiPath(const QString& fileName) {
#ifdef JANUS_TEST_FIXTURES
    const QDir root(QString::fromUtf8(JANUS_TEST_FIXTURES));
#else
    const QDir root(QCoreApplication::applicationDirPath());
#endif
    return root.filePath(QStringLiteral("ai/") + fileName);
}

inline QString sha256Hex(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    return QString::fromLatin1(hash.result().toHex());
}

inline QString resolveOrtRuntimePath() {
    const QString explicitPath = qEnvironmentVariable("JANUS_ORT_RUNTIME_PATH").trimmed();
    if (!explicitPath.isEmpty())
        return QFileInfo::exists(explicitPath) ? QDir::cleanPath(explicitPath) : QString{};

    const QString smokeAssets = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS").trimmed();
    if (!smokeAssets.isEmpty()) {
        const QDir assetsDir(smokeAssets);
        for (const auto& relative : {QStringLiteral("onnxruntime-win-x64-1.31.0/lib/onnxruntime.dll"),
                                     QStringLiteral("onnxruntime.dll"),
                                     QStringLiteral("libonnxruntime.dylib"),
                                     QStringLiteral("libonnxruntime.so")}) {
            const QString candidate = assetsDir.filePath(relative);
            if (QFileInfo::exists(candidate)) return QDir::cleanPath(candidate);
        }
        for (const QString& sub : assetsDir.entryList({QStringLiteral("onnxruntime-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const auto& libName : {QStringLiteral("libonnxruntime.dylib"),
                                        QStringLiteral("libonnxruntime.so"),
                                        QStringLiteral("onnxruntime.dll")}) {
                const QString candidate = assetsDir.filePath(sub + QStringLiteral("/lib/") + libName);
                if (QFileInfo::exists(candidate)) return QDir::cleanPath(candidate);
            }
        }
    }

#ifdef JANUS_AI_RUNTIME_HINT
    const QString hintPath = QString::fromUtf8(JANUS_AI_RUNTIME_HINT);
    if (!hintPath.isEmpty() && QFileInfo::exists(hintPath))
        return QDir::cleanPath(hintPath);
#endif

#ifdef JANUS_TEST_SOURCE_DIR
    const QDir assetsRoot(QString::fromUtf8(JANUS_TEST_SOURCE_DIR) + QStringLiteral("/3rdparty/ai-assets"));
    if (assetsRoot.exists()) {
#ifdef Q_OS_WIN
        const QStringList preferred{QStringLiteral("onnxruntime.dll")};
#elif defined(Q_OS_MACOS)
        const QStringList preferred{QStringLiteral("libonnxruntime.dylib")};
#else
        const QStringList preferred{QStringLiteral("libonnxruntime.so")};
#endif
        for (const QString& sub : assetsRoot.entryList({QStringLiteral("onnxruntime-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const QString& libName : preferred) {
                const QString candidate = assetsRoot.filePath(sub + QStringLiteral("/lib/") + libName);
                if (QFileInfo::exists(candidate)) return QDir::cleanPath(candidate);
            }
        }
    }
#endif

    const QString appDir = QCoreApplication::applicationDirPath();
    for (const auto& candidate : {appDir + QStringLiteral("/libonnxruntime.dylib"),
                                  appDir + QStringLiteral("/../Frameworks/libonnxruntime.dylib"),
                                  appDir + QStringLiteral("/libonnxruntime.so"),
                                  appDir + QStringLiteral("/onnxruntime.dll")}) {
        if (QFileInfo::exists(candidate)) return QDir::cleanPath(candidate);
    }

    const QString storePath = janus::ai::runtimePath();
    if (!storePath.isEmpty() && QFileInfo::exists(storePath))
        return QDir::cleanPath(storePath);

    return {};
}

inline bool requireOrtRuntimeOrSkip(QString& runtimePathOut, QString& reasonOut) {
    runtimePathOut = resolveOrtRuntimePath();
    if (!runtimePathOut.isEmpty()) return true;
    if (qEnvironmentVariable("JANUS_REQUIRE_ORT_FIXTURE_TESTS") == QLatin1String("1")) {
        reasonOut = QStringLiteral("JANUS_REQUIRE_ORT_FIXTURE_TESTS=1 but onnxruntime.dll could not be located.");
        return false;
    }
    reasonOut = QStringLiteral("onnxruntime.dll not found on disk (set JANUS_ORT_RUNTIME_PATH or JANUS_AI_SMOKE_ASSETS).");
    return false;
}

} // namespace janus::ai::test

#define JANUS_REQUIRE_ORT_RUNTIME(varName)                                                     \
    QString varName;                                                                           \
    do {                                                                                       \
        QString _janusOrtReason;                                                               \
        if (!janus::ai::test::requireOrtRuntimeOrSkip(varName, _janusOrtReason)) {           \
            if (qEnvironmentVariable("JANUS_REQUIRE_ORT_FIXTURE_TESTS") == QLatin1String("1")) \
                QFAIL(qPrintable(_janusOrtReason));                                            \
            QSKIP(qPrintable(_janusOrtReason));                                                \
        }                                                                                      \
    } while (false)
