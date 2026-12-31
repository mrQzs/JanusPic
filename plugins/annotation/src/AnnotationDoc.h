#pragma once

#include <QColor>
#include <QImage>
#include <QList>
#include <QPoint>
#include <QString>
#include <QVector>

// P21 标注：矢量对象模型 + 扁平化渲染。每个标注是独立对象，可命中选取、
// 移动、删除、逐层显隐，按 z-order 叠放；flatten 把全部可见对象画到底图。
namespace annotation {

// 设计稿 11 工具中的可落库对象（选择/移动不产生对象）。
enum class Type {
    Line, Arrow, Rect, Ellipse, Freehand, Text,
    Highlight,     // 高亮：正片叠底半透明矩形（马克笔）
    Callout,       // 气泡标注：标题 + 描述 + 指向尾巴
    StepNumber,    // 步骤序号：自动递增圆徽
    Blur,          // 遮挡/模糊：矩形区域柔化或纯色盖住(见 BlurMode)
};

// B4-03 遮挡/模糊/马赛克的「方式」:模糊=柔化底图;遮挡=墨色实块;马赛克=网格像素化。
enum class BlurMode { Blur, Cover, Mosaic };

// 箭头端点（设计稿 capSeg：单向 / 双向 / 无）。
enum class ArrowCap { Single, Both, None };

// 填充（设计稿 fillSeg：无 / 半透明 / 实色），矩形/椭圆用。
enum class FillMode { None, Translucent, Solid };

struct Item {
    Type            type = Type::Rect;
    QVector<QPoint> points;          // Line/Arrow=2 端点；Rect/Ellipse/Highlight/Blur=2 对角；Freehand=路径；Text/StepNumber=1 起点；Callout=[放置点, 尾巴目标]
    QColor          color = QColor(0x2e, 0xa8, 0xd8);
    int             lineWidth = 3;
    double          opacity = 1.0;   // 0..1
    FillMode        fillMode = FillMode::None;
    QString         text;            // Text 内容 / Callout 标题
    QString         text2;           // Callout 描述行
    int             fontPointSize = 16;
    bool            textBackplate = true;   // 文字底色板（设计默认勾选）
    ArrowCap        arrowCap = ArrowCap::Single;
    int             number = 1;      // StepNumber 序号
    BlurMode        blurMode = BlurMode::Blur;
    int             blurStrength = 12;   // 模糊半径或马赛克块大小(1..64),遮挡不用
    bool            smooth = false;      // Catmull-Rom 样条平滑(M2 矢量画笔)
    bool            highlightStroke = false; // 路径式荧光笔描边
    bool            visible = true;  // 图层眼睛
};

// 标注文档：持有按 z 升序（后添加者在上）的对象列表，id 为稳定句柄。
class Document {
public:
    int  add(const Item& item);            // 返回稳定 id；置于最顶
    bool remove(int id);
    bool move(int id, const QPoint& delta);// 平移该对象全部点
    const Item* item(int id) const;        // 不存在返回 nullptr
    Item*       mutableItem(int id);       // 样式联动选中项用；不存在返回 nullptr
    int  count() const noexcept;

    bool setVisible(int id, bool on);      // 图层显隐；隐藏对象不渲染不命中
    int  maxStepNumber() const;            // 已有步骤序号最大值（自动递增用）

    int  hitTest(const QPoint& p) const;   // 命中最顶层可见对象的 id，未命中 -1
    bool raiseToTop(int id);               // 置顶（z 最大）

    QList<int> idsByZ() const;             // 自底向上的 id 顺序
    QImage flatten(const QImage& base) const;  // 可见对象按 z 叠加渲染到底图副本

private:
    struct Entry { int id; Item item; };
    QList<Entry> m_entries;                // 末尾为最顶层
    int          m_nextId = 1;
};

}  // namespace annotation
