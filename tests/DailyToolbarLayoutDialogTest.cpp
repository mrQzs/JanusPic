// Tests use real widget keyboard dispatch. Synthetic drag events below cover
// MIME and model boundaries only, not the operating system's native drag loop.
#include "DailyToolbarLayoutDialog.h"

#include <QAccessible>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QTemporaryDir>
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

QPushButton* button(DailyToolbarLayoutDialog& dialog, const char* name) {
    return dialog.findChild<QPushButton*>(QLatin1String(name));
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
    void modeSpecUsesItsCatalogFixedRowsAndNotes();
    void jsonExportImportRoundTripAndCustomDailyCatalog();
    void jsonImportRejectsInvalidPayloadsAndPreservesDraft();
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
    QVERIFY(!button(dialog, "dailyToolbarUpButton")->isEnabled());   // 已在最前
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
    QVERIFY(!button(dialog, "dailyToolbarUpButton")->isEnabled());   // 组内第一个
    QCOMPARE(dialog.result().positions, original.positions);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Down);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toStringList(), QStringList{"browse"});
    QVERIFY(keyboardClick(dialog, "dailyToolbarDownButton"));
    QCOMPARE(dialog.result().positions, Positions({{"open", "prev", "browse"}, {"next"}}));
    QVERIFY(!button(dialog, "dailyToolbarDownButton")->isEnabled());   // 组内最后一个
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
    QVERIFY(!button(dialog, "dailyToolbarHideButton")->isEnabled());   // 选的是隐藏列
    QCOMPARE(dialog.result().positions, original.positions);
    tree->setCurrentItem(tree->topLevelItem(1));
    QVERIFY(!hidden->currentItem());
    QVERIFY(!button(dialog, "dailyToolbarShowButton")->isEnabled());   // 选的是显示列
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
    auto* cancel = button(dialog, "dailyToolbarCancelButton");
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
    auto* ok = button(dialog, "dailyToolbarSaveButton");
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
    visibleList(dialog)->setCurrentItem(visibleList(dialog)->topLevelItem(1));
    QList<QWidget*> controls{visibleList(dialog), hiddenList(dialog)};
    for (const char* name : {"dailyToolbarUpButton", "dailyToolbarDownButton", "dailyToolbarGroupButton",
                             "dailyToolbarUngroupButton", "dailyToolbarHideButton", "dailyToolbarShowButton",
                             "dailyToolbarResetButton", "dailyToolbarImportButton",
                             "dailyToolbarExportButton", "dailyToolbarSaveButton",
                             "dailyToolbarCancelButton"}) {
        controls.append(dialog.findChild<QPushButton*>(QLatin1String(name)));
    }
    for (auto* control : controls) {
        QVERIFY(control);
        QVERIFY(control->focusPolicy() & Qt::TabFocus);
        auto* accessible = QAccessible::queryAccessibleInterface(control);
        QVERIFY(accessible);
        QVERIFY(!accessible->text(QAccessible::Name).trimmed().isEmpty());
    }
    // 用不上的操作是禁用的(设计稿:变淡),不参与 Tab 顺序。
    controls.removeIf([](QWidget* control) { return !control->isEnabled(); });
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




// B2-06:模式工具栏的编辑范围。拖放按该模式的目录校验;评分星不能成组;固定行画在
// 列表框里但不在树里;隐藏列的「插件未加载」与组的「N 项」读屏可读。
void DailyToolbarLayoutDialogTest::modeSpecUsesItsCatalogFixedRowsAndNotes() {
    janus::ui::ToolbarEditorSpec spec;
    spec.title = QStringLiteral("自定义工具栏 · 修图与创作");
    spec.catalog = {{"adjust", "filters", "rating", "redeye"}, {"redeye"}};
    spec.tools = {{"adjust", "调色", "adjust", {}, {}}, {"filters", "滤镜", "filter", {}, {}},
                  {"rating", "评分", "favorite", {}, {}},
                  {"redeye", "红眼消除", "redeye", {}, "插件未加载"}};
    spec.leading = {{"mode", "模式切换器", "adjust", {}, {}}, {"open", "打开", "open", "固定位置", {}}};
    spec.trailing = {{"more", "更多", "menu", {}, {}}};
    spec.ungroupable = {"rating"};
    DailyToolbarLayoutDialog dialog(spec, Model::defaults(spec.catalog));
    dialog.show();
    dialog.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QCOMPARE(dialog.windowTitle(), spec.title);
    auto* tree = visibleList(dialog);
    auto* hidden = hiddenList(dialog);
    QVERIFY(tree && hidden);
    QCOMPARE(tree->topLevelItemCount(), 3);          // 固定行不在树里,索引仍是位置
    int fixedRows = 0;
    for (QWidget* row : dialog.findChildren<QWidget*>())
        if (row->objectName().startsWith(QStringLiteral("toolbarFixedRow."))) ++fixedRows;
    QCOMPARE(fixedRows, 3);
    QCOMPARE(hidden->count(), 1);
    QVERIFY(hidden->item(0)->data(Qt::AccessibleTextRole).toString().contains(QStringLiteral("插件未加载")));

    // 隐藏列的模式工具拖到「调色」中央 = 并成一组(按本模式目录放行)。
    QMimeData mime;
    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"redeye"}));
    auto result = syntheticDrop(tree->viewport(), tree->visualItemRect(tree->topLevelItem(0)).center(), mime);
    QVERIFY(result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"adjust", "redeye"}, {"filters"}, {"rating"}}));
    QVERIFY(tree->topLevelItem(0)->data(0, Qt::AccessibleTextRole).toString().contains(QStringLiteral("2 项")));
    QVERIFY(tree->topLevelItem(0)->child(1)->data(0, Qt::AccessibleTextRole).toString()
                .contains(QStringLiteral("主按钮")));

    // 评分星不能成组:并入上一组不可用,拖到别的工具中央被拒。
    tree->setCurrentItem(tree->topLevelItem(2));
    QVERIFY(!button(dialog, "dailyToolbarGroupButton")->isEnabled());
    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"rating"}));
    result = syntheticDrop(tree->viewport(), tree->visualItemRect(tree->topLevelItem(1)).center(), mime);
    QVERIFY(!result.dropped);
    QCOMPARE(dialog.result().positions, Positions({{"adjust", "redeye"}, {"filters"}, {"rating"}}));
    // 日常看图的 id 不属于这个模式:拖不进来。
    mime.setData("application/x-janus-daily-toolbar-tools", dragPayload(dialog, {"open"}));
    result = syntheticDrop(tree->viewport(), tree->visualItemRect(tree->topLevelItem(1)).center(), mime);
    QVERIFY(!result.entered);
    QVERIFY(keyboardClick(dialog, "dailyToolbarResetButton"));
    QCOMPARE(dialog.result().positions, Positions({{"adjust"}, {"filters"}, {"rating"}}));
    QCOMPARE(dialog.result().hidden, QStringList({"redeye"}));
}

void DailyToolbarLayoutDialogTest::jsonExportImportRoundTripAndCustomDailyCatalog() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const DailyToolbarLayout customized = Model::normalize(
        {{{"open", "browse"}, {"fullscreen"}, {"zoomOut", "zoomIn"}},
         {"prev", "next", "fit", "actual", "properties"}});
    DailyToolbarLayoutDialog exporter(customized);
    const QString filePath = temp.filePath(QStringLiteral("daily-layout.json"));
    QString err;
    QVERIFY2(exporter.exportToFile(filePath, &err), qPrintable(err));
    QVERIFY(err.isEmpty());

    QFile exported(filePath);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(exported.readAll()).object();
    QCOMPARE(root.value(QStringLiteral("format")).toString(),
             QStringLiteral("janus-toolbar-layout"));
    QCOMPARE(root.value(QStringLiteral("schemaVersion")).toInt(), 2);
    QCOMPARE(root.value(QStringLiteral("mode")).toString(), QStringLiteral("daily"));

    DailyToolbarLayoutDialog importer(Model::defaults());
    QVERIFY2(importer.importFromFile(filePath, &err), qPrintable(err));
    QCOMPARE(importer.result().positions, customized.positions);
    QCOMPARE(importer.result().hidden, customized.hidden);
    auto* ioNotice = importer.findChild<QLabel*>(QStringLiteral("dailyToolbarIoNotice"));
    QVERIFY(ioNotice && !ioNotice->isVisible());

    // Required fixed entries injected in JSON must be stripped so mode/edit/more stay fixed.
    const QByteArray withFixed = R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":[["mode","open"],["edit","browse"],["more"]],"hidden":["prev"]})";
    QVERIFY2(importer.importJsonBytes(withFixed, &err), qPrintable(err));
    QVERIFY(!Model::visibleIds(importer.result()).contains(QStringLiteral("mode")));
    QVERIFY(!Model::visibleIds(importer.result()).contains(QStringLiteral("edit")));
    QVERIFY(!Model::visibleIds(importer.result()).contains(QStringLiteral("more")));
    QCOMPARE(importer.result().positions.first(), QStringList({QStringLiteral("open")}));

    // Custom Daily catalog exposes extra daily actions in hidden by default and round-trips them.
    const auto customSpec = janus::ui::ToolbarEditorSpec::customDaily(
        QStringLiteral("看图精选"), QStringLiteral("custom.1"));
    DailyToolbarLayoutDialog customDlg(customSpec, Model::defaults(customSpec.catalog));
    customDlg.show();
    customDlg.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&customDlg));
    QCOMPARE(customDlg.windowTitle(), QStringLiteral("自定义工具栏 · 看图精选"));
    QVERIFY(customDlg.result().hidden.contains(QStringLiteral("rotateLeft")));
    QVERIFY(customDlg.result().hidden.contains(QStringLiteral("saveCopy")));
    QVERIFY(selectHidden(customDlg, QStringLiteral("rotateLeft")));
    QVERIFY(keyboardClick(customDlg, "dailyToolbarShowButton"));
    QVERIFY(Model::visibleIds(customDlg.result()).contains(QStringLiteral("rotateLeft")));
    const QString customPath = temp.filePath(QStringLiteral("custom-daily.json"));
    QVERIFY2(customDlg.exportToFile(customPath, &err), qPrintable(err));
    DailyToolbarLayoutDialog customImporter(customSpec, Model::defaults(customSpec.catalog));
    QVERIFY2(customImporter.importFromFile(customPath, &err), qPrintable(err));
    QCOMPARE(customImporter.result().positions, customDlg.result().positions);
    QCOMPARE(customImporter.result().hidden, customDlg.result().hidden);
}

void DailyToolbarLayoutDialogTest::jsonImportRejectsInvalidPayloadsAndPreservesDraft() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const DailyToolbarLayout initial = onlyPositions({{"open", "browse"}, {"fullscreen"}});
    DailyToolbarLayoutDialog dialog(initial);
    auto* ioNotice = dialog.findChild<QLabel*>(QStringLiteral("dailyToolbarIoNotice"));
    QVERIFY(ioNotice);

    const QList<QByteArray> badPayloads = {
        QByteArray(),
        QByteArray("   \n\t  "),
        QByteArray(Model::kMaxJsonBytes + 16, 'x'),
        QByteArray("{not-json"),
        QByteArray("[1, 2, 3]"),
        QByteArray(R"({"format":"other-app","schemaVersion":2,"positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":99,"positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":true,"positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":1.5,"positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"script":"calc.exe","positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"fileAssociations":[".png"],"positions":[["open"]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":"open"})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":["open"]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":[[123]]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"hidden":[123]})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2})"),
        QByteArray(R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":[["foreignToolA"]],"hidden":["foreignToolB"]})"),
    };
    for (const QByteArray& payload : badPayloads) {
        QString err;
        QVERIFY(!dialog.importJsonBytes(payload, &err));
        QVERIFY(!err.isEmpty());
        QVERIFY(!ioNotice->isHidden());
        QCOMPARE(ioNotice->text(), err);
        QCOMPARE(dialog.result().positions, initial.positions);
        QCOMPARE(dialog.result().hidden, initial.hidden);
    }

    QString ioErr;
    QVERIFY(!dialog.importFromFile(temp.filePath(QStringLiteral("missing.json")), &ioErr));
    QVERIFY(!ioErr.isEmpty());
    QCOMPARE(dialog.result().positions, initial.positions);

    QVERIFY(!dialog.exportToFile(temp.filePath(QStringLiteral("no-such-dir/sub/out.json")), &ioErr));
    QVERIFY(!ioErr.isEmpty());
    QVERIFY(!ioNotice->isHidden());

    // Regression: JSON import MUST reject grouping an ungroupable tool (e.g. rating).
    auto ungroupSpec = janus::ui::ToolbarEditorSpec::daily();
    ungroupSpec.ungroupable.append(QStringLiteral("browse"));
    DailyToolbarLayoutDialog ungroupDialog(ungroupSpec, Model::defaults(ungroupSpec.catalog));
    const QByteArray groupedUngroupable = R"({"format":"janus-toolbar-layout","schemaVersion":2,"positions":[["open","browse"]]})";
    QString groupErr;
    QVERIFY(!ungroupDialog.importJsonBytes(groupedUngroupable, &groupErr));
    QVERIFY(!groupErr.isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DailyToolbarLayoutDialog, DailyToolbarLayoutDialogTest)
#include "DailyToolbarLayoutDialogTest.moc"
