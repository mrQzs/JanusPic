#include "janus/ui/ThemeService.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QFile>
#include <QHash>

namespace {
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};
}  // namespace

class ThemeFontsTest : public QObject {
    Q_OBJECT
private slots:
    void resourcesArePresent() {
        // Latin UI 五个静态字重 + mono 两个打包字体必须在资源里(缺项运行时静默丢字体)。
        for (const char* p : {
                 ":/janus/fonts/SpaceGrotesk-Light.ttf",
                 ":/janus/fonts/SpaceGrotesk-Regular.ttf",
                 ":/janus/fonts/SpaceGrotesk-Medium.ttf",
                 ":/janus/fonts/SpaceGrotesk-SemiBold.ttf",
                 ":/janus/fonts/SpaceGrotesk-Bold.ttf",
                 ":/janus/fonts/JetBrainsMono-Regular.ttf",
                 ":/janus/fonts/JetBrainsMono-Medium.ttf"}) {
            QVERIFY2(QFile::exists(QString::fromLatin1(p)),
                     qPrintable(QStringLiteral("字体资源缺失: ") + QString::fromLatin1(p)));
        }
        // GDI 字体枚举只认可变字体的默认实例(Light),打包可变字体会让正文整体变细。
        QVERIFY2(!QFile::exists(QStringLiteral(":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf")),
                 "Space Grotesk 只打包静态字重");
        // 片F1(启动内存):NotoSansSC 变量字体不得再打包——DirectWrite 按
        // 命名权重实例多重驻留内存字体,16.9MB 实测放大 ~186MB Private
        // (docs/perf/2026-07-07-startup-memory.md);中文回退系统字体
        // (Microsoft YaHei,各字体链显式列出)。此断言防资产回潜:qrc 里
        // 重新出现即红(17MB 安装包体积 + 186MB 内存双害)。
        QVERIFY2(!QFile::exists(QStringLiteral(
                     ":/janus/fonts/NotoSansSC-VariableFont_wght.ttf")),
                 "NotoSansSC 不得打包(内存驻留 ~186MB,中文走系统字体)");
    }
    void loadRegistersDesignFamilies() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        const QStringList fams = svc.loadBundledFonts();
        // Assert the Latin UI + mono families by their stable names. Noto Sans SC
        // is intentionally not registered/bundled anymore (片F1);
        // resourcesArePresent guards against reintroducing its bytes.
        QVERIFY2(fams.contains(QStringLiteral("Space Grotesk")),
                 qPrintable(QStringLiteral("loaded: ") + fams.join(',')));
        QVERIFY(fams.contains(QStringLiteral("JetBrains Mono")));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThemeFonts, ThemeFontsTest)
#include "ThemeFontsTest.moc"
