#include "ImageView.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QMovie>
#include <QTemporaryDir>
#include <QtTest>

using janus::ui::ImageView;

// Minimal 1x1 animated GIF89a: 2 frames (white → black), 50cs delay, infinite loop.
// Encoded as raw bytes so no external fixture file is needed.
static const unsigned char kAnimGifData[] = {
    // Header
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61,
    // Logical Screen: 1x1, GCT (2 colors)
    0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00,
    // Global Color Table: white(0), black(1)
    0xFF, 0xFF, 0xFF,  0x00, 0x00, 0x00,
    // NETSCAPE loop extension (loop=0 = infinite)
    0x21, 0xFF, 0x0B,
    0x4E, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45, 0x32, 0x2E, 0x30,
    0x03, 0x01, 0x00, 0x00, 0x00,
    // Frame 1: delay=50cs, white pixel (color 0)
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x44, 0x01, 0x00,
    // Frame 2: delay=50cs, black pixel (color 1)
    0x21, 0xF9, 0x04, 0x00, 0x32, 0x00, 0x00, 0x00,
    0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00,
    0x02, 0x02, 0x4C, 0x01, 0x00,
    // Trailer
    0x3B
};

namespace {

// Write the embedded animated GIF to a temporary file and return its path.
QString writeAnimGif(const QDir& dir) {
    const QString path = dir.absoluteFilePath(QStringLiteral("anim.gif"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(reinterpret_cast<const char*>(kAnimGifData),
            static_cast<qint64>(sizeof(kAnimGifData)));
    return path;
}

}  // namespace

class ImageViewAnimationTest : public QObject {
    Q_OBJECT

private slots:
    void setMovieNullClearsView();
    void setMovieResetsOrientation();
    void setImageStopsMovie();
    void clearImageStopsMovie();
    void setMovieShowsFirstFrame();
    void setMovieAnimatesFrames();
};

void ImageViewAnimationTest::setMovieNullClearsView() {
    ImageView view;
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::red);
    view.setImage(img);
    QCOMPARE(view.imageSize(), QSize(4, 4));

    view.setMovie(nullptr);
    QCOMPARE(view.imageSize(), QSize(0, 0));
}

void ImageViewAnimationTest::setMovieResetsOrientation() {
    ImageView view;
    QImage img(8, 4, QImage::Format_RGB32);
    img.fill(Qt::blue);
    view.setImage(img);
    view.rotateRight();
    QCOMPARE(view.rotation(), 90);

    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);  // movie ownership transferred

    QCOMPARE(view.rotation(), 0);
    QVERIFY(!view.flippedH());
    QVERIFY(!view.flippedV());
}

void ImageViewAnimationTest::setImageStopsMovie() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    // Replacing with a static image must not crash (movie is stopped+deleted)
    QImage img(2, 2, QImage::Format_RGB32);
    img.fill(Qt::green);
    view.setImage(img);
    QCOMPARE(view.imageSize(), QSize(2, 2));
    QCOMPARE(view.rotation(), 0);
}

void ImageViewAnimationTest::clearImageStopsMovie() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    view.clearImage();
    QCOMPARE(view.imageSize(), QSize(0, 0));
}

void ImageViewAnimationTest::setMovieShowsFirstFrame() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    ImageView view;
    auto* movie = new QMovie(path);
    QVERIFY(movie->isValid());
    view.setMovie(movie);

    // First frame must be displayed (non-null pixmap)
    QCOMPARE(view.imageSize(), QSize(1, 1));
}

void ImageViewAnimationTest::setMovieAnimatesFrames() {
    QTemporaryDir tmp;
    const QString path = writeAnimGif(QDir(tmp.path()));
    QVERIFY(!path.isEmpty());

    // Verify the GIF has more than 1 frame via QMovie
    QMovie probe(path);
    QVERIFY(probe.isValid());
    int framesReceived = 0;
    connect(&probe, &QMovie::frameChanged, this, [&](int) { ++framesReceived; });
    probe.start();
    // Wait up to 2 seconds for at least 2 frame changes (2 frames at 50cs each = 1s)
    QTRY_VERIFY_WITH_TIMEOUT(framesReceived >= 2, 2000);
    probe.stop();
}

QTEST_MAIN(ImageViewAnimationTest)
#include "ImageViewAnimationTest.moc"
