#include "SlideshowMusicController.h"

#ifdef JANUS_ENABLE_MULTIMEDIA
#include <QAudioBuffer>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QAudioBufferOutput>
#endif
#include <QAudioOutput>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QPointer>
#include <QTimer>
#include <QUrl>

namespace janus::ui {
namespace {
class QtMusicBackend final : public SlideshowMusicBackend {
public:
    QtMusicBackend(QObject* parent, bool silentDecode)
        : SlideshowMusicBackend(parent), m_silentDecode(silentDecode) {}

    ~QtMusicBackend() override { stop(); }

    void load(const QString& path, quint64 generation) override {
        stop();
        m_generation = generation;
        const QFileInfo info(path);
        if (!info.isAbsolute() || !info.isFile() || !info.isReadable()) {
            emit eventOccurred(generation, Event::Failed);
            return;
        }
        if (!m_silentDecode && !m_output) {
            m_output = new QAudioOutput(this);
            m_output->setVolume(float(m_volume) / 100.0f);
            m_output->setMuted(m_muted);
        }
        // Each source owns a fresh decoder. Queued callbacks from a previous
        // decoder can never be relabelled with the new track's generation.
        auto* player = new QMediaPlayer(this);
        player->setObjectName(QStringLiteral("slideshowMusicPlayer"));
        m_player = player;
        player->setAudioOutput(m_output);
        player->setLoops(QMediaPlayer::Once);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        m_hadAudioFrames = false;
        auto* decoded = new QAudioBufferOutput(player);
        player->setAudioBufferOutput(decoded);
        connect(decoded, &QAudioBufferOutput::audioBufferReceived, this,
                [this, player, generation](const QAudioBuffer& buffer) {
            if (m_player == player && m_generation == generation && buffer.isValid()
                && buffer.frameCount() > 0) {
                m_hadAudioFrames = true;
                emit audioDecoded(generation, buffer.frameCount(), buffer.startTime());
            }
        });
#endif
        auto* loadingTimeout = new QTimer(player);
        loadingTimeout->setSingleShot(true);
        loadingTimeout->setInterval(15000);
        connect(loadingTimeout, &QTimer::timeout, this, [this, player, generation] {
            if (m_player == player && m_generation == generation)
                emit eventOccurred(generation, Event::Failed);
        });
        connect(player, &QMediaPlayer::mediaStatusChanged, this,
                [this, player, generation, loadingTimeout](QMediaPlayer::MediaStatus status) {
            if (m_player != player || m_generation != generation) return;
            if (status == QMediaPlayer::LoadedMedia) {
                loadingTimeout->stop();
                emit eventOccurred(generation, player->hasAudio() ? Event::Ready : Event::Failed);
            } else if (status == QMediaPlayer::EndOfMedia) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
                emit eventOccurred(generation, m_hadAudioFrames ? Event::Ended : Event::Failed);
#else
                emit eventOccurred(generation, Event::Ended);
#endif
            } else if (status == QMediaPlayer::InvalidMedia) {
                loadingTimeout->stop();
                emit eventOccurred(generation, Event::Failed);
            }
        });
        connect(player, &QMediaPlayer::errorOccurred, this,
                [this, player, generation, loadingTimeout](QMediaPlayer::Error error, const QString&) {
            if (m_player == player && m_generation == generation && error != QMediaPlayer::NoError) {
                loadingTimeout->stop();
                emit eventOccurred(generation, Event::Failed);
            }
        });
        connect(player, &QMediaPlayer::playbackStateChanged, this,
                [this, player, generation](QMediaPlayer::PlaybackState state) {
            if (m_player != player || m_generation != generation) return;
            if (state == QMediaPlayer::PlayingState) emit eventOccurred(generation, Event::Playing);
            else if (state == QMediaPlayer::PausedState) emit eventOccurred(generation, Event::Paused);
        });
        loadingTimeout->start();
        player->setSource(QUrl::fromLocalFile(path));
    }

    void play(quint64 generation) override {
        if (m_player && generation == m_generation) m_player->play();
    }
    void pause(quint64 generation) override {
        if (m_player && generation == m_generation) m_player->pause();
    }
    void stop() override {
        ++m_generation;
        if (!m_player) return;
        auto* previous = m_player.data();
        m_player.clear();
        // Remove it from child discovery before deferred deletion. Signals
        // already queued still carry the old generation and fail both checks.
        previous->setObjectName(QStringLiteral("retiredSlideshowMusicPlayer"));
        previous->disconnect(this);
        const auto children = previous->findChildren<QObject*>();
        for (auto* child : children) child->disconnect(this);
        previous->stop();
        previous->setAudioOutput(nullptr);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        previous->setAudioBufferOutput(nullptr);
#endif
        previous->deleteLater();
    }
    void setVolume(int volume) override {
        m_volume = qBound(0, volume, 100);
        if (m_output) m_output->setVolume(float(m_volume) / 100.0f);
    }
    void setMuted(bool muted) override {
        m_muted = muted;
        if (m_output) m_output->setMuted(muted);
    }

private:
    QPointer<QMediaPlayer> m_player;
    QAudioOutput* m_output = nullptr;
    quint64 m_generation = 0;
    int m_volume = 35;
    bool m_muted = false;
    bool m_silentDecode = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    bool m_hadAudioFrames = false;
#endif
};
} // namespace

SlideshowMusicBackend* createQtSlideshowMusicBackend(QObject* parent, bool silentDecode) {
    return new QtMusicBackend(parent, silentDecode);
}

#else

namespace janus::ui {
namespace {
class NullMusicBackend final : public SlideshowMusicBackend {
public:
    explicit NullMusicBackend(QObject* parent) : SlideshowMusicBackend(parent) {}

    void load(const QString&, quint64 generation) override {
        emit eventOccurred(generation, Event::Failed);
    }
    void play(quint64) override {}
    void pause(quint64) override {}
    void stop() override {}
    void setVolume(int) override {}
    void setMuted(bool) override {}
};
} // namespace

SlideshowMusicBackend* createQtSlideshowMusicBackend(QObject* parent, bool) {
    return new NullMusicBackend(parent);
}

#endif

SlideshowMusicController::SlideshowMusicController(QObject* parent)
    : SlideshowMusicController(createQtSlideshowMusicBackend(), parent) {}

} // namespace janus::ui
