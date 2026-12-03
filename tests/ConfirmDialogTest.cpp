#include "ConfirmDialog.h"

#include "janus/base/ConfigStore.h"
#include "janus/uikit/ThemeStyleSheet.h"

#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::ui::ConfirmDialog;
using janus::ui::confirmFileDelete;

namespace {
class Config final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 在 exec() 的嵌套事件循环里检查对话框,再按下指定按钮。
struct Seen {
    bool shown = false;
    QString heading;
    bool hasBody = false;
    bool hasCheck = false;
    QString defaultButton;
    bool dangerAccept = false;
};

void answer(Seen* seen, const QString& button, bool tick = false) {
    auto* poll = new QTimer(qApp);
    poll->setInterval(10);
    QObject::connect(poll, &QTimer::timeout, poll, [poll, seen, button, tick] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog || dialog->objectName() != QLatin1String("fileDeleteDialog")) return;
        seen->shown = true;
        if (auto* heading = dialog->findChild<QLabel*>(QStringLiteral("confirmHeading")))
            seen->heading = heading->text();
        seen->hasBody = dialog->findChild<QLabel*>(QStringLiteral("confirmBody")) != nullptr;
        auto* check = dialog->findChild<QCheckBox*>(QStringLiteral("confirmCheck"));
        seen->hasCheck = check != nullptr;
        for (auto* b : dialog->findChildren<QPushButton*>())
            if (b->isDefault()) seen->defaultButton = b->objectName();
        if (auto* accept = dialog->findChild<QPushButton*>(QStringLiteral("confirmAccept")))
            seen->dangerAccept = accept->property("janusDangerBtn").toBool();
        if (tick && check) check->setChecked(true);
        if (auto* target = dialog->findChild<QPushButton*>(button)) target->click();
        poll->deleteLater();
    });
    poll->start();
    QTimer::singleShot(10000, poll, &QObject::deleteLater);
}
}  // namespace

// 设计稿 B2-11:删除确认(移到回收站 / 永久删除两种措辞)。
class ConfirmDialogTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer));
    }

    void permanentDeleteAlwaysAsksAndDefaultsToCancel() {
        Config cfg;
        cfg.set(QStringLiteral("ui/general/confirmTrash"), false);   // 不影响永久删除
        Seen seen;
        answer(&seen, QStringLiteral("confirmCancel"));
        QVERIFY(!confirmFileDelete(nullptr, ThemeMode::Light, {QStringLiteral("a.png")}, true, &cfg));
        QVERIFY(seen.shown);
        QVERIFY(seen.heading.contains(QStringLiteral("永久删除")));
        QVERIFY(seen.heading.contains(QStringLiteral("a.png")));
        QVERIFY(seen.hasBody);                 // 「此操作无法撤销」有信息量,保留
        QVERIFY(!seen.hasCheck);               // 永久删除没有「不再询问」
        QCOMPARE(seen.defaultButton, QStringLiteral("confirmCancel"));
        QVERIFY(seen.dangerAccept);            // 危险键:描边 + 图标,不做实心

        Seen accepted;
        answer(&accepted, QStringLiteral("confirmAccept"));
        QVERIFY(confirmFileDelete(nullptr, ThemeMode::Dark, {QStringLiteral("a.png")}, true, &cfg));
        QVERIFY(accepted.shown);
    }

    void trashAsksUntilDontAskAgain() {
        Config cfg;
        Seen seen;
        answer(&seen, QStringLiteral("confirmAccept"), /*tick=*/true);
        QVERIFY(confirmFileDelete(nullptr, ThemeMode::Light, {QStringLiteral("b.png")}, false, &cfg));
        QVERIFY(seen.shown);
        QVERIFY(seen.heading.contains(QStringLiteral("回收站")));
        QVERIFY(!seen.hasBody);                // 可还原,不写说明(AGENTS.md 规则 6)
        QVERIFY(seen.hasCheck);
        QCOMPARE(seen.defaultButton, QStringLiteral("confirmAccept"));   // Del、Enter 连删
        QCOMPARE(cfg.get(QStringLiteral("ui/general/confirmTrash")).toBool(), false);

        // 勾了「不再询问」:回收站删除直接通过,不再弹框。
        QVERIFY(confirmFileDelete(nullptr, ThemeMode::Light, {QStringLiteral("c.png")}, false, &cfg));
    }

    void trashCancelKeepsAsking() {
        Config cfg;
        Seen seen;
        answer(&seen, QStringLiteral("confirmCancel"), /*tick=*/true);
        QVERIFY(!confirmFileDelete(nullptr, ThemeMode::Light, {QStringLiteral("d.png")}, false, &cfg));
        QVERIFY(seen.shown);
        QVERIFY(!cfg.values.contains(QStringLiteral("ui/general/confirmTrash")));   // 取消不落盘
    }

    void manyFilesUseCountAndLongNamesAreShortened() {
        Config cfg;
        Seen many;
        answer(&many, QStringLiteral("confirmCancel"));
        confirmFileDelete(nullptr, ThemeMode::Light,
                          {QStringLiteral("a.png"), QStringLiteral("b.png"), QStringLiteral("c.png")},
                          true, &cfg);
        QVERIFY(many.heading.contains(QStringLiteral("3 个文件")));

        Seen longName;
        answer(&longName, QStringLiteral("confirmCancel"));
        const QString name = QString(80, QLatin1Char('x')) + QStringLiteral(".jpeg");
        confirmFileDelete(nullptr, ThemeMode::Light, {name}, true, &cfg);
        QVERIFY(longName.heading.contains(QStringLiteral("…")));
        QVERIFY(longName.heading.contains(QStringLiteral(".jpeg")));   // 扩展名保住
    }

    // 对稿用:设 JANUS_SNAP_DIR 时按两套主题截回收站 / 永久删除两种确认框。
    void snapshot() {
        const QString dir = qEnvironmentVariable("JANUS_SNAP_DIR");
        if (dir.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
            qApp->setStyleSheet(janus::uikit::generateStyleSheet(mode, ThemeAccent::Viewer));
            qApp->setPalette(janus::uikit::buildPalette(mode, ThemeAccent::Viewer));
            for (bool permanent : {false, true}) {
                ConfirmDialog::Spec spec;
                spec.title = permanent ? QStringLiteral("永久删除") : QStringLiteral("删除");
                spec.heading = permanent ? QStringLiteral("永久删除「IMG_20261012_073518.HEIC」？")
                                         : QStringLiteral("将「IMG_20261012_073518.HEIC」移到回收站？");
                if (permanent) spec.body = QStringLiteral("文件不会进入回收站，此操作无法撤销。");
                spec.confirmText = permanent ? QStringLiteral("永久删除") : QStringLiteral("移到回收站");
                spec.iconId = permanent ? QStringLiteral("alert") : QStringLiteral("trash");
                spec.confirmIsDefault = !permanent;
                if (!permanent) spec.checkText = QStringLiteral("不再询问");
                ConfirmDialog dialog(spec, mode);
                dialog.show();
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                dialog.grab().save(dir + QStringLiteral("/confirm-%1-%2.png")
                    .arg(permanent ? QStringLiteral("permanent") : QStringLiteral("trash"),
                         mode == ThemeMode::Light ? QStringLiteral("light") : QStringLiteral("dark")));
            }
        }
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer));
    }

    void emptyNamesNeverDelete() {
        Config cfg;
        QVERIFY(!confirmFileDelete(nullptr, ThemeMode::Light, {}, false, &cfg));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ConfirmDialog, ConfirmDialogTest)
#include "ConfirmDialogTest.moc"
