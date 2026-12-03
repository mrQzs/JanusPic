// 片G2(F05/P29) 调色板插件端到端:装载真实插件 DLL → 触发命令弹对话框 → 色块就位、
// k 切换改主色数、点击色块/复制全部入剪贴板、导出色卡弹文件框。主色算法正确性由 tPaletteEngine 覆盖。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;
using janus::test::findPluginActionByText;

namespace {

// 多色渐变图:主色数随 k 变化,便于验 k 切换。
QString writeGradient(const QDir& dir, const QString& name) {
    QImage img(120, 40, QImage::Format_RGB32);
    for (int x = 0; x < img.width(); ++x)
        for (int y = 0; y < img.height(); ++y)
            img.setPixelColor(x, y, QColor(x * 255 / 119, (119 - x) * 255 / 119,
                                           (x * 2) % 256));
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("write test image failed");
    return p;
}

}  // namespace

class PalettePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void extractsSwatchesCopyAndExport() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString img = writeGradient(dir, QStringLiteral("g.png"));

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("PalettePluginUi"));
        cfg.set(QStringLiteral("plugins/favorites/dbPath"),
                dir.absoluteFilePath(QStringLiteral("fav.db")));
        cfg.sync();
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        plugin::PluginManager plugins(&ctx);
        plugins.scan(QDir(QCoreApplication::applicationDirPath())
                         .absoluteFilePath(QStringLiteral("plugins")));
        QVERIFY(plugins.loadAll() >= 1);
        bool active = false;
        for (const auto& e : plugins.entries())
            if (e.metadata.id == QStringLiteral("com.janus.palette"))
                active = e.state == plugin::PluginState::Active;
        QVERIFY2(active, "palette 插件未激活");

        auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QVERIFY(ctx.navigator()->setCurrent(img));
        QVERIFY(ctx.document()->open(img));
        QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

        QAction* act = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (act = findPluginActionByText(&window, QStringLiteral("调色板"))) != nullptr, 5000);
        act->trigger();

        QDialog* dlg = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (dlg = window.findChild<QDialog*>(QStringLiteral("paletteDialog"))) != nullptr
                && dlg->isVisible(), 5000);

        // 默认 8 主色:色块就位(渐变多色 → 恰好 8)。
        // B6-10:主色数是 5 / 8 / 12 分段。
        auto* k8 = dlg->findChild<QPushButton*>(QStringLiteral("palK8"));
        auto* k5 = dlg->findChild<QPushButton*>(QStringLiteral("palK5"));
        QVERIFY(k8 && k5);
        QVERIFY(k8->isChecked());
        const int n8 = dlg->findChildren<QPushButton*>(QStringLiteral("palSwatch")).size();
        QVERIFY2(n8 > 0 && n8 <= 8, qPrintable(QString::number(n8)));

        // 切到 5 → 主色数不超过 5 且减少。
        k5->click();   // "5"
        QVERIFY(k5->isChecked());
        const int n5 = dlg->findChildren<QPushButton*>(QStringLiteral("palSwatch")).size();
        QVERIFY2(n5 > 0 && n5 <= 5 && n5 <= n8, qPrintable(QString::number(n5)));

        // 点击首个色块 → HEX 入剪贴板。
        auto swatches = dlg->findChildren<QPushButton*>(QStringLiteral("palSwatch"));
        QVERIFY(!swatches.isEmpty());
        QApplication::clipboard()->clear();
        swatches.first()->click();
        const QString one = QApplication::clipboard()->text();
        QVERIFY2(one.startsWith(QLatin1Char('#')) && one.size() == 7, qPrintable(one));

        // 复制全部 → 每行一个 HEX。
        auto* copyAll = dlg->findChild<QPushButton*>(QStringLiteral("palCopyAll"));
        QVERIFY(copyAll);
        copyAll->click();
        const QStringList lines = QApplication::clipboard()->text().split(QLatin1Char('\n'));
        QCOMPARE(lines.size(), n5);
        for (const QString& h : lines)
            QVERIFY2(h.startsWith(QLatin1Char('#')) && h.size() == 7, qPrintable(h));

        // 导出色卡 → 弹文件框(closer 检测并取消,验入口通达;PNG 渲染由 tPaletteEngine 覆盖)。
        bool sawFileDialog = false;
        auto* closer = new QTimer(&window);
        closer->setInterval(50);
        QObject::connect(closer, &QTimer::timeout, closer, [closer, &sawFileDialog] {
            QWidget* m = QApplication::activeModalWidget();
            if (m && QByteArray(m->metaObject()->className()).contains("QFileDialog")) {
                sawFileDialog = true;
                m->close();
                closer->stop();
                closer->deleteLater();
            }
        });
        closer->start();
        dlg->findChild<QPushButton*>(QStringLiteral("palExport"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(sawFileDialog, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(QApplication::activeModalWidget() == nullptr, 5000);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(PalettePluginUi) {
    QApplication app(argc, argv);
    PalettePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "PalettePluginUiTest.moc"
