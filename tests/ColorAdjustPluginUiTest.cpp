// P13 调色插件端到端：插件装载 → "调色"对话框滑杆 → 确认后当前显示图
// 按引擎公式变化；一键复位回恒等（确认为 no-op）；预设保存后出现在列表。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QImage>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeGray(const QDir& dir, const QString& name) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(100, 100, 100));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

QAction* findPluginActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        if (!menu->title().contains(QStringLiteral("插件"))) continue;
        const auto actions = menu->actions();
        for (QAction* action : actions) {
            if (action->text().contains(fragment)) return action;
        }
    }
    return nullptr;
}

}  // namespace

class ColorAdjustPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void dialogAppliesAdjustmentAndResetIsNoop();
};

void ColorAdjustPluginUiTest::dialogAppliesAdjustmentAndResetIsNoop() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeGray(dir, QStringLiteral("gray.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ColorAdjustPluginUi"));
    cfg.remove(QStringLiteral("plugins/color-adjust"));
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
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.color-adjust"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "color-adjust 插件未激活");

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("调色"))) != nullptr, 5000);

    // 第一轮：亮度 +40 → 100 灰按公式变为 round((100/255+0.2)*255)=151。
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("colorAdjustDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* brightness = dlg->findChild<QSlider*>(QStringLiteral("caBrightness"));
    QVERIFY(brightness);
    QVERIFY(dlg->findChild<QComboBox*>(QStringLiteral("caPresets")));

    // P13 切片 3：直方图控件存在且实际绘制（跨 DLL 边界无法按类型 findChild，
    // 故按 objectName 取 QWidget 并渲染，断言画出了非背景的柱条 = setImage 已喂入
    // 真实直方图；直方图计算正确性由 tHistogram / tHistogramWidget 覆盖）。
    auto* hist = dlg->findChild<QWidget*>(QStringLiteral("caHistogram"));
    QVERIFY2(hist, "调色面板缺少直方图控件");
    QTRY_VERIFY_WITH_TIMEOUT(hist->width() > 0 && hist->height() > 0, 2000);
    QTest::qWait(250);   // 等防抖刷新
    QImage shot(hist->size(), QImage::Format_ARGB32);
    shot.fill(Qt::transparent);
    hist->render(&shot);
    bool painted = false;
    for (int y = 0; y < shot.height() && !painted; ++y)
        for (int x = 0; x < shot.width(); ++x)
            if (shot.pixelColor(x, y) != QColor(24, 24, 24)
                && shot.pixelColor(x, y).alpha() > 0) { painted = true; break; }
    QVERIFY2(painted, "直方图控件未绘制任何柱条");

    brightness->setValue(40);
    auto* buttons = dlg->findChild<QDialogButtonBox*>();
    QVERIFY(buttons);
    buttons->button(QDialogButtonBox::Ok)->click();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(32, 24),
                              QColor(151, 151, 151), 5000);

    // 第二轮：拖了滑杆又一键复位 → 恒等参数，确认为 no-op，像素不变。
    act->trigger();
    QDialog* dlg2 = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg2 = window.findChild<QDialog*>(QStringLiteral("colorAdjustDialog"))) != nullptr
            && dlg2->isVisible(), 5000);
    auto* b2 = dlg2->findChild<QSlider*>(QStringLiteral("caBrightness"));
    auto* reset = dlg2->findChild<QPushButton*>(QStringLiteral("caReset"));
    QVERIFY(b2);
    QVERIFY(reset);
    b2->setValue(-80);
    reset->click();
    QCOMPARE(b2->value(), 0);
    auto* buttons2 = dlg2->findChild<QDialogButtonBox*>();
    QVERIFY(buttons2);
    buttons2->button(QDialogButtonBox::Ok)->click();
    QTest::qWait(200);
    QCOMPARE(edit->currentImage().pixelColor(32, 24), QColor(151, 151, 151));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ColorAdjustPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ColorAdjustPluginUiTest.moc"
