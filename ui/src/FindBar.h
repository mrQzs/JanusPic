#pragma once

#include <QFrame>
#include <QPointer>

class QLabel;
class QLineEdit;
class QToolButton;

namespace janus::ui {

class SegmentedControl;

// 查找文件名栏(设计稿 B2-05):浮在画布顶上的一条,不进主窗口布局,开关时画布不
// 重排、图片不重新适应。输入即过滤;Enter 下一个、Shift+Enter 上一个、Esc 关闭。
// 键位说明只进读屏描述与提示(AGENTS.md 规则 6)。
class FindBar final : public QFrame {
    Q_OBJECT
public:
    enum class Tone { Normal, Warning, Danger };

    explicit FindBar(QWidget* parent);
    ~FindBar() override;

    QLineEdit* edit() const { return m_edit; }
    SegmentedControl* modes() const { return m_modes; }
    QLabel* countLabel() const { return m_count; }

    // 计数:「命中 / 总数」;无匹配用警示色、无效正则用危险色。空串清空。
    void setCount(const QString& text, Tone tone = Tone::Normal);
    // 贴在 host(父窗口坐标,一般是画布)顶边,与之同宽。
    void placeOver(const QRect& host);

signals:
    void stepRequested(int direction);   // +1 下一个,-1 上一个
    void closeRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void retint();
    void fitToWidth();   // 窄窗口收起匹配方式分段
    void syncShadow();

    QFrame*           m_field = nullptr;
    QLabel*           m_searchIcon = nullptr;
    QLineEdit*        m_edit = nullptr;
    SegmentedControl* m_modes = nullptr;
    QLabel*           m_count = nullptr;
    QToolButton*      m_prev = nullptr;
    QToolButton*      m_next = nullptr;
    QToolButton*      m_close = nullptr;
    QPointer<QWidget> m_shadow;           // 父窗口里紧贴下缘的投影条(不挡鼠标)
};

}  // namespace janus::ui
