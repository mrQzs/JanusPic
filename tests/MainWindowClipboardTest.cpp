// 片F3(P30):剪贴板互通端到端测试。复制走显示帧(含已应用编辑,与保存
// 链路同源),粘贴支持位图(截图)与文件/目录 URL(位图落临时 PNG 走常规
// 打开)。真实 MainWindow + 临时目录真实文件,先例 MainWindowFileOpsTest。
// 注意:用例读写的是进程可见的真实剪贴板(Windows 桌面/offscreen 均为
// 全局或进程内单例),cleanup 统一清空避免跨用例串扰。
#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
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

    // 片F3a Codex 复核补充:抢键守卫与边界
    void copyYieldsToFocusedEditorSelection();
    void pasteYieldsToFocusedEditorWhenTextPresent();
    void copyImageNormalizesDepthAndAlpha();
    void pasteTwiceYieldsDistinctFiles();
    void pasteSkipsMissingUrlAndOpensNext();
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

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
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

// Ctrl+V 粘贴位图(截图场景):落临时区 JanusPic/clipboard/export-* 下 PNG,
// 走常规打开流程(currentPath 指向落盘文件,尺寸与像素一致,另存/撤销链路可用)。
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
                 .contains(QDir::cleanPath(QStringLiteral("JanusPic/clipboard/export-"))),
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

    // 片F11(Codex 复核):纯文本乐观启用粘贴(能否打开推迟到触发时判定,
    // 避免 dataChanged 上取剪贴板数据阻塞 UI);无编辑焦点下触发非 URL 文本
    // 是 no-op,当前文档不受影响。
    QGuiApplication::clipboard()->setText(QStringLiteral("hello"));
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();
    QCOMPARE(ctx.document()->currentPath(), pathA);
}

// 片F3a:抢键让位(复制侧)。焦点文本框有选中文本时 Ctrl+C 让位给文本
// 复制;取消选中后再触发则复制图像——守卫按「是否真的在复制文字」判定,
// 避免焦点恰在内嵌编辑框(步进器等)时静默吞动作。
void MainWindowClipboardTest::copyYieldsToFocusedEditorSelection() {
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

    QAction* copyAct = findActionByName(window, QStringLiteral("actEditCopyImage"));
    QVERIFY(copyAct);
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);

    auto* edit = new QLineEdit(&window);   // 模拟查找栏等主窗内文本控件
    edit->setGeometry(4, 4, 120, 24);
    edit->show();
    window.activateWindow();
    edit->setFocus();
    QTRY_COMPARE_WITH_TIMEOUT(QApplication::focusWidget(),
                              static_cast<QWidget*>(edit), 5000);

    // 有选中文本:让位,剪贴板收到文本而非图像。
    edit->setText(QStringLiteral("选中让位"));
    edit->selectAll();
    QGuiApplication::clipboard()->clear();
    copyAct->trigger();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("选中让位"));
    QVERIFY(QGuiApplication::clipboard()->image().isNull());

    // 无选中:不让位,照常复制图像。
    edit->deselect();
    copyAct->trigger();
    QCOMPARE(QGuiApplication::clipboard()->image().size(), QSize(160, 120));
}

// 片F3a:抢键让位(粘贴侧)。剪贴板同时携带文本与 URL(如本应用「复制
// 文件」的产物)且焦点在文本框:让位贴文本,不打开文件、当前文档不变。
void MainWindowClipboardTest::pasteYieldsToFocusedEditorWhenTextPresent() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    auto* mime = new QMimeData;   // 等价「复制文件」产物:urls + 文本路径
    mime->setUrls({QUrl::fromLocalFile(pathB)});
    mime->setText(pathB);
    QGuiApplication::clipboard()->setMimeData(mime);

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);

    auto* edit = new QLineEdit(&window);
    edit->setGeometry(4, 4, 120, 24);
    edit->show();
    window.activateWindow();
    edit->setFocus();
    QTRY_COMPARE_WITH_TIMEOUT(QApplication::focusWidget(),
                              static_cast<QWidget*>(edit), 5000);

    pasteAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->text(), pathB, 5000);   // 文本进了文本框
    QCOMPARE(ctx.document()->currentPath(), pathA);          // 未打开 b.png
}

// 片F3a:复制位深/alpha 归一。半透明 ARGB 源:复制后保留 alpha(ARGB32);
// 16-bit 源(A1 管线解码为 RGBX64/RGBA64):复制后 8-bit 化,接收方按
// DIB 可读。
void MainWindowClipboardTest::copyImageNormalizesDepthAndAlpha() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());

    // 半透明 ARGB 源
    QImage argb(160, 120, QImage::Format_ARGB32);
    argb.fill(QColor(255, 0, 0, 128));
    const QString pathAlpha = dir.absoluteFilePath(QStringLiteral("alpha.png"));
    QVERIFY(argb.save(pathAlpha, "PNG"));

    // 16-bit 无 alpha 源
    QImage deep(160, 120, QImage::Format_RGBX64);
    deep.fill(QColor(30, 120, 220));
    const QString pathDeep = dir.absoluteFilePath(QStringLiteral("deep16.png"));
    QVERIFY(deep.save(pathDeep, "PNG"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* copyAct = findActionByName(window, QStringLiteral("actEditCopyImage"));
    QVERIFY(copyAct);

    QVERIFY(ctx.navigator()->setCurrent(pathAlpha));
    QVERIFY(ctx.document()->open(pathAlpha));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);
    // 等 UI 侧真正换帧:标题与 ImageView::setImage 同在 opened 事件槽里
    // 更新,标题到位即显示帧到位(复制优先取显示帧,不等会拿到旧帧)。
    QTRY_VERIFY_WITH_TIMEOUT(
        window.windowTitle().contains(QStringLiteral("alpha.png")), 5000);
    QGuiApplication::clipboard()->clear();
    copyAct->trigger();
    QImage copied = QGuiApplication::clipboard()->image();
    QVERIFY(copied.hasAlphaChannel());
    QCOMPARE(copied.format(), QImage::Format_ARGB32);
    QCOMPARE(copied.pixelColor(5, 5), QColor(255, 0, 0, 128));

    QVERIFY(ctx.document()->open(pathDeep));
    QTRY_VERIFY_WITH_TIMEOUT(
        ctx.document()->currentPath() == pathDeep
            && !ctx.document()->currentImage().isNull(), 5000);
    // 切换文档同样等 UI 换帧,否则复制拿到的是上一张的显示帧(见上)。
    QTRY_VERIFY_WITH_TIMEOUT(
        window.windowTitle().contains(QStringLiteral("deep16.png")), 5000);
    QGuiApplication::clipboard()->clear();
    copyAct->trigger();
    copied = QGuiApplication::clipboard()->image();
    // 关键承诺:8-bit 化 + 颜色不变。A1 管线可能以 RGBA64 表示不透明
    // 16-bit 图(alpha 位面全 255),复制侧按格式保守保留 alpha——接收方
    // 读 32bpp DIB 不受影响,故不强断言无 alpha。
    QCOMPARE(copied.depth(), 32);
    QVERIFY(copied.format() == QImage::Format_ARGB32
            || copied.format() == QImage::Format_RGB32);
    QCOMPARE(copied.pixelColor(5, 5), QColor(30, 120, 220));
}

// 片F3a:同秒连续粘贴两张不同截图,产物文件名互不覆盖(时间戳同则追加
// 序号),两份都在盘上且第二次打开的是第二张。
void MainWindowClipboardTest::pasteTwiceYieldsDistinctFiles() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);

    QImage first(100, 80, QImage::Format_RGB32);
    first.fill(QColor(40, 180, 90));
    QGuiApplication::clipboard()->setImage(first);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();
    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    const QString firstPath = doc->currentPath();

    QImage second(100, 80, QImage::Format_RGB32);
    second.fill(QColor(90, 90, 200));
    QGuiApplication::clipboard()->setImage(second);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(doc->currentPath() != firstPath
                                 && !doc->currentImage().isNull(), 5000);
    const QString secondPath = doc->currentPath();

    QVERIFY(QFile::exists(firstPath));    // 第一份未被覆盖
    QVERIFY(QFile::exists(secondPath));
    QCOMPARE(doc->currentImage().pixelColor(5, 5), QColor(90, 90, 200));

    doc->close();
    QVERIFY(QFile::remove(firstPath));
    QVERIFY(QFile::remove(secondPath));
}

// 片F3a:多 URL 粘贴跳过不存在项,打开首个真实存在的本地文件(轻量启用
// 态探测下,含失效 URL 的剪贴板也应可触发并正确落地)。
void MainWindowClipboardTest::pasteSkipsMissingUrlAndOpensNext() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));
    const QString missing = dir.absoluteFilePath(QStringLiteral("missing.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(missing), QUrl::fromLocalFile(pathB)});
    QGuiApplication::clipboard()->setMimeData(mime);

    QAction* pasteAct = findActionByName(window, QStringLiteral("actEditPaste"));
    QVERIFY(pasteAct);
    QTRY_VERIFY_WITH_TIMEOUT(pasteAct->isEnabled(), 5000);
    pasteAct->trigger();

    auto* doc = ctx.document();
    QTRY_COMPARE_WITH_TIMEOUT(doc->currentPath(), pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowClipboard, MainWindowClipboardTest)
#include "MainWindowClipboardTest.moc"
