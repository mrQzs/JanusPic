// F11 片1:自绘 UrlOpenDialog(替换 QInputDialog)——输入态契约:
// objectName 钉子 / URL 即时校验驱动主钮 / 剪贴板粘贴钮 / 预填 / Enter=主钮。
// 对话框为 ui/src 私有控件,直接编译其源(校验复用 UrlImageFetcher 静态口径)。

#include "UrlOpenDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest/QtTest>

using janus::ui::UrlOpenDialog;

class OpenUrlDialogTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { QApplication::clipboard()->clear(); }

    void defaultsAndObjectNames() {
        UrlOpenDialog dlg;
        QCOMPARE(dlg.objectName(), QStringLiteral("urlOpenDialog"));
        QVERIFY(dlg.isModal());
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* paste = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPaste"));
        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(input && paste && cancel && primary);
        QVERIFY(input->text().isEmpty());
        QVERIFY(!primary->isEnabled());          // 空输入:主钮禁用
        QVERIFY(primary->isDefault());           // Enter=主钮
        QCOMPARE(primary->text(), QStringLiteral("下载并打开"));
        // 提示行:格式指引在位。
        bool hintFound = false;
        for (auto* l : dlg.findChildren<QLabel*>())
            if (l->text().contains(QStringLiteral("http://"))) hintFound = true;
        QVERIFY(hintFound);
    }

    void typingValidatesLive() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::keyClicks(input, QStringLiteral("https://a.example/x.jpg"));
        QVERIFY(primary->isEnabled());
        input->clear();
        QVERIFY(!primary->isEnabled());
        QTest::keyClicks(input, QStringLiteral("ftp://a.example/x.jpg"));
        QVERIFY(!primary->isEnabled());          // 协议准入同 looksLikeSupportedUrl
        input->setText(QStringLiteral("file:///c:/pic.png"));
        QVERIFY(primary->isEnabled());           // file:// 放行(测试缝口径一致)
    }

    void presetPrefillsAndUrlTrims() {
        UrlOpenDialog dlg;
        dlg.setUrl(QStringLiteral("  https://a.example/p.png  "));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(primary->isEnabled());
        QCOMPARE(dlg.url(), QStringLiteral("https://a.example/p.png"));   // trim 口径
        QVERIFY(input->text().contains(QStringLiteral("a.example")));
    }

    void pasteButtonFillsFromClipboard() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QApplication::clipboard()->setText(
            QStringLiteral("https://img.example/z.webp"));
        auto* paste = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPaste"));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::mouseClick(paste, Qt::LeftButton);
        QCOMPARE(input->text(), QStringLiteral("https://img.example/z.webp"));
        QVERIFY(primary->isEnabled());
        QVERIFY(input->hasFocus());              // 设计:粘贴后聚焦输入框
    }

    void primaryAcceptsCancelRejects() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        QSignalSpy acc(&dlg, &QDialog::accepted);
        QSignalSpy rej(&dlg, &QDialog::rejected);
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::mouseClick(primary, Qt::LeftButton);
        QCOMPARE(acc.count(), 1);
        dlg.show();
        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        QTest::mouseClick(cancel, Qt::LeftButton);
        QCOMPARE(rej.count(), 1);
    }

    void escapeRejects() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QTest::keyClick(&dlg, Qt::Key_Escape);
        QCOMPARE(rej.count(), 1);
    }
};

QTEST_MAIN(OpenUrlDialogTest)
#include "OpenUrlDialogTest.moc"
