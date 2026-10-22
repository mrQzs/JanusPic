#pragma once

#include <QColor>
#include <QFrame>
#include <QTimer>

class QLabel;
class QToolButton;

namespace janus::ui {

// 画布底部居中的短提示(设计稿 B2-10「已切换到…  撤销」):✓ + 一句话 + 一个文字操作。
// 不抢焦点、不是弹出窗口;约 4 秒后自己收起,指针停在上面时不收。
// 浮在画布视口里,贴底时让开播放条 / 对比条 / 全屏控制条(setBottomInset)。
class CanvasToast final : public QFrame {
    Q_OBJECT
public:
    explicit CanvasToast(QWidget* parent);

    void popup(const QString& text, const QString& action = {});
    // B4-08:文字后跟一段等宽说明(文件名),可带第二个文字操作。
    void popup(const QString& text, const QString& detail, const QString& action,
               const QString& secondaryAction);
    void setIconId(const QString& iconId);   // 默认 check;「保存中」用 clock
    void dismiss();
    void setBottomInset(int inset);          // 底部被其它浮条占住的高度
    void setTimeout(int ms) { m_timeoutMs = ms; }
    void setIconColor(const QColor& color);  // ✓ 的颜色(主题 success)

signals:
    void actionTriggered();
    void secondaryTriggered();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;

private:
    void place();
    void renderIcon();
    void onTimeout();

    QLabel*      m_icon = nullptr;
    QLabel*      m_text = nullptr;
    QLabel*      m_detail = nullptr;
    QToolButton* m_action = nullptr;
    QToolButton* m_action2 = nullptr;
    QString      m_iconId = QStringLiteral("check");
    QTimer       m_timer;
    QColor       m_iconColor;
    int          m_inset = 0;
    int          m_timeoutMs = 4000;
};

}  // namespace janus::ui
