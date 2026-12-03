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

    // 片10c:三态视图(0 原图/1 对比/2 结果+交互)。非结果态只读查看,
    // 圈选/移动/删除交互仅结果态开放。
    void setViewMode(int mode);
    int  viewMode() const { return m_viewMode; }
    // 取消在飞交互(切出结果态/撤销重做恢复后调用,防拖拽残态提交)。
    void cancelInteraction();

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
    QImage       m_scaled;    // 按显示尺寸缓存的缩放图(尺寸不变不重算,规则 5)
    int    m_viewMode = 2;   // 片10c:三态(默认结果)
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

protected:
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    void refreshReadouts();
    void updateStyleRows();    // B4-04:按形状 / 风格显示对应参数行
    void applyAndAccept();
    void clearAll();
    // 片10c:区域列表快照撤销/重做(regionsChanged 防抖压栈)。
    void pushUndoSnapshot();
    void undo();
    void redo();

    MosaicModel   m_model;
    QImage        m_source;
    QImage        m_result;
    MosaicCanvas* m_canvas   = nullptr;
    QWidget*      m_panelHost = nullptr;
    QWidget*      m_footHost = nullptr;
    QLabel*       m_headIcon = nullptr;
    QSlider*      m_strength = nullptr;
    QButtonGroup* m_styleGrp = nullptr;
    QLabel*       m_strLabel = nullptr;
    QLabel*       m_count    = nullptr;
    QListWidget*  m_regionList = nullptr;   // P15:已打码区域列表
    QLabel*       m_regionEmpty = nullptr;  // 空列表时的虚线占位
    QWidget*      m_rowStrength = nullptr;
    QWidget*      m_rowSolid = nullptr;
    QWidget*      m_rowBrush = nullptr;
    QLabel*       m_strValue = nullptr;
    QVector<QPushButton*> m_shapeButtons;
    QVector<QPushButton*> m_solidSwatches;
    QPushButton*  m_undoBtn = nullptr;
    QPushButton*  m_redoBtn = nullptr;
    QPushButton*  m_clearBtn = nullptr;
    QLabel*       m_warn = nullptr;
    bool          m_applyingTheme = false;
    QVector<int>  m_listedIds;            // 区域行对应的 id(拖动只改坐标时不重建行)
    class QTimer* m_listTimer = nullptr;  // 拖动中坐标行的防抖刷新
    bool          m_saveAsRequested = false;   // 片5:B3 另存意图

    // 片10c:区域撤销栈(值拷贝快照;移动高频经防抖收敛)。
    class QTimer* m_undoTimer = nullptr;
    QVector<QVector<MosaicModel::Region>> m_undoStack;
    int m_undoIndex = -1;
};

}  // namespace mosaic
