// F11 片1:自绘 UrlOpenDialog(替换 QInputDialog)——输入态契约:
// objectName 钉子 / URL 即时校验驱动主钮 / 剪贴板粘贴钮 / 预填 / Enter=主钮。
// 对话框为 ui/src 私有控件,直接编译其源(校验复用 UrlImageFetcher 静态口径)。

#include "UrlOpenDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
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
        // 片1复核低5/中2:即时校验边界钉子。
        input->setText(QStringLiteral("   "));
        QVERIFY(!primary->isEnabled());          // 纯空白
        input->setText(QStringLiteral("http:/image.png"));
        QVERIFY(!primary->isEnabled());          // QUrl 认合法但无主机 → 拒
        input->setText(QStringLiteral("http://a b.example/x.png"));
        QVERIFY(!primary->isEnabled());          // 内部空格(StrictMode 拒)
        input->setText(QStringLiteral("http://a.example/%zz.png"));
        QVERIFY(!primary->isEnabled());          // 非法 % 转义
        input->setText(QStringLiteral("https://例子.测试/图.png"));
        QVERIFY(primary->isEnabled());           // IDN → punycode 合法放行
        input->setText(QStringLiteral("file://"));
        QVERIFY(!primary->isEnabled());          // file 无本地路径
    }

    void enterTriggersDownloadRequested() {
        // 片1复核低3:输入框内 Return 走 default 按钮真实链路。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        QTest::keyClicks(input, QStringLiteral("https://a.example/x.jpg"));
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(req.count(), 1);
        QVERIFY(dlg.isVisible());
        // 无效输入时 Return 不触发(主钮禁用)。
        input->setText(QStringLiteral("http:/nohost.png"));
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(req.count(), 1);
    }

    void presetPrefillsAndUrlTrims() {
        UrlOpenDialog dlg;
        dlg.setUrl(QStringLiteral("  https://a.example/p.png  "));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(primary->isEnabled());
        QCOMPARE(dlg.url(), QStringLiteral("https://a.example/p.png"));   // trim 口径
        QVERIFY(input->text().contains(QStringLiteral("a.example")));
        // 片1复核低4:预填全选(直接改打即覆盖);空预填清上次输入(重开=白纸)。
        QCOMPARE(input->selectedText(), input->text());
        dlg.setUrl(QString());
        QVERIFY(input->text().isEmpty());
        QVERIFY(!primary->isEnabled());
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

    void primaryEmitsDownloadRequestedNotAccept() {
        // 片2:主钮不再直接 accept——发 downloadRequested,对话框原地等
        // 宿主受理进加载态;底部取消仍 reject。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        QSignalSpy acc(&dlg, &QDialog::accepted);
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::mouseClick(primary, Qt::LeftButton);
        QCOMPARE(req.count(), 1);
        QCOMPARE(req.takeFirst().at(0).toString(),
                 QStringLiteral("https://a.example/x.jpg"));
        QCOMPARE(acc.count(), 0);
        QVERIFY(dlg.isVisible());
        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        QTest::mouseClick(cancel, Qt::LeftButton);
        QCOMPARE(rej.count(), 1);
    }

    void loadingStateContract() {
        // 片2:加载卡显隐/主钮压暗/确定与不确定进度/字节读数/卡内取消回输入。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenLoading"));
        auto* bar = dlg.findChild<QProgressBar*>(QStringLiteral("urlOpenProgress"));
        auto* bytes = dlg.findChild<QLabel*>(QStringLiteral("urlOpenBytes"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(box && bar && bytes && primary);
        QVERIFY(box->isHidden());                 // 输入态无加载卡
        dlg.enterLoading();
        QVERIFY(!box->isHidden());
        QVERIFY(!primary->isEnabled());           // 加载中主钮压暗
        const qint64 total = qint64(2.4 * 1024 * 1024);   // 2.4 MB
        dlg.setProgress(total / 2, total);
        QCOMPARE(bar->value(), 50);
        QVERIFY(bytes->text().contains(QStringLiteral("1.2")));
        QVERIFY(bytes->text().contains(QStringLiteral("2.4")));
        dlg.setProgress(512, 0);                  // 长度未知 → 不确定型
        QCOMPARE(bar->maximum(), 0);
        // 卡内取消:发 cancelRequested + 回输入态(主钮随校验恢复)。
        QSignalSpy cancelSpy(&dlg, &UrlOpenDialog::cancelRequested);
        auto* cancelLoad =
            dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancelLoad"));
        QVERIFY(cancelLoad);
        QTest::mouseClick(cancelLoad, Qt::LeftButton);
        QCOMPARE(cancelSpy.count(), 1);
        QVERIFY(box->isHidden());
        QVERIFY(primary->isEnabled());
        QVERIFY(dlg.isVisible());                 // 卡内取消不关框
    }

    void rejectDuringLoadingEmitsCancel() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        dlg.enterLoading();
        QSignalSpy cancelSpy(&dlg, &UrlOpenDialog::cancelRequested);
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QTest::keyClick(&dlg, Qt::Key_Escape);    // 设计:关框同时取消下载
        QCOMPARE(cancelSpy.count(), 1);
        QCOMPARE(rej.count(), 1);
    }

    void finishSuccessAccepts() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        dlg.enterLoading();
        QSignalSpy acc(&dlg, &QDialog::accepted);
        dlg.finishSuccess();
        QCOMPARE(acc.count(), 1);
        QVERIFY(!dlg.isLoading());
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
