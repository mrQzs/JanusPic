#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QWidget>

class QLabel;
class QToolButton;

namespace janus::ui {

class MetalBarDecor;

// 无边框品牌对话框的标题栏(设计稿 B1-04 关于页、B2-11 文件操作):36 高的本主题
// 品牌色金属栏 + 可选中性圆底徽标 + 标题 + 46×36 关闭键。按住空白处拖动窗口
// (系统移动,吸附 / 多屏行为与原生一致)。关闭键发 closeRequested,由对话框决定
// 拒绝还是接受。
class DialogTitleBar final : public QWidget {
    Q_OBJECT
public:
    DialogTitleBar(const QString& title, janus::plugin::ThemeMode mode, bool showBadge,
                   QWidget* parent = nullptr);

    QToolButton* closeButton() const { return m_close; }
    QLabel* titleLabel() const { return m_title; }
    QLabel* badgeLabel() const { return m_badge; }

signals:
    void closeRequested();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void refreshBadge();

    janus::plugin::ThemeMode m_mode;
    MetalBarDecor* m_decor = nullptr;
    QLabel*        m_badge = nullptr;
    QLabel*        m_title = nullptr;
    QToolButton*   m_close = nullptr;
};

}  // namespace janus::ui
