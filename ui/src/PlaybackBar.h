#pragma once

#include <QColor>
#include <QWidget>

class QLabel;
class QToolButton;

namespace janus::uikit {
class JanusSlider;
}

namespace janus::ui {

class AnimPlaybackController;
class SegmentedControl;

// F18 HUD 片3:动图底部控制条(设计 动图播放.dc #playbar)。骨架仿
// CompareBar:viewport 子控件 + HUD 玻璃胶囊自绘 + 贴底居中 relayout;
// 三角接线——纯 UI 前端发请求信号 → MainWindow 转调统一控制器 →
// 控制器状态信号回来 syncFrom() 防回环。**不持有控制器指针**(适配器
// 随播放体销毁,消费方靠 ImageView::animationChanged 收敛)。
// 构成:scrub 帧进度(JanusSlider 派生:帧刻度 ≤72 + 悬停帧号气泡,
// 按下即请求暂停)/ transport 五键(首帧・上一帧・播放/暂停・下一帧・
// 末帧,播放键实心白圆)/ 帧・时间读数(mono)/ 速度三段(0.5×/1×/2×)
// / 循环钮 / 导出当前帧。深底固定暗色域,尺寸按字高派生。
class PlaybackBar final : public QWidget {
    Q_OBJECT
public:
    explicit PlaybackBar(QWidget* parent = nullptr);

    // 从控制器拉取全量状态(帧号/帧数/态/速度/循环;未知帧数禁 scrub)。
    // ctrl 只读且不留存;nullptr 等价复位。
    void syncFrom(const AnimPlaybackController* ctrl);
    // B3-06:浮层强调色(播放键、帧号、倍速选中、滑轨填充、循环开)与其上的深色字,随主题。
    void setAccent(const QColor& accent, const QColor& ink);
    void relayout();   // 贴底居中(viewport resize 时由宿主调)

signals:
    void playToggleRequested();
    void seekRequested(int frame);
    void stepRequested(int direction);    // -1 上一帧 / +1 下一帧
    void firstFrameRequested();
    void lastFrameRequested();
    void speedPercentRequested(int percent);
    void loopToggleRequested(bool on);
    void exportFrameRequested();
    void scrubPressed();                  // 按下即暂停(设计语义)

protected:
    void paintEvent(QPaintEvent*) override;   // HUD 玻璃胶囊底

private:
    class ScrubSlider;
    void applyMetrics();   // 字高派生几何(FontChange 时宿主重调 relayout)

    ScrubSlider* m_scrub = nullptr;
    QToolButton* m_first = nullptr;
    QToolButton* m_stepBack = nullptr;
    QToolButton* m_play = nullptr;
    QToolButton* m_stepFwd = nullptr;
    QToolButton* m_last = nullptr;
    QLabel*      m_frameLabel = nullptr;   // 「帧 N / T」
    QLabel*      m_timeLabel = nullptr;    // 「x.xs / y.ys」(不可知则隐)
    SegmentedControl* m_speedSeg = nullptr;
    QToolButton* m_loop = nullptr;
    QToolButton* m_export = nullptr;
    bool m_playingIconShown = false;   // 播放键图标缓存态(减少重渲)
    int  m_lastSpeedIdx = 1;
    QColor m_accent{0x52, 0xE4, 0xFC};   // B3-06 浮层强调色
    QColor m_ink{0x06, 0x22, 0x2B};
    QLabel* m_hint = nullptr;   // 片5:键位提示丸(#kbdHint,浮于条上方)
};

}  // namespace janus::ui
