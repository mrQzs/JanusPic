// F07 片1：图片转 PDF 渲染核心 —— 多页产出 / 跳过坏图 / 空产出 / 非法输出 /
// FitImage / 纸张尺寸表。

#include "PdfBuilder.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

using janus::imagetopdf::buildPdf;
using janus::imagetopdf::paperSizeMm;
using janus::imagetopdf::PageSpec;
using janus::imagetopdf::PageGeometry;
using janus::imagetopdf::pageGeometry;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(120, 90, 160));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

QString writeGarbage(const QDir& dir, const QString& name) {
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) qFatal("cannot open garbage file");
    f.write("this is not an image");
    f.close();
    return path;
}

}  // namespace

class PdfBuilderTest : public QObject {
    Q_OBJECT
private slots:
    void multiImageProducesPdf();
    void skipsUndecodableImages();
    void emptyListProducesNothing();
    void allUndecodableProducesNothing();
    void invalidOutputReturnsMinusOne();
    void fitImageModeProducesPdf();
    void coverAndStretchRender();
    void extremeDpiAndMarginStayRobust();
    void paperSizesAreCorrect();
    void pageGeometryMatchesSpec();   // B9-06:预览与导出共用的页面几何
};

void PdfBuilderTest::multiImageProducesPdf() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 3; ++i)
        paths << writeImage(dir, QStringLiteral("i%1.png").arg(i), 400, 300);

    const QString out = dir.absoluteFilePath(QStringLiteral("out.pdf"));
    QCOMPARE(buildPdf(paths, PageSpec{}, out), 3);   // 每图一页 → 3 页
    QVERIFY(QFile::exists(out));
    QVERIFY(QFileInfo(out).size() > 1000);           // 有实际内容
}

void PdfBuilderTest::skipsUndecodableImages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    paths << writeImage(dir, QStringLiteral("ok1.png"), 200, 200);
    paths << writeGarbage(dir, QStringLiteral("bad.png"));   // 解码失败被跳过
    paths << writeImage(dir, QStringLiteral("ok2.png"), 200, 200);

    const QString out = dir.absoluteFilePath(QStringLiteral("out.pdf"));
    QCOMPARE(buildPdf(paths, PageSpec{}, out), 2);   // 仅 2 张有效
    QVERIFY(QFile::exists(out));
}

void PdfBuilderTest::emptyListProducesNothing() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString out = dir.absoluteFilePath(QStringLiteral("empty.pdf"));
    QCOMPARE(buildPdf({}, PageSpec{}, out), 0);
    QVERIFY(!QFile::exists(out));                     // 无有效图不产出文件
}

void PdfBuilderTest::allUndecodableProducesNothing() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString bad = writeGarbage(dir, QStringLiteral("bad.png"));
    const QString out = dir.absoluteFilePath(QStringLiteral("none.pdf"));
    QCOMPARE(buildPdf({bad}, PageSpec{}, out), 0);
    QVERIFY(!QFile::exists(out));
}

void PdfBuilderTest::invalidOutputReturnsMinusOne() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString ok = writeImage(dir, QStringLiteral("ok.png"), 200, 200);
    // 输出到不存在的子目录 → QPdfWriter 打不开 → -1。
    const QString out = dir.absoluteFilePath(QStringLiteral("no_such_dir/out.pdf"));
    QCOMPARE(buildPdf({ok}, PageSpec{}, out), -1);
}

void PdfBuilderTest::fitImageModeProducesPdf() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"), 800, 600);
    PageSpec spec;
    spec.paper = PageSpec::Paper::FitImage;   // 每页贴合图片尺寸
    spec.marginMm = 0.0;
    const QString out = dir.absoluteFilePath(QStringLiteral("fit.pdf"));
    QCOMPARE(buildPdf({a}, spec, out), 1);
    QVERIFY(QFile::exists(out));
    QVERIFY(QFileInfo(out).size() > 500);
}

void PdfBuilderTest::coverAndStretchRender() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("wide.png"), 1000, 200);
    for (auto fit : {PageSpec::Fit::Cover, PageSpec::Fit::Stretch,
                     PageSpec::Fit::Contain}) {
        PageSpec spec; spec.fit = fit;
        const QString out = dir.absoluteFilePath(
            QStringLiteral("f%1.pdf").arg(int(fit)));
        QCOMPARE(buildPdf({a}, spec, out), 1);
        QVERIFY(QFile::exists(out));
    }
}

void PdfBuilderTest::extremeDpiAndMarginStayRobust() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"), 300, 300);

    // 极低 dpi + FitImage：页面 mm 被上限钳，不崩，仍产出 1 页。
    PageSpec s1; s1.paper = PageSpec::Paper::FitImage; s1.dpi = 1;
    const QString o1 = dir.absoluteFilePath(QStringLiteral("lo.pdf"));
    QCOMPARE(buildPdf({a}, s1, o1), 1);
    QVERIFY(QFile::exists(o1));

    // 巨大边距吃满页面：走 clamp 上界为 0 的路径（此前是 std::clamp UB），
    // 不崩，返回 1（空白页）。
    PageSpec s2; s2.marginMm = 100000.0;
    const QString o2 = dir.absoluteFilePath(QStringLiteral("bigmargin.pdf"));
    QCOMPARE(buildPdf({a}, s2, o2), 1);
    QVERIFY(QFile::exists(o2));

    // 极大 dpi 被钳，不崩。
    PageSpec s3; s3.dpi = 100000;
    const QString o3 = dir.absoluteFilePath(QStringLiteral("hi.pdf"));
    QCOMPARE(buildPdf({a}, s3, o3), 1);
    QVERIFY(QFile::exists(o3));
}

void PdfBuilderTest::paperSizesAreCorrect() {
    QCOMPARE(paperSizeMm(PageSpec::Paper::A4), QSizeF(210.0, 297.0));
    QCOMPARE(paperSizeMm(PageSpec::Paper::A3), QSizeF(297.0, 420.0));
    QCOMPARE(paperSizeMm(PageSpec::Paper::Letter), QSizeF(215.9, 279.4));
    QVERIFY(paperSizeMm(PageSpec::Paper::FitImage).isEmpty());
}

void PdfBuilderTest::pageGeometryMatchesSpec() {
    PageSpec s;                                   // A4 · 自动方向 · 适应 · 10 mm
    // 横图(2000×1000)自动 → 横向页 297×210;可打印区四边各扣 10 mm。
    PageGeometry g = pageGeometry(QSize(2000, 1000), s);
    QVERIFY(g.landscape);
    QCOMPARE(g.pageMm, QSizeF(297.0, 210.0));
    QCOMPARE(g.printableMm, QRectF(10, 10, 277, 190));
    // 适应:2:1 的图在 277×190 里按宽贴满 → 277×138.5,纵向居中。
    QVERIFY(qAbs(g.imageMm.width() - 277.0) < 1e-6);
    QVERIFY(qAbs(g.imageMm.height() - 138.5) < 1e-6);
    QVERIFY(qAbs(g.imageMm.center().y() - 105.0) < 1e-6);
    // 竖图自动 → 纵向。
    QVERIFY(!pageGeometry(QSize(1000, 2000), s).landscape);
    // 贴合图片:页 = 图(300 dpi),不留边,方向 / 边距不起作用。
    s.paper = PageSpec::Paper::FitImage;
    s.orientation = PageSpec::Orientation::Portrait;
    s.marginMm = 30;
    g = pageGeometry(QSize(3000, 1500), s);
    QVERIFY(qAbs(g.pageMm.width() - 254.0) < 1e-6);   // 3000 px / 300 dpi = 10 in
    QCOMPARE(g.printableMm, QRectF(QPointF(0, 0), g.pageMm));
    QCOMPARE(g.imageMm, QRectF(QPointF(0, 0), g.pageMm));
    // 空图 → 空几何。
    QVERIFY(pageGeometry(QSize(), PageSpec{}).pageMm.isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(PdfBuilder, PdfBuilderTest)
#include "PdfBuilderTest.moc"
