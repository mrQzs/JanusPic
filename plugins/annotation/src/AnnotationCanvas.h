#pragma once

#include "AnnotationDoc.h"

#include <QImage>
#include <QPoint>
#include <QWidget>

// 标注画布：在底图上叠加渲染矢量标注文档（Document.flatten），
// 支持工具拖拽绘制（矩形/椭圆/箭头/直线/画笔/高亮/遮挡）、单击放置
// （文字/气泡/步骤序号）、选择/移动/删除已有对象。
// 坐标在「图像像素」与「控件」之间映射；文档为外部所有，画布只改其内容。
namespace annotation {

class AnnotationCanvas final : public QWidget {
    Q_OBJECT
public:
    // 设计稿 11 工具（快捷键 V/A/L/R/O/P/H/T/C/N/B 由宿主绑定）。
    enum class Tool {
        Select, Arrow, Line, Rect, Ellipse, Freehand,
        Highlight, Text, Callout, StepNumber, Blur,
    };

    AnnotationCanvas(Document* doc, QWidget* parent = nullptr);
    void setBase(const QImage& base);             // 底图（标注的画布与坐标基准）

    void setTool(Tool t)             { m_tool = t; }
    void setColor(QColor c)          { m_color = c; }
    void setLineWidth(int w)         { m_width = w > 1 ? w : 1; }
    void setOpacity(double o)        { m_opacity = qBound(0.1, o, 1.0); }
    void setFillMode(FillMode m)     { m_fillMode = m; }
    void setArrowCap(ArrowCap c)     { m_arrowCap = c; }
    void setFontPointSize(int s)     { m_fontSize = qBound(8, s, 96); }
    void setTextBackplate(bool on)   { m_textBackplate = on; }
    void setBlurMode(BlurMode m)     { m_blurMode = m; }
    void setBlurStrength(int s)      { m_blurStrength = qBound(1, s, 25); }
    Tool     tool()          const { return m_tool; }
    QColor   color()         const { return m_color; }
    int      lineWidth()     const { return m_width; }
    double   opacity()       const { return m_opacity; }
    FillMode fillMode()      const { return m_fillMode; }
    ArrowCap arrowCap()      const { return m_arrowCap; }
    int      fontPointSize() const { return m_fontSize; }
    bool     textBackplate() const { return m_textBackplate; }
    BlurMode blurMode()      const { return m_blurMode; }
    int      blurStrength()  const { return m_blurStrength; }
    int      selectedId()    const { return m_selected; }

    bool deleteSelected();                        // 删除当前选中对象
    void clearSelection();
    void selectId(int id);                        // 外部（图层表）设选中并高亮
    void addText(QPoint imagePoint, const QString& text, int fontPointSize);
    // 气泡标注落库（宿主取得标题/描述后回调）。
    void addCallout(QPoint imagePoint, const QString& title, const QString& desc);

    QRect displayRect() const;                    // 底图在控件内的绘制矩形
    QPoint widgetToImage(QPoint pos) const;       // 控件坐标 → 图像像素（钳制图内）

signals:
    void documentChanged();
    void selectionChanged(int id);
    void textRequested(QPoint imagePoint);        // 文字工具点击：请宿主取文本
    void calloutRequested(QPoint imagePoint);     // 气泡工具点击：请宿主取标题/描述
    void editItemRequested(int id);               // 双击已有文字/气泡对象：请宿主改字

protected:
    void paintEvent(QPaintEvent*)              override;
    void mousePressEvent(QMouseEvent*)         override;
    void mouseMoveEvent(QMouseEvent*)          override;
    void mouseReleaseEvent(QMouseEvent*)       override;
    void mouseDoubleClickEvent(QMouseEvent*)   override;

private:
    Item makeItem(const QVector<QPoint>& pts) const;   // 按当前工具/样式构造对象
    void commitDrag(QPoint imageEnd);                  // 结束一次绘制，落库

    Document* m_doc;                               // 不拥有
    QImage    m_base;
    Tool      m_tool   = Tool::Arrow;              // 设计默认工具：箭头
    QColor    m_color  = QColor(0x2e, 0xa8, 0xd8); // 设计默认色板选中：蓝
    int       m_width  = 3;
    double    m_opacity = 1.0;
    FillMode  m_fillMode = FillMode::None;
    ArrowCap  m_arrowCap = ArrowCap::Single;
    int       m_fontSize = 22;                     // 设计字号滑杆 reset 22
    bool      m_textBackplate = true;
    BlurMode  m_blurMode = BlurMode::Blur;
    int       m_blurStrength = 12;

    bool            m_dragging = false;
    bool            m_moving   = false;            // Select 工具拖动选中对象
    bool            m_moved    = false;            // 本次拖拽是否实际位移
    int             m_selected = -1;
    QPoint          m_startImg;                    // 起点（图像坐标）
    QPoint          m_lastImg;                     // 上次移动点（移动增量用）
    QVector<QPoint> m_path;                        // 画笔路径（图像坐标）
    QPoint          m_curImg;                      // 当前拖拽终点（预览用）

    static constexpr int kMargin = 24;
};

}  // namespace annotation
