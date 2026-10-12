#include "UpscaleDialog.h"

#include "janus/base/ThreadPoolTuning.h"

#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace upscale {
namespace {
constexpr int kPreviewEdge = 128;
constexpr int kPreviewContext = 38;

QLabel* title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    return label;
}

QSize multiplied(const QSize& size, int factor) {
    return QSize(size.width() * factor, size.height() * factor);
}
} // namespace

// Paint at one output-image pixel per logical canvas pixel. The scroll area
// handles small windows instead of silently shrinking the detail comparison.
class UpscaleCanvas final : public QWidget {
public:
    explicit UpscaleCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("upscaleCanvas"));
        setMinimumSize(360, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setImages(const QImage& original, const QImage& result) {
        m_original = original;
        m_result = result;
        m_original.setDevicePixelRatio(1.0);
        m_result.setDevicePixelRatio(1.0);
        setMinimumSize(original.isNull() ? QSize(360, 300)
            : (original.size() + QSize(32, 32)).expandedTo(QSize(360, 300)));
        update();
    }
    void showOriginal(bool original) { m_showOriginal = original; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const QColor base = palette().color(QPalette::Base);
        const QColor alternate = palette().color(QPalette::AlternateBase);
        painter.fillRect(rect(), base);
        const QImage& image = m_showOriginal || m_result.isNull() ? m_original : m_result;
        if (image.isNull()) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(rect().adjusted(20, 20, -20, -20),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             qtTrId("正在准备局部预览…"));
            return;
        }
        const QRect target(QPoint((width() - image.width()) / 2,
                                   (height() - image.height()) / 2), image.size());
        painter.save();
        painter.setClipRect(target);
        for (int y = target.top(); y <= target.bottom(); y += 12)
            for (int x = target.left(); x <= target.right(); x += 12)
                painter.fillRect(QRect(x, y, 12, 12),
                    (((x - target.left()) / 12 + (y - target.top()) / 12) % 2)
                        ? alternate : base);
        painter.drawImage(target.topLeft(), image);
        painter.restore();
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(target.adjusted(0, 0, -1, -1));
    }

private:
    QImage m_original;
    QImage m_result;
    bool m_showOriginal = false;
};

UpscaleDialog::UpscaleDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    if (!source.isNull()) {
        const QSize size(std::min(kPreviewEdge, source.width()),
                         std::min(kPreviewEdge, source.height()));
        m_previewRect = QRect(QPoint((source.width() - size.width()) / 2,
                                     (source.height() - size.height()) / 2), size);
        m_contextRect = m_previewRect.adjusted(-kPreviewContext, -kPreviewContext,
                                               kPreviewContext, kPreviewContext)
                           .intersected(source.rect());
    }
    buildUi();
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(180);
    connect(m_debounce, &QTimer::timeout, this, &UpscaleDialog::startPreview);
    m_progressTimer = new QTimer(this);
    m_progressTimer->setInterval(100);
    connect(m_progressTimer, &QTimer::timeout, this, &UpscaleDialog::updateProgress);
    m_watcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watcher, &QFutureWatcher<WorkResult>::finished,
            this, &UpscaleDialog::finishJob);
    setProperty("busy", false);
    setProperty("previewReady", false);
    setProperty("commitRejected", false);
    setProperty("previewSourceSize", m_previewRect.size());
    refreshModel();
    refreshPlan();
    QTimer::singleShot(0, this, &UpscaleDialog::schedulePreview);
}

UpscaleDialog::~UpscaleDialog() {
    if (m_debounce) m_debounce->stop();
    if (m_progressTimer) m_progressTimer->stop();
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    if (m_watcher) disconnect(m_watcher, nullptr, this, nullptr);
    m_pool.clear();
    m_pool.waitForDone();
}

void UpscaleDialog::setCommitHandler(CommitHandler handler) {
    m_commit = std::move(handler);
}

void UpscaleDialog::buildUi() {
    setObjectName(QStringLiteral("upscaleDialog"));
    setWindowTitle(qtTrId("AI 超分辨率"));
    resize(980, 720);
    setMinimumSize(800, 570);
    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->setSpacing(16);
    root->addLayout(body, 1);
    auto* previewColumn = new QVBoxLayout;
    auto* viewRow = new QHBoxLayout;
    auto* viewGroup = new QButtonGroup(this);
    m_originalView = new QPushButton(qtTrId("原图（放大）"), this);
    m_resultView = new QPushButton(qtTrId("超分结果"), this);
    m_originalView->setObjectName(QStringLiteral("upscaleViewOriginal"));
    m_resultView->setObjectName(QStringLiteral("upscaleViewResult"));
    for (auto* button : {m_originalView, m_resultView}) {
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        button->setProperty("janusSegment", true);
        button->setProperty("janusSegmentPos", button == m_originalView
            ? QStringLiteral("first") : QStringLiteral("last"));
        viewGroup->addButton(button);
        viewRow->addWidget(button);
    }
    m_resultView->setChecked(true);
    viewRow->addStretch();
    previewColumn->addLayout(viewRow);
    auto* previewHint = new QLabel(qtTrId("中心局部预览：%1 × %2 源像素。以输出像素显示细节，应用时处理整张图片。")
        .arg(m_previewRect.width()).arg(m_previewRect.height()), this);
    previewHint->setWordWrap(true);
    previewHint->setObjectName(QStringLiteral("upscalePreviewHint"));
    previewColumn->addWidget(previewHint);
    auto* viewport = new QScrollArea(this);
    viewport->setObjectName(QStringLiteral("upscalePreviewScroll"));
    viewport->setFrameShape(QFrame::NoFrame);
    viewport->setWidgetResizable(true);
    m_canvas = new UpscaleCanvas(viewport);
    viewport->setWidget(m_canvas);
    previewColumn->addWidget(viewport, 1);
    connect(m_originalView, &QPushButton::clicked, this,
            [this] { m_canvas->showOriginal(true); });
    connect(m_resultView, &QPushButton::clicked, this,
            [this] { m_canvas->showOriginal(false); });
    body->addLayout(previewColumn, 1);

    auto* controlsScroll = new QScrollArea(this);
    controlsScroll->setFrameShape(QFrame::NoFrame);
    controlsScroll->setWidgetResizable(true);
    controlsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    controlsScroll->setMinimumWidth(270);
    controlsScroll->setMaximumWidth(330);
    m_controls = new QWidget(controlsScroll);
    auto* controls = new QVBoxLayout(m_controls);
    controls->setContentsMargins(4, 0, 4, 0);
    controls->addWidget(title(qtTrId("放大倍率"), m_controls));
    m_scale = new QComboBox(m_controls);
    m_scale->setObjectName(QStringLiteral("upscaleScale"));
    m_scale->setAccessibleName(qtTrId("放大倍率"));
    m_scale->addItem(QStringLiteral("2×"), 2);
    m_scale->addItem(QStringLiteral("4×"), 4);
    controls->addWidget(m_scale);
    m_dimensions = new QLabel(m_controls);
    m_dimensions->setObjectName(QStringLiteral("upscaleDimensions"));
    m_dimensions->setWordWrap(true);
    controls->addWidget(m_dimensions);
    m_memory = new QLabel(m_controls);
    m_memory->setObjectName(QStringLiteral("upscaleMemory"));
    m_memory->setWordWrap(true);
    controls->addWidget(m_memory);
    controls->addSpacing(14);
    controls->addWidget(title(qtTrId("本地超分模型"), m_controls));
    auto* hint = new QLabel(qtTrId("使用模型重建放大细节，图片不会上传。细节可能与原始场景不同，请先检查预览。透明度与高位深会保留。"), m_controls);
    hint->setWordWrap(true);
    controls->addWidget(hint);
    m_modelStatus = new QLabel(m_controls);
    m_modelStatus->setObjectName(QStringLiteral("upscaleModelStatus"));
    m_modelStatus->setWordWrap(true);
    controls->addWidget(m_modelStatus);
    m_description = new QLabel(m_controls);
    m_description->setObjectName(QStringLiteral("upscaleModelDescription"));
    m_description->setWordWrap(true);
    controls->addWidget(m_description);
    m_install = new QPushButton(m_controls);
    m_install->setObjectName(QStringLiteral("upscaleInstallModel"));
    m_install->setAutoDefault(false);
    controls->addWidget(m_install);
    controls->addStretch();
    controlsScroll->setWidget(m_controls);
    body->addWidget(controlsScroll);
    connect(m_scale, &QComboBox::currentIndexChanged, this, [this] {
        refreshPlan();
        schedulePreview();
    });
    connect(m_install, &QPushButton::clicked, this, &UpscaleDialog::installModel);

    m_progressBar = new QProgressBar(this);
    m_progressBar->setObjectName(QStringLiteral("upscaleProgress"));
    m_progressBar->setVisible(false);
    root->addWidget(m_progressBar);
    auto* footer = new QHBoxLayout;
    m_status = new QLabel(qtTrId("准备中…"), this);
    m_status->setObjectName(QStringLiteral("upscaleStatus"));
    m_status->setWordWrap(true);
    footer->addWidget(m_status, 1);
    m_cancelButton = new QPushButton(qtTrId("取消"), this);
    m_cancelButton->setObjectName(QStringLiteral("upscaleCancel"));
    m_cancelButton->setAutoDefault(false);
    m_apply = new QPushButton(qtTrId("应用"), this);
    m_apply->setObjectName(QStringLiteral("upscaleApply"));
    m_apply->setDefault(true);
    m_apply->setEnabled(false);
    footer->addWidget(m_cancelButton);
    footer->addWidget(m_apply);
    root->addLayout(footer);
    connect(m_cancelButton, &QPushButton::clicked, this, &UpscaleDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, &UpscaleDialog::apply);
}

Options UpscaleDialog::options() const {
    Options value;
    value.scale = m_scale->currentData().toInt();
    return value;
}

void UpscaleDialog::refreshModel() {
    const auto state = upscale::status();
    m_available = state.available;
    setProperty("modelAvailable", m_available);
    m_modelStatus->setText(state.message);
    m_description->setText(upscale::downloadDescription());
    m_install->setText(m_available ? qtTrId("重新安装模型") : qtTrId("安装模型"));
}

void UpscaleDialog::refreshPlan() {
    const auto value = upscale::plan(m_source, options());
    m_planAllowed = value.allowed();
    m_planError = value.error;
    setProperty("scaleFactor", options().scale);
    setProperty("outputSize", value.outputSize);
    setProperty("planAllowed", m_planAllowed);
    m_dimensions->setText(qtTrId("原图：%1 × %2 → 输出：%3 × %4")
        .arg(m_source.width()).arg(m_source.height())
        .arg(qint64(m_source.width()) * options().scale)
        .arg(qint64(m_source.height()) * options().scale));
    m_memory->setText(m_planAllowed
        ? qtTrId("预计主程序工作内存：%1 MB。超出尺寸或内存限制时无法应用。")
            .arg((value.estimatedHostBytes + 999999) / 1000000)
        : m_planError);
}

void UpscaleDialog::schedulePreview() {
    if (m_closing || m_exclusive || m_documentChanged) return;
    ++m_generation;
    m_previewReady = false;
    setProperty("previewReady", false);
    m_apply->setEnabled(false);
    m_canvas->setImages({}, {});
    m_debounce->stop();
    if (m_running) {
        m_pendingPreview = true;
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
        return;
    }
    if (!m_planAllowed) {
        setBusy(false);
        m_status->setText(m_planError);
        return;
    }
    setBusy(true);
    m_status->setText(m_available ? qtTrId("正在生成局部超分预览…") : m_modelStatus->text());
    m_debounce->start();
}

void UpscaleDialog::startPreview() {
    if (m_closing || m_exclusive || m_documentChanged || !m_planAllowed) return;
    if (m_running) { m_pendingPreview = true; return; }
    startJob(Job::Preview);
}

void UpscaleDialog::startJob(Job kind) {
    if (m_closing || m_running) return;
    m_running = true;
    m_job = kind;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<Progress>();
    const auto cancel = m_cancel;
    const auto progress = m_progress;
    const auto renderOptions = options();
    const auto generation = m_generation;
    const auto source = m_source;
    const auto previewRect = m_previewRect;
    const auto contextRect = m_contextRect;
    const bool available = m_available;
    const QString unavailableMessage = m_modelStatus->text();
    setBusy(true, kind != Job::Preview);
    if (kind == Job::Install)
        m_status->setText(qtTrId("正在下载并校验模型，首次安装可能需要几分钟…"));
    else if (kind == Job::Apply)
        m_status->setText(qtTrId("正在处理整张图片…"));
    m_progressTimer->start();
    m_watcher->setFuture(QtConcurrent::run(&m_pool,
        [source, renderOptions, generation, kind, cancel, progress, previewRect,
         contextRect, available, unavailableMessage] {
            WorkResult result;
            result.generation = generation;
            result.kind = kind;
            try {
                if (cancel->load(std::memory_order_acquire)) {
                    result.cancelled = true;
                    return result;
                }
                if (kind == Job::Install) {
                    const auto installed = upscale::install(cancel.get());
                    result.error = installed.error;
                    result.cancelled = installed.cancelled;
                } else {
                    janus::base::HeavyWorkPermit permit;
                    QImage input = source;
                    if (kind == Job::Preview) {
                        result.originalPreview = source.copy(previewRect).scaled(
                            multiplied(previewRect.size(), renderOptions.scale),
                            Qt::IgnoreAspectRatio, Qt::FastTransformation);
                        input = source.copy(contextRect);
                    }
                    if (!available) {
                        result.error = unavailableMessage;
                    } else {
                        const auto rendered = upscale::apply(input, renderOptions,
                                                               cancel.get(), progress.get());
                        result.image = rendered.image;
                        result.error = rendered.error;
                        result.cancelled = rendered.cancelled;
                        if (kind == Job::Preview && !result.image.isNull()) {
                            if (result.image.size() != multiplied(contextRect.size(), renderOptions.scale)) {
                                result.image = {};
                                result.error = qtTrId("超分预览尺寸与请求不符。");
                            } else {
                                const QPoint offset = (previewRect.topLeft() - contextRect.topLeft())
                                    * renderOptions.scale;
                                result.image = result.image.copy(QRect(offset,
                                    multiplied(previewRect.size(), renderOptions.scale)));
                            }
                        }
                    }
                }
                result.cancelled = result.cancelled || cancel->load(std::memory_order_acquire);
            } catch (...) {
                result.cancelled = cancel->load(std::memory_order_acquire);
                result.image = {};
                if (!result.cancelled) result.error = qtTrId("超分处理失败，请检查可用内存或重新安装模型。");
            }
            return result;
        }));
}

void UpscaleDialog::finishJob() {
    const WorkResult result = m_watcher->result();
    m_running = false;
    m_progressTimer->stop();
    m_cancel.reset();
    m_progress.reset();
    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }
    if (result.kind == Job::Preview
        && (m_pendingPreview || result.generation != m_generation)) {
        m_pendingPreview = false;
        setBusy(false);
        schedulePreview();
        return;
    }
    setBusy(false);
    if (result.kind == Job::Install) {
        refreshModel();
        if (result.cancelled) m_status->setText(qtTrId("模型安装已取消。"));
        else if (!result.error.isEmpty()) m_status->setText(result.error);
        else if (!m_available) m_status->setText(m_modelStatus->text());
        else schedulePreview();
        return;
    }
    if (result.cancelled || result.generation != m_generation) {
        m_status->setText(qtTrId("超分处理已取消。"));
        return;
    }
    if (result.kind == Job::Preview)
        m_canvas->setImages(result.originalPreview, result.image);
    if (!result.error.isEmpty() || result.image.isNull()) {
        m_status->setText(result.error.isEmpty() ? qtTrId("无法生成超分结果。") : result.error);
        return;
    }
    if (result.kind == Job::Apply) {
        if (m_commit && !m_commit(result.image)) {
            m_documentChanged = true;
            m_result = {};
            setProperty("commitRejected", true);
            setBusy(false);
            m_status->setText(qtTrId("图片已变化，超分结果未应用。请关闭窗口后重新打开超分。"));
            return;
        }
        m_result = result.image;
        QDialog::accept();
        return;
    }
    m_previewReady = true;
    setProperty("previewReady", true);
    setProperty("previewResultSize", result.image.size());
    setBusy(false);
    m_status->setText(qtTrId("局部预览已更新。应用后将处理整张图片。"));
}

void UpscaleDialog::updateProgress() {
    if (!m_progress || !m_running) return;
    const int total = m_progress->totalTiles.load(std::memory_order_acquire);
    const int completed = m_progress->completedTiles.load(std::memory_order_acquire);
    if (total > 0) {
        m_progressBar->setRange(0, total);
        m_progressBar->setValue(std::clamp(completed, 0, total));
        m_progressBar->setFormat(qtTrId("已完成 %v / %m 块"));
    } else {
        m_progressBar->setRange(0, 0);
    }
}

void UpscaleDialog::apply() {
    if (m_closing || m_running || !m_previewReady || !m_available
        || !m_planAllowed || m_documentChanged) return;
    m_debounce->stop();
    m_pendingPreview = false;
    ++m_generation;
    m_result = {};
    startJob(Job::Apply);
}

void UpscaleDialog::installModel() {
    if (m_closing || m_running || m_exclusive || m_documentChanged) return;
    m_debounce->stop();
    m_pendingPreview = false;
    m_previewReady = false;
    setProperty("previewReady", false);
    ++m_generation;
    startJob(Job::Install);
}

void UpscaleDialog::setBusy(bool busy, bool exclusive) {
    m_exclusive = busy && exclusive;
    setProperty("busy", busy);
    m_controls->setEnabled(!m_exclusive && !m_documentChanged);
    m_install->setEnabled(!busy);
    m_apply->setEnabled(!busy && m_previewReady && m_available && m_planAllowed
                        && !m_documentChanged);
    m_apply->setText(m_exclusive && m_job == Job::Apply ? qtTrId("处理中…") : qtTrId("应用"));
    m_progressBar->setVisible(busy);
    if (busy) m_progressBar->setRange(0, 0);
}

void UpscaleDialog::beginClose() {
    if (m_closing) return;
    m_closing = true;
    ++m_generation;
    m_debounce->stop();
    m_progressTimer->stop();
    m_pendingPreview = false;
    m_previewReady = false;
    setProperty("previewReady", false);
    setProperty("busy", m_running);
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
    if (m_running) m_status->setText(qtTrId("正在停止…"));
}

void UpscaleDialog::reject() {
    beginClose();
    if (m_running) hide();
    else QDialog::reject();
}

void UpscaleDialog::closeEvent(QCloseEvent* event) {
    beginClose();
    if (m_running) { hide(); event->ignore(); }
    else QDialog::closeEvent(event);
}

} // namespace upscale
