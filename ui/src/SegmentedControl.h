#pragma once

#include <QStringList>
#include <QWidget>

class QButtonGroup;
class QHBoxLayout;

namespace janus::ui {

// 分段控件:一排互斥的可选按钮(对齐设计稿 .seg),如 子串/通配符/正则。
// 自适应:按钮按文本+样式内边距自动定宽(随字体/DPI 缩放),不写死像素;
// 选中段经全局主题 QSS(janusSegment 属性)取强调色。
class SegmentedControl final : public QWidget {
    Q_OBJECT
public:
    explicit SegmentedControl(QWidget* parent = nullptr);

    void setSegments(const QStringList& labels);   // 重建按钮;默认选中第 0 段
    int  count()        const;
    int  currentIndex() const;
    void setCurrentIndex(int index);               // 越界忽略;-1=清除选中;变化时发 currentIndexChanged
    // 段级禁用(设置窗片3b:如无 libexif 时「保留拍摄参数」段不可点)。
    void setSegmentEnabled(int index, bool enabled);
    bool isSegmentEnabled(int index) const;        // 越界返回 false

signals:
    void currentIndexChanged(int index);

private:
    QButtonGroup* m_group   = nullptr;
    QHBoxLayout*  m_layout  = nullptr;
    int           m_current = -1;   // 当前索引(信号去重的真相源)
};

}  // namespace janus::ui
