#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QDialog>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace janus::ui {

class DialogTitleBar;

// 无边框品牌对话框骨架(设计稿 B2-11 文件操作):36 高金属标题栏 + 语气图块 + 标题句
// + 可选说明 + 内容区 + 按钮行,外缘 1px hairline。删除确认、重命名、复制 / 移动、
// 同名冲突共用。说明只在有信息量时写(AGENTS.md 规则 6)。
class BrandDialog : public QDialog {
    Q_OBJECT
public:
    enum class Tone { Accent, Danger, Warning };
    enum class ButtonKind { Secondary, Primary, Danger };
    struct Frame {
        QString title;        // 标题栏
        QString heading;      // 标题句;空则不显示
        QString body;         // 说明;空则不显示
        QString iconId;       // IconRepository;空 = 不画图块(工作型对话框)
        Tone    tone = Tone::Accent;
        int     width = 520;
        QString part;         // 子部件 objectName 前缀:<part>Tile / <part>Heading / <part>Body
    };

protected:
    BrandDialog(const Frame& frame, janus::plugin::ThemeMode mode, QWidget* parent);

    // 标题句 / 说明下方的内容列(输入框、列表、卡片、勾选框)。
    QVBoxLayout* content() const { return m_content; }
    // 按钮行:按加入顺序从左到右;addButtonStretch() 之前的靠左。
    QPushButton* addButton(const QString& text, ButtonKind kind, const QString& objectName);
    void addButtonStretch();
    // 主按钮 = Enter 键;其余按钮不抢默认(autoDefault 关)。
    void setPreferredButton(QPushButton* button);

    void setTitle(const QString& title);     // 标题栏 + 窗口标题(读屏)
    void setHeading(const QString& heading);

    janus::plugin::ThemeMode mode() const { return m_mode; }
    QColor color(janus::plugin::ThemeToken token) const;
    int px(qreal design) const;              // 设计字号按全局 QSS 字号等比缩放

    void paintEvent(QPaintEvent* event) override;

private:
    janus::plugin::ThemeMode m_mode;
    int m_basePx = 13;
    DialogTitleBar* m_bar = nullptr;
    QLabel*      m_heading = nullptr;
    QVBoxLayout* m_content = nullptr;
    QHBoxLayout* m_buttons = nullptr;
};

// 文件名过长(无空格时 QLabel 无法折行)按字符中段省略,保住开头与扩展名。
QString shortFileName(const QString& name);

}  // namespace janus::ui
