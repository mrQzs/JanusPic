#include "SlideshowMusicController.h"

#include <QDir>
#include <QPointer>
#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
using Event = SlideshowMusicBackend::Event;
QString track(int number) {
    return QDir::cleanPath(QDir::tempPath() + QStringLiteral("/janus-music-missing-%1.wav").arg(number));
}

class FakeMusicBackend final : public SlideshowMusicBackend {
public:
    struct Load { QString path; quint64 generation; };
    QList<Load> loads;
    QList<quint64> plays;
    QList<quint64> pauses;
    int stops = 0;
    int volume = -1;
    bool muted = false;
    bool failImmediately = false;

    void load(const QString& path, quint64 generation) override {
        loads.append({path, generation});
        if (failImmediately) emit eventOccurred(generation, Event::Failed);
    }
    void play(quint64 generation) override {
        plays.append(generation);
        emit eventOccurred(generation, Event::Playing);
    }
    void pause(quint64 generation) override {
        pauses.append(generation);
        emit eventOccurred(generation, Event::Paused);
    }
    void stop() override { ++stops; }
    void setVolume(int value) override { volume = value; }
    void setMuted(bool value) override { muted = value; }
    void send(Event event) { emit eventOccurred(loads.last().generation, event); }
};
} // namespace

class SlideshowMusicTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultsAndEmptyListStaySilent() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        QVERIFY(music.enabled());
        QVERIFY(music.loop());
        QVERIFY(!music.playing());
        QVERIFY(!music.muted());
        QCOMPARE(music.volume(), 35);
        QCOMPARE(backend->volume, 35);
        QCOMPARE(music.currentIndex(), -1);
        QVERIFY(music.currentPath().isEmpty());
        QCOMPARE(music.statusText(), qtTrId("未添加配乐"));
        music.setPlaying(true);
        music.setPlaying(true);
        QTest::qWait(1);
        QVERIFY(backend->loads.isEmpty());
    }

    void playlistNormalizesDeduplicatesAndCapsWithoutRequiringFiles() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        QStringList paths{QStringLiteral("relative.wav"), QStringLiteral("https://example.com/a.wav"),
                          QStringLiteral("file:///tmp/a.wav"), track(0), track(0),
                          QDir::toNativeSeparators(track(0))};
        for (int i = 1; i < 80; ++i) paths.append(track(i));
        music.setPlaylist(paths);
        QCOMPARE(music.playlist().size(), 64);
        for (int i = 0; i < 64; ++i) QCOMPARE(music.playlist().at(i), track(i));
        QVERIFY(backend->loads.isEmpty());
        music.setPlaying(true);
        QCOMPARE(backend->loads.size(), 1);
        QCOMPARE(music.currentPath(), track(0));
    }

    void playPauseResumeAndRepeatedHudUpdatesDoNotReload() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0), track(1)});
        music.setPlaying(true);
        backend->send(Event::Ready);
        QTRY_COMPARE(backend->plays.size(), 1);
        QTRY_COMPARE(music.statusText(), qtTrId("正在播放配乐"));
        const auto generation = backend->loads.last().generation;
        for (int i = 0; i < 30; ++i) music.setPlaying(true);
        QCOMPARE(backend->loads.size(), 1);
        QCOMPARE(backend->plays.size(), 1);
        music.setPlaying(false);
        music.setPlaying(false);
        QCOMPARE(backend->pauses.size(), 1);
        QCOMPARE(music.statusText(), qtTrId("配乐已暂停"));
        music.setPlaying(true);
        QCOMPARE(backend->plays.size(), 2);
        QCOMPARE(backend->plays.last(), generation);
        QCOMPARE(backend->loads.size(), 1);
    }

    void disablingPreservesTrackAndResumesOnlyWhenSlideshowPlays() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0)});
        music.setPlaying(true);
        backend->send(Event::Ready);
        QTRY_COMPARE(backend->plays.size(), 1);
        music.setEnabled(false);
        QCOMPARE(backend->pauses.size(), 1);
        QCOMPARE(music.statusText(), qtTrId("配乐已禁用"));
        music.setEnabled(true);
        QCOMPARE(backend->plays.size(), 2);
        QCOMPARE(backend->loads.size(), 1);
        music.setPlaying(false);
        music.setEnabled(false);
        music.setEnabled(true);
        QCOMPARE(backend->plays.size(), 2);
        music.setPlaying(true);
        QCOMPARE(backend->plays.size(), 3);
        QCOMPARE(backend->loads.size(), 1);
    }

    void pauseDuringLoadAndDelayedPlayingCannotResumeAudio() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0)});
        music.setPlaying(true);
        music.setPlaying(false);
        backend->send(Event::Ready);
        QTest::qWait(1);
        QVERIFY(backend->plays.isEmpty());
        backend->send(Event::Playing);
        QTRY_COMPARE(backend->pauses.size(), 2);
        QCOMPARE(music.statusText(), qtTrId("配乐已暂停"));
        music.setPlaying(true);
        QCOMPARE(backend->plays.size(), 1);
        QCOMPARE(backend->loads.size(), 1);
    }

    void volumeAndMuteAreImmediateAndClamped() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        QSignalSpy changed(&music, &SlideshowMusicController::changed);
        music.setVolume(1000);
        QCOMPARE(backend->volume, 100);
        QCOMPARE(music.volume(), 100);
        music.setVolume(-10);
        QCOMPARE(backend->volume, 0);
        music.setMuted(true);
        QVERIFY(backend->muted);
        QVERIFY(music.muted());
        music.setMuted(true);
        music.setVolume(-1);
        QCOMPARE(changed.size(), 3);
        music.setMuted(false);
        QVERIFY(!backend->muted);
    }

    void naturalEndAdvancesAndLoopWrapsWithNewGenerations() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0), track(1)});
        music.setPlaying(true);
        const auto first = backend->loads.last().generation;
        backend->send(Event::Ended);
        backend->send(Event::Ended); // Duplicate queued event belongs to old source.
        QTRY_COMPARE(backend->loads.size(), 2);
        QCOMPARE(music.currentIndex(), 1);
        QVERIFY(first != backend->loads.last().generation);
        backend->send(Event::Ended);
        QTRY_COMPARE(backend->loads.size(), 3);
        QCOMPARE(music.currentIndex(), 0);
    }

    void naturalNonLoopEndIsLatchedUntilExplicitRestart() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setLoop(false);
        music.setPlaylist({track(0)});
        music.setPlaying(true);
        backend->send(Event::Ended);
        QTRY_COMPARE(music.statusText(), qtTrId("配乐播放完毕"));
        music.setPlaying(true);
        music.setPlaying(false);
        music.setPlaying(true);
        music.setLoop(true);
        music.setEnabled(false);
        music.setEnabled(true);
        QCOMPARE(backend->loads.size(), 1);
        music.stop();
        QCOMPARE(music.currentIndex(), -1);
        music.setPlaying(true);
        QCOMPARE(backend->loads.size(), 2);
        QCOMPARE(music.currentIndex(), 0);
    }

    void allBrokenTracksAttemptOnceAndRetryIsExplicit() {
        auto* backend = new FakeMusicBackend;
        backend->failImmediately = true;
        SlideshowMusicController music(backend, nullptr);
        QStringList list;
        for (int i = 0; i < 64; ++i) list.append(track(i));
        music.setPlaylist(list);
        music.setPlaying(true);
        QTRY_COMPARE(music.statusText(), qtTrId("配乐均无法播放，请检查文件后重试"));
        QCOMPARE(backend->loads.size(), 64);
        music.setPlaying(true);
        QTest::qWait(10);
        QCOMPARE(backend->loads.size(), 64);
        music.retry();
        QTRY_COMPARE(backend->loads.size(), 128);
        QTRY_COMPARE(music.statusText(), qtTrId("配乐均无法播放，请检查文件后重试"));
    }

    void mixedPlaylistDoesNotRetryBadTrackOnEachLoop() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0), track(1), track(2)});
        music.setPlaying(true);
        backend->send(Event::Failed);
        QTRY_COMPARE(music.currentIndex(), 1);
        backend->send(Event::Ended);
        QTRY_COMPARE(music.currentIndex(), 2);
        backend->send(Event::Failed);
        QTRY_COMPARE(backend->loads.size(), 4);
        QCOMPARE(music.currentIndex(), 1);
        backend->send(Event::Ended);
        QTRY_COMPARE(backend->loads.size(), 5);
        QCOMPARE(music.currentIndex(), 1);
        QCOMPARE(backend->loads.at(0).path, track(0));
        QCOMPARE(backend->loads.at(2).path, track(2));
    }

    void replacingClearingAndRestoringListRejectsOldCallbacks() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0)});
        music.setPlaying(true);
        const auto old = backend->loads.last().generation;
        music.setPlaylist({track(1)});
        emit backend->eventOccurred(old, Event::Failed);
        emit backend->eventOccurred(old, Event::Ended);
        emit backend->eventOccurred(old, Event::Ready);
        QTest::qWait(1);
        QCOMPARE(music.currentPath(), track(1));
        QCOMPARE(backend->loads.size(), 2);
        QVERIFY(backend->plays.isEmpty());
        const auto removed = backend->loads.last().generation;
        music.setPlaylist({});
        emit backend->eventOccurred(removed, Event::Ready);
        emit backend->eventOccurred(removed, Event::Ended);
        QTest::qWait(1);
        QCOMPARE(music.currentIndex(), -1);
        QVERIFY(music.currentPath().isEmpty());
        QCOMPARE(backend->loads.size(), 2);
        music.setPlaylist({track(2)});
        QCOMPARE(backend->loads.size(), 3);
    }

    void samePlaylistIsIdempotentIncludingAfterFailure() {
        auto* backend = new FakeMusicBackend;
        backend->failImmediately = true;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0)});
        music.setPlaying(true);
        QTRY_COMPARE(music.statusText(), qtTrId("配乐均无法播放，请检查文件后重试"));
        music.setPlaylist({track(0), track(0)});
        QCOMPARE(backend->loads.size(), 1);
        music.setPlaying(false);
        music.retry();
        QCOMPARE(backend->loads.size(), 1);
        music.setPlaying(true);
        QCOMPARE(backend->loads.size(), 2);
    }

    void stopInvalidatesCurrentAndStartsFromFirst() {
        auto* backend = new FakeMusicBackend;
        SlideshowMusicController music(backend, nullptr);
        music.setPlaylist({track(0), track(1)});
        music.setPlaying(true);
        backend->send(Event::Ended);
        QTRY_COMPARE(music.currentIndex(), 1);
        const auto old = backend->loads.last().generation;
        music.stop();
        QVERIFY(!music.playing());
        QCOMPARE(music.statusText(), qtTrId("配乐已停止"));
        emit backend->eventOccurred(old, Event::Ready);
        emit backend->eventOccurred(old, Event::Failed);
        QTest::qWait(1);
        QCOMPARE(backend->loads.size(), 2);
        music.setPlaying(true);
        QCOMPARE(music.currentIndex(), 0);
        QCOMPARE(backend->loads.size(), 3);
    }

    void shutdownIsPermanentAndOwnsBackend() {
        auto* backend = new FakeMusicBackend;
        QPointer<FakeMusicBackend> lifetime(backend);
        {
            SlideshowMusicController music(backend, nullptr);
            music.setPlaylist({track(0)});
            music.setPlaying(true);
            const auto old = backend->loads.last().generation;
            music.shutdown();
            const int stops = backend->stops;
            QSignalSpy changed(&music, &SlideshowMusicController::changed);
            emit backend->eventOccurred(old, Event::Ready);
            emit backend->eventOccurred(old, Event::Ended);
            emit backend->eventOccurred(old, Event::Failed);
            music.setPlaylist({track(1)});
            music.setPlaying(true);
            music.setEnabled(false);
            music.setVolume(99);
            music.setMuted(true);
            music.setLoop(false);
            music.retry();
            music.stop();
            music.shutdown();
            QTest::qWait(1);
            QCOMPARE(backend->loads.size(), 1);
            QCOMPARE(backend->stops, stops);
            QCOMPARE(changed.size(), 0);
            QCOMPARE(music.statusText(), qtTrId("配乐已关闭"));
            QCOMPARE(music.playlist(), QStringList{track(0)});
            QCOMPARE(music.volume(), 35);
            QVERIFY(!music.playing());
        }
        QVERIFY(lifetime.isNull());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SlideshowMusic, SlideshowMusicTest)
#include "SlideshowMusicTest.moc"
