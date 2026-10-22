#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

class QLabel;

namespace janus::ui {

// 品牌徽标(B2-12 标题栏左端):中性圆底 + 扁平 Logo,随后字标「JanusPic」
// 与次要字「双映」。扁平 Logo 的同色瓣在品牌色金属栏上只有 1.4–1.9:1,
// 必须垫中性圆底(绿白白底、红黑近黑底,外加 1px 细圈),圆底色由主窗口
// 按主题经 setBadgeColors 下发;字色走全局 QSS(bar.ink / bar.ink2)。
// 自适应:圆底边长按字高派生、随 DPI/字号缩放,不写死像素。
class BrandBadge final : public QWidget {
    Q_OBJECT
public:
    explicit BrandBadge(QWidget* parent = nullptr);

    QString wordmark() const;            // 字标文本 "JanusPic"(测试/无障碍用)
    QString subtitle() const;            // 次要字「双映」
    int     logoSide() const;            // 当前徽标边长(像素),验证随字体自适应
    QPixmap logoPixmap() const;          // 当前徽标位图(测试用,非空即已加载品牌图)

    void   setBadgeColors(const QColor& disc, const QColor& ring);
    // 徽标位图:中性圆底 + 1px 细圈 + 受光弧 + 底部柔影,扁平 Logo 居中。边长 side
    // (逻辑像素)按 dpr 栅格化并带 DPR 标记。标题栏徽标与关于页标题栏共用。
    static QPixmap composeBadge(int side, qreal dpr, const QColor& disc, const QColor& ring);
    // 品牌副名「双映」的界面文本。译文与字标「JanusPic」只差空格 / 大小写时(英文名
    // "Janus Pic")返回空:同名不重复显示。subNameFor 是其纯函数部分(测试用)。
    static QString localizedSubName();
    static QString subNameFor(const QString& translated);
    QColor discColor() const { return m_disc; }

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算徽标尺寸
    bool event(QEvent* e) override;         // DevicePixelRatioChange 重渲徽标(F16/P58)

private:
    void relayoutLogo();

    QColor  m_disc = Qt::white;          // 中性圆底
    QColor  m_ring = QColor(0x06, 0x22, 0x2B, 46);   // 1px 细圈(绿白默认)
    QLabel* m_logo  = nullptr;
    QLabel* m_janus = nullptr;
    QLabel* m_sub   = nullptr;
};

}  // namespace janus::ui
