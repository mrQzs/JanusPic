// P07 属性面板分组显示：基本 / 相机 / 镜头 / GPS / 杂项 分节渲染，
// 已知 tag 显示中文标签，空组不出节头，无 EXIF 显示提示行。
// ImagePropertiesDialog 是 ui/src 私有类，直接编译其源文件。

#include "ImagePropertiesDialog.h"
#include "ImageHistogram.h"

#include "janus/core/ImageMetadata.h"

#include <QImage>
#include <QLabel>
#include <QTableWidget>
#include <QtTest>

using janus::core::ExifEntryInfo;
using janus::core::ExifGroup;
using janus::core::ImageMetadata;
using janus::ui::ImagePropertiesDialog;

namespace {

ExifEntryInfo entry(ExifGroup group, quint16 tag, const char* key, const char* value) {
    ExifEntryInfo e;
    e.group = group;
    e.tag   = tag;
    e.key   = QString::fromUtf8(key);
    e.value = QString::fromUtf8(value);
    return e;
}

// 含全部五组条目的元数据快照（列表故意乱序，分组应由对话框整理）。
ImageMetadata fullMeta() {
    ImageMetadata meta;
    meta.hasExif = true;
    meta.all = {
        entry(ExifGroup::Gps,    0x0001, "GPSLatitudeRef", "N"),
        entry(ExifGroup::Basic,  0x010F, "Make", "JanusCam"),
        entry(ExifGroup::Misc,   0x0103, "Compression", "JPEG compression"),
        entry(ExifGroup::Camera, 0x829A, "ExposureTime", "1/200 sec"),
        entry(ExifGroup::Lens,   0xA434, "LensModel", "JX 50mm F1.8"),
        entry(ExifGroup::Basic,  0x0110, "Model", "JX-100"),
    };
    return meta;
}

// 表格第 col 列全部行文本（空单元格记空串）。
QStringList columnTexts(QTableWidget* table, int col) {
    QStringList out;
    for (int r = 0; r < table->rowCount(); ++r) {
        auto* item = table->item(r, col);
        out << (item ? item->text() : QString());
    }
    return out;
}

}  // namespace

class ImagePropertiesDialogTest : public QObject {
    Q_OBJECT
private slots:
    void groupHeadersRenderInSpecOrder();
    void entriesFallUnderTheirGroupHeader();
    void knownTagsUseFriendlyLabels();
    void emptyGroupsOmitHeaders();
    void noExifShowsFallbackRow();
    void withImageShowsHistogramAside();
    void withoutImageHasNoAside();
};

void ImagePropertiesDialogTest::groupHeadersRenderInSpecOrder() {
    ImagePropertiesDialog dlg(QStringLiteral("photo.jpg"), fullMeta());
    auto* table = dlg.findChild<QTableWidget*>();
    QVERIFY(table);

    const QStringList col0 = columnTexts(table, 0);
    const int iBasic  = col0.indexOf(QStringLiteral("基本"));
    const int iCamera = col0.indexOf(QStringLiteral("相机"));
    const int iLens   = col0.indexOf(QStringLiteral("镜头"));
    const int iGps    = col0.indexOf(QStringLiteral("GPS"));
    const int iMisc   = col0.indexOf(QStringLiteral("杂项"));
    QVERIFY2(iBasic >= 0,  "缺少 '基本' 节头");
    QVERIFY2(iCamera >= 0, "缺少 '相机' 节头");
    QVERIFY2(iLens >= 0,   "缺少 '镜头' 节头");
    QVERIFY2(iGps >= 0,    "缺少 'GPS' 节头");
    QVERIFY2(iMisc >= 0,   "缺少 '杂项' 节头");
    QVERIFY(iBasic < iCamera);
    QVERIFY(iCamera < iLens);
    QVERIFY(iLens < iGps);
    QVERIFY(iGps < iMisc);

    // 节头横跨两列。
    QCOMPARE(table->columnSpan(iBasic, 0), 2);
}

void ImagePropertiesDialogTest::entriesFallUnderTheirGroupHeader() {
    ImagePropertiesDialog dlg(QStringLiteral("photo.jpg"), fullMeta());
    auto* table = dlg.findChild<QTableWidget*>();
    QVERIFY(table);

    const QStringList col0 = columnTexts(table, 0);
    const QStringList col1 = columnTexts(table, 1);
    const int iBasic  = col0.indexOf(QStringLiteral("基本"));
    const int iCamera = col0.indexOf(QStringLiteral("相机"));

    // 文件名与制造商都属"基本"节：行号位于 基本 与 相机 节头之间。
    const int iFile = col0.indexOf(QStringLiteral("文件名"));
    QVERIFY(iFile > iBasic && iFile < iCamera);
    QCOMPARE(col1.value(iFile), QStringLiteral("photo.jpg"));

    const int iMake = col1.indexOf(QStringLiteral("JanusCam"));
    QVERIFY(iMake > iBasic && iMake < iCamera);
}

void ImagePropertiesDialogTest::knownTagsUseFriendlyLabels() {
    ImagePropertiesDialog dlg(QStringLiteral("photo.jpg"), fullMeta());
    auto* table = dlg.findChild<QTableWidget*>();
    QVERIFY(table);

    const QStringList col0 = columnTexts(table, 0);
    QVERIFY2(col0.contains(QStringLiteral("相机制造商")), "Make 应显示为 '相机制造商'");
    QVERIFY2(col0.contains(QStringLiteral("曝光时间")),   "ExposureTime 应显示为 '曝光时间'");
    QVERIFY2(col0.contains(QStringLiteral("镜头型号")),   "LensModel 应显示为 '镜头型号'");
    // 未映射的 tag 保留原始键名。
    QVERIFY(col0.contains(QStringLiteral("Compression")));
}

void ImagePropertiesDialogTest::emptyGroupsOmitHeaders() {
    ImageMetadata meta;
    meta.hasExif = true;
    meta.all = { entry(ExifGroup::Basic, 0x010F, "Make", "JanusCam") };

    ImagePropertiesDialog dlg(QStringLiteral("a.jpg"), meta);
    auto* table = dlg.findChild<QTableWidget*>();
    QVERIFY(table);

    const QStringList col0 = columnTexts(table, 0);
    QVERIFY(col0.contains(QStringLiteral("基本")));
    QVERIFY(!col0.contains(QStringLiteral("GPS")));
    QVERIFY(!col0.contains(QStringLiteral("杂项")));
}

void ImagePropertiesDialogTest::noExifShowsFallbackRow() {
    ImagePropertiesDialog dlg(QStringLiteral("plain.png"), ImageMetadata{});
    auto* table = dlg.findChild<QTableWidget*>();
    QVERIFY(table);

    const QStringList col0 = columnTexts(table, 0);
    QVERIFY(col0.contains(QStringLiteral("此图片无 EXIF 信息")));
    QVERIFY(!col0.contains(QStringLiteral("相机")));
    // 无 EXIF 时仍应有文件名行。
    QVERIFY(col0.contains(QStringLiteral("文件名")));
}

void ImagePropertiesDialogTest::withImageShowsHistogramAside() {
    QImage img(16, 16, QImage::Format_ARGB32);
    img.fill(QColor(255, 0, 0));
    ImagePropertiesDialog dlg(QStringLiteral("red.png"), ImageMetadata{}, img);

    auto* histo = dlg.findChild<janus::ui::HistogramView*>();
    QVERIFY(histo);
    QCOMPARE(histo->histogram().total, 256u);

    auto* dims = dlg.findChild<QLabel*>(QStringLiteral("propDims"));
    QVERIFY(dims);
    QVERIFY(dims->text().contains(QStringLiteral("16 × 16")));

    QVERIFY(dlg.findChild<QTableWidget*>());   // EXIF 表仍在
}

void ImagePropertiesDialogTest::withoutImageHasNoAside() {
    ImagePropertiesDialog dlg(QStringLiteral("plain.png"), ImageMetadata{});
    QVERIFY(!dlg.findChild<janus::ui::HistogramView*>());   // 无信息栏
    QVERIFY(dlg.findChild<QTableWidget*>());                // 仅表格
}

QTEST_MAIN(ImagePropertiesDialogTest)
#include "ImagePropertiesDialogTest.moc"
