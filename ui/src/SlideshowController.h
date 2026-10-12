#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QTimer;

namespace janus::ui {

// 幻灯片定时/索引/播放逻辑（纯逻辑 + QTimer，无 UI）。可单测。
// P15 增强：播放顺序（顺序/随机洗牌）+ 当前张进度暴露（分段进度条用）。
class SlideshowController : public QObject {
    Q_OBJECT
public:
    enum class Order { Sequential, Shuffle };

    explicit SlideshowController(QObject* parent = nullptr);

    void start(const QStringList& paths, int startIndex);
    void stop();
    void setPlaying(bool on);
    void togglePlay();
    void next();         // 手动 +1（回绕，重置计时，不触发 finished）
    void previous();     // 手动 -1（回绕）
    void setIntervalSec(int sec);   // 钳 [1,60]
    void setLoop(bool on);
    // 随机顺序：以当前张为首洗牌其余；回到顺序则按自然索引继续。
    void setOrder(Order order);

    bool    playing() const { return m_playing; }
    bool    loop() const { return m_loop; }
    Order   order() const { return m_order; }
    int     intervalSec() const { return m_intervalSec; }
    int     index() const { return m_index; }
    int     count() const { return int(m_paths.size()); }
    QString currentPath() const;

    // 当前张已展示毫秒数（indexChanged 时归零；分段进度实时填充用）。
    qint64  slideElapsedMs() const { return m_slideClock.isValid()
                                          ? m_slideClock.elapsed() : 0; }
    // 播放序中的位置（乱序时为洗牌表游标，顺序时等于 index）。
    int     playOrderPos() const;

    void advanceForTest() { advance(); }   // 测试：绕过真实计时驱动一次推进

signals:
    void indexChanged(int index, const QString& path);
    void playingChanged(bool on);
    void finished();     // 非循环到播放序末张

private:
    void advance();      // timer 到点：+1；循环回绕 or 停 + finished
    void emitCurrent();
    void restartTimerIfPlaying();
    void rebuildShuffle(int firstIndex);   // 洗牌表：firstIndex 打头
    int  stepInOrder(int delta);           // 播放序内移动，返回新真实索引

    QStringList m_paths;
    int  m_index = 0;
    bool m_playing = true;
    bool m_loop = true;
    bool m_finished = false; // Natural end only; explicit navigation clears it.
    int  m_intervalSec = 5;
    Order m_order = Order::Sequential;
    QVector<int> m_shuffle;   // 乱序播放表（真实索引序列）
    int  m_orderPos = 0;      // 播放序游标（Shuffle 时指向 m_shuffle）
    QTimer* m_timer = nullptr;
    QElapsedTimer m_slideClock;
};

}  // namespace janus::ui
