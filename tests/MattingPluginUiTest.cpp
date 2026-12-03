// P82 本地抠图端到端：真实插件装载 -> 白底主体异步预览 -> 应用透明背景
// -> 宿主统一撤销恢复原图 -> 插件卸载无服务、命令或对话框残留。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IMattingService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSlider>
#include <QTemporaryDir>

using namespace janus;

namespace {
// B7-01:抠图模式是三张单选卡,按 Mode 枚举序(纯色 0 / 通用 1 / 人像 2)。
QPushButton* modeCard(QWidget* dialog, int mode) {
    static const char* const names[] = {"matModeClassic", "matModeGeneral", "matModePortrait"};
    return dialog ? dialog->findChild<QPushButton*>(QLatin1String(names[mode])) : nullptr;
}

constexpr int kImageWidth = 2400;
constexpr int kImageHeight = 72;
constexpr int kSubjectLeft = 600;
constexpr int kSubjectRight = 1800;
constexpr int kSubjectCenter = 1200;

// Missing-model behavior must be deterministic even on a development machine
// that has downloaded either production model already.
class ModelRootScope {
public:
    explicit ModelRootScope(const QString& path)
        : m_wasSet(qEnvironmentVariableIsSet("JANUS_AI_MODEL_ROOT")),
          m_previous(qgetenv("JANUS_AI_MODEL_ROOT")) {
        qputenv("JANUS_AI_MODEL_ROOT", path.toUtf8());
    }
    ~ModelRootScope() {
        if (m_wasSet) qputenv("JANUS_AI_MODEL_ROOT", m_previous);
        else qunsetenv("JANUS_AI_MODEL_ROOT");
    }

private:
    bool m_wasSet;
    QByteArray m_previous;
};

QString writeWhiteBackgroundSubject(const QDir& dir) {
    // Wide but low-pixel-count fixture: forces the 1200 px preview proxy to
    // scale by exactly 0.5 without making the full-resolution E2E expensive.
    QImage image(kImageWidth, kImageHeight, QImage::Format_ARGB32);
    image.fill(Qt::white);
    for (int y = 18; y < 54; ++y)
        for (int x = kSubjectLeft; x < kSubjectRight; ++x)
            image.setPixelColor(x, y, Qt::red);

    const QString path = dir.absoluteFilePath(QStringLiteral("matting.png"));
    if (!image.save(path, "PNG")) qFatal("failed to write matting test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class MattingPluginUiTest : public QObject {
    Q_OBJECT

private slots:
    void applyUndoAndUnloadLeavesNoResidue();
    void canvasStageRefreshesOnThemeChange();
};

void MattingPluginUiTest::applyUndoAndUnloadLeavesNoResidue() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QDir dir(temporary.path());
    const ModelRootScope modelRoot(dir.absoluteFilePath(QStringLiteral("models")));
    const QString path = writeWhiteBackgroundSubject(dir);

    base::ConfigStore config(QStringLiteral("JanusPicTest"),
                             QStringLiteral("MattingPluginUi"));
    config.set(QStringLiteral("plugins/favorites/dbPath"),
               dir.absoluteFilePath(QStringLiteral("favorites.db")));
    config.sync();
    core::CoreContext context(&base::Logger::instance(), &config);
    context.registerBuiltinImageSources();

    ui::MainWindow window(&context);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&context);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.ai-matting"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "matting 插件未激活");
    QVERIFY2(context.services()->get<plugin::IMattingService>(),
             "IMattingService 未注册");

    auto* edit = context.services()->get<uikit::IImageEditUiService>();
    auto* openedProbe = window.findChild<QAction*>(QStringLiteral("actFileRename"));
    auto* undo = window.findChild<QAction*>(QStringLiteral("actEditUndo"));
    QVERIFY(edit);
    QVERIFY(openedProbe);
    QVERIFY(undo);
    QVERIFY(context.navigator()->setCurrent(path));
    QVERIFY(context.document()->open(path));

    // currentImage 会早于 MainWindow 的 queued opened 处理器可见；同时等一个
    // document-open 动作启用，确保撤销栈已经以原图建立基线。
    QTRY_VERIFY_WITH_TIMEOUT(
        !edit->currentImage().isNull()
            && edit->currentImage().size() == QSize(kImageWidth, kImageHeight)
            && edit->currentImage().pixelColor(0, 0) == QColor(Qt::white)
            && edit->currentImage().pixelColor(kSubjectCenter, 36) == QColor(Qt::red)
            && openedProbe->isEnabled(),
        5000);
    QVERIFY(!undo->isEnabled());

    QAction* removeBackground = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (removeBackground = findPluginActionByText(
             &window, QStringLiteral("抠图 / 移除背景"))) != nullptr,
        5000);
    QPointer<QAction> commandGuard(removeBackground);
    // Closing synchronously before the constructor's zero-delay preview must
    // seal the dialog.  Keep it alive deliberately so a hidden late preview is
    // observable instead of being masked by WA_DeleteOnClose.
    removeBackground->trigger();
    auto* earlyCloseDialog =
        window.findChild<QDialog*>(QStringLiteral("mattingDialog"));
    QVERIFY(earlyCloseDialog);
    QPointer<QDialog> earlyCloseGuard(earlyCloseDialog);
    auto* earlyPicker = earlyCloseDialog->findChild<QPushButton*>(
        QStringLiteral("matPickBackground"));
    QVERIFY(earlyPicker);
    QVERIFY(!earlyPicker->isEnabled());
    earlyCloseDialog->setAttribute(Qt::WA_DeleteOnClose, false);
    QVERIFY(earlyCloseDialog->close());
    QVERIFY(!earlyCloseDialog->isVisible());
    QVERIFY(!earlyCloseDialog->property("busy").toBool());
    QVERIFY(!earlyCloseDialog->property("previewReady").toBool());
    QTest::qWait(350);  // exceeds the 180 ms debounce; negative assertion
    QVERIFY(!earlyCloseDialog->property("busy").toBool());
    QVERIFY(!earlyCloseDialog->property("previewReady").toBool());

    // Triggering again synchronously disposes the intentionally retained,
    // hidden dialog and creates a fresh workbench.
    removeBackground->trigger();
    QVERIFY(earlyCloseGuard.isNull());

    QDialog* rawDialog = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rawDialog = window.findChild<QDialog*>(QStringLiteral("mattingDialog")))
                != nullptr
            && rawDialog->isVisible(),
        5000);
    QPointer<QDialog> dialog(rawDialog);
    auto* apply = rawDialog->findChild<QPushButton*>(QStringLiteral("matApply"));
    auto* tolerance = rawDialog->findChild<QSlider*>(QStringLiteral("matTolerance"));
    auto* pick = rawDialog->findChild<QPushButton*>(
        QStringLiteral("matPickBackground"));
    auto* automatic = rawDialog->findChild<QPushButton*>(
        QStringLiteral("matAutoSample"));
    auto* mode = rawDialog->findChild<QWidget*>(QStringLiteral("matMode"));
    auto* modelStatus = rawDialog->findChild<QLabel*>(QStringLiteral("matModelStatus"));
    auto* modelDescription = rawDialog->findChild<QLabel*>(
        QStringLiteral("matModelDescription"));
    auto* install = rawDialog->findChild<QPushButton*>(QStringLiteral("matInstallModel"));
    auto* decontaminate = rawDialog->findChild<QCheckBox*>(
        QStringLiteral("matDecontaminate"));
    auto* feather = rawDialog->findChild<QSlider*>(QStringLiteral("matFeather"));
    auto* invert = rawDialog->findChild<QCheckBox*>(QStringLiteral("matInvert"));
    QVERIFY(apply);
    QVERIFY(tolerance);
    QVERIFY(pick);
    QVERIFY(automatic);
    QVERIFY(mode);
    QVERIFY(modelStatus);
    QVERIFY(modelDescription);
    QVERIFY(install);
    QVERIFY(decontaminate);
    QVERIFY(feather);
    QVERIFY(invert);
    QVERIFY(modeCard(rawDialog, 0) && modeCard(rawDialog, 1) && modeCard(rawDialog, 2));
    QVERIFY(modeCard(rawDialog, 0)->isChecked());

    // previewReady 表示当前一代参数对应的预览已经落地；不匹配易变的状态文案。
    QTRY_VERIFY_WITH_TIMEOUT(rawDialog->property("previewReady").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
    QVERIFY(apply->isEnabled());
    QCOMPARE(rawDialog->property("previewScale").toDouble(), 0.5);
    QCOMPARE(rawDialog->property("previewFeatherRadius").toInt(), 1);

    // A missing model is a visible, recoverable condition. The old colour-key
    // preview cannot be accepted under a newly selected model mode, and neither
    // mode silently falls back or changes the host document.
    const auto originalKey = edit->currentImage().cacheKey();
    for (const int index : {1, 2}) {
        modeCard(rawDialog, index)->click();
        QCOMPARE(rawDialog->property("modelMode").toInt(), index);
        QVERIFY(!rawDialog->property("modelAvailable").toBool());
        QVERIFY(!rawDialog->property("previewReady").toBool());
        QVERIFY(!apply->isEnabled());
        QVERIFY(!tolerance->isEnabled());
        QVERIFY(!pick->isEnabled());
        QVERIFY(!automatic->isEnabled());
        QVERIFY(!decontaminate->isEnabled());
        QVERIFY(feather->isEnabled());
        QVERIFY(invert->isEnabled());
        QVERIFY(modelStatus->isVisible());
        QVERIFY(!modelStatus->text().isEmpty());
        QVERIFY(modelDescription->isVisible());
        QVERIFY(!modelDescription->text().isEmpty());
        QVERIFY(install->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
        QVERIFY(install->isEnabled());
        QVERIFY(!rawDialog->property("previewReady").toBool());
        QVERIFY(!apply->isEnabled());
        const auto* status = rawDialog->findChild<QLabel*>(QStringLiteral("matStatus"));
        QVERIFY(status);
        QVERIFY(!status->text().isEmpty());
        QCOMPARE(edit->currentImage().cacheKey(), originalKey);
        QVERIFY(!undo->isEnabled());
    }

    // A non-directory model root fails before networking. Verify that an
    // asynchronous installation failure is surfaced and leaves the dialog
    // usable; this test never downloads production assets.
    const QString blockedRoot = dir.absoluteFilePath(QStringLiteral("blocked-model-root"));
    QFile blocker(blockedRoot);
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    QCOMPARE(blocker.write("x"), qint64(1));
    blocker.close();
    {
        const ModelRootScope blockedModelRoot(blockedRoot);
        modeCard(rawDialog, 1)->click();
        QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
        auto* status = rawDialog->findChild<QLabel*>(QStringLiteral("matStatus"));
        QVERIFY(status);
        // Both inference (which creates its store lock) and installation need
        // this directory, so the two failures legitimately have the same text.
        const QString directoryError = qtTrId("无法创建模型目录。");
        QCOMPARE(status->text(), directoryError);
        QVERIFY(install->isEnabled());
        install->click();
        QVERIFY(rawDialog->property("busy").toBool());
        QVERIFY(!install->isEnabled());
        QVERIFY(!mode->isEnabled());
        QVERIFY(!apply->isEnabled());
        QCOMPARE(status->text(),
                 qtTrId("正在下载并校验模型，首次安装可能需要几分钟…"));
        QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
        QCOMPARE(status->text(), directoryError);
        QVERIFY(install->isEnabled());
        QVERIFY(mode->isEnabled());
        QVERIFY(!apply->isEnabled());
        QVERIFY(!rawDialog->property("previewReady").toBool());
        QCOMPARE(edit->currentImage().cacheKey(), originalKey);
        QVERIFY(!undo->isEnabled());
    }

    // Several changes inside the debounce interval retain only the last mode.
    modeCard(rawDialog, 0)->click();
    modeCard(rawDialog, 1)->click();
    modeCard(rawDialog, 0)->click();
    QTRY_VERIFY_WITH_TIMEOUT(rawDialog->property("previewReady").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
    QVERIFY(rawDialog->property("modelAvailable").toBool());
    QCOMPARE(rawDialog->property("modelMode").toInt(), 0);
    QVERIFY(apply->isEnabled());
    QVERIFY(tolerance->isEnabled());
    QVERIFY(pick->isEnabled());
    QVERIFY(automatic->isEnabled());
    QVERIFY(decontaminate->isEnabled());
    QVERIFY(!install->isVisible());
    QVERIFY(!modelStatus->isVisible());

    // Parameter changes enter debounce synchronously.  Arming the picker before
    // a worker starts must cancel that pending work and clear busy immediately.
    tolerance->setValue(tolerance->value() + 1);
    QVERIFY(rawDialog->property("busy").toBool());
    QVERIFY(!rawDialog->property("previewReady").toBool());
    QVERIFY(pick->isEnabled());
    pick->click();
    QVERIFY(pick->isChecked());
    QVERIFY(!rawDialog->property("busy").toBool());
    QVERIFY(!rawDialog->property("previewReady").toBool());
    QVERIFY(!apply->isEnabled());

    automatic->click();
    QTRY_VERIFY_WITH_TIMEOUT(rawDialog->property("previewReady").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!rawDialog->property("busy").toBool(), 5000);
    QVERIFY(apply->isEnabled());
    apply->click();
    QVERIFY(dialog);
    QVERIFY(dialog->property("busy").toBool());
    QVERIFY(!apply->isEnabled());

    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT([edit] {
        const QImage current = edit->currentImage();
        return !current.isNull() && current.hasAlphaChannel()
            && current.pixelColor(0, 0).alpha() == 0
            && current.pixelColor(kSubjectCenter, 36).alpha() > 0;
    }(), 5000);

    QTRY_VERIFY_WITH_TIMEOUT(undo->isEnabled(), 5000);
    undo->trigger();
    QTRY_VERIFY_WITH_TIMEOUT([edit] {
        const QImage current = edit->currentImage();
        return current.size() == QSize(kImageWidth, kImageHeight)
            && current.pixelColor(0, 0) == QColor(Qt::white)
            && current.pixelColor(kSubjectCenter, 36) == QColor(Qt::red)
            && current.pixelColor(0, 0).alpha() == 255
            && current.pixelColor(kSubjectCenter, 36).alpha() == 255;
    }(), 5000);

    plugins.unloadAll();
    QTRY_VERIFY_WITH_TIMEOUT(
        context.services()->get<plugin::IMattingService>() == nullptr, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(commandGuard.isNull(), 5000);
    QVERIFY(window.findChild<QDialog*>(QStringLiteral("mattingDialog")) == nullptr);
    QVERIFY(findPluginActionByText(&window, QStringLiteral("移除背景")) == nullptr);
}

void MattingPluginUiTest::canvasStageRefreshesOnThemeChange() {
    const QPalette origPal = qApp->palette();
    const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });
    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Light, plugin::ThemeAccent::Viewer));

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QDir dir(temporary.path());
    const ModelRootScope modelRoot(dir.absoluteFilePath(QStringLiteral("models")));
    const QString path = writeWhiteBackgroundSubject(dir);

    base::ConfigStore config(QStringLiteral("JanusPicTest"),
                             QStringLiteral("MattingThemeRefreshUi"));
    config.set(QStringLiteral("plugins/favorites/dbPath"),
               dir.absoluteFilePath(QStringLiteral("favorites.db")));
    core::CoreContext context(&base::Logger::instance(), &config);
    context.registerBuiltinImageSources();

    ui::MainWindow window(&context);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&context);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = context.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(context.navigator()->setCurrent(path));
    QVERIFY(context.document()->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* removeBackground = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (removeBackground = findPluginActionByText(
             &window, QStringLiteral("抠图 / 移除背景"))) != nullptr,
        5000);
    removeBackground->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("mattingDialog"))) != nullptr
            && dlg->isVisible(),
        5000);
    auto* canvas = dlg->findChild<QWidget*>(QStringLiteral("mattingCanvas"));
    QVERIFY(canvas);

    const QColor lightStage = uikit::tokenColor(plugin::ThemeToken::Stage, plugin::ThemeMode::Light);
    const QColor darkStage = uikit::tokenColor(plugin::ThemeToken::Stage, plugin::ThemeMode::Dark);
    QTRY_COMPARE(canvas->grab().toImage().pixelColor(2, 2), lightStage);

    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Dark, plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_COMPARE(canvas->grab().toImage().pixelColor(2, 2), darkStage);

    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Light, plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_COMPARE(canvas->grab().toImage().pixelColor(2, 2), lightStage);

    dlg->close();
    plugins.unloadAll();
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MattingPluginUi) {
    QApplication application(argc, argv);
    MattingPluginUiTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "MattingPluginUiTest.moc"
