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
    void themeModeHelperWorksWithoutGuiApplication() {
        class StubTheme final : public IThemeService {
        public:
            explicit StubTheme(ThemeMode m) : m_mode(m) {}
            ThemeMode mode() const override { return m_mode; }
            ThemeAccent accent() const override { return ThemeAccent::Viewer; }
            void setMode(ThemeMode) override {}
            void setAccent(ThemeAccent) override {}
            QColor color(ThemeToken) const override { return QColor(); }
        private:
            ThemeMode m_mode;
        };

        // Appless QTest has no QGuiApplication; null theme must safely fall back to Light.
        QCOMPARE(themeMode(nullptr), ThemeMode::Light);
        const StubTheme dark(ThemeMode::Dark);
        const StubTheme light(ThemeMode::Light);
        QCOMPARE(themeMode(&dark), ThemeMode::Dark);
        QCOMPARE(themeMode(&light), ThemeMode::Light);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ThemeTypes, ThemeTypesTest)
#include "ThemeTypesTest.moc"
