// 用户反馈修复:拖拽图片到窗口不生效。根因:中央控件 ImageView(QGraphicsView)
// 默认 acceptDrops=true,Qt 拖放目标解析自光标下控件向上走到第一个
// WA_AcceptDrops 即停——落在 ImageView,而其场景无人处理,dragEnter 被拒,
// MainWindow::dragEnterEvent/dropEvent 永远收不到。修复=ImageView 与其
// viewport 显式关闭 acceptDrops,让解析继续上行至 MainWindow 兜底。
#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFrame>
#include <QImage>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUrl>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name,
                   QColor color = QColor(30, 120, 220)) {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG"))
        qFatal("failed to write test image: %s", qPrintable(path));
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

}  // namespace

class MainWindowDropTest : public QObject {
    Q_OBJECT
private slots:
    void centralViewMustNotSwallowDrops();
    void dropTargetResolutionReachesWindow();
    void dropLocalFileOpensImage();
    void dragHoverHighlightsWelcomeDropzone();
};

// S-STATES 片4:拖入窗口时欢迎屏 dropzone 进入 dragOver 高亮态,离开/
// 落下即恢复(视觉反馈缺口;drop 处理链本身不动)。
void MainWindowDropTest::dragHoverHighlightsWelcomeDropzone() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("d.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* drop = window.findChild<QFrame*>(QStringLiteral("stateDropzone"));
    QVERIFY(drop);
    QVERIFY(!drop->property("dragOver").toBool());

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(src)});
    QDragEnterEvent enter(QPoint(200, 200), Qt::CopyAction, &mime,
                          Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &enter);
    QVERIFY(enter.isAccepted());
    QVERIFY(drop->property("dragOver").toBool());   // 拖入:高亮

    QDragLeaveEvent leave;
    QApplication::sendEvent(&window, &leave);
    QVERIFY(!drop->property("dragOver").toBool());  // 离开:恢复

    // 再拖入后落下:落下路径也须清高亮(此后照常走打开链)。
    QDragEnterEvent enter2(QPoint(200, 200), Qt::CopyAction, &mime,
                           Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &enter2);
    QVERIFY(drop->property("dragOver").toBool());
    QDropEvent dropEv(QPointF(200, 200), Qt::CopyAction, &mime,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &dropEv);
    QVERIFY(!drop->property("dragOver").toBool());
}

// 根因守卫:中央 ImageView 及其 viewport 不得认领拖放(QGraphicsView 默认
// acceptDrops=true 会截胡),否则 MainWindow 的拖放兜底永远不触发。
void MainWindowDropTest::centralViewMustNotSwallowDrops() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY2(window.acceptDrops(), "MainWindow 应保持 acceptDrops 兜底");
    auto* view = qobject_cast<QAbstractScrollArea*>(window.centralWidget());
    QVERIFY2(view, "中央控件应为 ImageView(滚动区)");
    QVERIFY2(!view->acceptDrops(),
             "ImageView 不得 acceptDrops:拖放目标解析会停在它身上,"
             "场景无人处理导致整个画布区拖不进图");
    QVERIFY2(!view->viewport()->acceptDrops(),
             "ImageView viewport 同理不得 acceptDrops");
}

// Codex 复核中级项:上面的属性守卫只看 ImageView 本体;真实拖放目标解析
// (QWidgetWindow::findDnDTarget)是自 childAt(光标位置) 沿父链向上取第一个
// acceptDrops 的控件。忠实复刻该语义:窗口中央光标下最深子件到 MainWindow
// 之间(欢迎态=StateView 层,开图态=viewport 层)不得有任何控件认领拖放,
// 否则兜底被截胡——防未来新增覆盖层无意间开 acceptDrops 复发此 bug。
void MainWindowDropTest::dropTargetResolutionReachesWindow() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("t.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const auto assertChainClean = [&window](const char* stage) {
        const QPoint center = window.centralWidget()->geometry().center();
        for (QWidget* w = window.childAt(center); w && w != &window;
             w = w->parentWidget()) {
            QVERIFY2(!w->acceptDrops(),
                     qPrintable(QStringLiteral("%1:%2(%3)不得认领拖放,"
                                               "会截胡 MainWindow 兜底")
                                    .arg(QLatin1String(stage),
                                         w->objectName(),
                                         QLatin1String(w->metaObject()->className()))));
        }
    };
    assertChainClean("欢迎态");                       // StateView 覆盖层链

    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    assertChainClean("开图态");                       // viewport/画布链
}

// MainWindow drop 处理器行为(非完整端到端:sendEvent 直达,绕过了真实
// 目标解析——那一段由上面两用例守住):携带本地图片 URL 的拖放事件送达
// MainWindow → 经 openIncomingTarget 打开该图(像素一致)。
void MainWindowDropTest::dropLocalFileOpensImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("dropped.png"),
                                   QColor(30, 120, 220));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(src)});
    const QPoint center = window.rect().center();
    QDragEnterEvent enter(center, Qt::CopyAction, &mime, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(&window, &enter);
    QVERIFY2(enter.isAccepted(), "MainWindow 应接受带 URL 的拖入");

    QDropEvent drop(center, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &drop);

    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentPath(), src);
    QCOMPARE(doc->currentImage().pixelColor(5, 5), QColor(30, 120, 220));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowDrop, MainWindowDropTest)
#include "MainWindowDropTest.moc"
