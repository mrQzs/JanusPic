// B11-T1 版本与打开路径诊断:注入注册表根,注册命令指向旧安装位置时出警告卡;
// 「修复为当前路径」按原关联集重注册后警告卡收起;报告文本带信息卡和每个扩展名。
#include "DiagnosticsDialog.h"
#include "FileAssociation.h"

#include <QApplication>
#include <QCoreApplication>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QtTest/QtTest>

using janus::ui::DiagnosticsDialog;
using janus::ui::DiagnosticsInfo;
namespace fileassoc = janus::ui::fileassoc;

namespace {

struct RootGuard {
    QString root;
    ~RootGuard() { QSettings(root, QSettings::NativeFormat).clear(); }
};

QString testRoot() {
    return QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestDiag_%1")
        .arg(QCoreApplication::applicationPid());
}

// 与 FileAssociationTest 同一组全局锚点 + 逐扩展双键(registeredExtensions 的读法)。
void writeRegistration(const QString& root, const QStringList& exts, const QString& exe) {
    QSettings sw(root, QSettings::NativeFormat);
    sw.setValue(QStringLiteral("Classes/JanusPic.Image/shell/open/command/."),
                QStringLiteral("\"%1\" \"%2\"").arg(exe, QStringLiteral("%1")));
    sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationDescription"), QStringLiteral("JanusPic"));
    sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"),
                root.mid(root.indexOf(QLatin1Char('\\')) + 1) + QStringLiteral("\\JanusPic\\Capabilities"));
    for (const QString& ext : exts) {
        sw.setValue(QStringLiteral("Classes/.%1/OpenWithProgids/JanusPic.Image").arg(ext), QString());
        sw.setValue(QStringLiteral("JanusPic/Capabilities/FileAssociations/.%1").arg(ext),
                    QStringLiteral("JanusPic.Image"));
    }
    sw.sync();
}

DiagnosticsInfo info() {
    DiagnosticsInfo i;
    i.version = QStringLiteral("9.9.9");
    i.build = QStringLiteral("Qt test");
    i.exePath = QStringLiteral("C:\\Current\\JanusPic.exe");
    i.installType = QStringLiteral("portable");
    return i;
}

}  // namespace

class DiagnosticsDialogTest : public QObject {
    Q_OBJECT
private slots:
    void registeredExePathParsesQuotedCommand() {
#ifdef Q_OS_WIN
        const QString root = testRoot();
        RootGuard guard{root};
        QVERIFY(fileassoc::registeredExePath(root).isEmpty());
        writeRegistration(root, {QStringLiteral("jpg")}, QStringLiteral("C:\\Old Place\\JanusPic.exe"));
        QCOMPARE(fileassoc::registeredExePath(root), QStringLiteral("C:\\Old Place\\JanusPic.exe"));
#endif
    }

    void staleRegistrationOffersRepair() {
#ifndef Q_OS_WIN
        QSKIP("registry only");
#else
        const QString root = testRoot();
        RootGuard guard{root};
        writeRegistration(root, {QStringLiteral("jpg"), QStringLiteral("png")},
                          QStringLiteral("C:\\Gone\\JanusPic 1.6\\JanusPic.exe"));
        QStringList reregistered;
        QString reregisteredExe;
        DiagnosticsDialog dlg(info(), [&](const QStringList& exts, const QString& exe) {
            reregistered = exts;
            reregisteredExe = exe;
            writeRegistration(root, exts, exe);
            return true;
        }, janus::plugin::ThemeMode::Light, nullptr, root);
        dlg.show();

        auto* card = dlg.findChild<QFrame*>(QStringLiteral("diagStaleCard"));
        QVERIFY(card && card->isVisible());
        QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("diagStaleTitle"))->text(),
                 QStringLiteral("发现 2 处旧路径残留"));
        QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("diagStaleBody"))->text().contains(QStringLiteral("不存在")));

        auto* table = dlg.findChild<QTreeWidget*>(QStringLiteral("diagAssocTable"));
        QVERIFY(table);
        QCOMPARE(table->topLevelItemCount(), int(fileassoc::allFormats().size()));
        const auto jpg = table->findItems(QStringLiteral(".jpg"), Qt::MatchExactly, 0);
        QCOMPARE(jpg.size(), 1);
        QCOMPARE(jpg.first()->text(1), QStringLiteral("已关联"));
        QCOMPARE(jpg.first()->text(3), QStringLiteral("C:\\Gone\\JanusPic 1.6\\JanusPic.exe"));

        dlg.findChild<QPushButton*>(QStringLiteral("diagRepair"))->click();
        QCOMPARE(reregistered, (QStringList{QStringLiteral("jpg"), QStringLiteral("png")}));
        QCOMPARE(reregisteredExe, QStringLiteral("C:\\Current\\JanusPic.exe"));
        QVERIFY(!card->isVisible());

        const QString report = dlg.reportText();
        QVERIFY(report.contains(QStringLiteral("9.9.9")));
        QVERIFY(report.contains(QStringLiteral(".jpg\t已关联")));
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DiagnosticsDialog, DiagnosticsDialogTest)
#include "DiagnosticsDialogTest.moc"
