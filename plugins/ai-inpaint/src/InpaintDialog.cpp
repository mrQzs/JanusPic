#include "InpaintDialog.h"

#include "InpaintCanvas.h"
#include "InpaintEngine.h"
#include "janus/base/ThreadPoolTuning.h"

#include <QButtonGroup>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSpinBox>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

namespace inpaint {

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
    resize(1080, 760);
    setMinimumSize(880, 620);
    auto* root = new QVBoxLayout(this);
    auto* tools = new QHBoxLayout;
    auto makeButton = [this](const QString& text, const char* name) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        return button;
    };
    m_brush = makeButton(qtTrId("消除画笔"), "inpaintBrush");
    m_erase = makeButton(qtTrId("擦除选区"), "inpaintErase");
    auto* brushGroup = new QButtonGroup(this);
    for (auto* button : {m_brush, m_erase}) {
        button->setCheckable(true);
        brushGroup->addButton(button);
        tools->addWidget(button);
    }
    m_brush->setChecked(true);
    tools->addWidget(new QLabel(qtTrId("笔径（源像素）"), this));
    m_diameter = new QSpinBox(this);
    m_diameter->setObjectName(QStringLiteral("inpaintDiameter"));
    m_diameter->setAccessibleName(qtTrId("笔径（源像素）"));
    m_diameter->setRange(1, 2048);
    m_diameter->setValue(30);
    tools->addWidget(m_diameter);
    tools->addStretch();
    m_undo = makeButton(qtTrId("撤销选区"), "inpaintUndo");
    m_redo = makeButton(qtTrId("重做选区"), "inpaintRedo");
    m_clear = makeButton(qtTrId("清空选区"), "inpaintClear");
    for (auto* button : {m_undo, m_redo, m_clear}) tools->addWidget(button);
    root->addLayout(tools);

    auto* body = new QHBoxLayout;
    body->setSpacing(16);
    auto* imageColumn = new QVBoxLayout;
    auto* viewRow = new QHBoxLayout;
    m_maskView = makeButton(qtTrId("绘制选区"), "inpaintViewMask");
    m_originalView = makeButton(qtTrId("原图"), "inpaintViewOriginal");
    m_resultView = makeButton(qtTrId("消除结果"), "inpaintViewResult");
    auto* viewGroup = new QButtonGroup(this);
    int position = 0;
    for (auto* button : {m_maskView, m_originalView, m_resultView}) {
        button->setCheckable(true);
        button->setProperty("janusSegment", true);
        button->setProperty("janusSegmentPos", position == 0 ? QStringLiteral("first")
            : position == 2 ? QStringLiteral("last") : QStringLiteral("middle"));
        ++position;
        viewGroup->addButton(button);
        viewRow->addWidget(button);
    }
    m_maskView->setChecked(true);
    viewRow->addStretch();
    imageColumn->addLayout(viewRow);
    m_canvas = new InpaintCanvas(m_sourceAllowed ? m_source : QImage{}, this);
    imageColumn->addWidget(m_canvas, 1);
    auto* zoomRow = new QHBoxLayout;
    auto* fit = makeButton(qtTrId("适应窗口"), "inpaintFit");
    auto* actual = makeButton(QStringLiteral("100%"), "inpaintActualSize");
    m_zoomLabel = new QLabel(this);
    m_zoomLabel->setObjectName(QStringLiteral("inpaintZoom"));
    zoomRow->addWidget(fit);
    zoomRow->addWidget(actual);
    zoomRow->addWidget(m_zoomLabel);
    zoomRow->addStretch();
    imageColumn->addLayout(zoomRow);
    auto* hint = new QLabel(qtTrId("涂抹需要消除的区域。滚轮缩放，空格拖动或中键平移。原图与结果视图不修改选区。"), this);
    hint->setWordWrap(true);
    imageColumn->addWidget(hint);
    body->addLayout(imageColumn, 1);

    auto* settings = new QScrollArea(this);
    settings->setFrameShape(QFrame::NoFrame);
    settings->setWidgetResizable(true);
    settings->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    settings->setMinimumWidth(250);
    settings->setMaximumWidth(300);
    auto* content = new QWidget(settings);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(4, 0, 4, 0);
    auto* title = new QLabel(qtTrId("本地消除模型"), content);
    QFont font = title->font();
    font.setBold(true);
    title->setFont(font);
    column->addWidget(title);
    auto* explanation = new QLabel(qtTrId("模型根据周围内容补全选区，图片不会上传。请先检查结果；较小选区通常更自然。透明度与高位深会保留。"), content);
    explanation->setWordWrap(true);
    column->addWidget(explanation);
    auto* resolutionHint = new QLabel(qtTrId("大选区会缩小至 512 像素处理，建议分次涂抹局部物体。"), content);
    resolutionHint->setWordWrap(true);
    column->addWidget(resolutionHint);
    m_modelStatus = new QLabel(content);
    m_modelStatus->setObjectName(QStringLiteral("inpaintModelStatus"));
    m_modelStatus->setWordWrap(true);
    m_description = new QLabel(content);
    m_description->setObjectName(QStringLiteral("inpaintModelDescription"));
    m_description->setWordWrap(true);
    column->addWidget(m_modelStatus);
    column->addWidget(m_description);
    m_install = makeButton(qtTrId("安装模型"), "inpaintInstallModel");
    column->addWidget(m_install);
    column->addSpacing(16);
    m_planLabel = new QLabel(content);
    m_planLabel->setObjectName(QStringLiteral("inpaintPlan"));
    m_planLabel->setWordWrap(true);
    column->addWidget(m_planLabel);
    auto* historyHint = new QLabel(qtTrId("选区撤销保留最近的笔迹。应用后可在主窗口撤销整次消除。"), content);
    historyHint->setWordWrap(true);
    column->addWidget(historyHint);
    column->addStretch();
    settings->setWidget(content);
    body->addWidget(settings);
    root->addLayout(body, 1);

    m_progress = new QProgressBar(this);
    m_progress->setObjectName(QStringLiteral("inpaintProgress"));
    m_progress->setRange(0, 0);
    m_progress->hide();
    root->addWidget(m_progress);
    auto* footer = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("inpaintStatus"));
    m_status->setWordWrap(true);
    footer->addWidget(m_status, 1);
    m_stop = makeButton(qtTrId("停止处理"), "inpaintStop");
    m_preview = makeButton(qtTrId("预览消除"), "inpaintPreview");
    auto* cancel = makeButton(qtTrId("取消"), "inpaintCancel");
    m_apply = makeButton(qtTrId("应用"), "inpaintApply");
    for (auto* button : {m_stop, m_preview, cancel, m_apply}) footer->addWidget(button);
    root->addLayout(footer);
    connect(m_brush, &QPushButton::clicked, this, [this] {
        m_canvas->setErase(false); m_maskView->click();
    });
    connect(m_erase, &QPushButton::clicked, this, [this] {
        m_canvas->setErase(true); m_maskView->click();
    });
    connect(m_diameter, &QSpinBox::valueChanged, m_canvas, &InpaintCanvas::setBrushDiameter);
    connect(m_maskView, &QPushButton::clicked, this, [this] { m_canvas->setView(InpaintCanvas::View::Mask); });
    connect(m_originalView, &QPushButton::clicked, this, [this] { m_canvas->setView(InpaintCanvas::View::Original); });
    connect(m_resultView, &QPushButton::clicked, this, [this] { m_canvas->setView(InpaintCanvas::View::Result); });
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
    connect(m_install, &QPushButton::clicked, this, [this] { startJob(Job::Install); });
    connect(m_preview, &QPushButton::clicked, this, [this] { startJob(Job::Preview); });
    connect(m_stop, &QPushButton::clicked, this, [this] {
        if (m_cancel) m_cancel->store(true, std::memory_order_release);
        m_stop->setEnabled(false);
        m_status->setText(qtTrId("正在停止…"));
    });
    connect(m_apply, &QPushButton::clicked, this, &InpaintDialog::apply);
    connect(cancel, &QPushButton::clicked, this, &InpaintDialog::reject);
}

void InpaintDialog::refreshModel() {
    const auto model = inpaint::status();
    m_available = model.available;
    setProperty("modelAvailable", m_available);
    m_modelStatus->setText(model.message);
    m_description->setText(inpaint::downloadDescription());
    m_install->setText(m_available ? qtTrId("重新安装模型") : qtTrId("安装模型"));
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
        : !m_available ? m_modelStatus->text() : qtTrId("选区已更新，请预览消除结果。"));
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
    for (auto* button : {m_brush, m_erase}) button->setEnabled(editing);
    m_diameter->setEnabled(editing);
    m_undo->setEnabled(editing && m_canvas->mask().canUndo());
    m_redo->setEnabled(editing && m_canvas->mask().canRedo());
    m_clear->setEnabled(editing && !drawing && m_canvas->mask().hasSelection());
    m_install->setEnabled(!m_running && !drawing && !m_closing && !m_documentChanged);
    m_preview->setEnabled(editing && !m_running && !drawing && m_available && m_planAllowed);
    m_apply->setEnabled(!m_running && !drawing && m_ready && m_previewGeneration == m_generation
                        && !m_closing && !m_documentChanged);
    m_resultView->setEnabled(m_ready);
    m_progress->setVisible(m_running);
    m_stop->setVisible(m_running);
    m_stop->setEnabled(m_running && !m_closing);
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
    const auto cancel = m_cancel;
    const auto source = m_source;
    const auto mask = m_canvas->mask().image();
    const auto generation = m_generation;
    m_status->setText(kind == Job::Install
        ? qtTrId("正在下载并校验模型，首次安装可能需要几分钟…")
        : qtTrId("正在消除选区，首次处理可能需要一些时间…"));
    updateControls();
    m_watcher->setFuture(QtConcurrent::run(&m_pool, [source, mask, cancel, generation, kind] {
        WorkResult result;
        result.kind = kind;
        result.generation = generation;
        try {
            if (cancel->load(std::memory_order_acquire)) { result.cancelled = true; return result; }
            if (kind == Job::Install) {
                const auto installed = inpaint::install(cancel.get());
                result.error = installed.error;
                result.cancelled = installed.cancelled;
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

void InpaintDialog::finishJob() {
    const auto result = m_watcher->result();
    m_running = false;
    m_cancel.reset();
    if (m_closing) {
        setProperty("busy", false);
        QTimer::singleShot(0, this, [this] { QDialog::reject(); });
        return;
    }
    if (result.kind == Job::Install) {
        refreshModel();
        updateControls();
        m_status->setText(result.cancelled ? qtTrId("模型安装已取消。")
            : !result.error.isEmpty() ? result.error : m_modelStatus->text());
        return;
    }
    if (result.generation != m_generation) {
        updateControls();
        m_status->setText(qtTrId("选区已变化，请重新预览。"));
        return;
    }
    if (result.cancelled || !result.error.isEmpty() || result.image.isNull()) {
        updateControls();
        m_status->setText(result.cancelled ? qtTrId("消除处理已取消。")
            : !result.error.isEmpty() ? result.error : qtTrId("无法生成消除结果。"));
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
