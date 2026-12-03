#include "RawDevelopDialog.h"

#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace janus::ui {
using namespace janus::uikit;

namespace {

constexpr int kPreviewEdge = 1600;   // 预览只算到这么大,拖滑块不卡

JanusSlider* slider(int lo, int hi, QWidget* parent, const QString& name, const QString& accessible) {
    auto* s = new JanusSlider(Qt::Horizontal, parent);
    s->setKnobStyle(JanusSlider::KnobStyle::Outline);
    s->setRange(lo, hi);
    s->setObjectName(name);
    s->setAccessibleName(accessible);
    return s;
}

QHBoxLayout* sliderRow(QSlider* s, QLabel* value) {
    auto* row = new QHBoxLayout;
    row->addWidget(s, 1);
    value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("+0.00 EV")));
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(value);
    return row;
}

}  // namespace

RawDevelopDialog::RawDevelopDialog(const QString& path, const QImage& embedded, QSize fullSize,
                                   const core::RawDevelopParams& params, QWidget* parent)
    : QDialog(parent), m_path(path), m_fullSize(fullSize) {
    setObjectName(QStringLiteral("rawDevelopDialog"));
    setWindowTitle(qtTrId("RAW 显影"));
    fitDialogToScreen(this, QSize(1180, 760), QSize(920, 620));
    m_embedded = embedded.width() > kPreviewEdge || embedded.height() > kPreviewEdge
        ? embedded.scaled(kPreviewEdge, kPreviewEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : embedded;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("rawPreview"));
    m_preview->setMinimumSize(240, 180);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_preview->setAlignment(Qt::AlignCenter);
    stageLay->addWidget(m_preview, 1);
    m_compare = new CompareSegment(
        {QStringLiteral("rawViewBefore"), QStringLiteral("rawViewCompare"), QStringLiteral("rawViewAfter")}, stage);
    connect(m_compare, &CompareSegment::currentChanged, this, [this](int) { renderPreview(); });
    m_tag = new StageTag(stage);
    body->addWidget(stage, 1);

    auto* panel = new EditPanel(this);
    panel->setFixedWidth(380);
    body->addWidget(panel);
    buildPanel(panel);

    auto* footer = new EditFooter(this);
    footer->setHistoryVisible(false);
    footer->applySaveAsButton()->hide();
    root->addWidget(footer);
    connect(footer->resetButton(), &QPushButton::clicked, this, [this] { setParams({}); });
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, &QDialog::accept);

    m_poll = new QTimer(this);
    m_poll->setInterval(150);
    connect(m_poll, &QTimer::timeout, this, &RawDevelopDialog::refreshTiers);
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(60);
    connect(m_debounce, &QTimer::timeout, this, &RawDevelopDialog::renderPreview);
    connect(&m_watcher, &QFutureWatcher<Decoded>::finished, this, &RawDevelopDialog::decodeFinished);

    setParams(params);
    m_debounce->stop();
    renderPreview();
    startDecode();
}

RawDevelopDialog::~RawDevelopDialog() {
    if (m_cancel) m_cancel->store(true);
    m_watcher.waitForFinished();
}

void RawDevelopDialog::buildPanel(EditPanel* panel) {
    auto* tiers = new EditSection(qtTrId("画质层级"), panel);
    const QString names[3] = {qtTrId("预览"), qtTrId("全尺寸"), qtTrId("导出")};
    const QString subs[3] = {
        qtTrId("内嵌 JPEG · %1 px · 立即可用").arg(qMax(m_embedded.width(), m_embedded.height())),
        qtTrId("%1 × %2 · 按当前参数解码").arg(m_fullSize.width()).arg(m_fullSize.height()),
        qtTrId("全尺寸 · 16 位 · 只在另存时生成")};
    for (int i = 0; i < 3; ++i) {
        auto* row = new QFrame(tiers);
        row->setObjectName(QStringLiteral("rawTier%1").arg(i));
        row->setProperty("janusChip", true);
        auto* lay = new QHBoxLayout(row);
        lay->setContentsMargins(10, 7, 10, 7);
        auto* text = new QVBoxLayout;
        text->setSpacing(1);
        auto* name = new QLabel(names[i], row);
        QFont f = name->font();
        f.setWeight(QFont::DemiBold);
        name->setFont(f);
        auto* sub = new QLabel(subs[i], row);
        sub->setProperty("janusRole", QStringLiteral("rowDesc"));
        if (i == 1) m_fullSub = sub;
        text->addWidget(name);
        text->addWidget(sub);
        lay->addLayout(text, 1);
        m_tierState[i] = new QLabel(row);
        m_tierState[i]->setObjectName(QStringLiteral("rawTierState%1").arg(i));
        m_tierState[i]->setProperty("janusRole", QStringLiteral("rowDesc"));
        lay->addWidget(m_tierState[i]);
        m_tierRow[i] = row;
        tiers->addWidget(row);
    }
    m_tierRow[2]->setToolTip(qtTrId("另存为时按全尺寸 16 位输出"));
    panel->addSection(tiers);

    auto* develop = new EditSection(qtTrId("显影参数"), panel);
    m_exposure = slider(-300, 300, develop, QStringLiteral("rawExposure"), qtTrId("曝光"));
    m_exposureValue = new QLabel(develop);
    develop->addRow(qtTrId("曝光"), sliderRow(m_exposure, m_exposureValue));
    m_wb = new EditSegment({qtTrId("拍摄时"), qtTrId("自动"), qtTrId("自定义")},
                           {QStringLiteral("rawWbAsShot"), QStringLiteral("rawWbAuto"), QStringLiteral("rawWbCustom")},
                           develop);
    m_wb->setObjectName(QStringLiteral("rawWhiteBalance"));
    develop->addRow(qtTrId("白平衡"), m_wb);
    m_temperature = slider(2000, 12000, develop, QStringLiteral("rawTemperature"), qtTrId("色温"));
    m_temperature->setSingleStep(50);
    m_temperatureValue = new QLabel(develop);
    m_temperatureRow = develop->addRow(qtTrId("色温"), sliderRow(m_temperature, m_temperatureValue));
    m_tint = slider(-100, 100, develop, QStringLiteral("rawTint"), qtTrId("色调"));
    m_tintValue = new QLabel(develop);
    m_tintRow = develop->addRow(qtTrId("色调"), sliderRow(m_tint, m_tintValue));
    m_highlight = slider(0, 100, develop, QStringLiteral("rawHighlight"), qtTrId("高光恢复"));
    m_highlightValue = new QLabel(develop);
    develop->addRow(qtTrId("高光恢复"), sliderRow(m_highlight, m_highlightValue));
    m_denoise = slider(0, 100, develop, QStringLiteral("rawDenoise"), qtTrId("降噪"));
    m_denoiseValue = new QLabel(develop);
    develop->addRow(qtTrId("降噪"), sliderRow(m_denoise, m_denoiseValue));
    m_sharpen = slider(0, 100, develop, QStringLiteral("rawSharpen"), qtTrId("锐化"));
    m_sharpenValue = new QLabel(develop);
    develop->addRow(qtTrId("锐化"), sliderRow(m_sharpen, m_sharpenValue));
    panel->addSection(develop);

    m_note = new EditNote(panel);
    m_note->setObjectName(QStringLiteral("rawFallbackNote"));
    m_note->setMessage(qtTrId("预览先用内嵌 JPEG"), qtTrId("：解码完成前，看到的颜色可能与最终结果略有差异。"),
                       EditNote::Tone::Warn);
    panel->addWidget(m_note);

    for (QSlider* s : {m_exposure, m_temperature, m_tint, m_highlight, m_denoise, m_sharpen})
        connect(s, &QSlider::valueChanged, this, &RawDevelopDialog::paramsChanged);
    connect(m_wb, &EditSegment::currentChanged, this, &RawDevelopDialog::paramsChanged);
}

core::RawDevelopParams RawDevelopDialog::params() const {
    core::RawDevelopParams p;
    p.whiteBalance = core::RawDevelopParams::WhiteBalance(m_wb->current());
    p.temperature = m_temperature->value();
    p.tint = m_tint->value();
    p.highlight = m_highlight->value();
    p.exposure = m_exposure->value() / 100.0;
    p.denoise = m_denoise->value();
    p.sharpen = m_sharpen->value();
    return p;
}

void RawDevelopDialog::setParams(const core::RawDevelopParams& p) {
    for (QSlider* s : {m_exposure, m_temperature, m_tint, m_highlight, m_denoise, m_sharpen}) s->blockSignals(true);
    m_exposure->setValue(qRound(p.exposure * 100));
    m_temperature->setValue(qRound(p.temperature));
    m_tint->setValue(qRound(p.tint));
    m_highlight->setValue(p.highlight);
    m_denoise->setValue(p.denoise);
    m_sharpen->setValue(p.sharpen);
    for (QSlider* s : {m_exposure, m_temperature, m_tint, m_highlight, m_denoise, m_sharpen}) s->blockSignals(false);
    m_wb->setCurrent(int(p.whiteBalance));
    paramsChanged();
}

void RawDevelopDialog::paramsChanged() {
    const core::RawDevelopParams p = params();
    const QLocale locale;
    m_exposureValue->setText(QStringLiteral("%1%2 EV").arg(p.exposure > 0 ? QStringLiteral("+") : QString())
                                 .arg(locale.toString(p.exposure, 'f', 2)));
    m_temperatureValue->setText(QStringLiteral("%1 K").arg(qRound(p.temperature)));
    m_tintValue->setText(QString::number(qRound(p.tint)));
    m_highlightValue->setText(QString::number(p.highlight));
    m_denoiseValue->setText(qtTrId("亮度 %1").arg(p.denoise));
    m_sharpenValue->setText(QString::number(p.sharpen));
    const bool custom = p.whiteBalance == core::RawDevelopParams::WhiteBalance::Custom;
    m_temperatureRow->setVisible(custom);
    m_tintRow->setVisible(custom);
    // 解码层参数变了要重新解;否则只在已解好的半尺寸图上重算图像层。
    if (!m_decoded.isNull() && !p.sameDecode(m_decodedFor)) startDecode();
    m_debounce->start();
}

void RawDevelopDialog::startDecode() {
    if (m_decoding) {
        m_decodeAgain = true;
        if (m_cancel) m_cancel->store(true);
        return;
    }
    m_decoding = true;
    m_decodeAgain = false;
    m_decodedFor = params();
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<std::atomic_int>(0);
    const auto cancel = m_cancel;
    const auto progress = m_progress;
    const QString path = m_path;
    const core::RawDevelopParams p = m_decodedFor;
    m_watcher.setFuture(QtConcurrent::run([path, p, cancel, progress] {
        Decoded out;
        out.preview = core::decodeRaw(path, p, true, cancel.get(), progress.get(), &out.full);
        if (out.preview.width() > kPreviewEdge || out.preview.height() > kPreviewEdge)
            out.preview = out.preview.scaled(kPreviewEdge, kPreviewEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return out;
    }));
    m_poll->start();
    refreshTiers();
}

void RawDevelopDialog::decodeFinished() {
    m_decoding = false;
    const Decoded result = m_watcher.result();
    if (m_decodeAgain) {
        startDecode();
        return;
    }
    m_poll->stop();
    if (!result.preview.isNull()) m_decoded = result.preview;
    if (result.full.isValid() && result.full != m_fullSize) {   // 没显影过时只知道内嵌预览的尺寸
        m_fullSize = result.full;
        m_fullSub->setText(qtTrId("%1 × %2 · 按当前参数解码").arg(m_fullSize.width()).arg(m_fullSize.height()));
    }
    setProperty("decodedPreview", !m_decoded.isNull());
    refreshTiers();
    renderPreview();
}

void RawDevelopDialog::renderPreview() {
    const bool decoded = !m_decoded.isNull();
    const QImage base = decoded ? m_decoded : m_embedded;
    if (base.isNull()) return;
    const double scale = m_fullSize.width() > 0 ? double(base.width()) / m_fullSize.width() : 1.0;
    // 内嵌 JPEG 已经是冲洗过的图:没解完前只能叠图像层参数做近似。
    const QImage developed = core::developDecoded(base, params(), scale);
    const int mode = m_compare->current();
    QImage shown = (mode == 0 ? m_embedded : developed).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (mode == 1 && !m_embedded.isNull()) {
        QPainter painter(&shown);
        const QImage left = m_embedded.scaled(shown.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        painter.drawImage(QRect(0, 0, shown.width() / 2, shown.height()), left, QRect(0, 0, shown.width() / 2, shown.height()));
        painter.setPen(QPen(QColor(255, 255, 255, 200), 1));
        painter.drawLine(shown.width() / 2, 0, shown.width() / 2, shown.height());
    }
    const QSize box = m_preview->size().isEmpty() ? QSize(640, 480) : m_preview->size();
    m_preview->setPixmap(QPixmap::fromImage(shown.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    m_tag->setTag(decoded ? qtTrId("全尺寸 · %1 × %2").arg(m_fullSize.width()).arg(m_fullSize.height())
                          : qtTrId("预览 · 内嵌 JPEG %1 px").arg(qMax(m_embedded.width(), m_embedded.height())));
}

void RawDevelopDialog::refreshTiers() {
    const bool decoded = !m_decoded.isNull() && !m_decoding;
    const int permille = m_progress ? m_progress->load() : 0;
    m_tierState[0]->setText(decoded ? qtTrId("备用") : qtTrId("使用中"));
    m_tierState[1]->setText(m_decoding ? qtTrId("解码中 %1%").arg(permille / 10)
                                       : decoded ? qtTrId("使用中") : qtTrId("解码失败"));
    for (int i = 0; i < 2; ++i) {
        const bool active = decoded ? i == 1 : i == 0;
        m_tierRow[i]->setProperty("janusChip", !active);
        m_tierRow[i]->setProperty("janusNoteAccent", active);
        m_tierRow[i]->style()->unpolish(m_tierRow[i]);
        m_tierRow[i]->style()->polish(m_tierRow[i]);
    }
    m_note->setVisible(!decoded);
}

}  // namespace janus::ui
