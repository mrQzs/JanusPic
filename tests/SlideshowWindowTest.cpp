#include "SlideshowWindow.h"
#include "SlideshowController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QApplication>
#include <QDir>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::blue);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}
}

class SlideshowWindowTest : public QObject {
    Q_OBJECT
private slots:
    void showsCounterAndNameAndAdvances() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png")),
                          writePng(dir, QStringLiteral("c.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, 5, true);
        w.showFullScreen();

        auto* counter = w.findChild<QLabel*>(QStringLiteral("ssCounter"));
        auto* name    = w.findChild<QLabel*>(QStringLiteral("ssName"));
        QVERIFY(counter && name);
        QCOMPARE(counter->text(), QStringLiteral("1/3"));
        QVERIFY(name->text().contains(QStringLiteral("a.png")));

        w.controllerForTest()->next();
        QCOMPARE(counter->text(), QStringLiteral("2/3"));
        QVERIFY(name->text().contains(QStringLiteral("b.png")));
    }

    // 回归：mono 标签（计数器/间隔）字体栈含 CJK 回退，避免中文场景豆腐块。
    void monoLabelsHaveCjkFallback() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SlideFont"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, 5, true);
        QVERIFY(w.styleSheet().contains(QStringLiteral("'Noto Sans SC'")));
    }

    void escClosesAndEmitsClosing() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow2"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, 7, false);
        w.showFullScreen();
        QSignalSpy closeSpy(&w, &SlideshowWindow::closing);

        QKeyEvent ev(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&w, &ev);

        QVERIFY(!w.isVisible());
        QCOMPARE(closeSpy.count(), 1);
        QCOMPARE(closeSpy.first().at(0).toInt(), 7);      // 间隔回传
        QCOMPARE(closeSpy.first().at(1).toBool(), false); // 循环回传
    }
};

QTEST_MAIN(SlideshowWindowTest)
#include "SlideshowWindowTest.moc"
