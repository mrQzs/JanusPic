#include "MattingDialog.h"

#include "MattingEngine.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/ui/JanusSlider.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace matting {

namespace {

constexpr int kPreviewLongEdge = 1200;
constexpr int kPreviewDebounceMs = 180;

enum OutputPreset {
    TransparentPreset = 0,
    WhitePreset,
    BlackPreset,
    IdBluePreset,
    IdRedPreset,
    CustomPreset,
};

const QColor kIdBlue(QStringLiteral("#3D8DDB"));
const QColor kIdRed(QStringLiteral("#D64B4B"));

QColor mixedColor(const QColor& a, const QColor& b, qreal amount) {
    const qreal t = std::clamp(amount, qreal(0), qreal(1));
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

QImage makePreviewSource(const QImage& source) {
    if (source.isNull()) return {};
    if (std::max(source.width(), source.height()) <= kPreviewLongEdge)
        return source;
    return source.scaled(kPreviewLongEdge, kPreviewLongEdge,
                         Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

void styleSegment(QPushButton* button, int index, int count) {
    button->setCheckable(true);
    button->setAutoExclusive(true);
    button->setAutoDefault(false);
    button->setCursor(Qt::PointingHandCursor);
    button->setProperty("janusSegment", true);
    button->setProperty("janusSegmentPos",
                        count == 1 ? QStringLiteral("only")
                        : index == 0 ? QStringLiteral("first")
                        : index == count - 1 ? QStringLiteral("last")
                                             : QStringLiteral("mid"));
}

QIcon swatchIcon(const QColor& color, bool checkerboard = false) {
    QPixmap pixmap(22, 22);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QRect area = pixmap.rect().adjusted(2, 2, -2, -2);
    if (checkerboard) {
        const QColor light(232, 235, 239);
        const QColor dark(177, 183, 191);
        constexpr int tile = 4;
        for (int y = area.top(); y <= area.bottom(); y += tile) {
            for (int x = area.left(); x <= area.right(); x += tile) {
                const bool alternate = ((x - area.left()) / tile
                                        + (y - area.top()) / tile) % 2;
                painter.fillRect(QRect(x, y, tile, tile),
                                 alternate ? dark : light);
            }
        }
    } else {
        painter.fillRect(area, color.isValid() ? color : Qt::transparent);
    }
    painter.setPen(QColor(90, 96, 106));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area.adjusted(0, 0, -1, -1));
    return QIcon(pixmap);
}

QLabel* sectionTitle(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    return label;
}

}  // namespace

// The canvas intentionally owns only preview-sized images.  The full source is
// retained by the dialog and is sampled through normalized coordinates.
class MattingCanvas final : public QWidget {
public:
    explicit MattingCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("mattingCanvas"));
        setMinimumSize(360, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
    }

    void setSource(const QImage& source) {
        m_source = source;
        update();
    }

    void setResult(const QImage& result) {
        m_result = result;
        m_mask = {};
        if (!result.isNull()) {
            const QImage argb = result.convertToFormat(QImage::Format_ARGB32);
            if (!argb.isNull()) {
                m_mask = QImage(argb.size(), QImage::Format_ARGB32);
                if (!m_mask.isNull()) {
                    for (int y = 0; y < argb.height(); ++y) {
                        const auto* src = reinterpret_cast<const QRgb*>(
                            argb.constScanLine(y));
                        auto* dst = reinterpret_cast<QRgb*>(m_mask.scanLine(y));
                        for (int x = 0; x < argb.width(); ++x) {
                            const int alpha = qAlpha(src[x]);
                            dst[x] = qRgb(alpha, alpha, alpha);
                        }
                    }
                }
            }
        }
        update();
    }

    void setViewMode(int mode) {
        m_viewMode = qBound(0, mode, 2);
        update();
    }

    void setOutput(bool transparent, const QColor& color) {
        m_transparentOutput = transparent;
        m_background = color;
        update();
    }

    void setPickEnabled(bool enabled) {
        m_pickEnabled = enabled;
        m_hover = {};
        setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
        update();
    }

    void setSampleHandler(std::function<void(const QPointF&)> handler) {
        m_sampleHandler = std::move(handler);
    }

    QRect displayRect() const {
        if (m_source.isNull()) return {};
        const int margin = qMax(16, fontMetrics().height());
        const int availableWidth = width() - 2 * margin;
        const int availableHeight = height() - 2 * margin;
        if (availableWidth <= 0 || availableHeight <= 0) return {};
        const qreal scale = std::min(qreal(availableWidth) / m_source.width(),
                                     qreal(availableHeight) / m_source.height());
        const int imageWidth = qMax(1, qRound(m_source.width() * scale));
        const int imageHeight = qMax(1, qRound(m_source.height() * scale));
        return QRect((width() - imageWidth) / 2,
                     (height() - imageHeight) / 2,
                     imageWidth, imageHeight);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const QColor window = palette().color(QPalette::Window);
        const QColor text = palette().color(QPalette::WindowText);
        painter.fillRect(rect(), mixedColor(window, text, 0.07));

        const QRect target = displayRect();
        if (m_source.isNull() || target.isEmpty()) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(rect(), Qt::AlignCenter, qtTrId("没有可预览的图片"));
            return;
        }

        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (m_viewMode == 0) {
            painter.drawImage(target, m_source);
        } else if (m_viewMode == 1) {
            if (m_mask.isNull()) {
                painter.setPen(palette().color(QPalette::Text));
                painter.drawText(target, Qt::AlignCenter, qtTrId("正在生成蒙版…"));
            } else {
                painter.drawImage(target, m_mask);
            }
        } else if (m_result.isNull()) {
            painter.drawImage(target, m_source);
        } else {
            if (m_transparentOutput) {
                const int tile = qBound(7, fontMetrics().height() / 2, 13);
                const QColor light = mixedColor(window, text, 0.10);
                const QColor dark = mixedColor(window, text, 0.20);
                painter.save();
                painter.setClipRect(target);
                for (int y = target.top(); y <= target.bottom(); y += tile) {
                    for (int x = target.left(); x <= target.right(); x += tile) {
                        const bool alternate = ((x - target.left()) / tile
                                                + (y - target.top()) / tile) % 2;
                        painter.fillRect(QRect(x, y, tile, tile),
                                         alternate ? dark : light);
                    }
                }
                painter.restore();
            } else {
                painter.fillRect(target, m_background);
            }
            painter.drawImage(target, m_result);
        }

        painter.setBrush(Qt::NoBrush);
        painter.setPen(mixedColor(text, window, 0.50));
        painter.drawRect(target.adjusted(0, 0, -1, -1));

        if (m_pickEnabled && target.contains(m_hover)) {
            const QColor accent = palette().color(QPalette::Highlight);
            painter.setPen(QPen(accent, 2));
            painter.drawEllipse(m_hover, 8, 8);
            painter.drawLine(m_hover + QPoint(-12, 0), m_hover + QPoint(-5, 0));
            painter.drawLine(m_hover + QPoint(5, 0), m_hover + QPoint(12, 0));
            painter.drawLine(m_hover + QPoint(0, -12), m_hover + QPoint(0, -5));
            painter.drawLine(m_hover + QPoint(0, 5), m_hover + QPoint(0, 12));
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (!m_pickEnabled || event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }
        const QRect target = displayRect();
        if (target.isEmpty() || !target.contains(event->position().toPoint())) return;
        const QPointF point = event->position();
        const QPointF normalized(
            std::clamp((point.x() - target.left()) / target.width(), 0.0, 1.0),
            std::clamp((point.y() - target.top()) / target.height(), 0.0, 1.0));
        if (m_sampleHandler) m_sampleHandler(normalized);
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_pickEnabled) {
            m_hover = event->position().toPoint();
            update();
        }
        QWidget::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        m_hover = {};
        update();
        QWidget::leaveEvent(event);
    }

private:
    QImage m_source;
    QImage m_result;
    QImage m_mask;
    int m_viewMode = 2;
    bool m_transparentOutput = true;
    QColor m_background = Qt::white;
    bool m_pickEnabled = false;
    QPoint m_hover;
    std::function<void(const QPointF&)> m_sampleHandler;
};

MattingDialog::MattingDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    m_workerPool.setMaxThreadCount(1);
    m_workerPool.setExpiryTimeout(-1);
    buildUi();

    m_canvas->setSource(m_previewSource);
    m_canvas->setSampleHandler(
        [this](const QPointF& point) { acceptBackgroundSample(point); });

    m_debounce = new QTimer(this);
    m_debounce->setObjectName(QStringLiteral("matPreviewDebounce"));
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(kPreviewDebounceMs);
    connect(m_debounce, &QTimer::timeout, this, &MattingDialog::startPreview);

    m_watcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watcher, &QFutureWatcher<WorkResult>::finished,
            this, &MattingDialog::finishWork);

    setProperty("previewReady", false);
    setProperty("busy", false);
    setProperty("previewScale", 0.0);
    setProperty("previewFeatherRadius", -1);
    if (m_source.isNull()) {
        m_status->setText(qtTrId("没有可处理的图片。"));
    } else if (!matting::canProcess(m_source)) {
        m_status->setText(qtTrId("图片尺寸或内存需求超出安全限制。"));
    } else {
        m_status->setText(qtTrId("正在本机分析背景…"));
        QTimer::singleShot(0, this, &MattingDialog::schedulePreview);
    }
}

MattingDialog::~MattingDialog() {
    if (m_debounce) m_debounce->stop();
    if (m_jobCancel) m_jobCancel->store(true, std::memory_order_release);
    if (m_watcher) disconnect(m_watcher, nullptr, this, nullptr);
    m_workerPool.clear();
    // Plugin code must not remain on a worker stack after the DLL is unloaded.
    m_workerPool.waitForDone();
}

void MattingDialog::buildUi() {
    setObjectName(QStringLiteral("mattingDialog"));
    setWindowTitle(qtTrId("抠图 / 移除背景"));
    const QFontMetrics metrics(font());
    resize(qMax(980, metrics.averageCharWidth() * 112),
           qMax(640, metrics.height() * 36));
    setMinimumSize(qMax(820, metrics.averageCharWidth() * 88),
                   qMax(560, metrics.height() * 30));

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->setSpacing(qMax(12, metrics.averageCharWidth() * 2));
    root->addLayout(body, 1);

    auto* canvasColumn = new QVBoxLayout;
    auto* viewRow = new QHBoxLayout;
    m_viewGroup = new QButtonGroup(this);
    m_viewGroup->setExclusive(true);
    const QStringList viewLabels{qtTrId("原图"), qtTrId("蒙版"), qtTrId("结果")};
    const QStringList viewNames{QStringLiteral("matViewOriginal"),
                                QStringLiteral("matViewMask"),
                                QStringLiteral("matViewResult")};
    for (int i = 0; i < viewLabels.size(); ++i) {
        auto* button = new QPushButton(viewLabels.at(i), this);
        button->setObjectName(viewNames.at(i));
        styleSegment(button, i, viewLabels.size());
        m_viewGroup->addButton(button, i);
        m_viewButtons.push_back(button);
        viewRow->addWidget(button);
    }
    m_viewButtons.at(2)->setChecked(true);
    connect(m_viewGroup, &QButtonGroup::idClicked,
            this, &MattingDialog::setViewMode);
    viewRow->addStretch(1);
    canvasColumn->addLayout(viewRow);

    m_canvas = new MattingCanvas(this);
    canvasColumn->addWidget(m_canvas, 1);
    body->addLayout(canvasColumn, 1);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("matControlsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(qMax(286, metrics.averageCharWidth() * 34));
    scroll->setMaximumWidth(qMax(360, metrics.averageCharWidth() * 43));

    m_controlsPanel = new QWidget(scroll);
    m_controlsPanel->setObjectName(QStringLiteral("matControls"));
    auto* controls = new QVBoxLayout(m_controlsPanel);
    controls->setContentsMargins(4, 0, 4, 0);

    auto* hint = new QLabel(
        qtTrId("全部在本机完成，适合纯色或近纯色背景。复杂背景可更换背景样本并调整容差。"),
        m_controlsPanel);
    hint->setObjectName(QStringLiteral("matHint"));
    hint->setWordWrap(true);
    controls->addWidget(hint);
    controls->addSpacing(8);

    controls->addWidget(sectionTitle(qtTrId("背景样本"), m_controlsPanel));
    auto* sampleRow = new QHBoxLayout;
    m_sampleGroup = new QButtonGroup(this);
    m_sampleGroup->setExclusive(true);
    m_autoSample = new QPushButton(qtTrId("自动边缘"), m_controlsPanel);
    m_pickSample = new QPushButton(qtTrId("背景吸管"), m_controlsPanel);
    m_autoSample->setObjectName(QStringLiteral("matAutoSample"));
    m_pickSample->setObjectName(QStringLiteral("matPickBackground"));
    styleSegment(m_autoSample, 0, 2);
    styleSegment(m_pickSample, 1, 2);
    m_sampleGroup->addButton(m_autoSample, 0);
    m_sampleGroup->addButton(m_pickSample, 1);
    m_autoSample->setChecked(true);
    // The first proxy is built asynchronously.  Picking before it exists would
    // stop the only scheduled preview while leaving an empty canvas to click.
    m_pickSample->setEnabled(false);
    m_autoSample->setToolTip(qtTrId("从图片四周自动估计相连的背景颜色"));
    m_pickSample->setToolTip(qtTrId("在原图中单击要移除的背景颜色"));
    sampleRow->addWidget(m_autoSample);
    sampleRow->addWidget(m_pickSample);
    controls->addLayout(sampleRow);
    connect(m_autoSample, &QPushButton::clicked,
            this, &MattingDialog::useAutomaticSample);
    connect(m_pickSample, &QPushButton::clicked,
            this, &MattingDialog::armBackgroundPicker);

    auto* sampleInfo = new QHBoxLayout;
    sampleInfo->addWidget(new QLabel(qtTrId("当前样本"), m_controlsPanel));
    m_sampleSwatch = new QPushButton(m_controlsPanel);
    m_sampleSwatch->setObjectName(QStringLiteral("matSampleColor"));
    m_sampleSwatch->setFlat(true);
    m_sampleSwatch->setFocusPolicy(Qt::NoFocus);
    m_sampleSwatch->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_sampleSwatch->setAccessibleName(qtTrId("当前背景样本颜色"));
    sampleInfo->addWidget(m_sampleSwatch);
    sampleInfo->addStretch(1);
    controls->addLayout(sampleInfo);
    updateSampleSwatch();

    controls->addSpacing(8);
    auto* toleranceLabelRow = new QHBoxLayout;
    toleranceLabelRow->addWidget(new QLabel(qtTrId("颜色容差"), m_controlsPanel));
    toleranceLabelRow->addStretch(1);
    m_toleranceValue = new QLabel(QStringLiteral("36"), m_controlsPanel);
    m_toleranceValue->setObjectName(QStringLiteral("matToleranceValue"));
    toleranceLabelRow->addWidget(m_toleranceValue);
    controls->addLayout(toleranceLabelRow);
    m_tolerance = new janus::ui::JanusSlider(Qt::Horizontal, m_controlsPanel);
    m_tolerance->setObjectName(QStringLiteral("matTolerance"));
    m_tolerance->setRange(0, 255);
    m_tolerance->setValue(36);
    m_tolerance->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    m_tolerance->setToolTip(qtTrId("值越大，移除的相近背景颜色越多"));
    controls->addWidget(m_tolerance);

    auto* featherLabelRow = new QHBoxLayout;
    featherLabelRow->addWidget(new QLabel(qtTrId("边缘羽化"), m_controlsPanel));
    featherLabelRow->addStretch(1);
    m_featherValue = new QLabel(qtTrId("2 px"), m_controlsPanel);
    m_featherValue->setObjectName(QStringLiteral("matFeatherValue"));
    featherLabelRow->addWidget(m_featherValue);
    controls->addLayout(featherLabelRow);
    m_feather = new janus::ui::JanusSlider(Qt::Horizontal, m_controlsPanel);
    m_feather->setObjectName(QStringLiteral("matFeather"));
    m_feather->setRange(0, 40);
    m_feather->setValue(2);
    m_feather->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    m_feather->setToolTip(qtTrId("柔化前景边缘，单位为源图片像素"));
    controls->addWidget(m_feather);

    m_decontaminate = new QCheckBox(qtTrId("净化边缘颜色"), m_controlsPanel);
    m_decontaminate->setObjectName(QStringLiteral("matDecontaminate"));
    m_decontaminate->setChecked(true);
    m_decontaminate->setToolTip(qtTrId("减少半透明边缘残留的背景色"));
    controls->addWidget(m_decontaminate);
    m_invert = new QCheckBox(qtTrId("反相蒙版"), m_controlsPanel);
    m_invert->setObjectName(QStringLiteral("matInvert"));
    m_invert->setToolTip(qtTrId("交换保留区域和移除区域"));
    controls->addWidget(m_invert);

    connect(m_tolerance, &QSlider::valueChanged, this, [this](int value) {
        m_toleranceValue->setText(QString::number(value));
        schedulePreview();
    });
    connect(m_feather, &QSlider::valueChanged, this, [this](int value) {
        m_featherValue->setText(qtTrId("%1 px").arg(value));
        schedulePreview();
    });
    connect(m_decontaminate, &QCheckBox::toggled,
            this, [this] { schedulePreview(); });
    connect(m_invert, &QCheckBox::toggled,
            this, [this] { schedulePreview(); });

    controls->addSpacing(10);
    controls->addWidget(sectionTitle(qtTrId("输出背景"), m_controlsPanel));
    auto* outputGrid = new QGridLayout;
    outputGrid->setHorizontalSpacing(0);
    outputGrid->setVerticalSpacing(6);
    m_outputGroup = new QButtonGroup(this);
    m_outputGroup->setExclusive(true);
    struct OutputButtonSpec {
        int id;
        QString text;
        QString name;
    };
    const OutputButtonSpec outputButtons[] = {
        {TransparentPreset, qtTrId("透明"), QStringLiteral("matOutputTransparent")},
        {WhitePreset, qtTrId("白色"), QStringLiteral("matOutputWhite")},
        {BlackPreset, qtTrId("黑色"), QStringLiteral("matOutputBlack")},
        {IdBluePreset, qtTrId("证件蓝"), QStringLiteral("matOutputIdBlue")},
        {IdRedPreset, qtTrId("证件红"), QStringLiteral("matOutputIdRed")},
        {CustomPreset, qtTrId("自定义…"), QStringLiteral("matOutputCustom")},
    };
    for (int i = 0; i < int(std::size(outputButtons)); ++i) {
        const auto& spec = outputButtons[i];
        auto* button = new QPushButton(spec.text, m_controlsPanel);
        button->setObjectName(spec.name);
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_outputGroup->addButton(button, spec.id);
        outputGrid->addWidget(button, i / 2, i % 2);
        if (spec.id == CustomPreset) m_customOutput = button;
    }
    m_outputGroup->button(TransparentPreset)->setChecked(true);
    controls->addLayout(outputGrid);
    connect(m_outputGroup, &QButtonGroup::idClicked,
            this, &MattingDialog::chooseOutputPreset);
    updateOutputSwatches();

    controls->addStretch(1);
    scroll->setWidget(m_controlsPanel);
    body->addWidget(scroll);

    auto* footer = new QHBoxLayout;
    m_status = new QLabel(qtTrId("准备中…"), this);
    m_status->setObjectName(QStringLiteral("matStatus"));
    m_status->setWordWrap(true);
    m_status->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    footer->addWidget(m_status, 1);
    m_cancel = new QPushButton(qtTrId("取消"), this);
    m_cancel->setObjectName(QStringLiteral("matCancel"));
    m_cancel->setAutoDefault(false);
    m_apply = new QPushButton(qtTrId("应用"), this);
    m_apply->setObjectName(QStringLiteral("matApply"));
    m_apply->setDefault(true);
    m_apply->setEnabled(false);
    footer->addWidget(m_cancel);
    footer->addWidget(m_apply);
    root->addLayout(footer);

    connect(m_cancel, &QPushButton::clicked, this, &MattingDialog::reject);
    connect(m_apply, &QPushButton::clicked,
            this, &MattingDialog::applyFullResolution);
}

janus::plugin::IMattingService::Options MattingDialog::options() const {
    using Service = janus::plugin::IMattingService;
    Service::Options result;
    result.sampleMode = (m_autoSample && m_autoSample->isChecked())
        ? Service::SampleMode::Boundary : Service::SampleMode::Manual;
    result.backgroundSample = m_sampleColor;
    if (m_tolerance) result.colorTolerance = m_tolerance->value();
    if (m_feather) result.featherRadius = m_feather->value();
    if (m_decontaminate) result.decontaminateEdges = m_decontaminate->isChecked();
    if (m_invert) result.invert = m_invert->isChecked();
    result.outputMode = (m_outputPreset == TransparentPreset)
        ? Service::OutputMode::Transparent : Service::OutputMode::SolidColor;
    result.backgroundColor = m_backgroundColor;
    return result;
}

void MattingDialog::setViewMode(int mode) {
    if (QAbstractButton* button = m_viewGroup->button(mode)) button->setChecked(true);
    m_canvas->setViewMode(mode);
}

void MattingDialog::armBackgroundPicker() {
    if (m_closing || m_applying) return;
    m_autoSample->setChecked(false);
    m_pickSample->setChecked(true);
    m_pickArmed = true;
    m_canvas->setPickEnabled(true);
    setViewMode(0);

    m_debounce->stop();
    ++m_generation;
    m_pendingPreview = false;
    m_previewValid = false;
    setProperty("previewReady", false);
    m_apply->setEnabled(false);
    if (m_running && m_jobCancel)
        m_jobCancel->store(true, std::memory_order_release);
    else
        setBusy(false);
    m_status->setText(qtTrId("请在原图中单击要移除的背景颜色。"));
}

void MattingDialog::useAutomaticSample() {
    if (m_closing || m_applying) return;
    m_autoSample->setChecked(true);
    m_pickSample->setChecked(false);
    m_pickArmed = false;
    m_canvas->setPickEnabled(false);
    setViewMode(2);
    updateSampleSwatch();
    schedulePreview();
}

void MattingDialog::acceptBackgroundSample(const QPointF& normalizedPoint) {
    if (!m_pickArmed || m_source.isNull()) return;
    const int x = qBound(0, int(std::floor(normalizedPoint.x() * m_source.width())),
                         m_source.width() - 1);
    const int y = qBound(0, int(std::floor(normalizedPoint.y() * m_source.height())),
                         m_source.height() - 1);
    QColor sample = m_source.pixelColor(x, y);
    if (!sample.isValid() || sample.alpha() == 0) {
        m_status->setText(qtTrId("透明像素不能作为背景样本，请单击可见背景。"));
        return;
    }
    sample.setAlpha(255);
    m_sampleColor = sample;
    m_pickArmed = false;
    m_canvas->setPickEnabled(false);
    updateSampleSwatch();
    setViewMode(2);
    schedulePreview();
}

void MattingDialog::chooseOutputPreset(int preset) {
    if (preset < TransparentPreset || preset > CustomPreset) return;
    const int previous = m_outputPreset;
    QColor selected = m_backgroundColor;
    switch (preset) {
        case WhitePreset: selected = Qt::white; break;
        case BlackPreset: selected = Qt::black; break;
        case IdBluePreset: selected = kIdBlue; break;
        case IdRedPreset: selected = kIdRed; break;
        case CustomPreset: {
            selected = QColorDialog::getColor(
                m_backgroundColor, this, qtTrId("选择输出背景颜色"),
                QColorDialog::DontUseNativeDialog);
            if (!selected.isValid()) {
                if (QAbstractButton* button = m_outputGroup->button(previous))
                    button->setChecked(true);
                return;
            }
            selected.setAlpha(255);
            break;
        }
        default: break;
    }
    m_outputPreset = preset;
    if (preset != TransparentPreset) m_backgroundColor = selected;
    updateOutputSwatches();
    m_canvas->setOutput(preset == TransparentPreset, m_backgroundColor);
}

void MattingDialog::updateSampleSwatch() {
    if (!m_sampleSwatch) return;
    const bool automatic = m_autoSample && m_autoSample->isChecked();
    const QColor color = automatic ? m_detectedColor : m_sampleColor;
    m_sampleSwatch->setIcon(swatchIcon(color, !color.isValid()));
    m_sampleSwatch->setIconSize(QSize(22, 22));
    if (color.isValid()) {
        m_sampleSwatch->setText(color.name(QColor::HexRgb).toUpper());
        m_sampleSwatch->setToolTip(qtTrId("背景样本：%1").arg(
            color.name(QColor::HexRgb).toUpper()));
    } else {
        m_sampleSwatch->setText(qtTrId("自动"));
        m_sampleSwatch->setToolTip(qtTrId("生成预览时自动估计"));
    }
}

void MattingDialog::updateOutputSwatches() {
    if (!m_outputGroup) return;
    const struct {
        int id;
        QColor color;
        bool checker;
    } swatches[] = {
        {TransparentPreset, {}, true},
        {WhitePreset, Qt::white, false},
        {BlackPreset, Qt::black, false},
        {IdBluePreset, kIdBlue, false},
        {IdRedPreset, kIdRed, false},
        {CustomPreset, m_backgroundColor, false},
    };
    for (const auto& swatch : swatches) {
        if (QAbstractButton* button = m_outputGroup->button(swatch.id)) {
            button->setIcon(swatchIcon(swatch.color, swatch.checker));
            button->setIconSize(QSize(22, 22));
        }
    }
}

void MattingDialog::schedulePreview() {
    if (m_closing || m_applying || m_source.isNull())
        return;
    ++m_generation;
    m_previewValid = false;
    setProperty("previewReady", false);
    setProperty("busy", true);
    m_apply->setEnabled(false);
    m_status->setText(qtTrId("正在更新预览…"));
    if (m_running) {
        m_pendingPreview = true;
        if (m_jobCancel) m_jobCancel->store(true, std::memory_order_release);
        return;
    }
    m_debounce->start();
}

void MattingDialog::startPreview() {
    if (m_closing || m_applying || m_pickArmed) return;
    if (m_running) {
        m_pendingPreview = true;
        return;
    }
    auto previewOptions = options();
    // Keep a transparent preview as the single source of truth.  The canvas can
    // then show both its alpha mask and any solid-colour composite without a
    // second expensive engine pass.
    previewOptions.outputMode = janus::plugin::IMattingService::OutputMode::Transparent;
    previewOptions.backgroundColor = Qt::transparent;
    // The first preview proxy is also created in the worker.  Scaling a 64 MP
    // source with SmoothTransformation on the GUI thread visibly stalls entry.
    const QImage input = m_previewSource.isNull() ? m_source : m_previewSource;
    startWork(JobKind::Preview, input, previewOptions, m_generation,
              m_source.size());
}

void MattingDialog::startWork(
    JobKind kind, const QImage& input,
    const janus::plugin::IMattingService::Options& renderOptions,
    quint64 generation, const QSize& fullSourceSize) {
    if (m_running || m_closing) return;
    m_running = true;
    m_jobCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancellation = m_jobCancel;
    setBusy(true, kind == JobKind::FullResolution);

    m_watcher->setFuture(QtConcurrent::run(
        &m_workerPool,
        [input, renderOptions, generation, kind, cancellation,
         fullSourceSize]() mutable {
            WorkResult result;
            result.generation = generation;
            result.kind = kind;
            try {
                janus::base::HeavyWorkPermit permit;
                if (cancellation->load(std::memory_order_acquire)) {
                    result.cancelled = true;
                    return result;
                }
                QImage workInput = input;
                if (kind == JobKind::Preview) {
                    workInput = makePreviewSource(input);
                    result.previewSource = workInput;
                    if (workInput.isNull()) {
                        result.failed = true;
                        return result;
                    }
                    if (cancellation->load(std::memory_order_acquire)) {
                        result.cancelled = true;
                        return result;
                    }
                }
                auto effectiveOptions = renderOptions;
                if (kind == JobKind::Preview && fullSourceSize.isValid()) {
                    const qreal widthScale = qreal(workInput.width())
                        / fullSourceSize.width();
                    const qreal heightScale = qreal(workInput.height())
                        / fullSourceSize.height();
                    result.previewScale = std::clamp(
                        std::min(widthScale, heightScale), qreal(0), qreal(1));
                    // The public option is expressed in full-source pixels.
                    // Scale it for the proxy so the preview and final render
                    // have the same apparent feather width.
                    effectiveOptions.featherRadius = qBound(
                        0,
                        qRound(renderOptions.featherRadius * result.previewScale),
                        kMaxFeatherRadius);
                }
                result.previewFeatherRadius = effectiveOptions.featherRadius;
                if (kind == JobKind::Preview
                    && effectiveOptions.sampleMode
                           == janus::plugin::IMattingService::SampleMode::Boundary) {
                    result.sampledBackground =
                        matting::estimateBoundaryColor(workInput, cancellation.get());
                    if (result.sampledBackground.isValid()) {
                        effectiveOptions.sampleMode =
                            janus::plugin::IMattingService::SampleMode::Manual;
                        effectiveOptions.backgroundSample = result.sampledBackground;
                    }
                }
                result.image = matting::apply(workInput, effectiveOptions,
                                              cancellation.get());
                result.cancelled =
                    cancellation->load(std::memory_order_acquire);
                result.failed = result.image.isNull() && !result.cancelled;
            } catch (...) {
                result.cancelled =
                    cancellation->load(std::memory_order_acquire);
                result.failed = !result.cancelled;
                result.image = {};
            }
            return result;
        }));
}

void MattingDialog::finishWork() {
    const WorkResult result = m_watcher->result();
    m_running = false;
    m_jobCancel.reset();

    // A superseded parameter generation can still have completed the source-
    // independent proxy build.  Reuse it so rapid early input never triggers a
    // second full-image scale.
    if (!m_closing && result.kind == JobKind::Preview
        && m_previewSource.isNull() && !result.previewSource.isNull()) {
        m_previewSource = result.previewSource;
        m_canvas->setSource(m_previewSource);
        m_pickSample->setEnabled(true);
    }

    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }

    if (result.kind == JobKind::FullResolution) {
        setBusy(false);
        if (result.generation != m_generation || result.cancelled) return;
        if (result.failed || result.image.isNull()) {
            m_resultImage = {};
            m_status->setText(qtTrId("无法生成全尺寸结果，请重试或使用较小的图片。"));
            return;
        }
        m_resultImage = result.image;
        QDialog::accept();
        return;
    }

    if (m_pendingPreview || result.generation != m_generation) {
        m_pendingPreview = false;
        if (m_pickArmed) {
            setProperty("busy", false);
            m_status->setText(qtTrId("请在原图中单击要移除的背景颜色。"));
        } else {
            setProperty("busy", true);
            m_status->setText(qtTrId("正在更新预览…"));
            m_debounce->start();
        }
        return;
    }

    if (result.cancelled) {
        setBusy(false);
        m_status->setText(qtTrId("预览已取消。"));
        return;
    }
    if (result.failed || result.image.isNull()) {
        m_previewValid = false;
        setProperty("previewReady", false);
        setBusy(false);
        m_status->setText(qtTrId("无法生成预览，请重试或降低图片尺寸。"));
        return;
    }
    if (m_autoSample->isChecked() && result.sampledBackground.isValid()) {
        m_detectedColor = result.sampledBackground;
        updateSampleSwatch();
    }
    setProperty("previewScale", result.previewScale);
    setProperty("previewFeatherRadius", result.previewFeatherRadius);
    setPreview(result.image);
    setBusy(false);
}

void MattingDialog::applyFullResolution() {
    if (m_closing || m_running || !m_previewValid || m_pickArmed) return;
    m_debounce->stop();
    m_pendingPreview = false;
    m_resultImage = {};
    const quint64 generation = ++m_generation;
    m_status->setText(qtTrId("正在生成全尺寸结果…"));
    startWork(JobKind::FullResolution, m_source, options(), generation,
              m_source.size());
}

void MattingDialog::setPreview(const QImage& transparentResult) {
    m_previewResult = transparentResult;
    m_canvas->setResult(m_previewResult);

    bool hasForeground = false;
    bool hasRemovedBackground = false;
    const QImage argb = transparentResult.convertToFormat(QImage::Format_ARGB32);
    if (!argb.isNull()) {
        for (int y = 0; y < argb.height()
                        && !(hasForeground && hasRemovedBackground); ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(argb.constScanLine(y));
            for (int x = 0; x < argb.width(); ++x) {
                const int alpha = qAlpha(line[x]);
                hasForeground = hasForeground || alpha > 0;
                hasRemovedBackground = hasRemovedBackground || alpha < 255;
                if (hasForeground && hasRemovedBackground) break;
            }
        }
    }

    m_previewValid = hasForeground && hasRemovedBackground;
    setProperty("previewReady", m_previewValid);
    if (!hasForeground) {
        m_status->setText(qtTrId("前景为空，请降低容差、重新取样或尝试反相。"));
    } else if (!hasRemovedBackground) {
        m_status->setText(qtTrId("未检测到背景，请提高容差或重新取样。"));
    } else {
        m_status->setText(qtTrId("预览已更新。透明结果可在棋盘格上检查边缘。"));
    }
}

void MattingDialog::setBusy(bool busy, bool applying) {
    m_applying = busy && applying;
    setProperty("busy", busy);
    if (m_controlsPanel) m_controlsPanel->setEnabled(!m_applying);
    if (m_canvas) m_canvas->setEnabled(!m_applying);
    for (QPushButton* button : std::as_const(m_viewButtons))
        button->setEnabled(!m_applying);
    if (m_apply) {
        m_apply->setText(m_applying ? qtTrId("处理中…") : qtTrId("应用"));
        m_apply->setEnabled(!busy && m_previewValid && !m_pickArmed);
    }
}

void MattingDialog::beginClose() {
    if (m_closing) return;
    // Mark closing before inspecting m_running.  This also seals the initial
    // zero-delay schedule and a debounce that has not created a worker yet.
    m_closing = true;
    if (m_debounce) m_debounce->stop();
    m_pendingPreview = false;
    m_previewValid = false;
    ++m_generation;
    setProperty("previewReady", false);
    if (m_jobCancel) m_jobCancel->store(true, std::memory_order_release);
    setProperty("busy", m_running);
    if (m_running && m_status) m_status->setText(qtTrId("正在停止…"));
}

void MattingDialog::requestClose() {
    beginClose();
    if (m_running) {
        hide();
        return;
    }
    QDialog::reject();
}

void MattingDialog::reject() {
    requestClose();
}

void MattingDialog::closeEvent(QCloseEvent* event) {
    beginClose();
    if (m_running) {
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

}  // namespace matting
