#include "CompareStripDelegate.h"

#include "CompareController.h"
#include "CullStore.h"
#include "ThumbnailModel.h"

#include <QPainter>

namespace janus::ui {

namespace {
const char* const kLetters[] = {"A", "B", "C", "D"};
}

CompareStripDelegate::CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                                           ThumbnailModel* model, QObject* parent)
    : QStyledItemDelegate(parent), m_ctrl(ctrl), m_cull(cull), m_model(model) {}

void CompareStripDelegate::paint(QPainter* p, const QStyleOptionViewItem& opt,
                                 const QModelIndex& idx) const {
    QStyledItemDelegate::paint(p, opt, idx);   // 缩略图本体
    if (!m_ctrl || !m_cull || !m_model) return;
    const int row = idx.row();
    const QRect r = opt.rect;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    const int pane = m_ctrl->paneOfCandidate(row);
    if (pane >= 0 && pane < 4) {                      // 槽位字母（左上）
        const QRect badge(r.left() + 4, r.top() + 4, 18, 18);
        p->fillRect(badge, QColor("#1ca2c3"));
        p->setPen(Qt::white);
        p->drawText(badge, Qt::AlignCenter, QString::fromUtf8(kLetters[pane]));
    }

    const CullRecord rec = m_cull->record(m_model->pathAt(row));
    if (rec.verdict != Verdict::None) {               // 裁决色点（右上）
        const bool adopt = rec.verdict == Verdict::Adopt;
        p->setPen(Qt::NoPen);
        p->setBrush(adopt ? QColor("#2f9e44") : QColor("#c92a2a"));
        p->drawEllipse(QPoint(r.right() - 10, r.top() + 10), 6, 6);
    }
    if (rec.best) {                                   // 最佳星
        p->setPen(QColor("#ffd43b"));
        p->drawText(QRect(r.right() - 24, r.top() + 18, 20, 16), Qt::AlignCenter, QStringLiteral("★"));
    }
    if (rec.rating > 0) {                             // 评分点（底部）
        p->setPen(QColor("#ffd43b"));
        p->drawText(r.adjusted(4, 0, -4, -3), Qt::AlignBottom | Qt::AlignHCenter,
                    QString(rec.rating, QChar(u'●')));
    }
    p->restore();
}

}  // namespace janus::ui
