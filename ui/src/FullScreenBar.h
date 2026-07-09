#pragma once

#include <QString>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QToolButton;

namespace janus::ui {

// 全屏悬浮控制条:对齐设计稿 .fs-bar(z 层级 --z-toolbar-float)。
// 底部居中胶囊,HUD 半透明深底 + 发丝描边;上一张|页码|下一张 ‖ 适应|实际
// ‖ 旋转|信息 ‖ 退出全屏。仅全屏时由 MainWindow 显示。
// 自适应:按钮边长/边距按字高派生,随 DPI/字号缩放,不写死像素。
class FullScreenBar final : public QWidget {
    Q_OBJECT
public:
    explicit FullScreenBar(QWidget* parent);

    void    setCount(int current, int total);   // 1-based;无图传 0,显示占位横线
    QString countText() const;                  // 页码文本(测试/无障碍用)
    void    relayout();                         // 依父几何贴底居中(父 resize 时调)

signals:
    void prevRequested();
    void nextRequested();
    void fitRequested();
    void actualRequested();
    void rotateRequested();
    void infoRequested();
    void exitRequested();

protected:
    void paintEvent(QPaintEvent* e) override;   // 胶囊底 + 发丝描边
    void changeEvent(QEvent* e) override;       // 字体变化重算尺寸/重渲图标
    bool event(QEvent* e) override;             // DevicePixelRatioChange 重渲图标(F16/P58)

private:
    QToolButton* addButton(const QString& iconId, const QString& tip,
                           const QString& name, QHBoxLayout* row);
    void addSeparator(QHBoxLayout* row);
    void relayoutMetrics();                     // 按字高派生按钮/图标/边距

    QLabel* m_count = nullptr;
    QList<QToolButton*> m_buttons;              // 重渲图标用(按加入序对应 m_iconIds)
    QStringList m_iconIds;
};

}  // namespace janus::ui
