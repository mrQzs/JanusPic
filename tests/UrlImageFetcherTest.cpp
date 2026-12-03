// F11 片1(P42) 网络 URL 直接打开——UrlImageFetcher 下载核心。file:// 本地
// 图片模拟远端(先例 UpdateChecker 用 file:// 清单),覆盖:下载落临时区 +
// 内容校验(magic bytes)+ 扩展名按内容校正(URL 后缀会撒谎)+ 非图片/超大/
// 不支持协议失败 + 在飞守卫 + 冲突改名。全程异步不阻塞。
#include "UrlImageFetcher.h"

#include <QtTest/QtTest>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

using janus::ui::UrlImageFetcher;

namespace {

QString writeImage(const QDir& dir, const QString& name,
                   QColor color = QColor(30, 120, 220),
                   const char* fmt = "PNG") {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, fmt))
        qFatal("failed to write test image: %s", qPrintable(path));
    return path;
}

// 下载产物应落在系统临时区的 JanusPic/downloaded 子目录。
bool inDownloadDir(const QString& path) {
    const QString base =
        QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic/downloaded"));
    return QDir::cleanPath(path).startsWith(base);
}

}  // namespace

class UrlImageFetcherTest : public QObject {
    Q_OBJECT
private slots:
    void downloadsPngToTempAndDecodes();
    void nameFromUrlButFormatFromContent();
    void jpegFormatNormalizedToJpg();
    void rejectsNonImagePayload();
    void rejectsUnsupportedScheme();
    void rejectsOversizePayload();
    void inFlightSecondFetchIgnored();
    void twiceYieldsDistinctFiles();
    void looksLikeSupportedUrlClassifies();
    void redirectHostClassifierBlocksInternal();
    // F11 片2(additive):进度转发与取消——既有 fetched/failed 契约不动。
    void progressForwardedOnSuccess();
    void cancelIdleIsNoopAndInFlightAborts();
    // F11 片3(additive):失败分型信号(failed 照发,分型并发)。
    void failedKindClassifiesPayloads();
};

// 核心承诺:file:// 图片被下载落临时区,产物可解码且像素与源一致,
// 扩展名随内容(png)。
void UrlImageFetcherTest::downloadsPngToTempAndDecodes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("pic.png"),
                                   QColor(30, 120, 220));

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 1);
    QCOMPARE(failSpy.count(), 0);

    const QString out = okSpy.at(0).at(0).toString();
    QVERIFY2(inDownloadDir(out), qPrintable(out));
    QVERIFY2(out.endsWith(QStringLiteral(".png")), qPrintable(out));
    QVERIFY(QFile::exists(out));
    const QImage got(out);
    QCOMPARE(got.size(), QSize(160, 120));
    QCOMPARE(got.pixelColor(5, 5), QColor(30, 120, 220));

    QVERIFY(QFile::remove(out));
}

// 内容优先:URL 名为 liar.jpg 但内容是 PNG，产物扩展名按内容校正为 .png，
// 文件基名沿用 URL 的 liar（便于识别来源）。
void UrlImageFetcherTest::nameFromUrlButFormatFromContent() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(10, 200, 90));
    const QString src = QDir(tmp.path()).absoluteFilePath(QStringLiteral("liar.jpg"));
    QVERIFY(img.save(src, "PNG"));   // 内容是 PNG，撒谎的扩展名

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 1);

    const QString out = okSpy.at(0).at(0).toString();
    QVERIFY2(out.endsWith(QStringLiteral(".png")), qPrintable(out));
    QVERIFY2(QFileInfo(out).completeBaseName().startsWith(QStringLiteral("liar")),
             qPrintable(out));
    QVERIFY(QFile::remove(out));
}

// JPEG 归一：探测格式 jpeg → 扩展名 jpg。
void UrlImageFetcherTest::jpegFormatNormalizedToJpg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("shot.jpg"),
                                   QColor(200, 60, 60), "JPG");

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 1);
    QCOMPARE(failSpy.count(), 0);

    const QString out = okSpy.at(0).at(0).toString();
    QVERIFY2(out.endsWith(QStringLiteral(".jpg")), qPrintable(out));
    QVERIFY(QFile::remove(out));
}

// 非图片响应（HTML/文本）：按内容判定失败，不落盘。
void UrlImageFetcherTest::rejectsNonImagePayload() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = QDir(tmp.path()).absoluteFilePath(QStringLiteral("note.txt"));
    QFile fp(src);
    QVERIFY(fp.open(QIODevice::WriteOnly));
    fp.write("this is definitely not an image payload, just text");
    fp.close();

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(failSpy.count(), 1);
    QCOMPARE(okSpy.count(), 0);
}

// 不支持协议 / 无效 URL：同步失败，不触网。
void UrlImageFetcherTest::rejectsUnsupportedScheme() {
    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);

    f.fetch(QUrl(QStringLiteral("ftp://example.test/a.png")));
    QCOMPARE(failSpy.count(), 1);   // 同步 failed
    f.fetch(QUrl());                // 无效端点
    QCOMPARE(failSpy.count(), 2);
    QCOMPARE(okSpy.count(), 0);
    QVERIFY(!f.isBusy());
}

// 超大响应：小上限触发超限分支（不把巨响应读进内存）。
void UrlImageFetcherTest::rejectsOversizePayload() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("big.png"));

    UrlImageFetcher f;
    f.setMaxBytes(16);   // 16 字节：任何真 PNG 都超
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(failSpy.count(), 1);
    QCOMPARE(okSpy.count(), 0);
}

// 在飞守卫：同一 fetcher 连续两次 fetch，只有一发落地；完成后守卫复位可再抓。
void UrlImageFetcherTest::inFlightSecondFetchIgnored() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("g.png"));

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.fetch(QUrl::fromLocalFile(src));
    f.fetch(QUrl::fromLocalFile(src));   // 在飞：被忽略
    QTRY_COMPARE(okSpy.count(), 1);
    QTest::qWait(100);                   // 若第二发未被忽略会在此追上
    QCOMPARE(okSpy.count(), 1);
    QCOMPARE(failSpy.count(), 0);
    QFile::remove(okSpy.at(0).at(0).toString());

    f.fetch(QUrl::fromLocalFile(src));   // 守卫已复位
    QTRY_COMPARE(okSpy.count(), 2);
    QFile::remove(okSpy.at(1).at(0).toString());
}

// 冲突改名：两次抓同一图，产物文件互不覆盖，两份都在盘上。
void UrlImageFetcherTest::twiceYieldsDistinctFiles() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("dup.png"));

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 1);
    const QString p1 = okSpy.at(0).at(0).toString();
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 2);
    const QString p2 = okSpy.at(1).at(0).toString();

    QVERIFY2(p1 != p2, qPrintable(p1 + QStringLiteral(" == ") + p2));
    QVERIFY(QFile::exists(p1));
    QVERIFY(QFile::exists(p2));
    QFile::remove(p1);
    QFile::remove(p2);
}

// 协议分类：http/https/file 支持；ftp/相对/空不支持。供 UI 判定可抓取。
void UrlImageFetcherTest::looksLikeSupportedUrlClassifies() {
    QVERIFY(UrlImageFetcher::looksLikeSupportedUrl(
        QUrl(QStringLiteral("http://x.test/a.png"))));
    QVERIFY(UrlImageFetcher::looksLikeSupportedUrl(
        QUrl(QStringLiteral("https://x.test/a.png?q=1"))));
    QVERIFY(UrlImageFetcher::looksLikeSupportedUrl(
        QUrl::fromLocalFile(QStringLiteral("C:/tmp/a.png"))));
    QVERIFY(!UrlImageFetcher::looksLikeSupportedUrl(
        QUrl(QStringLiteral("ftp://x.test/a.png"))));
    QVERIFY(!UrlImageFetcher::looksLikeSupportedUrl(
        QUrl(QStringLiteral("a.png"))));       // 相对，无协议
    QVERIFY(!UrlImageFetcher::looksLikeSupportedUrl(QUrl()));
}

// SSRF 收敛(Codex 复核):重定向分类器拦截环回/链路本地(云 metadata)/
// 私网/ULA 字面 IP 与非 http(s) 目标,放行公网 IP 与域名(域名不解析)。
void UrlImageFetcherTest::redirectHostClassifierBlocksInternal() {
    // 拦截:环回 / localhost / 云 metadata / 私网 / ULA
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://127.0.0.1/a.png"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://localhost/a.png"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://169.254.169.254/latest/meta-data"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://192.168.1.10/cam.jpg"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://10.0.0.5/a.png"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://[::1]/a.png"))));
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("https://[fc00::1]/a.png"))));
    // 拦截:重定向绝不下沉到 file:/data: 等非 http(s)
    QVERIFY(UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("file:///etc/passwd"))));
    // 放行:公网字面 IP 与域名(域名不解析,交由后续网络层)
    QVERIFY(!UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("http://93.184.216.34/a.png"))));
    QVERIFY(!UrlImageFetcher::isBlockedRedirect(
        QUrl(QStringLiteral("https://cdn.example.com/a.png"))));
}

// F11 片2:成功路 progress 至少一发,末次 received==total==文件大小
// (file:// 通道 total 已知)。
void UrlImageFetcherTest::progressForwardedOnSuccess() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QImage img(24, 16, QImage::Format_RGB32);
    img.fill(QColor(10, 200, 90));
    const QString src = QDir(tmp.path()).absoluteFilePath(
        QStringLiteral("prog.png"));
    QVERIFY(img.save(src, "PNG"));
    const qint64 size = QFileInfo(src).size();

    UrlImageFetcher f;
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QSignalSpy progSpy(&f, &UrlImageFetcher::progress);
    QVERIFY(progSpy.isValid());
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_COMPARE(okSpy.count(), 1);
    QVERIFY(progSpy.count() >= 1);
    const QList<QVariant> last = progSpy.last();
    QCOMPARE(last.at(0).toLongLong(), size);
    QCOMPARE(last.at(1).toLongLong(), size);
    QFile::remove(okSpy.at(0).at(0).toString());

    // 复核修正(低):超限响应不对外转发进度(先判后发)。
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    const int progBefore = progSpy.count();
    f.setMaxBytes(16);
    f.fetch(QUrl::fromLocalFile(src));
    QTRY_VERIFY(failSpy.count() >= 1);
    QCOMPARE(progSpy.count(), progBefore);
}

// F11 片2:空闲 cancel 无副作用;在飞 cancel 中止(经 failed 归因路径,
// 与 DNS 失败竞速故不断言文案,只断收敛:failed 到达且守卫复位)。
void UrlImageFetcherTest::cancelIdleIsNoopAndInFlightAborts() {
    UrlImageFetcher f;
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    f.cancel();                             // 空闲:no-op 不崩不发信号
    QCOMPARE(failSpy.count(), 0);

    f.fetch(QUrl(QStringLiteral("https://janus-cancel.invalid/x.png")));
    if (f.isBusy()) f.cancel();             // .invalid 可能已同步失败
    QTRY_VERIFY(failSpy.count() >= 1);
    QVERIFY(!f.isBusy());                   // 守卫复位,可再抓
}

// F11 片3/复核修正:分型按**内容魔数**——文本(哪怕后缀 .heic)=NotImage;
// ftyp 已知 brand(avif/heic)/JXL/TIFF 魔数=放行落盘(仓内注册表可解,
// 修复「本地能开经 URL 被拒」);ftyp 未知 brand=Unsupported 带 brand 提示。
void UrlImageFetcherTest::failedKindClassifiesPayloads() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeRaw = [&](const QString& name, const QByteArray& bytes) {
        const QString path = QDir(tmp.path()).absoluteFilePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return QString();
        f.write(bytes);
        return path;
    };
    const QString plain = writeRaw(QStringLiteral("page.html"),
                                   QByteArrayLiteral("<html>not image</html>"));
    // 后缀撒谎:.heic 装文本 → 魔数不认 → NotImage(不再按后缀猜)。
    const QString fakeHeic = writeRaw(QStringLiteral("photo.heic"),
                                      QByteArrayLiteral("just some text"));
    // ftyp 未知 brand → Unsupported,按内容 brand 提示。
    QByteArray ftypUnknown = QByteArray::fromHex("0000001C");
    ftypUnknown += "ftypcrxx";
    ftypUnknown += QByteArray(20, char(0));
    const QString unknown = writeRaw(QStringLiteral("mystery.bin"), ftypUnknown);
    // ftyp avif → 嗅探放行落盘(QImageReader 不认也交注册表)。
    QByteArray avif = QByteArray::fromHex("0000001C");
    avif += "ftypavif";
    avif += QByteArray(64, char(0));
    const QString avifFile = writeRaw(QStringLiteral("pic.avif.bin"), avif);
    // TIFF 魔数 → 同放行,扩展名按嗅探定 .tif。
    QByteArray tiff = QByteArray("II", 2);
    tiff += char(0x2A);
    tiff += char(0x00);
    tiff += QByteArray(64, char(0x11));
    const QString tiffFile = writeRaw(QStringLiteral("scan.dat"), tiff);
    QVERIFY(!plain.isEmpty() && !fakeHeic.isEmpty() && !unknown.isEmpty()
            && !avifFile.isEmpty() && !tiffFile.isEmpty());

    UrlImageFetcher f;
    QSignalSpy failSpy(&f, &UrlImageFetcher::failed);
    QSignalSpy kindSpy(&f, &UrlImageFetcher::failedWithKind);
    QSignalSpy okSpy(&f, &UrlImageFetcher::fetched);
    QVERIFY(kindSpy.isValid());

    f.fetch(QUrl::fromLocalFile(plain));
    QTRY_COMPARE(kindSpy.count(), 1);
    QCOMPARE(kindSpy.at(0).at(0).toInt(), 1);              // NotImage
    QCOMPARE(failSpy.count(), 1);                          // failed 并发照发

    f.fetch(QUrl::fromLocalFile(fakeHeic));
    QTRY_COMPARE(kindSpy.count(), 2);
    QCOMPARE(kindSpy.at(1).at(0).toInt(), 1);              // 后缀不作数

    f.fetch(QUrl::fromLocalFile(unknown));
    QTRY_COMPARE(kindSpy.count(), 3);
    QCOMPARE(kindSpy.at(2).at(0).toInt(), 2);              // Unsupported
    QCOMPARE(kindSpy.at(2).at(2).toString(), QStringLiteral("CRXX"));

    f.fetch(QUrl::fromLocalFile(avifFile));
    QTRY_COMPARE(okSpy.count(), 1);                        // 放行落盘
    QVERIFY(okSpy.at(0).at(0).toString().endsWith(QStringLiteral(".avif")));
    QFile::remove(okSpy.at(0).at(0).toString());

    // 收官轮:brand 扫描封顶 64——第 100 位藏 avif 不再被识别(资源
    // 耗尽防御),按未知 major 走 Unsupported;WIC 序列 brand hevm 认领。
    QByteArray flood = QByteArray::fromHex("00000200");   // boxSize=512=16+4*124
    flood += "ftypdumb";
    flood += QByteArray(4, char(0));
    for (int i = 0; i < 124; ++i)
        flood += (i == 99 ? QByteArray("avif") : QByteArray("xxxx"));
    const QString floodFile = writeRaw(QStringLiteral("flood.bin"), flood);
    QVERIFY(!floodFile.isEmpty());
    f.fetch(QUrl::fromLocalFile(floodFile));
    QTRY_COMPARE(kindSpy.count(), 4);
    QCOMPARE(kindSpy.at(3).at(0).toInt(), 2);
    QCOMPARE(kindSpy.at(3).at(2).toString(), QStringLiteral("DUMB"));

    QByteArray hevm = QByteArray::fromHex("0000001C");
    hevm += "ftyphevm";
    hevm += QByteArray(64, char(0));
    const QString hevmFile = writeRaw(QStringLiteral("seq.bin"), hevm);
    QVERIFY(!hevmFile.isEmpty());
    QSignalSpy okSpy2(&f, &UrlImageFetcher::fetched);
    f.fetch(QUrl::fromLocalFile(hevmFile));
    QTRY_COMPARE(okSpy2.count(), 1);
    QVERIFY(okSpy2.at(0).at(0).toString().endsWith(QStringLiteral(".heic")));
    QFile::remove(okSpy2.at(0).at(0).toString());

    f.fetch(QUrl::fromLocalFile(tiffFile));
    QTRY_COMPARE(okSpy.count(), 3);   // avif + hevm + tiff
    // qtiff 插件在场时走 QImageReader 径(.tiff),否则嗅探径(.tif)——
    // 两径都=放行落盘,后缀均以 tif 起头。
    QVERIFY(QFileInfo(okSpy.last().at(0).toString())
                .suffix().startsWith(QStringLiteral("tif")));
    QFile::remove(okSpy.last().at(0).toString());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(UrlImageFetcher, UrlImageFetcherTest)
#include "UrlImageFetcherTest.moc"
