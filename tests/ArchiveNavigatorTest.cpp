// F21 片2:DirectoryNavigator archive 模式(设计 §3.2/§4 片2)。直编 nav+extractor+
// session(JANUS_HAS_LIBARCHIVE=1),注入 ScanExecutor 定序 + 测试内生成 zip fixture。
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"   // topics::kDirectoryScanCompleted
#include "janus/core/IImageSource.h"
#include "DirectoryNavigator.h"
#include "ArchiveSession.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

#include <archive.h>
#include <archive_entry.h>

#include <functional>
#include <memory>
#include <utility>

using namespace janus;
using namespace Qt::StringLiterals;

namespace {

struct ZipItem { QByteArray name; QByteArray data; };

bool writeZip(const QString& zipPath, const QVector<ZipItem>& items) {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_zip(a) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    ok = ok && archive_write_open_filename_w(a, reinterpret_cast<const wchar_t*>(zipPath.utf16())) == ARCHIVE_OK;
#else
    const QByteArray encodedZipPath = QFile::encodeName(zipPath);
    ok = ok && archive_write_open_filename(a, encodedZipPath.constData()) == ARCHIVE_OK;
#endif
    for (const ZipItem& it : items) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, it.name.constData());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, it.data.size());
        ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        if (ok && !it.data.isEmpty())
            ok = ok && archive_write_data(a, it.data.constData(), it.data.size())
                          == static_cast<la_ssize_t>(it.data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}

// 桩 registry:供图片扩展名(archive 抽取据此过滤图片条目)。
class ImgRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override { return nullptr; }
    QStringList supportedExtensions() const override {
        return {u"jpg"_s, u"jpeg"_s, u"png"_s, u"webp"_s};
    }
    QStringList sourceNames() const override { return {}; }
};

// 持任务执行器:按序放行,不赌 sleep(先例 DirectoryNavigatorTest HeldExecutor)。
struct HeldExecutor {
    QList<std::function<void()>> held;
    core::DirectoryNavigator::ScanExecutor executor() {
        return [this](std::function<void()> t) { held << std::move(t); };
    }
    void releaseAll() {
        const auto tasks = std::exchange(held, {});
        for (const auto& t : tasks) t();
    }
};

struct Harness {
    ImgRegistry      registry;
    plugin::EventBus bus;
    core::DirectoryNavigator nav{&registry, &bus};
    HeldExecutor     exec;
    int              completed = 0;
    QVariantMap      lastPayload;
    Harness() {
        nav.setScanExecutorForTest(exec.executor());
        bus.subscribe(QString::fromUtf8(core::topics::kDirectoryScanCompleted),
                      [this](const QVariantMap& p) { lastPayload = p; ++completed; });
    }
};

QString makeCbz(QTemporaryDir& tmp, const QString& name, const QVector<ZipItem>& items) {
    const QString p = QDir(tmp.path()).absoluteFilePath(name);
    return writeZip(p, items) ? p : QString();
}

}  // namespace

class ArchiveNavigatorTest : public QObject {
    Q_OBJECT
private slots:
    void entersArchiveModeAsyncThenFullList();
    void naturalOrderAndWrap();
    void switchingToDirectoryExitsArchiveMode();
    void refreshKeepsPositionNoRescan();
    void leaseKeepsTempAliveAfterNavigatorGone();
    void noImageArchivePublishesStatus();
    // 片2 Codex 复审补测
    void refreshDuringScanDoesNotCancel();
    void archiveWildcardFilterUsesLogicalName();
    void staleArchiveSwitchDiscarded();
    void setCurrentToArchiveEntryStaysInArchive();
    // F21 浏览器片1:setCurrentArchiveEntry 双凭原子定位(设计 §3.2)
    void locateByIdWithDisplayPath();
    void locateClearsBlockingFilter();
    void locateWrongDisplayPathRefusedStateUnchanged();
    void locateOutOfRangeAndNonArchiveRefused();
    void locateAcceptsBackslashExpected();
    void largeArchiveConcurrentSwitchCancelsAndCleansTempDir();
    void zipArchivePublishesFirstPageReadyBeforeScanCompletes();
};

// ① setCurrent(cbz):同步 archive 模式受理、扫描中 entries 空;放行后全量+定位。
void ArchiveNavigatorTest::entersArchiveModeAsyncThenFullList() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"Comic.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("bb")},
        {QByteArray("notes.txt"), QByteArray("skip")},
    });
    QVERIFY(!cbz.isEmpty());

    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    QVERIFY(h.nav.isArchiveContext());
    QVERIFY(h.nav.isScanning());
    QCOMPARE(h.nav.archiveDisplayName(), u"Comic.cbz"_s);
    QCOMPARE(h.nav.count(), 0);                 // 扫描窗口 entries 空

    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.completed, 1);
    QCOMPARE(h.nav.count(), 2);                 // 仅 2 图(txt 过滤)
    QVERIFY(h.lastPayload.value(u"archive"_s).toBool());
    QCOMPARE(h.lastPayload.value(u"archiveStatus"_s).toInt(),
             int(core::ArchiveOpenStatus::Ok));
    // currentPath 为真实存在的临时文件。
    QVERIFY(QFileInfo::exists(h.nav.currentPath()));
    QCOMPARE(QFileInfo(h.nav.currentPath()).fileName().mid(6), u"001.jpg"_s); // <5位id>_001.jpg
}

// ② 自然名序(物理乱序 010/002/001 → 视图 001,002,010)+ 环绕。
void ArchiveNavigatorTest::naturalOrderAndWrap() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"m.cbz"_s, {
        {QByteArray("010.jpg"), QByteArray("ten")},
        {QByteArray("002.jpg"), QByteArray("two")},
        {QByteArray("001.jpg"), QByteArray("one")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    QCOMPARE(h.nav.count(), 3);
    const QStringList es = h.nav.entries();
    QCOMPARE(QFileInfo(es[0]).fileName().mid(6), u"001.jpg"_s);
    QCOMPARE(QFileInfo(es[1]).fileName().mid(6), u"002.jpg"_s);
    QCOMPARE(QFileInfo(es[2]).fileName().mid(6), u"010.jpg"_s);
    // 首图=001;previous 环绕到 010。
    QCOMPARE(QFileInfo(h.nav.currentPath()).fileName().mid(6), u"001.jpg"_s);
    QCOMPARE(QFileInfo(h.nav.previous()).fileName().mid(6), u"010.jpg"_s);
    QCOMPARE(QFileInfo(h.nav.next()).fileName().mid(6), u"001.jpg"_s);
}

// ③ 从 archive 切到目录 → 退出 archive 模式。
void ArchiveNavigatorTest::switchingToDirectoryExitsArchiveMode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"c.cbz"_s, {{QByteArray("001.jpg"), QByteArray("a")}});
    QVERIFY(!cbz.isEmpty());
    // 一个含图片的普通目录。
    QDir d(tmp.path()); d.mkpath(u"folder"_s);
    { QFile f(d.absoluteFilePath(u"folder/z.png"_s)); QVERIFY(f.open(QIODevice::WriteOnly));
      QVERIFY(f.write("x") == 1); }

    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    QVERIFY(h.nav.isArchiveContext());
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    QVERIFY(h.nav.setCurrent(d.absoluteFilePath(u"folder"_s)));
    QVERIFY(!h.nav.isArchiveContext());          // 已退出 archive 模式
    QCOMPARE(h.nav.archiveDisplayName(), QString());
    QVERIFY(h.nav.archiveSessionHandle() == nullptr);
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 1);                   // 目录里的 z.png
}

// ④ archive refresh:重建视图 + 按路径保位,不重抽(内容不变)。
void ArchiveNavigatorTest::refreshKeepsPositionNoRescan() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"r.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
        {QByteArray("003.jpg"), QByteArray("c")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    h.nav.next();                                 // 到 002
    const QString at = h.nav.currentPath();
    QCOMPARE(h.nav.refresh(), true);              // 保位成功
    QCOMPARE(h.nav.currentPath(), at);
    QVERIFY(h.exec.held.isEmpty());               // 未发起新抽取任务
    QCOMPARE(h.nav.count(), 3);
}

// ⑤ lease:窗口持 archiveSessionHandle 时,navigator 析构后临时目录仍存活。
void ArchiveNavigatorTest::leaseKeepsTempAliveAfterNavigatorGone() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"l.cbz"_s, {{QByteArray("001.jpg"), QByteArray("a")}});
    QVERIFY(!cbz.isEmpty());

    auto h = std::make_unique<Harness>();
    QVERIFY(h->nav.setCurrent(cbz));
    h->exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h->nav.isScanning(), 5000);
    const QString tempDir = QFileInfo(h->nav.currentPath()).absolutePath();
    QVERIFY(QDir(tempDir).exists());

    std::shared_ptr<void> lease = h->nav.archiveSessionHandle();  // 窗口持 lease
    QVERIFY(lease != nullptr);
    h.reset();                                    // navigator 析构(先于 lease 释放)
    QVERIFY(QDir(tempDir).exists());              // lease 令临时目录存活(不悬空)
    lease.reset();                                // 释放 lease → 会话析构 → 清理
    QVERIFY(!QDir(tempDir).exists());
}

// ⑥ 无图压缩包:完成事件带 NoImages 状态,entries 空。
void ArchiveNavigatorTest::noImageArchivePublishesStatus() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"ni.cbz"_s, {{QByteArray("readme.txt"), QByteArray("x")}});
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 0);
    QCOMPARE(h.completed, 1);
    QCOMPARE(h.lastPayload.value(u"archiveStatus"_s).toInt(),
             int(core::ArchiveOpenStatus::NoImages));
}

// 片2复审高1:扫描期 refresh 不取消抽取(否则永久取消致空)。
void ArchiveNavigatorTest::refreshDuringScanDoesNotCancel() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"rs.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    QVERIFY(h.nav.isScanning());
    h.nav.refresh();                       // 扫描期 refresh
    QVERIFY(h.nav.isScanning());           // 未被取消
    QCOMPARE(h.exec.held.size(), 1);       // 抽取任务仍在(未丢弃)
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 2);            // 正常完成(非空)
}

// 片2复审中5:通配符整名匹配用逻辑名(001.jpg),非带索引临时名(00000_001.jpg)。
void ArchiveNavigatorTest::archiveWildcardFilterUsesLogicalName() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"wf.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 2);
    h.nav.setNameFilter(u"001.jpg"_s,
                        core::IDirectoryNavigator::NameFilterMode::Wildcard);
    QCOMPARE(h.nav.count(), 1);            // 命中逻辑 001.jpg(修复前对上临时名会 0)
    QCOMPARE(QFileInfo(h.nav.currentPath()).fileName().mid(6), u"001.jpg"_s);
}

// 片2复审中3/低7:快速切换 archive A→B,陈旧 A 回投被丢弃,B 生效。
void ArchiveNavigatorTest::staleArchiveSwitchDiscarded() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString a = makeCbz(tmp, u"a.cbz"_s, {{QByteArray("a1.jpg"), QByteArray("a")}});
    const QString b = makeCbz(tmp, u"b.cbz"_s, {
        {QByteArray("b1.jpg"), QByteArray("b")},
        {QByteArray("b2.jpg"), QByteArray("c")},
    });
    QVERIFY(!a.isEmpty() && !b.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(a));          // 任务 A held(gen 1)
    QVERIFY(h.nav.setCurrent(b));          // 任务 B held(gen 2,A 作废)
    QCOMPARE(h.nav.archiveDisplayName(), u"b.cbz"_s);
    QCOMPARE(h.exec.held.size(), 2);
    h.exec.releaseAll();                   // 先跑 A(陈旧丢弃)再跑 B(生效)
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.archiveDisplayName(), u"b.cbz"_s);
    QCOMPARE(h.nav.count(), 2);            // B 的两条目
    QCOMPARE(QFileInfo(h.nav.currentPath()).fileName().mid(6), u"b1.jpg"_s);
}

// 手测主 bug:setCurrent(本会话已抽取的临时条目)(缩略图点击回传临时路径)须定位
// 到该条目、保持 archive 模式,不退出/不重扫/不销毁会话。
void ArchiveNavigatorTest::setCurrentToArchiveEntryStaysInArchive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"nav.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
        {QByteArray("003.jpg"), QByteArray("c")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 3);

    const QStringList es = h.nav.entries();
    const auto handleBefore = h.nav.archiveSessionHandle();
    // 模拟缩略图点击:setCurrent(第 3 个临时条目)。
    QVERIFY(h.nav.setCurrent(es.at(2)));
    QVERIFY(h.nav.isArchiveContext());               // 仍在 archive 模式
    QCOMPARE(h.nav.archiveSessionHandle(), handleBefore);  // 同一会话(未销毁重建)
    QCOMPARE(h.nav.count(), 3);                       // 未把临时目录当普通目录重扫
    QCOMPARE(h.nav.currentPath(), es.at(2));          // 游标定位到该条目
    QVERIFY(h.exec.held.isEmpty());                   // 未发起新扫描
}

// ⑪ 双凭定位:id 命中 + displayPath 一致 → 游标到位(全量视图路径)。
void ArchiveNavigatorTest::locateByIdWithDisplayPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"loc.cbz"_s, {
        {QByteArray("ch1/001.jpg"), QByteArray("a")},
        {QByteArray("ch1/002.jpg"), QByteArray("b")},
        {QByteArray("ch2/001.jpg"), QByteArray("c")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QCOMPARE(h.nav.count(), 3);

    QVERIFY(h.nav.setCurrentArchiveEntry(1, u"ch1/002.jpg"_s));
    QCOMPARE(h.nav.index(), 1);                       // 自然序=无过滤视图序
    QCOMPARE(h.nav.currentPath(), h.nav.entries().at(1));
    // 空 expected = 只按 id。
    QVERIFY(h.nav.setCurrentArchiveEntry(2, QString()));
    QCOMPARE(h.nav.index(), 2);
}

// ⑫ 过滤挡道:目标被名称过滤排除 → 定位仍成功且过滤被清(二审高1 条件:
// 目标不可见,防「恰可见」假绿)。
void ArchiveNavigatorTest::locateClearsBlockingFilter() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"flt.cbz"_s, {
        {QByteArray("aaa.jpg"), QByteArray("a")},
        {QByteArray("bbb.jpg"), QByteArray("b")},
        {QByteArray("ccc.jpg"), QByteArray("c")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    h.nav.setNameFilter(u"aaa"_s);                    // 视图仅 aaa:目标 ccc 不可见
    QCOMPARE(h.nav.count(), 1);
    QVERIFY(h.nav.setCurrentArchiveEntry(2, u"ccc.jpg"_s));
    QVERIFY(h.nav.nameFilter().isEmpty());            // 过滤让位于显式跳转
    QCOMPARE(h.nav.count(), 3);
    QCOMPARE(h.nav.index(), 2);
    QVERIFY(h.nav.isArchiveContext());                // 会话未被击穿释放
}

// ⑬ displayPath 失配 → false 且导航状态(游标/过滤/条目数)不变。
void ArchiveNavigatorTest::locateWrongDisplayPathRefusedStateUnchanged() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"wrg.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
        {QByteArray("002.jpg"), QByteArray("b")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    h.nav.setNameFilter(u"001"_s);                    // 留个过滤,断言不被误清
    const int idxBefore = h.nav.index();
    const int cntBefore = h.nav.count();
    QVERIFY(!h.nav.setCurrentArchiveEntry(1, u"totally/other.jpg"_s));
    QCOMPARE(h.nav.index(), idxBefore);
    QCOMPARE(h.nav.count(), cntBefore);
    QCOMPARE(h.nav.nameFilter(), u"001"_s);           // 失配不动过滤
}

// ⑭ 越界 id / 非 archive 模式 → false。
void ArchiveNavigatorTest::locateOutOfRangeAndNonArchiveRefused() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"oob.cbz"_s, {
        {QByteArray("001.jpg"), QByteArray("a")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QVERIFY(!h.nav.setCurrentArchiveEntry(99, QString()));
    QVERIFY(!h.nav.setCurrentArchiveEntry(-1, QString()));

    // 非 archive:普通目录模式一律 false。
    QDir(tmp.path()).mkdir(u"plain"_s);
    const QString dir = QDir(tmp.path()).absoluteFilePath(u"plain"_s);
    { QFile f(dir + u"/x.jpg"_s); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
    Harness h2;
    QVERIFY(h2.nav.setCurrent(dir + u"/x.jpg"_s));
    h2.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h2.nav.isScanning(), 5000);
    QVERIFY(!h2.nav.setCurrentArchiveEntry(0, QString()));
}

// ⑮ expected 带反斜杠(工作台归一化前形态防御)→ 归一化比较仍命中(§3.5)。
void ArchiveNavigatorTest::locateAcceptsBackslashExpected() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString cbz = makeCbz(tmp, u"sep.cbz"_s, {
        {QByteArray("ch1/001.jpg"), QByteArray("a")},
        {QByteArray("ch1/002.jpg"), QByteArray("b")},
    });
    QVERIFY(!cbz.isEmpty());
    Harness h;
    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);
    QVERIFY(h.nav.setCurrentArchiveEntry(1, u"ch1\\002.jpg"_s));
    QCOMPARE(h.nav.index(), 1);
}

// FM-06: Switching away while a 120-page parallel CBZ extraction is running on
// the real background pool cancels cleanly and leaves zero leaked temp folders.
void ArchiveNavigatorTest::largeArchiveConcurrentSwitchCancelsAndCleansTempDir() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QVector<ZipItem> bigItems;
    bigItems.reserve(120);
    for (int i = 1; i <= 120; ++i) {
        bigItems.append({QStringLiteral("%1.jpg").arg(i, 3, 10, QLatin1Char('0')).toUtf8(),
                         QByteArray(8192, char('a' + (i % 26)))});
    }
    const QString bigCbz = makeCbz(tmp, u"big120.cbz"_s, bigItems);
    const QString smallCbz = makeCbz(tmp, u"small2.cbz"_s, {
        {QByteArray("a.png"), QByteArray("alpha")},
        {QByteArray("b.png"), QByteArray("beta")},
    });
    QVERIFY(!bigCbz.isEmpty() && !smallCbz.isEmpty());

    ImgRegistry registry;
    plugin::EventBus bus;
    core::DirectoryNavigator nav(&registry, &bus);

    QVERIFY(nav.setCurrent(bigCbz));
    const auto firstLeaseWeak = std::weak_ptr<void>(nav.archiveSessionHandle());
    QVERIFY(!firstLeaseWeak.expired());

    // Immediately switch to smallCbz while big120.cbz is mid-flight.
    QVERIFY(nav.setCurrent(smallCbz));
    QTRY_VERIFY_WITH_TIMEOUT(!nav.isScanning(), 8000);
    QCOMPARE(nav.archiveDisplayName(), u"small2.cbz"_s);
    QCOMPARE(nav.count(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(firstLeaseWeak.expired(), 5000);
}

// F-B6: Opening a .cbz/.zip emits kArchiveFirstPageReady via ZipCentralDirectory::extractSinglePageBytes
// with the natural-order Page 0 QImage while full multi-page extraction is still scanning.
void ArchiveNavigatorTest::zipArchivePublishesFirstPageReadyBeforeScanCompletes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const auto makePng = [](const QColor& c) {
        QImage img(16, 16, QImage::Format_RGB32);
        img.fill(c);
        QByteArray out;
        QBuffer buf(&out);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        return out;
    };

    const QString cbz = makeCbz(tmp, u"fast_first.cbz"_s, {
        {QByteArray("010.png"), makePng(QColor(30, 60, 220))},
        {QByteArray("002.png"), makePng(QColor(30, 200, 60))},
        {QByteArray("001.png"), makePng(QColor(220, 35, 45))},
    });
    QVERIFY(!cbz.isEmpty());

    Harness h;
    int firstPageEvents = 0;
    bool wasScanningAtFirstPage = false;
    QString firstPageDisplayPath;
    QImage firstPageImage;
    h.bus.subscribe(QString::fromUtf8(core::topics::kArchiveFirstPageReady),
                    [&](const QVariantMap& p) {
                        ++firstPageEvents;
                        wasScanningAtFirstPage = (h.completed == 0);
                        firstPageDisplayPath = p.value(u"displayPath"_s).toString();
                        firstPageImage = qvariant_cast<QImage>(p.value(u"image"_s));
                    });

    QVERIFY(h.nav.setCurrent(cbz));
    h.exec.releaseAll();
    QTRY_VERIFY_WITH_TIMEOUT(!h.nav.isScanning(), 5000);

    QCOMPARE(firstPageEvents, 1);
    QVERIFY(wasScanningAtFirstPage);
    QCOMPARE(firstPageDisplayPath, u"001.png"_s);
    QVERIFY(!firstPageImage.isNull());
    QCOMPARE(firstPageImage.pixelColor(4, 4), QColor(220, 35, 45));
    QCOMPARE(h.completed, 1);
    QCOMPARE(h.nav.count(), 3);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ArchiveNavigator, ArchiveNavigatorTest)
#include "ArchiveNavigatorTest.moc"
