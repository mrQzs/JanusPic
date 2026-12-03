#pragma once

#include "CropRotateModel.h"

#include <QDialog>

#include <optional>
#include <QImage>
#include <QWidget>

class QLabel;
class QSlider;
class QPushButton;
class QAbstractButton;
class QButtonGroup;

namespace janus::uikit {
class CompareSegment;
class EditPanel;
}

namespace geometry {

// 画布：渲染源图（rot90+翻转+校正角预览）+ 裁剪框浮层（三分网格/角手柄/尺寸徽标），
// 把鼠标拖拽转成模型的 dragBy。命中测试 gripAt 对外暴露便于测试。
class CropCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit CropCanvas(CropRotateModel* model, QWidget* parent = nullptr);
    void setImage(const QImage& img);
    void setStageColor(const QColor& color);   // B6-05 舞台底色(主题令牌)
    void setStraightening(bool on);            // 拖动校正角:细网格 + 底部刻度盘
    void setViewMode(int mode);                // 0 原图 / 1 对比 / 2 结果(编辑视图)

    QRect displayRect() const;                       // 朝向后图像（不含角度）在控件内的绘制矩形
    CropRotateModel::Grip gripAt(QPoint pos, bool* hit = nullptr) const;

signals:
    void boxChanged();                               // 拖拽改变裁剪框后发出
    void dragStarted();                              // 按下开始拖拽(撤销压栈点)
    void dragFinished();                             // 释放(清对话框 pending)

protected:
    void paintEvent(QPaintEvent*)        override;
    void mousePressEvent(QMouseEvent*)   override;
    void mouseMoveEvent(QMouseEvent*)    override;
    void mouseReleaseEvent(QMouseEvent*) override;

private:
    QRect boxRectInWidget() const;                   // 裁剪框映射到控件坐标

    CropRotateModel* m_model;                        // 不拥有
    QImage           m_image;
    QImage           m_oriented;                     // 小预览的方向缓存
    int              m_cachedRot90 = -1;
    bool             m_cachedFlipH = false;
    bool             m_cachedFlipV = false;
    CropRotateModel::Grip m_grip = CropRotateModel::Grip::Move;
    bool   m_dragging = false;
    QPoint m_last;
    QColor m_stage;
    bool   m_straightening = false;
    int    m_viewMode = 2;
    static constexpr int kHandle = 14;               // 角手柄命中半径（像素）
    static constexpr int kMargin = 24;               // 画布内边距
};

// 裁剪/旋转工作台（模态大对话框）：画布 + 右栏（比例网格/角度盘/旋转翻转/读数）+ 页脚。
// 取源图，accept 后调用方读 result() 取合成像素。不依赖 ICoreContext。
class CropRotateDialog final : public QDialog {
    Q_OBJECT
public:
    explicit CropRotateDialog(const QImage& source, QWidget* parent = nullptr);

    // 仅供小图测试/独立调用者的显式同步合成；生产插件复制
    // model 后在 worker 合成，点「应用」不再卡 GUI。
    QImage result() const { return m_model.compose(m_source); }
    CropRotateModel* model()  { return &m_model; }    // 测试/驱动用
    // B7-T4「调整…」:带着上次这一步的裁剪框 / 角度 / 旋转打开。
    void setInitialState(const CropRotateModel::Snapshot& state);
    CropCanvas*      canvas() { return m_canvas; }
    // B3:「应用并另存为…」被点下时置位;调用方 accept 后据此发
    // save-as.requested(对话框不依赖 ICoreContext,总线由插件发)。
    bool saveAsRequested() const { return m_saveAsRequested; }

private:
    void refreshReadouts();
    void applyAndAccept();
    void resetAll_impl();
    void resetAll_impl_pushed();   // 重置也入撤销栈
    void syncControlsFromModel();  // restore 后同步控件(角度滑杆/读数)
    void pushUndo();          // 变更前压栈(去重),清空重做
    void undoStep();
    void redoStep();
    QPushButton* makeRatioCell(const QString& text, const QString& objectName);

    CropRotateModel m_model;
    // P11 底栏撤销/重做:交互前压快照(拖拽/旋转/翻转/角度/比例)。
    QVector<CropRotateModel::Snapshot> m_undoStack;
    QVector<CropRotateModel::Snapshot> m_redoStack;
    std::optional<CropRotateModel::Snapshot> m_pendingDrag;   // 拖拽起点(首个 boxChanged 入栈)
    QImage          m_source;
    CropCanvas*     m_canvas   = nullptr;
    QSlider*        m_angle    = nullptr;
    QButtonGroup*   m_ratioGrp = nullptr;
    QLabel*         m_kvArea   = nullptr;
    QLabel*         m_kvRatio  = nullptr;
    QLabel*         m_kvAngle  = nullptr;
    QLabel*         m_kvPct    = nullptr;
    QLabel*         m_dialVal  = nullptr;
    bool            m_saveAsRequested = false;   // B3:应用并另存为
    janus::uikit::EditPanel*      m_panel = nullptr;     // 标题行读数 = 当前比例
    janus::uikit::CompareSegment* m_compare = nullptr;
};

}  // namespace geometry
