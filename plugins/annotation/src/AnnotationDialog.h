#pragma once

#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QSlider;
class QCheckBox;
class QListWidget;
class QButtonGroup;

namespace annotation {

// 标注工作台（模态大对话框）：画布 + 右栏（工具盘/颜色/线宽/填充/图层表）+ 页脚。
// 取源图，accept 后 result() 返回扁平化合成图。不依赖 ICoreContext。
class AnnotationDialog final : public QDialog {
    Q_OBJECT
public:
    explicit AnnotationDialog(const QImage& source, QWidget* parent = nullptr);

    QImage result() const { return m_result; }
    AnnotationCanvas* canvas() { return m_canvas; }
    Document*         document() { return &m_doc; }

private:
    void refreshLayers();
    void applyAndAccept();
    void clearAll();
    void onTextRequested(QPoint imagePoint);

    Document          m_doc;
    QImage            m_source;
    QImage            m_result;
    AnnotationCanvas* m_canvas    = nullptr;
    QSlider*          m_width     = nullptr;
    QCheckBox*        m_fill      = nullptr;
    QListWidget*      m_layerList = nullptr;
    QLabel*           m_count     = nullptr;
    QButtonGroup*     m_toolGrp   = nullptr;
    QButtonGroup*     m_colorGrp  = nullptr;
};

}  // namespace annotation
