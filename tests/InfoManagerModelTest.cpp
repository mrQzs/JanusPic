// 信息与管理 · 纯函数模型单测：属性分组（吸收原 ImagePropertiesDialog 的分组/标签覆盖）、
// 历史 4 桶、插件按 tier。InfoManagerModel 为 ui/src 私有类，直接编译其源文件。

#include "InfoManagerModel.h"

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace janus;

namespace {

core::ExifEntryInfo entry(core::ExifGroup group, quint16 tag, const char* key, const char* value) {
    core::ExifEntryInfo e;
    e.group = group;
    e.tag   = tag;
    e.key   = QString::fromUtf8(key);
    e.value = QString::fromUtf8(value);
    return e;
}

// 含全部五组条目（故意乱序，分组由 groupImageProperties 整理）。
core::ImageMetadata fullMeta() {
    core::ImageMetadata meta;
    meta.hasExif = true;
    meta.all = {
        entry(core::ExifGroup::Gps,    0x0002, "GPSLatitude", "60N"),
        entry(core::ExifGroup::Basic,  0x010F, "Make", "JanusCam"),
        entry(core::ExifGroup::Misc,   0x0103, "Compression", "JPEG compression"),
        entry(core::ExifGroup::Camera, 0x829A, "ExposureTime", "1/200 sec"),
        entry(core::ExifGroup::Lens,   0xA434, "LensModel", "JX 50mm F1.8"),
        entry(core::ExifGroup::Basic,  0x0110, "Model", "JX-100"),
    };
    return meta;
}

QStringList groupTitles(const QVector<ui::PropertyGroup>& gs) {
    QStringList t; for (const auto& g : gs) t << g.title; return t;
}
QStringList allKeys(const QVector<ui::PropertyGroup>& gs) {
    QStringList k; for (const auto& g : gs) for (const auto& r : g.rows) k << r.key; return k;
}

}  // namespace

class InfoManagerModelTest : public QObject {
    Q_OBJECT
private slots:
    // 属性
    void props_basicAlwaysPresentEvenEmpty();
    void props_realFileListsLocationSizeAndTime();
    void props_groupsRenderInSpecOrder();
    void props_friendlyLabelsAndUnmappedPreserved();
    void props_emptyGroupsOmitted();
    void deriveTags_formatAndGps();
    void formatFileSize_units();
    void exposureGroupSplitFromCamera();
    // 历史
    void historyBucket_boundaries();
    void groupRecent_orderingSkipAndTime();
    // 插件
};

void InfoManagerModelTest::props_basicAlwaysPresentEvenEmpty() {
    core::ImageMetadata meta;   // 空 → 无 EXIF
    const auto g = ui::groupImageProperties(QStringLiteral("a.jpg"), meta);
    QCOMPARE(g.size(), 1);
    QCOMPARE(g[0].title, QStringLiteral("基本"));
    QCOMPARE(g[0].rows.first().key, QStringLiteral("文件名"));
    QCOMPARE(g[0].rows.first().value, QStringLiteral("a.jpg"));
}

// B5-10:路径指向真实文件时,「基本」组在文件名后列 位置 / 大小(含字节数)/ 修改。
void InfoManagerModelTest::props_realFileListsLocationSizeAndTime() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("shot.png"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(2048, 'x'));
    file.close();
    const auto g = ui::groupImageProperties(path, core::ImageMetadata{});
    QCOMPARE(g.size(), 1);
    const auto& rows = g[0].rows;
    QCOMPARE(rows.size(), 4);
    QCOMPARE(rows[0].value, QStringLiteral("shot.png"));
    QCOMPARE(rows[1].key, QStringLiteral("位置"));
    QCOMPARE(rows[1].value, QDir::toNativeSeparators(dir.path()));
    QCOMPARE(rows[2].key, QStringLiteral("大小"));
    QVERIFY2(rows[2].value.startsWith(QStringLiteral("2.0 KB")) && rows[2].value.contains(QStringLiteral("2,048")),
             qPrintable(rows[2].value));
    QCOMPARE(rows[3].key, QStringLiteral("修改"));
    QVERIFY(!rows[3].value.isEmpty());
}

void InfoManagerModelTest::props_groupsRenderInSpecOrder() {
    const auto g = ui::groupImageProperties(QStringLiteral("photo.jpg"), fullMeta());
    // P10 组序:曝光独立组从相机组拆出;fullMeta 唯一相机键即曝光时间,
    // 相机组因此为空省略(相机+曝光并存见 exposureGroupSplitFromCamera)。
    QCOMPARE(groupTitles(g),
             (QStringList{QStringLiteral("基本"), QStringLiteral("曝光"),
                          QStringLiteral("镜头"), QStringLiteral("GPS"), QStringLiteral("杂项")}));
    // 文件名仍是「基本」组首行。
    QCOMPARE(g[0].rows.first().key, QStringLiteral("文件名"));
    QCOMPARE(g[0].rows.first().value, QStringLiteral("photo.jpg"));
}

void InfoManagerModelTest::props_friendlyLabelsAndUnmappedPreserved() {
    const QStringList keys = allKeys(ui::groupImageProperties(QStringLiteral("photo.jpg"), fullMeta()));
    QVERIFY2(keys.contains(QStringLiteral("相机制造商")), "Make→相机制造商");
    QVERIFY2(keys.contains(QStringLiteral("曝光时间")),   "ExposureTime→曝光时间");
    QVERIFY2(keys.contains(QStringLiteral("镜头型号")),   "LensModel→镜头型号");
    QVERIFY2(keys.contains(QStringLiteral("GPS 纬度")),   "GPS 0x0002→GPS 纬度");
    QVERIFY2(keys.contains(QStringLiteral("Compression")), "未映射 tag 保留原键名");
}

void InfoManagerModelTest::props_emptyGroupsOmitted() {
    core::ImageMetadata meta; meta.hasExif = true;
    meta.all = { entry(core::ExifGroup::Camera, 0x0110, "Model", "A7") };
    const QStringList titles = groupTitles(ui::groupImageProperties(QStringLiteral("a.jpg"), meta));
    QVERIFY(titles.contains(QStringLiteral("基本")));   // 文件名恒在
    QVERIFY(titles.contains(QStringLiteral("相机")));
    QVERIFY(!titles.contains(QStringLiteral("镜头")));
    QVERIFY(!titles.contains(QStringLiteral("GPS")));
    QVERIFY(!titles.contains(QStringLiteral("杂项")));
}

void InfoManagerModelTest::deriveTags_formatAndGps() {
    core::ImageMetadata meta; meta.gpsLatitude = QStringLiteral("60N");
    const auto t = ui::deriveTags(meta, QStringLiteral("photo.JPG"));
    QVERIFY(t.contains(QStringLiteral("JPEG")));
    QVERIFY(t.contains(QStringLiteral("含 GPS")));
    core::ImageMetadata bare;
    const auto t2 = ui::deriveTags(bare, QStringLiteral("x.png"));
    QVERIFY(t2.contains(QStringLiteral("PNG")));
    QVERIFY(!t2.contains(QStringLiteral("含 GPS")));
}

void InfoManagerModelTest::formatFileSize_units() {
    QCOMPARE(ui::formatFileSize(512), QStringLiteral("512 B"));
    QCOMPARE(ui::formatFileSize(1536), QStringLiteral("1.5 KB"));
    QCOMPARE(ui::formatFileSize(4009754), QStringLiteral("3.8 MB"));
}

void InfoManagerModelTest::historyBucket_boundaries() {
    using ui::HistoryBucket;
    const QDate today(2026, 6, 20);
    auto at = [](int y, int m, int d) { return QDateTime(QDate(y, m, d), QTime(12, 0)); };
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 20), today), HistoryBucket::Today);
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 19), today), HistoryBucket::Yesterday);
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 17), today), HistoryBucket::ThisWeek);   // 3 天
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 12), today), HistoryBucket::Earlier);    // 8 天
    QCOMPARE(ui::historyBucketOf(QDateTime(), today), HistoryBucket::Earlier);        // 无效
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 21), today), HistoryBucket::Today);      // 未来
}

void InfoManagerModelTest::groupRecent_orderingSkipAndTime() {
    const QDate today(2026, 6, 20);
    QList<core::RecentEntry> e;
    e.push_back({QStringLiteral("D:/a.jpg"), QDateTime(QDate(2026, 6, 20), QTime(14, 22))});
    e.push_back({QString(),                  QDateTime(QDate(2026, 6, 20), QTime(10, 0))});  // 空 path → 跳过
    e.push_back({QStringLiteral("D:/b.jpg"), QDateTime(QDate(2026, 6, 12), QTime(9, 0))});
    const auto g = ui::groupRecent(e, today);
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].title, QStringLiteral("今天"));
    QCOMPARE(g[1].title, QStringLiteral("更早"));
    QCOMPARE(g[0].rows.size(), 1);
    QCOMPARE(g[0].rows[0].fileName, QStringLiteral("a.jpg"));
    QCOMPARE(g[0].rows[0].timeText, QStringLiteral("14:22"));
}

// P10:曝光独立组(曝光时间/ISO 从相机组拆出)。
void InfoManagerModelTest::exposureGroupSplitFromCamera() {
    janus::core::ImageMetadata meta;
    meta.hasExif = true;
    meta.all.push_back({janus::core::ExifGroup::Camera, 0x0110,
                        QStringLiteral("Model"), QStringLiteral("X-T5")});
    meta.all.push_back({janus::core::ExifGroup::Camera, 0x829A,
                        QStringLiteral("ExposureTime"), QStringLiteral("1/250 s")});
    meta.all.push_back({janus::core::ExifGroup::Camera, 0x8827,
                        QStringLiteral("ISO"), QStringLiteral("200")});
    const auto groups = ui::groupImageProperties(QStringLiteral("x.jpg"), meta);
    QStringList titles;
    for (const auto& g : groups) titles << g.title;
    QVERIFY(titles.contains(QStringLiteral("相机")));
    QVERIFY(titles.contains(QStringLiteral("曝光")));
    for (const auto& g : groups) {
        if (g.title == QStringLiteral("曝光")) {
            QCOMPARE(g.rows.size(), 2);
        } else if (g.title == QStringLiteral("相机")) {
            QCOMPARE(g.rows.size(), 1);   // 仅型号,曝光键已拆出
        }
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(InfoManagerModel, InfoManagerModelTest)
#include "InfoManagerModelTest.moc"
