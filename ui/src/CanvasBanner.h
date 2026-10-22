#pragma once

#include <QColor>
#include <QFrame>

class QLabel;
class QPushButton;

namespace janus::ui {

// 画布顶部的常驻提示条(设计稿 B3-12「源文件已被移除」):⚠ + 加粗一句 + 等宽路径 + 两个
// 去向(次要 + 主要)。问题解决前一直在;画布尺寸变化时保持顶部居中。
class CanvasBanner final : public QFrame {
    Q_OBJECT
public:
    explicit CanvasBanner(QWidget* parent);

    void present(const QString& text, const QString& path);
    void dismiss();
    void setIconColor(const QColor& color);
    void setTopInset(int inset);   // 顶部被查找栏占住时让到它下面

signals:
    void secondaryTriggered();
    void primaryTriggered();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QLabel*      m_icon = nullptr;
    QLabel*      m_text = nullptr;
    QLabel*      m_path = nullptr;
    QPushButton* m_secondary = nullptr;
    QPushButton* m_primary = nullptr;
    QColor       m_iconColor;
    int          m_topInset = 0;
};

}  // namespace janus::ui
