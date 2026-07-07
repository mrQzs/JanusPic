// 片F3(P30):剪贴板互通端到端测试。复制走显示帧(含已应用编辑,与保存
// 链路同源),粘贴支持位图(截图)与文件/目录 URL(位图落临时 PNG 走常规
// 打开)。真实 MainWindow + 临时目录真实文件,先例 MainWindowFileOpsTest。
// 注意:用例读写的是进程可见的真实剪贴板(Windows 桌面/offscreen 均为
// 全局或进程内单例),cleanup 统一清空避免跨用例串扰。
#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(30, 120, 220)) {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> values;
};

QAction* findActionByName(janus::ui::MainWindow& window, const QString& objectName) {
    return window.findChild<QAction*>(objectName);
}

}  // namespace

class MainWindowClipboardTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup();

    // 复制侧
    void copyImagePutsCurrentFrameOnClipboard();
    void copyImageReflectsAppliedEdit();
    void copyFileActionPutsFileUrl();

    // 粘贴侧
    void pasteImageOpensAsTempPng();
    void pasteFileUrlOpensThatFile();
    void pasteDirUrlEntersFolder();
    void pasteUnusableClipboardDisablesAndKeepsDocument();
};

// 每用例收尾清空剪贴板:既隔离用例,也尽量少残留到开发机桌面。
void MainWindowClipboardTest::cleanup() {
    QGuiApplication::clipboard()->clear();
}

// Ctrl+C 复制图像:无文档时置灰;打开后启用,复制内容与当前帧一致。
void MainWindowClipboardTest::copyImagePutsCurrentFrameOnClipboard() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* copyAct = findActionByName(window, QStringLiteral("actEditCopyImage"));
    QVERIFY2(copyAct, "编辑菜单缺少复制图像动作(actEditCopyImage)");
    QCOMPARE(copyAct->shortcut(), QKeySequence(QKeySequence::Copy));
    QVERIFY(!copyAct->isEnabled());   // 未开文档:置灰

    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);

    QGuiApplication::clipboard()->clear();
    copyAct->trigger();

    const QImage copied = QGuiApplication::clipboard()->image();
    QVERIFY(!copied.isNull());
    QCOMPARE(copied.size(), QSize(160, 120));
    QCOMPARE(copied.pixelColor(5, 5), QColor(30, 120, 220));
}

// 编辑后复制:经 IImageEditUiService::applyImage 换帧(与编辑插件同通道),
// 剪贴板应是编辑后的帧而非盘上原图——这是「复制含编辑效果」的核心承诺。
void MainWindowClipboardTest::copyImageReflectsAppliedEdit() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    auto* editSvc = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY2(editSvc, "ServiceLocator 缺少 IImageEditUiService");
    QImage edited(80, 60, QImage::Format_RGB32);
    edited.fill(QColor(200, 40, 40));
    QVERIFY(editSvc->applyImage(edited));

    QAction* copyAct = findActionByName(window, QStringLiteral("actEditCopyImage"));
    QVERIFY(copyAct);
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);
    QGuiApplication::clipboard()->clear();
    copyAct->trigger();

    const QImage copied = QGuiApplication::clipboard()->image();
    QCOMPARE(copied.size(), QSize(80, 60));
    QCOMPARE(copied.pixelColor(5, 5), QColor(200, 40, 40));
}

// Ctrl+Shift+C 复制文件:剪贴板携带当前文件 URL(资源管理器可粘贴为文件)。
void MainWindowClipboardTest::copyFileActionPutsFileUrl() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* copyFileAct = findActionByName(window, QStringLiteral("actEditCopyFile"));
    QVERIFY2(copyFileAct, "编辑菜单缺少复制文件动作(actEditCopyFile)");
    QCOMPARE(copyFileAct->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    QVERIFY(!copyFileAct->isEnabled());

    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(copyFileAct->isEnabled(), 5000);

    QGuiApplication::clipboard()->clear();
    copyFileAct->trigger();

    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(mime && mime->hasUrls());
    const auto urls = mime->urls();
    QCOMPARE(urls.size(), 1);
    QCOMPARE(QFileInfo(urls.first().toLocalFile()).canonicalFilePath(),
             QFileInfo(pathA).canonicalFilePath());
}

// Ctrl+V 粘贴位图(截图场景):落临时区 JanusPic/pasted 下 PNG,走常规打开
// 流程(currentPath 指向落盘文件,尺寸与像素一致,另存/撤销链路因此可用)。
void MainWindowClipboardTest::pasteImageOpensAsTempPng() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY2(pasteAct, "编辑菜单缺少粘贴动作(actEditPaste)");
    QCOMPARE(pasteAct->shortcut(), QKeySequence(QKeySequence::Paste));

    QImage shot(120, 90, QImage::Format_RGB32);
    shot.fill(QColor(40, 180, 90));
    QGuiApplication::clipboard()->setImage(shot);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);   // dataChanged 联动

    pasteAct->trigger();

    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    const QString openedPath = doc->currentPath();
    QVERIFY2(openedPath.endsWith(QStringLiteral(".png")),
             qPrintable(QStringLiteral("粘贴产物应为 PNG:") + openedPath));
    QVERIFY2(QDir::cleanPath(openedPath)
                 .startsWith(QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic/pasted"))),
             qPrintable(QStringLiteral("粘贴产物应落在临时区:") + openedPath));
    QVERIFY(QFile::exists(openedPath));
    QCOMPARE(doc->currentImage().size(), QSize(120, 90));
    QCOMPARE(doc->currentImage().pixelColor(5, 5), QColor(40, 180, 90));

    doc->close();
    QVERIFY(QFile::remove(openedPath));   // 收尾:不在临时区堆积测试产物
}

// Ctrl+V 粘贴文件 URL(资源管理器复制的文件):直接打开该文件。
void MainWindowClipboardTest::pasteFileUrlOpensThatFile() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(pathB)});
    QGuiApplication::clipboard()->setMimeData(mime);

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();

    auto* doc = ctx.document();
    QTRY_COMPARE_WITH_TIMEOUT(doc->currentPath(), pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
}

// Ctrl+V 粘贴目录 URL:与拖放目录同语义——建浏览上下文并打开目录内首图。
void MainWindowClipboardTest::pasteDirUrlEntersFolder() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("c.png"), QColor(90, 90, 200));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(dir.absolutePath())});
    QGuiApplication::clipboard()->setMimeData(mime);

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();

    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    QCOMPARE(QDir::cleanPath(QFileInfo(doc->currentPath()).absolutePath()),
             QDir::cleanPath(dir.absolutePath()));
}

// 不可用剪贴板(空/纯文本):粘贴置灰,触发为 no-op,当前文档不受影响。
void MainWindowClipboardTest::pasteUnusableClipboardDisablesAndKeepsDocument() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);

    QGuiApplication::clipboard()->clear();
    QTRY_VERIFY_WITH_TIMEOUT(!pasteAct->isEnabled(), 5000);
    pasteAct->trigger();   // 置灰动作:no-op
    QCOMPARE(ctx.document()->currentPath(), pathA);

    QGuiApplication::clipboard()->setText(QStringLiteral("hello"));
    QTRY_VERIFY_WITH_TIMEOUT(!pasteAct->isEnabled(), 5000);   // 纯文本亦不可粘贴
    QCOMPARE(ctx.document()->currentPath(), pathA);
}

QTEST_MAIN(MainWindowClipboardTest)
#include "MainWindowClipboardTest.moc"
