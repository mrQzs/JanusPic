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
#include <QImage>
#include <QLabel>
#include <QListView>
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
    void sliderPaintSmoke();
    void stripDelegateInstalled();
    void stripBadgePaintSmoke();

private:
    QStringList makePaths(QTemporaryDir& tmp) {
        QDir dir(tmp.path());
        return {writePng(dir, QStringLiteral("a.png"), Qt::red),
                writePng(dir, QStringLiteral("b.png"), Qt::green),
                writePng(dir, QStringLiteral("c.png"), Qt::blue)};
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

QTEST_MAIN(CompareWindowTest)
#include "CompareWindowTest.moc"
