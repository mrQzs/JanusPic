#include "BookInfoCard.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QWidget>
#include <QtTest>

using janus::ui::BookInfoCard;

class BookInfoCardTest : public QObject {
    Q_OBJECT
private slots:
    void constructsHiddenAndNullParentSafe();
    void titleVolumeHighlightAndHtmlEscaping();
    void coverBadgeDimensionsAndReadingLine();
    void continuePageBoundsLastWhenAndSignals();
    void coverThumbCachingResizeAndDismiss();
};

void BookInfoCardTest::constructsHiddenAndNullParentSafe() {
    BookInfoCard card(nullptr);
    QCOMPARE(card.objectName(), QStringLiteral("bookInfoCard"));
    QVERIFY(!card.isVisible());
    QCOMPARE(card.continuePage(), -1);

    BookInfoCard::Info info;
    info.archivePath = QStringLiteral("D:/comic/Book.cbz");
    info.pageCount = 10;
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(card.isVisible());
    card.dismiss();
    QVERIFY(!card.isVisible());
}

void BookInfoCardTest::titleVolumeHighlightAndHtmlEscaping() {
    QWidget host;
    host.resize(800, 600);
    BookInfoCard card(&host);

    BookInfoCard::Info info;
    info.archivePath = QStringLiteral("D:/books/My <Manga> & Vol.3.cbz");
    info.pageCount = 30;
    card.present(info, QColor(0x21, 0xd3, 0xef));

    auto* title = card.findChild<QLabel*>(QStringLiteral("bookInfoTitle"));
    auto* file = card.findChild<QLabel*>(QStringLiteral("bookInfoFile"));
    QVERIFY(title && file);
    QVERIFY(title->text().contains(QStringLiteral("&lt;Manga&gt; &amp;")));
    QVERIFY(title->text().contains(QStringLiteral("<span style=\"color:#21d3ef\">Vol.3</span>")));
    QCOMPARE(file->text(), QStringLiteral("My <Manga> & Vol.3.cbz"));
    QCOMPARE(file->toolTip(), info.archivePath);
}

void BookInfoCardTest::coverBadgeDimensionsAndReadingLine() {
    QWidget host;
    host.resize(800, 600);
    BookInfoCard card(&host);
    auto* current = card.findChild<QLabel*>(QStringLiteral("bookInfoCurrent"));
    QVERIFY(current);

    BookInfoCard::Info info;
    info.archivePath = QStringLiteral("D:/books/Series.zip");
    info.pageCount = 24;
    info.currentPage = 0;
    info.currentSize = QSize(1200, 1800);
    info.readingLine = QStringLiteral("右 → 左 · 封面单页");
    card.present(info, QColor(0x52, 0xe4, 0xfc));

    QVERIFY(current->text().contains(QStringLiteral("第 1 / 24 页")));
    QVERIFY(current->text().contains(QStringLiteral("封面")));
    QVERIFY(current->text().contains(QStringLiteral("1200×1800")));
    bool foundReading = false;
    for (QLabel* lbl : card.findChildren<QLabel*>()) {
        if (lbl->text() == info.readingLine) foundReading = lbl->isVisibleTo(&card);
    }
    QVERIFY(foundReading);

    info.currentPage = 4;
    info.currentSize = QSize();
    info.readingLine.clear();
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(!current->text().contains(QStringLiteral("封面")));
    QVERIFY(!current->text().contains(QStringLiteral("×")));
}

void BookInfoCardTest::continuePageBoundsLastWhenAndSignals() {
    QWidget host;
    host.resize(800, 600);
    BookInfoCard card(&host);
    auto* contBtn = card.findChild<QPushButton*>(QStringLiteral("bookContinue"));
    auto* readBtn = card.findChild<QPushButton*>(QStringLiteral("bookRead"));
    auto* lastLbl = card.findChild<QLabel*>(QStringLiteral("bookInfoLast"));
    QVERIFY(contBtn && readBtn && lastLbl);

    BookInfoCard::Info info;
    info.archivePath = QStringLiteral("D:/books/Story.cbz");
    info.pageCount = 20;

    // Boundary invalid lastPage values: -1, 0, >= pageCount
    for (int invalid : {-1, 0, 20, 25}) {
        info.lastPage = invalid;
        card.present(info, QColor(0x52, 0xe4, 0xfc));
        QCOMPARE(card.continuePage(), -1);
        QVERIFY(!contBtn->isVisibleTo(&card));
        QVERIFY(!lastLbl->isVisibleTo(&card));
    }

    QSignalSpy contSpy(&card, &BookInfoCard::continueRequested);
    QSignalSpy readSpy(&card, &BookInfoCard::readRequested);
    contBtn->click();  // guard m_continuePage > 0 blocks signal
    QCOMPARE(contSpy.count(), 0);

    // Valid continue page with today's timestamp
    info.lastPage = 10;
    info.lastLabel = QStringLiteral("11–12");
    info.lastWhen = QDateTime::currentDateTime();
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QCOMPARE(card.continuePage(), 10);
    QVERIFY(contBtn->isVisibleTo(&card));
    QVERIFY(lastLbl->isVisibleTo(&card));
    QVERIFY(lastLbl->text().contains(QStringLiteral("今天")));
    QVERIFY(contBtn->text().contains(QStringLiteral("11")));

    // Yesterday timestamp
    info.lastWhen = QDateTime::currentDateTime().addDays(-1);
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(lastLbl->text().contains(QStringLiteral("昨天")));

    // Invalid timestamp
    info.lastWhen = QDateTime();
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(lastLbl->text().contains(QStringLiteral("11–12")));

    contBtn->click();
    readBtn->click();
    QCOMPARE(contSpy.count(), 1);
    QCOMPARE(contSpy.at(0).at(0).toInt(), 10);
    QCOMPARE(readSpy.count(), 1);
}

void BookInfoCardTest::coverThumbCachingResizeAndDismiss() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    BookInfoCard card(&host);
    auto* thumb = card.findChild<QLabel*>(QStringLiteral("bookInfoThumb"));
    QVERIFY(thumb);

    BookInfoCard::Info info;
    info.archivePath = QStringLiteral("D:/books/Thumb.cbz");
    info.pageCount = 12;
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(thumb->pixmap().isNull());

    QImage cover(120, 180, QImage::Format_RGB32);
    cover.fill(QColor(0x33, 0x66, 0x99));
    info.cover = cover;
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(!thumb->pixmap().isNull());

    // Re-presenting with same cover image hits cacheKey fast path
    card.present(info, QColor(0x52, 0xe4, 0xfc));
    QVERIFY(!thumb->pixmap().isNull());

    host.resize(640, 480);
    QCoreApplication::processEvents();
    QCOMPARE(card.x(), host.width() - card.width() - 24);
    QCOMPARE(card.y(), 20);

    card.dismiss();
    QVERIFY(!card.isVisibleTo(&host));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(BookInfoCard, BookInfoCardTest)
#include "BookInfoCardTest.moc"
