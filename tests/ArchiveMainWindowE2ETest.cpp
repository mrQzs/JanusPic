// F21 片3:压缩包直读 MainWindow 端到端(设计 §3.3/§4 片3)。真实 MainWindow +
// 真实后台抽取池(无注入),.cbz fixture 内嵌真 PNG(libarchive write 现生成)。
// 验:openImage(.cbz)→archive 模式→首图显示;破坏性动作禁用;标题带包名;
// 无图档报错不开。offscreen 离线可测(先例 MainWindowUrlOpen)。
#include "janus/ui/MainWindow.h"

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
#include <QImage>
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
    ok = ok && archive_write_open_filename(a, path.toLocal8Bit().constData()) == ARCHIVE_OK;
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

QTEST_MAIN(ArchiveMainWindowE2ETest)
#include "ArchiveMainWindowE2ETest.moc"
