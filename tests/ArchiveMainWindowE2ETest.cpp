// F21 片3:压缩包直读 MainWindow 端到端(设计 §3.3/§4 片3)。真实 MainWindow +
// 真实后台抽取池(无注入),.cbz fixture 内嵌真 PNG(libarchive write 现生成)。
// 验:openImage(.cbz)→archive 模式→首图显示;破坏性动作禁用;标题带包名;
// 无图档报错不开。offscreen 离线可测(先例 MainWindowUrlOpen)。
#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>

#include <archive.h>
#include <archive_entry.h>

using namespace janus;
using namespace Qt::StringLiterals;

namespace {

QByteArray pngBytes(QColor c) {
    QImage img(32, 24, QImage::Format_RGB32);
    img.fill(c);
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return out;
}

// 生成 .cbz(libarchive write zip)。items:(名, 内容)。
bool writeCbz(const QString& path, const QVector<QPair<QByteArray, QByteArray>>& items) {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_zip(a) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    ok = ok && archive_write_open_filename_w(a, reinterpret_cast<const wchar_t*>(path.utf16())) == ARCHIVE_OK;
#else
    const QByteArray encodedPath = QFile::encodeName(path);
    ok = ok && archive_write_open_filename(a, encodedPath.constData()) == ARCHIVE_OK;
#endif
    for (const auto& [name, data] : items) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, name.constData());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, data.size());
        ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        if (ok && !data.isEmpty())
            ok = ok && archive_write_data(a, data.constData(), data.size())
                          == static_cast<la_ssize_t>(data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& def = {}) const override {
        return values.value(key, def);
    }
    void set(const QString& key, const QVariant& v) override { values.insert(key, v); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

QAction* act(ui::MainWindow& w, const QString& name) {
    return w.findChild<QAction*>(name);
}

}  // namespace

class ArchiveMainWindowE2ETest : public QObject {
    Q_OBJECT
private slots:
    void opensArchiveShowsFirstImageAndGuardsDestructive();
    void noImageArchiveReportsErrorNotOpened();
    void guardRestoresAfterSwitchingToNormalImage();
    void thumbnailClickWithinArchiveStaysInArchive();
    // F21 浏览器片4:工作台定位通道(id+displayPath 双凭;过滤挡道仍中)。
    void openPathInArchiveLocatesAndSurvivesFilter();
    // 片4 确认轮(中):坏图解码失败不得污染 m_lastOpenPath,同档快路存活。
    void badPageKeepsSameArchiveFastPath();
};

void ArchiveMainWindowE2ETest::opensArchiveShowsFirstImageAndGuardsDestructive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Comic.cbz"_s);
    QVERIFY(writeCbz(cbz, {
        {QByteArray("001.png"), pngBytes(QColor(220, 40, 40))},
        {QByteArray("002.png"), pngBytes(QColor(40, 40, 220))},
        {QByteArray("readme.txt"), QByteArray("nfo")},
    }));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(cbz);
    QVERIFY(ctx.navigator()->isArchiveContext());
    QCOMPARE(ctx.navigator()->archiveDisplayName(), u"Comic.cbz"_s);

    // 后台抽取 + 首图异步解码完成。
    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    // 首图 = 自然序首张 001.png(红),来自临时抽取文件。
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(220, 40, 40));
    QVERIFY(QFileInfo::exists(doc->currentPath()));
    QVERIFY(QFileInfo(doc->currentPath()).fileName() != u"Comic.cbz"_s);   // 是临时图非压缩包
    QCOMPARE(ctx.navigator()->count(), 2);                                  // txt 过滤

    // 标题「包名 — 原条目名」,去逻辑索引前缀(片3复审中2:不暴露 00000_ 前缀)。
    QTRY_VERIFY_WITH_TIMEOUT(window.windowTitle().contains(u"Comic.cbz"_s), 3000);
    QVERIFY2(window.windowTitle().contains(u"Comic.cbz"_s), qPrintable(window.windowTitle()));
    QVERIFY2(window.windowTitle().contains(u"— 001.png"_s), qPrintable(window.windowTitle()));
    QVERIFY2(!window.windowTitle().contains(u"00000_"_s), qPrintable(window.windowTitle()));

    // 破坏性动作禁用(作用于临时副本语义错误,设计 §6.4);导出类仍可用。
    QVERIFY(act(window, u"actFileRename"_s));
    QVERIFY(!act(window, u"actFileRename"_s)->isEnabled());
    QVERIFY(!act(window, u"actFileMoveTo"_s)->isEnabled());
    QVERIFY(act(window, u"actFileCopyTo"_s)->isEnabled());   // 复制到文件夹=导出包外,允许

    // 会话恢复持久化**压缩包路径**而非临时页(片3复审高2)。
    QCOMPARE(cfg.values.value(u"session/lastDocument"_s).toString(), cbz);

    // B8-04:停在封面 → 画布右上角书册信息卡;没读过就没有「继续」;状态栏写包名。
    auto* card = window.findChild<QFrame*>(u"bookInfoCard"_s);
    QVERIFY(card);
    QTRY_VERIFY(!card->isHidden());
    QVERIFY(window.findChild<QPushButton*>(u"bookContinue"_s)->isHidden());
    QVERIFY(window.findChild<QPushButton*>(u"bookRead"_s));
    QVERIFY2(window.statusBar()->currentMessage().contains(u"Comic.cbz"_s),
             qPrintable(window.statusBar()->currentMessage()));
}

// 先开普通图,再开无图压缩包:旧图关闭(不残留可被破坏性操作)+ 状态栏报错。
void ArchiveMainWindowE2ETest::noImageArchiveReportsErrorNotOpened() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    // 普通图片。
    const QString png = QDir(tmp.path()).absoluteFilePath(u"plain.png"_s);
    { QImage im(20, 20, QImage::Format_RGB32); im.fill(QColor(10, 200, 10));
      QVERIFY(im.save(png, "PNG")); }
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Empty.cbz"_s);
    QVERIFY(writeCbz(cbz, {{QByteArray("notes.txt"), QByteArray("only text")}}));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(png);
    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);

    window.openImage(cbz);                       // 切到无图压缩包
    QVERIFY(ctx.navigator()->isArchiveContext());
    QVERIFY(!doc->isOpen());                      // 旧普通图已关(片3复审高1:不残留)
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 8000);
    QCOMPARE(ctx.navigator()->count(), 0);
    QTest::qWait(50);
    QVERIFY(!(doc->isOpen() && !doc->currentImage().isNull()));   // 无图不开文档
    // 状态栏呈现错误(片3复审中1/中3):含压缩包名。
    QVERIFY2(window.statusBar()->currentMessage().contains(u"Empty.cbz"_s),
             qPrintable(window.statusBar()->currentMessage()));
    // B8-04:「跳到下一个」= 同文件夹里排在它后面的文件(包里没有可翻的页)。
    auto* skip = window.findChild<QPushButton*>(u"stateMsgSkip"_s);
    QVERIFY(skip);
    skip->click();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && QFileInfo(doc->currentPath()).fileName() == u"plain.png"_s,
                             5000);
}

// archive 护栏在切回普通图片后恢复(片3复审低1)。
void ArchiveMainWindowE2ETest::guardRestoresAfterSwitchingToNormalImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"C.cbz"_s);
    QVERIFY(writeCbz(cbz, {{QByteArray("001.png"), pngBytes(QColor(100, 100, 240))}}));
    const QString png = QDir(tmp.path()).absoluteFilePath(u"normal.png"_s);
    { QImage im(20, 20, QImage::Format_RGB32); im.fill(QColor(240, 100, 100));
      QVERIFY(im.save(png, "PNG")); }

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(cbz);
    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    QVERIFY(!act(window, u"actFileRename"_s)->isEnabled());   // archive:禁用

    window.openImage(png);                                    // 切回普通图片
    QVERIFY(!ctx.navigator()->isArchiveContext());
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    QVERIFY(act(window, u"actFileRename"_s)->isEnabled());    // 恢复启用
    QVERIFY(act(window, u"actFileMoveTo"_s)->isEnabled());
}

// 缩略图点击回传的是**临时页路径**,走 openPath;archive 模式下必须定位到该页、
// 保持 archive 模式(不退出/不销毁会话/不删临时目录),否则缩略图全消失+切图报错
// (手测发现的主 bug)。
void ArchiveMainWindowE2ETest::thumbnailClickWithinArchiveStaysInArchive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Nav.cbz"_s);
    QVector<QPair<QByteArray, QByteArray>> items;
    for (int i = 1; i <= 6; ++i)
        items.append({QString(u"%1.png"_s).arg(i, 3, 10, QChar('0')).toUtf8(),
                      pngBytes(QColor(30 * i, 90, 240 - 20 * i))});
    QVERIFY(writeCbz(cbz, items));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(cbz);
    auto* nav = ctx.navigator();
    auto* doc = ctx.document();
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    const QStringList entries = nav->entries();
    QCOMPARE(entries.size(), 6);
    const QString tempDir = QFileInfo(entries.at(0)).absolutePath();
    QVERIFY(QDir(tempDir).exists());

    // 模拟点第 5 张缩略图:openPath(临时页路径)。
    window.openImage(entries.at(4));
    QVERIFY2(nav->isArchiveContext(), "缩略图点击后退出了 archive 模式(bug)");
    QVERIFY2(QDir(tempDir).exists(), "临时目录被删(bug:缩略图消失根因)");
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 5000);
    QCOMPARE(QFileInfo(doc->currentPath()).fileName().mid(6), u"005.png"_s);   // 定位到第 5 页
    QCOMPARE(nav->count(), 6);                        // 条目未变(未把临时目录当普通目录重扫)
    // 工作流复审中:缩略图跳页后,会话恢复/最近文件仍记**压缩包路径**而非临时页
    //(m_lastOpenPath 不被包内跳页污染)。
    QCOMPARE(cfg.values.value(u"session/lastDocument"_s).toString(), cbz);
}

// F21 浏览器片4:openPathInArchive 双凭定位。含二审高1 条件——viewer 预置
// 「使目标不可见」的名称过滤后定位仍成功(目标恰可见会假绿);失配回退首图。
void ArchiveMainWindowE2ETest::openPathInArchiveLocatesAndSurvivesFilter() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Loc.cbz"_s);
    QVector<QPair<QByteArray, QByteArray>> items;
    for (int i = 1; i <= 5; ++i)
        items.append({QString(u"ch01/%1.png"_s).arg(i, 3, 10, QChar('0')).toUtf8(),
                      pngBytes(QColor(40 * i, 80, 200 - 30 * i))});
    QVERIFY(writeCbz(cbz, items));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* nav = ctx.navigator();
    auto* doc = ctx.document();

    // 预置「使目标不可见」的过滤(残留自上一上下文的场景;archive seed 不清
    // 过滤,一审高1 前提)。目标=第 3 条(003),过滤只匹配 001。
    nav->setNameFilter(u"001"_s);
    window.openPathInArchive(cbz, 2, u"ch01/003.png"_s);
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    QVERIFY(nav->isArchiveContext());
    QCOMPARE(QFileInfo(doc->currentPath()).fileName().mid(6), u"003.png"_s);
    QVERIFY(nav->nameFilter().isEmpty());   // 过滤让位于显式跳转(原子定位契约)

    // 同档已加载:再定位第 5 条 → 立即路径(片4 复核中2:断言**未发起重扫**
    // 且仍是同一会话临时目录——重抽实现会换目录+isScanning 为真)。
    const QString tempDir = QFileInfo(doc->currentPath()).absolutePath();
    window.openPathInArchive(cbz, 4, u"ch01/005.png"_s);
    QVERIFY(!nav->isScanning());                       // 立即路径:零重抽
    QCOMPARE(QFileInfo(nav->currentPath()).absolutePath(), tempDir);   // 同会话
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo(doc->currentPath()).fileName().mid(6) == u"005.png"_s, 8000);
    QVERIFY(nav->isArchiveContext());

    // displayPath 失配(档案已变语义)→ 回退首图,不报错不退出模式。
    window.openPathInArchive(cbz, 1, u"ch01/zzz-wrong.png"_s);
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    QVERIFY(nav->isArchiveContext());
    QCOMPARE(QFileInfo(doc->currentPath()).fileName().mid(6), u"001.png"_s);
}

// 片4 确认轮(中):归档含坏图——定位到坏页解码失败(kDocumentError 的
// errPath=临时抽取页)后,再请求同档有效页必须仍走快路(零重扫、同一会话
// 目录)——m_lastOpenPath 归档态不得被临时路径污染。
void ArchiveMainWindowE2ETest::badPageKeepsSameArchiveFastPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Bad.cbz"_s);
    QVERIFY(writeCbz(cbz, {
        {QByteArray("ch/001.png"), pngBytes(QColor(200, 40, 40))},
        {QByteArray("ch/002.png"), QByteArray("definitely-not-a-png")},   // 坏页
        {QByteArray("ch/003.png"), pngBytes(QColor(40, 200, 40))},
    }));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* nav = ctx.navigator();
    auto* doc = ctx.document();

    // 定位到坏页:抽取完成后打开 002 解码失败(错误态,不崩)。
    window.openPathInArchive(cbz, 1, u"ch/002.png"_s);
    QTRY_VERIFY_WITH_TIMEOUT(nav->isArchiveContext() && !nav->isScanning(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo(nav->currentPath()).fileName().mid(6) == u"002.png"_s, 8000);
    QTest::qWait(150);   // 让解码失败的 kDocumentError 走完(errPath=临时页)
    const QString tempDir = QFileInfo(nav->currentPath()).absolutePath();

    // 再请求同档有效页:快路存活(零重扫+同会话),003 正常打开。
    window.openPathInArchive(cbz, 2, u"ch/003.png"_s);
    QVERIFY(!nav->isScanning());                       // 未被污染击穿(确认轮中)
    QCOMPARE(QFileInfo(nav->currentPath()).absolutePath(), tempDir);
    QTRY_VERIFY_WITH_TIMEOUT(doc->isOpen() && !doc->currentImage().isNull(), 8000);
    QCOMPARE(QFileInfo(doc->currentPath()).fileName().mid(6), u"003.png"_s);
}

QTEST_MAIN(ArchiveMainWindowE2ETest)
#include "ArchiveMainWindowE2ETest.moc"
