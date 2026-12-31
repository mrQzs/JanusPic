#pragma once

#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include <QDialog>
#include <QImage>
#include <QVector>

#include <functional>

class QCheckBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;

namespace annotation {

// P21 标注工作台：画布左缘竖排浮动工具条（11 工具 + 单键快捷键
// V/A/L/R/O/P/H/T/C/N/B）+ 底部提示条 + 右栏样式（颜色/描边/不透明度/
// 填充/箭头端点/文字）+ 富图层表（色点/名称/副标/眼睛）+ 底栏（撤销/
// 重做/清除全部/应用/复制图片/导出带标注副本）。样式控件联动当前选中标注
// （设计 annotate.js 语义），无选中时设定新建默认。
// 非破坏：应用=替换显示图，原文件不动。
class AnnotationDialog final : public QDialog {
    Q_OBJECT
public:
    explicit AnnotationDialog(const QImage& source, QWidget* parent = nullptr);

    // M2 非破坏性二次编辑还原:装入已有矢量标注图层并重置撤销栈基线。
    void setInitialDocument(const Document& initialDoc);

    QImage result() const { return m_result; }
    AnnotationCanvas* canvas() { return m_canvas; }
    Document*         document() { return &m_doc; }

    // 导出带标注副本到指定路径（测试直连；按钮路径先弹保存对话框）。
    Q_INVOKABLE bool exportCopyTo(const QString& filePath);

private:
    QWidget* buildFloatTools(QWidget* host);   // .an-tools 竖排浮条
    QWidget* buildStylePanel();                // 右栏
    QWidget* buildFooter();
    void wireShortcuts();
    void setActiveTool(AnnotationCanvas::Tool tool);
    void updateHint();                         // .an-hint 工具提示条
    void updatePanelRows();                    // B4-03:右栏只显示当前工具 / 选中项适用的行
    void retintChrome();                       // 浮条 / 面板 / 底栏随主题重着色
    void positionOverlays();                   // 浮条贴画布左缘 + 提示条底部
    // 样式变化分发：改选中项（有选中）+ 同步新建默认。
    void applyStyle(const std::function<bool(Item&)>& mutator);
    void syncBlurRows(bool blur);
    void pushUndoSnapshot();
    void undo();
    void redo();
    void refreshLayers();
    void onTextRequested(QPoint imagePoint);
    void onCalloutRequested(QPoint imagePoint);
    void onEditItemRequested(int id);
    void clearAll();
    void copyImage();
    void applyAndAccept();

    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void changeEvent(QEvent* e) override;   // C4b:主题切换重渲浮条图标

    Document  m_doc;
    QImage    m_source;
    QImage    m_result;

    AnnotationCanvas* m_canvas = nullptr;
    QWidget*          m_tools = nullptr;       // 浮条（画布子控件）
    QLabel*           m_hint = nullptr;        // 提示条（画布子控件）
    QVector<QToolButton*> m_toolButtons;

    QVector<QPushButton*> m_swatches;
    QSlider*   m_width = nullptr;
    QSlider*   m_opacity = nullptr;
    QVector<QPushButton*> m_fillSeg;
    QVector<QPushButton*> m_capSeg;
    QVector<QPushButton*> m_blurSeg;           // 方式:模糊 / 遮挡
    QSlider*   m_blurStrength = nullptr;
    QSlider*   m_fontSize = nullptr;
    QCheckBox* m_backplate = nullptr;
    QListWidget* m_layerList = nullptr;
    QLabel*      m_count = nullptr;
    QLabel*      m_toast = nullptr;            // 复制后画布顶部的轻提示(B4-03 copied)
    QTimer*      m_toastHide = nullptr;
    QWidget*     m_rowColor = nullptr;
    QWidget*     m_rowWidth = nullptr;
    QWidget*     m_rowOpacity = nullptr;
    QWidget*     m_rowFill = nullptr;
    QWidget*     m_rowCap = nullptr;
    QWidget*     m_rowBlurMode = nullptr;
    QWidget*     m_rowBlurStrength = nullptr;
    QLabel*      m_blurNote = nullptr;
    QLabel*      m_blurStrengthValue = nullptr;
    QWidget*     m_textSection = nullptr;
    QLabel*      m_widthValue = nullptr;
    QLabel*      m_opacityValue = nullptr;
    QLabel*      m_fontValue = nullptr;
    QVector<QPushButton*> m_footButtons;       // 撤销 / 重做 / 清除全部(带图标)
    QLabel*      m_panelIcon = nullptr;

    // 撤销/重做（文档快照栈；Document 为值类型可拷贝）。
    QVector<Document> m_undoStack;
    int  m_undoIndex = -1;
    bool m_restoring = false;
    bool m_applyingTheme = false;
};

}  // namespace annotation
