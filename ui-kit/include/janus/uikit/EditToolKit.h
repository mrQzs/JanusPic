#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QCheckBox>
#include <QFrame>
#include <QLayout>
#include <QLabel>
#include <QPair>
#include <QPushButton>
#include <QStringList>
#include <QVector>

#include <functional>

class QButtonGroup;
class QListWidget;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace janus::uikit {

// B6-01 编辑模板套件:T1 工具对话框与 T2 编辑工作台共用的部件。界面色走全局
// QSS 的 edit* 段;画到图片上的内容色(水印、边框底色……)由各工具自己给。

// 统一底栏:左 撤销 · 重做 · 重置,右 取消 · 应用并另存为… · 应用(主按钮、默认键)。
// 按钮缺省名 editUndo / editRedo / editReset / editCancel / editApplySaveAs /
// editApply,调用方可改回各工具既有的 objectName。
class JANUS_UI_KIT_API EditFooter : public QFrame {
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
    // 两组按钮之间的一行状态(B7:处理进度 / 结果说明)。空串时不占位。
    QLabel* statusLabel() const { return m_status; }
    void setStatus(const QString& text);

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
    QLabel*      m_status = nullptr;
};

// 对话框按设计尺寸打开,但不超过所在屏幕工作区的 92%(最小尺寸同步收紧),并默认开启最大化按钮与缩放手柄。
JANUS_UI_KIT_API void fitDialogToScreen(QWidget* dialog, const QSize& preferred, const QSize& minimum);

// 为工具对话框开启窗口最大化按钮与右下角缩放手柄。
JANUS_UI_KIT_API void enableDialogMaximize(QWidget* dialog, bool allowMinimize = false);

// 在 QLabel 预览舞台上按当前控件尺寸与屏幕 DPR 自适应高清缩放图像(不放大小于 100% 的小图),
// 并在窗口缩放/最大化时自动重新适配,彻底消除最大化后预览图停留在小缩略尺寸的问题。
JANUS_UI_KIT_API void presentFittedPreview(QLabel* label, const QImage& image,
                                           const QSize& maxLogicalSize = {});

// 把浮层钉在父件的一角(随父件尺寸变化重新摆放)。margin 为离两条边的距离。
JANUS_UI_KIT_API void pinOverlay(QWidget* overlay, Qt::Corner corner, const QPoint& margin);

// 预览左上角「原图 / 对比 / 结果」深色胶囊,浮在预览上、不随主题;右侧可挂一枚说明胶囊。
// names 是三段的 objectName(沿用各工具既有名字)。
class JANUS_UI_KIT_API CompareSegment : public QWidget {
    Q_OBJECT
public:
    CompareSegment(const QStringList& names, QWidget* stage);

    int current() const;
    void setCurrent(int index);              // 不发信号
    QPushButton* button(int index) const;
    void setNote(const QString& text);       // 空串 = 不显示
    void setLabels(const QStringList& labels);   // 如抠图的「原图 / 蒙版 / 结果」

signals:
    void currentChanged(int index);

private:
    QButtonGroup* m_group = nullptr;
    QLabel*       m_note = nullptr;
};

// 预览右上角的等宽读数胶囊(「2016 × 1512 · 50%」)。
class JANUS_UI_KIT_API StageTag : public QLabel {
    Q_OBJECT
public:
    explicit StageTag(QWidget* stage);
    void setTag(const QString& text);        // 空串 = 不显示
};

// 凹槽分段选择:等宽段,选中段抬起。names 为各段 objectName(可空)。
class JANUS_UI_KIT_API EditSegment : public QFrame {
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
class JANUS_UI_KIT_API EditSection : public QFrame {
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
class JANUS_UI_KIT_API EditPanel : public QFrame {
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
class JANUS_UI_KIT_API EditCard : public QPushButton {
    Q_OBJECT
public:
    using PreviewPainter = std::function<void(QPainter&, const QRectF&)>;

    explicit EditCard(const QString& title, QWidget* parent = nullptr);

    void setSubtitle(const QString& text, bool warning = false);
    // 右上角的状态小字(如「已就绪」「未安装」);success = 成功色,否则淡字。
    void setTag(const QString& text, bool success = false);
    void setPreview(PreviewPainter painter, int height = 34);
    void setMinimumCardHeight(int px);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString        m_sub;
    bool           m_subWarning = false;
    QString        m_tag;
    bool           m_tagSuccess = false;
    PreviewPainter m_preview;
    int            m_previewHeight = 0;
    int            m_minHeight = 0;
};

// 内容色色块(22px,选中描强调环)。accessibleName = 色名。
class JANUS_UI_KIT_API EditSwatch : public QPushButton {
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
class JANUS_UI_KIT_API EditSwitch : public QCheckBox {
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
class JANUS_UI_KIT_API EditNote : public QFrame {
    Q_OBJECT
public:
    enum class Tone { Info, Ok, Warn, Plain };

    explicit EditNote(QWidget* parent = nullptr);
    void setMessage(const QString& strong, const QString& text, Tone tone = Tone::Info);
    QLabel* textLabel() const { return m_text; }

protected:
    void changeEvent(QEvent* event) override;

private:
    void retint();

    QLabel* m_icon = nullptr;
    QLabel* m_text = nullptr;
    Tone    m_tone = Tone::Info;
};

// 自动换行的横排布局(芯片一行放不下时折到下一行)。
class JANUS_UI_KIT_API EditFlowLayout : public QLayout {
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

// B7-04 · T6 AI 模型准备块:模型名 + 状态芯片、读数行、下载进度、状态消息与随状态变化的按钮。
// 未安装 / 下载中 / 校验中 / 就绪 / 失败 / 空间不足 / 离线。
class JANUS_UI_KIT_API ModelPrepCard : public QFrame {
    Q_OBJECT
public:
    enum class State { Missing, Downloading, Verifying, Ready, Failed, NoSpace, Offline };

    explicit ModelPrepCard(QWidget* parent = nullptr);

    void setModelName(const QString& name);
    void setFacts(const QVector<QPair<QString, QString>>& facts);
    void setInstallBytes(qint64 bytes);              // 「安装（共 N MB）」
    void setAlternateAction(const QString& text);    // 离线时的另一条出路(空 = 不提供)
    void setState(State state, const QString& message = {});
    State state() const { return m_state; }
    void setProgress(qint64 done, qint64 total);     // 下载中:字节进度

    QPushButton* primaryButton() const { return m_primary; }     // 安装 / 重新安装 / 重试
    QPushButton* secondaryButton() const { return m_secondary; } // 取消下载 / 另一条出路
    QLabel* messageLabel() const;                                // 状态消息正文
    QLabel* factValue(int row) const;                            // 读数行的值(setFacts 后重建)

signals:
    void installRequested();     // 安装 / 重试 / 重新安装
    void cancelRequested();      // 取消下载 / 取消校验
    void alternateRequested();

protected:
    void changeEvent(QEvent* event) override;

private:
    void retint();

    State        m_state = State::Missing;
    qint64       m_installBytes = 0;
    QString      m_alternate;
    QString      m_message;
    QLabel*      m_icon = nullptr;
    QLabel*      m_name = nullptr;
    QLabel*      m_chip = nullptr;
    QWidget*     m_facts = nullptr;
    QWidget*     m_progressRow = nullptr;
    QWidget*     m_bar = nullptr;
    QLabel*      m_progressLeft = nullptr;
    QLabel*      m_progressRight = nullptr;
    EditNote*    m_note = nullptr;
    QPushButton* m_secondary = nullptr;
    QPushButton* m_primary = nullptr;
};

// 画布底部居中的处理状态条(B7-05):转圈或图标、标题、一行说明、可选进度条和至多两个按钮。
// 宽 640(窄窗时让出两侧 16px);转圈只在可见时走。
class JANUS_UI_KIT_API StageBanner : public QFrame {
    Q_OBJECT
public:
    enum class Tone { Busy, Info, Warning };

    explicit StageBanner(QWidget* stage);

    void present(Tone tone, const QString& title, const QString& body,
                 const QString& secondary = {}, const QString& primary = {});
    // total > 0:确定进度;total == 0:不定进度;total < 0:不显示进度条。
    void setProgress(int done, int total);
    void dismiss();

signals:
    void secondaryTriggered();
    void primaryTriggered();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void place();
    void renderIcon();

    Tone         m_tone = Tone::Busy;
    QLabel*      m_icon = nullptr;
    QLabel*      m_title = nullptr;
    QLabel*      m_body = nullptr;
    QWidget*     m_bar = nullptr;
    QPushButton* m_secondary = nullptr;
    QPushButton* m_primary = nullptr;
    QTimer*      m_spin = nullptr;
    int          m_angle = 0;
};

// B9 输出工具(T3:左清单 · 中预览 · 右参数 · 底栏)的左栏清单:标题 + 计数芯片 + 「添加…」,
// 可选一条警示,行 = 拖柄 · 序号 · 缩略 · 名称 / 等宽读数,底部 上移 · 下移 · 删除 · 清空。
// list 由调用方建好传入(保留它的 objectName / 拖放 / 数据角色),本件只换外观与行绘制;
// 缩略取 item 的 icon,第二行读数取 MetaRole,ExcludedRole = true 的行淡显、描警示边、序号写「—」。
class JANUS_UI_KIT_API ToolListPane : public QFrame {
    Q_OBJECT
public:
    static constexpr int MetaRole = Qt::UserRole + 20;
    static constexpr int ExcludedRole = Qt::UserRole + 21;

    ToolListPane(const QString& title, QListWidget* list, QWidget* parent = nullptr);

    QListWidget* list() const { return m_list; }
    QPushButton* addButton() const { return m_add; }
    QPushButton* upButton() const { return m_up; }
    QPushButton* downButton() const { return m_down; }
    QPushButton* removeButton() const { return m_remove; }
    QPushButton* clearButton() const { return m_clear; }

    void setCount(const QString& text, bool warning = false);
    void setWarning(const QString& text);   // 空串 = 不显示

private:
    QListWidget* m_list = nullptr;
    QLabel*      m_count = nullptr;
    EditNote*    m_warning = nullptr;
    QPushButton* m_add = nullptr;
    QPushButton* m_up = nullptr;
    QPushButton* m_down = nullptr;
    QPushButton* m_remove = nullptr;
    QPushButton* m_clear = nullptr;
};

// 预览底部居中的深色读数胶囊(「4 张 · 网格 2 列 · 输出 2480 × 1860」),不随主题;
// navigation = true 时两侧带 ‹ ›(PDF 翻页)。
class JANUS_UI_KIT_API StagePill : public QFrame {
    Q_OBJECT
public:
    explicit StagePill(QWidget* stage, bool navigation = false);

    void setText(const QString& text);   // 空串 = 不显示
    QLabel* label() const { return m_label; }
    QToolButton* prevButton() const { return m_prev; }
    QToolButton* nextButton() const { return m_next; }

signals:
    void prevRequested();
    void nextRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QLabel*      m_label = nullptr;
    QToolButton* m_prev = nullptr;
    QToolButton* m_next = nullptr;
};

// 标签芯片(预设 / 分类):圆角药丸,可勾选。
JANUS_UI_KIT_API QPushButton* makeEditChip(const QString& text, QWidget* parent);

}  // namespace janus::uikit
