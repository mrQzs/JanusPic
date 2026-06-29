#pragma once

#include "AnnotationDoc.h"

#include <QImage>
#include <QPoint>
#include <QWidget>

// 标注画布：在底图上叠加渲染矢量标注文档（Document.flatten），
// 支持选工具拖拽绘制（矩形/椭圆/箭头/直线/画笔）、选择/移动/删除已有对象。
// 坐标在「图像像素」与「控件」之间映射；文档为外部所有，画布只改其内容。
namespace annotation {

class AnnotationCanvas final : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Select, Rect, Ellipse, Arrow, Line, Freehand, Text };

    AnnotationCanvas(Document* doc, QWidget* parent = nullptr);
    void setBase(const QImage& base);             // 底图（标注的画布与坐标基准）

    void setTool(Tool t)        { m_tool = t; }
    void setColor(QColor c)     { m_color = c; }
    void setLineWidth(int w)    { m_width = w > 1 ? w : 1; }
    void setFilled(bool on)     { m_filled = on; }
    Tool   tool()      const { return m_tool; }
    QColor color()     const { return m_color; }
    int    lineWidth() const { return m_width; }
    bool   filled()    const { return m_filled; }
    int    selectedId() const { return m_selected; }

    bool deleteSelected();                        // 删除当前选中对象
    void clearSelection();
    void selectId(int id);                        // 外部（图层表）设选中并高亮
    void addText(QPoint imagePoint, const QString& text, int fontPointSize);  // 文字工具落库

    QRect displayRect() const;                    // 底图在控件内的绘制矩形
    QPoint widgetToImage(QPoint pos) const;       // 控件坐标 → 图像像素（钳制图内）

signals:
    void documentChanged();
    void selectionChanged(int id);
    void textRequested(QPoint imagePoint);        // 文字工具点击：请宿主取文本

protected:
    void paintEvent(QPaintEvent*)        override;
    void mousePressEvent(QMouseEvent*)   override;
    void mouseMoveEvent(QMouseEvent*)    override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    Item makeItem(const QVector<QPoint>& pts) const;   // 按当前工具/样式构造对象
    void commitDrag(QPoint imageEnd);                  // 结束一次绘制，落库

    Document* m_doc;                               // 不拥有
    QImage    m_base;
    Tool      m_tool   = Tool::Rect;
    QColor    m_color  = QColor(220, 30, 30);
    int       m_width  = 3;
    bool      m_filled = false;

    bool            m_dragging = false;
    bool            m_moving   = false;            // Select 工具拖动选中对象
    int             m_selected = -1;
    QPoint          m_startImg;                    // 起点（图像坐标）
    QPoint          m_lastImg;                     // 上次移动点（移动增量用）
    QVector<QPoint> m_path;                        // 画笔路径（图像坐标）
    QPoint          m_curImg;                      // 当前拖拽终点（预览用）

    static constexpr int kMargin = 24;
};

}  // namespace annotation
