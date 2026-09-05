#include <QCoreApplication>
#include "BatchDialog.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"
#include "janus/plugin/ServiceLocator.h"
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

using batch_engine::Step;
using batch_engine::StepType;

namespace {

QString humanSize(qint64 bytes) {
    const double mb = double(bytes) / (1024.0 * 1024.0);
    if (mb >= 100.0) return QString::number(qRound(mb)) + QStringLiteral(" MB");
    if (mb >= 0.1)   return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    return QString::number(double(bytes) / 1024.0, 'f', 0) + QStringLiteral(" KB");
}

QLabel* sectionLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

// 多目录源的共同根（保留子目录结构=相对共同根镜像层级）。
// 逐级上溯而非 split/join 重建，保住盘符/POSIX 根/UNC 前导语义
// （Codex review 中级项）；跨盘符无共同根返回空。
QString commonRootOf(const QVector<QString>& dirs) {
    if (dirs.isEmpty()) return {};
    const auto isPrefix = [](const QString& root, const QString& path) {
        if (!path.startsWith(root, Qt::CaseInsensitive)) return false;
        return path.size() == root.size()
            || root.endsWith(QLatin1Char('/'))
            || path.at(root.size()) == QLatin1Char('/');
    };
    // UNC 最小共享根 //server/share：上溯不得跨 share（//server 不是有效根）。
    const auto atUncShareRoot = [](const QString& root) {
        return root.startsWith(QStringLiteral("//"))
            && root.count(QLatin1Char('/')) <= 3;
    };
    QString root = QDir(dirs.first()).absolutePath();
    for (const QString& d : dirs) {
        const QString p = QDir(d).absolutePath();
        while (!isPrefix(root, p)) {
            if (atUncShareRoot(root)) return {};   // 跨 UNC share：无共同根
            const QString parent = QFileInfo(root).path();
            if (parent == root) return {};   // 已到卷根仍不匹配：跨盘符
            root = parent;
        }
    }
    return root;
}

}  // namespace

BatchDialog::BatchDialog(janus::core::ICoreContext* ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("batchDialog"));
    setWindowTitle(qtTrId("批量处理"));
    const int fh = fontMetrics().height();
    resize(fh * 74, fh * 40);
    m_previewGeneration = std::make_shared<std::atomic<quint64>>(0);
    m_previewPool.setMaxThreadCount(1);
    m_previewPool.setExpiryTimeout(-1);

    // 默认流水线（设计稿 3 步；"调色预设"以内置滤镜落地，见 BatchEngine 注）。
    Step resizeStep;   resizeStep.type = StepType::Resize;
    Step presetStep;   presetStep.type = StepType::ColorPreset;
    presetStep.presetName = qtTrId("暖色");
    Step wmStep;       wmStep.type = StepType::Watermark;
    m_steps = {resizeStep, presetStep, wmStep};

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->addWidget(buildQueueColumn(), /*stretch=*/5);
    body->addWidget(buildPipelineColumn(), /*stretch=*/6);
    body->addWidget(buildOutputColumn(), /*stretch=*/5);
    root->addLayout(body, /*stretch=*/1);
    root->addWidget(buildFooter());

    refreshPipelineList();
    refreshQueueFoot();
    refreshFooterIdle();
    refreshNamePreview();

    m_workerPool.setMaxThreadCount(1);
    m_workerPool.setExpiryTimeout(-1);
    m_workWatcher = new QFutureWatcher<WorkResult>(this);
    connect(m_workWatcher, &QFutureWatcher<WorkResult>::finished, this, [this] {
        if (!m_workWatcher->future().isValid()) return;
        consumeResult(m_workWatcher->result());
    });
}

BatchDialog::~BatchDialog() {
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    if (m_previewGeneration)
        m_previewGeneration->fetch_add(1, std::memory_order_acq_rel);
    if (m_workWatcher) disconnect(m_workWatcher, nullptr, this, nullptr);
    for (auto* watcher : m_previewWatchers)
        disconnect(watcher, nullptr, this, nullptr);
    m_workerPool.clear();
    m_previewPool.clear();
    // 插件 DLL 可能紧接着卸载；不能让仍在执行其代码的 lambda 越过析构。
    m_workerPool.waitForDone();
    m_previewPool.waitForDone();
}

QWidget* BatchDialog::buildQueueColumn() {
    auto* col = new QWidget(this);
    auto* lay = new QVBoxLayout(col);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* head = new QHBoxLayout;
    head->addWidget(sectionLabel(qtTrId("任务队列"), col));
    m_queueCountBadge = new QLabel(QStringLiteral("0"), col);
    m_queueCountBadge->setObjectName(QStringLiteral("batchQueueCount"));
    head->addWidget(m_queueCountBadge);
    head->addStretch(1);
    auto* addBtn = new QPushButton(qtTrId("添加"), col);
    addBtn->setObjectName(QStringLiteral("batchAddFiles"));
    addBtn->setAutoDefault(false);
    connect(addBtn, &QPushButton::clicked, this, [this]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, qtTrId("添加到任务队列"), QString(),
            qtTrId("图片 (*.jpg *.jpeg *.png *.webp *.bmp *.gif *.tif "
                           "*.tiff *.arw *.cr2 *.cr3 *.nef *.dng *.orf *.raf "
                           "*.rw2)"));
        if (!files.isEmpty()) addFiles(files);
    });
    head->addWidget(addBtn);
    auto* clearBtn = new QPushButton(qtTrId("清空"), col);
    clearBtn->setObjectName(QStringLiteral("batchClearFiles"));
    clearBtn->setToolTip(qtTrId("清空队列"));
    clearBtn->setAutoDefault(false);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        if (m_running) return;
        m_queue.clear();
        m_queueList->clear();
        refreshQueueFoot();
        refreshFooterIdle();
        schedulePreview();   // 片9:清空回占位
    });
    head->addWidget(clearBtn);
    lay->addLayout(head);

    m_queueList = new QTreeWidget(col);
    m_queueList->setObjectName(QStringLiteral("batchQueueList"));
    m_queueList->setHeaderLabels({qtTrId("文件"), qtTrId("状态")});
    m_queueList->setRootIsDecorated(false);
    m_queueList->setUniformRowHeights(true);
    m_queueList->header()->setStretchLastSection(false);
    m_queueList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_queueList->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    // 片9:切换选中即重算效果预览(以选中项为预览源)。
    connect(m_queueList, &QTreeWidget::currentItemChanged, this,
            [this]() { schedulePreview(); });
    lay->addWidget(m_queueList, /*stretch=*/1);

    m_queueFoot = new QLabel(col);
    m_queueFoot->setObjectName(QStringLiteral("batchQueueFoot"));
    lay->addWidget(m_queueFoot);
    return col;
}

QWidget* BatchDialog::buildPipelineColumn() {
    auto* col = new QWidget(this);
    auto* lay = new QVBoxLayout(col);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* head = new QHBoxLayout;
    head->addWidget(sectionLabel(qtTrId("处理流水线"), col));
    m_pipeBadge = new QLabel(col);
    m_pipeBadge->setObjectName(QStringLiteral("batchPipeBadge"));
    head->addWidget(m_pipeBadge);
    head->addStretch(1);
    auto* resetBtn = new QPushButton(qtTrId("重置"), col);
    resetBtn->setObjectName(QStringLiteral("batchResetPipe"));
    resetBtn->setAutoDefault(false);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        if (m_running) return;
        m_steps.clear();
        refreshPipelineList();
    });
    head->addWidget(resetBtn);
    lay->addLayout(head);

    auto* intro = new QLabel(
        qtTrId("按顺序对队列中每一张图执行以下操作。开关可临时停用某步。"
                       "所有操作非破坏，仅写入输出副本。"), col);
    intro->setWordWrap(true);
    lay->addWidget(intro);

    m_pipeList = new QListWidget(col);
    m_pipeList->setObjectName(QStringLiteral("batchPipeList"));
    lay->addWidget(m_pipeList, /*stretch=*/1);

    auto* ops = new QHBoxLayout;
    auto* upBtn = new QPushButton(qtTrId("上移"), col);
    upBtn->setObjectName(QStringLiteral("batchStepUp"));
    auto* downBtn = new QPushButton(qtTrId("下移"), col);
    downBtn->setObjectName(QStringLiteral("batchStepDown"));
    auto* toggleBtn = new QPushButton(qtTrId("停用/启用"), col);
    toggleBtn->setObjectName(QStringLiteral("batchStepToggle"));
    auto* removeBtn = new QPushButton(qtTrId("删除"), col);
    removeBtn->setObjectName(QStringLiteral("batchStepRemove"));
    for (QPushButton* b : {upBtn, downBtn, toggleBtn, removeBtn}) {
        b->setAutoDefault(false);
        ops->addWidget(b);
    }
    connect(upBtn, &QPushButton::clicked, this, [this]() {
        const int i = m_pipeList->currentRow();
        if (m_running || i <= 0) return;
        std::swap(m_steps[i], m_steps[i - 1]);
        refreshPipelineList();
        m_pipeList->setCurrentRow(i - 1);
    });
    connect(downBtn, &QPushButton::clicked, this, [this]() {
        const int i = m_pipeList->currentRow();
        if (m_running || i < 0 || i + 1 >= m_steps.size()) return;
        std::swap(m_steps[i], m_steps[i + 1]);
        refreshPipelineList();
        m_pipeList->setCurrentRow(i + 1);
    });
    connect(toggleBtn, &QPushButton::clicked, this, [this]() {
        const int i = m_pipeList->currentRow();
        if (m_running || i < 0 || i >= m_steps.size()) return;
        m_steps[i].enabled = !m_steps[i].enabled;
        refreshPipelineList();
        m_pipeList->setCurrentRow(i);
    });
    connect(removeBtn, &QPushButton::clicked, this, [this]() {
        const int i = m_pipeList->currentRow();
        if (m_running || i < 0 || i >= m_steps.size()) return;
        m_steps.removeAt(i);
        refreshPipelineList();
    });
    lay->addLayout(ops);

    auto* addOp = new QPushButton(qtTrId("添加操作"), col);
    addOp->setObjectName(QStringLiteral("batchAddOp"));
    addOp->setAutoDefault(false);
    auto* menu = new QMenu(addOp);
    const struct { StepType type; QString hint; } kLib[] = {
        {StepType::Resize,      qtTrId("长边 2048 px · 不放大")},
        {StepType::ColorPreset, qtTrId("应用内置调色预设")},
        {StepType::Watermark,   qtTrId("文字 © Studio Janus · 右下")},
        {StepType::CropRatio,   qtTrId("统一裁切到 3 : 2 · 居中")},
        {StepType::Frame,       qtTrId("白色 4% 描边 + EXIF 铭牌")},
        {StepType::AutoEnhance, qtTrId("一键对比度 / 白平衡")},
        {StepType::RemoveBackground, qtTrId("自动边缘取样 · 透明 PNG")},
        {StepType::RotateExif,  qtTrId("按 EXIF 方向自动校正")},
        {StepType::Filter,      qtTrId("套用内置滤镜")},
    };
    for (const auto& entry : kLib) {
        QAction* act = menu->addAction(
            batch_engine::stepTitle(entry.type)
            + QStringLiteral(" — ") + entry.hint);
        const StepType type = entry.type;
        connect(act, &QAction::triggered, this, [this, type]() { addStep(type); });
    }
    addOp->setMenu(menu);
    lay->addWidget(addOp);

    // ── 片9:效果预览(设计中列底部 原图 → 输出 对比条)──
    lay->addWidget(sectionLabel(qtTrId("效果预览(近似)"), col));
    auto* prevRow = new QHBoxLayout;
    m_previewBefore = new QLabel(col);
    m_previewBefore->setObjectName(QStringLiteral("batchPreviewBefore"));
    m_previewAfter = new QLabel(col);
    m_previewAfter->setObjectName(QStringLiteral("batchPreviewAfter"));
    for (QLabel* l : {m_previewBefore, m_previewAfter}) {
        l->setAlignment(Qt::AlignCenter);
        l->setFrameShape(QFrame::StyledPanel);
        l->setMinimumHeight(90);
        l->setText(QStringLiteral("—"));
    }
    auto* arrow = new QLabel(QStringLiteral("→"), col);
    prevRow->addWidget(m_previewBefore, 1);
    prevRow->addWidget(arrow);
    prevRow->addWidget(m_previewAfter, 1);
    lay->addLayout(prevRow);
    // debounce:步骤/队列高频变化合并为一次重算(小图同步管线,毫秒级)。
    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(200);
    connect(m_previewTimer, &QTimer::timeout, this,
            [this] { updateEffectPreview(); });
    return col;
}

// 片9:取队列选中项(无选中取首项)限宽解码,前图直显,后图按当前
// 流水线跑 applyPipeline。解码/元数据/效果计算全部在 worker；即便 codec
// 不能原生缩放、需要扫描整份压缩数据，也不会阻塞 GUI。
// 注:预览是效果近似——尺寸类步骤按小图跑(Resize noUpscale 会跳过、
// 水印/边框比例按 160px 算),不代表最终输出尺寸(Codex 片9中级项注记)。
void BatchDialog::updateEffectPreview() {
    if (!m_previewBefore || !m_previewAfter) return;
    int row = m_queueList ? m_queueList->indexOfTopLevelItem(
                                m_queueList->currentItem()) : -1;
    if (row < 0 && !m_queue.isEmpty()) row = 0;
    if (row < 0 || row >= m_queue.size()) {
        m_previewBefore->setText(QStringLiteral("—"));
        m_previewBefore->setPixmap(QPixmap());
        m_previewAfter->setText(QStringLiteral("—"));
        m_previewAfter->setPixmap(QPixmap());
        return;
    }
    const QString path = m_queue[row].path;
    const quint64 generation =
        m_previewGeneration->load(std::memory_order_acquire);
    const auto token = m_previewGeneration;
    const auto steps = m_steps;
    const auto svc = services();
    auto* sources = m_ctx ? m_ctx->imageSources() : nullptr;
    const bool metadataCached = m_previewMetaPath == path;
    const auto cachedMetadata = m_previewMeta;

    m_previewBefore->setText(qtTrId("加载中…"));
    m_previewAfter->setText(qtTrId("加载中…"));
    auto* watcher = new QFutureWatcher<PreviewResult>(this);
    m_previewWatchers.push_back(watcher);
    connect(watcher, &QFutureWatcher<PreviewResult>::finished, this,
            [this, watcher] {
        const PreviewResult result = watcher->result();
        m_previewWatchers.removeAll(watcher);
        watcher->deleteLater();
        if (m_closeWhenIdle && !m_running && m_previewWatchers.isEmpty()) {
            QTimer::singleShot(0, this, &QWidget::close);
            return;
        }
        if (result.generation
                != m_previewGeneration->load(std::memory_order_acquire))
            return;
        if (result.before.isNull()) {
            m_previewBefore->setText(qtTrId("无预览"));
            m_previewAfter->setText(qtTrId("无预览"));
            return;
        }
        m_previewMetaPath = result.path;
        m_previewMeta = result.metadata;
        const QImage shownAfter = result.after.isNull() ? result.before : result.after;
        // QPixmap 只在 GUI 线程创建；按 label 当前尺寸适配，窗口缩放不裁切。
        m_previewBefore->setPixmap(QPixmap::fromImage(result.before).scaled(
            m_previewBefore->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m_previewAfter->setPixmap(QPixmap::fromImage(shownAfter).scaled(
            m_previewAfter->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    });

    watcher->setFuture(QtConcurrent::run(
        &m_previewPool,
        [sources, path, steps, svc, token, generation, metadataCached,
         cachedMetadata] {
            PreviewResult result;
            result.generation = generation;
            result.path = path;
            if (token->load(std::memory_order_acquire) != generation) return result;
            const auto generate = [&]() -> PreviewResult {
                janus::base::HeavyWorkPermit permit;
                if (token->load(std::memory_order_acquire) != generation)
                    return result;
                if (sources) {
                    if (auto stream = sources->open(path))
                        result.before = stream->readFrameScaled(0, QSize(160, 120));
                }
                if (result.before.isNull()
                    || token->load(std::memory_order_acquire) != generation)
                    return result;
                result.metadata = metadataCached
                    ? cachedMetadata : janus::core::readImageMetadata(path);
                QString caption;
                if (!result.metadata.cameraModel.isEmpty()) {
                    QStringList parts{result.metadata.cameraModel};
                    if (!result.metadata.focalLength.isEmpty())
                        parts << result.metadata.focalLength;
                    if (!result.metadata.fNumber.isEmpty())
                        parts << result.metadata.fNumber;
                    if (!result.metadata.exposureTime.isEmpty())
                        parts << result.metadata.exposureTime;
                    if (!result.metadata.isoSpeed.isEmpty())
                        parts << QStringLiteral("ISO ") + result.metadata.isoSpeed;
                    caption = parts.join(QStringLiteral(" · "));
                }
                result.after = batch_engine::applyPipeline(
                    result.before, steps, svc, result.metadata.orientation, caption);
                return result;
            };
            try {
                return generate();
            } catch (...) {
                result.before = QImage();
                result.after = QImage();
                return result;
            }
        }));
}

QWidget* BatchDialog::buildOutputColumn() {
    auto* col = new QWidget(this);
    auto* lay = new QVBoxLayout(col);
    lay->setContentsMargins(0, 0, 0, 0);

    lay->addWidget(sectionLabel(qtTrId("输出设置"), col));

    lay->addWidget(new QLabel(qtTrId("输出位置"), col));
    auto* dirRow = new QHBoxLayout;
    m_outDir = new QLineEdit(col);
    m_outDir->setObjectName(QStringLiteral("batchOutDir"));
    auto* browse = new QPushButton(qtTrId("浏览…"), col);
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(
            this, qtTrId("选择输出位置"), m_outDir->text());
        if (!dir.isEmpty()) m_outDir->setText(dir);
    });
    dirRow->addWidget(m_outDir, /*stretch=*/1);
    dirRow->addWidget(browse);
    lay->addLayout(dirRow);

    m_keepSubdirs = new QCheckBox(qtTrId("保留子目录结构"), col);
    m_keepSubdirs->setObjectName(QStringLiteral("batchKeepSubdirs"));
    m_keepSubdirs->setToolTip(qtTrId("镜像源文件夹层级"));
    lay->addWidget(m_keepSubdirs);

    lay->addWidget(new QLabel(qtTrId("命名规则"), col));
    m_nameTemplate = new QLineEdit(QStringLiteral("{name}_web"), col);
    m_nameTemplate->setObjectName(QStringLiteral("batchNameTemplate"));
    lay->addWidget(m_nameTemplate);
    auto* tokens = new QLabel(
        QStringLiteral("{name} {seq} {date} {wxh} {preset}"), col);
    tokens->setToolTip(qtTrId("可用命名令牌"));
    lay->addWidget(tokens);
    m_namePreview = new QLabel(col);
    m_namePreview->setObjectName(QStringLiteral("batchNamePreview"));
    lay->addWidget(m_namePreview);
    connect(m_nameTemplate, &QLineEdit::textChanged, this,
            [this]() { refreshNamePreview(); });

    lay->addWidget(new QLabel(qtTrId("导出格式"), col));
    auto* fmtRow = new QHBoxLayout;
    const struct { const char* id; QString title; QString sub; int q; } kFmts[] = {
        {"jpg",  QStringLiteral("JPG"),  qtTrId("通用 · 有损"), 86},
        {"png",  QStringLiteral("PNG"),  qtTrId("无损 · 透明"), 0},
        {"webp", QStringLiteral("WebP"), qtTrId("更小 · 现代"), 82},
        {"avif", QStringLiteral("AVIF"), qtTrId("最小 · 新"),   60},
    };
    for (const auto& f : kFmts) {
        auto* card = new QPushButton(f.title + QStringLiteral("\n") + f.sub, col);
        const QString id = QString::fromLatin1(f.id);
        const int q = f.q;
        card->setObjectName(QStringLiteral("batchFmt") + f.title);
        card->setCheckable(true);
        card->setAutoDefault(false);
        const bool writable = batch_engine::outputFormatWritable(id);
        card->setEnabled(writable);
        if (!writable)
            card->setToolTip(qtTrId("本机 Qt 无 %1 编码插件").arg(f.title));
        connect(card, &QPushButton::clicked, this, [this, id, q]() {
            m_fmt = id;
            const QStringList order{QStringLiteral("jpg"), QStringLiteral("png"),
                                    QStringLiteral("webp"), QStringLiteral("avif")};
            for (int k = 0; k < m_fmtCards.size(); ++k)
                m_fmtCards[k]->setChecked(order[k] == id);
            m_qualityRow->setVisible(q > 0);   // PNG 无损隐藏质量
            if (q > 0) m_quality->setValue(q);
            refreshNamePreview();
        });
        m_fmtCards.push_back(card);
        fmtRow->addWidget(card);
    }
    m_fmtCards[0]->setChecked(true);
    lay->addLayout(fmtRow);

    m_qualityRow = new QWidget(col);
    auto* qRow = new QHBoxLayout(m_qualityRow);
    qRow->setContentsMargins(0, 0, 0, 0);
    qRow->addWidget(new QLabel(qtTrId("质量"), m_qualityRow));
    m_quality = new QSlider(Qt::Horizontal, m_qualityRow);
    m_quality->setObjectName(QStringLiteral("batchQuality"));
    m_quality->setRange(10, 100);
    m_quality->setValue(86);
    auto* qVal = new QLabel(QStringLiteral("86"), m_qualityRow);
    connect(m_quality, &QSlider::valueChanged, qVal,
            [qVal](int v) { qVal->setText(QString::number(v)); });
    qRow->addWidget(m_quality, /*stretch=*/1);
    qRow->addWidget(qVal);
    lay->addWidget(m_qualityRow);

    lay->addWidget(new QLabel(qtTrId("同名冲突"), col));
    auto* conflictRow = new QHBoxLayout;
    const QStringList kConflicts{qtTrId("覆盖"), qtTrId("跳过"),
                                 qtTrId("自动改名")};
    for (int i = 0; i < kConflicts.size(); ++i) {
        auto* seg = new QPushButton(kConflicts[i], col);
        seg->setObjectName(QStringLiteral("batchConflict%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == m_conflict);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_conflict = i;
            for (int k = 0; k < m_conflictSeg.size(); ++k)
                m_conflictSeg[k]->setChecked(k == i);
        });
        m_conflictSeg.push_back(seg);
        conflictRow->addWidget(seg);
    }
    lay->addLayout(conflictRow);

    lay->addWidget(new QLabel(qtTrId("其他选项"), col));
    m_keepExif = new QCheckBox(qtTrId("保留 EXIF 元数据"), col);
    m_keepExif->setObjectName(QStringLiteral("batchKeepExif"));
    m_keepExif->setChecked(true);
    m_keepExif->setToolTip(qtTrId("仅 JPG 输出：回填拍摄参数白名单"));
    lay->addWidget(m_keepExif);
    m_stripGps = new QCheckBox(qtTrId("抹除 GPS 定位"), col);
    m_stripGps->setObjectName(QStringLiteral("batchStripGps"));
    m_stripGps->setChecked(true);
    m_stripGps->setEnabled(false);   // 白名单机制天然不含位置信息
    m_stripGps->setToolTip(
        qtTrId("分享前移除位置隐私 · 拍摄参数白名单天然不含 GPS，恒生效"));
    lay->addWidget(m_stripGps);
    m_toSrgb = new QCheckBox(qtTrId("转换至 sRGB"), col);
    m_toSrgb->setObjectName(QStringLiteral("batchToSrgb"));
    lay->addWidget(m_toSrgb);
    m_openWhenDone = new QCheckBox(qtTrId("完成后打开输出文件夹"), col);
    m_openWhenDone->setObjectName(QStringLiteral("batchOpenWhenDone"));
    m_openWhenDone->setChecked(true);
    lay->addWidget(m_openWhenDone);
    lay->addStretch(1);
    return col;
}

QWidget* BatchDialog::buildFooter() {
    auto* bar = new QWidget(this);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);

    m_statusDot = new QLabel(QStringLiteral("●"), bar);
    m_statusText = new QLabel(bar);
    m_statusText->setObjectName(QStringLiteral("batchStatusText"));
    m_progress = new QProgressBar(bar);
    m_progress->setObjectName(QStringLiteral("batchProgress"));
    m_progress->setTextVisible(false);
    m_progress->setMaximumHeight(fontMetrics().height() / 2);
    m_etaText = new QLabel(bar);
    m_etaText->setObjectName(QStringLiteral("batchEta"));

    m_cancelBtn = new QPushButton(qtTrId("取消"), bar);
    m_cancelBtn->setObjectName(QStringLiteral("batchCancel"));
    m_cancelBtn->setAutoDefault(false);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() {
        if (m_running) cancelRun();
        else reject();
    });

    m_startBtn = new QPushButton(bar);
    m_startBtn->setObjectName(QStringLiteral("batchStart"));
    m_startBtn->setDefault(true);
    connect(m_startBtn, &QPushButton::clicked, this,
            [this]() { startProcessing(); });

    lay->addWidget(m_statusDot);
    lay->addWidget(m_statusText);
    lay->addWidget(m_progress, /*stretch=*/1);
    lay->addWidget(m_etaText);
    lay->addWidget(m_cancelBtn);
    lay->addWidget(m_startBtn);
    return bar;
}

void BatchDialog::addFiles(const QStringList& paths) {
    if (m_running) return;   // 运行中追加会破坏批次边界/进度语义
    for (const QString& path : paths) {
        QueueItem item;
        item.path = path;
        item.bytes = QFileInfo(path).size();
        m_queue.push_back(item);
        auto* row = new QTreeWidgetItem(m_queueList);
        const QFileInfo fi(path);
        row->setText(0, fi.fileName());
        row->setToolTip(0, path);
        row->setText(1, qtTrId("等待"));
    }
    refreshQueueFoot();
    refreshFooterIdle();
    schedulePreview();   // 片9:队列变化重算效果预览
}

void BatchDialog::setOutputDir(const QString& dir) { m_outDir->setText(dir); }
int  BatchDialog::queueCount() const { return int(m_queue.size()); }

void BatchDialog::refreshQueueFoot() {
    m_queueCountBadge->setText(QString::number(m_queue.size()));
    qint64 total = 0;
    for (const QueueItem& q : m_queue) total += q.bytes;
    m_queueFoot->setText(qtTrId("共 %1 张 · 约 %2")
                             .arg(m_queue.size()).arg(humanSize(total)));
}

void BatchDialog::refreshQueueRow(int index) {
    QTreeWidgetItem* row = m_queueList->topLevelItem(index);
    if (!row || index >= m_queue.size()) return;
    const QueueItem& q = m_queue[index];
    switch (q.state) {
    case ItemState::Wait: row->setText(1, qtTrId("等待")); break;
    case ItemState::Run:  row->setText(1, qtTrId("处理中")); break;
    case ItemState::Done: row->setText(1, qtTrId("完成")); break;
    case ItemState::Err:  row->setText(1, qtTrId("失败")); break;
    case ItemState::Skip: row->setText(1, qtTrId("跳过")); break;
    case ItemState::Cancelled: row->setText(1, qtTrId("已取消")); break;
    }
    if (!q.detail.isEmpty()) row->setToolTip(1, q.detail);
}

void BatchDialog::refreshPipelineList() {
    m_pipeList->clear();
    for (int i = 0; i < m_steps.size(); ++i) {
        const Step& s = m_steps[i];
        auto* item = new QListWidgetItem(
            qtTrId("%1%2 · 步骤 %3%5%4")
                .arg(s.enabled ? QString() : qtTrId("〔停用〕"))
                .arg(batch_engine::stepTitle(s.type))
                .arg(i + 1)
                .arg(batch_engine::stepSummary(s))
                .arg(QLatin1Char('\n')));
        if (!s.enabled) item->setForeground(Qt::gray);
        m_pipeList->addItem(item);
    }
    m_pipeBadge->setText(qtTrId("%1 步").arg(m_steps.size()));
    refreshFooterIdle();
    schedulePreview();   // 片9:步骤增删改/排序/启停重算效果预览
}

void BatchDialog::schedulePreview() {
    if (m_closeWhenIdle) return;
    if (m_previewGeneration)
        m_previewGeneration->fetch_add(1, std::memory_order_acq_rel);
    if (m_previewTimer) m_previewTimer->start();   // 重启即 debounce
}

void BatchDialog::refreshNamePreview() {
    const QString base = m_queue.isEmpty()
        ? QStringLiteral("harbour_sunrise_07")
        : QFileInfo(m_queue.first().path).completeBaseName();
    const QString name = batch_engine::renderName(
        m_nameTemplate->text(), base, 1, QDate::currentDate(),
        QSize(2048, 1365), QStringLiteral("web"));
    m_namePreview->setText(QStringLiteral("%1 → %2.%3")
                               .arg(base, name, m_fmt));
}

void BatchDialog::refreshFooterIdle() {
    if (m_running) return;
    m_statusDot->setStyleSheet(QStringLiteral("color:#36b37e;"));
    m_statusText->setText(
        qtTrId("就绪 · %1 张待处理").arg(m_queue.size()));
    m_startBtn->setText(
        m_okCount + m_failCount + m_skipCount > 0
            ? qtTrId("重新开始")
            : qtTrId("开始处理 %1 张").arg(m_queue.size()));
    m_progress->setRange(0, std::max(1, int(m_queue.size())));
    m_progress->setValue(0);
    m_etaText->clear();
}

void BatchDialog::addStep(StepType type) {
    if (m_running) return;
    Step s;
    s.type = type;
    if (type == StepType::ColorPreset) s.presetName = qtTrId("暖色");
    if (type == StepType::Filter) {
        s.presetName = qtTrId("黑白");
        s.strength = 0.7;
    }
    // 抠图默认产出透明像素；自动切到 PNG，避免 JPEG 静默丢失 alpha。
    if (type == StepType::RemoveBackground) {
        m_fmt = QStringLiteral("png");
        for (int i = 0; i < m_fmtCards.size(); ++i)
            m_fmtCards[i]->setChecked(i == 1);
        if (m_qualityRow) m_qualityRow->setVisible(false);
        refreshNamePreview();
    }
    m_steps.push_back(s);
    refreshPipelineList();
}

batch_engine::OutputSpec BatchDialog::outputSpec() const {
    batch_engine::OutputSpec spec;
    spec.dir = m_outDir->text();
    spec.nameTemplate = m_nameTemplate->text();
    spec.format = m_fmt;
    spec.quality = m_quality->value();
    spec.conflict = m_conflict == 0 ? batch_engine::Conflict::Overwrite
                  : m_conflict == 1 ? batch_engine::Conflict::Skip
                                    : batch_engine::Conflict::AutoRename;
    spec.keepExif = m_keepExif->isChecked();
    spec.toSrgb = m_toSrgb->isChecked();
    spec.openWhenDone = m_openWhenDone->isChecked();
    return spec;
}

batch_engine::Services BatchDialog::services() const {
    batch_engine::Services svc;
    if (m_ctx && m_ctx->services()) {
        auto* locator = m_ctx->services();
        svc.resize    = locator->get<janus::plugin::IResizeService>();
        svc.filter    = locator->get<janus::plugin::IFilterService>();
        svc.watermark = locator->get<janus::plugin::IWatermarkService>();
        svc.frame     = locator->get<janus::plugin::IFrameService>();
        svc.enhance   = locator->get<janus::plugin::IAutoEnhanceService>();
        svc.matting   = locator->get<janus::plugin::IMattingService>();
    }
    return svc;
}

void BatchDialog::startProcessing() {
    if (m_running || m_queue.isEmpty()) return;

    bool hasTransparentMatting = false;
    for (const Step& step : std::as_const(m_steps)) {
        if (step.enabled && step.type == StepType::RemoveBackground) {
            hasTransparentMatting = true;
            break;
        }
    }

    // A user can select JPG again after adding the matting step. Do not silently
    // flatten its transparent output: switch back to the universally available
    // lossless alpha format immediately before freezing the run specification.
    if (hasTransparentMatting && m_fmt == QStringLiteral("jpg")) {
        m_fmt = QStringLiteral("png");
        for (int i = 0; i < m_fmtCards.size(); ++i)
            m_fmtCards[i]->setChecked(i == 1);
        if (m_qualityRow) m_qualityRow->setVisible(false);
        refreshNamePreview();
    }

    const batch_engine::Services runServices = services();
    if (hasTransparentMatting && !runServices.matting) {
        m_statusText->setText(
            qtTrId("抠图服务不可用 · 请确认背景移除插件已启用"));
        return;
    }

    const QString outDir = m_outDir->text();
    if (outDir.isEmpty() || !QDir().mkpath(outDir)) {
        m_statusText->setText(qtTrId("输出位置无效 · 请先选择输出文件夹"));
        return;
    }
    m_running = true;
    m_cancelRequested = false;
    m_closeWhenIdle = false;
    m_cursor = 0;
    m_okCount = m_skipCount = m_failCount = 0;
    m_seq = 0;
    m_runSteps = m_steps;
    m_runServices = runServices;
    m_runSpec = outputSpec();
    m_runKeepSubdirs = m_keepSubdirs->isChecked();
    m_runSources = m_ctx ? m_ctx->imageSources() : nullptr;
    m_runCommonRoot.clear();
    if (m_runKeepSubdirs) {
        QVector<QString> dirs;
        dirs.reserve(m_queue.size());
        for (const QueueItem& q : m_queue)
            dirs.push_back(QFileInfo(q.path).absolutePath());
        m_runCommonRoot = commonRootOf(dirs);
    }
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    for (QueueItem& q : m_queue) { q.state = ItemState::Wait; q.detail.clear(); }
    for (int i = 0; i < m_queue.size(); ++i) refreshQueueRow(i);
    m_elapsed.start();
    m_startBtn->setText(qtTrId("处理中…"));
    m_startBtn->setEnabled(false);
    m_cancelBtn->setText(qtTrId("取消"));
    m_cancelBtn->setEnabled(true);
    m_statusDot->setStyleSheet(QStringLiteral("color:#d6499b;"));
    // 立即反映运行态：重跑时不能让上一轮的"完成…"残留到首张开始前。
    m_statusText->setText(qtTrId("正在处理（0 / %1）").arg(m_queue.size()));
    m_progress->setRange(0, int(m_queue.size()));
    QTimer::singleShot(0, this, [this]() { processNext(); });
}

void BatchDialog::processNext() {
    if (m_cancelRequested || m_cursor >= m_queue.size()) {
        finishRun();
        return;
    }
    const int index = m_cursor++;
    QueueItem& item = m_queue[index];
    item.state = ItemState::Run;
    refreshQueueRow(index);
    m_statusText->setText(qtTrId("正在处理 %1（%2 / %3）")
                              .arg(QFileInfo(item.path).fileName())
                              .arg(index + 1)
                              .arg(m_queue.size()));

    const QString path = item.path;
    const int seq = ++m_seq;
    const auto steps = m_runSteps;
    const auto svc = m_runServices;
    auto spec = m_runSpec;
    const QString commonRoot = m_runCommonRoot;
    const bool keepSubdirs = m_runKeepSubdirs;
    auto* sources = m_runSources;
    const auto cancelled = m_cancelFlag;

    m_workWatcher->setFuture(QtConcurrent::run(
        &m_workerPool,
        [index, path, seq, steps, svc, spec, commonRoot, keepSubdirs,
         sources, cancelled]() mutable -> WorkResult {
            const auto wasCancelled = [&] {
                return cancelled && cancelled->load(std::memory_order_acquire);
            };
            if (wasCancelled())
                return {index, WorkState::Cancelled, qtTrId("任务已取消")};

            const auto process = [&]() -> WorkResult {
                // 解码、整图滤镜与编码共享进程级重任务预算。底层 codec/服务若也
                // 获取 permit，会由 HeavyWorkPermit 的同线程重入语义安全复用。
                janus::base::HeavyWorkPermit permit;
                if (wasCancelled())
                    return {index, WorkState::Cancelled, qtTrId("任务已取消")};

                // 只经受护栏约束的 ImageSourceRegistry 解码，不做原生加载回退。
                QImage src;
                if (sources) {
                    if (auto stream = sources->open(path)) src = stream->readFrame(0);
                }
                if (wasCancelled())
                    return {index, WorkState::Cancelled, qtTrId("任务已取消")};
                if (src.isNull())
                    return {index, WorkState::Err, qtTrId("无法解码")};

                const auto meta = janus::core::readImageMetadata(path);
                QString caption;
                if (!meta.cameraModel.isEmpty()) {
                    QStringList parts{meta.cameraModel};
                    if (!meta.focalLength.isEmpty())  parts << meta.focalLength;
                    if (!meta.fNumber.isEmpty())      parts << meta.fNumber;
                    if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
                    if (!meta.isoSpeed.isEmpty())
                        parts << QStringLiteral("ISO ") + meta.isoSpeed;
                    caption = parts.join(QStringLiteral(" · "));
                }
                const QImage out = batch_engine::applyPipeline(
                    src, steps, svc, meta.orientation, caption, cancelled.get());
                if (wasCancelled())
                    return {index, WorkState::Cancelled, qtTrId("任务已取消")};
                if (out.isNull())
                    return {index, WorkState::Err, qtTrId("流水线失败")};

                if (keepSubdirs && !commonRoot.isEmpty()) {
                    const QString rel = QDir(commonRoot).relativeFilePath(
                        QFileInfo(path).absolutePath());
                    if (!rel.isEmpty() && rel != QStringLiteral(".")) {
                        spec.dir = QDir(spec.dir).absoluteFilePath(rel);
                        if (!QDir().mkpath(spec.dir))
                            return {index, WorkState::Err,
                                    qtTrId("无法创建输出子目录")};
                    }
                }
                bool skipped = false;
                QString note;
                const QString written = batch_engine::writeOutput(
                    out, path, spec, seq, QString(), &skipped, &note);
                if (!written.isEmpty())
                    return {index, WorkState::Done,
                            note.isEmpty() ? written
                                           : written + QStringLiteral(" · ") + note};
                if (skipped)
                    return {index, WorkState::Skip,
                            note.isEmpty() ? qtTrId("同名冲突 · 跳过") : note};
                return {index, WorkState::Err,
                        note.isEmpty() ? qtTrId("写盘失败") : note};
            };
            try {
                return process();
            } catch (...) {
                // 插件服务接口不承诺 noexcept；异常只能收敛成单项失败，不能
                // 由 QFuture::result() 穿回 GUI 事件循环。
                return {index, WorkState::Err, qtTrId("处理异常")};
            }
        }));
}

void BatchDialog::consumeResult(const WorkResult& result) {
    if (!m_running || result.index < 0 || result.index >= m_queue.size()) return;
    QueueItem& item = m_queue[result.index];
    item.detail = result.detail;
    switch (result.state) {
    case WorkState::Done:      item.state = ItemState::Done; ++m_okCount; break;
    case WorkState::Err:       item.state = ItemState::Err; ++m_failCount; break;
    case WorkState::Skip:      item.state = ItemState::Skip; ++m_skipCount; break;
    case WorkState::Cancelled: item.state = ItemState::Cancelled; break;
    }
    refreshQueueRow(result.index);
    m_progress->setValue(result.index + 1);
    // ETA：按已处理平均耗时外推剩余。
    const int done = result.index + 1;
    const int remain = int(m_queue.size()) - done;
    if (remain > 0 && m_elapsed.elapsed() > 0) {
        const qint64 eta = m_elapsed.elapsed() / done * remain;
        m_etaText->setText(qtTrId("剩余 ~%1s · %2%")
                               .arg((eta + 999) / 1000)
                               .arg(done * 100 / int(m_queue.size())));
    }
    QTimer::singleShot(0, this, [this]() { processNext(); });
}

void BatchDialog::finishRun() {
    if (m_cancelRequested) {
        for (int i = 0; i < m_queue.size(); ++i) {
            QueueItem& item = m_queue[i];
            if (item.state != ItemState::Wait && item.state != ItemState::Run) continue;
            item.state = ItemState::Cancelled;
            item.detail = qtTrId("未处理（任务已取消）");
            refreshQueueRow(i);
        }
    }
    m_running = false;
    m_startBtn->setEnabled(true);
    m_startBtn->setText(qtTrId("重新开始"));
    m_cancelBtn->setText(qtTrId("关闭"));
    m_cancelBtn->setEnabled(true);
    const double secs = double(m_elapsed.elapsed()) / 1000.0;
    if (m_cancelRequested) {
        m_statusDot->setStyleSheet(QStringLiteral("color:#f2a93b;"));
        m_statusText->setText(
            qtTrId("已取消 · %1 成功 · %2 跳过 · %3 失败")
                .arg(m_okCount).arg(m_skipCount).arg(m_failCount));
    } else {
        m_statusDot->setStyleSheet(QStringLiteral("color:#36b37e;"));
        m_statusText->setText(
            qtTrId("完成 · %1 成功 · %2 跳过 · %3 失败")
                .arg(m_okCount).arg(m_skipCount).arg(m_failCount));
        if (m_runSpec.openWhenDone && m_okCount > 0)
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_runSpec.dir));
    }
    m_etaText->setText(qtTrId("用时 %1s").arg(secs, 0, 'f', 1));
    if (m_closeWhenIdle) QTimer::singleShot(0, this, &QWidget::close);
}

void BatchDialog::cancelRun() {
    if (!m_running || m_cancelRequested) return;
    m_cancelRequested = true;
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    m_cancelBtn->setEnabled(false);
    m_statusText->setText(qtTrId("正在取消…"));
}

void BatchDialog::closeEvent(QCloseEvent* event) {
    if (m_running || !m_previewWatchers.isEmpty()) {
        m_closeWhenIdle = true;
        if (m_running) cancelRun();
        if (m_previewGeneration)
            m_previewGeneration->fetch_add(1, std::memory_order_acq_rel);
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}
