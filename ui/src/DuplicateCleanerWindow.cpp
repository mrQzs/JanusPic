#include "DuplicateCleanerWindow.h"

#include "ConfirmDialog.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageAttributes.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/ThemeTypes.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {
namespace {

constexpr int kRolePath = Qt::UserRole + 1;
constexpr int kRoleSize = Qt::UserRole + 2;
constexpr int kMaxPreviewThumbs = 400;

QString formatBytes(qint64 bytes) {
    janus::base::BinarySizeFormatOptions opts;
    opts.kbDecimals = 1;
    opts.mbDecimals = 2;
    opts.gbDecimals = 2;
    return janus::base::formatBinaryDataSize(bytes, opts);
}

QString normalizeKey(const QString& path) {
    return janus::core::normalizePathKey(path);
}

}  // namespace

DuplicateCleanerWindow::DuplicateCleanerWindow(janus::core::ICoreContext* ctx,
                                               const QString& initialDir,
                                               QWidget* parent)
    : QWidget(parent, Qt::Window), m_ctx(ctx) {
    setObjectName(QStringLiteral("duplicateCleanerWindow"));
    setWindowTitle(qtTrId("重复与相似图片清理"));
    resize(920, 620);
    setMinimumSize(700, 460);

    auto* root = new QVBoxLayout(this);
    const auto chrome = UiShellRegistry::windowChromeBridge();
    const bool nativeTrafficLights = chrome && chrome->usesCustomFramelessChrome()
        && chrome->usesNativeTrafficLights()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0;
    root->setContentsMargins(16, nativeTrafficLights ? 36 : 14, 16, 14);
    root->setSpacing(10);

    // Row 1: Directory selector + recursive toggle
    auto* dirRow = new QHBoxLayout;
    dirRow->setSpacing(8);
    m_dirEdit = new QLineEdit(this);
    m_dirEdit->setObjectName(QStringLiteral("dupDirEdit"));
    m_dirEdit->setAccessibleName(qtTrId("扫描文件夹路径"));
    m_dirEdit->setPlaceholderText(qtTrId("选择要扫描的图片文件夹…"));
    if (!initialDir.isEmpty()) m_dirEdit->setText(QDir::toNativeSeparators(initialDir));

    m_browseBtn = new QPushButton(qtTrId("浏览…"), this);
    m_browseBtn->setObjectName(QStringLiteral("dupBrowseBtn"));
    m_browseBtn->setAccessibleName(qtTrId("浏览扫描文件夹"));

    m_recursiveCheck = new QCheckBox(qtTrId("包含子文件夹"), this);
    m_recursiveCheck->setObjectName(QStringLiteral("dupRecursiveCheck"));
    m_recursiveCheck->setAccessibleName(qtTrId("包含子文件夹"));
    m_recursiveCheck->setChecked(true);

    dirRow->addWidget(m_dirEdit, 1);
    dirRow->addWidget(m_browseBtn);
    dirRow->addWidget(m_recursiveCheck);
    root->addLayout(dirRow);

    // Row 2: Match mode + keep policy + scan button
    auto* optRow = new QHBoxLayout;
    optRow->setSpacing(8);

    m_modeCombo = new QComboBox(this);
    m_modeCombo->setObjectName(QStringLiteral("dupModeCombo"));
    m_modeCombo->setAccessibleName(qtTrId("匹配模式"));
    m_modeCombo->addItem(qtTrId("仅完全相同"), -1);
    m_modeCombo->addItem(qtTrId("高度相似"), 4);
    m_modeCombo->addItem(qtTrId("相似（推荐）"), 6);
    m_modeCombo->addItem(qtTrId("宽松相似"), 10);
    m_modeCombo->setCurrentIndex(2);

    m_policyCombo = new QComboBox(this);
    m_policyCombo->setObjectName(QStringLiteral("dupPolicyCombo"));
    m_policyCombo->setAccessibleName(qtTrId("保留策略"));
    m_policyCombo->addItem(qtTrId("保留最高分辨率"), int(janus::core::DuplicateKeepPolicy::HighestResolution));
    m_policyCombo->addItem(qtTrId("保留最大文件"), int(janus::core::DuplicateKeepPolicy::LargestFile));
    m_policyCombo->addItem(qtTrId("保留最早修改"), int(janus::core::DuplicateKeepPolicy::OldestModified));
    m_policyCombo->addItem(qtTrId("保留最新修改"), int(janus::core::DuplicateKeepPolicy::NewestModified));
    m_policyCombo->addItem(qtTrId("保留最短路径"), int(janus::core::DuplicateKeepPolicy::ShortestPath));

    m_scanBtn = new QPushButton(qtTrId("开始扫描"), this);
    m_scanBtn->setObjectName(QStringLiteral("dupScanBtn"));
    m_scanBtn->setAccessibleName(qtTrId("开始或停止扫描"));
    m_scanBtn->setDefault(true);

    optRow->addWidget(m_modeCombo);
    optRow->addWidget(m_policyCombo);
    optRow->addStretch(1);
    optRow->addWidget(m_scanBtn);
    root->addLayout(optRow);

    // Progress bar (shown only while scanning)
    m_progress = new QProgressBar(this);
    m_progress->setObjectName(QStringLiteral("dupProgress"));
    m_progress->setAccessibleName(qtTrId("扫描进度"));
    m_progress->setTextVisible(true);
    m_progress->setFixedHeight(18);
    m_progress->hide();
    root->addWidget(m_progress);

    // Result tree
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("dupResultTree"));
    m_tree->setAccessibleName(qtTrId("重复与相似图片分组列表"));
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({
        qtTrId("文件"),
        qtTrId("状态"),
        qtTrId("分辨率"),
        qtTrId("大小"),
        qtTrId("修改时间"),
        qtTrId("位置"),
    });
    m_tree->setIconSize(QSize(44, 44));
    m_tree->setRootIsDecorated(true);
    m_tree->setAlternatingRowColors(true);
    m_tree->setUniformRowHeights(false);
    m_tree->header()->setStretchLastSection(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_tree->setColumnWidth(0, 260);
    m_tree->setColumnWidth(1, 92);
    m_tree->setColumnWidth(2, 100);
    m_tree->setColumnWidth(3, 86);
    m_tree->setColumnWidth(4, 134);
    root->addWidget(m_tree, 1);

    // Footer bar
    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    m_summaryLabel = new QLabel(qtTrId("选择文件夹并开始扫描"), this);
    m_summaryLabel->setObjectName(QStringLiteral("dupSummaryLabel"));

    m_reapplyBtn = new QPushButton(qtTrId("按策略重置勾选"), this);
    m_reapplyBtn->setObjectName(QStringLiteral("dupReapplyBtn"));
    m_reapplyBtn->setAccessibleName(qtTrId("按保留策略重置勾选"));
    m_reapplyBtn->setEnabled(false);

    m_trashBtn = new QPushButton(qtTrId("移入回收站…"), this);
    m_trashBtn->setObjectName(QStringLiteral("dupTrashBtn"));
    m_trashBtn->setAccessibleName(qtTrId("将选中重复图片移入回收站"));
    m_trashBtn->setEnabled(false);

    footer->addWidget(m_summaryLabel, 1);
    footer->addWidget(m_reapplyBtn);
    footer->addWidget(m_trashBtn);
    root->addLayout(footer);

    connect(m_browseBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, qtTrId("选择扫描文件夹"), directory());
        if (!dir.isEmpty()) setDirectory(dir);
    });
    connect(m_scanBtn, &QPushButton::clicked, this, [this] {
        if (m_scanning) cancelScan();
        else startScan();
    });
    connect(m_policyCombo, &QComboBox::currentIndexChanged, this, [this] { onPolicyChanged(); });
    connect(m_reapplyBtn, &QPushButton::clicked, this, [this] { reapplyRecommendedSelection(); });
    connect(m_trashBtn, &QPushButton::clicked, this, [this] { onTrashSelected(); });
    connect(m_tree, &QTreeWidget::itemChanged, this, &DuplicateCleanerWindow::onTreeItemChanged);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item || !item->parent()) return;
        const QString p = item->data(0, kRolePath).toString();
        if (!p.isEmpty()) emit openImageRequested(p);
    });

    applyTheme();
}

DuplicateCleanerWindow::~DuplicateCleanerWindow() {
    cancelScan();
    joinWorker();
    if (m_tree) m_tree->disconnect(this);
    if (m_policyCombo) m_policyCombo->disconnect(this);
}

void DuplicateCleanerWindow::setDirectory(const QString& dir) {
    m_dirEdit->setText(QDir::toNativeSeparators(dir));
}

QString DuplicateCleanerWindow::directory() const {
    return QDir::fromNativeSeparators(m_dirEdit->text().trimmed());
}

void DuplicateCleanerWindow::setTrashHandlerForTest(std::function<bool(const QString&)> fn) {
    m_trashHandler = std::move(fn);
}

void DuplicateCleanerWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        if (const WId wid = winId()) {
            chrome->applyFramelessChrome(
                platform::makeNativeWindowHandle(wid),
                themeModeOf(this) == janus::plugin::ThemeMode::Dark);
        }
    }
}

void DuplicateCleanerWindow::closeEvent(QCloseEvent* event) {
    cancelScan();
    joinWorker();
    QWidget::closeEvent(event);
}

void DuplicateCleanerWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        applyTheme();
    }
}

void DuplicateCleanerWindow::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto mode = themeModeOf(this);
    const QColor bg = janus::uikit::tokenColor(janus::plugin::ThemeToken::Surface, mode);
    const QColor surface = janus::uikit::tokenColor(janus::plugin::ThemeToken::SurfaceRaised, mode);
    const QColor text = janus::uikit::tokenColor(janus::plugin::ThemeToken::Text, mode);
    const QColor muted = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted, mode);
    const QColor border = janus::uikit::tokenColor(janus::plugin::ThemeToken::Hairline, mode);
    const QColor accent = janus::uikit::tokenColor(janus::plugin::ThemeToken::AccentCyan, mode);
    const QColor onAccent = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextOnAccent, mode);
    const QColor danger = janus::uikit::tokenColor(janus::plugin::ThemeToken::Danger, mode);

    const QString qss = QStringLiteral(
        "QWidget#duplicateCleanerWindow { background:%1; color:%3; }"
        "QTreeWidget#dupResultTree { background:%2; color:%3; border:1px solid %5; border-radius:6px; }"
        "QLabel#dupSummaryLabel { color:%4; }"
        "QPushButton#dupScanBtn { background:%6; color:%8; border:none; border-radius:5px; padding:6px 14px; font-weight:600; }"
        "QPushButton#dupTrashBtn { border:1px solid %7; color:%7; background:transparent; border-radius:5px; padding:6px 12px; font-weight:600; }"
        "QPushButton#dupTrashBtn:disabled { border-color:%5; color:%4; }"
    ).arg(bg.name(), surface.name(), text.name(), muted.name(), border.name(),
          accent.name(), danger.name(), onAccent.name());
    if (styleSheet() != qss) setStyleSheet(qss);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        if (const WId wid = internalWinId()) {
            chrome->applyFramelessChrome(
                platform::makeNativeWindowHandle(wid),
                mode == janus::plugin::ThemeMode::Dark);
        }
    }
    m_applyingTheme = false;
}

void DuplicateCleanerWindow::joinWorker() {
    if (m_worker.joinable()) m_worker.join();
}

janus::core::DuplicateKeepPolicy DuplicateCleanerWindow::selectedPolicy() const {
    return static_cast<janus::core::DuplicateKeepPolicy>(m_policyCombo->currentData().toInt());
}

void DuplicateCleanerWindow::startScan() {
    const QString dir = directory();
    if (dir.isEmpty()) {
        refreshSummary(qtTrId("请先选择一个文件夹"));
        return;
    }

    cancelScan();
    joinWorker();

    janus::core::DuplicateScanOptions opts;
    opts.rootDir = dir;
    opts.recursive = m_recursiveCheck->isChecked();
    const int modeVal = m_modeCombo->currentData().toInt();
    opts.includeSimilar = (modeVal >= 0);
    opts.maxHammingDistance = std::max(0, modeVal);
    opts.keepPolicy = selectedPolicy();

    m_scanning = true;
    const quint64 gen = ++m_generation;
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;

    m_groups.clear();
    m_thumbs.clear();
    m_updatingTree = true;
    m_tree->clear();
    m_updatingTree = false;

    m_scanBtn->setText(qtTrId("停止"));
    m_dirEdit->setEnabled(false);
    m_browseBtn->setEnabled(false);
    m_recursiveCheck->setEnabled(false);
    m_modeCombo->setEnabled(false);
    m_reapplyBtn->setEnabled(false);
    m_trashBtn->setEnabled(false);
    m_progress->setRange(0, 0);
    m_progress->setFormat(qtTrId("正在扫描…"));
    m_progress->show();
    refreshSummary(qtTrId("正在扫描图片…"));

    auto* sources = m_ctx ? m_ctx->imageSources() : nullptr;
    // Worker is always joined before ~QObject() runs, so rawSelf remains valid for invokeMethod.
    DuplicateCleanerWindow* rawSelf = this;

    m_worker = std::thread([rawSelf, gen, opts, sources, cancel]() {
        auto progressCb = [rawSelf, gen](const janus::core::DuplicateScanProgress& p) {
            QMetaObject::invokeMethod(
                rawSelf,
                [rawSelf, gen, p]() {
                    if (rawSelf->m_generation != gen || !rawSelf->m_scanning) return;
                    if (p.total > 0) {
                        rawSelf->m_progress->setRange(0, p.total);
                        rawSelf->m_progress->setValue(p.scanned);
                        rawSelf->m_progress->setFormat(
                            qtTrId("已扫描 %1 / %2").arg(p.scanned).arg(p.total));
                    }
                },
                Qt::QueuedConnection);
        };

        auto res = janus::core::scanDuplicates(opts, sources, cancel.get(), progressCb);

        QHash<QString, QImage> thumbs;
        if (res.ok && !res.canceled && sources) {
            int decoded = 0;
            for (const auto& g : res.groups) {
                for (const auto& e : g.entries) {
                    if (cancel->load(std::memory_order_relaxed) || decoded >= kMaxPreviewThumbs)
                        break;
                    if (thumbs.contains(e.path)) continue;
                    if (auto stream = sources->open(e.path)) {
                        QImage img = stream->readFrameScaled(0, QSize(44, 44));
                        if (!img.isNull()) {
                            thumbs.insert(e.path, img);
                            ++decoded;
                        }
                    }
                }
                if (cancel->load(std::memory_order_relaxed) || decoded >= kMaxPreviewThumbs) break;
            }
        }

        QMetaObject::invokeMethod(
            rawSelf,
            [rawSelf, gen, res = std::move(res), thumbs = std::move(thumbs)]() mutable {
                rawSelf->onScanDelivered(gen, std::move(res), std::move(thumbs));
            },
            Qt::QueuedConnection);
    });
}

void DuplicateCleanerWindow::cancelScan() {
    if (m_cancel) m_cancel->store(true, std::memory_order_relaxed);
    if (m_scanning) {
        m_scanning = false;
        m_scanBtn->setText(qtTrId("开始扫描"));
        m_dirEdit->setEnabled(true);
        m_browseBtn->setEnabled(true);
        m_recursiveCheck->setEnabled(true);
        m_modeCombo->setEnabled(true);
        m_progress->hide();
        refreshSummary(qtTrId("已取消扫描"));
    }
}

void DuplicateCleanerWindow::onScanDelivered(quint64 gen,
                                             janus::core::DuplicateScanResult result,
                                             QHash<QString, QImage> thumbs) {
    if (gen != m_generation) return;
    joinWorker();
    m_scanning = false;
    m_scanBtn->setText(qtTrId("开始扫描"));
    m_dirEdit->setEnabled(true);
    m_browseBtn->setEnabled(true);
    m_recursiveCheck->setEnabled(true);
    m_modeCombo->setEnabled(true);
    m_progress->hide();

    if (result.canceled) {
        refreshSummary(qtTrId("已取消扫描"));
        emit scanFinished(0, 0);
        return;
    }
    if (!result.ok) {
        refreshSummary(result.error.isEmpty() ? qtTrId("扫描失败") : result.error);
        emit scanFinished(0, 0);
        return;
    }

    m_lastScannedFiles = result.totalFilesDiscovered;
    m_lastUnreadableFiles = result.unreadableFiles;
    m_groups = std::move(result.groups);
    m_thumbs = std::move(thumbs);
    rebuildTree();
    emit scanFinished(int(m_groups.size()), result.totalReclaimableBytes());
}

void DuplicateCleanerWindow::rebuildTree() {
    m_updatingTree = true;
    m_tree->clear();

    const QString rootClean = QDir::cleanPath(directory());
    for (int gi = 0; gi < m_groups.size(); ++gi) {
        const auto& g = m_groups[gi];
        const QString kindTag = (g.kind == janus::core::DuplicateMatchKind::Exact)
                                    ? qtTrId("完全相同")
                                    : qtTrId("相似");
        auto* grpItem = new QTreeWidgetItem(m_tree);
        grpItem->setFlags(Qt::ItemIsEnabled);
        grpItem->setFirstColumnSpanned(true);
        grpItem->setText(0, qtTrId("第 %1 组 · %2 · %3 张 · 可释放 %4")
                                .arg(gi + 1)
                                .arg(kindTag)
                                .arg(g.entries.size())
                                .arg(formatBytes(g.reclaimableBytes())));
        QFont f = grpItem->font(0);
        f.setBold(true);
        grpItem->setFont(0, f);

        for (int ei = 0; ei < g.entries.size(); ++ei) {
            const auto& e = g.entries[ei];
            const QFileInfo fi(e.path);
            auto* row = new QTreeWidgetItem(grpItem);
            row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            row->setCheckState(0, e.recommendedKeep ? Qt::Unchecked : Qt::Checked);
            row->setData(0, kRolePath, e.path);
            row->setData(0, kRoleSize, e.fileSize);
            row->setText(0, fi.fileName());
            row->setToolTip(0, QDir::toNativeSeparators(e.path));

            const auto thumbIt = m_thumbs.constFind(e.path);
            if (thumbIt != m_thumbs.constEnd() && !thumbIt->isNull()) {
                row->setIcon(0, QIcon(QPixmap::fromImage(*thumbIt)));
            }

            row->setText(1, e.recommendedKeep ? qtTrId("保留") : qtTrId("待清理"));
            row->setText(2, e.resolution.isValid()
                                ? QStringLiteral("%1×%2").arg(e.resolution.width()).arg(e.resolution.height())
                                : QStringLiteral("—"));
            row->setText(3, formatBytes(e.fileSize));
            row->setText(4, e.modifiedMs > 0
                                ? QDateTime::fromMSecsSinceEpoch(e.modifiedMs)
                                      .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                                : QStringLiteral("—"));
            QString relDir = fi.absolutePath();
            if (!rootClean.isEmpty() && relDir.startsWith(rootClean, Qt::CaseInsensitive)) {
                relDir = relDir.mid(rootClean.size());
                if (relDir.startsWith(QLatin1Char('/'))) relDir.remove(0, 1);
                if (relDir.isEmpty()) relDir = QStringLiteral(".");
            }
            row->setText(5, QDir::toNativeSeparators(relDir));
        }
        grpItem->setExpanded(true);
    }

    m_updatingTree = false;
    m_reapplyBtn->setEnabled(!m_groups.isEmpty());
    refreshSummary();
}

void DuplicateCleanerWindow::onTreeItemChanged(QTreeWidgetItem* item, int column) {
    if (m_updatingTree || !item || column != 0 || !item->parent()) return;
    QTreeWidgetItem* grpItem = item->parent();
    const int count = grpItem->childCount();

    int uncheckedCount = 0;
    for (int i = 0; i < count; ++i) {
        if (grpItem->child(i)->checkState(0) != Qt::Checked) ++uncheckedCount;
    }

    // Hard keeper invariant: never allow checking all files in a group.
    if (uncheckedCount == 0 && item->checkState(0) == Qt::Checked) {
        m_updatingTree = true;
        item->setCheckState(0, Qt::Unchecked);
        item->setText(1, qtTrId("保留"));
        m_updatingTree = false;
        refreshSummary(qtTrId("每组至少保留 1 张图片"));
        return;
    }

    m_updatingTree = true;
    item->setText(1, item->checkState(0) == Qt::Checked ? qtTrId("待清理") : qtTrId("保留"));
    m_updatingTree = false;
    refreshSummary();
}

void DuplicateCleanerWindow::onPolicyChanged() {
    if (m_groups.isEmpty() || m_scanning) return;
    janus::core::applyKeepPolicy(m_groups, selectedPolicy());
    rebuildTree();
}

void DuplicateCleanerWindow::reapplyRecommendedSelection() {
    if (m_groups.isEmpty()) return;
    janus::core::applyKeepPolicy(m_groups, selectedPolicy());
    rebuildTree();
}

QSet<QString> DuplicateCleanerWindow::checkedPaths() const {
    QSet<QString> out;
    for (int gi = 0; gi < m_tree->topLevelItemCount(); ++gi) {
        QTreeWidgetItem* grp = m_tree->topLevelItem(gi);
        for (int ci = 0; ci < grp->childCount(); ++ci) {
            QTreeWidgetItem* row = grp->child(ci);
            if (row->checkState(0) == Qt::Checked) {
                const QString p = row->data(0, kRolePath).toString();
                if (!p.isEmpty()) out.insert(p);
            }
        }
    }
    return out;
}

void DuplicateCleanerWindow::refreshSummary(const QString& statusOverride) {
    int selectedCount = 0;
    qint64 selectedBytes = 0;
    for (int gi = 0; gi < m_tree->topLevelItemCount(); ++gi) {
        QTreeWidgetItem* grp = m_tree->topLevelItem(gi);
        for (int ci = 0; ci < grp->childCount(); ++ci) {
            QTreeWidgetItem* row = grp->child(ci);
            if (row->checkState(0) == Qt::Checked) {
                ++selectedCount;
                selectedBytes += row->data(0, kRoleSize).toLongLong();
            }
        }
    }

    m_trashBtn->setEnabled(!m_scanning && selectedCount > 0);
    if (!statusOverride.isEmpty()) {
        m_summaryLabel->setText(statusOverride);
        return;
    }
    if (m_groups.isEmpty()) {
        if (m_lastScannedFiles > 0) {
            m_summaryLabel->setText(
                qtTrId("已扫描 %1 张图片，未发现重复或相似项").arg(m_lastScannedFiles));
        } else {
            m_summaryLabel->setText(qtTrId("选择文件夹并开始扫描"));
        }
        return;
    }
    QString text = qtTrId("共 %1 组 · 已选 %2 项 · 预计释放 %3")
                       .arg(m_groups.size())
                       .arg(selectedCount)
                       .arg(formatBytes(selectedBytes));
    if (m_lastUnreadableFiles > 0) {
        text += qtTrId("（跳过 %1 个损坏文件）").arg(m_lastUnreadableFiles);
    }
    m_summaryLabel->setText(text);
}

void DuplicateCleanerWindow::onTrashSelected() {
    if (m_scanning) return;
    const QSet<QString> selected = checkedPaths();
    if (selected.isEmpty()) return;

    QString invalidReason;
    if (!janus::core::validateDeletePlan(m_groups, selected, &invalidReason)) {
        refreshSummary(invalidReason);
        return;
    }

    QStringList names;
    names.reserve(selected.size());
    for (const QString& p : selected) names.push_back(QFileInfo(p).fileName());

    if (!m_skipConfirm) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!confirmFileDelete(this, themeModeOf(this), names, /*permanent=*/false, cfg)) {
            return;
        }
    }

    const auto report = janus::core::moveDuplicatesToTrash(m_groups, selected, m_trashHandler);

    QSet<QString> movedNorm;
    for (const QString& p : report.movedPaths) movedNorm.insert(normalizeKey(p));

    if (!movedNorm.isEmpty()) {
        QVector<janus::core::DuplicateGroup> remaining;
        remaining.reserve(m_groups.size());
        for (auto g : m_groups) {
            QVector<janus::core::DuplicateEntry> kept;
            for (const auto& e : g.entries) {
                if (!movedNorm.contains(normalizeKey(e.path))) kept.push_back(e);
            }
            if (kept.size() >= 2) {
                g.entries = std::move(kept);
                remaining.push_back(std::move(g));
            }
        }
        janus::core::applyKeepPolicy(remaining, selectedPolicy());
        m_groups = std::move(remaining);
        rebuildTree();
        emit filesMovedToTrash(report.movedPaths);
    }

    if (report.failed > 0) {
        refreshSummary(qtTrId("已将 %1 个文件移入回收站，%2 个失败")
                           .arg(report.movedToTrash)
                           .arg(report.failed));
    } else if (report.movedToTrash > 0) {
        refreshSummary(qtTrId("已将 %1 个文件移入回收站").arg(report.movedToTrash));
    }
}

}  // namespace janus::ui
