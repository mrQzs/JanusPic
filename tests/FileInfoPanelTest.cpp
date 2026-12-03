#include "FileInfoPanel.h"
#include "BrowseModel.h"
#include "CullStore.h"

#include "janus/uikit/ThemeStyleSheet.h"

#include <QScopeGuard>
#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::FileInfoPanel;

static janus::ui::BrowseModel::Entry imageEntry(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    img.save(path, "PNG");
    BrowseModel::Entry e;
    e.path = path; e.name = QFileInfo(path).fileName(); e.ext = "PNG";
    e.kind = BrowseModel::Kind::Image; e.pixelSize = QSize(w, h);
    e.bytes = QFileInfo(path).size(); e.mtime = QFileInfo(path).lastModified();
    return e;
}

class FileInfoPanelTest : public QObject {
    Q_OBJECT
private slots:
    // S-BROWSE 片1:role= 死属性修复——janusRole 属性在位且全局 QSS 段
    // 真实命中(挂 generateStyleSheet 后字号随段生效;旧 role 属性清零)。
    void janusRoleHitsGlobalQss() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("qss.png"), 32, 24);
        const QPalette savedPal = qApp->palette();
        const QString savedQss = qApp->styleSheet();
        const auto restore = qScopeGuard([&] {   // 复核修正(低):断言早退也复原
            qApp->setStyleSheet(savedQss);
            qApp->setPalette(savedPal);
        });
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(
            janus::plugin::ThemeMode::Light,
            janus::plugin::ThemeAccent::Viewer, 100));
        FileInfoPanel panel;
        panel.showEntry(e);
        panel.ensurePolished();
        int keyCount = 0, sectionCount = 0;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            QVERIFY2(l->property("role").isNull(),   // 旧死属性不得残留
                     qPrintable(l->text()));
            const QString r = l->property("janusRole").toString();
            if (r == QStringLiteral("infoKey")) {
                ++keyCount;
                l->ensurePolished();
                QCOMPARE(l->font().pixelSize(), 12);   // %font-size-sm%
            } else if (r == QStringLiteral("groupTitle")) {
                ++sectionCount;
                l->ensurePolished();
                QCOMPARE(l->font().pixelSize(), 10);   // %font-size-2xs%
            }
        }
        QVERIFY(keyCount > 0);        // 键列已挂段
        QVERIFY(sectionCount > 0);    // 分区标题已挂段(设计 accent 小字)
    }

    void showEntryFillsNameAndMeta() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("harbour.png"), 64, 48);
        FileInfoPanel panel;
        panel.showEntry(e);
        bool nameShown = false, dimShown = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            if (l->text().contains(QStringLiteral("harbour.png"))) nameShown = true;
            if (l->text().contains(QStringLiteral("64")) && l->text().contains(QStringLiteral("48"))) dimShown = true;
        }
        QVERIFY(nameShown);
        QVERIFY(dimShown);
    }
    // 片4:名称旁收藏星(设计 .info-name .star)——resolver 判真显示星
    // label,判假不显示。
    void nameRowShowsStarWhenResolved() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("fav.png"), 10, 10);
        FileInfoPanel panel;
        panel.setStarResolver([&e](const QString& p) { return p == e.path; });
        panel.showEntry(e);
        QVERIFY(panel.findChild<QLabel*>(QStringLiteral("infoNameStar")));

        const auto plain = imageEntry(QDir(tmp.path()).filePath("plain.png"), 10, 10);
        panel.showEntry(plain);
        QVERIFY(!panel.findChild<QLabel*>(QStringLiteral("infoNameStar")));
    }

    // 片4:点评分星后发 ratingChanged(浏览窗接以刷新网格评分点)。
    void ratingChangeEmitsSignal() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("r.png"), 10, 10);
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("InfoPanelRating"));
        cfg.remove(QStringLiteral("compareCull"));
        janus::ui::CullStore cull(&cfg);
        FileInfoPanel panel;
        panel.setCullStore(&cull);
        panel.showEntry(e);
        QSignalSpy spy(&panel, &FileInfoPanel::ratingChanged);
        auto* row = panel.findChild<QWidget*>(QStringLiteral("infoStarsRow"));
        QVERIFY(row);
        row->findChild<QPushButton*>(QStringLiteral("infoStar3"))->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), e.path);
        QCOMPARE(spy.at(0).at(1).toInt(), 3);
    }

    void openButtonEmitsOpenRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("a.png"), 10, 10);
        FileInfoPanel panel;
        panel.showEntry(e);
        QPushButton* openBtn = nullptr;
        for (QPushButton* b : panel.findChildren<QPushButton*>())
            if (b->text().contains(QStringLiteral("打开"))) openBtn = b;
        QVERIFY(openBtn);
        QSignalSpy spy(&panel, &FileInfoPanel::openRequested);
        openBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), e.path);
    }
    void showEntryHasPreviewPixmap() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("p.png"), 64, 48);
        FileInfoPanel panel;
        panel.showEntry(e);
        auto* prev = panel.findChild<QLabel*>(QStringLiteral("infoPreview"));
        QVERIFY(prev);
        QVERIFY(!prev->pixmap().isNull());
    }

    // B1b 评分星:点第 3 星写 CullStore=3;再点同星归零;重开条目回显;
    // 未注入 store 时评分行不出现。
    void starsWriteCullStoreAndToggleZero() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("r.png"), 16, 16);

        janus::ui::CullStore cull(nullptr);   // 纯内存,不持久
        FileInfoPanel panel;
        panel.setCullStore(&cull);
        panel.showEntry(e);

        auto* row = panel.findChild<QWidget*>(QStringLiteral("infoStarsRow"));
        QVERIFY(row);
        auto* star3 = row->findChild<QPushButton*>(QStringLiteral("infoStar3"));
        QVERIFY(star3);
        star3->click();
        QCOMPARE(cull.record(e.path).rating, 3);

        // 重绘后第 1-3 星实心,第 4 星空心。
        auto* s1 = row->findChild<QPushButton*>(QStringLiteral("infoStar1"));
        auto* s4 = row->findChild<QPushButton*>(QStringLiteral("infoStar4"));
        QVERIFY(s1); QVERIFY(s4);
        QCOMPARE(s1->text(), QStringLiteral("★"));
        QCOMPARE(s4->text(), QStringLiteral("☆"));

        // 点同星归零。
        row->findChild<QPushButton*>(QStringLiteral("infoStar3"))->click();
        QCOMPARE(cull.record(e.path).rating, 0);

        // 预置评分,重开条目回显。
        cull.setRating(e.path, 5);
        panel.showEntry(e);
        auto* row2 = panel.findChild<QWidget*>(QStringLiteral("infoStarsRow"));
        QVERIFY(row2);
        QCOMPARE(row2->findChild<QPushButton*>(QStringLiteral("infoStar5"))->text(),
                 QStringLiteral("★"));
    }

    void starsRowAbsentWithoutStore() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("n.png"), 16, 16);
        FileInfoPanel panel;   // 未注入 CullStore
        panel.showEntry(e);
        QVERIFY(!panel.findChild<QWidget*>(QStringLiteral("infoStarsRow")));
    }

    // F27 片4:视频条目字段组(设计 §2-T2)——resolver 回补有效 meta:
    // 类型「MP4 视频」+ 时长/分辨率/帧率/码率行;评分行与相机段均隐藏
    //(视频无 EXIF 语义;评分留 F28 标签系统统一)。
    void videoEntryShowsVideoFieldsHidesExifAndStars() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString vpath = QDir(tmp.path()).filePath("clip.mp4");
        { QFile f(vpath); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        BrowseModel::Entry e;
        e.path = vpath; e.name = QStringLiteral("clip.mp4");
        e.ext = QStringLiteral("MP4"); e.kind = BrowseModel::Kind::Video;
        e.bytes = 1234567; e.mtime = QFileInfo(vpath).lastModified();

        janus::core::VideoMeta m;
        m.valid = true; m.durationMs = 74000;
        m.dimensions = QSize(1920, 1080);
        m.frameRateMilli = 29970; m.bitrateBps = 8000000;

        janus::ui::CullStore cull(nullptr);
        FileInfoPanel panel;
        panel.setCullStore(&cull);   // 注入了 store 也不得给视频出评分行
        panel.setVideoMetaResolver([&](const QString& p) {
            return p == vpath ? m : janus::core::VideoMeta{};
        });
        panel.showEntry(e);

        bool typeVideo = false, dur = false, res = false, fps = false,
             rate = false, camTitle = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            const QString t = l->text();
            if (t.contains(QStringLiteral("MP4 视频"))) typeVideo = true;
            if (t == QStringLiteral("1:14")) dur = true;
            if (t.contains(QStringLiteral("1920 × 1080"))
                && t.contains(QStringLiteral("1080p"))) res = true;
            if (t.contains(QStringLiteral("29.97 fps"))) fps = true;
            if (t.contains(QStringLiteral("8.0 Mbps"))) rate = true;
            if (t == QStringLiteral("相机")) camTitle = true;
        }
        QVERIFY(typeVideo);
        QVERIFY(dur);
        QVERIFY(res);
        QVERIFY(fps);
        QVERIFY(rate);
        QVERIFY(!camTitle);   // 相机段整体跳过
        QVERIFY(!panel.findChild<QWidget*>(QStringLiteral("infoStarsRow")));
        // 打开按钮仍在(外部播放器入口,片5 接 activation)。
        bool openBtn = false;
        for (QPushButton* b : panel.findChildren<QPushButton*>())
            if (b->text().contains(QStringLiteral("打开"))) openBtn = true;
        QVERIFY(openBtn);
    }

    // F27 片4:meta 未回补(resolver 未注入)——仅类型行,时长等字段不出
    // 现,不崩;预览为「视频」占位(不喂 QImageReader)。
    void videoEntryWithoutMetaShowsTypeOnly() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString vpath = QDir(tmp.path()).filePath("nometa.mp4");
        { QFile f(vpath); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        BrowseModel::Entry e;
        e.path = vpath; e.name = QStringLiteral("nometa.mp4");
        e.ext = QStringLiteral("MP4"); e.kind = BrowseModel::Kind::Video;
        e.bytes = 1; e.mtime = QFileInfo(vpath).lastModified();
        FileInfoPanel panel;   // 无 resolver
        panel.showEntry(e);
        bool typeVideo = false, durKey = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            if (l->text().contains(QStringLiteral("MP4 视频"))) typeVideo = true;
            if (l->text() == QStringLiteral("时长")) durKey = true;
        }
        QVERIFY(typeVideo);
        QVERIFY(!durKey);
        auto* prev = panel.findChild<QLabel*>(QStringLiteral("infoPreview"));
        QVERIFY(prev);
        QCOMPARE(prev->text(), QStringLiteral("视频"));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FileInfoPanel, FileInfoPanelTest)
#include "FileInfoPanelTest.moc"
