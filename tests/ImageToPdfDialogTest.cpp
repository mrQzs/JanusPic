// F07 片2：图片转 PDF 对话框 —— 预填/去重/按钮重排/删除/PageSpec 映射/导出。

#include "ImageToPdfDialog.h"
#include "PdfBuilder.h"

#include <QPushButton>
#include <QSlider>
#include <QtTest>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>

using janus::imagetopdf::ImageToPdfDialog;
using janus::imagetopdf::PageSpec;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(80, 130, 170));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

}  // namespace

class ImageToPdfDialogTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_tmp;
    QStringList m_paths;
private slots:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        QDir dir(m_tmp.path());
        for (int i = 0; i < 3; ++i)
            m_paths << writeImage(dir, QStringLiteral("p%1.png").arg(i),
                                  400, 300);
    }

    void constructPrefillsList() {
        ImageToPdfDialog dlg(m_paths);
        QCOMPARE(dlg.pageCount(), 3);
        QCOMPARE(dlg.orderedPaths(), m_paths);
    }

    void deduplicatesPaths() {
        ImageToPdfDialog dlg({});
        QStringList dup = m_paths;
        dup << m_paths;   // 每张重复一次
        dlg.setPages(dup);
        QCOMPARE(dlg.pageCount(), 3);   // 去重后仍 3
    }

    void moveButtonsReorder() {
        ImageToPdfDialog dlg(m_paths);
        auto* list = dlg.findChild<QListWidget*>(QStringLiteral("pdfImageList"));
        auto* up   = dlg.findChild<QPushButton*>(QStringLiteral("pdfMoveUp"));
        auto* down = dlg.findChild<QPushButton*>(QStringLiteral("pdfMoveDown"));
        QVERIFY(list); QVERIFY(up); QVERIFY(down);

        list->setCurrentRow(0);
        down->click();   // [0,1,2] → [1,0,2]
        QCOMPARE(dlg.orderedPaths(),
                 (QStringList{m_paths[1], m_paths[0], m_paths[2]}));

        list->setCurrentRow(2);
        up->click();     // [1,0,2] → [1,2,0]
        QCOMPARE(dlg.orderedPaths(),
                 (QStringList{m_paths[1], m_paths[2], m_paths[0]}));

        // 边界：首项上移无效。
        list->setCurrentRow(0);
        up->click();
        QCOMPARE(dlg.orderedPaths(),
                 (QStringList{m_paths[1], m_paths[2], m_paths[0]}));
    }

    void removeButtonDrops() {
        ImageToPdfDialog dlg(m_paths);
        auto* list = dlg.findChild<QListWidget*>(QStringLiteral("pdfImageList"));
        auto* rm   = dlg.findChild<QPushButton*>(QStringLiteral("pdfRemove"));
        QVERIFY(list); QVERIFY(rm);
        list->setCurrentRow(1);
        rm->click();
        QCOMPARE(dlg.pageCount(), 2);
        QCOMPARE(dlg.orderedPaths(), (QStringList{m_paths[0], m_paths[2]}));
    }

    void specMapsFromControls() {
        ImageToPdfDialog dlg({});
        // 方向 / 缩放先选:选了「贴合图片」后这两行停用(页即图,它们不起作用)。
        dlg.findChild<QPushButton*>(QStringLiteral("pdfOri1"))->click();  // 横向
        dlg.findChild<QPushButton*>(QStringLiteral("pdfFit1"))->click();  // 铺满
        dlg.findChild<QSlider*>(QStringLiteral("pdfMargin"))->setValue(20);
        dlg.findChild<QPushButton*>(QStringLiteral("pdfPaperFit"))->click();   // 贴合图片
        QVERIFY(!dlg.findChild<QPushButton*>(QStringLiteral("pdfOri0"))->isEnabled());

        const PageSpec s = dlg.currentSpec();
        QCOMPARE(int(s.paper), int(PageSpec::Paper::FitImage));
        QCOMPARE(int(s.orientation), int(PageSpec::Orientation::Landscape));
        QCOMPARE(int(s.fit), int(PageSpec::Fit::Cover));
        QCOMPARE(s.marginMm, 20.0);
    }

    void exportProducesPdf() {
        ImageToPdfDialog dlg(m_paths);
        // 重排后导出：清单顺序即页序（buildPdf 逐项渲染）。
        auto* list = dlg.findChild<QListWidget*>(QStringLiteral("pdfImageList"));
        list->setCurrentRow(0);
        dlg.findChild<QPushButton*>(QStringLiteral("pdfMoveDown"))->click();

        const QString out = QDir(m_tmp.path())
            .absoluteFilePath(QStringLiteral("out.pdf"));
        QVERIFY(dlg.exportTo(out));
        QVERIFY(QFile::exists(out));
        QVERIFY(QFileInfo(out).size() > 1000);
    }

    void exportEmptyFails() {
        ImageToPdfDialog dlg({});
        const QString out = QDir(m_tmp.path())
            .absoluteFilePath(QStringLiteral("empty.pdf"));
        QVERIFY(!dlg.exportTo(out));   // 无图 → false
        QVERIFY(!QFile::exists(out));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageToPdfDialog, ImageToPdfDialogTest)
#include "ImageToPdfDialogTest.moc"
