#include "ProgressDialog.h"

#include "janus/core/ThemeTokens.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace janus::ui {

ProgressDialog::ProgressDialog(const QString& title, const QString& head, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("janusProgressDialog"));
    setWindowTitle(title);
    setWindowModality(Qt::WindowModal);

    const int fh = fontMetrics().height();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.25), qRound(fh * 1.25), qRound(fh * 1.25), fh);
    root->setSpacing(qRound(fh * 0.6));

    m_head = new QLabel(head, this);
    m_head->setObjectName(QStringLiteral("progressHead"));
    m_head->setProperty("janusRole", QStringLiteral("dialogTitle"));
    m_head->setWordWrap(true);
    root->addWidget(m_head);
    m_sub = new QLabel(this);
    m_sub->setObjectName(QStringLiteral("progressSub"));
    m_sub->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_sub->setWordWrap(true);
    m_sub->hide();
    root->addWidget(m_sub);

    // 进度条:6px 发丝轨道 + 强调环色填充(设计 B3-15);不确定型由 Qt 走忙碌动画。
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const auto mode = dark ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
    m_bar = new QProgressBar(this);
    m_bar->setObjectName(QStringLiteral("progressBar"));
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(6);
    m_bar->setRange(0, 0);
    m_bar->setStyleSheet(QStringLiteral(
        "QProgressBar#progressBar{border:none;border-radius:3px;background:%1;}"
        "QProgressBar#progressBar::chunk{border-radius:3px;background:%2;}")
        .arg(core::tokenColor(plugin::ThemeToken::Hairline, mode).name(),
             core::chromeColor(core::ChromeToken::AccentRing, mode).name()));
    root->addWidget(m_bar);

    QFont mono = font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")});
    auto* row = new QHBoxLayout();
    row->setSpacing(fh);
    m_detail = new QLabel(this);
    m_detail->setObjectName(QStringLiteral("progressDetail"));
    m_detail->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_detail->setFont(mono);
    m_detail->hide();   // 空读数不占行(恢复完整像素没有进度来源)
    row->addWidget(m_detail, 1);
    m_readout = new QLabel(this);
    m_readout->setObjectName(QStringLiteral("progressReadout"));
    QFont bold = mono;
    bold.setWeight(QFont::DemiBold);
    m_readout->setFont(bold);
    m_readout->hide();
    row->addWidget(m_readout);
    root->addLayout(row);

    auto* foot = new QHBoxLayout();
    foot->addStretch(1);
    m_cancel = new QPushButton(qtTrId("取消"), this);
    m_cancel->setObjectName(QStringLiteral("progressCancel"));
    connect(m_cancel, &QPushButton::clicked, this, &ProgressDialog::cancel);
    foot->addWidget(m_cancel);
    root->addSpacing(qRound(fh * 0.3));
    root->addLayout(foot);

    setMinimumWidth(qRound(fh * 30.0));
    m_clock.start();
    m_showTimer.setSingleShot(true);
    connect(&m_showTimer, &QTimer::timeout, this, [this] {
        if (!m_finished) show();
    });
    m_showTimer.start(150);
}

void ProgressDialog::setHead(const QString& text) { m_head->setText(text); }

void ProgressDialog::setSub(const QString& text) {
    m_sub->setText(text);
    m_sub->setVisible(!text.isEmpty());
}

void ProgressDialog::setDetail(const QString& text) {
    m_detail->setText(text);
    m_detail->setVisible(!text.isEmpty());
}

void ProgressDialog::setRange(int minimum, int maximum) {
    m_min = minimum;
    m_max = std::max(minimum, maximum);
    m_bar->setRange(m_min, m_max);
    m_value = std::clamp(m_value, m_min, m_max);
    refreshReadout();
}

void ProgressDialog::setValue(int value) {
    value = std::clamp(value, m_min, m_max);
    if (value == m_value && !m_readout->text().isEmpty()) return;
    m_value = value;
    if (m_max > m_min) m_bar->setValue(value);
    refreshReadout();
}

void ProgressDialog::setMinimumDuration(int ms) {
    if (m_finished || isVisible()) return;
    m_showTimer.start(std::max(0, ms));
}

void ProgressDialog::finish() {
    m_finished = true;
    m_showTimer.stop();
    hide();
}

void ProgressDialog::reject() { cancel(); }

void ProgressDialog::closeEvent(QCloseEvent* event) {
    event->ignore();   // 关窗 = 取消;收起由宿主 finish() / 析构完成
    cancel();
}

void ProgressDialog::cancel() {
    if (m_finished || m_canceled) return;
    m_canceled = true;
    m_cancel->setEnabled(false);
    emit canceled();
}

// 「剩余约 N 秒 · P%」:按已用时间与完成比例线性外推;不足 5% 或不到 0.8 秒时只给百分比,
// 不确定型不写读数。
void ProgressDialog::refreshReadout() {
    m_readout->setVisible(m_max > m_min);
    if (m_max <= m_min) {
        m_readout->clear();
        return;
    }
    const double frac = double(m_value - m_min) / double(m_max - m_min);
    const QString pct = QStringLiteral("%1%").arg(qRound(frac * 100.0));
    const qint64 ms = m_clock.elapsed();
    if (frac < 0.05 || frac >= 1.0 || ms < 800) {
        m_readout->setText(pct);
        return;
    }
    const int secs = int(std::ceil(double(ms) * (1.0 - frac) / frac / 1000.0));
    const QString eta = secs >= 90 ? qtTrId("剩余约 %1 分钟").arg((secs + 59) / 60)
                                   : qtTrId("剩余约 %1 秒").arg(std::max(1, secs));
    m_readout->setText(eta + QStringLiteral(" · ") + pct);
}

}  // namespace janus::ui
