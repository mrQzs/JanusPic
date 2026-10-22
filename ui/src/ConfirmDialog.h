#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QDialog>
#include <QStringList>

class QCheckBox;

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// 文件操作确认(设计稿 B2-11):无边框品牌对话框——金属标题栏 + 语气图块(危险 / 警示)
// + 标题句 + 可选说明 + 可选复选框 + 取消 / 确认。危险确认键是描边 + 警示图标 + 文字,
// 不做实心按钮(简报 §2.7 第 5 条)。说明只在有信息量时写(AGENTS.md 规则 6)。
class ConfirmDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Tone { Danger, Warning };
    struct Spec {
        QString title;                   // 标题栏
        QString heading;                 // 标题句
        QString body;                    // 说明;空则不显示
        QString confirmText;
        QString iconId;                  // IconRepository
        Tone    tone = Tone::Danger;
        bool    confirmIsDefault = true; // 可还原的操作 Enter 即确认;不可撤销的默认取消
        QString checkText;               // 非空:显示复选框(如「不再询问」)
    };

    ConfirmDialog(const Spec& spec, janus::plugin::ThemeMode mode, QWidget* parent = nullptr);

    bool isChecked() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    janus::plugin::ThemeMode m_mode;
    QCheckBox* m_check = nullptr;
};

// 删除确认:永久删除永远确认(默认按钮是取消);移到回收站默认也确认,可勾「不再询问」
// 写 ui/general/confirmTrash=false(设置 › 常规可再打开)。names 是文件名,多于 1 个
// 按数量措辞。返回 true 才可执行删除。
bool confirmFileDelete(QWidget* parent, janus::plugin::ThemeMode mode, const QStringList& names,
                       bool permanent, janus::base::IConfigStore* cfg);

// 没有主题服务的窗口(如文件浏览窗)按调色板推断当前主题。
janus::plugin::ThemeMode themeModeOf(const QWidget* widget);

}  // namespace janus::ui
