// P16 水印插件端到端：插件装载 → IWatermarkService 注册可用（图片水印确定性）
// → "添加水印"对话框设文字 + 左上角 → 确认后左上区域出现水印（需字体）。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IWatermarkService.h"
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
#include <QFontDatabase>
#include <QImage>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name, QColor c) {
    QImage img(80, 60, QImage::Format_RGB32);
    img.fill(c);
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

class WatermarkPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void serviceImageWatermarkAndDialogTextApply();

private:
    bool m_hasFont = false;
};

void WatermarkPluginUiTest::initTestCase() {
    // 确保至少有一个字体族可用（offscreen 可能为空）。
    if (QFontDatabase::families().isEmpty()) {
        for (const char* path : {"C:/Windows/Fonts/arial.ttf",
                                 "C:/Windows/Fonts/segoeui.ttf"}) {
            if (QFontDatabase::addApplicationFont(QString::fromLatin1(path)) >= 0
                && !QFontDatabase::families().isEmpty())
                break;
        }
    }
    const QStringList fams = QFontDatabase::families();
    if (fams.isEmpty()) return;   // 无字体：文字用例将 QSKIP
    // 关键：把应用默认字体设为一个具体族，否则对话框 QApplication::font() 的
    // 空 family 在 offscreen 渲染为空（即便 families() 非空）。
    QApplication::setFont(QFont(fams.first()));
    m_hasFont = true;
}

void WatermarkPluginUiTest::serviceImageWatermarkAndDialogTextApply() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 深色底：水印文字默认白色，须用非白底才能看见（白字白底不可见）。
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(40, 40, 40));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("WatermarkPluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.watermark"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "watermark 插件未激活");

    // 跨插件服务：图片水印确定性合成（左上角放 4x4 黑块）。
    auto* svc = ctx.services()->get<plugin::IWatermarkService>();
    QVERIFY2(svc, "IWatermarkService 未注册");
    QImage white(20, 20, QImage::Format_ARGB32); white.fill(Qt::white);
    QImage mark(4, 4, QImage::Format_ARGB32); mark.fill(QColor(0, 0, 0));
    plugin::IWatermarkService::Placement sp;
    sp.anchor = plugin::IWatermarkService::Anchor::TopLeft;
    const QImage composed = svc->applyImageWatermark(white, mark, sp);
    QCOMPARE(composed.pixelColor(1, 1), QColor(0, 0, 0));
    QCOMPARE(composed.pixelColor(10, 10), QColor(255, 255, 255));

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("添加水印"))) != nullptr, 5000);
    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("watermarkDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* text   = dlg->findChild<QLineEdit*>(QStringLiteral("wmText"));
    auto* anchor = dlg->findChild<QComboBox*>(QStringLiteral("wmAnchor"));
    QVERIFY(text);
    QVERIFY(anchor);

    if (!m_hasFont) {
        dlg->reject();
        QSKIP("本环境无可用字体，跳过文字水印应用断言");
    }

    text->setText(QStringLiteral("MARK"));
    anchor->setCurrentIndex(0);   // 左上（Anchor 枚举序 TopLeft=0）
    auto* buttons = dlg->findChild<QDialogButtonBox*>();
    QVERIFY(buttons);
    buttons->button(QDialogButtonBox::Ok)->click();

    // 左上区域应出现明显偏亮像素（白色水印文字落在深色底上）。
    QTRY_VERIFY_WITH_TIMEOUT([edit]() {
        const QImage cur = edit->currentImage();
        for (int y = 0; y < 30; ++y)
            for (int x = 0; x < 50; ++x)
                if (cur.pixelColor(x, y).red() > 150) return true;   // 白字 vs 深底(40)
        return false;
    }(), 5000);
    // 右下角应保持深色底（未被水印覆盖）。
    QCOMPARE(edit->currentImage().pixelColor(78, 58), QColor(40, 40, 40));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    WatermarkPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "WatermarkPluginUiTest.moc"
