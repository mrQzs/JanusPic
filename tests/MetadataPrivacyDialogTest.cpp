#include "MetadataPrivacyDialog.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/MetadataPrivacy.h"
#include "janus/ui/MainWindow.h"

#include <QtTest>
#include <QAction>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeJpegWithExif(const QDir& dir, const QString& name) {
    QImage img(24, 16, QImage::Format_RGB32);
    img.fill(QColor(60, 120, 180));
    const QString path = dir.filePath(name);
    if (!img.save(path, "JPEG", 90)) return {};
    core::ExifEditRequest initReq;
    initReq.dateTimeOriginal = QStringLiteral("2025:04:05 06:07:08");
    initReq.artist = QStringLiteral("InitArtist");
    initReq.orientation = 6;
    if (!core::editExifMetadata(path, path, initReq).ok) return {};
    return path;
}

}  // namespace

class MetadataPrivacyDialogTest : public QObject {
    Q_OBJECT

private slots:
    void editValidateSaveCopyAndStripInPlaceFlow() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString jpgPath = writeJpegWithExif(QDir(tmp.path()), QStringLiteral("shot.jpg"));
        QVERIFY(!jpgPath.isEmpty());

        ui::MetadataPrivacyDialog dlg(jpgPath);
        dlg.show();

        QCOMPARE(dlg.dateTimeEdit()->text(), QStringLiteral("2025:04:05 06:07:08"));
        QCOMPARE(dlg.artistEdit()->text(), QStringLiteral("InitArtist"));
        QCOMPARE(dlg.orientationCombo()->currentData().toInt(), 6);

        // 1) Invalid date rejected inline without modifying disk
        dlg.dateTimeEdit()->setText(QStringLiteral("invalid-date"));
        dlg.editInPlaceButton()->click();
        QVERIFY(!dlg.modifiedInPlace());
        QVERIFY(!dlg.statusLabel()->text().isEmpty());

        // 2) Valid edit saved as copy via test path provider
        const QString copyPath = QDir(tmp.path()).filePath(QStringLiteral("shot_edited.jpg"));
        dlg.setCopyPathProviderForTest([&](const QString&) { return copyPath; });
        dlg.dateTimeEdit()->setText(QStringLiteral("2026:07:08 09:10:11"));
        dlg.artistEdit()->setText(QStringLiteral("EditedAuthor"));
        dlg.copyrightEdit()->setText(QStringLiteral("© 2026"));

        QSignalSpy copySpy(&dlg, &ui::MetadataPrivacyDialog::copySaved);
        dlg.editCopyButton()->click();
        QCOMPARE(copySpy.count(), 1);
        QVERIFY(QFile::exists(copyPath));
        const auto copyFields = core::readEditableExif(copyPath);
        QCOMPARE(copyFields.dateTimeOriginal, QStringLiteral("2026:07:08 09:10:11"));
        QCOMPARE(copyFields.artist, QStringLiteral("EditedAuthor"));
        QCOMPARE(copyFields.copyright, QStringLiteral("© 2026"));

        // 3) Strip all privacy in place -> clears artist/date, preserves Orientation=6
        dlg.stripModeCombo()->setCurrentIndex(1);  // StripAllPrivacy
        QSignalSpy modSpy(&dlg, &ui::MetadataPrivacyDialog::fileModifiedInPlace);
        dlg.stripInPlaceButton()->click();
        QCOMPARE(modSpy.count(), 1);
        QVERIFY(dlg.modifiedInPlace());
        const auto stripped = core::readEditableExif(jpgPath);
        QVERIFY(stripped.artist.isEmpty());
        QVERIFY(stripped.dateTimeOriginal.isEmpty());
        QCOMPARE(stripped.orientation, 6);
    }

    void unsupportedFormatDisablesControlsCleanly() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString bmpPath = QDir(tmp.path()).filePath(QStringLiteral("raw.bmp"));
        QImage img(10, 10, QImage::Format_RGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(bmpPath, "BMP"));

        ui::MetadataPrivacyDialog dlg(bmpPath);
        dlg.show();
        QVERIFY(!dlg.stripInPlaceButton()->isEnabled());
        QVERIFY(!dlg.editInPlaceButton()->isEnabled());
        QVERIFY(!dlg.statusLabel()->text().isEmpty());
    }

    void mainWindowExposesMetadataPrivacyAction() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MetaPrivWin"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow mw(&ctx);
        auto* act = mw.findChild<QAction*>(QStringLiteral("actMetadataPrivacy"));
        QVERIFY2(act != nullptr, "MainWindow must expose actMetadataPrivacy action");
        QVERIFY(!act->isEnabled());  // disabled when no document is open
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MetadataPrivacyDialog, MetadataPrivacyDialogTest)
#include "MetadataPrivacyDialogTest.moc"
