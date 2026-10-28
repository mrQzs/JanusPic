#pragma once

#include <QColor>
#include <QFrame>
#include <QTimer>

class QLabel;
class QSpacerItem;
class QToolButton;

namespace janus::ui {

// B2-10 后台任务卡:任务运行中切换使用模式时,浮在画布顶部居中——「批量处理正在后台运行」、
// 进度读数、「查看任务」和一条细进度条。到时自己收起(指针停在上面时先不收);任务结束即收。
class TaskCard final : public QFrame {
    Q_OBJECT
public:
    explicit TaskCard(QWidget* parent);

    void setTask(const QString& title, int done, int total, int etaSeconds);
    void popup(int timeoutMs);
    void dismiss();
    void setColors(const QColor& accent, const QColor& track, const QColor& trackEdge,
                   const QColor& fill);

signals:
    void viewRequested();   // 「查看任务」

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;

private:
    void place();
    void renderIcon();

    QLabel*      m_icon = nullptr;
    QLabel*      m_title = nullptr;
    QLabel*      m_readout = nullptr;
    QToolButton* m_view = nullptr;
    QSpacerItem* m_barSpace = nullptr;   // 进度条的位置(条自己画,不放部件,免得被全局 QSS 铺底)
    QTimer       m_timer;
    double       m_fraction = 0;
    QColor       m_accent, m_track, m_trackEdge, m_fill;
};

}  // namespace janus::ui
