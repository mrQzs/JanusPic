#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QPushButton;

namespace janus::ui {

// 缩略图大小选择器:紧凑步进器「[−] NN px [+]」,对齐设计稿坞控制条右侧。
// setSize 静默更新显示(供外部尺寸变化回灌,不触发回环);−/+ 按 step 调整并发 sizeChanged。
// 自适应:按钮/标签按字体度量自适应,随 DPI/字号缩放,不写死像素。
class ThumbSizeSelector final : public QWidget {
    Q_OBJECT
public:
    ThumbSizeSelector(int minPx, int maxPx, int stepPx, QWidget* parent = nullptr);

    int     size()     const { return m_size; }
    QString sizeText() const;            // "NN px"
    void    setSize(int px);             // 静默:钳制并更新显示,不发信号

signals:
    void sizeChanged(int px);            // 仅 −/+ 用户调整时发

private:
    void applySize(int px, bool emitSignal);

    int m_min, m_max, m_step, m_size;
    QPushButton* m_dec   = nullptr;
    QPushButton* m_inc   = nullptr;
    QLabel*      m_label = nullptr;
};

}  // namespace janus::ui
