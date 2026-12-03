#include "janus/core/XmpSidecar.h"
#include "janus/core/CoreContext.h"
#include "janus/core/LibraryIndexStore.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "FileInfoPanel.h"
#include "CullStore.h"
#include "BrowseModel.h"

#include <QDir>
#include <QFile>
#include <QFocusEvent>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using janus::core::XmpMetadata;
using janus::core::XmpReadStatus;
using janus::core::XmpSnapshot;
using janus::core::XmpWritePolicy;
using janus::core::XmpWriteStatus;

namespace {

QString writePng(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QImage img(24, 24, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    if (!img.save(path, "PNG")) qFatal("failed to save test png");
    return path;
}

void writeUtf8(const QString& path, const QByteArray& content) {
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    QCOMPARE(f.write(content), qint64(content.size()));
    f.close();
}

QByteArray readAll(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

}  // namespace

class XmpSidecarTest : public QObject {
    Q_OBJECT

private slots:
    // 1. Round-trip preserves unknown namespaces, crs:* edit params, timestamps, and <?xpacket?>
    void roundTripPreservesUnknownNodesAndTimestamps() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString imgPath = writePng(tmp.filePath(QStringLiteral("sunset.png")));
        const QString xmpPath = janus::core::sidecarPathForImage(imgPath);

        const QByteArray originalXmp = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
            "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Adobe XMP Core 7.0\">\n"
            "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
            "    <rdf:Description rdf:about=\"\"\n"
            "        xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
            "        xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n"
            "        xmlns:crs=\"http://ns.adobe.com/camera-raw-settings/1.0/\"\n"
            "        xmlns:exif=\"http://ns.adobe.com/exif/1.0/\"\n"
            "        xmlns:custom=\"https://example.invalid/custom/1.0/\"\n"
            "        xmp:Rating=\"2\"\n"
            "        xmp:CreateDate=\"2026-03-14T08:30:00+09:00\"\n"
            "        exif:DateTimeOriginal=\"2026-03-14T08:30:00\"\n"
            "        crs:Exposure2012=\"+0.75\"\n"
            "        custom:CameraProfile=\"Velvia\">\n"
            "      <crs:ToneCurvePV2012>\n"
            "        <rdf:Seq>\n"
            "          <rdf:li>0, 0</rdf:li>\n"
            "          <rdf:li>255, 255</rdf:li>\n"
            "        </rdf:Seq>\n"
            "      </crs:ToneCurvePV2012>\n"
            "    </rdf:Description>\n"
            "  </rdf:RDF>\n"
            "</x:xmpmeta>\n"
            "<?xpacket end=\"w\"?>\n");
        writeUtf8(xmpPath, originalXmp);

        const auto read1 = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(read1.status, XmpReadStatus::Ok);
        QCOMPARE(read1.metadata.rating, 2);
        QVERIFY(read1.snapshot.existed);

        XmpMetadata updated;
        updated.rating = 5;
        updated.title = QStringLiteral("京都日落");
        updated.description = QStringLiteral("鸭川傍晚金色逆光");
        updated.hierarchicalKeywords = {QStringLiteral("地点|日本|京都"), QStringLiteral("题材|风景")};

        const auto write1 = janus::core::writeXmpSidecar(
            imgPath, updated, read1.snapshot, XmpWritePolicy::CheckConflict);
        QVERIFY2(write1.ok(), qPrintable(write1.error));

        const QByteArray rawAfter = readAll(xmpPath);
        // Verify unknown namespaces, ACR settings, timestamps & xpacket survived verbatim!
        QVERIFY(rawAfter.contains("xmlns:crs=\"http://ns.adobe.com/camera-raw-settings/1.0/\""));
        QVERIFY(rawAfter.contains("crs:Exposure2012=\"+0.75\""));
        QVERIFY(rawAfter.contains("xmp:CreateDate=\"2026-03-14T08:30:00+09:00\""));
        QVERIFY(rawAfter.contains("exif:DateTimeOriginal=\"2026-03-14T08:30:00\""));
        QVERIFY(rawAfter.contains("custom:CameraProfile=\"Velvia\""));
        QVERIFY(rawAfter.contains("<crs:ToneCurvePV2012>"));
        QVERIFY(rawAfter.contains("<?xpacket"));

        // Verify edited fields round-trip cleanly including dc:subject leaf sync!
        const auto read2 = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(read2.status, XmpReadStatus::Ok);
        QCOMPARE(read2.metadata.rating, 5);
        QCOMPARE(read2.metadata.title, QStringLiteral("京都日落"));
        QCOMPARE(read2.metadata.description, QStringLiteral("鸭川傍晚金色逆光"));
        QCOMPARE(read2.metadata.hierarchicalKeywords,
                 QStringList({QStringLiteral("地点|日本|京都"), QStringLiteral("题材|风景")}));
        QVERIFY(read2.metadata.keywords.contains(QStringLiteral("京都")));
        QVERIFY(read2.metadata.keywords.contains(QStringLiteral("风景")));
    }

    // 2. Supports Lightroom <stem>.xmp fallback and creates <image>.xmp when absent
    void supportsStemFallbackAndFreshSidecarCreation() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString freshImg = writePng(tmp.filePath(QStringLiteral("fresh.png")));
        const auto r0 = janus::core::readXmpSidecar(freshImg);
        QCOMPARE(r0.status, XmpReadStatus::NotFound);
        QVERIFY(!r0.snapshot.existed);

        XmpMetadata meta;
        meta.rating = 4;
        meta.title = QStringLiteral("Fresh Shot");
        const auto w0 = janus::core::writeXmpSidecar(freshImg, meta, r0.snapshot);
        QVERIFY2(w0.ok(), qPrintable(w0.error));
        QCOMPARE(w0.sidecarPath, janus::core::sidecarPathForImage(freshImg));
        QVERIFY(QFileInfo::exists(w0.sidecarPath));

        // Legacy <stem>.xmp read & in-place write-back
        const QString legacyImg = writePng(tmp.filePath(QStringLiteral("legacy.png")));
        const QString stemXmp = tmp.filePath(QStringLiteral("legacy.xmp"));
        writeUtf8(stemXmp,
                  "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
                  "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                  "<rdf:Description xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\" xmp:Rating=\"3\"/>"
                  "</rdf:RDF></x:xmpmeta>");
        const auto rLegacy = janus::core::readXmpSidecar(legacyImg);
        QCOMPARE(rLegacy.status, XmpReadStatus::Ok);
        QCOMPARE(rLegacy.sidecarPath, QDir::cleanPath(stemXmp));
        QCOMPARE(rLegacy.metadata.rating, 3);
    }

    // 3. Negative: External modification conflict blocks silent overwrite until ForceOverwrite
    void detectsExternalConflictAndRefusesSilentOverwrite() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString imgPath = writePng(tmp.filePath(QStringLiteral("conflict.png")));

        const auto r0 = janus::core::readXmpSidecar(imgPath);
        XmpMetadata v1;
        v1.rating = 3;
        v1.title = QStringLiteral("版本一");
        const auto w1 = janus::core::writeXmpSidecar(imgPath, v1, r0.snapshot);
        QVERIFY(w1.ok());

        // External editor modifies the sidecar after we loaded w1.newSnapshot.
        XmpMetadata externalV;
        externalV.rating = 1;
        externalV.title = QStringLiteral("外部程序版本");
        const auto wExt = janus::core::writeXmpSidecar(
            imgPath, externalV, w1.newSnapshot, XmpWritePolicy::CheckConflict);
        QVERIFY(wExt.ok());

        // Now our stale snapshot attempt MUST fail with Conflict and keep external version intact!
        XmpMetadata v2;
        v2.rating = 5;
        v2.title = QStringLiteral("本地覆盖尝试");
        const auto conflictRes = janus::core::writeXmpSidecar(
            imgPath, v2, w1.newSnapshot, XmpWritePolicy::CheckConflict);
        QCOMPARE(conflictRes.status, XmpWriteStatus::Conflict);
        QVERIFY(!conflictRes.error.isEmpty());
        QCOMPARE(janus::core::readXmpSidecar(imgPath).metadata.title,
                 QStringLiteral("外部程序版本"));

        // Explicit ForceOverwrite succeeds cleanly.
        const auto forced = janus::core::writeXmpSidecar(
            imgPath, v2, w1.newSnapshot, XmpWritePolicy::ForceOverwrite);
        QVERIFY(forced.ok());
        QCOMPARE(janus::core::readXmpSidecar(imgPath).metadata.title,
                 QStringLiteral("本地覆盖尝试"));
    }

    // 4. Negative: Malformed XML, missing image, and unwritable sidecar path fail explicitly
    void rejectsMalformedXmlAndInvalidTargets() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // Missing image file
        const auto missingRead = janus::core::readXmpSidecar(tmp.filePath(QStringLiteral("missing.png")));
        QCOMPARE(missingRead.status, XmpReadStatus::UnsupportedTarget);
        const auto missingWrite = janus::core::writeXmpSidecar(
            tmp.filePath(QStringLiteral("missing.png")), {}, {});
        QCOMPARE(missingWrite.status, XmpWriteStatus::UnsupportedTarget);

        // Malformed XML sidecar
        const QString badImg = writePng(tmp.filePath(QStringLiteral("bad.png")));
        const QString badXmp = janus::core::sidecarPathForImage(badImg);
        const QByteArray garbage = "<x:xmpmeta><unclosed";
        writeUtf8(badXmp, garbage);

        const auto badRead = janus::core::readXmpSidecar(badImg);
        QCOMPARE(badRead.status, XmpReadStatus::ParseError);
        QVERIFY(!badRead.error.isEmpty());

        // CheckConflict refuses to clobber unparseable XML
        const auto badWrite = janus::core::writeXmpSidecar(
            badImg, {}, badRead.snapshot, XmpWritePolicy::CheckConflict);
        QCOMPARE(badWrite.status, XmpWriteStatus::ParseError);
        QCOMPARE(readAll(badXmp), garbage);

        // Unwritable sidecar target (directory occupies sidecar path)
        const QString dirBlockedImg = writePng(tmp.filePath(QStringLiteral("blocked.png")));
        QVERIFY(QDir().mkpath(janus::core::sidecarPathForImage(dirBlockedImg)));
        const auto blockedWrite = janus::core::writeXmpSidecar(dirBlockedImg, {}, {});
        QCOMPARE(blockedWrite.status, XmpWriteStatus::IoError);
        QVERIFY(!blockedWrite.error.isEmpty());
    }

    // 5. UI E2E: FileInfoPanel edits metadata, resolves conflict (reload & overwrite), blocks read-only mode
    void fileInfoPanelMetadataEditorConflictAndReadOnlyGuard() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString imgPath = writePng(tmp.filePath(QStringLiteral("ui_edit.png")));
        janus::ui::BrowseModel::Entry entry;
        entry.path = imgPath;
        entry.name = QStringLiteral("ui_edit.png");
        entry.ext = QStringLiteral("PNG");
        entry.kind = janus::ui::BrowseModel::Kind::Image;
        entry.pixelSize = QSize(24, 24);
        entry.bytes = QFileInfo(imgPath).size();
        entry.mtime = QFileInfo(imgPath).lastModified();

        janus::ui::CullStore cull(nullptr);
        cull.setRating(imgPath, 4);

        janus::ui::FileInfoPanel panel;
        panel.setCullStore(&cull);
        panel.showEntry(entry);

        auto* title = panel.findChild<QLineEdit*>(QStringLiteral("infoMetaTitle"));
        auto* desc = panel.findChild<QPlainTextEdit*>(QStringLiteral("infoMetaDesc"));
        auto* kws = panel.findChild<QLineEdit*>(QStringLiteral("infoMetaKeywords"));
        auto* saveBtn = panel.findChild<QPushButton*>(QStringLiteral("infoMetaSave"));
        auto* statusLbl = panel.findChild<QLabel*>(QStringLiteral("infoMetaStatus"));
        QVERIFY(title && desc && kws && saveBtn && statusLbl);

        QSignalSpy savedSpy(&panel, &janus::ui::FileInfoPanel::metadataSaved);
        title->setText(QStringLiteral("樱花大道"));
        desc->setPlainText(QStringLiteral("春季晨拍"));
        kws->setText(QStringLiteral("地点|日本|京都, 春季"));
        saveBtn->click();

        QCOMPARE(savedSpy.count(), 1);
        const auto written = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(written.status, XmpReadStatus::Ok);
        QCOMPARE(written.metadata.rating, 4);
        QCOMPARE(written.metadata.title, QStringLiteral("樱花大道"));
        QCOMPARE(written.metadata.description, QStringLiteral("春季晨拍"));
        QVERIFY(written.metadata.hierarchicalKeywords.contains(QStringLiteral("地点|日本|京都")));

        // External edit -> trigger conflict -> Reload brings external title into panel!
        XmpMetadata extMeta = written.metadata;
        extMeta.title = QStringLiteral("外部修改标题");
        QVERIFY(janus::core::writeXmpSidecar(imgPath, extMeta, written.snapshot).ok());

        panel.setConflictResolver([](const QString&) {
            return janus::ui::FileInfoPanel::ConflictDecision::Reload;
        });
        title->setText(QStringLiteral("将被放弃的本地修改"));
        saveBtn->click();
        QCOMPARE(title->text(), QStringLiteral("外部修改标题"));

        // External edit again -> Overwrite persists local edit!
        const auto afterReload = janus::core::readXmpSidecar(imgPath);
        XmpMetadata extMeta2 = afterReload.metadata;
        extMeta2.title = QStringLiteral("第二次外部修改");
        QVERIFY(janus::core::writeXmpSidecar(imgPath, extMeta2, afterReload.snapshot).ok());

        panel.setConflictResolver([](const QString&) {
            return janus::ui::FileInfoPanel::ConflictDecision::Overwrite;
        });
        title->setText(QStringLiteral("确认覆盖标题"));
        saveBtn->click();
        QCOMPARE(janus::core::readXmpSidecar(imgPath).metadata.title, QStringLiteral("确认覆盖标题"));

        // Archive read-only mode disables all XMP controls
        panel.setReadOnly(true);
        panel.showEntry(entry);
        auto* roTitle = panel.findChild<QLineEdit*>(QStringLiteral("infoMetaTitle"));
        auto* roSave = panel.findChild<QPushButton*>(QStringLiteral("infoMetaSave"));
        QVERIFY(roTitle && roSave);
        QVERIFY(!roTitle->isEnabled());
        QVERIFY(!roSave->isEnabled());

        // Regression: Qt 6.10 windows11 style drops QSS borders on QPlainTextEdit;
        // verify infoMetaDescFrame renders hairline-strong border and accent-ring on focus.
        const QString prevStyleName = qApp->style() ? qApp->style()->name() : QString();
        const QString prevQss = qApp->styleSheet();
        const auto restoreStyle = qScopeGuard([&] {
            qApp->setStyleSheet(prevQss);
            if (!prevStyleName.isEmpty()
                && QStyleFactory::keys().contains(prevStyleName, Qt::CaseInsensitive)) {
                qApp->setStyle(prevStyleName);
            }
        });
        if (QStyleFactory::keys().contains(QStringLiteral("windows11"), Qt::CaseInsensitive))
            qApp->setStyle(QStringLiteral("windows11"));
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(
            janus::plugin::ThemeMode::Light, janus::plugin::ThemeAccent::Viewer));
        panel.setReadOnly(false);
        panel.resize(300, 760);
        panel.show();
        panel.showEntry(entry);
        QTest::qWait(40);
        auto* descFrame = panel.findChild<QFrame*>(QStringLiteral("infoMetaDescFrame"));
        auto* styledDesc = panel.findChild<QPlainTextEdit*>(QStringLiteral("infoMetaDesc"));
        QVERIFY(descFrame && styledDesc);
        const QColor expectedBorder = janus::uikit::tokenColor(
            janus::plugin::ThemeToken::HairlineStrong, janus::plugin::ThemeMode::Light);
        const QImage unfocusShot = descFrame->grab().toImage();
        const QColor topPx = unfocusShot.pixelColor(unfocusShot.width() / 2, 0);
        QVERIFY2(qAbs(topPx.red() - expectedBorder.red()) <= 12
                     && qAbs(topPx.green() - expectedBorder.green()) <= 12
                     && qAbs(topPx.blue() - expectedBorder.blue()) <= 12,
                 qPrintable(QStringLiteral("Expected hairline-strong border %1, got %2")
                                .arg(expectedBorder.name(), topPx.name())));

        QFocusEvent focusIn(QEvent::FocusIn, Qt::MouseFocusReason);
        QCoreApplication::sendEvent(styledDesc, &focusIn);
        QVERIFY(descFrame->property("janusFocused").toBool());
        const QColor expectedRing = janus::uikit::chromeColor(
            janus::uikit::ChromeToken::AccentRing, janus::plugin::ThemeMode::Light);
        const QImage focusShot = descFrame->grab().toImage();
        const QColor focusTopPx = focusShot.pixelColor(focusShot.width() / 2, 0);
        QVERIFY2(qAbs(focusTopPx.red() - expectedRing.red()) <= 12
                     && qAbs(focusTopPx.green() - expectedRing.green()) <= 12
                     && qAbs(focusTopPx.blue() - expectedRing.blue()) <= 12,
                 qPrintable(QStringLiteral("Expected accent-ring focus border %1, got %2")
                                .arg(expectedRing.name(), focusTopPx.name())));
        QFocusEvent focusOut(QEvent::FocusOut, Qt::OtherFocusReason);
        QCoreApplication::sendEvent(styledDesc, &focusOut);
        QVERIFY(!descFrame->property("janusFocused").toBool());
    }

    // 6. Audit regressions: non-default namespace prefixes, prefix collision, C0 control char
    //    sanitization, multi-rdf:Description, non-x-default preservation, FileInfoPanel UAF & rating.
    void auditRegressionsNamespacesControlCharsAndPanelSafety() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString imgPath = writePng(tmp.filePath(QStringLiteral("legacy_ns.png")));
        const QString xmpPath = janus::core::sidecarPathForImage(imgPath);

        // Non-default prefixes (xap, dc1, r) + colliding custom xmlns:lr + ja-JP variant + 2nd Description
        const QByteArray legacyXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
            "  <r:RDF xmlns:r=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
            "    <r:Description r:about=\"\"\n"
            "        xmlns:xap=\"http://ns.adobe.com/xap/1.0/\"\n"
            "        xmlns:dc1=\"http://purl.org/dc/elements/1.1/\"\n"
            "        xmlns:lr=\"http://example.com/custom-lr/\"\n"
            "        xap:Rating=\"5\"\n"
            "        lr:CustomTag=\"KeepMe\">\n"
            "      <dc1:title>\n"
            "        <r:Alt>\n"
            "          <r:li xml:lang=\"x-default\">Old Title</r:li>\n"
            "          <r:li xml:lang=\"ja-JP\">古いタイトル</r:li>\n"
            "        </r:Alt>\n"
            "      </dc1:title>\n"
            "    </r:Description>\n"
            "    <r:Description r:about=\"\" xmlns:dc2=\"http://purl.org/dc/elements/1.1/\">\n"
            "      <dc2:description>\n"
            "        <r:Alt><r:li xml:lang=\"x-default\">Block2 Desc</r:li></r:Alt>\n"
            "      </dc2:description>\n"
            "    </r:Description>\n"
            "  </r:RDF>\n"
            "</x:xmpmeta>";
        {
            QFile f(xmpPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(legacyXml), legacyXml.size());
        }

        const auto r0 = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(r0.status, XmpReadStatus::Ok);
        QCOMPARE(r0.metadata.rating, 5);
        QCOMPARE(r0.metadata.title, QStringLiteral("Old Title"));
        QCOMPARE(r0.metadata.description, QStringLiteral("Block2 Desc"));

        // Write back including illegal XML 1.0 C0 control chars (\x0B, \x01) + hierarchical keyword
        XmpMetadata updated = r0.metadata;
        updated.title = QStringLiteral("Clean\x0BTitle\x01");
        updated.hierarchicalKeywords = {QStringLiteral("地点|日本|京都")};
        const auto w1 = janus::core::writeXmpSidecar(imgPath, updated, r0.snapshot);
        QVERIFY2(w1.ok(), qPrintable(w1.error));

        // Output MUST remain well-formed XML, keep custom lr:CustomTag, keep ja-JP alt, strip C0 chars!
        const QByteArray rawOut = readAll(xmpPath);
        QVERIFY(rawOut.contains("CustomTag=\"KeepMe\""));
        QVERIFY(rawOut.contains("古いタイトル"));
        const auto r1 = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(r1.status, XmpReadStatus::Ok);
        QCOMPARE(r1.metadata.title, QStringLiteral("CleanTitle"));
        QCOMPARE(r1.metadata.rating, 5);
        QVERIFY(r1.metadata.hierarchicalKeywords.contains(QStringLiteral("地点|日本|京都")));

        // FileInfoPanel regression 1: editing title when CullStore has rating 0 preserves XMP rating 5!
        janus::ui::BrowseModel::Entry entry;
        entry.path = imgPath; entry.name = QStringLiteral("legacy_ns.png");
        entry.ext = QStringLiteral("PNG"); entry.kind = janus::ui::BrowseModel::Kind::Image;
        entry.pixelSize = QSize(24, 24); entry.bytes = QFileInfo(imgPath).size();
        entry.mtime = QFileInfo(imgPath).lastModified();

        janus::ui::CullStore cull(nullptr); // rating is 0 in CullStore!
        janus::ui::FileInfoPanel panel;
        panel.setCullStore(&cull);
        panel.showEntry(entry);

        auto* title = panel.findChild<QLineEdit*>(QStringLiteral("infoMetaTitle"));
        auto* saveBtn = panel.findChild<QPushButton*>(QStringLiteral("infoMetaSave"));
        QVERIFY(title && saveBtn);
        title->setText(QStringLiteral("Edited Without Touching Stars"));
        saveBtn->click();
        const auto r2 = janus::core::readXmpSidecar(imgPath);
        QCOMPARE(r2.status, XmpReadStatus::Ok);
        QCOMPARE(r2.metadata.rating, 5);
        QCOMPARE(r2.metadata.title, QStringLiteral("Edited Without Touching Stars"));

        // FileInfoPanel regression 2: switching/clearing panel mid-conflict dialog does not UAF!
        XmpMetadata extEdit = r2.metadata;
        extEdit.title = QStringLiteral("External Change");
        QVERIFY(janus::core::writeXmpSidecar(imgPath, extEdit, r2.snapshot).ok());
        panel.setConflictResolver([&](const QString&) {
            panel.clear(); // Destroys title/desc/kw/status widgets mid-save!
            return janus::ui::FileInfoPanel::ConflictDecision::Reload;
        });
        saveBtn->click(); // Must return safely without crashing!

        // Regression 3: Ancestor <rdf:RDF> binding xmlns:xmp to custom URI must not be hijacked
        // or cause duplicate xmp:Rating attributes on <rdf:Description>.
        const QString ancImg = writePng(tmp.filePath(QStringLiteral("anc_ns.png")));
        const QString ancXmp = janus::core::sidecarPathForImage(ancImg);
        const QByteArray ancXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
            "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\"\n"
            "           xmlns:xmp=\"http://example.com/custom-xmp/\">\n"
            "    <rdf:Description rdf:about=\"\" xmp:Rating=\"custom\"/>\n"
            "  </rdf:RDF>\n"
            "</x:xmpmeta>";
        {
            QFile f(ancXmp);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(ancXml), ancXml.size());
        }
        const auto ar0 = janus::core::readXmpSidecar(ancImg);
        QCOMPARE(ar0.status, XmpReadStatus::Ok);
        XmpMetadata am;
        am.rating = 4;
        am.title = QStringLiteral("Ancestor Safe");
        const auto aw = janus::core::writeXmpSidecar(ancImg, am, ar0.snapshot);
        QVERIFY2(aw.ok(), qPrintable(aw.error));
        const auto ar1 = janus::core::readXmpSidecar(ancImg);
        QCOMPARE(ar1.status, XmpReadStatus::Ok);
        QCOMPARE(ar1.metadata.rating, 4);
        QCOMPARE(ar1.metadata.title, QStringLiteral("Ancestor Safe"));
        QVERIFY(readAll(ancXmp).contains("xmp:Rating=\"custom\""));
    }

    // 7. M8: 4 MiB exact boundary pass + 4 MiB + 1 rejection, snapshot edge paths,
    //    unpaired UTF-16 surrogate & 0xFFFF stripping vs valid emoji preservation, missing rdf:Description.
    void sidecarSizeBoundsSnapshotEdgesSurrogatesAndMissingDescription() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // 1) captureXmpSnapshot empty / missing / directory path
        QString snapErr;
        const XmpSnapshot emptySnap = janus::core::captureXmpSnapshot(QString(), &snapErr);
        QVERIFY(!emptySnap.existed);
        QVERIFY(snapErr.isEmpty());

        const XmpSnapshot missingSnap = janus::core::captureXmpSnapshot(
            tmp.filePath(QStringLiteral("absent.xmp")), &snapErr);
        QVERIFY(!missingSnap.existed);
        QVERIFY(snapErr.isEmpty());

        const QString dirAsSidecar = tmp.filePath(QStringLiteral("dir_sidecar.xmp"));
        QVERIFY(QDir().mkpath(dirAsSidecar));
        snapErr.clear();
        const XmpSnapshot dirSnap = janus::core::captureXmpSnapshot(dirAsSidecar, &snapErr);
        QVERIFY(!dirSnap.existed);
        QVERIFY(!snapErr.isEmpty());

        // 2) Missing rdf:Description returns ParseError
        const QString noDescImg = writePng(tmp.filePath(QStringLiteral("nodesc.png")));
        const QString noDescXmp = janus::core::sidecarPathForImage(noDescImg);
        writeUtf8(noDescXmp,
                  "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
                  "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\"/>"
                  "</x:xmpmeta>");
        const auto noDescRes = janus::core::readXmpSidecar(noDescImg);
        QCOMPARE(noDescRes.status, XmpReadStatus::ParseError);
        QVERIFY(!noDescRes.error.isEmpty());

        // 3) Unpaired UTF-16 surrogates + 0xFFFF stripped while valid emoji surrogate pair preserved
        const QString surrImg = writePng(tmp.filePath(QStringLiteral("surrogates.png")));
        const QString validEmoji = QString::fromUtf16(u"\U0001F304"); // D83C DF04
        QString dirtyTitle = QStringLiteral("Sun");
        dirtyTitle.append(QChar(0xD800)); // unpaired high surrogate
        dirtyTitle.append(validEmoji);
        dirtyTitle.append(QChar(0xDC00)); // unpaired low surrogate
        dirtyTitle.append(QChar(0xFFFF)); // XML 1.0 non-character
        dirtyTitle.append(QStringLiteral("Rise"));

        XmpMetadata surrMeta;
        surrMeta.rating = 3;
        surrMeta.title = dirtyTitle;
        const auto wSurr = janus::core::writeXmpSidecar(surrImg, surrMeta, {});
        QVERIFY2(wSurr.ok(), qPrintable(wSurr.error));
        const auto rSurr = janus::core::readXmpSidecar(surrImg);
        QCOMPARE(rSurr.status, XmpReadStatus::Ok);
        QCOMPARE(rSurr.metadata.title, QStringLiteral("Sun") + validEmoji + QStringLiteral("Rise"));

        // 4) Exact 4 MiB boundary pass + 4 MiB + 1 rejection across capture/read/write
        constexpr qint64 kMaxBytes = 4LL * 1024 * 1024;
        const QByteArray prefix = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
            "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n");
        const QByteArray suffix = QByteArrayLiteral(
            "    <rdf:Description rdf:about=\"\" xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\" xmp:Rating=\"2\"/>\n"
            "  </rdf:RDF>\n"
            "</x:xmpmeta>");
        const qint64 padExact = kMaxBytes - prefix.size() - suffix.size();
        QVERIFY(padExact > 0);

        const QString exactImg = writePng(tmp.filePath(QStringLiteral("exact_4m.png")));
        const QString exactXmp = janus::core::sidecarPathForImage(exactImg);
        const QByteArray exactBytes = prefix + QByteArray(int(padExact), ' ') + suffix;
        QCOMPARE(exactBytes.size(), kMaxBytes);
        writeUtf8(exactXmp, exactBytes);

        snapErr.clear();
        const XmpSnapshot exactSnap = janus::core::captureXmpSnapshot(exactXmp, &snapErr);
        QVERIFY2(exactSnap.existed, qPrintable(snapErr));
        QCOMPARE(exactSnap.size, kMaxBytes);

        const auto exactRead = janus::core::readXmpSidecar(exactImg);
        QCOMPARE(exactRead.status, XmpReadStatus::Ok);
        QCOMPARE(exactRead.metadata.rating, 2);
        QCOMPARE(exactRead.snapshot.size, kMaxBytes);

        XmpMetadata exactUpdate = exactRead.metadata;
        exactUpdate.rating = 5;
        const auto exactWrite = janus::core::writeXmpSidecar(
            exactImg, exactUpdate, exactRead.snapshot, XmpWritePolicy::CheckConflict);
        QVERIFY2(exactWrite.ok(), qPrintable(exactWrite.error));
        const auto afterExactWrite = janus::core::readXmpSidecar(exactImg);
        QCOMPARE(afterExactWrite.status, XmpReadStatus::Ok);
        QCOMPARE(afterExactWrite.metadata.rating, 5);

        // 4 MiB + 1 byte rejected across captureXmpSnapshot, readXmpSidecar, and writeXmpSidecar
        const QString overImg = writePng(tmp.filePath(QStringLiteral("over_4m.png")));
        const QString overXmp = janus::core::sidecarPathForImage(overImg);
        const QByteArray overBytes = prefix + QByteArray(int(padExact + 1), ' ') + suffix;
        QCOMPARE(overBytes.size(), kMaxBytes + 1);
        writeUtf8(overXmp, overBytes);

        snapErr.clear();
        const XmpSnapshot overSnap = janus::core::captureXmpSnapshot(overXmp, &snapErr);
        QVERIFY(!overSnap.existed);
        QVERIFY(!snapErr.isEmpty());

        const auto overRead = janus::core::readXmpSidecar(overImg);
        QCOMPARE(overRead.status, XmpReadStatus::IoError);
        QVERIFY(!overRead.error.isEmpty());

        XmpMetadata overwriteTry;
        overwriteTry.rating = 1;
        const auto overWrite = janus::core::writeXmpSidecar(
            overImg, overwriteTry, {}, XmpWritePolicy::ForceOverwrite);
        QCOMPARE(overWrite.status, XmpWriteStatus::IoError);
        QVERIFY(!overWrite.error.isEmpty());
        QCOMPARE(QFileInfo(overXmp).size(), kMaxBytes + 1);
        QCOMPARE(readAll(overXmp).left(prefix.size()), prefix);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(XmpSidecar, XmpSidecarTest)
#include "XmpSidecarTest.moc"
