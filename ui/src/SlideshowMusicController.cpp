#include "SlideshowMusicController.h"

#include "janus/base/PathSemantics.h"
#include <QDir>
#include <QFileInfo>
#include <QUrl>

namespace janus::ui {
namespace {
QStringList localPlaylist(const QStringList& paths) {
    QStringList result;
    QSet<QString> seen;
    for (const auto& path : paths) {
        if (path.isEmpty() || path.contains(QChar::Null)
            || !QFileInfo(path).isAbsolute()) continue;
        const QString scheme = QUrl(path).scheme();
        if (!scheme.isEmpty() && !(path.size() > 2 && path.at(1) == QLatin1Char(':')
                                  && path.at(0).isLetter())) continue;
        const QString normalized = QDir::cleanPath(QDir::fromNativeSeparators(path));
        // The filesystem may treat differently cased spellings as the same file.
        // Do not resolve symlinks or require files to exist.
        const QString key = janus::base::PathSemantics::isCaseSensitiveAt(normalized)
            ? normalized
            : normalized.toCaseFolded();
        //
        if (seen.contains(key)) continue;
        seen.insert(key);
        result.append(normalized);
        if (result.size() == 64) break;
    }
    return result;
}
} // namespace

SlideshowMusicController::SlideshowMusicController(SlideshowMusicBackend* backend, QObject* parent)
    : QObject(parent), m_backend(backend) {
    Q_ASSERT(backend);
    backend->setParent(this);
    // Even an immediately rejected source takes the queued path: a playlist
    // full of broken files cannot recurse or spin within a single call stack.
    connect(backend, &SlideshowMusicBackend::eventOccurred,
            this, &SlideshowMusicController::receive, Qt::QueuedConnection);
    backend->setVolume(m_volume);
    backend->setMuted(m_muted);
}

SlideshowMusicController::~SlideshowMusicController() {
    // Do not publish a changed signal from an object being destroyed.
    m_state = State::Shutdown;
    invalidatePlayback();
}

bool SlideshowMusicController::terminal() const {
    return m_state == State::Finished || m_state == State::Failed
        || m_state == State::Shutdown;
}

QString SlideshowMusicController::currentPath() const {
    return m_index >= 0 && m_index < m_paths.size() ? m_paths.at(m_index) : QString{};
}

QString SlideshowMusicController::statusText() const {
    if (m_state == State::Shutdown) return qtTrId("配乐已关闭");
    if (m_paths.isEmpty()) return qtTrId("未添加配乐");
    if (!m_enabled) return qtTrId("配乐已禁用");
    if (m_state == State::Failed) return qtTrId("配乐均无法播放，请检查文件后重试");
    if (m_state == State::Finished) return qtTrId("配乐播放完毕");
    if (m_state == State::Stopped) return qtTrId("配乐已停止");
    if (!m_playing) return qtTrId("配乐已暂停");
    if (m_state == State::Loading) return qtTrId("正在加载配乐…");
    if (m_state == State::Playing) return qtTrId("正在播放配乐");
    return qtTrId("配乐已暂停");
}

void SlideshowMusicController::invalidatePlayback() {
    ++m_generation; // Invalidate before stop(), including synchronous emissions.
    m_active = false;
    m_ready = false;
    m_backend->stop();
}

void SlideshowMusicController::setPlaylist(const QStringList& paths) {
    if (m_state == State::Shutdown) return;
    const auto normalized = localPlaylist(paths);
    if (normalized == m_paths) return;
    invalidatePlayback();
    m_paths = normalized;
    m_failed.clear();
    m_index = -1;
    m_state = State::Stopped;
    updatePlayback();
    emit changed();
}

void SlideshowMusicController::setPlaying(bool playing) {
    if (m_state == State::Shutdown || m_playing == playing) return;
    m_playing = playing;
    updatePlayback();
    emit changed();
}

void SlideshowMusicController::setEnabled(bool enabled) {
    if (m_state == State::Shutdown || m_enabled == enabled) return;
    m_enabled = enabled;
    updatePlayback();
    emit changed();
}

void SlideshowMusicController::setLoop(bool loop) {
    if (m_state == State::Shutdown || m_loop == loop) return;
    m_loop = loop;
    emit changed();
}

void SlideshowMusicController::setVolume(int volume) {
    volume = qBound(0, volume, 100);
    if (m_state == State::Shutdown || m_volume == volume) return;
    m_volume = volume;
    m_backend->setVolume(volume);
    emit changed();
}

void SlideshowMusicController::setMuted(bool muted) {
    if (m_state == State::Shutdown || m_muted == muted) return;
    m_muted = muted;
    m_backend->setMuted(muted);
    emit changed();
}

void SlideshowMusicController::updatePlayback() {
    if (terminal()) return; // Repeated HUD state updates cannot restart a list.
    if (!m_enabled || !m_playing) {
        if (m_active) {
            m_backend->pause(m_generation);
            if (m_ready) m_state = State::Paused;
        }
    } else if (!m_active && !m_paths.isEmpty()) {
        beginTrack(0);
    } else if (m_active && m_ready) {
        m_backend->play(m_generation);
    }
}

void SlideshowMusicController::beginTrack(int index) {
    invalidatePlayback();
    m_index = index;
    m_active = true;
    m_state = State::Loading;
    m_backend->load(m_paths.at(index), m_generation);
}

void SlideshowMusicController::advance() {
    int next = m_index + 1;
    for (int visited = 0; visited < m_paths.size(); ++visited, ++next) {
        if (next >= m_paths.size()) {
            if (!m_loop) break;
            next = 0;
        }
        if (!m_failed.contains(next)) {
            beginTrack(next);
            return;
        }
    }
    invalidatePlayback();
    m_state = m_failed.size() == m_paths.size() ? State::Failed : State::Finished;
}

void SlideshowMusicController::receive(quint64 generation, SlideshowMusicBackend::Event event) {
    if (!m_active || terminal() || generation != m_generation) return;
    using Event = SlideshowMusicBackend::Event;
    switch (event) {
    case Event::Ready:
        if (m_ready) return;
        m_ready = true;
        m_state = State::Paused;
        if (m_enabled && m_playing) m_backend->play(m_generation);
        break;
    case Event::Playing:
        // A play acknowledgement may arrive after a user requested pause.
        if (!m_enabled || !m_playing) {
            m_backend->pause(m_generation);
            m_state = State::Paused;
        } else {
            m_state = State::Playing;
        }
        break;
    case Event::Paused:
        // Ignore a queued pause acknowledgement when play was requested again.
        if (!m_enabled || !m_playing) m_state = State::Paused;
        break;
    case Event::Ended:
        advance();
        break;
    case Event::Failed:
        m_failed.insert(m_index); // Never retry a bad track during looping.
        advance();
        break;
    }
    emit changed();
}

void SlideshowMusicController::stop() {
    if (m_state == State::Shutdown) return;
    invalidatePlayback();
    m_playing = false;
    m_index = -1;
    m_failed.clear();
    m_state = State::Stopped;
    emit changed();
}

void SlideshowMusicController::shutdown() {
    if (m_state == State::Shutdown) return;
    m_state = State::Shutdown;
    m_playing = false;
    invalidatePlayback();
    emit changed();
}

void SlideshowMusicController::retry() {
    if (m_state == State::Shutdown || m_paths.isEmpty()) return;
    invalidatePlayback();
    m_failed.clear();
    m_index = -1;
    m_state = State::Stopped;
    updatePlayback(); // Honor slideshow pause and the enabled preference.
    emit changed();
}

} // namespace janus::ui
