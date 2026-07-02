#pragma once

#include <QImage>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>

// 裁剪/旋转工作台的纯逻辑模型（无 Qt Widget 依赖）：
// 持有裁剪框（归一化于"朝向后"图像空间）、比例约束、校正角、90°旋转与翻转状态，
// 负责手柄拖拽几何、尺寸/比例/占比读数、源像素裁剪矩形映射，以及最终像素合成。
// 视图层只读它的派生量并把交互转成 dragBy/setXXX 调用（对标 DualPageController 模式）。
namespace geometry {

class CropRotateModel {
public:
    // 拖拽抓手：移动整框，或拉动某条边/某个角。
    enum class Grip { Move, Left, Right, Top, Bottom,
                      TopLeft, TopRight, BottomLeft, BottomRight };

    explicit CropRotateModel(QSize imageSize = QSize());

    void  setImageSize(QSize size);          // 原始源图尺寸（未旋转）
    QSize imageSize()    const { return m_src; }
    QSize orientedSize() const;              // 应用 90° 旋转后的图像尺寸（90/270 换边）

    // ---- 裁剪框（归一化 [0,1]，位于朝向后图像空间）----
    QRectF box() const { return m_box; }
    QRect  cropRect()      const;            // 源像素矩形（钳制到图内，至少 1px）
    QSize  cropPixelSize() const { return cropRect().size(); }
    int    areaPercent()   const;            // 裁剪框占朝向后图像面积百分比（四舍五入）
    QString ratioText()    const;            // 形如 "3 : 2"，命中常见比例时用规范写法

    // 按归一化位移拖动抓手；honor 最小尺寸、边界钳制、比例锁定。
    void dragBy(Grip grip, QPointF deltaNorm);

    // ---- 比例约束 ----
    bool   ratioLocked() const { return m_ratioLocked; }
    double ratio()       const { return m_ratio; }   // 锁定时的像素 w/h
    void setFreeRatio();                     // 解除约束
    void setFixedRatio(double widthOverHeight);   // 指定像素比并居中重排裁剪框
    void lockCurrentRatio();                 // 锁定为当前裁剪框比例
    void useOriginalRatio();                 // 锁定为朝向后整图比例

    // ---- 拉直 / 旋转 / 翻转 ----
    double angle()   const { return m_angle; }    // 校正角，度，[-45,45]
    int    rot90()   const { return m_rot90; }    // 0/90/180/270，顺时针
    bool   flipH()   const { return m_flipH; }
    bool   flipV()   const { return m_flipV; }
    void setAngle(double degrees);           // 钳制到 [-45,45]
    void rotateClockwise();                  // +90°
    void rotateCounterClockwise();           // -90°
    void flipHorizontal();
    void flipVertical();
    QString angleText() const;               // 形如 "+1.5°"

    void reset();                            // 复位裁剪框/比例/角度/旋转/翻转

    // ---- 撤销/重做快照(P11 底栏;全量字段,对话框侧持栈) ----
    struct Snapshot {
        QRectF box;
        bool   ratioLocked;
        double ratio;
        double angle;
        int    rot90;
        bool   flipH;
        bool   flipV;
        bool operator==(const Snapshot& o) const {
            return box == o.box && ratioLocked == o.ratioLocked
                   && qFuzzyCompare(ratio + 1.0, o.ratio + 1.0)
                   && qFuzzyCompare(angle + 100.0, o.angle + 100.0)
                   && rot90 == o.rot90 && flipH == o.flipH && flipV == o.flipV;
        }
    };
    Snapshot snapshot() const;
    void restore(const Snapshot& s);

    // 合成最终像素：rot90 → 翻转 → 校正角 → 裁剪。空图或合成失败返回空图。
    // angle==0 路径不依赖 OpenCV；angle!=0 需任意角旋转支持，不可用时忽略角度。
    QImage compose(const QImage& src) const;

    // 默认/复位用的裁剪框（对标设计稿 8%/10%/84%/80%）。
    static QRectF defaultBox() { return QRectF(0.08, 0.10, 0.84, 0.80); }

private:
    void applyRatioToBox();                  // 以当前 ratio 居中重排裁剪框
    void clampBox();                         // 钳制到 [0,1] 且不小于最小尺寸

    QSize  m_src;
    QRectF m_box        = defaultBox();
    bool   m_ratioLocked = false;
    double m_ratio       = 1.0;              // 像素 w/h，仅锁定时有效
    double m_angle       = 0.0;
    int    m_rot90       = 0;
    bool   m_flipH       = false;
    bool   m_flipV       = false;

    static constexpr double kMinFrac = 0.06;   // 裁剪框最小边（归一化）
};

}  // namespace geometry
