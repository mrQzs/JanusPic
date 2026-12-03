#include "GestureRecordDialog.h"
#include "GestureMap.h"

#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QApplication>
#include <QComboBox>
#include <QHash>
#include <QLabel>
#include <QPushButton>

using janus::ui::GestureMap;
using janus::ui::GestureRecordDialog;

namespace {
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def) const override {
        return m.value(k, def);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};
}  // namespace

// F35 片4a:录制对话框(设计 T7)。simulateStrokeForTest 与真鼠标共用
// begin/extend 链;识别用注入灵敏度(一审中7 一致性)。
class GestureRecordDialogTest : public QObject {
    Q_OBJECT
private slots:
    void saveDisabledUntilValidStroke();
    void strokeRecognizedAndSavedToMap();
    void conflictHintShownForOccupiedSequence();
    void clearResetsRecognition();
    void sensitivityInjectedGovernsRecognition();
    void overflowStrokeBlocksSave();
    void realMouseEventsIncludeReleasePoint();
};

void GestureRecordDialogTest::saveDisabledUntilValidStroke() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog dlg(&map, 40);
    auto* save = dlg.findChild<QPushButton*>(QStringLiteral("gestureRecSave"));
    QVERIFY(save);
    QVERIFY(!save->isEnabled());   // 未画:禁
    dlg.simulateStrokeForTest({{0, 0}, {200, 0}});
    QVERIFY(save->isEnabled());    // 有效序列:启
}

void GestureRecordDialogTest::strokeRecognizedAndSavedToMap() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog dlg(&map, 40);
    dlg.simulateStrokeForTest({{0, 0}, {100, 0}, {100, 100}});   // RD
    QCOMPARE(dlg.recordedSequence(), QStringLiteral("RD"));
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("gestureRecSeq"))->text(),
             QStringLiteral("→ ↓"));
    auto* combo = dlg.findChild<QComboBox*>(QStringLiteral("gestureRecAction"));
    const int idx = combo->findData(QStringLiteral("fullscreen"));
    QVERIFY(idx >= 0);
    combo->setCurrentIndex(idx);
    dlg.findChild<QPushButton*>(QStringLiteral("gestureRecSave"))->click();
    QCOMPARE(map.actionFor(QStringLiteral("RD")), QStringLiteral("fullscreen"));
    QCOMPARE(dlg.result(), int(QDialog::Accepted));
}

void GestureRecordDialogTest::conflictHintShownForOccupiedSequence() {
    FakeConfig cfg;
    GestureMap map(&cfg);   // 默认 R=next 在册
    GestureRecordDialog dlg(&map, 40);
    auto* hint = dlg.findChild<QLabel*>(QStringLiteral("gestureRecConflict"));
    QVERIFY(hint->isHidden());
    dlg.simulateStrokeForTest({{0, 0}, {200, 0}});   // R:已占用
    QVERIFY(!hint->isHidden());
    QVERIFY(hint->text().contains(QStringLiteral("下一张")));   // 占用者名示人
    QVERIFY(hint->text().contains(QStringLiteral("覆盖")));
    // 保存即覆盖(设计 T7 语义,GestureMap 片2 已测,此处走通链)。
    auto* combo = dlg.findChild<QComboBox*>(QStringLiteral("gestureRecAction"));
    combo->setCurrentIndex(combo->findData(QStringLiteral("delete")));
    dlg.findChild<QPushButton*>(QStringLiteral("gestureRecSave"))->click();
    QCOMPARE(map.actionFor(QStringLiteral("R")), QStringLiteral("delete"));
}

void GestureRecordDialogTest::clearResetsRecognition() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog dlg(&map, 40);
    dlg.simulateStrokeForTest({{0, 0}, {200, 0}});
    dlg.findChild<QPushButton*>(QStringLiteral("gestureRecClear"))->click();
    QCOMPARE(dlg.recordedSequence(), QString());
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("gestureRecSeq"))->text(),
             QStringLiteral("—"));
    QVERIFY(!dlg.findChild<QPushButton*>(QStringLiteral("gestureRecSave"))
                 ->isEnabled());
}

void GestureRecordDialogTest::sensitivityInjectedGovernsRecognition() {
    // 一审中7 一致性:45px 笔画在低灵敏度(64)录制不出,中(40)录得出。
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog low(&map, 64);
    low.simulateStrokeForTest({{0, 0}, {45, 0}});
    QCOMPARE(low.recordedSequence(), QString());
    GestureRecordDialog mid(&map, 40);
    mid.simulateStrokeForTest({{0, 0}, {45, 0}});
    QCOMPARE(mid.recordedSequence(), QStringLiteral("R"));
}

void GestureRecordDialogTest::overflowStrokeBlocksSave() {
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog dlg(&map, 40);
    QVector<QPoint> pts{{0, 0}};
    QPoint cur(0, 0);
    for (int i = 0; i < 7; ++i) {   // 7 段:overflow
        cur += (i % 2 == 0) ? QPoint(60, 0) : QPoint(0, 60);
        pts.append(cur);
    }
    dlg.simulateStrokeForTest(pts);
    QVERIFY(!dlg.findChild<QPushButton*>(QStringLiteral("gestureRecSave"))
                 ->isEnabled());
    QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("gestureRecSeq"))
                ->text().contains(QStringLiteral("过长")));
}

void GestureRecordDialogTest::realMouseEventsIncludeReleasePoint() {
    // 片4/5 复核修正回归(中2):press 后直落远点 release——终点必须入识别,
    // 原实现只在 press/move 喂点,此场景序列为空。真实事件链(非模拟缝)。
    FakeConfig cfg;
    GestureMap map(&cfg);
    GestureRecordDialog dlg(&map, 40);
    auto* pad = dlg.findChild<QWidget*>(QStringLiteral("gestureRecPad"));
    QVERIFY(pad);
    auto send = [pad](QEvent::Type t, QPoint p, Qt::MouseButton b,
                      Qt::MouseButtons held) {
        QMouseEvent e(t, p, pad->mapToGlobal(p), b, held, {});
        QApplication::sendEvent(pad, &e);
    };
    send(QEvent::MouseButtonPress, {10, 10}, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, {120, 10}, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(dlg.recordedSequence(), QStringLiteral("R"));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(GestureRecordDialog, GestureRecordDialogTest)
#include "GestureRecordDialogTest.moc"
