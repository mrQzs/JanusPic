#include "ArchiveModeBar.h"

#include "janus/uikit/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QLocale>
#include <QPainter>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

// 轻量 shimmer 条(设计 @janusShim:高亮带 180px 周期左→右扫过)。仅加载态
// 可见;visible 才跑表,隐藏即停(不空转)。
class ShimmerStrip : public QWidget {
public:
    explicit ShimmerStrip(QWidget* parent = nullptr) : QWidget(parent) {
        m_timer = new QTimer(this);
        m_timer->setInterval(33);
        connect(m_timer, &QTimer::timeout, this, [this]() {
            m_phase = (m_phase + 8) % 360;
            update();
        });
    }

protected:
    void showEvent(QShowEvent*) override { m_timer->start(); }
    void hideEvent(QHideEvent*) override { m_timer->stop(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QColor base = palette().color(QPalette::Mid);
        const QColor hot  = palette().color(QPalette::Midlight);
        QColor track = base; track.setAlpha(90);
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);
        const int span = std::max(60, width() / 3);
        const int x = int((qreal(m_phase) / 360.0) * (width() + span)) - span;
        QLinearGradient g(x, 0, x + span, 0);
        QColor mid = hot; mid.setAlpha(170);
        QColor edge = hot; edge.setAlpha(0);
        g.setColorAt(0.0, edge); g.setColorAt(0.5, mid); g.setColorAt(1.0, edge);
        p.setBrush(g);
        p.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);
    }

private:
    QTimer* m_timer = nullptr;
    int     m_phase = 0;
};

ArchiveModeBar::ArchiveModeBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbArcBar"));
    m_layout = new QHBoxLayout(this);

    m_icon = new QLabel(this);
    m_name = new QLabel(this);
    { QFont f = m_name->font(); f.setBold(true); m_name->setFont(f); }
    m_badge = new QLabel(this);
    m_badge->setProperty("janusArcBadge", true);
    m_meta = new QLabel(this);
    m_meta->setProperty("janusArcMeta", true);
    m_ro = new QLabel(tr("只读"), this);
    m_ro->setProperty("janusArcRo", true);
    m_shim = new ShimmerStrip(this);
    m_close = new QToolButton(this);
    m_close->setText(tr("关闭压缩包"));
    m_close->setAutoRaise(true);
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setProperty("janusArcClose", true);
    m_close->setAccessibleName(tr("关闭压缩包"));
    connect(m_close, &QToolButton::clicked, this,
            [this]() { emit closeRequested(); });
    // B5-03:读取中给「取消」(独立属性,关闭钮在读取中照旧隐藏)。
    m_cancel = new QToolButton(this);
    m_cancel->setText(tr("取消"));
    m_cancel->setAutoRaise(true);
    m_cancel->setCursor(Qt::PointingHandCursor);
    m_cancel->setProperty("janusArcCancel", true);
    m_cancel->setAccessibleName(tr("取消读取压缩包"));
    connect(m_cancel, &QToolButton::clicked, this, [this]() { emit closeRequested(); });

    m_layout->addWidget(m_icon);
    m_layout->addWidget(m_name);
    m_layout->addWidget(m_badge);
    m_layout->addWidget(m_meta);
    m_layout->addWidget(m_shim, /*stretch=*/1);
    m_layout->addStretch(1);
    m_layout->addWidget(m_ro);
    m_layout->addWidget(m_cancel);
    m_layout->addWidget(m_close);

    applyMetrics();
    setLoading(QString(), 0);
}

void ArchiveModeBar::applyMetrics() {
    const int fh = fontMetrics().height();
    setFixedHeight(std::max(34, qRound(fh * 2.4)));
    m_layout->setContentsMargins(std::max(8, qRound(fh * 0.7)), 0,
                                 std::max(8, qRound(fh * 0.7)), 0);
    m_layout->setSpacing(std::max(6, qRound(fh * 0.5)));
    const int side = std::max(14, fh);
    m_icon->setPixmap(IconRepository::icon(
                          QStringLiteral("archive"),
                          palette().color(QPalette::WindowText), side)
                          .pixmap(side, side));
    m_shim->setFixedHeight(std::max(6, qRound(fh * 0.4)));
}

void ArchiveModeBar::relayoutState() {
    m_badge->setVisible(!m_loading && !m_badge->text().isEmpty());
    m_ro->setVisible(!m_loading);
    m_close->setVisible(!m_loading);
    m_cancel->setVisible(m_loading);
    m_shim->setVisible(m_loading);
}

void ArchiveModeBar::setLoading(const QString& archiveName, int imagesSoFar) {
    m_loading = true;
    m_name->setText(archiveName.isEmpty() ? tr("正在读取压缩包…")
                                          : archiveName);
    m_badge->clear();
    // 片2 复核低1:计数出现后保留「进行中」主文案,组合呈现(设计 loadbar
    // 主文案+计数并存的形态)。
    m_meta->setText(imagesSoFar > 0
                        ? tr("正在读取压缩包… 已抽取 %1 张图片").arg(imagesSoFar)
                        : tr("正在读取压缩包…"));
    relayoutState();
}

void ArchiveModeBar::setReady(const QString& archiveName,
                              const QString& formatBadge, int imageCount,
                              quint64 unpackedBytes, quint64 fileBytes) {
    m_loading = false;
    m_name->setText(archiveName);
    m_badge->setText(formatBadge);
    QString meta = tr("%1 张图片").arg(imageCount);
    if (unpackedBytes > 0) {
        meta += QStringLiteral(" · ")
                + tr("解压 %1").arg(QLocale().formattedDataSize(
                      qint64(unpackedBytes), 1));
        if (fileBytes > 0 && fileBytes < unpackedBytes) {
            const int pct =
                int((double(fileBytes) / double(unpackedBytes)) * 100.0 + 0.5);
            meta += QStringLiteral(" · ") + tr("压缩率 %1%").arg(pct);
        }
    }
    m_meta->setText(meta);
    relayoutState();
}

void ArchiveModeBar::setError(const QString& archiveName, const QString& why) {
    m_loading = false;                  // 停 shimmer,关闭钮/只读徽标复显
    m_name->setText(archiveName);
    m_badge->clear();
    m_meta->setText(QStringLiteral("⚠ ") + why);
    relayoutState();
}

QString ArchiveModeBar::metaTextForTest() const { return m_meta->text(); }

void ArchiveModeBar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::PaletteChange)
        applyMetrics();
}

}  // namespace janus::ui
