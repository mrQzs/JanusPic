// 新品牌(UI 设计简报 §2.8 C):每套主题只有一个强调族,打开编辑工具不换色。
// IImageEditUiService::adoptEditorDialog 保留(插件 ABI),登记的编辑对话框
// 显示、隐藏、销毁都不再切换主题强调族;空指针与重复登记仍安全。

#include "janus/ui/MainWindow.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/ui/ThemeService.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QApplication>
#include <QDialog>
#include <QPointer>
#include <QTemporaryDir>

using namespace janus;
using janus::plugin::ThemeAccent;

class EditorAccentTest : public QObject {
    Q_OBJECT
private slots:
    void editorDialogsKeepTheSingleAccent() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Accent1"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        ui::MainWindow window(&ctx);

        auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);

        QDialog dlgA(&window);
        QDialog dlgB(&window);
        edit->adoptEditorDialog(&dlgA);
        edit->adoptEditorDialog(&dlgB);
        edit->adoptEditorDialog(nullptr);            // 空指针忽略不崩
        edit->adoptEditorDialog(&dlgA);              // 重复登记幂等
        dlgA.show();
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);   // 编辑窗可见也不换色
        dlgB.show();
        dlgA.hide();
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);
        dlgB.hide();
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);

        ctx.services()->unregisterService<plugin::IThemeService>();
    }

    void adoptedDialogDestroyIsSafe() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Accent2"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        ui::MainWindow window(&ctx);

        auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);

        auto* dlg = new QDialog(&window);
        dlg->show();
        edit->adoptEditorDialog(dlg);
        QPointer<QDialog> guard(dlg);
        delete dlg;                                  // 销毁(未先 hide)不留悬空
        QVERIFY(guard.isNull());

        // 插件热卸载惯例序列(shutdown: hide + deleteLater)。
        auto* dlg2 = new QDialog(&window);
        edit->adoptEditorDialog(dlg2);
        dlg2->show();
        dlg2->hide();
        dlg2->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);

        ctx.services()->unregisterService<plugin::IThemeService>();
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(EditorAccent, EditorAccentTest)
#include "EditorAccentTest.moc"
