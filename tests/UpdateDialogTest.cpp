#include "UpdateDialog.h"
#include "UpdateChecker.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

using janus::plugin::ThemeMode;
using janus::ui::UpdateDialog;
using janus::ui::UpdateRelease;

class UpdateDialogTest : public QObject {
    Q_OBJECT
private slots:
    void initialCheckingStateInLightAndDark();
    void showLatestStates();
    void showFoundUsableAndNonUsableAndHtmlEscaping();
    void showDownloadingVerifiedAndInstallCancelled();
    void showFailedCopiesErrorAndEmitsRetryFlag();
};

void UpdateDialogTest::initialCheckingStateInLightAndDark() {
    for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
        UpdateDialog dlg(mode);
        QCOMPARE(dlg.objectName(), QStringLiteral("updateDialog"));

        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogCancel"));
        auto* install = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogInstall"));
        auto* progress = dlg.findChild<QProgressBar*>(QStringLiteral("updateDialogProgress"));
        auto* errorLbl = dlg.findChild<QLabel*>(QStringLiteral("updateDialogError"));
        QVERIFY(cancel && install && progress && errorLbl);

        QVERIFY(cancel->isVisibleTo(&dlg));
        QVERIFY(!install->isVisibleTo(&dlg));
        QVERIFY(!progress->isVisibleTo(&dlg));
        QVERIFY(!errorLbl->isVisibleTo(&dlg));

        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QSignalSpy cancelDlSpy(&dlg, &UpdateDialog::cancelDownloadRequested);
        cancel->click();
        QCOMPARE(cancelDlSpy.count(), 0);
        QVERIFY(!dlg.isVisible());
    }
}

void UpdateDialogTest::showLatestStates() {
    UpdateDialog dlg(ThemeMode::Light);
    auto* foot = dlg.findChild<QLabel*>(QStringLiteral("updateDialogFoot"));
    auto* closeBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogClose"));
    QVERIFY(foot && closeBtn);

    dlg.showLatest(true);
    QVERIFY(foot->text().contains(QStringLiteral("开")));
    QVERIFY(closeBtn->isVisibleTo(&dlg));

    dlg.showLatest(false);
    QVERIFY(foot->text().contains(QStringLiteral("关")));
}

void UpdateDialogTest::showFoundUsableAndNonUsableAndHtmlEscaping() {
    UpdateDialog dlg(ThemeMode::Dark);
    auto* notesBox = dlg.findChild<QLabel*>(QStringLiteral("updateDialogNotesBox"));
    auto* notesBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogNotes"));
    auto* skipBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogSkip"));
    auto* laterBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogLater"));
    auto* installBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogInstall"));
    auto* foot = dlg.findChild<QLabel*>(QStringLiteral("updateDialogFoot"));
    QVERIFY(notesBox && notesBtn && skipBtn && laterBtn && installBtn && foot);

    UpdateRelease usable;
    usable.version = QStringLiteral("3.1.4");
    usable.releaseNotesUrl = QUrl(QStringLiteral("https://example.com/releases/3.1.4"));
    usable.notes = {QStringLiteral("Fix <crash> & memory leak")};
    usable.installer.url = QUrl(QStringLiteral("https://example.com/JanusPicSetup.exe"));
    usable.installer.sha256Hex = QByteArray("0123456789abcdef");
    usable.installer.size = 10 * 1024 * 1024;
    usable.installer.signature = QStringLiteral("authenticode");

    dlg.showFound(usable);
    QCOMPARE(dlg.releaseVersion(), QStringLiteral("3.1.4"));
    QVERIFY(notesBox->isVisibleTo(&dlg));
    QVERIFY(notesBox->text().contains(QStringLiteral("&lt;crash&gt; &amp; memory leak")));
    QVERIFY(notesBtn->isVisibleTo(&dlg));
    QVERIFY(skipBtn->isVisibleTo(&dlg));
    QVERIFY(laterBtn->isVisibleTo(&dlg));
    QVERIFY(installBtn->isVisibleTo(&dlg));
    QVERIFY(foot->isVisibleTo(&dlg));

    QSignalSpy installSpy(&dlg, &UpdateDialog::installRequested);
    QSignalSpy skipSpy(&dlg, &UpdateDialog::skipRequested);
    QSignalSpy dlPageSpy(&dlg, &UpdateDialog::downloadPageRequested);

    installBtn->click();
    QCOMPARE(installSpy.count(), 1);
    QCOMPARE(dlPageSpy.count(), 0);

    skipBtn->click();
    QCOMPARE(skipSpy.count(), 1);
    QCOMPARE(skipSpy.at(0).at(0).toString(), QStringLiteral("3.1.4"));

    // Non-usable installer (no authenticode / sha256), no notes, no notes URL
    UpdateRelease manual;
    manual.version = QStringLiteral("3.2.0");
    dlg.showFound(manual);
    QVERIFY(!notesBox->isVisibleTo(&dlg));
    QVERIFY(!notesBtn->isVisibleTo(&dlg));
    QVERIFY(!foot->isVisibleTo(&dlg));
    installBtn->click();
    QCOMPARE(dlPageSpy.count(), 1);
}

void UpdateDialogTest::showDownloadingVerifiedAndInstallCancelled() {
    UpdateDialog dlg(ThemeMode::Light);
    auto* progress = dlg.findChild<QProgressBar*>(QStringLiteral("updateDialogProgress"));
    auto* bgBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogBackground"));
    auto* cancelBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogCancel"));
    auto* laterBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogLater"));
    auto* installBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogInstall"));
    QVERIFY(progress && bgBtn && cancelBtn && laterBtn && installBtn);

    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    // Zero total guard
    dlg.showDownloading(0, 0);
    QCOMPARE(progress->value(), 0);
    QVERIFY(bgBtn->isVisibleTo(&dlg));
    QVERIFY(cancelBtn->isVisibleTo(&dlg));

    dlg.showDownloading(5242880, 10485760);
    QCOMPARE(progress->value(), 50);

    QSignalSpy cancelSpy(&dlg, &UpdateDialog::cancelDownloadRequested);
    cancelBtn->click();
    QCOMPARE(cancelSpy.count(), 1);
    QVERIFY(dlg.isVisible());

    bgBtn->click();
    QVERIFY(!dlg.isVisible());

    dlg.showVerified();
    for (QPushButton* b : {bgBtn, cancelBtn, laterBtn, installBtn})
        QVERIFY(!b->isVisibleTo(&dlg));

    dlg.showInstallCancelled();
    QVERIFY(laterBtn->isVisibleTo(&dlg));
    QVERIFY(installBtn->isVisibleTo(&dlg));
}

void UpdateDialogTest::showFailedCopiesErrorAndEmitsRetryFlag() {
    UpdateDialog dlg(ThemeMode::Dark);
    auto* errorLbl = dlg.findChild<QLabel*>(QStringLiteral("updateDialogError"));
    auto* copyBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogCopy"));
    auto* retryBtn = dlg.findChild<QPushButton*>(QStringLiteral("updateDialogRetry"));
    QVERIFY(errorLbl && copyBtn && retryBtn);

    QSignalSpy retrySpy(&dlg, &UpdateDialog::retryRequested);

    dlg.showFailed(QStringLiteral("TLS handshake failed"), false);
    QVERIFY(errorLbl->isVisibleTo(&dlg));
    QVERIFY(errorLbl->text().contains(QStringLiteral("TLS handshake failed")));
    QVERIFY(copyBtn->isVisibleTo(&dlg));
    QVERIFY(retryBtn->isVisibleTo(&dlg));

    copyBtn->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("TLS handshake failed"));
    retryBtn->click();
    QCOMPARE(retrySpy.count(), 1);
    QCOMPARE(retrySpy.at(0).at(0).toBool(), false);

    dlg.showFailed(QStringLiteral("Signature mismatch"), true);
    retryBtn->click();
    QCOMPARE(retrySpy.count(), 2);
    QCOMPARE(retrySpy.at(1).at(0).toBool(), true);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(UpdateDialog, UpdateDialogTest)
#include "UpdateDialogTest.moc"
