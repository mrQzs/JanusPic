#include "FileInfoPanel.h"
#include "BrowseModel.h"
#include "CullStore.h"

#include "janus/core/ThemeStyleSheet.h"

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
        qApp->setStyleSheet(janus::core::generateStyleSheet(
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
};

QTEST_MAIN(FileInfoPanelTest)
#include "FileInfoPanelTest.moc"
