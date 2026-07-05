// 片2「一体两面」品红编辑态接线:IImageEditUiService::adoptEditorDialog
// 登记的编辑对话框任一可见 → 应用主色切 Editor(品红);全部关闭/销毁
// → 回 Viewer(青)。多窗交叠取并集;adopt 已可见窗口立即生效。

#include "janus/ui/MainWindow.h"
#include "janus/ui/IImageEditUiService.h"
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
    void accentFollowsEditorDialogs() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Accent1"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        ui::MainWindow window(&ctx);

        auto* edit = ctx.services()->get<ui::IImageEditUiService>();
        QVERIFY(edit);
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);

        QDialog dlgA(&window);
        QDialog dlgB(&window);
        edit->adoptEditorDialog(&dlgA);
        edit->adoptEditorDialog(&dlgB);
        edit->adoptEditorDialog(nullptr);            // 空指针忽略不崩
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);   // 未显示不切

        dlgA.show();
        QCOMPARE(theme.accent(), ThemeAccent::Editor);   // 任一可见 → 品红
        dlgB.show();
        dlgA.hide();
        QCOMPARE(theme.accent(), ThemeAccent::Editor);   // 交叠:B 仍可见
        dlgB.hide();
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);   // 全部关闭 → 回青

        ctx.services()->unregisterService<plugin::IThemeService>();
    }

    void adoptVisibleDialogAndDestroyCleanup() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Accent2"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        ui::MainWindow window(&ctx);

        auto* edit = ctx.services()->get<ui::IImageEditUiService>();
        QVERIFY(edit);

        auto* dlg = new QDialog(&window);
        dlg->show();
        edit->adoptEditorDialog(dlg);                // adopt 已可见窗口立即品红
        QCOMPARE(theme.accent(), ThemeAccent::Editor);
        edit->adoptEditorDialog(dlg);                // 重复 adopt 幂等
        QCOMPARE(theme.accent(), ThemeAccent::Editor);

        QPointer<QDialog> guard(dlg);
        delete dlg;                                  // 销毁(未先 hide)→ 回青
        QVERIFY(guard.isNull());
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);

        // 插件热卸载惯例序列(shutdown: hide + deleteLater):hide 即回青,
        // 不等 DeferredDelete 落地(Codex 片2中级项)。
        auto* dlg2 = new QDialog(&window);
        edit->adoptEditorDialog(dlg2);
        dlg2->show();
        QCOMPARE(theme.accent(), ThemeAccent::Editor);
        dlg2->hide();
        dlg2->deleteLater();
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);   // 即时,非延迟
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(theme.accent(), ThemeAccent::Viewer);   // 落地后维持

        ctx.services()->unregisterService<plugin::IThemeService>();
    }
};

QTEST_MAIN(EditorAccentTest)
#include "EditorAccentTest.moc"
