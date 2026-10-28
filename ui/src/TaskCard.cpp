#include <QCoreApplication>
#include "TaskCard.h"
#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSpacerItem>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace janus::ui {

TaskCard::TaskCard(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("taskCard"));
    setFocusPolicy(Qt::NoFocus);
    const int fh = fontMetrics().height();
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(int(std::lround(fh * 0.8)), int(std::lround(fh * 0.7)),
                            int(std::lround(fh * 0.8)), int(std::lround(fh * 0.7)));
    col->setSpacing(int(std::lround(fh * 0.45)));
    auto* row = new QHBoxLayout;
    row->setSpacing(int(std::lround(fh * 0.6)));
    m_icon = new QLabel(this);
    row->addWidget(m_icon);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("taskCardTitle"));
    row->addWidget(m_title, 1);
    m_readout = new QLabel(this);
    m_readout->setObjectName(QStringLiteral("taskCardReadout"));
    QFont mono = m_readout->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas")});
    mono.setPixelSize(12);
    m_readout->setFont(mono);
    row->addWidget(m_readout);
    m_view = new QToolButton(this);
    m_view->setObjectName(QStringLiteral("taskCardView"));
    m_view->setText(qtTrId("查看任务"));
    m_view->setFocusPolicy(Qt::NoFocus);   // 不抢画布的键盘焦点
    m_view->setCursor(Qt::PointingHandCursor);
    m_view->setAutoRaise(true);
    row->addWidget(m_view);
    col->addLayout(row);
    m_barSpace = new QSpacerItem(0, 6, QSizePolicy::Expanding, QSizePolicy::Fixed);
    col->addSpacerItem(m_barSpace);

    connect(m_view, &QToolButton::clicked, this, [this] {
        dismiss();
        emit viewRequested();
    });
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (underMouse()) {   // 指针停在卡上(多半要点「查看任务」):先不收
            m_timer.start(1000);
            return;
        }
        hide();
    });
    if (parent) parent->installEventFilter(this);   // 画布尺寸变化时重新贴顶居中
    m_accent = palette().color(QPalette::Link);
    m_track = palette().color(QPalette::Base);
    m_trackEdge = palette().color(QPalette::Mid);
    m_fill = palette().color(QPalette::Highlight);
    renderIcon();
    hide();
}

void TaskCard::setTask(const QString& title, int done, int total, int etaSeconds) {
    m_title->setText(qtTrId("%1正在后台运行").arg(title));
    // 读数里的序号是正在处理的那一张,进度条是已处理完的比例。
    const int position = std::min(done + 1, std::max(total, 1));
    QString readout = QStringLiteral("%1 / %2").arg(position).arg(total);
    if (etaSeconds >= 0) readout += QStringLiteral(" · ") + qtTrId("剩余 ~%1s").arg(etaSeconds);
    m_readout->setText(readout);
    m_fraction = total > 0 ? std::clamp(double(done) / total, 0.0, 1.0) : 0.0;
    setAccessibleName(m_title->text() + QStringLiteral(" · ") + readout);
    setToolTip(qtTrId("切换模式不会中断任务；需要停止时请在%1窗口里取消。").arg(title));
    setAccessibleDescription(toolTip());
    if (isVisible()) place();
    update();
}

void TaskCard::popup(int timeoutMs) {
    place();
    show();
    raise();
    m_timer.start(timeoutMs);
}

void TaskCard::dismiss() {
    m_timer.stop();
    hide();
}

void TaskCard::setColors(const QColor& accent, const QColor& track, const QColor& trackEdge,
                         const QColor& fill) {
    m_accent = accent;
    m_track = track;
    m_trackEdge = trackEdge;
    m_fill = fill;
    renderIcon();
    update();
}

void TaskCard::renderIcon() {
    const int side = std::max(14, int(std::lround(fontMetrics().height() * 1.1)));
    m_icon->setPixmap(IconRepository::pixmap(QStringLiteral("batch"), m_accent, side));
}

void TaskCard::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    const int fh = fontMetrics().height();
    // 设计稿宽 580、贴画布顶部;窄画布时左右各留一个间距。
    const int gap = std::max(12, int(std::lround(fh * 1.2)));
    const int width = std::min(p->width() - 2 * gap, std::max(sizeHint().width(), fh * 34));
    resize(std::max(width, 0), sizeHint().height());
    move((p->width() - this->width()) / 2, gap);
}

void TaskCard::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);
    const QRect bar = m_barSpace ? m_barSpace->geometry() : QRect();
    if (bar.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track = QRectF(bar).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = track.height() / 2;
    p.setPen(QPen(m_trackEdge, 1));
    p.setBrush(m_track);
    p.drawRoundedRect(track, radius, radius);
    if (m_fraction <= 0) return;
    QRectF fill = track;
    fill.setWidth(std::max(track.height(), track.width() * m_fraction));
    p.setPen(Qt::NoPen);
    p.setBrush(m_fill);
    p.drawRoundedRect(fill, radius, radius);
}

bool TaskCard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) place();
    return QFrame::eventFilter(watched, event);
}

bool TaskCard::event(QEvent* event) {
    const bool handled = QFrame::event(event);
    if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::FontChange)
        renderIcon();
    return handled;
}

}  // namespace janus::ui
