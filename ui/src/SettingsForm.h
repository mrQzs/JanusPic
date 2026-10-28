#pragma once

#include <QCheckBox>
#include <QDialog>
#include <QFrame>
#include <QRadioButton>
#include <QString>
#include <QStringList>
#include <QToolButton>
#include <QVector>
#include <QWidget>

class QGridLayout;
class QHBoxLayout;
class QLabel;
class QSpinBox;
class QVBoxLayout;

namespace janus::ui {

// 开关(设计 .switch):胶囊轨道+滑钮,选中态轨道取调色板 Highlight(随
// 当前强调族)。继承 QCheckBox 保留状态/信号 API(findChild<QCheckBox*>
// 与既有测试兼容),整体自绘替换指示器;尺寸按字高派生(设计 40×23 @ fm≈18)。
class JanusSwitch final : public QCheckBox {
    Q_OBJECT
public:
    explicit JanusSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    // Codex 复核修正(高1):QCheckBox 默认命中区只有原生指示器矩形,
    // 自绘轨道大半不可点——全件命中。
    bool hitButton(const QPoint& pos) const override;
    void paintEvent(QPaintEvent* e) override;
};

// 主题选择卡(设计 .tcard):上部迷你预览按「目标模式」的令牌色还原菜单条
// (含双品牌点)/画布/照片渐变(跟随系统卡对角分割,跟随使用模式卡左右各半),
// 下部名称+单选圈。
// 继承 QRadioButton 保互斥/信号/findChild 契约,整体自绘;全件可点
// (hitButton,JanusSwitch 同教训);选中环画预留边距内不被裁。
class ThemeCard final : public QRadioButton {
    Q_OBJECT
public:
    enum class Preview { Light, Dark, Auto, Mode };
    ThemeCard(Preview preview, const QString& name, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    // 名称下的一行说明(B10-05:「白底配金属青,如明镜」等)。
    void setDescription(const QString& text);
    QString description() const { return m_description; }

protected:
    bool hitButton(const QPoint& pos) const override;
    void paintEvent(QPaintEvent* e) override;

private:
    Preview m_preview;
    QString m_description;
};

// 步进器(设计 .pstep):−/+ 钮夹等宽字体数值,内核是 QSpinBox(范围/键盘/
// 落库接线全在 spin 上,findChild<QSpinBox*> 契约不变);外框与分隔线走
// QSS janusStepper 段;±钮文字字形随主题色,免图标重打。
class JanusStepper final : public QFrame {
    Q_OBJECT
public:
    explicit JanusStepper(QWidget* parent = nullptr);
    QSpinBox* spinBox() const { return m_spin; }

protected:
    void changeEvent(QEvent* e) override;   // FontChange 重算字高派生几何

private:
    void applyMetrics();   // 钮宽/值域宽/整体高按当前字高重算
    QSpinBox*    m_spin  = nullptr;
    QToolButton* m_minus = nullptr;
    QToolButton* m_plus  = nullptr;
};

// 缓存用量条(设计 .usage):胶囊轨道上两分段(帧缓存=强调色、缩略图=
// 品牌品红 55%)+ 下行图例(色点+数值+剩余/上限)。纯呈现件,数据经
// setUsage 注入;图例同步进无障碍描述。尺寸按字高派生。
class CacheUsageBar final : public QWidget {
    Q_OBJECT
public:
    explicit CacheUsageBar(QWidget* parent = nullptr);
    void setUsage(qint64 frameBytes, qint64 thumbBytes, qint64 budgetBytes);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    qint64 m_frame  = 0;
    qint64 m_thumb  = 0;
    qint64 m_budget = 0;
};

// 关联格式磁贴(设计 .fmt 富卡,S-SETTINGS 片1):勾选指示框 + 格式名 +
// 等宽扩展名串两行。一卡辖一或多个扩展名(目录 FormatEntry),勾选整组
// 通断。继承 QToolButton 保 checkable/toggled/findChild<QToolButton*> 契约,
// 整卡自绘;文本口径 setText 保留(搜索过滤/无障碍),显示走自绘。
class AssocFormatTile final : public QToolButton {
    Q_OBJECT
public:
    AssocFormatTile(const QString& name, const QStringList& exts,
                    QWidget* parent = nullptr);
    QString formatName() const { return m_name; }
    QStringList extensions() const { return m_exts; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString     m_name;
    QString     m_extLine;   // ".jpg .jpeg" 展示串(构造时拼定)
    QStringList m_exts;
};

// 关联汇总环(F34 片2,设计 文件关联页汇总条):环形进度 已注册/总数 +
// 中心计数。纯呈现件,数据经 setSummary 注入(注册态,非勾选草稿);弧色
// 取调色板 Highlight(随强调族),轨道为前景弱化叠底。尺寸按字高派生。
class AssocSummaryRing final : public QWidget {
    Q_OBJECT
public:
    explicit AssocSummaryRing(QWidget* parent = nullptr);
    void setSummary(int registered, int total);   // 夹取:0 ≤ registered ≤ total
    int registeredCount() const { return m_registered; }
    int totalCount() const { return m_total; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    int m_registered = 0;
    int m_total      = 0;
};

// 引导横幅(F34 片3,设计 P55 引导条):标题 + 动态计数文案 + 三动作
// (设为默认/稍后/不再提示)。纯呈现件:待接管数经 setPendingCount 注入
// (n≤0 自动隐藏),动作以信号外发;隐藏策略(会话内稍后/持久不再提示)
// 由 SettingsDialog 决策。视觉走 QSS janusNoteAccent 段。
class AssocOnboardingBanner final : public QFrame {
    Q_OBJECT
public:
    explicit AssocOnboardingBanner(QWidget* parent = nullptr);
    void setPendingCount(int n);

signals:
    void setDefaultRequested();
    void laterRequested();
    void dismissForeverRequested();

private:
    QLabel* m_text = nullptr;
};

// 交接对话框(F34 片3,设计 winScrim 模态):列出将请求关联的格式芯片 +
// UserChoice 说明 + 前往确认/取消。对话框自身零注册表副作用——注册与深链
// 由调用方在 accepted 信号后执行(取消无痕)。实例可复用:setFormats 重建
// 芯片行。
class DefaultAppsHandoffDialog final : public QDialog {
    Q_OBJECT
public:
    explicit DefaultAppsHandoffDialog(QWidget* parent = nullptr);
    void setFormats(const QStringList& formats);
    QStringList formats() const { return m_formats; }

private:
    QStringList  m_formats;
    QWidget*     m_chipHost = nullptr;
    QGridLayout* m_chipGrid = nullptr;
};

// 行式设置组(B10 设置页):
//   组头 = 小字组名 + 同行的组描述(可选);
//   行   = 左标签块(主文 rowTitle + 可选描述 rowDesc)/ 右控件,收在一张细边圆角卡里,行间 hairline。
// 卡里放自带边框的大块(主题卡、关联磁贴)时用 setCardless 退回无卡平铺。
// 视觉走全局 QSS 的 janusRole/janusHairline/janusSettingsCard 属性段;尺寸按字高派生不写死。
// 仅设置窗使用(内部类,非导出)。
class SettingsGroup final : public QWidget {
    Q_OBJECT
public:
    explicit SettingsGroup(const QString& title, const QString& iconId,
                           QWidget* parent = nullptr);

    void setDescription(const QString& text);   // 组描述(与组名同行,faint 小字)
    void setCardless(bool cardless);             // 行不进卡(内容自带边框时),须在加行前调用
    // 组头尾部挂件(如组计数标签):置于标题行右端(stretch 之后)。
    void setHeaderTrailing(QWidget* w);
    // 标准行:控件靠右垂直居中;desc 空则单行主文。返回行容器(搜索过滤用)。
    QWidget* addRow(const QString& title, const QString& desc, QWidget* control);
    // 撑满行:内容占整行宽(磁贴栅格/批量工具条/动态提示等)。
    QWidget* addWideRow(QWidget* content);
    // 设置搜索:规范化后按多词匹配标题/描述/别名/选项/页与组路径。
    // 空串恢复全显;返回可见行数,并记录最高分行供对话框定位。
    int applyFilter(const QString& query, const QString& pageTitle = {});
    int bestMatchScore() const { return m_bestMatchScore; }
    QWidget* bestMatchRow() const { return m_bestMatchRow; }

    QString title() const { return m_title; }

private:
    QWidget* appendRow(QWidget* row);   // 行间插 hairline 后入列

    QString      m_iconId;
    QString      m_title;
    QString      m_description;
    int          m_bestMatchScore = -1;
    QWidget*     m_bestMatchRow = nullptr;
    QVBoxLayout* m_lay       = nullptr;
    QHBoxLayout* m_headLay   = nullptr;   // 组头行(setHeaderTrailing 挂点)
    QFrame*      m_card      = nullptr;   // 行所在的细边圆角卡(cardless 时不用)
    QVBoxLayout* m_cardLay   = nullptr;
    bool         m_cardless  = false;
    int          m_rowCount  = 0;
    QVector<QWidget*> m_rows;   // 行容器(applyFilter 遍历)
    QVector<QWidget*> m_seps;   // 行间分隔线,m_seps[i] 在 m_rows[i]/[i+1] 之间
};

// 把设置页包进免边框滚动区(设计 .pf-main overflow-y);page 保持 objectName
// 可被 findChild 定位。返回滚动区(交 QStackedWidget 持有)。
QWidget* wrapSettingsPage(QWidget* page);

}  // namespace janus::ui
