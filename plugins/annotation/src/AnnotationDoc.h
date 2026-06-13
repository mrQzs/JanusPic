#pragma once

#include <QColor>
#include <QImage>
#include <QList>
#include <QPoint>
#include <QString>
#include <QVector>

// P17 画笔标注：矢量对象模型 + 扁平化渲染。每个标注是独立对象，可命中选取、
// 移动、删除，按 z-order 叠放；flatten 把全部对象画到底图（QPainter）。
namespace annotation {

enum class Type { Line, Arrow, Rect, Ellipse, Freehand, Text };

struct Item {
    Type            type = Type::Rect;
    QVector<QPoint> points;          // Line/Arrow=2 端点；Rect/Ellipse=2 对角；Freehand=路径；Text=1 起点
    QColor          color = Qt::red;
    int             lineWidth = 2;
    double          opacity = 1.0;   // 0..1（马克笔用半透明）
    bool            filled = false;  // Rect/Ellipse 是否填充
    QString         text;            // Type::Text
    int             fontPointSize = 16;
};

// 标注文档：持有按 z 升序（后添加者在上）的对象列表，id 为稳定句柄。
class Document {
public:
    int  add(const Item& item);            // 返回稳定 id；置于最顶
    bool remove(int id);
    bool move(int id, const QPoint& delta);// 平移该对象全部点
    const Item* item(int id) const;        // 不存在返回 nullptr
    int  count() const noexcept;

    int  hitTest(const QPoint& p) const;   // 命中最顶层对象的 id，未命中返回 -1
    bool raiseToTop(int id);               // 置顶（z 最大）

    QList<int> idsByZ() const;             // 自底向上的 id 顺序
    QImage flatten(const QImage& base) const;  // 按 z 叠加渲染到底图副本

private:
    struct Entry { int id; Item item; };
    QList<Entry> m_entries;                // 末尾为最顶层
    int          m_nextId = 1;
};

}  // namespace annotation
