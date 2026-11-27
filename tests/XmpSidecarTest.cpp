#include "janus/core/XmpSidecar.h"
#include "janus/core/CoreContext.h"
#include "janus/core/LibraryIndexStore.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "FileInfoPanel.h"
#include "CullStore.h"
#include "BrowseModel.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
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
    }
};

QTEST_MAIN(XmpSidecarTest)
#include "XmpSidecarTest.moc"
