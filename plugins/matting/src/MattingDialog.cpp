#include "MattingDialog.h"

#include "MattingEngine.h"

#include "janus/ai/ModelStore.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScopeGuard>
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

    void setStageColor(const QColor& color) {
        m_stage = color;
        update();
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
        const auto mode = janus::plugin::themeMode();
        const QColor surface = janus::uikit::tokenColor(janus::plugin::ThemeToken::Surface, mode);
        const QColor text = janus::uikit::tokenColor(janus::plugin::ThemeToken::Text, mode);
        painter.fillRect(rect(), m_stage.isValid() ? m_stage : mixedColor(surface, text, 0.07));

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
                const QColor light = mixedColor(surface, text, 0.10);
                const QColor dark = mixedColor(surface, text, 0.20);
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
        painter.setPen(mixedColor(text, surface, 0.50));
        painter.drawRect(target.adjusted(0, 0, -1, -1));

        if (m_pickEnabled && target.contains(m_hover)) {
            const QColor accent = palette().color(QPalette::Accent);   // accent.ring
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
    QColor m_stage;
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

    updateModelStatus();

    setProperty("previewReady", false);
    setProperty("busy", false);
    setProperty("previewScale", 0.0);
    setProperty("previewFeatherRadius", -1);
    if (m_source.isNull()) {
        m_status->setText(qtTrId("没有可处理的图片。"));
    } else if (!matting::canProcess(m_source)) {
        m_status->setText(qtTrId("图片尺寸或内存需求超出安全限制。"));
        // B7-05:内存 / 尺寸超限是常驻提醒,图片保持不变。
        m_banner->present(janus::uikit::StageBanner::Tone::Warning,
                          qtTrId("图片尺寸或内存需求超出安全限制"),
                          qtTrId("图片没有变化。关闭其他程序，或先缩小图片再处理。"));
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
    janus::uikit::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    // ── B7-01 画布:原图 / 蒙版 / 结果胶囊 + 角标,底部处理状态条 ──
    m_canvas = new MattingCanvas(this);
    applyTheme();
    body->addWidget(m_canvas, 1);
    m_views = new janus::uikit::CompareSegment(
        {QStringLiteral("matViewOriginal"), QStringLiteral("matViewMask"),
         QStringLiteral("matViewResult")}, m_canvas);
    m_views->setLabels({qtTrId("原图"), qtTrId("蒙版"), qtTrId("结果")});
    m_views->setAccessibleName(qtTrId("显示"));
    connect(m_views, &janus::uikit::CompareSegment::currentChanged,
            this, &MattingDialog::setViewMode);
    m_banner = new janus::uikit::StageBanner(m_canvas);
    connect(m_banner, &janus::uikit::StageBanner::secondaryTriggered, this, [this] {
        // 处理中 = 停止;其余 = 收起。
        if (m_running && m_applying && m_jobCancel) {
            m_jobCancel->store(true, std::memory_order_release);
            m_status->setText(qtTrId("正在停止…"));
        } else {
            m_banner->dismiss();
        }
    });
    connect(m_banner, &janus::uikit::StageBanner::primaryTriggered, this, [this] {
        m_banner->dismiss();
        if (m_mode == model::Mode::General) selectMode(int(model::Mode::Portrait));
    });

    m_panel = new janus::uikit::EditPanel(this);
    m_panel->setFixedWidth(360);
    m_panel->setHeader(qtTrId("抠图 / 移除背景"), qtTrId("图片不会上传"));
    body->addWidget(m_panel);
    m_controlsPanel = m_panel;

    // ---- 模式:三张单选卡 ----
    auto* modeSec = new janus::uikit::EditSection(qtTrId("模式"), m_panel);
    m_modeHost = new QWidget(modeSec);
    m_modeHost->setObjectName(QStringLiteral("matMode"));
    m_modeHost->setAccessibleName(qtTrId("抠图模式"));
    auto* modeCol = new QVBoxLayout(m_modeHost);
    modeCol->setContentsMargins(0, 0, 0, 0);
    modeCol->setSpacing(6);
    m_modeGroup = new QButtonGroup(this);
    m_modeGroup->setExclusive(true);
    const auto mb = &janus::base::ceilMegabytesText;
    struct ModeSpec { model::Mode mode; const char* name; QString title; QString sub; };
    const ModeSpec modes[] = {
        {model::Mode::Classic, "matModeClassic", qtTrId("纯色背景"),
         qtTrId("本机算法 · 适合纯色或近纯色背景")},
        {model::Mode::General, "matModeGeneral", qtTrId("通用复杂背景"),
         qtTrId("%1 · 约 %2 MB · 建议 16 GB 以上内存")
             .arg(model::modelName(model::Mode::General), mb(model::modelBytes(model::Mode::General)))},
        {model::Mode::Portrait, "matModePortrait", qtTrId("人像发丝"),
         qtTrId("%1 · 约 %2 MB · 适合人物和发丝等柔细边缘")
             .arg(model::modelName(model::Mode::Portrait), mb(model::modelBytes(model::Mode::Portrait)))},
    };
    for (const ModeSpec& spec : modes) {
        auto* card = new janus::uikit::EditCard(spec.title, m_modeHost);
        card->setObjectName(QLatin1String(spec.name));
        card->setSubtitle(spec.sub);
        card->setMinimumCardHeight(48);
        m_modeGroup->addButton(card, int(spec.mode));
        m_modeCards.push_back(card);
        modeCol->addWidget(card);
    }
    m_modeCards.first()->setChecked(true);
    m_modeCards.first()->setTag(qtTrId("无需下载"), true);
    connect(m_modeGroup, &QButtonGroup::idClicked, this, &MattingDialog::changeMode);
    modeSec->addWidget(m_modeHost);
    m_panel->addSection(modeSec);

    // ---- 模型准备(T6,只在模型模式出现) ----
    auto* modelSec = new janus::uikit::EditSection(qtTrId("模型准备"), m_panel);
    m_modelSection = modelSec;
    m_modelCard = new janus::uikit::ModelPrepCard(modelSec);
    m_modelCard->setAlternateAction(qtTrId("改用纯色背景"));
    m_installModel = m_modelCard->primaryButton();
    m_installModel->setObjectName(QStringLiteral("matInstallModel"));
    // 读数三行先建好(纯色模式时整块隐藏);之后切换模式只改字,标签保持同一个对象。
    m_modelCard->setFacts({{qtTrId("下载"), QString()}, {qtTrId("设备"), QString()},
                           {qtTrId("耗时"), qtTrId("取决于电脑性能，不预估时长")}});
    if (QLabel* description = m_modelCard->factValue(0))
        description->setObjectName(QStringLiteral("matModelDescription"));
    if (QLabel* message = m_modelCard->messageLabel())
        message->setObjectName(QStringLiteral("matModelStatus"));
    connect(m_modelCard, &janus::uikit::ModelPrepCard::installRequested, this, &MattingDialog::installModel);
    connect(m_modelCard, &janus::uikit::ModelPrepCard::cancelRequested, this, [this] {
        if (m_jobCancel) m_jobCancel->store(true, std::memory_order_release);
    });
    connect(m_modelCard, &janus::uikit::ModelPrepCard::alternateRequested, this,
            [this] { selectMode(int(model::Mode::Classic)); });
    modelSec->addWidget(m_modelCard);
    m_panel->addSection(modelSec);

    // ---- 背景取样(纯色模式) ----
    auto* sampleSec = new janus::uikit::EditSection(qtTrId("背景取样"), m_panel);
    m_sampleSection = sampleSec;
    m_classicControls = new QWidget(sampleSec);
    m_classicControls->setObjectName(QStringLiteral("matClassicControls"));
    auto* classic = new QVBoxLayout(m_classicControls);
    classic->setContentsMargins(0, 0, 0, 0);
    classic->setSpacing(8);
    auto* sampleRow = new QHBoxLayout;
    sampleRow->setSpacing(6);
    m_sampleGroup = new QButtonGroup(this);
    m_sampleGroup->setExclusive(true);
    m_autoSample = new QPushButton(qtTrId("自动边缘"), m_classicControls);
    m_pickSample = new QPushButton(qtTrId("背景吸管"), m_classicControls);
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
    sampleRow->addWidget(m_autoSample, 1);
    sampleRow->addWidget(m_pickSample, 1);
    classic->addLayout(sampleRow);
    connect(m_autoSample, &QPushButton::clicked,
            this, &MattingDialog::useAutomaticSample);
    connect(m_pickSample, &QPushButton::clicked,
            this, &MattingDialog::armBackgroundPicker);

    auto* sampleInfo = new QHBoxLayout;
    auto* sampleLabel = new QLabel(qtTrId("取样色"), m_classicControls);
    sampleLabel->setProperty("janusRole", QStringLiteral("editRowLabel"));
    sampleLabel->setFixedWidth(64);
    sampleInfo->addWidget(sampleLabel);
    m_sampleSwatch = new QPushButton(m_classicControls);
    m_sampleSwatch->setObjectName(QStringLiteral("matSampleColor"));
    m_sampleSwatch->setFlat(true);
    m_sampleSwatch->setFocusPolicy(Qt::NoFocus);
    m_sampleSwatch->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_sampleSwatch->setAccessibleName(qtTrId("当前背景样本颜色"));
    sampleInfo->addWidget(m_sampleSwatch);
    sampleInfo->addStretch(1);
    classic->addLayout(sampleInfo);
    updateSampleSwatch();

    auto* toleranceRow = new QHBoxLayout;
    toleranceRow->setSpacing(10);
    auto* toleranceLabel = new QLabel(qtTrId("容差"), m_classicControls);
    toleranceLabel->setProperty("janusRole", QStringLiteral("editRowLabel"));
    toleranceLabel->setFixedWidth(64);
    m_tolerance = new janus::uikit::JanusSlider(Qt::Horizontal, m_classicControls);
    m_tolerance->setObjectName(QStringLiteral("matTolerance"));
    m_tolerance->setAccessibleName(qtTrId("颜色容差"));
    m_tolerance->setRange(0, 255);
    m_tolerance->setValue(36);
    m_tolerance->setKnobStyle(janus::uikit::JanusSlider::KnobStyle::Outline);
    m_tolerance->setToolTip(qtTrId("值越大，移除的相近背景颜色越多"));
    m_toleranceValue = new QLabel(QStringLiteral("36"), m_classicControls);
    m_toleranceValue->setObjectName(QStringLiteral("matToleranceValue"));
    m_toleranceValue->setFont(janus::plugin::monoFont(font(), 12));
    m_toleranceValue->setFixedWidth(46);
    m_toleranceValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    toleranceRow->addWidget(toleranceLabel);
    toleranceRow->addWidget(m_tolerance, 1);
    toleranceRow->addWidget(m_toleranceValue);
    classic->addLayout(toleranceRow);
    sampleSec->addWidget(m_classicControls);
    m_panel->addSection(sampleSec);

    // ---- 边缘与输出 ----
    auto* edgeSec = new janus::uikit::EditSection(qtTrId("边缘与输出"), m_panel);
    m_edgeSection = edgeSec;
    m_feather = new janus::uikit::JanusSlider(Qt::Horizontal, edgeSec);
    m_feather->setObjectName(QStringLiteral("matFeather"));
    m_feather->setRange(0, 40);
    m_feather->setValue(2);
    m_feather->setKnobStyle(janus::uikit::JanusSlider::KnobStyle::Outline);
    m_feather->setToolTip(qtTrId("柔化前景边缘，单位为源图片像素"));
    m_featherValue = new QLabel(qtTrId("2 px"), edgeSec);
    m_featherValue->setObjectName(QStringLiteral("matFeatherValue"));
    m_featherValue->setFont(janus::plugin::monoFont(font(), 12));
    m_featherValue->setFixedWidth(46);
    m_featherValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* featherRow = new QHBoxLayout;
    featherRow->addWidget(m_feather, 1);
    featherRow->addWidget(m_featherValue);
    edgeSec->addRow(qtTrId("羽化"), featherRow);
    m_feather->setAccessibleName(qtTrId("边缘羽化"));
    m_decontaminate = new janus::uikit::EditSwitch(qtTrId("净化边缘颜色"), edgeSec);
    m_decontaminate->setObjectName(QStringLiteral("matDecontaminate"));
    m_decontaminate->setChecked(true);
    m_decontaminate->setToolTip(qtTrId("减少半透明边缘残留的背景色"));
    edgeSec->addRow(qtTrId("边缘"), m_decontaminate);
    m_invert = new janus::uikit::EditSwitch(qtTrId("交换保留与移除"), edgeSec);
    m_invert->setObjectName(QStringLiteral("matInvert"));
    m_invert->setAccessibleName(qtTrId("反相蒙版"));
    m_invert->setToolTip(qtTrId("交换保留区域和移除区域"));
    edgeSec->addRow(qtTrId("反相"), m_invert);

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

    auto* outputGrid = new QGridLayout;
    outputGrid->setHorizontalSpacing(6);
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
        auto* button = new QPushButton(spec.text, edgeSec);
        button->setObjectName(spec.name);
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_outputGroup->addButton(button, spec.id);
        outputGrid->addWidget(button, i / 3, i % 3);
        if (spec.id == CustomPreset) m_customOutput = button;
    }
    m_outputGroup->button(TransparentPreset)->setChecked(true);
    edgeSec->addRow(qtTrId("输出背景"), outputGrid);
    connect(m_outputGroup, &QButtonGroup::idClicked,
            this, &MattingDialog::chooseOutputPreset);
    updateOutputSwatches();
    m_panel->addSection(edgeSec);

    // ---- 统一底栏:状态行 + 取消 · 应用并另存为… · 应用 ----
    m_footer = new janus::uikit::EditFooter(this);
    m_footer->setHistoryVisible(false);
    root->addWidget(m_footer);
    m_status = m_footer->statusLabel();
    m_status->setObjectName(QStringLiteral("matStatus"));
    m_status->setText(qtTrId("准备中…"));
    m_status->show();
    m_cancel = m_footer->cancelButton();
    m_cancel->setObjectName(QStringLiteral("matCancel"));
    m_apply = m_footer->applyButton();
    m_apply->setObjectName(QStringLiteral("matApply"));
    m_apply->setEnabled(false);
    m_saveAs = m_footer->applySaveAsButton();
    m_saveAs->setObjectName(QStringLiteral("matApplySaveAs"));
    m_saveAs->setEnabled(false);
    connect(m_cancel, &QPushButton::clicked, this, &MattingDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        applyFullResolution();
    });
    connect(m_saveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // 插件在应用成功后发 save-as.requested
        applyFullResolution();
    });
    connect(m_footer->resetButton(), &QPushButton::clicked, this, &MattingDialog::resetParameters);

    // 安装进度轮询:只在安装进行中走(进度信号会被合并,改读原子量)。
    m_installPoll = new QTimer(this);
    m_installPoll->setInterval(100);
    connect(m_installPoll, &QTimer::timeout, this, &MattingDialog::pollInstall);
}

janus::plugin::IMattingService::Options MattingDialog::options() const {
    using Service = janus::plugin::IMattingService;
    Service::Options result;
    result.sampleMode = (m_autoSample && m_autoSample->isChecked())
        ? Service::SampleMode::Boundary : Service::SampleMode::Manual;
    result.backgroundSample = m_sampleColor;
    if (m_tolerance) result.colorTolerance = m_tolerance->value();
    if (m_feather) result.featherRadius = m_feather->value();
    if (m_decontaminate)
        result.decontaminateEdges = m_mode == model::Mode::Classic
            && m_decontaminate->isChecked();
    if (m_invert) result.invert = m_invert->isChecked();
    result.outputMode = (m_outputPreset == TransparentPreset)
        ? Service::OutputMode::Transparent : Service::OutputMode::SolidColor;
    result.backgroundColor = m_backgroundColor;
    return result;
}

void MattingDialog::selectMode(int modeId) {
    if (QAbstractButton* card = m_modeGroup->button(modeId)) {
        card->setChecked(true);
        changeMode(modeId);
    }
}

void MattingDialog::changeMode(int modeId) {
    if (m_closing || m_applying || modeId < 0) return;
    m_mode = static_cast<model::Mode>(modeId);
    m_pickArmed = false;
    m_canvas->setPickEnabled(false);
    m_previewResult = {};
    m_canvas->setResult({});
    setViewMode(2);
    updateModelStatus();
    schedulePreview();
}

void MattingDialog::updateModelStatus() {
    const bool classic = m_mode == model::Mode::Classic;
    const auto state = model::status(m_mode);
    m_modelAvailable = state.available;
    m_modelMessage = state.message;
    setProperty("modelMode", int(m_mode));
    setProperty("modelAvailable", m_modelAvailable);
    m_classicControls->setEnabled(classic);
    m_sampleSection->setVisible(classic);
    m_pickSample->setEnabled(classic && !m_previewSource.isNull());
    m_decontaminate->setEnabled(classic);
    m_modelSection->setVisible(!classic);
    // 模式卡右上角:纯色「无需下载」,模型模式按安装状态。
    for (const auto mode : {model::Mode::General, model::Mode::Portrait}) {
        const bool ready = model::status(mode).available;
        m_modeCards[int(mode)]->setTag(ready ? qtTrId("已就绪") : qtTrId("未安装"), ready);
    }
    if (!classic) {
        const auto mb = &janus::base::ceilMegabytesText;
        m_modelCard->setModelName(QStringLiteral("%1 · %2").arg(
            m_mode == model::Mode::General ? qtTrId("通用复杂背景") : qtTrId("人像发丝"),
            model::modelName(m_mode)));
        m_modelCard->setFacts({
            {qtTrId("下载"), qtTrId("模型 %1 MB + 共享运行库 %2 MB（只装一次）")
                                 .arg(mb(model::modelBytes(m_mode)), mb(model::runtimeBytes()))},
            {qtTrId("设备"), m_mode == model::Mode::General
                                 ? qtTrId("在本机 CPU 运行 · 建议使用 16 GB 或更多系统内存")
                                 : qtTrId("在本机 CPU 运行")},
            {qtTrId("耗时"), qtTrId("取决于电脑性能，不预估时长")},
        });
        m_modelCard->setInstallBytes(model::pendingDownloadBytes(m_mode));
        if (!m_installing)
            m_modelCard->setState(state.available ? janus::uikit::ModelPrepCard::State::Ready
                                                  : janus::uikit::ModelPrepCard::State::Missing,
                                  state.message);
    }
    m_installModel->setEnabled(!m_running && !m_applying);
    m_views->setNote(!classic && !state.available ? qtTrId("模型未安装 · 只能看原图") : QString());
}

void MattingDialog::installModel() {
    if (m_closing || m_applying || m_running
        || m_mode == model::Mode::Classic)
        return;
    m_debounce->stop();
    m_pendingPreview = false;
    m_previewValid = false;
    setProperty("previewReady", false);
    const quint64 generation = ++m_generation;
    m_running = true;
    m_jobCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancellation = m_jobCancel;
    const auto mode = m_mode;
    m_installing = true;
    m_installProgress = std::make_shared<janus::ai::InstallProgress>();
    const auto progress = m_installProgress;
    setBusy(true, true);
    m_modelCard->setState(janus::uikit::ModelPrepCard::State::Verifying);
    m_installPoll->start();
    m_status->setText(qtTrId("正在下载并校验模型，首次安装可能需要几分钟…"));
    m_watcher->setFuture(QtConcurrent::run(
        &m_workerPool, [mode, generation, cancellation, progress] {
            WorkResult result;
            result.generation = generation;
            result.kind = JobKind::ModelInstall;
            try {
                const auto installed = model::install(mode, cancellation.get(), progress.get());
                result.error = installed.error;
                result.failure = int(installed.failure);
                result.cancelled = installed.cancelled
                    || cancellation->load(std::memory_order_acquire);
                result.failed = !result.error.isEmpty() && !result.cancelled;
            } catch (...) {
                result.cancelled = cancellation->load(std::memory_order_acquire);
                result.failed = !result.cancelled;
                result.error = qtTrId("模型安装失败，请检查网络连接和可用磁盘空间后重试。");
            }
            return result;
        }));
}

void MattingDialog::pollInstall() {
    if (!m_installProgress || !m_installing) return;
    const int phase = m_installProgress->phase.load(std::memory_order_relaxed);
    if (phase == int(janus::ai::InstallPhase::Downloading)) {
        if (m_modelCard->state() != janus::uikit::ModelPrepCard::State::Downloading)
            m_modelCard->setState(janus::uikit::ModelPrepCard::State::Downloading);
        m_modelCard->setProgress(m_installProgress->done.load(std::memory_order_relaxed),
                                 m_installProgress->total.load(std::memory_order_relaxed));
    } else if (m_modelCard->state() != janus::uikit::ModelPrepCard::State::Verifying) {
        m_modelCard->setState(janus::uikit::ModelPrepCard::State::Verifying);
    }
}

void MattingDialog::resetParameters() {
    if (m_closing || m_applying) return;
    {
        const QSignalBlocker b1(m_tolerance), b2(m_feather), b3(m_decontaminate), b4(m_invert);
        m_tolerance->setValue(36);
        m_feather->setValue(2);
        m_decontaminate->setChecked(true);
        m_invert->setChecked(false);
    }
    m_toleranceValue->setText(QStringLiteral("36"));
    m_featherValue->setText(qtTrId("%1 px").arg(2));
    if (QAbstractButton* transparent = m_outputGroup->button(TransparentPreset)) {
        transparent->setChecked(true);
        chooseOutputPreset(TransparentPreset);
    }
    if (m_mode == model::Mode::Classic) useAutomaticSample();
    else schedulePreview();
}

void MattingDialog::setViewMode(int mode) {
    m_views->setCurrent(mode);
    m_canvas->setViewMode(mode);
    if (mode == 1) m_views->setNote(qtTrId("蒙版 · 白 = 保留"));
    else m_views->setNote(m_mode != model::Mode::Classic && !m_modelAvailable
                              ? qtTrId("模型未安装 · 只能看原图") : QString());
}

void MattingDialog::armBackgroundPicker() {
    if (m_closing || m_applying || m_mode != model::Mode::Classic) return;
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
    if (m_closing || m_applying || m_mode != model::Mode::Classic) return;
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
    m_installModel->setEnabled(false);
    m_status->setText(m_modelAvailable ? qtTrId("正在更新预览…")
                                     : m_modelMessage);
    m_saveAs->setEnabled(false);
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
    const auto mode = m_mode;
    setBusy(true, kind == JobKind::FullResolution);

    m_watcher->setFuture(QtConcurrent::run(
        &m_workerPool,
        [input, renderOptions, generation, kind, cancellation, mode,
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
                if (mode == model::Mode::Classic && kind == JobKind::Preview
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
                const auto rendered = model::apply(workInput, mode, effectiveOptions,
                                                   cancellation.get());
                result.image = rendered.image;
                result.error = rendered.error;
                result.cancelled = rendered.cancelled
                    || cancellation->load(std::memory_order_acquire);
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
        m_pickSample->setEnabled(m_mode == model::Mode::Classic);
    }

    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }

    if (result.kind == JobKind::ModelInstall) {
        m_installing = false;
        m_installPoll->stop();
        m_installProgress.reset();
        setBusy(false);
        updateModelStatus();
        if (result.generation != m_generation) return;
        using CardState = janus::uikit::ModelPrepCard::State;
        if (result.cancelled) {
            m_status->setText(qtTrId("模型安装已取消。"));
        } else if (result.failed || !m_modelAvailable) {
            const QString message = result.error.isEmpty() ? m_modelMessage : result.error;
            m_status->setText(message);
            // B7-04:没网 / 空间不足 / 其它失败,出路不同。
            const auto failure = janus::ai::Failure(result.failure);
            m_modelCard->setState(failure == janus::ai::Failure::Offline ? CardState::Offline
                                  : failure == janus::ai::Failure::NoSpace ? CardState::NoSpace
                                                                           : CardState::Failed,
                                  message);
        } else {
            schedulePreview();
        }
        return;
    }

    if (result.kind == JobKind::FullResolution) {
        setBusy(false);
        m_banner->dismiss();
        if (result.cancelled && result.generation == m_generation) {
            // B7-05:用户停止全尺寸处理,图片保持不变。
            m_status->setText(qtTrId("已停止，图片没有变化。"));
            m_banner->present(janus::uikit::StageBanner::Tone::Info, qtTrId("已停止，图片没有变化"),
                              m_mode == model::Mode::General
                                  ? qtTrId("可以换「人像发丝」模式（更省内存）或稍后再试。") : QString(),
                              qtTrId("关闭"),
                              m_mode == model::Mode::General ? qtTrId("改用人像发丝") : QString());
            return;
        }
        if (result.generation != m_generation || result.cancelled) return;
        if (result.failed || result.image.isNull()) {
            m_resultImage = {};
            m_status->setText(result.error.isEmpty()
                ? qtTrId("无法生成全尺寸结果，请重试或使用较小的图片。")
                : result.error);
            return;
        }
        m_resultImage = result.image;
        QDialog::accept();
        return;
    }

    if (m_pendingPreview || result.generation != m_generation) {
        m_pendingPreview = false;
        if (m_pickArmed) {
            setBusy(false);
            m_status->setText(qtTrId("请在原图中单击要移除的背景颜色。"));
        } else {
            setProperty("busy", true);
            m_status->setText(m_modelAvailable ? qtTrId("正在更新预览…")
                                             : m_modelMessage);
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
        m_status->setText(result.error.isEmpty()
            ? qtTrId("无法生成预览，请重试或降低图片尺寸。") : result.error);
        return;
    }
    if (m_mode == model::Mode::Classic && m_autoSample->isChecked()
        && result.sampledBackground.isValid()) {
        m_detectedColor = result.sampledBackground;
        updateSampleSwatch();
    }
    setProperty("previewScale", result.previewScale);
    setProperty("previewFeatherRadius", result.previewFeatherRadius);
    setPreview(result.image);
    setBusy(false);
}

void MattingDialog::applyFullResolution() {
    if (m_closing || m_running || !m_previewValid || m_pickArmed
        || !m_modelAvailable) return;
    m_debounce->stop();
    m_pendingPreview = false;
    m_resultImage = {};
    const quint64 generation = ++m_generation;
    m_status->setText(qtTrId("正在生成全尺寸结果…"));
    // B7-05:全尺寸处理放在画布底部的状态条里,随时可停。
    const QString modeName = m_mode == model::Mode::Classic ? qtTrId("纯色背景")
        : m_mode == model::Mode::General ? qtTrId("通用复杂背景") : qtTrId("人像发丝");
    m_banner->present(janus::uikit::StageBanner::Tone::Busy, qtTrId("正在本机抠图…"),
                      qtTrId("%1 · %2 × %3。耗时取决于电脑性能，可随时停止。")
                          .arg(modeName).arg(m_source.width()).arg(m_source.height()),
                      qtTrId("停止"));
    m_banner->setProgress(0, 0);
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
        m_status->setText(m_mode == model::Mode::Classic
            ? qtTrId("前景为空，请降低容差、重新取样或尝试反相。")
            : qtTrId("未检测到前景，请尝试另一种抠图模式或更换图片。"));
    } else if (!hasRemovedBackground) {
        m_status->setText(m_mode == model::Mode::Classic
            ? qtTrId("未检测到背景，请提高容差或重新取样。")
            : qtTrId("未检测到可移除的背景，请尝试另一种抠图模式。"));
    } else {
        m_status->setText(qtTrId("预览已更新。透明结果可在棋盘格上检查边缘。"));
    }
}

void MattingDialog::setBusy(bool busy, bool applying) {
    m_applying = busy && applying;
    setProperty("busy", busy);
    // 安装或全尺寸处理期间锁住参数;模型准备块在安装时保持可用(要能取消下载)。
    for (QWidget* w : {m_modeHost, m_sampleSection, m_edgeSection})
        if (w) w->setEnabled(!m_applying);
    if (m_modelCard) m_modelCard->setEnabled(!m_applying || m_installing);
    // 画布不整体禁用:处理状态条(含「停止」)是画布的子件。取样另由 m_pickArmed 把关。
    if (m_views) m_views->setEnabled(!m_applying);
    if (m_footer) m_footer->resetButton()->setEnabled(!busy);
    if (m_installModel) m_installModel->setEnabled(!busy);
    const bool canApply = !busy && m_previewValid && !m_pickArmed && m_modelAvailable;
    if (m_apply) {
        m_apply->setText(m_applying && !m_installing ? qtTrId("处理中…") : qtTrId("应用"));
        m_apply->setEnabled(canApply);
    }
    if (m_saveAs) m_saveAs->setEnabled(canApply);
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

void MattingDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void MattingDialog::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });
    if (m_canvas) {
        m_canvas->setStageColor(janus::uikit::tokenColor(
            janus::plugin::ThemeToken::Stage, janus::plugin::themeMode()));
    }
}

}  // namespace matting
