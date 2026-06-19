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
        QVERIFY2(QFile::exists(":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf"),
                 "Space Grotesk 资源缺失 — 字体未放入 ui/resources/fonts/");
        QVERIFY(QFile::exists(":/janus/fonts/JetBrainsMono-Regular.ttf"));
    }
    void loadRegistersDesignFamilies() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        const QStringList fams = svc.loadBundledFonts();
        QVERIFY2(fams.contains(QStringLiteral("Space Grotesk")),
                 qPrintable(QStringLiteral("loaded: ") + fams.join(',')));
        QVERIFY(fams.contains(QStringLiteral("JetBrains Mono")));
    }
};

QTEST_MAIN(ThemeFontsTest)
#include "ThemeFontsTest.moc"
