#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeStyleSheet.h"   // S-MAIN:真 QSS 字号命中断言
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDir>
#include <QDockWidget>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QToolButton>
#include <QLineEdit>
#include <QListView>
#include <QMimeData>
#include <QPixmap>
#include <QTemporaryDir>
#include <QUrl>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(220, 0, 200)) {
    QImage image(200, 150, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

QListView* thumbnailView(ui::MainWindow& window) {
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    if (!dock) return nullptr;
    return dock->findChild<QListView*>();
}

void dropLocalPath(QWidget& target, const QString& path) {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &enter);
    QDropEvent event(QPointF(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &event);
}

QString cannotOpenText() {
    // 设计稿错误态标题「无法显示这张图片」（P24 空态与加载态）。
    return QString::fromUtf8(
        "\xE6\x97\xA0\xE6\xB3\x95\xE6\x98\xBE\xE7\xA4\xBA"
        "\xE8\xBF\x99\xE5\xBC\xA0\xE5\x9B\xBE\xE7\x89\x87");
}

}  // namespace

class MainWindowThumbTest : public QObject {
    Q_OBJECT
private slots:
    void thumbnailStripLaysOutAndLoads();
    void thumbnailShowsFileNameAndTooltip();
    void errorClearsLoadingPlaceholder();
    void openingBrokenImageClearsPreviousThumbnails();
    void openingEmptyFolderClearsPreviousThumbnails();
    void findBarFiltersThumbnails();
    // S-MAIN 坞控制条形态(新稿 .dock-controls):领字+行造型+文件浏览入口。
    void dockControlsCarryMainChromeForm();
};

void MainWindowThumbTest::thumbnailStripLaysOutAndLoads() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 3; ++i) {
        paths << writeImage(dir, QStringLiteral("p%1.png").arg(i));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(paths.first());
    QVERIFY(ctx.document()->open(paths.first()));

    QTRY_VERIFY_WITH_TIMEOUT(model->rowCount() > 0, 3000);
    QCOMPARE(model->rowCount(), 3);

    const QModelIndex i0 = model->index(0, 0);
    QTRY_VERIFY_WITH_TIMEOUT(view->visualRect(i0).width() > 0, 2000);
    QVERIFY(view->visualRect(i0).height() > 0);
    QTRY_VERIFY_WITH_TIMEOUT(!model->data(i0, Qt::DecorationRole).value<QPixmap>().isNull(), 5000);
}

void MainWindowThumbTest::thumbnailShowsFileNameAndTooltip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeImage(dir, QStringLiteral("very-long-file-name-with-format.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbNameTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 3000);

    const QModelIndex idx = model->index(0, 0);
    const QString fileName = QFileInfo(path).fileName();
    QCOMPARE(model->data(idx, Qt::DisplayRole).toString(), fileName);
    QCOMPARE(model->data(idx, Qt::ToolTipRole).toString(), fileName);
}

void MainWindowThumbTest::errorClearsLoadingPlaceholder() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString broken = dir.absoluteFilePath(QStringLiteral("broken.png"));
    { QFile f(broken); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a real png"); }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWErrTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // 错误态由 StateView 承载（替代旧的 ImageView 文本占位）。
    QLabel* errTitle = window.findChild<QLabel*>(QStringLiteral("stateErrorTitle"));
    QLabel* errBox   = window.findChild<QLabel*>(QStringLiteral("stateErrBox"));
    QVERIFY(errTitle);
    QVERIFY(errBox);

    QVERIFY(ctx.document()->open(broken));
    QTRY_VERIFY_WITH_TIMEOUT(errBox->isVisible(), 5000);
    QCOMPARE(errTitle->text(), cannotOpenText());
    // B3-11:文件路径在路径胶囊里(明细框写原因 / 格式 / 大小)。
    bool pathShown = false;
    for (auto* l : window.findChildren<QLabel*>(QStringLiteral("stateErrPath")))
        if (l->isVisible() && l->text().contains(QStringLiteral("broken.png"))) pathShown = true;
    QVERIFY(pathShown);
}

void MainWindowThumbTest::openingBrokenImageClearsPreviousThumbnails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));
    const QString broken = dir.absoluteFilePath(QStringLiteral("broken.png"));
    { QFile f(broken); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a real png"); }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbBrokenClear"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 3000);

    QVERIFY(ctx.navigator()->setCurrent(broken));
    QVERIFY(ctx.document()->open(broken));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 0, 5000);
}

void MainWindowThumbTest::openingEmptyFolderClearsPreviousThumbnails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));
    QVERIFY(dir.mkdir(QStringLiteral("empty")));
    const QString emptyDir = dir.absoluteFilePath(QStringLiteral("empty"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbEmptyClear"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 3000);

    dropLocalPath(window, emptyDir);
    // T9.2:目录 seed 异步受理,空态清理在 scanCompleted 事件后达成。
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 0, 5000);
}

// P04：Ctrl+F 搜索栏按文件名过滤缩略图条；清空后恢复完整列表。
void MainWindowThumbTest::findBarFiltersThumbnails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("cat-1.png"));
    writeImage(dir, QStringLiteral("cat-2.png"));
    writeImage(dir, QStringLiteral("dog-1.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWFindBar"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(dir.absoluteFilePath("dog-1.png"));
    QVERIFY(ctx.document()->open(dir.absoluteFilePath("dog-1.png")));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 3000);

    // 触发 Ctrl+F 对应的动作，唤出搜索栏
    QAction* findAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>())
        if (a->text().startsWith(QStringLiteral("查找文件名"))) { findAct = a; break; }
    QVERIFY(findAct);
    findAct->trigger();

    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    QVERIFY(edit);
    QVERIFY(edit->isVisible());

    edit->setText(QStringLiteral("cat"));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 2000);

    auto* countLabel = window.findChild<QLabel*>(QStringLiteral("findCountLabel"));
    QVERIFY(countLabel);
    QCOMPARE(countLabel->text(), QStringLiteral("2 / 3"));

    // 清空过滤 → 恢复完整列表
    edit->clear();
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 2000);
}

// S-MAIN 坞控制条形态(新稿 uploads/app.css .dock-controls):行容器带
// janusDockControls 造型属性、领字「缩略图栏」在场,尾端「文件浏览」入口
// 与 文件▸浏览… 同链发 browseRequested。
void MainWindowThumbTest::dockControlsCarryMainChromeForm() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("MWThumbChrome"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* label =
        window.findChild<QLabel*>(QStringLiteral("dockControlsLabel"));
    QVERIFY(label);
    QCOMPARE(label->text(), QStringLiteral("缩略图栏"));
    QCOMPARE(label->property("janusRole").toString(),
             QStringLiteral("dockLabel"));
    QWidget* controls = label->parentWidget();
    QVERIFY(controls);
    QVERIFY(controls->property("janusDockControls").toBool());

    auto* browse =
        window.findChild<QToolButton*>(QStringLiteral("dockBrowseBtn"));
    QVERIFY(browse);
    QVERIFY(browse->property("janusMiniSel").toBool());
    QCOMPARE(browse->text(), QStringLiteral("文件浏览"));
    QVERIFY(!browse->icon().isNull());   // 文件夹图标已随 retint 装上
    QSignalSpy spy(&window, SIGNAL(browseRequested()));
    QVERIFY(spy.isValid());
    browse->click();
    QCOMPARE(spy.count(), 1);            // 与 文件▸浏览… 同链

    // 复核修正(中4/低4,真 QSS 命中而非属性字符串):领字与状态栏常驻段应
    // 落 xs,#sbMono 保等宽族(全局族名曾把它压掉)。offscreen 下像素口径
    // 依 DPI 解析,不锚常数——与同 QSS 下的基准字号标签作相对比较。
    qApp->setStyleSheet(janus::uikit::generateStyleSheet(
        janus::plugin::ThemeMode::Light, janus::plugin::ThemeAccent::Viewer));
    QTest::qWait(50);   // 全局 QSS repolish 级联收敛
    // B3-09:领字「缩略图栏」是 600 字重的正文色(不再是 xs 弱色);「缩略图大小」小字去掉,
    // 名字留在尺寸步进器的读屏名上。
    label->ensurePolished();
    QVERIFY(label->font().weight() >= QFont::DemiBold);
    for (auto* l : window.findChildren<QLabel*>())
        QVERIFY(l->text() != QStringLiteral("缩略图大小"));
    auto* mono = window.findChild<QLabel*>(QStringLiteral("sbMono"));
    QVERIFY(mono);
    mono->ensurePolished();
    QVERIFY2(mono->fontMetrics().height() <= label->fontMetrics().height(),
             "状态栏常驻段应命中 xs 字号(不大于正文字号的领字)");
    // offscreen 字体库常把等宽族解析到兜底族(fixedPitch 不可靠)——断言
    // QSS 请求族已落到控件字体(#sbMono 段命中即全局族名未再压掉)。
    const QString monoFam = mono->font().family();
    QVERIFY2(monoFam.contains(QStringLiteral("Mono"))
                 || monoFam.contains(QStringLiteral("Consolas")),
             qPrintable(QStringLiteral("sbMono 字体族应为等宽请求族,实为 %1")
                            .arg(monoFam)));
    qApp->setStyleSheet(QString());      // 撤全局 QSS,不污染后续用例
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowThumb) {
    QApplication app(argc, argv);
    MainWindowThumbTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "MainWindowThumbTest.moc"
