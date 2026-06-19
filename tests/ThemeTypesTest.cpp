#include "janus/plugin/ThemeTypes.h"
#include "janus/plugin/IThemeService.h"

#include <QtTest/QtTest>

using namespace janus::plugin;

class ThemeTypesTest : public QObject {
    Q_OBJECT
private slots:
    void modeHasTwoValues() {
        QCOMPARE(static_cast<int>(ThemeMode::Light), 0);
        QCOMPARE(static_cast<int>(ThemeMode::Dark), 1);
    }
    void accentHasTwoValues() {
        QCOMPARE(static_cast<int>(ThemeAccent::Viewer), 0);
        QCOMPARE(static_cast<int>(ThemeAccent::Editor), 1);
    }
    void tokenCountIsStable() {
        // Guard: bump this number deliberately when extending the token set.
        QCOMPARE(static_cast<int>(ThemeToken::Count), 26);
    }
    void changedTopicIsStable() {
        QCOMPARE(QString::fromLatin1(kThemeChangedTopic), QStringLiteral("theme.changed"));
    }
};

QTEST_APPLESS_MAIN(ThemeTypesTest)
#include "ThemeTypesTest.moc"
