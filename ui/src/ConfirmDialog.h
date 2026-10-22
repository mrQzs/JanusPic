#pragma once

#include "BrandDialog.h"

#include <QStringList>

class QCheckBox;

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// 文件操作确认(设计稿 B2-11):品牌对话框骨架 + 语气图块(危险 / 警示)+ 标题句 + 可选
// 说明 + 可选复选框 + 取消 / 确认。危险确认键是描边 + 警示图标 + 文字。
class ConfirmDialog final : public BrandDialog {
    Q_OBJECT
public:
    using Tone = BrandDialog::Tone;
    struct Spec {
        QString title;                   // 标题栏
        QString heading;                 // 标题句
        QString body;                    // 说明;空则不显示
        QString confirmText;
        QString iconId;                  // IconRepository
        Tone    tone = Tone::Danger;
        bool    confirmIsDefault = true; // 可还原的操作 Enter 即确认;不可撤销的默认取消
        QString checkText;               // 非空:显示复选框(如「不再询问」)
        QString note;                    // 非空:警示色 ⚠ 附注(如「有未保存的编辑,一并丢弃」)
    };

    ConfirmDialog(const Spec& spec, janus::plugin::ThemeMode mode, QWidget* parent = nullptr);

    bool isChecked() const;

private:
    QCheckBox* m_check = nullptr;
};

// 多个去向的确认(设计稿 B3-12):离开有未保存编辑的图片、有编辑时分享。按钮各带返回码,
// exec() 返回所点按钮的码;Esc / 关闭返回 0。card 非空时在标题句下放一块等宽文件名卡片。
class ChoiceDialog final : public BrandDialog {
    Q_OBJECT
public:
    struct Choice {
        QString    text;
        ButtonKind kind = ButtonKind::Secondary;
        QString    objectName;
        int        code = 0;
        bool       alignLeft = false;   // 靠左(危险 / 次要去向)
    };
    ChoiceDialog(const Frame& frame, const QList<Choice>& choices,
                 janus::plugin::ThemeMode mode, QWidget* parent = nullptr,
                 const QString& card = {});

    // B4-08 字段行:72px 标签 + 等宽 sunken 值框(「当前图片」「将打开」)。
    void addField(const QString& label, const QString& value, const QString& objectName = {});
};

// 附注行:警示色 ⚠ + 小字(删除确认里「当前图片有未保存的编辑…」)。
QWidget* makeWarningNote(QWidget* parent, const QString& text, const QColor& color);

// 删除确认:永久删除永远确认(默认按钮是取消);移到回收站默认也确认,可勾「不再询问」
// 写 ui/general/confirmTrash=false(设置 › 常规可再打开)。names 是文件名,多于 1 个
// 按数量措辞。返回 true 才可执行删除。
// unsavedEdits:当前图片有未保存的编辑,删除会一并丢弃——这时附注说明,并且即使勾过「不再询问」
// 也照样确认(设计稿 B3-12,删除与放弃编辑合成一次确认)。
bool confirmFileDelete(QWidget* parent, janus::plugin::ThemeMode mode, const QStringList& names,
                       bool permanent, janus::base::IConfigStore* cfg,
                       bool unsavedEdits = false);

// 没有主题服务的窗口(如文件浏览窗)按调色板推断当前主题。
janus::plugin::ThemeMode themeModeOf(const QWidget* widget);

}  // namespace janus::ui
