#pragma once

#include "MosaicEngine.h"

#include <QImage>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QVector>

// 马赛克工作台纯逻辑模型（无 Qt Widget 依赖）：管理多个矩形打码选区
// （归一化于图像空间）、风格与强度，负责增删/移动选区、像素矩形映射，
// 以及把所有选区依次合成到源图（对标 CropRotateModel 套路）。
namespace mosaic {

class MosaicModel {
public:
    struct Region {
        int    id;
        QRectF box;   // 归一化 [0,1]，图像空间(Brush 为笔画包围盒)
        Shape  shape = Shape::Rect;   // P15:矩形/椭圆;C3:画笔
        // C3 Brush:归一化笔画点列 + 归一化笔刷半径(相对图宽)。
        QVector<QPointF> strokeNorm;
        double radiusNorm = 0.0;
    };

    explicit MosaicModel(QSize imageSize = QSize());

    void  setImageSize(QSize size);
    QSize imageSize() const { return m_src; }

    // 增加一个归一化选区（钳制到 [0,1] 且不小于最小尺寸），返回新 id；过小返回 -1。
    int  addRegion(QRectF boxNorm, Shape shape = Shape::Rect);
    // C3:画笔区域(归一化点列 + 相对图宽半径)。空点列返回 -1;
    // box 取笔画包围盒(含半径外扩)供命中/角标定位。
    int  addBrushRegion(const QVector<QPointF>& strokeNorm, double radiusNorm);
    bool moveRegion(int id, QPointF deltaNorm);   // 平移并钳制到边界
    bool removeRegion(int id);
    void clear();
    // 片10c:整体替换区域列表(撤销/重做恢复);nextId 越过现存最大 id,
    // 恢复后新建区域不与旧 id 冲突。
    void setRegions(const QVector<Region>& regions);

    const QVector<Region>& regions() const { return m_regions; }
    int   count() const { return int(m_regions.size()); }
    // 选区映射到像素矩形（钳制图内）。pixelRect 用存储的 imageSize；
    // pixelRectFor 用显式尺寸——compose 据此按实际源图映射，免受 m_src 失同步影响。
    QRect pixelRect(const Region& r) const;
    static QRect pixelRectFor(const QRectF& boxNorm, QSize size);
    const Region* regionAt(int id) const;

    Style style()    const { return m_style; }
    int   strength() const { return m_strength; }
    void  setStyle(Style s)      { m_style = s; }
    void  setStrength(int s)     { m_strength = s > 1 ? s : 1; }
    // P15 扩容:羽化/纯色/新建形状。
    int    feather() const { return m_feather; }
    void   setFeather(int f) { m_feather = qBound(0, f, 40); }
    QColor solidColor() const { return m_solidColor; }
    void   setSolidColor(const QColor& c) { if (c.isValid()) m_solidColor = c; }
    Shape  drawShape() const { return m_drawShape; }
    void   setDrawShape(Shape s) { m_drawShape = s; }
    // C3:画笔半径(像素,UI 滑杆;compose 换算按图宽归一化存入区域)。
    int    brushRadiusPx() const { return m_brushRadiusPx; }
    void   setBrushRadiusPx(int px) { m_brushRadiusPx = qBound(4, px, 200); }

    // 把所有选区依次施加到源图；无选区或空图返回源图拷贝（空图返回空图）。
    QImage compose(const QImage& src) const;

    static constexpr double kMinFrac = 0.02;      // 选区最小边（归一化）

private:
    QSize           m_src;
    QVector<Region> m_regions;
    int             m_nextId  = 1;
    Style           m_style   = Style::PixelBlock;
    int             m_strength = 12;
    int             m_feather  = 0;
    QColor          m_solidColor = Qt::black;
    Shape           m_drawShape = Shape::Rect;
    int             m_brushRadiusPx = 16;   // C3
};

}  // namespace mosaic
