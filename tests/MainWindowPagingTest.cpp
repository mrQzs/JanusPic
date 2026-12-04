// T8.2:多页 TIFF 翻页 UI(设计 T8 §2.4/§2.5/§5,四审过门)。
// 真实双页 TIFF 走 E2E 全链(命令→会话→opened→状态栏/画布);
// loading/error 的 page-aware 轻量分支与 applyImage 页闸用合成事件
// (invokeMethod onDocumentEvent)精准驱动——页级失败的真实解码路径
// 已由 tDocumentSession ⑩ 锁定,UI 层测分支行为本身。

#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QDialog>
#include <QAction>
#include <QDir>
#include <QImage>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantMap>

#include <tiffio.h>

#include <vector>

using namespace janus;

namespace {

struct Rgb { uint8_t r, g, b; };

void writeTiffDirectory(TIFF* tiff, uint32_t width, uint32_t height, Rgb color) {
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height);
    std::vector<uint8_t> row(size_t(width) * 3);
    for (uint32_t x = 0; x < width; ++x) {
        row[size_t(x) * 3 + 0] = color.r;
        row[size_t(x) * 3 + 1] = color.g;
        row[size_t(x) * 3 + 2] = color.b;
    }
    for (uint32_t y = 0; y < height; ++y)
        TIFFWriteScanline(tiff, row.data(), y, 0);
    TIFFWriteDirectory(tiff);
}

QString makeTwoPageTiff(const QDir& dir, const QString& name) {
    const QString path = dir.absoluteFilePath(name);
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "w");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "w");
#endif
    Q_ASSERT(tiff);
    writeTiffDirectory(tiff, 32, 24, {200, 30, 30});   // 页 0:红
    writeTiffDirectory(tiff, 32, 24, {30, 30, 200});   // 页 1:蓝
    TIFFClose(tiff);
    return path;
}

QString makePng(const QDir& dir, const QString& name) {
    QImage img(32, 24, QImage::Format_RGB32);
    img.fill(QColor(40, 160, 90));
    const QString path = dir.absoluteFilePath(name);
    img.save(path, "PNG");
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

QColor canvasPixel(core::IDocumentSession* doc) {
    return doc->currentImage()
        .convertToFormat(QImage::Format_RGBA8888)
        .pixelColor(2, 2);
}

}  // namespace

class MainWindowPagingTest : public QObject {
    Q_OBJECT
private slots:
    void pageUiFollowsMultiPageDocument();     // E2E:命令→会话→状态栏/画布
    void singlePageDisablesPaging();           // 单页:动作禁用/页段隐藏
    void pageLoadingAndErrorLightBranches();   // 合成:轻分支不清屏/恢复动作
    void applyGuardBlocksDuringPagePending();  // 合成:pending 页闸拒 apply
};

// E2E:双页 TIFF 开图→「下一页」→帧换页+状态栏 2/2+边界启停(不循环)。
void MainWindowPagingTest::pageUiFollowsMultiPageDocument() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString tiff = makeTwoPageTiff(QDir(tmp.path()), QStringLiteral("mp.tif"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* doc = ctx.document();
    QVERIFY(doc);

    auto* prev = window.findChild<QAction*>(QStringLiteral("actPrevPage"));
    auto* next = window.findChild<QAction*>(QStringLiteral("actNextPage"));
    QVERIFY(prev && next);
    QVERIFY(!prev->isEnabled());
    QVERIFY(!next->isEnabled());

    window.openImage(tiff);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), tiff, 5000);
    QCOMPARE(doc->pageCount(), 2);
    QCOMPARE(doc->currentPage(), 0);
    QCOMPARE(canvasPixel(doc), QColor(200, 30, 30, 255));
    QVERIFY(!prev->isEnabled());   // 首页:上一页禁用(不循环)
    QVERIFY(next->isEnabled());

    next->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(doc->currentPage(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPageForTest(), 1, 5000);
    QCOMPARE(canvasPixel(doc), QColor(30, 30, 200, 255));
    QVERIFY(prev->isEnabled());
    QVERIFY(!next->isEnabled());   // 末页:下一页禁用

    prev->trigger();               // 翻回:缓存命中同步
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPageForTest(), 0, 5000);
    QCOMPARE(canvasPixel(doc), QColor(200, 30, 30, 255));
    QVERIFY(next->isEnabled());
}

// 单页文档:翻页动作恒禁用(命令面板/快捷键无效),页段隐藏。
void MainWindowPagingTest::singlePageDisablesPaging() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString png = makePng(QDir(tmp.path()), QStringLiteral("single.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    window.openImage(png);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), png, 5000);

    auto* prev = window.findChild<QAction*>(QStringLiteral("actPrevPage"));
    auto* next = window.findChild<QAction*>(QStringLiteral("actNextPage"));
    QVERIFY(prev && next);
    QVERIFY(!prev->isEnabled());
    QVERIFY(!next->isEnabled());
    QCOMPARE(ctx.document()->pageCount(), 1);
}

// 合成事件驱动轻量分支:翻页 loading 不清画布仅禁动作;页级 error 恢复
// 动作/画布保留/无错误态(设计 §2.4;真实解码路径由 tDocumentSession 锁)。
void MainWindowPagingTest::pageLoadingAndErrorLightBranches() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString tiff = makeTwoPageTiff(QDir(tmp.path()), QStringLiteral("lb.tif"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    window.openImage(tiff);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), tiff, 5000);
    QVERIFY(window.canvasHasImageForTest());

    // 翻页 loading(带 page):画布保留、pending 置位、无 150ms 清屏路径。
    QVariantMap loading{{QStringLiteral("path"), tiff}, {QStringLiteral("page"), 1}};
    loading.insert(QStringLiteral("revision"), QVariant::fromValue(ctx.document()->stateRevision()));
    QVERIFY(QMetaObject::invokeMethod(
        &window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(janus::core::topics::kDocumentLoading)),
        Q_ARG(QVariantMap, loading)));
    QVERIFY(window.pagePendingForTest());
    QVERIFY(window.canvasHasImageForTest());        // 不清屏
    QVERIFY(!window.loadingStateVisibleForTest()); // 不走加载覆盖层
    QTest::qWait(200);                               // 越过 150ms 定时窗口
    QVERIFY(window.canvasHasImageForTest());         // 定时清屏未被挂上

    // 页级 error(带 page):pending 复位、画布保留、无错误覆盖层。
    QVariantMap err{{QStringLiteral("path"), tiff},
                    {QStringLiteral("page"), 1},
                    {QStringLiteral("message"), QStringLiteral("decode failed")}};
    err.insert(QStringLiteral("revision"), QVariant::fromValue(ctx.document()->stateRevision()));
    QVERIFY(QMetaObject::invokeMethod(
        &window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(janus::core::topics::kDocumentError)),
        Q_ARG(QVariantMap, err)));
    QVERIFY(!window.pagePendingForTest());
    QVERIFY(window.canvasHasImageForTest());
    QVERIFY(!window.loadingStateVisibleForTest());
}

// applyImage 页闸(设计 §2.5 三审中1):pending 窗口一律拒;error 复位后
// 旧页恢复可编辑;真翻页完成后新页可编辑(m_shownPage 同步)。
void MainWindowPagingTest::applyGuardBlocksDuringPagePending() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString tiff = makeTwoPageTiff(QDir(tmp.path()), QStringLiteral("gd.tif"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    window.openImage(tiff);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), tiff, 5000);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QImage patch(32, 24, QImage::Format_RGB32);
    patch.fill(QColor(250, 250, 40));

    QVERIFY(edit->applyImage(patch));   // 基线:正常态可编辑

    // 合成翻页 loading → pending 闸拒绝 apply(设计:pending 期 currentPage
    // 仍报旧页,(path,page) 守卫必然穿透,单点闸是最后防线)。
    QVariantMap loading{{QStringLiteral("path"), tiff}, {QStringLiteral("page"), 1}};
    loading.insert(QStringLiteral("revision"), QVariant::fromValue(ctx.document()->stateRevision()));
    QVERIFY(QMetaObject::invokeMethod(
        &window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(janus::core::topics::kDocumentLoading)),
        Q_ARG(QVariantMap, loading)));
    QVERIFY(!edit->applyImage(patch));

    // 页级 error 复位 pending → 旧页恢复可编辑。
    QVariantMap err{{QStringLiteral("path"), tiff},
                    {QStringLiteral("page"), 1},
                    {QStringLiteral("message"), QStringLiteral("decode failed")}};
    err.insert(QStringLiteral("revision"), QVariant::fromValue(ctx.document()->stateRevision()));
    QVERIFY(QMetaObject::invokeMethod(
        &window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(janus::core::topics::kDocumentError)),
        Q_ARG(QVariantMap, err)));
    QVERIFY(edit->applyImage(patch));

    // 真翻页完成后:shownPage 与会话页同步,新页可编辑。
    auto* next = window.findChild<QAction*>(QStringLiteral("actNextPage"));
    QVERIFY(next);
    QTimer::singleShot(0, &window, [&window] {
        auto* box = window.findChild<QDialog*>(QStringLiteral("unsavedEditsBox"));
        auto* discard = box ? box->findChild<QPushButton*>(QStringLiteral("discardEdits")) : nullptr;
        if (!discard) qFatal("Expected unsaved-edit confirmation");
        discard->click();
    });
    next->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPageForTest(), 1, 5000);
    QVERIFY(edit->applyImage(patch));
}

QTEST_MAIN(MainWindowPagingTest)
#include "MainWindowPagingTest.moc"
