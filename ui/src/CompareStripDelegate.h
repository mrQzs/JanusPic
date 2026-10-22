#pragma once

#include <QColor>
#include <QFont>
#include <QStyledItemDelegate>

namespace janus::ui {

class CompareController;
class CullStore;
class ThumbnailModel;

// 对比选片胶片条徽标：在缩略图上叠槽位字母 + 裁决色点 + 最佳 + 评分。只读。
class CompareStripDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                         ThumbnailModel* model, QObject* parent = nullptr);
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override;
    QSize sizeHint(const QStyleOptionViewItem& opt, const QModelIndex& idx) const override;
    // B5-06 胶片格配色:槽位强调色 / 字色、采用 / 淘汰 / 待定点、星色。
    void setColors(const QColor& accent, const QColor& onAccent, const QColor& keep,
                   const QColor& reject, const QColor& pending, const QColor& star);

private:
    CompareController* m_ctrl = nullptr;
    CullStore*         m_cull = nullptr;
    ThumbnailModel*    m_model = nullptr;
    QColor m_accent{0x52, 0xE4, 0xFC};
    QColor m_onAccent{0x06, 0x22, 0x2B};
    QColor m_keep{0x1F, 0x7A, 0x47};
    QColor m_reject{0xC0, 0x39, 0x1B};
    QColor m_pending{0x8B, 0x8E, 0x98};
    QColor m_star{0xF5, 0xC4, 0x51};
    QFont  m_badgeFont;   // 构造时建好,绘制时不新建
    QFont  m_barFont;
};

}  // namespace janus::ui
