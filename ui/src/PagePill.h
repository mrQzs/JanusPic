#pragma once

#include <QColor>
#include <QFrame>

class QLabel;
class QToolButton;

namespace janus::ui {

// 多页文档的画布页码胶囊(设计稿 B3-07):画布顶部居中「‹ 第 3 / 12 页 ›」,当前页号用
// 浮层强调色;翻页解码中先写目标页号(弱色)。单页文档不显示。设计稿胶囊里的
// 「Ctrl+PgUp / PgDn」不写(规则 6,键位在两个箭头的提示里)。
class PagePill final : public QFrame {
    Q_OBJECT
public:
    explicit PagePill(QWidget* parent);

    void setPage(int page1Based, int total, bool loading = false);
    void setAccent(const QColor& accent);
    void setTopInset(int inset);   // 顶部被查找栏占住时让到它下面
    QString text() const;          // 「第 3 / 12 页」(读屏 / 测试)

signals:
    void prevRequested();
    void nextRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void render();
    void place();

    QToolButton* m_prev = nullptr;
    QLabel*      m_label = nullptr;
    QToolButton* m_next = nullptr;
    QColor       m_accent{0x52, 0xE4, 0xFC};
    int          m_page = 0;
    int          m_total = 0;
    bool         m_loading = false;
    int          m_topInset = 0;
};

}  // namespace janus::ui
