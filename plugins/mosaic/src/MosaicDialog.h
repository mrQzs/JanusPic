#pragma once

#include "MosaicModel.h"

#include <QDialog>
#include <QVector>
#include <QImage>
#include <QWidget>

class QLabel;
class QListWidget;
class QSlider;
class QPushButton;
class QAbstractButton;
class QButtonGroup;

namespace mosaic {

// 画布：渲染源图 + 各选区的实时打码预览,空白处拖拽新建矩形选区、框内拖拽移动、
// 右上角标删除。命中查询 regionIdAt 对外暴露便于测试。
class MosaicCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit MosaicCanvas(MosaicModel* model, QWidget* parent = nullptr);
    void setImage(const QImage& img);

    QRect displayRect() const;                            // 图像在控件内的绘制矩形
    QRect regionRectInWidget(const QRectF& boxNorm) const;
    int   regionIdAt(QPoint pos, bool* onDelete = nullptr) const;  // 命中的选区 id，无则 -1

signals:
    void regionsChanged();

protected:
    void paintEvent(QPaintEvent*)        override;
    void mousePressEvent(QMouseEvent*)   override;
    void mouseMoveEvent(QMouseEvent*)    override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    QRect deleteZone(const QRect& regionRect) const;
    QPointF toNorm(QPoint widgetPos) const;               // 控件坐标 → 归一化图像坐标

    MosaicModel* m_model;                                 // 不拥有
    QImage       m_image;
    bool   m_drawing  = false;
    QPoint m_drawStart;
    QPoint m_drawCur;
    QVector<QPointF> m_strokeNorm;   // C3:画笔录制(归一化点列)
    int    m_moveId   = -1;
    QPoint m_last;
    static constexpr int kMargin = 24;
    static constexpr int kDelete = 18;                    // 删除角标边长
};

// 马赛克工作台（模态大对话框）：画布 + 右栏（风格/强度/计数/清空）+ 页脚。
// 取源图，accept 后调用方读 result()。不依赖 ICoreContext。
class MosaicDialog final : public QDialog {
    Q_OBJECT
public:
    explicit MosaicDialog(const QImage& source, int initialStrength = 12,
                          QWidget* parent = nullptr);

    QImage result() const { return m_result; }
    MosaicModel*  model()  { return &m_model; }
    MosaicCanvas* canvas() { return m_canvas; }

    // 片5 B3 铺开:「应用并另存为…」按下并 accept 后为真,插件据此
    // publish save-as.requested(裁剪/调色/滤镜同范式)。
    bool saveAsRequested() const { return m_saveAsRequested; }

private:
    void refreshReadouts();
    void applyAndAccept();
    void clearAll();

    MosaicModel   m_model;
    QImage        m_source;
    QImage        m_result;
    MosaicCanvas* m_canvas   = nullptr;
    QSlider*      m_strength = nullptr;
    QButtonGroup* m_styleGrp = nullptr;
    QLabel*       m_strLabel = nullptr;
    QLabel*       m_count    = nullptr;
    QListWidget*  m_regionList = nullptr;   // P15:已打码区域列表
    bool          m_saveAsRequested = false;   // 片5:B3 另存意图
};

}  // namespace mosaic
