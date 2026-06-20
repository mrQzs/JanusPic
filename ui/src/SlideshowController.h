#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace janus::ui {

// 幻灯片定时/索引/播放逻辑（纯逻辑 + QTimer，无 UI）。可单测。
class SlideshowController : public QObject {
    Q_OBJECT
public:
    explicit SlideshowController(QObject* parent = nullptr);

    void start(const QStringList& paths, int startIndex);
    void stop();
    void setPlaying(bool on);
    void togglePlay();
    void next();         // 手动 +1（回绕，重置计时，不触发 finished）
    void previous();     // 手动 -1（回绕）
    void setIntervalSec(int sec);   // 钳 [1,60]
    void setLoop(bool on);

    bool    playing() const { return m_playing; }
    bool    loop() const { return m_loop; }
    int     intervalSec() const { return m_intervalSec; }
    int     index() const { return m_index; }
    int     count() const { return int(m_paths.size()); }
    QString currentPath() const;

    void advanceForTest() { advance(); }   // 测试：绕过真实计时驱动一次推进

signals:
    void indexChanged(int index, const QString& path);
    void playingChanged(bool on);
    void finished();     // 非循环到末张

private:
    void advance();      // timer 到点：+1；循环回绕 or 停 + finished
    void emitCurrent();
    void restartTimerIfPlaying();

    QStringList m_paths;
    int  m_index = 0;
    bool m_playing = true;
    bool m_loop = true;
    int  m_intervalSec = 5;
    QTimer* m_timer = nullptr;
};

}  // namespace janus::ui
