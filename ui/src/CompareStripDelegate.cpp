#include "CompareStripDelegate.h"

#include "CompareController.h"
#include "CullStore.h"
#include "ThumbnailModel.h"

#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>

namespace janus::ui {

namespace {
const char* const kLetters[] = {"A", "B", "C", "D"};
}

CompareStripDelegate::CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                                           ThumbnailModel* model, QObject* parent)
    : QStyledItemDelegate(parent), m_ctrl(ctrl), m_cull(cull), m_model(model) {
    m_badgeFont.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")});
    m_badgeFont.setPixelSize(11);
    m_badgeFont.setWeight(QFont::Bold);
    m_barFont = m_badgeFont;
    m_barFont.setPixelSize(10);
    m_barFont.setWeight(QFont::Normal);
}

void CompareStripDelegate::setColors(const QColor& accent, const QColor& onAccent, const QColor& keep,
                                     const QColor& reject, const QColor& pending, const QColor& star) {
    m_accent = accent;
    m_onAccent = onAccent;
    m_keep = keep;
    m_reject = reject;
    m_pending = pending;
    m_star = star;
}

QSize CompareStripDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const {
    return QSize(130, 74);
}

// B5-06 胶片格:130 × 74 圆角铺满缩略,左上槽位、右上(最佳星 + 判定点)、底部条(编号 + 星)。
void CompareStripDelegate::paint(QPainter* p, const QStyleOptionViewItem& opt,
                                 const QModelIndex& idx) const {
    if (!m_ctrl || !m_cull || !m_model) return;
    const int row = idx.row();
    const QRect r = opt.rect.adjusted(0, 0, -1, -1);
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(r), 6, 6);
    p->setClipPath(clip);
    p->fillRect(r, QColor(0x2A, 0x2D, 0x33));
    const QPixmap pm = idx.data(Qt::DecorationRole).value<QPixmap>();
    if (!pm.isNull()) {
        QSize sz = pm.size();
        sz.scale(r.size(), Qt::KeepAspectRatioByExpanding);
        QRect target(QPoint(0, 0), sz);
        target.moveCenter(r.center());
        p->drawPixmap(target, pm);
    }
    const QString path = m_model->pathAt(row);
    const CullRecord rec = m_cull->record(path);
    // 底部条:文件名末四位 + 星
    const QRect bar(r.left(), r.bottom() - 15, r.width(), 16);
    p->fillRect(bar, QColor(18, 20, 23, 191));
    QString stem = QFileInfo(path).completeBaseName();
    if (stem.size() > 6) stem = stem.right(4);
    p->setFont(m_barFont);
    p->setPen(QColor(0xF2, 0xF2, 0xF4));
    p->drawText(bar.adjusted(5, 0, -5, 0), Qt::AlignVCenter | Qt::AlignLeft, stem);
    if (rec.rating > 0) {
        QString stars;
        for (int i = 0; i < 5; ++i) stars += i < rec.rating ? QChar(u'★') : QChar(u'☆');
        p->setPen(m_star);
        p->drawText(bar.adjusted(5, 0, -5, 0), Qt::AlignVCenter | Qt::AlignRight, stars);
    }
    p->setClipping(false);

    const int pane = m_ctrl->paneOfCandidate(row);
    if (pane >= 0 && pane < 4) {                      // 槽位字母(左上)
        const QRect badge(r.left() + 4, r.top() + 4, 18, 18);
        const bool active = pane == m_ctrl->activePane();
        p->setPen(Qt::NoPen);
        p->setBrush(active ? m_accent : QColor(18, 20, 23, 204));
        p->drawRoundedRect(badge, 4, 4);
        p->setFont(m_badgeFont);
        p->setPen(active ? m_onAccent : QColor(0xF2, 0xF2, 0xF4));
        p->drawText(badge, Qt::AlignCenter, QString::fromUtf8(kLetters[pane]));
        if (active) {                                 // 活动槽:强调色描边
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(m_accent, 2));
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
        }
    }
    // 判定点(采用 / 淘汰 / 待定)+ 最佳星
    const QColor dot = rec.verdict == Verdict::Adopt ? m_keep
                     : rec.verdict == Verdict::Reject ? m_reject : m_pending;
    const QPointF dc(r.right() - 9, r.top() + 10);
    p->setPen(QPen(QColor(18, 20, 23, 204), 1.5));
    p->setBrush(dot);
    p->drawEllipse(dc, 5, 5);
    if (rec.best) {
        p->setFont(m_badgeFont);
        p->setPen(m_star);
        p->drawText(QRectF(dc.x() - 26, dc.y() - 8, 14, 16), Qt::AlignCenter, QStringLiteral("★"));
    }
    if (rec.verdict == Verdict::Reject) {             // 淘汰的格子压暗
        p->setClipPath(clip);
        p->fillRect(r, QColor(0, 0, 0, 90));
    }
    p->restore();
}

}  // namespace janus::ui
