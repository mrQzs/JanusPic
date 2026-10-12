#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>

namespace janus::ui {

// All calls and events belong to the owning QObject thread. Each load receives
// a fresh generation; asynchronous events must retain that load's generation.
class SlideshowMusicBackend : public QObject {
    Q_OBJECT
public:
    enum class Event { Ready, Playing, Paused, Ended, Failed };
    Q_ENUM(Event)
    using QObject::QObject;
    virtual void load(const QString& absolutePath, quint64 generation) = 0;
    virtual void play(quint64 generation) = 0;
    virtual void pause(quint64 generation) = 0;
    virtual void stop() = 0;
    virtual void setVolume(int volume) = 0;
    virtual void setMuted(bool muted) = 0;

signals:
    void eventOccurred(quint64 generation, janus::ui::SlideshowMusicBackend::Event event);
    // Emitted from real decoded PCM, including in device-free runtime tests.
    void audioDecoded(quint64 generation, qint64 frameCount, qint64 startTimeUs);
};

// silentDecode keeps real decoding/timing but does not connect an audio device.
SlideshowMusicBackend* createQtSlideshowMusicBackend(QObject* parent = nullptr,
                                                    bool silentDecode = false);

class SlideshowMusicController final : public QObject {
    Q_OBJECT
public:
    explicit SlideshowMusicController(QObject* parent);
    // Takes ownership of backend. A non-null backend is required.
    SlideshowMusicController(SlideshowMusicBackend* backend, QObject* parent);
    ~SlideshowMusicController() override;

    // Keep up to 64 absolute local file paths, deduplicated in order. Missing
    // files remain listed and are handled as playback failures, not discarded.
    void setPlaylist(const QStringList& paths);
    void setEnabled(bool enabled);
    void setPlaying(bool playing); // Idempotent; pause preserves position.
    void setLoop(bool loop);
    void setVolume(int volume);
    void setMuted(bool muted);
    void stop();     // Clears playback position; subsequent play starts at zero.
    void shutdown(); // Permanent; late callbacks and subsequent setters do nothing.
    void retry();    // Explicitly retries the list from its beginning.

    QStringList playlist() const { return m_paths; }
    QString currentPath() const;
    int currentIndex() const { return m_index; }
    bool enabled() const { return m_enabled; }
    bool playing() const { return m_playing; } // Requested slideshow playback.
    bool loop() const { return m_loop; }
    int volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    QString statusText() const;

signals:
    void changed();

private:
    enum class State { Stopped, Loading, Playing, Paused, Finished, Failed, Shutdown };
    void receive(quint64 generation, SlideshowMusicBackend::Event event);
    void beginTrack(int index);
    void invalidatePlayback();
    void updatePlayback();
    void advance();
    bool terminal() const;

    SlideshowMusicBackend* m_backend;
    QStringList m_paths;
    QSet<int> m_failed;
    quint64 m_generation = 0;
    int m_index = -1;
    int m_volume = 35;
    bool m_enabled = true;
    bool m_playing = false;
    bool m_loop = true;
    bool m_muted = false;
    bool m_active = false;
    bool m_ready = false;
    State m_state = State::Stopped;
};

} // namespace janus::ui
