// Tests use real widget keyboard dispatch. Synthetic drag events below cover
// MIME and model boundaries only, not the operating system's native drag loop.
#include "DailyToolbarLayoutDialog.h"

#include <QAccessible>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QTreeWidget>
#include <QtTest>

#include <utility>

using janus::ui::DailyToolbarLayout;
using janus::ui::DailyToolbarLayoutDialog;
using janus::ui::DailyToolbarLayoutModel;

namespace {
using Model = DailyToolbarLayoutModel;
using Positions = QList<QStringList>;

DailyToolbarLayout onlyPositions(Positions positions) {
    return Model::normalize({std::move(positions), Model::knownIds()});
}

QTreeWidget* visibleList(DailyToolbarLayoutDialog& dialog) {
    return dialog.findChild<QTreeWidget*>(QStringLiteral("dailyToolbarVisibleList"));
}

QListWidget* hiddenList(DailyToolbarLayoutDialog& dialog) {
    return dialog.findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
}

bool keyboardClick(DailyToolbarLayoutDialog& dialog, const char* name) {
    auto* button = dialog.findChild<QPushButton*>(QLatin1String(name));
    if (!button || !button->isEnabled()) return false;
    button->setFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    const bool focused = button->hasFocus();
    QTest::keyClick(button, Qt::Key_Space);
    return focused;
}

bool selectHidden(DailyToolbarLayoutDialog& dialog, const QString& id) {
    auto* hidden = hiddenList(dialog);
    if (!hidden) return false;
    for (int row = 0; row < hidden->count(); ++row) {
        if (hidden->item(row)->data(Qt::UserRole).toString() == id) {
            hidden->setCurrentRow(row);
            hidden->setFocus();
            return true;
        }
    }
    return false;
}

QByteArray dragPayload(const DailyToolbarLayoutDialog& dialog, const QStringList& ids) {
    QJsonArray payload;
    payload.append(dialog.property("dailyToolbarDragToken").toString());
    for (const auto& id : ids) payload.append(id);
    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

struct DragResult {
    bool entered = false;
    bool dropped = false;
};

DragResult syntheticDrop(QWidget* viewport, QPoint point, const QMimeData& mime) {
    QDragEnterEvent enter(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &enter);
    QDragMoveEvent move(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &move);
    QDropEvent drop(QPointF(point), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &drop);
    return {enter.isAccepted(), drop.isAccepted()};
}

void verifyCompleteLayout(const DailyToolbarLayout& layout) {
    QStringList actual = Model::visibleIds(layout) + layout.hidden;
    QStringList expected = Model::knownIds();
    actual.sort();
    expected.sort();
    QCOMPARE(actual, expected);
    for (const auto& position : layout.positions) QVERIFY(!position.isEmpty());
}
} // namespace

class DailyToolbarLayoutDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void keyboardGroupsAndSplitsSelectedMember();
    void keyboardMovesWholeGroupAndPreservesSelection();
    void keyboardReordersChildrenWithinGroup();
    void keyboardMergesAndSplitsWholeGroups();
    void keyboardHidesAndRestoresGroupMembers();
    void hiddenKeyboardMovesDoNotAffectVisibleSelection();
    void resetAndCancelRemainDraftOnly();
    void acceptReturnsTheEditedDraft();
    void controlsHaveAccessibleNamesAndTabReachability();
    void unsupportedSchemaNoticeDoesNotReplaceDraftOnCancel();
    void syntheticMimeRejectsForeignAndMalformedPayloads();
    void syntheticDropsCoverCenterEdgesAndHiddenList();
};

void DailyToolbarLayoutDialogTest::keyboardGroupsAndSplitsSelectedMember() {
    DailyToolbarLayoutDialog dialog(onlyPositions({{"open"}, {"browse"}, {"prev"}}));
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    tree->setCurrentItem(tree->topLevelItem(0));
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(), QStringList{"browse"});
    QVERIFY(keyboardClick(dialog, "dailyToolbarGroupButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open", "browse"}, {"prev"}}));
    QVERIFY(tree->currentItem());
    QVERIFY(tree->currentItem()->parent());
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(), QStringList{"browse"});
    QVERIFY(keyboardClick(dialog, "dailyToolbarUngroupButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open"}, {"browse"}, {"prev"}}));
    QVERIFY(!tree->currentItem()->parent());
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::keyboardMovesWholeGroupAndPreservesSelection() {
    const auto original = onlyPositions({{"open", "browse"}, {"prev"}, {"next", "fit"}});
    DailyToolbarLayoutDialog dialog(original);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    tree->setCurrentItem(tree->topLevelItem(0));
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions,
             Positions({{"prev"}, {"open", "browse"}, {"next", "fit"}}));
    QVERIFY(tree->currentItem());
    QVERIFY(!tree->currentItem()->parent());
    QCOMPARE(tree->indexOfTopLevelItem(tree->currentItem()), 1);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(),
             QStringList({"open", "browse"}));
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    QCOMPARE(dialog.result().hidden, original.hidden);
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::keyboardReordersChildrenWithinGroup() {
    const auto original = onlyPositions({{"open", "browse", "prev"}, {"next"}});
    DailyToolbarLayoutDialog dialog(original);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    tree->setCurrentItem(tree->topLevelItem(0));
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(), QStringList{"open"});
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions, Positions({{"browse", "open", "prev"}, {"next"}}));
    QVERIFY(tree->currentItem()->parent());
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(), QStringList{"browse"});
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open", "prev", "browse"}, {"next"}}));
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open", "prev", "browse"}, {"next"}}));
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::keyboardMergesAndSplitsWholeGroups() {
    DailyToolbarLayoutDialog dialog(onlyPositions({{"open", "browse"}, {"prev", "next"}, {"fit"}}));
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    tree->setCurrentItem(tree->topLevelItem(1));
    QVERIFY(keyboardClick(dialog, "dailyToolbarGroupButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open", "browse", "prev", "next"}, {"fit"}}));
    tree->setCurrentItem(tree->topLevelItem(0));
    QVERIFY(keyboardClick(dialog, "dailyToolbarUngroupButton"));
    QCOMPARE(dialog.result().positions,
             Positions({{"open"}, {"browse"}, {"prev"}, {"next"}, {"fit"}}));
    QCOMPARE(tree->topLevelItemCount(), 5);
    for (int row = 0; row < tree->topLevelItemCount(); ++row)
        QCOMPARE(tree->topLevelItem(row)->childCount(), 0);
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::keyboardHidesAndRestoresGroupMembers() {
    DailyToolbarLayoutDialog dialog(onlyPositions({{"open", "browse"}, {"prev"}, {"next"}}));
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    auto* hidden = hiddenList(dialog);
    QVERIFY(tree);
    QVERIFY(hidden);
    tree->setCurrentItem(tree->topLevelItem(0));
    QVERIFY(keyboardClick(dialog, "dailyToolbarHideButton"));
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}}));
    QCOMPARE(dialog.result().hidden.last(2), QStringList({"open", "browse"}));
    QVERIFY(hidden->currentItem());
    QCOMPARE(hidden->currentItem()->data(Qt::UserRole).toString(), QStringLiteral("open"));
    QVERIFY(!tree->currentItem());
    QVERIFY(keyboardClick(dialog, "dailyToolbarShowButton"));
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}, {"open"}}));
    QVERIFY(!dialog.result().hidden.contains("open"));
    QVERIFY(!hidden->currentItem());
    QVERIFY(selectHidden(dialog, "browse"));
    QVERIFY(!tree->currentItem());
    QVERIFY(keyboardClick(dialog, "dailyToolbarShowButton"));
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}, {"open"}, {"browse"}}));
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::hiddenKeyboardMovesDoNotAffectVisibleSelection() {
    const auto original = onlyPositions({{"open", "browse"}, {"prev"}});
    DailyToolbarLayoutDialog dialog(original);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    auto* hidden = hiddenList(dialog);
    QVERIFY(tree);
    QVERIFY(hidden);
    tree->setCurrentItem(tree->topLevelItem(0));
    QVERIFY(selectHidden(dialog, "next"));
    QVERIFY(!tree->currentItem());
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    QCOMPARE(dialog.result().hidden.first(3), QStringList({"fit", "next", "actual"}));
    QVERIFY(hidden->currentItem());
    QCOMPARE(hidden->currentItem()->data(Qt::UserRole).toString(), QStringLiteral("next"));
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().hidden, original.hidden);
    QVERIFY(keyboardClick(dialog, "dailyToolbarHideButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    tree->setCurrentItem(tree->topLevelItem(1));
    QVERIFY(!hidden->currentItem());
    QVERIFY(keyboardClick(dialog, "dailyToolbarShowButton"));
    QCOMPARE(dialog.result().positions, original.positions);
    QVERIFY(keyboardClick(dialog, "dailyToolbarUpButton"));
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"open", "browse"}}));
    verifyCompleteLayout(dialog.result());
}

void DailyToolbarLayoutDialogTest::resetAndCancelRemainDraftOnly() {
    const auto original = onlyPositions({{"next", "prev"}, {"fit", "actual"}});
    const QVariantMap stored = Model::toVariant(original);
    DailyToolbarLayoutDialog dialog(original);
    QSignalSpy accepted(&dialog, &QDialog::accepted);
    QSignalSpy rejected(&dialog, &QDialog::rejected);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(keyboardClick(dialog, "dailyToolbarResetButton"));
    QCOMPARE(dialog.result().positions, Model::defaults().positions);
    QVERIFY(dialog.result().hidden.isEmpty());
    QCOMPARE(accepted.count(), 0);
    QCOMPARE(rejected.count(), 0);
    QVERIFY(dialog.isVisible());
    auto* buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("dailyToolbarDialogButtons"));
    QVERIFY(buttons);
    auto* cancel = buttons->button(QDialogButtonBox::Cancel);
    QVERIFY(cancel);
    cancel->setFocus();
    QTest::keyClick(cancel, Qt::Key_Space);
    QCOMPARE(accepted.count(), 0);
    QCOMPARE(rejected.count(), 1);
    QCOMPARE(static_cast<const QDialog&>(dialog).result(), int(QDialog::Rejected));
    QCOMPARE(Model::toVariant(original), stored);
    DailyToolbarLayoutDialog reopened(original);
    QCOMPARE(reopened.result().positions, original.positions);
    QCOMPARE(reopened.result().hidden, original.hidden);
}

void DailyToolbarLayoutDialogTest::acceptReturnsTheEditedDraft() {
    const auto original = onlyPositions({{"open"}, {"browse"}});
    DailyToolbarLayoutDialog dialog(original);
    QSignalSpy accepted(&dialog, &QDialog::accepted);
    QSignalSpy rejected(&dialog, &QDialog::rejected);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    tree->setCurrentItem(tree->topLevelItem(1));
    QVERIFY(keyboardClick(dialog, "dailyToolbarGroupButton"));
    QCOMPARE(accepted.count(), 0);
    auto* buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("dailyToolbarDialogButtons"));
    QVERIFY(buttons);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    QVERIFY(ok);
    ok->setFocus();
    QTest::keyClick(ok, Qt::Key_Space);
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(rejected.count(), 0);
    QCOMPARE(static_cast<const QDialog&>(dialog).result(), int(QDialog::Accepted));
    QCOMPARE(dialog.result().positions, Positions({{"open", "browse"}}));
    QCOMPARE(dialog.result().hidden, original.hidden);
    QCOMPARE(original.positions, Positions({{"open"}, {"browse"}}));
}

void DailyToolbarLayoutDialogTest::controlsHaveAccessibleNamesAndTabReachability() {
    DailyToolbarLayoutDialog dialog(Model::defaults());
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QList<QWidget*> controls{visibleList(dialog), hiddenList(dialog)};
    for (const char* name : {"dailyToolbarUpButton", "dailyToolbarDownButton", "dailyToolbarGroupButton",
                             "dailyToolbarUngroupButton", "dailyToolbarHideButton", "dailyToolbarShowButton",
                             "dailyToolbarResetButton"}) {
        controls.append(dialog.findChild<QPushButton*>(QLatin1String(name)));
    }
    auto* buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("dailyToolbarDialogButtons"));
    QVERIFY(buttons);
    controls.append(buttons->button(QDialogButtonBox::Ok));
    controls.append(buttons->button(QDialogButtonBox::Cancel));
    for (auto* control : controls) {
        QVERIFY(control);
        QVERIFY(control->focusPolicy() & Qt::TabFocus);
        auto* accessible = QAccessible::queryAccessibleInterface(control);
        QVERIFY(accessible);
        QVERIFY(!accessible->text(QAccessible::Name).trimmed().isEmpty());
    }
    QVERIFY(!visibleList(dialog)->accessibleName().isEmpty());
    QVERIFY(!hiddenList(dialog)->accessibleName().isEmpty());
    controls.first()->setFocus(Qt::TabFocusReason);
    QSet<QWidget*> visited;
    for (int step = 0; step < controls.size() * 3; ++step) {
        auto* focused = QApplication::focusWidget();
        QVERIFY(focused);
        visited.insert(focused);
        QTest::keyClick(focused, Qt::Key_Tab);
    }
    for (auto* control : controls)
        QVERIFY2(visited.contains(control), qPrintable(control->objectName()));
    QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("dailyToolbarSchemaNotice")));
}

void DailyToolbarLayoutDialogTest::unsupportedSchemaNoticeDoesNotReplaceDraftOnCancel() {
    const QVariantMap future{{"schemaVersion", 42}, {"positions", QStringLiteral("future format")},
                             {"futureSetting", QStringLiteral("preserve")}};
    QVERIFY(!Model::isSupportedVariant(future));
    DailyToolbarLayoutDialog dialog(Model::fromVariant(future), nullptr, true);
    QSignalSpy accepted(&dialog, &QDialog::accepted);
    QSignalSpy rejected(&dialog, &QDialog::rejected);
    auto* notice = dialog.findChild<QLabel*>(QStringLiteral("dailyToolbarSchemaNotice"));
    QVERIFY(notice);
    QVERIFY(!notice->text().isEmpty());
    QVERIFY(notice->wordWrap());
    QCOMPARE(dialog.result().positions, Model::defaults().positions);
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTest::keyClick(&dialog, Qt::Key_Escape);
    QCOMPARE(rejected.count(), 1);
    QCOMPARE(accepted.count(), 0);
    QCOMPARE(future.value("schemaVersion").toInt(), 42);
    QCOMPARE(future.value("positions").toString(), QStringLiteral("future format"));
    QCOMPARE(future.value("futureSetting").toString(), QStringLiteral("preserve"));
}

void DailyToolbarLayoutDialogTest::syntheticMimeRejectsForeignAndMalformedPayloads() {
    const auto original = onlyPositions({{"open"}, {"browse"}, {"prev"}});
    DailyToolbarLayoutDialog dialog(original);
    DailyToolbarLayoutDialog foreign(Model::defaults());
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    QVERIFY(tree);
    const QPoint target = tree->visualItemRect(tree->topLevelItem(0)).center();
    const QList<QByteArray> payloads{
        QByteArrayLiteral("not json"), QByteArrayLiteral("{}"),
        dragPayload(dialog, {}), dragPayload(foreign, {"browse"}),
        dragPayload(dialog, {"unknown"}), dragPayload(dialog, {"edit"}),
        dragPayload(dialog, {"browse", "browse"}), dragPayload(dialog, {"browse", "unknown"})};
    for (const auto& payload : payloads) {
        QMimeData mime;
        mime.setData("application/x-janus-daily-toolbar-tools", payload);
        const auto result = syntheticDrop(tree->viewport(), target, mime);
        QVERIFY(!result.entered);
        QVERIFY(!result.dropped);
        QCOMPARE(dialog.result().positions, original.positions);
        QCOMPARE(dialog.result().hidden, original.hidden);
    }
    QMimeData plainText;
    plainText.setText(QString::fromUtf8(dragPayload(dialog, {"browse"})));
    const auto rejected = syntheticDrop(tree->viewport(), target, plainText);
    QVERIFY(!rejected.entered);
    QVERIFY(!rejected.dropped);
    QCOMPARE(dialog.result().positions, original.positions);
}

void DailyToolbarLayoutDialogTest::syntheticDropsCoverCenterEdgesAndHiddenList() {
    DailyToolbarLayoutDialog dialog(onlyPositions({{"open"}, {"browse"}, {"prev"}, {"next"}}));
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto* tree = visibleList(dialog);
    auto* hidden = hiddenList(dialog);
    QVERIFY(tree);
    QVERIFY(hidden);
    QMimeData mime;
    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"browse"}));
    auto result = syntheticDrop(tree->viewport(), tree->visualItemRect(tree->topLevelItem(0)).center(), mime);
    QVERIFY(result.entered);
    QVERIFY(result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"open", "browse"}, {"prev"}, {"next"}}));

    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"open", "browse"}));
    const QRect lastRect = tree->visualItemRect(tree->topLevelItem(2));
    result = syntheticDrop(tree->viewport(), QPoint(lastRect.center().x(), lastRect.bottom() - 1), mime);
    QVERIFY(result.entered);
    QVERIFY(result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}, {"open", "browse"}}));

    result = syntheticDrop(hidden->viewport(), QPoint(8, hidden->viewport()->height() - 5), mime);
    QVERIFY(result.entered);
    QVERIFY(result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}}));
    QCOMPARE(dialog.result().hidden.last(2), QStringList({"open", "browse"}));

    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"open"}));
    result = syntheticDrop(tree->viewport(), QPoint(8, tree->viewport()->height() - 5), mime);
    QVERIFY(result.entered);
    QVERIFY(result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"prev"}, {"next"}, {"open"}}));
    QVERIFY(!dialog.result().hidden.contains("open"));
    verifyCompleteLayout(dialog.result());
}

QTEST_MAIN(DailyToolbarLayoutDialogTest)
#include "DailyToolbarLayoutDialogTest.moc"
