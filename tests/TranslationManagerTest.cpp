#include <QCoreApplication>
#include "janus/base/TranslationManager.h"
#include <QtTest/QtTest>

using janus::base::TranslationManager;

class TranslationManagerTest : public QObject {
    Q_OBJECT
private slots:
    void normalizesSupportedPreferences() {
        QCOMPARE(TranslationManager::normalizePreference(QStringLiteral("en-US")),
                 QStringLiteral("en_US"));
        QCOMPARE(TranslationManager::normalizePreference(QStringLiteral("zh-Hans")),
                 QStringLiteral("zh_CN"));
        QCOMPARE(TranslationManager::normalizePreference(QStringLiteral("unknown")),
                 QStringLiteral("system"));
    }

    void resolvesSystemToSupportedLanguage() {
        QCOMPARE(TranslationManager::resolveLanguage(
                     QStringLiteral("system"), QLocale(QLocale::English)),
                 QStringLiteral("en_US"));
        QCOMPARE(TranslationManager::resolveLanguage(
                     QStringLiteral("system"), QLocale(QLocale::Japanese)),
                 QStringLiteral("en_US"));
    }

    void embeddedEnglishCatalogTranslatesIdAndContextMessages() {
        TranslationManager manager;
        QVERIFY(manager.install(*QCoreApplication::instance(),
                                QStringLiteral("en_US")));
        QCOMPARE(qtTrId("取消"), QStringLiteral("Cancel"));
        QCOMPARE(qtTrId("黑白"), QStringLiteral("Black & White"));
        QCOMPARE(qtTrId("棕褐"), QStringLiteral("Sepia"));
        QCOMPARE(qtTrId("暖色"), QStringLiteral("Warm"));
        QCOMPARE(qtTrId("冷色"), QStringLiteral("Cool"));
        QCOMPARE(qtTrId("高对比"), QStringLiteral("High Contrast"));
        QCOMPARE(qtTrId("反相"), QStringLiteral("Invert"));
        // 跨行拼接的 id + 多参数(更新对话框现用的这一句;旧的问句版已随 lupdate 清出目录)。
        QCOMPARE(qtTrId("检测到 JanusPic %1（当前 %2）。"
                        "下载官方签名安装器，校验通过后开始安装。")
                     .arg(QStringLiteral("2.1.0"), QStringLiteral("2.0.0")),
                 QStringLiteral("JanusPic 2.1.0 is available (current 2.0.0). "
                                "The official signed installer is downloaded and "
                                "verified before it starts."));
        QCOMPARE(manager.activeLanguage(), QStringLiteral("en_US"));
        QVERIFY(manager.install(*QCoreApplication::instance(),
                                QStringLiteral("zh_CN")));
        QCOMPARE(qtTrId("取消"), QStringLiteral("取消"));
    }
};

QTEST_GUILESS_MAIN(TranslationManagerTest)
#include "TranslationManagerTest.moc"
