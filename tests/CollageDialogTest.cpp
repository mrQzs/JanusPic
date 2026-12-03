// 片I2(F10/P27) 图片拼接对话框:解码清单、布局/间距→合成尺寸、导出单图、重排/移除、JPG。
// 直接编译对话框+引擎源,链 janus-core(QuickSaver + 内建图源解码)。offscreen。

#include "CollageDialog.h"
#include "CollageEngine.h"
#include "SlowImageSource.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QPushButton>
#include <QSlider>
#include <QtTest>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>

using namespace janus;
using namespace janus::collage;

namespace {

QString writeSolid(const QDir& dir, const QString& name, int w, int h, Qt::GlobalColor c) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("write test image failed");
    return p;
}

}  // namespace

class CollageDialogTest : public QObject {
    Q_OBJECT
private:
    QScopedPointer<base::ConfigStore> m_cfg;
    QScopedPointer<core::CoreContext> m_ctx;

    QStringList three(const QDir& dir) {
        return {writeSolid(dir, QStringLiteral("a.png"), 40, 40, Qt::red),
                writeSolid(dir, QStringLiteral("b.png"), 40, 40, Qt::green),
                writeSolid(dir, QStringLiteral("c.png"), 40, 40, Qt::blue)};
    }
    core::IImageSourceRegistry* sources() {
        m_cfg.reset(new base::ConfigStore(QStringLiteral("JanusPicTest"),
                                          QStringLiteral("CollageDlg")));
        m_ctx.reset(new core::CoreContext(&base::Logger::instance(), m_cfg.data()));
        m_ctx->registerBuiltinImageSources();
        return m_ctx->imageSources();
    }

private slots:
    void decodesAllAndHorizontalSize() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.imageCount(), 3, 5000);
        // 横向默认间距 8:w=8*4+40*3=152,h=8*2+40=56。
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(152, 56), 5000);
    }

    void slowDecodeDoesNotBlockDialogConstruction() {
        janus::test::SlowImageSourceRegistry sources(600, QSize(32, 24));
        QElapsedTimer elapsed;
        elapsed.start();
        CollageDialog dlg(&sources, {QStringLiteral("slow.png")},
                          QStringLiteral("slow"));
        QVERIFY2(elapsed.elapsed() < 300,
                 qPrintable(QStringLiteral("constructor blocked %1 ms")
                                .arg(elapsed.elapsed())));
        QCOMPARE(dlg.imageCount(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(dlg.imageCount(), 1, 2500);
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(48, 40), 2500);
    }

    void gridLayoutSize() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.imageCount(), 3, 5000);
        dlg.findChild<QSlider*>(QStringLiteral("clColumns"))->setValue(2);
        dlg.findChild<QPushButton*>(QStringLiteral("clLayoutGrid"))->click();         // 网格
        // cols2 rows2 cell40 间距8 → w=8*3+80=104,h=8*3+80=104。
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(104, 104), 5000);
        QVERIFY(dlg.findChild<QSlider*>(QStringLiteral("clColumns"))->isEnabled());  // 网格才启用
    }

    void spacingAffectsSize() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.imageCount(), 3, 5000);
        dlg.findChild<QSlider*>(QStringLiteral("clSpacing"))->setValue(0);
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(120, 40), 5000);
    }

    void exportWritesComposite() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(152, 56), 5000);
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("out.png"));
        QCOMPARE(dlg.exportTo(path), path);
        const QImage r(path);
        QVERIFY(!r.isNull());
        QCOMPARE(r.size(), QSize(152, 56));
    }

    void removeReducesCountAndSize() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.imageCount(), 3, 5000);
        dlg.findChild<QListWidget*>(QStringLiteral("clImages"))->setCurrentRow(0);
        dlg.findChild<QPushButton*>(QStringLiteral("clRemove"))->click();
        QCOMPARE(dlg.imageCount(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(104, 56), 5000);
    }

    void jpgExport() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        CollageDialog dlg(sources(), three(QDir(tmp.path())), QStringLiteral("t"));
        QTRY_COMPARE_WITH_TIMEOUT(dlg.compositeSizeForTest(), QSize(152, 56), 5000);
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("out.jpg"));
        QCOMPARE(dlg.exportTo(path), path);
        const QImage r(path);
        QVERIFY(!r.isNull());
        QVERIFY(!r.hasAlphaChannel());
    }

    void previewFitClampsExtremeAspect() {
        const QRect t = CollagePreview::fittedTarget(QSize(3, 50000), QRect(0, 0, 400, 600));
        QVERIFY(t.width() >= 1 && t.height() >= 1 && t.height() <= 600);
        QVERIFY(CollagePreview::fittedTarget(QSize(), QRect(0, 0, 400, 600)).isEmpty());
    }

    // Codex 复核(中):导出路径无后缀时补所选格式后缀,有显式后缀则保留。
    void withSuffixNormalizesPath() {
        QCOMPARE(CollageDialog::withSuffix(QStringLiteral("foo"), QStringLiteral("png")),
                 QStringLiteral("foo.png"));
        QCOMPARE(CollageDialog::withSuffix(QStringLiteral("foo.jpg"), QStringLiteral("png")),
                 QStringLiteral("foo.jpg"));   // 显式后缀尊重
        QCOMPARE(CollageDialog::withSuffix(QStringLiteral("a/b/c"), QStringLiteral("jpg")),
                 QStringLiteral("a/b/c.jpg"));
    }

    void emptyPathsNoComposite() {
        CollageDialog dlg(sources(), QStringList{}, QStringLiteral("t"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !dlg.findChild<QWidget*>(QStringLiteral("clExport"))->isEnabled(), 5000);
        QCOMPARE(dlg.imageCount(), 0);
        QVERIFY(dlg.exportTo(QStringLiteral("x.png")).isEmpty());
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(CollageDialog) {
    QApplication app(argc, argv);
    CollageDialogTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "CollageDialogTest.moc"
