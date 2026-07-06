// 对比选片 · 窗口冒烟：默认 2 联、胶片条候选数、模式扩展、载图改活动窗格路径、解码接通。
// CompareWindow 为 ui/src 私有类，直接编译其源文件（连带控制器 + ThumbnailModel）。

#include "CompareWindow.h"
#include "CompareController.h"
#include "CompareStripDelegate.h"
#include "CullStore.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name, Qt::GlobalColor c) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}
}  // namespace

class CompareWindowTest : public QObject {
    Q_OBJECT
private slots:
    void constructsWithDefaults();
    void modeSwitchExpandsPanes();
    void loadIntoActiveChangesPath();
    void decodeReturnsImage();
    void modeSyncsToggleButtons();
    void cullAdoptActsOnActivePane();
    void cullRatingActsOnActivePane();
    void cullBestExclusiveAcrossPanes();
    void cullPersistsViaConfig();
    void sliderButtonSwitchesMode();
    void similaritySortClustersStrip();   // C2
    void sliderPaintSmoke();
    void stripDelegateInstalled();
    void stripBadgePaintSmoke();
    void exportAdoptedToCopiesAdopted();
    void moveRejectedToSubfolderRelocates();
    void batchButtonsEnabledByVerdict();
    void monoZoomLabelHasCjkFallback();

private:
    QStringList makePaths(QTemporaryDir& tmp) {
        QDir dir(tmp.path());
        return {writePng(dir, QStringLiteral("a.png"), Qt::red),
                writePng(dir, QStringLiteral("b.png"), Qt::green),
                writePng(dir, QStringLiteral("c.png"), Qt::blue)};
    }

    // P07 扩容:dock 头计数/缩放滑杆联动/完成选片钮。
    void dockHeadSliderAndDoneButton() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList paths{writePng(dir, QStringLiteral("a.png"), Qt::red),
                                writePng(dir, QStringLiteral("b.png"), Qt::green)};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("CompareDock"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        auto* head = w.findChild<QLabel*>(QStringLiteral("cmpHead"));
        QVERIFY(head);
        QVERIFY(head->text().contains(QStringLiteral("候选 · 2 张")));
        QVERIFY(head->text().contains(QStringLiteral("活动槽 A")));

        auto* slider = w.findChild<QSlider*>(QStringLiteral("cmpZoomSlider"));
        QVERIFY(slider);
        QCOMPARE(slider->minimum(), 100);
        QCOMPARE(slider->maximum(), 400);
        slider->setValue(200);
        QCOMPARE(w.controllerForTest()->zoom(), 200);

        auto* done = w.findChild<QPushButton*>(QStringLiteral("cullDone"));
        QVERIFY(done);
        QVERIFY(done->isVisibleTo(&w));   // 已入 cullBar 布局(回归:曾漏 addWidget)
    }
};

void CompareWindowTest::constructsWithDefaults() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
    QCOMPARE(w.controllerForTest()->candidateCount(), 3);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip && strip->model());
    QCOMPARE(strip->model()->rowCount(), 3);
}

void CompareWindowTest::modeSwitchExpandsPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    w.controllerForTest()->setMode(CompareMode::Four);
    QCOMPARE(w.controllerForTest()->paneCount(), 4);
}

void CompareWindowTest::loadIntoActiveChangesPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* c = w.controllerForTest();
    c->setActivePane(1);
    c->loadIntoActivePane(2);
    QVERIFY(c->pathForPane(1).endsWith(QStringLiteral("c.png")));
}

void CompareWindowTest::decodeReturnsImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare4"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    const QImage img = w.decodeCandidate(0);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(16, 16));
}

void CompareWindowTest::modeSyncsToggleButtons() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare5"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* two  = w.findChild<QPushButton*>(QStringLiteral("cmpTwoBtn"));
    auto* four = w.findChild<QPushButton*>(QStringLiteral("cmpFourBtn"));
    QVERIFY(two && four);
    QVERIFY(two->isChecked());
    QVERIFY(!four->isChecked());
    w.controllerForTest()->setMode(CompareMode::Four);   // 键盘路径同样经 controller -> changed
    QVERIFY(four->isChecked());
    QVERIFY(!two->isChecked());
}

void CompareWindowTest::cullAdoptActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setActivePane(1);
    auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
    QVERIFY(adopt);
    adopt->click();
    const QString active = w.controllerForTest()->pathForPane(1);
    QVERIFY(w.cullStoreForTest()->record(active).verdict == janus::ui::Verdict::Adopt);
    auto* counts = w.findChild<QLabel*>(QStringLiteral("cullCounts"));
    QVERIFY(counts && counts->text().contains(QStringLiteral("采用 1")));
}

void CompareWindowTest::cullRatingActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* star3 = w.findChild<QPushButton*>(QStringLiteral("cullStar3"));
    QVERIFY(star3);
    star3->click();
    const QString active = w.controllerForTest()->pathForPane(0);
    QCOMPARE(w.cullStoreForTest()->record(active).rating, 3);
}

void CompareWindowTest::cullBestExclusiveAcrossPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* best = w.findChild<QPushButton*>(QStringLiteral("cullBest"));
    QVERIFY(best);
    const QString p0 = w.controllerForTest()->pathForPane(0);
    best->click();                                   // 活动=0 设最佳
    w.controllerForTest()->setActivePane(1);
    const QString p1 = w.controllerForTest()->pathForPane(1);
    best->click();                                   // 活动=1 设最佳（互斥）
    QVERIFY(!w.cullStoreForTest()->record(p0).best);
    QVERIFY(w.cullStoreForTest()->record(p1).best);
}

void CompareWindowTest::cullPersistsViaConfig() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCullRT"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QString active;
    {
        CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
        auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
        QVERIFY(adopt);
        adopt->click();
        active = w.controllerForTest()->pathForPane(0);
    }
    janus::ui::CullStore reopened(&cfg);
    QVERIFY(reopened.record(active).verdict == janus::ui::Verdict::Adopt);
}

// C2:两对近似图乱序 [A,B,A2,B2] → 点「相似排序」→ 胶片序聚拢(A 组
// 相邻、B 组相邻),窗格从新序首张装填。
void CompareWindowTest::similaritySortClustersStrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const auto writePattern = [&dir](const QString& name, int blockX,
                                     bool invert) {
        QImage img(64, 48, QImage::Format_RGB32);
        QPainter p(&img);
        for (int x = 0; x < 64; ++x) {
            const int g = invert ? 255 - x * 4 : x * 4;
            p.setPen(QColor(g, g, g));
            p.drawLine(x, 0, x, 47);
        }
        p.fillRect(blockX, 12, 18, 18, invert ? Qt::white : Qt::black);
        const QString path = dir.absoluteFilePath(name);
        if (!img.save(path, "PNG")) qFatal("save failed");
        return path;
    };
    const QString a  = writePattern(QStringLiteral("a.png"), 10, false);
    const QString b  = writePattern(QStringLiteral("b.png"), 40, true);
    const QString a2 = writePattern(QStringLiteral("a2.png"), 12, false);
    const QString b2 = writePattern(QStringLiteral("b2.png"), 42, true);

    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                 QStringLiteral("CmpSortSim"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), {a, b, a2, b2}, 0, &cfg);
    auto* btn = w.findChild<QPushButton*>(QStringLiteral("cmpSortSim"));
    QVERIFY(btn);
    btn->click();
    // 后台哈希完成后按钮恢复文字,候选序聚拢:a 后紧邻 a2。
    QTRY_COMPARE_WITH_TIMEOUT(btn->text(), QStringLiteral("相似排序"), 5000);
    const QStringList sorted = w.controllerForTest()->candidates();
    QCOMPARE(sorted.at(0), a);
    QCOMPARE(sorted.at(1), a2);
    const int posB  = int(sorted.indexOf(b));
    const int posB2 = int(sorted.indexOf(b2));
    QCOMPARE(qAbs(posB - posB2), 1);
    QCOMPARE(w.controllerForTest()->pathForPane(0), a);   // 新序首张装填

    // 锚点回归:活动窗格装入 b 后再排序 → b 居首且 b2 紧邻。
    const QStringList cur = w.controllerForTest()->candidates();
    w.controllerForTest()->setActivePane(0);
    w.controllerForTest()->loadIntoActivePane(int(cur.indexOf(b)));
    btn->click();
    QTRY_COMPARE_WITH_TIMEOUT(btn->text(), QStringLiteral("相似排序"), 5000);
    const QStringList re = w.controllerForTest()->candidates();
    QCOMPARE(re.at(0), b);
    QCOMPARE(re.at(1), b2);
    QCOMPARE(w.controllerForTest()->pathForPane(0), b);
}

void CompareWindowTest::sliderButtonSwitchesMode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* sliderBtn = w.findChild<QPushButton*>(QStringLiteral("cmpSliderBtn"));
    QVERIFY(sliderBtn);
    sliderBtn->click();
    QVERIFY(w.controllerForTest()->mode() == CompareMode::Slider);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
}

void CompareWindowTest::sliderPaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setMode(CompareMode::Slider);
    w.controllerForTest()->setSplit(70);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // paintSlider 不崩
    QVERIFY(!shot.isNull());
}

void CompareWindowTest::stripDelegateInstalled() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip);
    QVERIFY(qobject_cast<janus::ui::CompareStripDelegate*>(strip->itemDelegate()) != nullptr);
}

void CompareWindowTest::stripBadgePaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[0], janus::ui::Verdict::Adopt);
    w.cullStoreForTest()->setRating(paths[0], 3);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // delegate 叠徽标不崩
    QVERIFY(!shot.isNull());
}

void CompareWindowTest::exportAdoptedToCopiesAdopted() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[0], janus::ui::Verdict::Adopt);   // 仅 a 采用
    QTemporaryDir dest; QVERIFY(dest.isValid());
    const int n = w.exportAdoptedTo(dest.path());
    QCOMPARE(n, 1);
    QVERIFY(QFile::exists(QDir(dest.path()).absoluteFilePath(QStringLiteral("a.png"))));
    QVERIFY(QFile::exists(paths[0]));                                        // 复制:原件仍在
}

void CompareWindowTest::moveRejectedToSubfolderRelocates() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[1], janus::ui::Verdict::Reject);  // b 淘汰
    const int n = w.moveRejectedToSubfolder();
    QCOMPARE(n, 1);
    const QString moved = QDir(tmp.path()).absoluteFilePath(QStringLiteral("_rejected/b.png"));
    QVERIFY(QFile::exists(moved));
    QVERIFY(!QFile::exists(paths[1]));                                       // 原路径消失
}

void CompareWindowTest::batchButtonsEnabledByVerdict() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* exportBtn = w.findChild<QPushButton*>(QStringLiteral("cullExport"));
    auto* moveBtn = w.findChild<QPushButton*>(QStringLiteral("cullMoveReject"));
    QVERIFY(exportBtn && moveBtn);
    QVERIFY(!exportBtn->isEnabled());                  // 初始无裁决 → 皆禁用
    QVERIFY(!moveBtn->isEnabled());
    auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
    QVERIFY(adopt);
    adopt->click();                                    // 活动=0 采用 → 导出启用
    QVERIFY(exportBtn->isEnabled());
    QVERIFY(!moveBtn->isEnabled());
    w.controllerForTest()->setActivePane(1);
    auto* reject = w.findChild<QPushButton*>(QStringLiteral("cullReject"));
    QVERIFY(reject);
    reject->click();                                   // 活动=1 淘汰 → 移走启用
    QVERIFY(moveBtn->isEnabled());
}

// 回归：缩放标签为 mono 字体，其字体栈含 CJK 回退，避免中文场景豆腐块。
void CompareWindowTest::monoZoomLabelHasCjkFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpFont"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0);
    // CJK 回退换系统雅黑(片F1:NotoSansSC 不再打包,内存 ~186MB)
    QVERIFY(w.styleSheet().contains(QStringLiteral("'Microsoft YaHei'")));
}

QTEST_MAIN(CompareWindowTest)
#include "CompareWindowTest.moc"
