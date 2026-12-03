#include "SlideshowMusicController.h"

#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QAudioDevice>
#include <QAudioOutput>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QPointer>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace janus::ui;
namespace {
QString wave(const QString& directory, const QString& name, int milliseconds, int frequency = 440) {
    constexpr int rate = 48000, bytesPerFrame = 2;
    const int frames = rate * milliseconds / 1000;
    QByteArray bytes(44 + frames * bytesPerFrame, '\0');
    std::memcpy(bytes.data(), "RIFF", 4);
    qToLittleEndian<quint32>(quint32(bytes.size() - 8), bytes.data() + 4);
    std::memcpy(bytes.data() + 8, "WAVEfmt ", 8);
    qToLittleEndian<quint32>(16, bytes.data() + 16);
    qToLittleEndian<quint16>(1, bytes.data() + 20); // PCM, mono signed 16-bit.
    qToLittleEndian<quint16>(1, bytes.data() + 22);
    qToLittleEndian<quint32>(rate, bytes.data() + 24);
    qToLittleEndian<quint32>(rate * bytesPerFrame, bytes.data() + 28);
    qToLittleEndian<quint16>(bytesPerFrame, bytes.data() + 32);
    qToLittleEndian<quint16>(16, bytes.data() + 34);
    std::memcpy(bytes.data() + 36, "data", 4);
    qToLittleEndian<quint32>(quint32(frames * bytesPerFrame), bytes.data() + 40);
    constexpr double pi = 3.14159265358979323846;
    for (int i = 0; i < frames; ++i) {
        const auto value = qint16(std::lround(10000 * std::sin(2 * pi * frequency * i / rate)));
        qToLittleEndian(value, bytes.data() + 44 + i * bytesPerFrame);
    }
    const QString path = QDir(directory).filePath(name);
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? path : QString{};
}
QString broken(const QString& directory, const QString& name) {
    const QString path = QDir(directory).filePath(name);
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("This is not an audio stream.") > 0 ? path : QString{};
}
QMediaPlayer* player(SlideshowMusicBackend* backend) {
    return backend->findChild<QMediaPlayer*>(QStringLiteral("slideshowMusicPlayer"));
}
} // namespace

class SlideshowMusicRuntimeTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void decodedPcmClockPauseResumeAndShutdown();
    void naturalEndAdvancesAndLoops();
    void corruptAudioSkipsAndTerminatesWithoutRetryLoop();
    void realAudioOutputRemainsMuted();
private:
    QByteArray m_previousBackend;
    bool m_hadBackend = false;
};

void SlideshowMusicRuntimeTest::initTestCase() {
    if (qEnvironmentVariableIntValue("JANUS_MUSIC_SMOKE") != 1)
        QSKIP("Set JANUS_MUSIC_SMOKE=1 for real, silent FFmpeg audio decoding.");
    m_hadBackend = qEnvironmentVariableIsSet("QT_MEDIA_BACKEND");
    m_previousBackend = qgetenv("QT_MEDIA_BACKEND");
    qputenv("QT_MEDIA_BACKEND", "ffmpeg");
    qInfo() << "Real multimedia smoke, Qt" << qVersion() << "plugins" << QCoreApplication::libraryPaths();
}
void SlideshowMusicRuntimeTest::cleanupTestCase() {
    if (qEnvironmentVariableIntValue("JANUS_MUSIC_SMOKE") != 1) return;
    if (m_hadBackend) qputenv("QT_MEDIA_BACKEND", m_previousBackend);
    else qunsetenv("QT_MEDIA_BACKEND");
}
void SlideshowMusicRuntimeTest::decodedPcmClockPauseResumeAndShutdown() {
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString path = wave(directory.path(), QStringLiteral("pause-resume.wav"), 3500);
    QVERIFY(!path.isEmpty());
    auto* backend = createQtSlideshowMusicBackend(nullptr, true);
    SlideshowMusicController controller(backend, nullptr);
    controller.setMuted(true); controller.setVolume(0); controller.setLoop(false);
    controller.setPlaylist({path});
    QSignalSpy decoded(backend, &SlideshowMusicBackend::audioDecoded);
    controller.setPlaying(true);
    QPointer<QMediaPlayer> current = player(backend); QVERIFY(current);
    QVERIFY(!current->audioOutput()); // This path cannot reach a speaker.
    QVERIFY(current->audioBufferOutput());
    qint64 frames = 0;
    bool nonzeroPcm = false, validFormat = false;
    connect(current->audioBufferOutput(), &QAudioBufferOutput::audioBufferReceived, &controller,
            [&](const QAudioBuffer& buffer) {
        if (!buffer.isValid() || buffer.frameCount() == 0) return;
        frames += buffer.frameCount();
        validFormat = buffer.format().sampleRate() == 48000 && buffer.format().channelCount() == 1;
        const auto* data = buffer.constData<quint8>();
        nonzeroPcm = nonzeroPcm || std::any_of(data, data + buffer.byteCount(), [](quint8 b) { return b != 0; });
    });
    QTRY_VERIFY_WITH_TIMEOUT(current && current->position() >= 150 && frames > 0 && nonzeroPcm, 10000);
    QVERIFY(validFormat); QVERIFY(!decoded.isEmpty());
    QCOMPARE(current->playbackState(), QMediaPlayer::PlayingState);
    controller.setPlaying(false);
    QTRY_VERIFY_WITH_TIMEOUT(current && current->playbackState() == QMediaPlayer::PausedState, 3000);
    const qint64 pausedAt = current->position();
    QTest::qWait(250);
    QVERIFY(current); QVERIFY(std::abs(current->position() - pausedAt) <= 30);
    controller.setPlaying(true);
    QTRY_VERIFY_WITH_TIMEOUT(current && current->position() >= pausedAt + 150, 3000);
    QVERIFY(current->position() < current->duration());
    controller.shutdown();
    QTRY_VERIFY_WITH_TIMEOUT(current.isNull(), 3000);
    QVERIFY(!player(backend)); QVERIFY(!controller.playing());
    const auto decodedAtClose = decoded.size();
    controller.setPlaying(true); controller.retry(); controller.setEnabled(true);
    QTest::qWait(250);
    QVERIFY(!player(backend)); QCOMPARE(decoded.size(), decodedAtClose);
}
void SlideshowMusicRuntimeTest::naturalEndAdvancesAndLoops() {
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString first = wave(directory.path(), QStringLiteral("first.wav"), 260, 330);
    const QString second = wave(directory.path(), QStringLiteral("second.wav"), 370, 660);
    QVERIFY(!first.isEmpty()); QVERIFY(!second.isEmpty());
    auto* backend = createQtSlideshowMusicBackend(nullptr, true);
    SlideshowMusicController controller(backend, nullptr);
    controller.setMuted(true); controller.setVolume(0); controller.setLoop(true);
    controller.setPlaylist({first, second});
    QStringList readyPaths;
    int ended = 0;
    QSet<quint64> decodedGenerations;
    connect(backend, &SlideshowMusicBackend::eventOccurred, &controller,
            [&](quint64, SlideshowMusicBackend::Event event) {
        if (event == SlideshowMusicBackend::Event::Ready) readyPaths.append(controller.currentPath());
        if (event == SlideshowMusicBackend::Event::Ended) ++ended;
    });
    connect(backend, &SlideshowMusicBackend::audioDecoded, &controller,
            [&](quint64 generation, qint64 count, qint64) { if (count > 0) decodedGenerations.insert(generation); });
    controller.setPlaying(true);
    QTRY_VERIFY_WITH_TIMEOUT(ended >= 2 && readyPaths.size() >= 3 && decodedGenerations.size() >= 3, 10000);
    QCOMPARE(readyPaths.mid(0, 3), QStringList({first, second, first}));
    controller.setLoop(false);
    QTRY_VERIFY_WITH_TIMEOUT(!player(backend), 5000);
    const int finalEnded = ended; const auto finalDecoded = decodedGenerations.size();
    controller.setPlaying(true); // Idempotent slideshow updates must not restart.
    QTest::qWait(600);
    QCOMPARE(ended, finalEnded); QCOMPARE(decodedGenerations.size(), finalDecoded);
    QVERIFY(!player(backend));
}
void SlideshowMusicRuntimeTest::corruptAudioSkipsAndTerminatesWithoutRetryLoop() {
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString bad = broken(directory.path(), QStringLiteral("corrupt.wav"));
    const QString bad2 = broken(directory.path(), QStringLiteral("corrupt.mp3"));
    const QString good = wave(directory.path(), QStringLiteral("valid.wav"), 350);
    QVERIFY(!bad.isEmpty()); QVERIFY(!bad2.isEmpty()); QVERIFY(!good.isEmpty());
    auto* backend = createQtSlideshowMusicBackend(nullptr, true);
    SlideshowMusicController controller(backend, nullptr);
    controller.setMuted(true); controller.setVolume(0); controller.setLoop(false);
    controller.setPlaylist({bad, good});
    int failures = 0, ends = 0;
    QSignalSpy changes(&controller, &SlideshowMusicController::changed);
    QSignalSpy decoded(backend, &SlideshowMusicBackend::audioDecoded);
    connect(backend, &SlideshowMusicBackend::eventOccurred, &controller,
            [&](quint64, SlideshowMusicBackend::Event event) {
        if (event == SlideshowMusicBackend::Event::Failed) ++failures;
        if (event == SlideshowMusicBackend::Event::Ended) ++ends;
    });
    controller.setPlaying(true);
    QTRY_VERIFY_WITH_TIMEOUT(failures >= 1 && !decoded.isEmpty() && ends >= 1 && !player(backend), 10000);
    QCOMPARE(controller.currentPath(), good);
    QVERIFY(changes.size() < 32);
    controller.stop();
    controller.setLoop(true); controller.setPlaylist({bad, bad2});
    failures = 0; changes.clear(); decoded.clear();
    controller.setPlaying(true);
    QTRY_VERIFY_WITH_TIMEOUT(failures >= 2 && !player(backend), 10000);
    const int failuresAtEnd = failures; const auto changesAtEnd = changes.size();
    QTest::qWait(600);
    QCOMPARE(failures, failuresAtEnd); QCOMPARE(changes.size(), changesAtEnd);
    QVERIFY(decoded.isEmpty()); QVERIFY(changesAtEnd < 32);
    controller.setPlaying(false); controller.setPlaying(true);
    QTest::qWait(200);
    QCOMPARE(failures, failuresAtEnd); QVERIFY(!player(backend));
}
void SlideshowMusicRuntimeTest::realAudioOutputRemainsMuted() {
    if (QMediaDevices::audioOutputs().isEmpty()) QSKIP("No physical audio device; device-free PCM tests still cover real decoding.");
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const QString path = wave(directory.path(), QStringLiteral("muted-output.wav"), 2000);
    QVERIFY(!path.isEmpty());
    auto* backend = createQtSlideshowMusicBackend();
    SlideshowMusicController controller(backend, nullptr);
    // Both mute and zero volume are established before any source is loaded.
    controller.setMuted(true); controller.setVolume(0); controller.setLoop(false);
    controller.setPlaylist({path});
    QSignalSpy decoded(backend, &SlideshowMusicBackend::audioDecoded);
    controller.setPlaying(true);
    auto* output = backend->findChild<QAudioOutput*>(); QVERIFY(output);
    QVERIFY(output->isMuted()); QCOMPARE(output->volume(), 0.0f);
    QPointer<QMediaPlayer> current = player(backend); QVERIFY(current);
    QCOMPARE(current->audioOutput(), output);
    QTRY_VERIFY_WITH_TIMEOUT(current && current->position() > 50 && !decoded.isEmpty(), 10000);
    QVERIFY(output->isMuted()); QCOMPARE(output->volume(), 0.0f);
    controller.shutdown();
    QTRY_VERIFY_WITH_TIMEOUT(current.isNull(), 3000);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SlideshowMusicRuntime, SlideshowMusicRuntimeTest)
#include "SlideshowMusicRuntimeTest.moc"
