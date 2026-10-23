#include "InpaintDialog.h"

#include "InpaintCanvas.h"
#include "InpaintEngine.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

namespace inpaint {
namespace {
QString megabytes(qint64 bytes) { return QString::number((bytes + 999999) / 1000000); }
}  // namespace

InpaintDialog::InpaintDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    m_sourceAllowed = !source.isNull() && source.width() <= 32768 && source.height() <= 32768
        && qint64(source.width()) * source.height() <= 24 * 1024 * 1024;
    buildUi();
    m_watcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watcher, &QFutureWatcher<WorkResult>::finished, this, &InpaintDialog::finishJob);
    setProperty("commitRejected", false);
    refreshModel();
    refreshPlan();
    updateControls();
}

InpaintDialog::~InpaintDialog() {
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    if (m_watcher) disconnect(m_watcher, nullptr, this, nullptr);
    m_pool.clear();
    m_pool.waitForDone();
}

void InpaintDialog::setCommitHandler(CommitHandler handler) { m_commit = std::move(handler); }

void InpaintDialog::buildUi() {
    setObjectName(QStringLiteral("inpaintDialog"));
    setWindowTitle(qtTrId("AI 消除"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);
    auto makeButton = [this](const QString& text, const char* name, QWidget* parent) {
        auto* button = new QPushButton(text, parent ? parent : this);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        return button;
    };

    // ── 画布:舞台色底;左上视图胶囊,右上缩放胶囊,底部处理状态条 ──
    m_canvas = new InpaintCanvas(m_sourceAllowed ? m_source : QImage{}, this);
    m_canvas->setStageColor(janus::core::tokenColor(
        janus::plugin::ThemeToken::Stage,
        palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                            : janus::plugin::ThemeMode::Light));
    // 规则 6:操作说明放进画布提示。
    m_canvas->setToolTip(qtTrId("涂抹需要消除的区域。滚轮缩放，空格拖动或中键平移。"));
    body->addWidget(m_canvas, 1);
    m_views = new janus::ui::CompareSegment(
        {QStringLiteral("inpaintViewMask"), QStringLiteral("inpaintViewOriginal"),
         QStringLiteral("inpaintViewResult")}, m_canvas);
    m_views->setLabels({qtTrId("选区"), qtTrId("原图"), qtTrId("结果")});
    m_views->setAccessibleName(qtTrId("显示"));
    m_views->setCurrent(0);
    m_maskView = m_views->button(0);
    m_originalView = m_views->button(1);
    m_resultView = m_views->button(2);
    auto* zoomPill = new QFrame(m_canvas);
    zoomPill->setObjectName(QStringLiteral("editCompare"));
    zoomPill->setAccessibleName(qtTrId("画布缩放"));
    auto* zoomRow = new QHBoxLayout(zoomPill);
    zoomRow->setContentsMargins(2, 2, 2, 2);
    zoomRow->setSpacing(2);
    auto* fit = makeButton(qtTrId("适应"), "inpaintFit", zoomPill);
    auto* actual = makeButton(QStringLiteral("100%"), "inpaintActualSize", zoomPill);
    m_zoomLabel = new QLabel(zoomPill);
    m_zoomLabel->setObjectName(QStringLiteral("inpaintZoom"));
    m_zoomLabel->setStyleSheet(QStringLiteral("QLabel{color:#F2F2F4;padding:0 8px;background:transparent;}"));
    zoomRow->addWidget(m_zoomLabel);
    zoomRow->addWidget(actual);
    zoomRow->addWidget(fit);
    janus::ui::pinOverlay(zoomPill, Qt::TopRightCorner, QPoint(16, 14));
    m_banner = new janus::ui::StageBanner(m_canvas);
    connect(m_banner, &janus::ui::StageBanner::secondaryTriggered, this, [this] {
        if (m_running && m_job == Job::Preview && m_cancel) {
            m_cancel->store(true, std::memory_order_release);
            m_status->setText(qtTrId("正在停止…"));
        } else {
            m_banner->dismiss();
        }
    });

    m_panel = new janus::ui::EditPanel(this);
    m_panel->setFixedWidth(360);
    m_panel->setHeader(qtTrId("AI 消除"), qtTrId("图片不会上传"));
    body->addWidget(m_panel);

    // ---- 模型(T6) ----
    auto* modelSec = new janus::ui::EditSection(qtTrId("模型"), m_panel);
    m_modelCard = new janus::ui::ModelPrepCard(modelSec);
    const auto& spec = janus::ai::modelSpec(janus::ai::ModelId::Inpainting);
    m_modelCard->setModelName(spec.name);
    m_modelCard->setFacts({
        {qtTrId("体积"), qtTrId("约 %1 MB + 共享运行库 %2 MB")
                             .arg(megabytes(spec.asset.size), megabytes(janus::ai::runtimeSpec().archive.size))},
        {qtTrId("设备"), qtTrId("在本机 CPU 运行")},
    });
    if (QLabel* description = m_modelCard->factValue(0))
        description->setObjectName(QStringLiteral("inpaintModelDescription"));
    if (QLabel* message = m_modelCard->messageLabel())
        message->setObjectName(QStringLiteral("inpaintModelStatus"));
    m_install = m_modelCard->primaryButton();
    m_install->setObjectName(QStringLiteral("inpaintInstallModel"));
    connect(m_modelCard, &janus::ui::ModelPrepCard::installRequested, this,
            [this] { startJob(Job::Install); });
    connect(m_modelCard, &janus::ui::ModelPrepCard::cancelRequested, this, [this] {
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
    });
    modelSec->addWidget(m_modelCard);
    m_panel->addSection(modelSec);

    // ---- 选区:工具、笔径、选区历史 ----
    auto* selSec = new janus::ui::EditSection(qtTrId("选区"), m_panel);
    m_tool = new janus::ui::EditSegment({qtTrId("消除画笔"), qtTrId("擦除选区")},
                                        {QStringLiteral("inpaintBrush"), QStringLiteral("inpaintErase")},
                                        selSec);
    m_brush = m_tool->button(0);
    m_erase = m_tool->button(1);
    selSec->addRow(qtTrId("工具"), m_tool);
    auto* diameter = new janus::ui::JanusSlider(Qt::Horizontal, selSec);
    diameter->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    m_diameter = diameter;
    m_diameter->setObjectName(QStringLiteral("inpaintDiameter"));
    m_diameter->setAccessibleName(qtTrId("笔径（源像素）"));
    m_diameter->setRange(1, 512);
    m_diameter->setValue(30);
    m_diameterValue = new QLabel(QStringLiteral("30 px"), selSec);
    QFont mono = m_diameterValue->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    mono.setPixelSize(12);
    m_diameterValue->setFont(mono);
    m_diameterValue->setFixedWidth(52);
    m_diameterValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* diameterRow = new QHBoxLayout;
    diameterRow->addWidget(m_diameter, 1);
    diameterRow->addWidget(m_diameterValue);
    selSec->addRow(qtTrId("笔径"), diameterRow);
    auto* historyRow = new QHBoxLayout;
    historyRow->setSpacing(6);
    const QColor ink = palette().color(QPalette::ButtonText);
    m_undo = makeButton(qtTrId("撤销选区"), "inpaintUndo", selSec);
    m_undo->setIcon(janus::ui::IconRepository::icon(QStringLiteral("undo"), ink, 13));
    m_redo = makeButton(qtTrId("重做选区"), "inpaintRedo", selSec);
    m_redo->setIcon(janus::ui::IconRepository::icon(QStringLiteral("redo"), ink, 13));
    m_clear = makeButton(qtTrId("清除选区"), "inpaintClear", selSec);
    for (auto* button : {m_undo, m_redo, m_clear}) historyRow->addWidget(button);
    historyRow->addStretch(1);
    selSec->addRow(QString(), historyRow);
    m_planLabel = new QLabel(selSec);
    m_planLabel->setObjectName(QStringLiteral("inpaintPlan"));
    m_planLabel->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_planLabel->setWordWrap(true);
    selSec->addWidget(m_planLabel);
    m_preview = makeButton(qtTrId("预览消除"), "inpaintPreview", selSec);
    m_preview->setProperty("janusPrimary", true);
    m_preview->setFixedHeight(34);
    // 规则 6:处理分辨率的说明改作按钮提示。
    m_preview->setToolTip(qtTrId("大选区会缩小至 512 像素处理，建议分次涂抹局部物体。"));
    m_stop = makeButton(qtTrId("停止处理"), "inpaintStop", selSec);
    m_stop->setFixedHeight(34);
    selSec->addWidget(m_preview);
    selSec->addWidget(m_stop);
    m_panel->addSection(selSec);

    // ---- 统一底栏 ----
    m_footer = new janus::ui::EditFooter(this);
    m_footer->setHistoryVisible(false);
    m_footer->resetButton()->hide();
    root->addWidget(m_footer);
    m_status = m_footer->statusLabel();
    m_status->setObjectName(QStringLiteral("inpaintStatus"));
    m_status->show();
    auto* cancel = m_footer->cancelButton();
    cancel->setObjectName(QStringLiteral("inpaintCancel"));
    m_apply = m_footer->applyButton();
    m_apply->setObjectName(QStringLiteral("inpaintApply"));
    m_saveAs = m_footer->applySaveAsButton();
    m_saveAs->setObjectName(QStringLiteral("inpaintApplySaveAs"));

    connect(m_brush, &QPushButton::clicked, this, [this] {
        m_canvas->setErase(false); m_maskView->click();
    });
    connect(m_erase, &QPushButton::clicked, this, [this] {
        m_canvas->setErase(true); m_maskView->click();
    });
    connect(m_diameter, &QSlider::valueChanged, this, [this](int value) {
        m_diameterValue->setText(QStringLiteral("%1 px").arg(value));
        m_canvas->setBrushDiameter(value);
    });
    connect(m_views, &janus::ui::CompareSegment::currentChanged, this, [this](int view) {
        m_canvas->setView(view == 0 ? InpaintCanvas::View::Mask
                          : view == 1 ? InpaintCanvas::View::Original : InpaintCanvas::View::Result);
    });
    connect(m_undo, &QPushButton::clicked, m_canvas, &InpaintCanvas::undo);
    connect(m_redo, &QPushButton::clicked, m_canvas, &InpaintCanvas::redo);
    connect(m_clear, &QPushButton::clicked, m_canvas, &InpaintCanvas::clearMask);
    auto* undoKey = new QShortcut(QKeySequence::Undo, this);
    auto* redoKey = new QShortcut(QKeySequence::Redo, this);
    connect(undoKey, &QShortcut::activated, m_undo, &QPushButton::click);
    connect(redoKey, &QShortcut::activated, m_redo, &QPushButton::click);
    connect(fit, &QPushButton::clicked, m_canvas, &InpaintCanvas::fitImage);
    connect(actual, &QPushButton::clicked, m_canvas, &InpaintCanvas::actualSize);
    connect(m_canvas, &InpaintCanvas::zoomChanged, this, [this](qreal zoom) {
        m_zoomLabel->setText(QStringLiteral("%1%").arg(zoom * 100, 0, 'f', 0));
    });
    connect(m_canvas, &InpaintCanvas::maskAboutToChange, this, &InpaintDialog::invalidatePreview);
    connect(m_canvas, &InpaintCanvas::maskChanged, this, [this] { refreshPlan(); updateControls(); });
    connect(m_preview, &QPushButton::clicked, this, [this] { startJob(Job::Preview); });
    connect(m_stop, &QPushButton::clicked, this, [this] {
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
        m_stop->setEnabled(false);
        m_status->setText(qtTrId("正在停止…"));
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        apply();
    });
    connect(m_saveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // 插件在提交成功(accepted)后发 save-as.requested
        apply();
    });
    connect(cancel, &QPushButton::clicked, this, &InpaintDialog::reject);
    m_installPoll = new QTimer(this);
    m_installPoll->setInterval(100);
    connect(m_installPoll, &QTimer::timeout, this, &InpaintDialog::pollInstall);
}

void InpaintDialog::refreshModel() {
    const auto model = inpaint::status();
    m_available = model.available;
    m_modelMessage = model.message;
    setProperty("modelAvailable", m_available);
    m_modelCard->setInstallBytes(janus::ai::pendingDownloadBytes(janus::ai::ModelId::Inpainting));
    m_modelCard->setState(m_available ? janus::ui::ModelPrepCard::State::Ready
                                      : janus::ui::ModelPrepCard::State::Missing,
                          model.message);
}

void InpaintDialog::refreshPlan() {
    m_planAllowed = false;
    if (!m_sourceAllowed) {
        m_planLabel->setText(qtTrId("图片为空、超过 24 Mi 像素或单边超过 32768 像素，无法消除。"));
    } else if (!m_canvas->mask().hasSelection()) {
        m_planLabel->setText(qtTrId("请用画笔涂抹需要消除的区域。"));
    } else {
        const auto value = inpaint::plan(m_source, m_canvas->mask().image());
        m_planAllowed = value.allowed();
        setProperty("workRect", value.workRect);
        m_planLabel->setText(m_planAllowed
            ? qtTrId("处理区域：%1 × %2；处理分辨率：%3 × %4。预计主程序工作内存：%5 MB。")
                .arg(value.workRect.width()).arg(value.workRect.height())
                .arg(value.scaledSize.width()).arg(value.scaledSize.height())
                .arg((value.estimatedHostBytes + 999999) / 1000000)
            : value.error);
    }
    setProperty("planAllowed", m_planAllowed);
    setProperty("hasSelection", m_canvas->mask().hasSelection());
    if (!m_running) m_status->setText(!m_planAllowed ? m_planLabel->text()
        : !m_available ? m_modelMessage : qtTrId("选区已更新，请预览消除结果。"));
}

void InpaintDialog::invalidatePreview() {
    if (m_closing) return;
    ++m_generation;
    m_ready = false;
    m_planAllowed = false;
    setProperty("planAllowed", false);
    m_result = {};
    m_canvas->setResult({});
    if (m_resultView->isChecked()) m_maskView->click();
    if (m_running && m_cancel) m_cancel->store(true, std::memory_order_release);
    m_status->setText(qtTrId("选区已变化，请重新预览。"));
    updateControls();
}

void InpaintDialog::updateControls() {
    const bool editing = m_sourceAllowed && !m_documentChanged && !m_closing
        && !(m_running && m_job == Job::Install);
    const bool drawing = m_canvas->mask().drawing();
    m_canvas->setEditingEnabled(editing);
    m_tool->setEnabled(editing);
    m_diameter->setEnabled(editing);
    m_undo->setEnabled(editing && m_canvas->mask().canUndo());
    m_redo->setEnabled(editing && m_canvas->mask().canRedo());
    m_clear->setEnabled(editing && !drawing && m_canvas->mask().hasSelection());
    m_install->setEnabled(!m_running && !drawing && !m_closing && !m_documentChanged);
    m_preview->setEnabled(editing && !m_running && !drawing && m_available && m_planAllowed);
    const bool canApply = !m_running && !drawing && m_ready && m_previewGeneration == m_generation
                          && !m_closing && !m_documentChanged;
    m_apply->setEnabled(canApply);
    m_saveAs->setEnabled(canApply);
    m_resultView->setEnabled(m_ready);
    // 处理中把「预览消除」换成「停止处理」(B7-03)。
    const bool processing = m_running && m_job == Job::Preview;
    m_preview->setVisible(!processing);
    m_stop->setVisible(processing);
    m_stop->setEnabled(processing && !m_closing);
    setProperty("busy", m_running);
    setProperty("previewReady", m_ready);
    setProperty("maskGeneration", QVariant::fromValue(m_generation));
    setProperty("historyBytes", QVariant::fromValue(m_canvas->mask().historyBytes()));
}

void InpaintDialog::startJob(Job kind) {
    if (m_running || m_closing || m_documentChanged || m_canvas->mask().drawing()) return;
    if (kind == Job::Preview && (!m_available || !m_planAllowed)) return;
    m_ready = false;
    m_result = {};
    m_canvas->setResult({});
    if (m_resultView->isChecked()) m_maskView->click();
    m_job = kind;
    m_running = true;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_installProgress = kind == Job::Install ? std::make_shared<janus::ai::InstallProgress>() : nullptr;
    const auto cancel = m_cancel;
    const auto installProgress = m_installProgress;
    const auto source = m_source;
    const auto mask = m_canvas->mask().image();
    const auto generation = m_generation;
    m_status->setText(kind == Job::Install
        ? qtTrId("正在下载并校验模型，首次安装可能需要几分钟…")
        : qtTrId("正在消除选区，首次处理可能需要一些时间…"));
    if (kind == Job::Install) {
        m_modelCard->setState(janus::ui::ModelPrepCard::State::Verifying);
        m_installPoll->start();
    } else {
        // B7-05:处理状态放在画布底部,可停止。
        const QRect work = property("workRect").toRect();
        m_banner->present(janus::ui::StageBanner::Tone::Busy, qtTrId("正在本机消除…"),
                          work.isEmpty() ? QString()
                              : qtTrId("选区 %1 × %2 px，会缩到 512 像素以内处理。")
                                    .arg(work.width()).arg(work.height()),
                          qtTrId("停止处理"));
        m_banner->setProgress(0, 0);
    }
    updateControls();
    m_watcher->setFuture(QtConcurrent::run(&m_pool,
        [source, mask, cancel, installProgress, generation, kind] {
        WorkResult result;
        result.kind = kind;
        result.generation = generation;
        try {
            if (cancel->load(std::memory_order_acquire)) { result.cancelled = true; return result; }
            if (kind == Job::Install) {
                const auto installed = inpaint::install(cancel.get(), installProgress.get());
                result.error = installed.error;
                result.cancelled = installed.cancelled;
                result.failure = int(installed.failure);
            } else {
                janus::base::HeavyWorkPermit permit;
                const auto processed = inpaint::apply(source, mask, cancel.get());
                result.image = processed.image;
                result.error = processed.error;
                result.cancelled = processed.cancelled;
                if (!result.image.isNull() && result.image.size() != source.size()) {
                    result.image = {};
                    result.error = qtTrId("消除结果尺寸与原图不符。");
                }
            }
            result.cancelled = result.cancelled || cancel->load(std::memory_order_acquire);
        } catch (...) {
            result.cancelled = cancel->load(std::memory_order_acquire);
            if (!result.cancelled) result.error = qtTrId("消除处理失败，请检查可用内存或重新安装模型。");
            result.image = {};
        }
        return result;
    }));
}

void InpaintDialog::pollInstall() {
    if (!m_installProgress || !m_running || m_job != Job::Install) return;
    const int phase = m_installProgress->phase.load(std::memory_order_relaxed);
    if (phase == int(janus::ai::InstallPhase::Downloading)) {
        if (m_modelCard->state() != janus::ui::ModelPrepCard::State::Downloading)
            m_modelCard->setState(janus::ui::ModelPrepCard::State::Downloading);
        m_modelCard->setProgress(m_installProgress->done.load(std::memory_order_relaxed),
                                 m_installProgress->total.load(std::memory_order_relaxed));
    } else if (m_modelCard->state() != janus::ui::ModelPrepCard::State::Verifying) {
        m_modelCard->setState(janus::ui::ModelPrepCard::State::Verifying);
    }
}

void InpaintDialog::finishJob() {
    const auto result = m_watcher->result();
    m_running = false;
    m_cancel.reset();
    m_installPoll->stop();
    m_installProgress.reset();
    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }
    if (result.kind == Job::Install) {
        refreshModel();
        updateControls();
        using CardState = janus::ui::ModelPrepCard::State;
        if (!result.cancelled && !result.error.isEmpty()) {
            const auto failure = janus::ai::Failure(result.failure);
            m_modelCard->setState(failure == janus::ai::Failure::Offline ? CardState::Offline
                                  : failure == janus::ai::Failure::NoSpace ? CardState::NoSpace
                                                                           : CardState::Failed,
                                  result.error);
        }
        m_status->setText(result.cancelled ? qtTrId("模型安装已取消。")
            : !result.error.isEmpty() ? result.error : m_modelMessage);
        return;
    }
    m_banner->dismiss();
    if (result.generation != m_generation) {
        updateControls();
        m_status->setText(qtTrId("选区已变化，请重新预览。"));
        return;
    }
    if (result.cancelled || !result.error.isEmpty() || result.image.isNull()) {
        updateControls();
        m_status->setText(result.cancelled ? qtTrId("消除处理已取消。")
            : !result.error.isEmpty() ? result.error : qtTrId("无法生成消除结果。"));
        if (result.cancelled)
            m_banner->present(janus::ui::StageBanner::Tone::Info, qtTrId("已停止，图片没有变化"),
                              QString(), qtTrId("关闭"));
        return;
    }
    m_result = result.image;
    m_previewGeneration = result.generation;
    m_ready = true;
    m_canvas->setResult(m_result);
    updateControls();
    m_resultView->click();
    m_status->setText(qtTrId("预览已完成。应用将保存当前结果，修改选区后需重新预览。"));
}

void InpaintDialog::apply() {
    if (m_running || m_closing || m_documentChanged || !m_ready
        || m_previewGeneration != m_generation || m_canvas->mask().drawing()) return;
    if (m_commit && !m_commit(m_result)) {
        m_documentChanged = true;
        m_ready = false;
        m_result = {};
        setProperty("commitRejected", true);
        updateControls();
        m_status->setText(qtTrId("图片已变化，消除结果未应用。请关闭窗口后重新打开消除。"));
        // B7-05:处理期间图片变了,结果不自动套用。
        m_banner->present(janus::ui::StageBanner::Tone::Warning,
                          qtTrId("图片已变化，这份结果没有应用"),
                          qtTrId("处理期间主窗口里的图片变了。为避免错位，结果不会自动套用。"),
                          qtTrId("关闭"));
        return;
    }
    QDialog::accept();
}

void InpaintDialog::beginClose() {
    if (m_closing) return;
    m_closing = true;
    ++m_generation;
    m_ready = false;
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    updateControls();
    if (m_running) m_status->setText(qtTrId("正在停止…"));
}

void InpaintDialog::reject() {
    beginClose();
    if (m_running) hide();
    else QDialog::reject();
}

void InpaintDialog::closeEvent(QCloseEvent* event) {
    beginClose();
    if (m_running) { hide(); event->ignore(); }
    else QDialog::closeEvent(event);
}

} // namespace inpaint
