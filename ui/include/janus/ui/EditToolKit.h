#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QCheckBox>
#include <QFrame>
#include <QLayout>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QVector>

#include <functional>

class QButtonGroup;
class QToolButton;
class QVBoxLayout;

namespace janus::ui {

// B6-01 编辑模板套件:T1 工具对话框与 T2 编辑工作台共用的部件。界面色走全局
// QSS 的 edit* 段;画到图片上的内容色(水印、边框底色……)由各工具自己给。

// 统一底栏:左 撤销 · 重做 · 重置,右 取消 · 应用并另存为… · 应用(主按钮、默认键)。
// 按钮缺省名 editUndo / editRedo / editReset / editCancel / editApplySaveAs /
// editApply,调用方可改回各工具既有的 objectName。
class JANUS_UI_API EditFooter : public QFrame {
    Q_OBJECT
public:
    explicit EditFooter(QWidget* parent = nullptr);

    QPushButton* undoButton() const { return m_undo; }
    QPushButton* redoButton() const { return m_redo; }
    QPushButton* resetButton() const { return m_reset; }
    QPushButton* cancelButton() const { return m_cancel; }
    QPushButton* applySaveAsButton() const { return m_saveAs; }
    QPushButton* applyButton() const { return m_apply; }

    // 没有参数级历史的工具藏起撤销 / 重做。
    void setHistoryVisible(bool visible);

protected:
    void changeEvent(QEvent* event) override;

private:
    void retint();

    QPushButton* m_undo = nullptr;
    QPushButton* m_redo = nullptr;
    QPushButton* m_reset = nullptr;
    QPushButton* m_cancel = nullptr;
    QPushButton* m_saveAs = nullptr;
    QPushButton* m_apply = nullptr;
};

// 对话框按设计尺寸打开,但不超过所在屏幕工作区的 92%(最小尺寸同步收紧)。
JANUS_UI_API void fitDialogToScreen(QWidget* dialog, const QSize& preferred, const QSize& minimum);

// 把浮层钉在父件的一角(随父件尺寸变化重新摆放)。margin 为离两条边的距离。
JANUS_UI_API void pinOverlay(QWidget* overlay, Qt::Corner corner, const QPoint& margin);

// 预览左上角「原图 / 对比 / 结果」深色胶囊,浮在预览上、不随主题;右侧可挂一枚说明胶囊。
// names 是三段的 objectName(沿用各工具既有名字)。
class JANUS_UI_API CompareSegment : public QWidget {
    Q_OBJECT
public:
    CompareSegment(const QStringList& names, QWidget* stage);

    int current() const;
    void setCurrent(int index);              // 不发信号
    QPushButton* button(int index) const;
    void setNote(const QString& text);       // 空串 = 不显示

signals:
    void currentChanged(int index);

private:
    QButtonGroup* m_group = nullptr;
    QLabel*       m_note = nullptr;
};

// 预览右上角的等宽读数胶囊(「2016 × 1512 · 50%」)。
class JANUS_UI_API StageTag : public QLabel {
    Q_OBJECT
public:
    explicit StageTag(QWidget* stage);
    void setTag(const QString& text);        // 空串 = 不显示
};

// 凹槽分段选择:等宽段,选中段抬起。names 为各段 objectName(可空)。
class JANUS_UI_API EditSegment : public QFrame {
    Q_OBJECT
public:
    EditSegment(const QStringList& labels, const QStringList& names = {},
                QWidget* parent = nullptr);

    int count() const { return int(m_buttons.size()); }
    int current() const;
    void setCurrent(int index);              // 不发信号
    QPushButton* button(int index) const;

signals:
    void currentChanged(int index);

private:
    QButtonGroup*         m_group = nullptr;
    QVector<QPushButton*> m_buttons;
};

// 参数栏里的一节:标题、右侧读数和若干行。collapsible 时标题行可点击折叠(T2)。
class JANUS_UI_API EditSection : public QFrame {
    Q_OBJECT
public:
    explicit EditSection(const QString& title, QWidget* parent = nullptr);

    QVBoxLayout* body() const { return m_body; }
    // 一行:左侧定宽标签 + 控件;label 为空时控件占满一行。返回整行(可整行隐藏)。
    QWidget* addRow(const QString& label, QWidget* field, int labelWidth = 64);
    QWidget* addRow(const QString& label, QLayout* field, int labelWidth = 64);
    void addWidget(QWidget* widget);

    void setTitle(const QString& title);
    void setNote(const QString& text, bool warning = false);
    void setCollapsible(bool on);
    void setExpanded(bool on);
    bool isExpanded() const { return m_expanded; }

signals:
    void expandedChanged(bool expanded);

protected:
    void changeEvent(QEvent* event) override;

private:
    void retintChevron();

    QToolButton* m_toggle = nullptr;
    QLabel*      m_title = nullptr;
    QLabel*      m_note = nullptr;
    QWidget*     m_bodyHost = nullptr;
    QVBoxLayout* m_body = nullptr;
    bool         m_collapsible = false;
    bool         m_expanded = true;
};

// 参数栏:可选的 44px 标题行(T2:名称 + 等宽读数)+ 可滚动的分节列表。
class JANUS_UI_API EditPanel : public QFrame {
    Q_OBJECT
public:
    explicit EditPanel(QWidget* parent = nullptr);

    void setHeader(const QString& title, const QString& sub = {});
    void setSub(const QString& sub);
    void addSection(EditSection* section);
    // 分节之外的整块内容(如滤镜缩略格)。
    void addWidget(QWidget* widget);

private:
    QFrame*      m_header = nullptr;
    QLabel*      m_title = nullptr;
    QLabel*      m_sub = nullptr;
    QVBoxLayout* m_list = nullptr;
};

// 选择卡(输出格式 / 边框样式 / 裁剪比例):标题 + 可选小字 + 可选预览图块,可勾选。
// 仍是 QPushButton:text() 即标题,findChild<QPushButton*> 照旧可用。
class JANUS_UI_API EditCard : public QPushButton {
    Q_OBJECT
public:
    using PreviewPainter = std::function<void(QPainter&, const QRectF&)>;

    explicit EditCard(const QString& title, QWidget* parent = nullptr);

    void setSubtitle(const QString& text, bool warning = false);
    void setPreview(PreviewPainter painter, int height = 34);
    void setMinimumCardHeight(int px);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString        m_sub;
    bool           m_subWarning = false;
    PreviewPainter m_preview;
    int            m_previewHeight = 0;
    int            m_minHeight = 0;
};

// 内容色色块(22px,选中描强调环)。accessibleName = 色名。
class JANUS_UI_API EditSwatch : public QPushButton {
    Q_OBJECT
public:
    EditSwatch(const QColor& color, const QString& name, QWidget* parent = nullptr);
    QColor color() const { return m_color; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor m_color;
};

// 拨动开关(34×20)+ 右侧小字。仍是 QCheckBox,isChecked / toggled 照旧。
class JANUS_UI_API EditSwitch : public QCheckBox {
    Q_OBJECT
public:
    explicit EditSwitch(const QString& text = {}, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& pos) const override;
};

// 提示块:info(凹底)/ ok(成功浅底)/ warn(警示浅底)/ plain(无底、淡字)。
// strong 段加粗在前,text 跟在后面。
class JANUS_UI_API EditNote : public QFrame {
    Q_OBJECT
public:
    enum class Tone { Info, Ok, Warn, Plain };

    explicit EditNote(QWidget* parent = nullptr);
    void setMessage(const QString& strong, const QString& text, Tone tone = Tone::Info);

protected:
    void changeEvent(QEvent* event) override;

private:
    void retint();

    QLabel* m_icon = nullptr;
    QLabel* m_text = nullptr;
    Tone    m_tone = Tone::Info;
};

// 自动换行的横排布局(芯片一行放不下时折到下一行)。
class JANUS_UI_API EditFlowLayout : public QLayout {
public:
    explicit EditFlowLayout(QWidget* parent = nullptr, int hSpacing = 6, int vSpacing = 6);
    ~EditFlowLayout() override;

    void addItem(QLayoutItem* item) override;
    int count() const override;
    QLayoutItem* itemAt(int index) const override;
    QLayoutItem* takeAt(int index) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize minimumSize() const override;
    QSize sizeHint() const override;
    void setGeometry(const QRect& rect) override;

private:
    int doLayout(const QRect& rect, bool testOnly) const;

    QList<QLayoutItem*> m_items;
    int m_h;
    int m_v;
};

// 标签芯片(预设 / 分类):圆角药丸,可勾选。
JANUS_UI_API QPushButton* makeEditChip(const QString& text, QWidget* parent);

}  // namespace janus::ui
