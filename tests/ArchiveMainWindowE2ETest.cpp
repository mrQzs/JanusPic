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

    // 标题带压缩包名。
    QVERIFY2(window.windowTitle().contains(u"Comic.cbz"_s),
             qPrintable(window.windowTitle()));

    // 破坏性动作禁用(作用于临时副本语义错误,设计 §6.4);导出类仍可用。
    QVERIFY(act(window, u"actFileRename"_s));
    QVERIFY(!act(window, u"actFileRename"_s)->isEnabled());
    QVERIFY(!act(window, u"actFileMoveTo"_s)->isEnabled());
    QVERIFY(act(window, u"actFileCopyTo"_s)->isEnabled());   // 复制到文件夹=导出包外,允许
}

void ArchiveMainWindowE2ETest::noImageArchiveReportsErrorNotOpened() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = QDir(tmp.path()).absoluteFilePath(u"Empty.cbz"_s);
    QVERIFY(writeCbz(cbz, {{QByteArray("notes.txt"), QByteArray("only text")}}));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(cbz);
    QVERIFY(ctx.navigator()->isArchiveContext());
    // 抽取完成(无图)→ 报错、不开文档。
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 8000);
    QCOMPARE(ctx.navigator()->count(), 0);
    // 给事件处理器一轮机会后,文档仍未打开(或无图像)。
    QTest::qWait(50);
    QVERIFY(!(ctx.document()->isOpen() && !ctx.document()->currentImage().isNull()));
}

QTEST_MAIN(ArchiveMainWindowE2ETest)
#include "ArchiveMainWindowE2ETest.moc"
