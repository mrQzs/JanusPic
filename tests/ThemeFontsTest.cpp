#include "janus/ui/ThemeService.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QFile>
#include <QHash>

class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

class ThemeFontsTest : public QObject {
    Q_OBJECT
private slots:
    void resourcesArePresent() {
        // All four bundled font resources must be present (a missing entry would
        // silently fail to load at runtime).
        for (const char* p : {
                 ":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf",
                 ":/janus/fonts/NotoSansSC-VariableFont_wght.ttf",
                 ":/janus/fonts/JetBrainsMono-Regular.ttf",
                 ":/janus/fonts/JetBrainsMono-Medium.ttf"}) {
            QVERIFY2(QFile::exists(QString::fromLatin1(p)),
                     qPrintable(QStringLiteral("字体资源缺失: ") + QString::fromLatin1(p)));
        }
    }
    void loadRegistersDesignFamilies() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        const QStringList fams = svc.loadBundledFonts();
        // Assert the Latin UI + mono families by their stable names. Noto Sans SC
        // is intentionally NOT asserted here: the CJK family name Qt reports can
        // vary by platform/locale; resourcesArePresent already guards its bytes.
        QVERIFY2(fams.contains(QStringLiteral("Space Grotesk")),
                 qPrintable(QStringLiteral("loaded: ") + fams.join(',')));
        QVERIFY(fams.contains(QStringLiteral("JetBrains Mono")));
    }
};

QTEST_MAIN(ThemeFontsTest)
#include "ThemeFontsTest.moc"
