#include "FileInfoPanel.h"
#include "BrowseModel.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::FileInfoPanel;

static janus::ui::BrowseModel::Entry imageEntry(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    img.save(path, "PNG");
    BrowseModel::Entry e;
    e.path = path; e.name = QFileInfo(path).fileName(); e.ext = "PNG";
    e.kind = BrowseModel::Kind::Image; e.pixelSize = QSize(w, h);
    e.bytes = QFileInfo(path).size(); e.mtime = QFileInfo(path).lastModified();
    return e;
}

class FileInfoPanelTest : public QObject {
    Q_OBJECT
private slots:
    void showEntryFillsNameAndMeta() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("harbour.png"), 64, 48);
        FileInfoPanel panel;
        panel.showEntry(e);
        bool nameShown = false, dimShown = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            if (l->text().contains(QStringLiteral("harbour.png"))) nameShown = true;
            if (l->text().contains(QStringLiteral("64")) && l->text().contains(QStringLiteral("48"))) dimShown = true;
        }
        QVERIFY(nameShown);
        QVERIFY(dimShown);
    }
    void openButtonEmitsOpenRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("a.png"), 10, 10);
        FileInfoPanel panel;
        panel.showEntry(e);
        QPushButton* openBtn = nullptr;
        for (QPushButton* b : panel.findChildren<QPushButton*>())
            if (b->text().contains(QStringLiteral("打开"))) openBtn = b;
        QVERIFY(openBtn);
        QSignalSpy spy(&panel, &FileInfoPanel::openRequested);
        openBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), e.path);
    }
    void showEntryHasPreviewPixmap() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("p.png"), 64, 48);
        FileInfoPanel panel;
        panel.showEntry(e);
        auto* prev = panel.findChild<QLabel*>(QStringLiteral("infoPreview"));
        QVERIFY(prev);
        QVERIFY(!prev->pixmap().isNull());
    }
};

QTEST_MAIN(FileInfoPanelTest)
#include "FileInfoPanelTest.moc"
