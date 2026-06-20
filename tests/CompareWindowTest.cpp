// 对比选片 · 窗口冒烟：默认 2 联、胶片条候选数、模式扩展、载图改活动窗格路径、解码接通。
// CompareWindow 为 ui/src 私有类，直接编译其源文件（连带控制器 + ThumbnailModel）。

#include "CompareWindow.h"
#include "CompareController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QDir>
#include <QImage>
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

QTEST_MAIN(CompareWindowTest)
#include "CompareWindowTest.moc"
