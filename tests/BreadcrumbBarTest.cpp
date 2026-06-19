#include "BreadcrumbBar.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>

using janus::ui::BreadcrumbBar;

class BreadcrumbBarTest : public QObject {
    Q_OBJECT
private slots:
    void splitsPathIntoSegments() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString leaf = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        const auto btns = bar.findChildren<QToolButton*>();
        QVERIFY(btns.size() >= 2);
        QCOMPARE(btns.last()->text(), QStringLiteral("beta"));
    }
    void clickingSegmentEmitsCumulativePath() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString alpha = QDir(tmp.path()).absoluteFilePath("alpha");
        const QString leaf  = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        QSignalSpy spy(&bar, &BreadcrumbBar::navigate);
        QToolButton* alphaBtn = nullptr;
        for (QToolButton* b : bar.findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("alpha")) alphaBtn = b;
        QVERIFY(alphaBtn);
        alphaBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(QDir(spy.at(0).at(0).toString()).absolutePath(), QDir(alpha).absolutePath());
    }
};

QTEST_MAIN(BreadcrumbBarTest)
#include "BreadcrumbBarTest.moc"
