#pragma once

#include <QPoint>
#include <QString>
#include <QVector>
#include <QColor>
#include <QWidget>

class QLabel;
class QTimer;

namespace janus::ui {

// F35 片3:手势反馈覆盖层(设计 T4)——viewport 透明子件,纯呈现零业务。
//
// 三元素:①轨迹(青→品红渐变折线,宽 4 圆头,头部品红点;点上限 4096
// 丢最老);②实时 HUD(底部中:方向箭头串〔匹配青/未识别灰〕+ 动作名);
// ③确认 pop(中心:动作图标+名,1.1s 自隐)。release 后轨迹 300ms 渐隐。
// setBottomInset:全屏/播放工具条让位(真实几何由 MainWindow 喂,一审中6)。
// z 契约:各 bar 恒在本件之上(宿主侧保证)。
class GestureOverlay final : public QWidget {
    Q_OBJECT
public:
    explicit GestureOverlay(QWidget* parent = nullptr);

    void beginStroke(const QPoint& p);
    // seqText 为当前方向序列("RU",空=未达首段→HUD 隐);matched 决定
    // 箭头配色与动作行文案(false → 「未识别手势」)。
    void extendStroke(const QPoint& p, const QString& seqText,
                      const QString& actionName, bool matched);
    void finishMatched(const QString& iconId, const QString& actionName);
    void finishFaded();     // 未识别:无 pop,轨迹淡出
    void cancelStroke();    // 立即全清(UngrabMouse/失活等,§6-6)

    void setBottomInset(int px);
    // B3-08:浮层强调色(轨迹、识别出的方向块、结果图标)与方向块上的深色字,随主题。
    void setAccent(const QColor& accent, const QColor& ink);
    void setTimingsForTest(int popMs, int fadeStepMs);   // 缩 1.1s/30ms 步进
    int  trailPointCountForTest() const { return m_trail.size(); }
    QPoint trailFarthestForTest() const { return m_trailFarthest; }   // 渐变轴

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    void repositionHud();
    void repositionPop();
    void startFade();
    static QString arrowsFor(const QString& seqText);   // "RU"→"→ ↑"

    QVector<QPoint> m_trail;
    QPoint  m_trailFarthest;          // 距首点最远点(增量维护,渐变轴)
    qint64  m_trailFarthestDist2 = 0;
    qreal   m_trailOpacity = 1.0;
    int     m_bottomInset  = 0;
    int     m_popMs        = 1100;
    int     m_fadeStepMs   = 30;
    void rebuildChips(const QString& seqText, bool matched);

    QWidget* m_hud       = nullptr;
    QWidget* m_hudChips  = nullptr;   // B3-08:方向块一行
    QString  m_chipsKey;              // 方向块内容变了才重建
    QColor   m_accent{0x52, 0xE4, 0xFC};
    QColor   m_ink{0x06, 0x22, 0x2B};
    QLabel*  m_hudSeq    = nullptr;
    QLabel*  m_hudAction = nullptr;
    QWidget* m_pop       = nullptr;
    QLabel*  m_popIcon   = nullptr;
    QLabel*  m_popLabel  = nullptr;
    QTimer*  m_popTimer  = nullptr;   // 可重启成员(F14 教训:不可取消的
    QTimer*  m_fadeTimer = nullptr;   // singleShot 会跨轮误清)
};

}  // namespace janus::ui
