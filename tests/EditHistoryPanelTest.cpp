#include "EditHistoryPanel.h"

#include "janus/core/EditRecord.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimer>
#include <QToolButton>
#include <QtTest>

using janus::core::EditStep;
using janus::ui::EditHistoryPanel;

namespace {
EditStep makeParamStep(const QString& opId, const QString& title, const QString& detail,
                       bool enabled = true) {
    EditStep s;
    s.kind = EditStep::Kind::Parametric;
    s.opId = opId;
    s.title = title;
    s.detail = detail;
    s.enabled = enabled;
    return s;
}

EditStep makeRasterStep(const QString& title) {
    EditStep s;
    s.kind = EditStep::Kind::Raster;
    s.opId = QStringLiteral("com.janus.annotate");
    s.title = title;
    s.rasterBlob = QStringLiteral("blob_0.png");
    s.enabled = true;
    return s;
}
}  // namespace

class EditHistoryPanelTest : public QObject {
    Q_OBJECT
private slots:
    void emptyStateAndHeaderButtons();
    void setStepsPopulatesMixedKindsAndNullCallbacks();
    void stepInteractionsEmitIndexedSignals();
    void contextMenuTriggersToggleDeleteAndCancelsCleanly();
    void resettingStepsDeletesOldCards();
};

void EditHistoryPanelTest::emptyStateAndHeaderButtons() {
    EditHistoryPanel panel;
    QCOMPARE(panel.objectName(), QStringLiteral("editHistoryPanel"));
    QCOMPARE(panel.stepCount(), 0);

    auto* revert = panel.findChild<QPushButton*>(QStringLiteral("editHistoryRevert"));
    auto* close = panel.findChild<QToolButton*>(QStringLiteral("editHistoryClose"));
    QVERIFY(revert && close);

    QSignalSpy revertSpy(&panel, &EditHistoryPanel::revertRequested);
    QSignalSpy closeSpy(&panel, &EditHistoryPanel::closeRequested);
    revert->click();
    close->click();
    QCOMPARE(revertSpy.count(), 1);
    QCOMPARE(closeSpy.count(), 1);
}

void EditHistoryPanelTest::setStepsPopulatesMixedKindsAndNullCallbacks() {
    EditHistoryPanel panel;
    // Empty title falls back to opId; empty detail omits sub-label; null callbacks are safe.
    QVector<EditStep> initial{
        makeParamStep(QStringLiteral("op.fallback"), QString(), QString(), true),
        makeRasterStep(QStringLiteral("Annotate")),
    };
    panel.setSteps(initial, QStringLiteral("photo.png"), nullptr, nullptr);
    QCOMPARE(panel.stepCount(), 2);

    auto* fileLbl = panel.findChild<QLabel*>(QStringLiteral("editHistoryFile"));
    QVERIFY(fileLbl);
    QCOMPARE(fileLbl->text(), QStringLiteral("photo.png"));

    auto* card0 = panel.findChild<QFrame*>(QStringLiteral("editStep0"));
    auto* card1 = panel.findChild<QFrame*>(QStringLiteral("editStep1"));
    QVERIFY(card0 && card1);
    QCOMPARE(card0->property("janusEditStep").toString(), QStringLiteral("on"));
    QCOMPARE(card1->property("janusEditStep").toString(), QStringLiteral("dim"));
    QVERIFY(card0->accessibleName().contains(QStringLiteral("op.fallback")));
    QVERIFY(card1->accessibleName().contains(QStringLiteral("像素级操作")));
    QVERIFY(!panel.findChild<QPushButton*>(QStringLiteral("editStepAdjust0")));

    // Mixed state with callbacks: adjustable, disabled, missing
    QVector<EditStep> mixed{
        makeParamStep(QStringLiteral("op.crop"), QStringLiteral("Crop"), QStringLiteral("16:9"), true),
        makeParamStep(QStringLiteral("op.tone"), QStringLiteral("Tone"), QStringLiteral("+10"), false),
        makeParamStep(QStringLiteral("op.missing"), QStringLiteral("Missing"), QStringLiteral("x"), true),
        makeRasterStep(QStringLiteral("Mosaic")),
    };
    panel.setSteps(
        mixed, QStringLiteral("raw.dng"),
        [](int i) { return i == 0; },
        [](int i) { return i == 2; });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(panel.stepCount(), 4);

    QVERIFY(panel.findChild<QPushButton*>(QStringLiteral("editStepAdjust0")));
    QVERIFY(!panel.findChild<QPushButton*>(QStringLiteral("editStepAdjust1")));
    auto* c1 = panel.findChild<QFrame*>(QStringLiteral("editStep1"));
    auto* c2 = panel.findChild<QFrame*>(QStringLiteral("editStep2"));
    QVERIFY(c1 && c2);
    QCOMPARE(c1->property("janusEditStep").toString(), QStringLiteral("dim"));
    QCOMPARE(c2->property("janusEditStep").toString(), QStringLiteral("missing"));
    QVERIFY(c1->accessibleName().contains(QStringLiteral("已停用")));
    QVERIFY(c2->accessibleName().contains(QStringLiteral("所需插件未启用")));
}

void EditHistoryPanelTest::stepInteractionsEmitIndexedSignals() {
    EditHistoryPanel panel;
    QVector<EditStep> steps{
        makeParamStep(QStringLiteral("op.crop"), QStringLiteral("Crop"), QStringLiteral("1:1"), true),
        makeParamStep(QStringLiteral("op.tone"), QStringLiteral("Tone"), QStringLiteral("+5"), false),
    };
    panel.setSteps(
        steps, QStringLiteral("a.jpg"),
        [](int i) { return i == 0; },
        [](int) { return false; });

    auto* adjust0 = panel.findChild<QPushButton*>(QStringLiteral("editStepAdjust0"));
    auto* card0 = panel.findChild<QFrame*>(QStringLiteral("editStep0"));
    auto* card1 = panel.findChild<QFrame*>(QStringLiteral("editStep1"));
    QVERIFY(adjust0 && card0 && card1);

    QSignalSpy adjustSpy(&panel, &EditHistoryPanel::adjustRequested);
    QSignalSpy toggleSpy(&panel, &EditHistoryPanel::toggleRequested);
    QSignalSpy deleteSpy(&panel, &EditHistoryPanel::deleteRequested);

    adjust0->click();
    QCOMPARE(adjustSpy.count(), 1);
    QCOMPARE(adjustSpy.takeFirst().at(0).toInt(), 0);

    QKeyEvent spaceEv(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QCoreApplication::sendEvent(card0, &spaceEv);
    QCOMPARE(toggleSpy.count(), 1);
    QCOMPARE(toggleSpy.takeFirst().at(0).toInt(), 0);

    QKeyEvent delEv(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QCoreApplication::sendEvent(card1, &delEv);
    QCOMPARE(deleteSpy.count(), 1);
    QCOMPARE(deleteSpy.takeFirst().at(0).toInt(), 1);

    QKeyEvent retEv(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(card0, &retEv);
    QCOMPARE(adjustSpy.count(), 1);
    QCOMPARE(adjustSpy.takeFirst().at(0).toInt(), 0);

    QMouseEvent dblEv(QEvent::MouseButtonDblClick, QPointF(4, 4), QPointF(4, 4),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(card1, &dblEv);
    QCOMPARE(adjustSpy.count(), 1);
    QCOMPARE(adjustSpy.takeFirst().at(0).toInt(), 1);
}

void EditHistoryPanelTest::contextMenuTriggersToggleDeleteAndCancelsCleanly() {
    EditHistoryPanel panel;
    panel.resize(360, 420);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));

    QVector<EditStep> steps{
        makeParamStep(QStringLiteral("op.one"), QStringLiteral("One"), QStringLiteral("d1"), true),
        makeParamStep(QStringLiteral("op.two"), QStringLiteral("Two"), QStringLiteral("d2"), false),
    };
    panel.setSteps(steps, QStringLiteral("b.jpg"), nullptr, nullptr);

    auto* card0 = panel.findChild<QFrame*>(QStringLiteral("editStep0"));
    auto* card1 = panel.findChild<QFrame*>(QStringLiteral("editStep1"));
    QVERIFY(card0 && card1);

    QSignalSpy toggleSpy(&panel, &EditHistoryPanel::toggleRequested);
    QSignalSpy deleteSpy(&panel, &EditHistoryPanel::deleteRequested);

    QString firstMenuToggleText;
    QTimer::singleShot(0, &panel, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            const auto acts = menu->actions();
            if (acts.size() >= 2) {
                firstMenuToggleText = acts.at(0)->text();
                QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                                  menu->actionGeometry(acts.at(0)).center());
            }
            if (menu->isVisible()) menu->close();
        }
    });
    QContextMenuEvent ctx0(QContextMenuEvent::Mouse, QPoint(5, 5),
                           card0->mapToGlobal(QPoint(5, 5)));
    QCoreApplication::sendEvent(card0, &ctx0);
    QCOMPARE(firstMenuToggleText, QStringLiteral("停用这一步"));
    QCOMPARE(toggleSpy.count(), 1);
    QCOMPARE(toggleSpy.takeFirst().at(0).toInt(), 0);

    QString secondMenuToggleText;
    QTimer::singleShot(0, &panel, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            const auto acts = menu->actions();
            if (acts.size() >= 2) {
                secondMenuToggleText = acts.at(0)->text();
                QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                                  menu->actionGeometry(acts.at(1)).center());
            }
            if (menu->isVisible()) menu->close();
        }
    });
    QContextMenuEvent ctx1(QContextMenuEvent::Mouse, QPoint(5, 5),
                           card1->mapToGlobal(QPoint(5, 5)));
    QCoreApplication::sendEvent(card1, &ctx1);
    QCOMPARE(secondMenuToggleText, QStringLiteral("启用这一步"));
    QCOMPARE(deleteSpy.count(), 1);
    QCOMPARE(deleteSpy.takeFirst().at(0).toInt(), 1);

    // Dismissing context menu without picking an action emits nothing
    QTimer::singleShot(0, &panel, [] {
        if (QWidget* popup = QApplication::activePopupWidget()) popup->close();
    });
    QContextMenuEvent ctxCancel(QContextMenuEvent::Mouse, QPoint(5, 5),
                                card0->mapToGlobal(QPoint(5, 5)));
    QCoreApplication::sendEvent(card0, &ctxCancel);
    QCOMPARE(toggleSpy.count(), 0);
    QCOMPARE(deleteSpy.count(), 0);
}

void EditHistoryPanelTest::resettingStepsDeletesOldCards() {
    EditHistoryPanel panel;
    QVector<EditStep> steps{
        makeParamStep(QStringLiteral("op.a"), QStringLiteral("A"), QStringLiteral("1")),
        makeParamStep(QStringLiteral("op.b"), QStringLiteral("B"), QStringLiteral("2")),
    };
    panel.setSteps(steps, QStringLiteral("c.jpg"), nullptr, nullptr);
    QCOMPARE(panel.stepCount(), 2);
    QVERIFY(panel.findChild<QFrame*>(QStringLiteral("editStep0")));
    QVERIFY(panel.findChild<QFrame*>(QStringLiteral("editStep1")));

    panel.setSteps({}, QStringLiteral("c.jpg"), nullptr, nullptr);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
    QCOMPARE(panel.stepCount(), 0);
    QVERIFY(!panel.findChild<QFrame*>(QStringLiteral("editStep0")));
    QVERIFY(!panel.findChild<QFrame*>(QStringLiteral("editStep1")));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(EditHistoryPanel, EditHistoryPanelTest)
#include "EditHistoryPanelTest.moc"
