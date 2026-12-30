#include "janus/ui/ScreenshotLibraryWindow.h"

#include "ConfirmDialog.h"
#include "UiShellBackend.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/ThemeTypes.h"
#include "janus/ui/UiShellRegistry.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/ThemeTokens.h"

#include <QAbstractItemView>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDrag>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <utility>

namespace janus::ui {
namespace {

constexpr int kRoleRecordId = Qt::UserRole + 1;
constexpr int kRoleOrigPath = Qt::UserRole + 2;
constexpr int kRoleSha256   = Qt::UserRole + 3;
constexpr int kCardThumbW   = 196;
constexpr int kCardThumbH   = 118;
constexpr int kCardGridW    = 216;
constexpr int kCardGridH    = 176;

QString formatBytes(qint64 bytes) {
    janus::base::BinarySizeFormatOptions opts;
    opts.kbDecimals = 1;
    opts.mbDecimals = 2;
    opts.gbDecimals = 2;
    return janus::base::formatBinaryDataSize(std::max<qint64>(0, bytes), opts);
}

QString timelinePrefix(qint64 createdAtMs, bool isPinned) {
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(createdAtMs).toLocalTime();
    if (!dt.isValid())
        return isPinned ? qtTrId("置顶") : QString();

    const QDate date = dt.date();
    const QDate today = QDate::currentDate();
    QString bucket;
    if (date == today) {
        bucket = qtTrId("今天 %1").arg(dt.time().toString(QStringLiteral("HH:mm")));
    } else if (date == today.addDays(-1)) {
        bucket = qtTrId("昨天 %1").arg(dt.time().toString(QStringLiteral("HH:mm")));
    } else if (date >= today.addDays(-7) && date < today) {
        bucket = dt.toString(QStringLiteral("MM-dd HH:mm"));
    } else {
        bucket = dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    }
    return isPinned ? (qtTrId("置顶 · ") + bucket) : bucket;
}

QImage loadArchivedPreviewImage(const janus::core::ScreenshotRecord& rec) {
    if (!rec.thumbPath.isEmpty() && QFileInfo::exists(rec.thumbPath)) {
        QImageReader reader(rec.thumbPath);
        reader.setAutoTransform(true);
        const QImage thumb = reader.read();
        if (!thumb.isNull())
            return thumb;
    }
    return janus::uikit::PngClipboardExporter::loadCompositedRgba(rec.origPath, rec.annotationJson);
}

void drawBadgePill(QPainter& p, int rightX, int topY, const QString& text,
                   const QColor& bg, const QColor& fg, int* nextRightOut = nullptr) {
    QFont badgeFont = p.font();
    badgeFont.setPixelSize(10);
    badgeFont.setBold(true);
    p.setFont(badgeFont);
    const QFontMetrics fm(badgeFont);
    const int w = fm.horizontalAdvance(text) + 12;
    const int h = 18;
    const QRect r(rightX - w, topY, w, h);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(r, 5.0, 5.0);
    p.setPen(fg);
    p.drawText(r, Qt::AlignCenter, text);
    if (nextRightOut)
        *nextRightOut = r.left() - 4;
}

QImage renderCardPreview(const janus::core::ScreenshotRecord& rec,
                         const QImage& rawThumb,
                         bool darkTheme) {
    QImage canvas(kCardThumbW, kCardThumbH, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF cardRect(0.5, 0.5, kCardThumbW - 1.0, kCardThumbH - 1.0);
    QPainterPath clip;
    clip.addRoundedRect(cardRect, 8.0, 8.0);
    p.save();
    p.setClipPath(clip);

    if (rec.hasAlpha) {
        const QColor c1 = darkTheme ? QColor(38, 41, 47) : QColor(232, 235, 240);
        const QColor c2 = darkTheme ? QColor(50, 54, 62) : QColor(246, 248, 251);
        constexpr int cell = 8;
        for (int y = 0; y < kCardThumbH; y += cell) {
            for (int x = 0; x < kCardThumbW; x += cell) {
                p.fillRect(x, y, cell, cell, (((x / cell) + (y / cell)) & 1) ? c1 : c2);
            }
        }
    } else {
        p.fillRect(0, 0, kCardThumbW, kCardThumbH,
                   darkTheme ? QColor(28, 31, 36) : QColor(238, 241, 245));
    }

    if (!rawThumb.isNull()) {
        const QSize scaled = rawThumb.size().scaled(
            QSize(kCardThumbW - 8, kCardThumbH - 8), Qt::KeepAspectRatio);
        const QRect target((kCardThumbW - scaled.width()) / 2,
                           (kCardThumbH - scaled.height()) / 2,
                           scaled.width(), scaled.height());
        p.drawImage(target, rawThumb);
    }

    int rightCursor = kCardThumbW - 6;
    const QString fmt = rec.format.isEmpty() ? QStringLiteral("JXL") : rec.format.toUpper();
    drawBadgePill(p, rightCursor, 6, fmt,
                  QColor(18, 21, 26, 196), QColor(240, 244, 248), &rightCursor);
    if (rec.hasAlpha) {
        drawBadgePill(p, rightCursor, 6, QStringLiteral("RGBA"),
                      QColor(22, 92, 148, 210), QColor(238, 248, 255), &rightCursor);
    }
    if (rec.isPinned) {
        QFont pinFont = p.font();
        pinFont.setPixelSize(11);
        pinFont.setBold(true);
        p.setFont(pinFont);
        const QRect pinRect(6, 6, 22, 18);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(212, 144, 26, 228));
        p.drawRoundedRect(pinRect, 5.0, 5.0);
        p.setPen(QColor(255, 252, 240));
        p.drawText(pinRect, Qt::AlignCenter, QStringLiteral("★"));
    }

    p.restore();
    p.setPen(QPen(darkTheme ? QColor(255, 255, 255, 28) : QColor(0, 0, 0, 24), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(cardRect, 8.0, 8.0);
    return canvas;
}

class ScreenshotTimelineGrid final : public QListWidget {
public:
    explicit ScreenshotTimelineGrid(ScreenshotLibraryWindow* owner)
        : QListWidget(owner), m_owner(owner) {
        setViewMode(QListView::IconMode);
        setResizeMode(QListView::Adjust);
        setMovement(QListView::Static);
        setWrapping(true);
        setWordWrap(true);
        setUniformItemSizes(true);
        setIconSize(QSize(kCardThumbW, kCardThumbH));
        setGridSize(QSize(kCardGridW, kCardGridH));
        setSpacing(8);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
    }

protected:
    QStringList mimeTypes() const override {
        return {QStringLiteral("text/uri-list"), QStringLiteral("image/png")};
    }

    void startDrag(Qt::DropActions /*supportedActions*/) override {
        if (!m_owner)
            return;
        std::unique_ptr<QMimeData> mime = m_owner->buildSelectionDragMimeData();
        if (!mime)
            return;

        auto* drag = new QDrag(this);
        if (const QListWidgetItem* cur = currentItem()) {
            const QPixmap px = cur->icon().pixmap(QSize(128, 80));
            if (!px.isNull())
                drag->setPixmap(px);
        }
        drag->setMimeData(mime.release());
        drag->exec(Qt::CopyAction);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (!m_owner) {
            QListWidget::keyPressEvent(event);
            return;
        }
        if (event->matches(QKeySequence::Copy)) {
            m_owner->copySelectedToClipboard();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            m_owner->openSelectedInViewer();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_P && event->modifiers() == Qt::NoModifier) {
            m_owner->togglePinSelected();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Delete && event->modifiers() == Qt::NoModifier) {
            m_owner->deleteSelectedRecords(true);
            event->accept();
            return;
        }
        QListWidget::keyPressEvent(event);
    }

private:
    ScreenshotLibraryWindow* m_owner = nullptr;
};

}  // namespace

ScreenshotLibraryWindow::ScreenshotLibraryWindow(janus::core::ICoreContext* ctx,
                                                 const QString& libraryRootOverride,
                                                 QWidget* parent)
    : QWidget(parent, Qt::Window),
      m_ctx(ctx),
      m_libraryRootOverride(libraryRootOverride.trimmed()) {
    setObjectName(QStringLiteral("screenshotLibraryWindow"));
    setWindowTitle(qtTrId("截屏专栏"));
    resize(960, 640);
    setMinimumSize(720, 480);

    auto* root = new QVBoxLayout(this);
    const auto chrome = UiShellRegistry::windowChromeBridge();
    const bool nativeTrafficLights = chrome && chrome->usesCustomFramelessChrome()
        && chrome->usesNativeTrafficLights()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0;
    root->setContentsMargins(16, nativeTrafficLights ? 36 : 14, 16, 14);
    root->setSpacing(10);

    // Top filter bar
    auto* filterRow = new QHBoxLayout;
    filterRow->setSpacing(8);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setObjectName(QStringLiteral("shotSearchEdit"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setPlaceholderText(qtTrId("搜索窗口标题、来源应用、文字或标签…"));
    m_searchEdit->setAccessibleName(qtTrId("搜索截屏"));

    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(120);

    m_appCombo = new QComboBox(this);
    m_appCombo->setObjectName(QStringLiteral("shotAppCombo"));
    m_appCombo->setAccessibleName(qtTrId("按来源应用筛选"));
    m_appCombo->addItem(qtTrId("全部应用"), QString());

    m_formatCombo = new QComboBox(this);
    m_formatCombo->setObjectName(QStringLiteral("shotFormatCombo"));
    m_formatCombo->setAccessibleName(qtTrId("按存储格式筛选"));
    m_formatCombo->addItem(qtTrId("全部格式"), QString());
    m_formatCombo->addItem(QStringLiteral("JXL"), QStringLiteral("JXL"));
    m_formatCombo->addItem(QStringLiteral("PNG"), QStringLiteral("PNG"));

    m_pinnedOnlyBtn = new QToolButton(this);
    m_pinnedOnlyBtn->setObjectName(QStringLiteral("shotPinnedOnlyBtn"));
    m_pinnedOnlyBtn->setText(qtTrId("仅置顶"));
    m_pinnedOnlyBtn->setCheckable(true);
    m_pinnedOnlyBtn->setCursor(Qt::PointingHandCursor);
    m_pinnedOnlyBtn->setAccessibleName(qtTrId("仅显示收藏置顶截屏"));

    m_refreshBtn = new QToolButton(this);
    m_refreshBtn->setObjectName(QStringLiteral("shotRefreshBtn"));
    m_refreshBtn->setText(qtTrId("刷新"));
    m_refreshBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_refreshBtn->setToolTip(qtTrId("刷新截屏专栏"));
    m_refreshBtn->setAccessibleName(qtTrId("刷新截屏专栏"));
    m_refreshBtn->setCursor(Qt::PointingHandCursor);

    filterRow->addWidget(m_searchEdit, 1);
    filterRow->addWidget(m_appCombo);
    filterRow->addWidget(m_formatCombo);
    filterRow->addWidget(m_pinnedOnlyBtn);
    filterRow->addWidget(m_refreshBtn);
    root->addLayout(filterRow);

    // Center timeline grid / empty state stack
    m_centerStack = new QStackedWidget(this);
    m_centerStack->setObjectName(QStringLiteral("shotCenterStack"));

    m_grid = new ScreenshotTimelineGrid(this);
    m_grid->setObjectName(QStringLiteral("shotTimelineGrid"));
    m_grid->setAccessibleName(qtTrId("截屏时间线网格"));
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);

    m_emptyLabel = new QLabel(qtTrId("暂无截屏记录"), this);
    m_emptyLabel->setObjectName(QStringLiteral("shotEmptyLabel"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);

    m_centerStack->addWidget(m_grid);
    m_centerStack->addWidget(m_emptyLabel);
    root->addWidget(m_centerStack, 1);

    // Footer action bar
    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);

    m_summaryLabel = new QLabel(this);
    m_summaryLabel->setObjectName(QStringLiteral("shotSummaryLabel"));

    m_pinBtn = new QPushButton(qtTrId("置顶 / 取消"), this);
    m_pinBtn->setObjectName(QStringLiteral("shotPinBtn"));
    m_pinBtn->setAccessibleName(qtTrId("切换选中截屏的收藏置顶状态"));
    m_pinBtn->setEnabled(false);

    m_copyPngBtn = new QPushButton(qtTrId("复制 PNG"), this);
    m_copyPngBtn->setObjectName(QStringLiteral("shotCopyPngBtn"));
    m_copyPngBtn->setAccessibleName(qtTrId("将选中截屏以无损 PNG 复制到剪贴板"));
    m_copyPngBtn->setEnabled(false);

    m_exportPngBtn = new QPushButton(qtTrId("导出 PNG…"), this);
    m_exportPngBtn->setObjectName(QStringLiteral("shotExportPngBtn"));
    m_exportPngBtn->setAccessibleName(qtTrId("将选中截屏导出为无损 PNG 文件"));
    m_exportPngBtn->setEnabled(false);

    m_cleanupBtn = new QPushButton(qtTrId("按策略清理"), this);
    m_cleanupBtn->setObjectName(QStringLiteral("shotCleanupBtn"));
    m_cleanupBtn->setAccessibleName(qtTrId("按配置的保留天数和空间上限清理非置顶旧截屏"));

    m_openDirBtn = new QPushButton(qtTrId("打开目录"), this);
    m_openDirBtn->setObjectName(QStringLiteral("shotOpenDirBtn"));
    m_openDirBtn->setAccessibleName(qtTrId("打开截屏专栏归档目录"));

    m_deleteBtn = new QPushButton(qtTrId("删除"), this);
    m_deleteBtn->setObjectName(QStringLiteral("shotDeleteBtn"));
    m_deleteBtn->setAccessibleName(qtTrId("删除选中截屏"));
    m_deleteBtn->setEnabled(false);

    footer->addWidget(m_summaryLabel, 1);
    footer->addWidget(m_pinBtn);
    footer->addWidget(m_copyPngBtn);
    footer->addWidget(m_exportPngBtn);
    footer->addWidget(m_cleanupBtn);
    footer->addWidget(m_openDirBtn);
    footer->addWidget(m_deleteBtn);
    root->addLayout(footer);

    connect(m_searchEdit, &QLineEdit::textChanged, m_searchDebounce, qOverload<>(&QTimer::start));
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this] {
        m_searchDebounce->stop();
        refreshLibrary();
    });
    connect(m_searchDebounce, &QTimer::timeout, this, &ScreenshotLibraryWindow::refreshLibrary);
    connect(m_appCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (!m_updatingFilterCombos)
            refreshLibrary();
    });
    connect(m_formatCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (!m_updatingFilterCombos)
            refreshLibrary();
    });
    connect(m_pinnedOnlyBtn, &QToolButton::toggled, this, [this] { refreshLibrary(); });
    connect(m_refreshBtn, &QToolButton::clicked, this, &ScreenshotLibraryWindow::refreshLibrary);

    connect(m_grid, &QListWidget::itemSelectionChanged, this,
            &ScreenshotLibraryWindow::updateSelectionActions);
    connect(m_grid, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        item->setSelected(true);
        openSelectedInViewer();
    });
    connect(m_grid, &QWidget::customContextMenuRequested, this,
            &ScreenshotLibraryWindow::showGridContextMenu);

    connect(m_pinBtn, &QPushButton::clicked, this, [this] { togglePinSelected(); });
    connect(m_copyPngBtn, &QPushButton::clicked, this, [this] { copySelectedToClipboard(); });
    connect(m_exportPngBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::promptExportSelected);
    connect(m_cleanupBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::onRunCleanupClicked);
    connect(m_openDirBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::openArchiveDirectory);
    connect(m_deleteBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::promptDeleteSelected);

    if (m_ctx && m_ctx->eventBus()) {
        QPointer<ScreenshotLibraryWindow> self(this);
        m_archivedSub = m_ctx->eventBus()->subscribe(
            QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotArchived),
            [self](const QVariantMap&) {
                if (!self) return;
                QMetaObject::invokeMethod(self.data(), [self] {
                    if (self) self->refreshLibrary();
                }, Qt::QueuedConnection);
            });
    }

    applyTheme();
    refreshLibrary();
}

ScreenshotLibraryWindow::~ScreenshotLibraryWindow() {
    if (m_ctx && m_ctx->eventBus() && m_archivedSub != 0) {
        m_ctx->eventBus()->unsubscribe(m_archivedSub);
        m_archivedSub = 0;
    }
    if (m_searchDebounce)
        m_searchDebounce->stop();
    joinThumbWorker();
    if (m_grid)
        m_grid->disconnect(this);
    if (m_searchEdit)
        m_searchEdit->disconnect(this);
    if (m_appCombo)
        m_appCombo->disconnect(this);
    if (m_formatCombo)
        m_formatCombo->disconnect(this);
}

QString ScreenshotLibraryWindow::libraryRootDir() const {
    if (!m_libraryRootOverride.isEmpty())
        return QDir::cleanPath(m_libraryRootOverride);
    return janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(
        m_ctx ? m_ctx->config() : nullptr);
}

QString ScreenshotLibraryWindow::databasePath() const {
    return janus::core::ScreenshotLibraryStore::defaultDatabasePath(libraryRootDir());
}

bool ScreenshotLibraryWindow::ensureStoreOpen(janus::core::ScreenshotLibraryStore& store,
                                              QString* errorOut) {
    const QString rootDir = libraryRootDir();
    QDir().mkpath(rootDir);

    QString err;
    if (store.open(&err) && store.checkIntegrity(&err))
        return true;

    int recovered = 0;
    if (store.rebuildFromArchiveDir(rootDir, &recovered, &err)) {
        m_recoveredFromCorruption = true;
        return true;
    }
    if (errorOut)
        *errorOut = err;
    return false;
}

void ScreenshotLibraryWindow::refreshLibrary() {
    joinThumbWorker();

    janus::core::ScreenshotLibraryStore store(databasePath());
    QString err;
    if (!ensureStoreOpen(store, &err)) {
        m_records.clear();
        m_grid->clear();
        m_emptyLabel->setText(qtTrId("截屏专栏索引无法打开：%1").arg(err));
        m_centerStack->setCurrentWidget(m_emptyLabel);
        m_summaryLabel->setText(m_emptyLabel->text());
        updateSelectionActions();
        return;
    }

    rebuildSourceAppFilter(store.distinctSourceApps());

    janus::core::ScreenshotQueryFilter filter;
    filter.queryText = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    filter.sourceApp = m_appCombo ? m_appCombo->currentData().toString() : QString();
    filter.formatUpper = m_formatCombo ? m_formatCombo->currentData().toString() : QString();
    filter.pinnedOnly = m_pinnedOnlyBtn && m_pinnedOnlyBtn->isChecked();
    filter.pinnedFirst = true;
    filter.limit = std::max(0, m_displayLimit);

    m_records = store.queryRecords(filter, &err);
    // F-C4 / F-C5: Skip O(N) per-row filesystem thumb stat on live GUI refresh when library is large.
    auto summary = store.storageSummary(&err, /*statThumbFiles=*/false);
    if (summary.totalCount <= 128)
        summary = store.storageSummary(&err, /*statThumbFiles=*/true);

    populateGrid();
    updateSummaryText(summary,
                      m_recoveredFromCorruption
                          ? qtTrId("索引已从归档目录自动修复")
                          : QString());
    emit recordsChanged(summary.totalCount);
}

void ScreenshotLibraryWindow::rebuildSourceAppFilter(const QStringList& apps) {
    if (!m_appCombo)
        return;
    const QScopedValueRollback guard(m_updatingFilterCombos, true);
    const QString prev = m_appCombo->currentData().toString();
    m_appCombo->clear();
    m_appCombo->addItem(qtTrId("全部应用"), QString());
    int restoreIndex = 0;
    for (const QString& app : apps) {
        if (app.trimmed().isEmpty())
            continue;
        m_appCombo->addItem(app, app);
        if (app.compare(prev, Qt::CaseInsensitive) == 0)
            restoreIndex = m_appCombo->count() - 1;
    }
    m_appCombo->setCurrentIndex(restoreIndex);
}

void ScreenshotLibraryWindow::populateGrid() {
    const QSet<qint64> prevSelectedIds = [this] {
        QSet<qint64> ids;
        for (const auto& rec : selectedRecords())
            ids.insert(rec.id);
        return ids;
    }();

    m_grid->clear();
    if (m_records.isEmpty()) {
        const bool filtered = (m_searchEdit && !m_searchEdit->text().trimmed().isEmpty())
            || (m_appCombo && !m_appCombo->currentData().toString().isEmpty())
            || (m_formatCombo && !m_formatCombo->currentData().toString().isEmpty())
            || (m_pinnedOnlyBtn && m_pinnedOnlyBtn->isChecked());
        m_emptyLabel->setText(filtered ? qtTrId("没有匹配的截屏")
                                       : qtTrId("暂无截屏记录"));
        m_centerStack->setCurrentWidget(m_emptyLabel);
        updateSelectionActions();
        return;
    }

    m_centerStack->setCurrentWidget(m_grid);
    const bool dark = themeModeOf(this) == janus::plugin::ThemeMode::Dark;
    const QFontMetrics fm(m_grid->font());
    QVector<janus::core::ScreenshotRecord> missingThumbs;
    missingThumbs.reserve(m_records.size());

    // F-C4: Cache the 8 possible placeholder QIcon states ({JXL,PNG} x {hasAlpha} x {isPinned})
    // and batch QListWidget updates so populating 1,000+ records takes < 15 ms on the GUI thread.
    std::array<QIcon, 8> placeholderCache;
    const auto placeholderFor = [&](const janus::core::ScreenshotRecord& rec) -> const QIcon& {
        const bool isPng = rec.format.compare(QStringLiteral("PNG"), Qt::CaseInsensitive) == 0;
        const size_t key = (isPng ? 4u : 0u) | (rec.hasAlpha ? 2u : 0u) | (rec.isPinned ? 1u : 0u);
        if (placeholderCache[key].isNull()) {
            placeholderCache[key] = QIcon(QPixmap::fromImage(renderCardPreview(rec, QImage(), dark)));
        }
        return placeholderCache[key];
    };

    m_grid->setUpdatesEnabled(false);
    QSignalBlocker gridSignalBlocker(m_grid);
    const auto restoreGridUpdates = qScopeGuard([this] { m_grid->setUpdatesEnabled(true); });

    for (const auto& rec : std::as_const(m_records)) {
        const QString headTime = timelinePrefix(rec.createdAt, rec.isPinned);
        const QString contextTitle = !rec.windowTitle.trimmed().isEmpty()
            ? rec.windowTitle.trimmed()
            : (!rec.sourceApp.trimmed().isEmpty() ? rec.sourceApp.trimmed()
                                                  : QFileInfo(rec.origPath).fileName());
        const QString line1 = fm.elidedText(
            headTime.isEmpty() ? contextTitle : (headTime + QStringLiteral(" · ") + contextTitle),
            Qt::ElideRight, kCardThumbW - 6);
        const QString line2 = QStringLiteral("%1×%2 · %3")
                                  .arg(rec.width)
                                  .arg(rec.height)
                                  .arg(formatBytes(rec.fileSize));

        auto* item = new QListWidgetItem(line1 + QLatin1Char('\n') + line2);
        item->setData(kRoleRecordId, rec.id);
        item->setData(kRoleOrigPath, rec.origPath);
        item->setData(kRoleSha256, rec.sha256);

        QStringList tipLines;
        tipLines << QDateTime::fromMSecsSinceEpoch(rec.createdAt)
                        .toLocalTime()
                        .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!rec.sourceApp.isEmpty())
            tipLines << qtTrId("来源：%1").arg(rec.sourceApp);
        if (!rec.windowTitle.isEmpty())
            tipLines << qtTrId("窗口：%1").arg(rec.windowTitle);
        tipLines << qtTrId("规格：%1×%2 · %3 · %4")
                        .arg(rec.width)
                        .arg(rec.height)
                        .arg(rec.format)
                        .arg(formatBytes(rec.fileSize));
        if (!rec.tags.isEmpty())
            tipLines << qtTrId("标签：%1").arg(rec.tags);
        if (!rec.ocrText.isEmpty())
            tipLines << qtTrId("文字：%1").arg(rec.ocrText.left(120));
        item->setToolTip(tipLines.join(QLatin1Char('\n')));

        auto cachedIt = m_cardCache.constFind(rec.id);
        if (cachedIt != m_cardCache.constEnd()) {
            item->setIcon(QIcon(QPixmap::fromImage(*cachedIt)));
        } else {
            item->setIcon(placeholderFor(rec));
            missingThumbs.push_back(rec);
        }

        m_grid->addItem(item);
        if (prevSelectedIds.contains(rec.id))
            item->setSelected(true);
    }

    updateSelectionActions();
    if (!missingThumbs.isEmpty()) {
        ++m_generation;
        startThumbnailBatch(m_generation, missingThumbs);
    }
}

void ScreenshotLibraryWindow::startThumbnailBatch(
    quint64 generation,
    const QVector<janus::core::ScreenshotRecord>& records) {
    joinThumbWorker();
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_thumbCancel = cancel;
    const bool dark = themeModeOf(this) == janus::plugin::ThemeMode::Dark;
    QPointer<ScreenshotLibraryWindow> self(this);

    m_thumbWorker = std::thread([self, generation, records, dark, cancel] {
        QHash<qint64, QImage> batch;
        for (const auto& rec : records) {
            if (cancel->load(std::memory_order_relaxed))
                return;
            const QImage thumb = loadArchivedPreviewImage(rec);
            if (cancel->load(std::memory_order_relaxed))
                return;
            batch.insert(rec.id, renderCardPreview(rec, thumb, dark));
            if (batch.size() >= 12) {
                const QHash<qint64, QImage> chunk = std::move(batch);
                batch = {};
                if (!self)
                    return;
                QMetaObject::invokeMethod(self.data(), [self, generation, chunk] {
                    if (self)
                        self->onThumbnailsReady(generation, chunk);
                }, Qt::QueuedConnection);
            }
        }
        if (!batch.isEmpty() && self && !cancel->load(std::memory_order_relaxed)) {
            QMetaObject::invokeMethod(self.data(), [self, generation, batch] {
                if (self)
                    self->onThumbnailsReady(generation, batch);
            }, Qt::QueuedConnection);
        }
    });
}

void ScreenshotLibraryWindow::joinThumbWorker() {
    if (m_thumbCancel)
        m_thumbCancel->store(true, std::memory_order_relaxed);
    if (m_thumbWorker.joinable())
        m_thumbWorker.join();
    m_thumbCancel.reset();
}

void ScreenshotLibraryWindow::onThumbnailsReady(quint64 generation,
                                                const QHash<qint64, QImage>& renderedCards) {
    if (generation != m_generation || !m_grid)
        return;

    for (auto it = renderedCards.constBegin(); it != renderedCards.constEnd(); ++it) {
        if (m_cardCache.size() > 800)
            m_cardCache.clear();
        m_cardCache.insert(it.key(), it.value());
    }

    for (int i = 0; i < m_grid->count(); ++i) {
        QListWidgetItem* item = m_grid->item(i);
        if (!item) continue;
        const qint64 id = item->data(kRoleRecordId).toLongLong();
        const auto it = renderedCards.constFind(id);
        if (it != renderedCards.constEnd())
            item->setIcon(QIcon(QPixmap::fromImage(*it)));
    }
}

QVector<janus::core::ScreenshotRecord> ScreenshotLibraryWindow::selectedRecords() const {
    QVector<janus::core::ScreenshotRecord> out;
    if (!m_grid)
        return out;

    QHash<qint64, janus::core::ScreenshotRecord> byId;
    byId.reserve(m_records.size());
    for (const auto& rec : m_records)
        byId.insert(rec.id, rec);

    const QList<QListWidgetItem*> items = m_grid->selectedItems();
    out.reserve(items.size());
    for (const QListWidgetItem* item : items) {
        const qint64 id = item->data(kRoleRecordId).toLongLong();
        const auto it = byId.constFind(id);
        if (it != byId.constEnd())
            out.push_back(*it);
    }
    return out;
}

void ScreenshotLibraryWindow::selectAllRecords() {
    if (m_grid)
        m_grid->selectAll();
}

bool ScreenshotLibraryWindow::selectRecordById(qint64 id) {
    if (!m_grid)
        return false;
    m_grid->clearSelection();
    for (int i = 0; i < m_grid->count(); ++i) {
        QListWidgetItem* item = m_grid->item(i);
        if (item && item->data(kRoleRecordId).toLongLong() == id) {
            item->setSelected(true);
            m_grid->setCurrentItem(item);
            return true;
        }
    }
    return false;
}

void ScreenshotLibraryWindow::openSelectedInViewer() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return;
    const auto& rec = sel.first();
    // F-C3: When non-destructive vector annotations exist and a compositor is registered,
    // materialize the composited lossless PNG so viewer presentation preserves annotations.
    if (!rec.annotationJson.trimmed().isEmpty()
        && janus::uikit::PngClipboardExporter::annotationCompositor() != nullptr) {
        const QString compositedPath = janus::uikit::PngClipboardExporter::materializePngForExternalDrag(
            rec.origPath, rec.sha256, rec.annotationJson);
        if (!compositedPath.isEmpty() && QFileInfo::exists(compositedPath)) {
            emit openImageRequested(compositedPath);
            return;
        }
    }
    const QString path = rec.origPath;
    if (!path.isEmpty() && QFileInfo::exists(path))
        emit openImageRequested(path);
}

bool ScreenshotLibraryWindow::togglePinSelected() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return false;

    bool targetPinned = false;
    for (const auto& rec : sel) {
        if (!rec.isPinned) {
            targetPinned = true;
            break;
        }
    }

    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store))
        return false;

    bool allOk = true;
    for (const auto& rec : sel) {
        m_cardCache.remove(rec.id);
        if (!store.setPinned(rec.id, targetPinned))
            allOk = false;
    }
    refreshLibrary();
    return allOk;
}

bool ScreenshotLibraryWindow::copySelectedToClipboard() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return false;

    const auto& rec = sel.first();
    const QImage img = janus::uikit::PngClipboardExporter::loadCompositedRgba(
        rec.origPath, rec.annotationJson);
    if (img.isNull())
        return false;

    return janus::uikit::PngClipboardExporter::copyRgbaImageToClipboard(img);
}

bool ScreenshotLibraryWindow::editTagsForSelected(const QString& newTags) {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return false;

    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store))
        return false;

    bool ok = true;
    for (const auto& rec : sel) {
        if (!store.setTags(rec.id, newTags.trimmed()))
            ok = false;
    }
    refreshLibrary();
    return ok;
}

int ScreenshotLibraryWindow::exportSelectedAsPngToDir(const QString& targetDir,
                                                      QString* errorOut) {
    const auto sel = selectedRecords();
    if (sel.isEmpty() || targetDir.trimmed().isEmpty())
        return 0;

    QDir dir(targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = qtTrId("无法创建导出目录：%1").arg(QDir::toNativeSeparators(targetDir));
        return 0;
    }

    int exported = 0;
    for (const auto& rec : sel) {
        const QFileInfo srcInfo(rec.origPath);
        const QString base = srcInfo.completeBaseName().isEmpty()
            ? QStringLiteral("screenshot_%1").arg(rec.id)
            : srcInfo.completeBaseName();
        QString outPath = dir.absoluteFilePath(base + QStringLiteral(".png"));
        int suffixNum = 1;
        while (QFileInfo::exists(outPath)) {
            outPath = dir.absoluteFilePath(
                QStringLiteral("%1 (%2).png").arg(base).arg(suffixNum++));
        }
        if (janus::uikit::PngClipboardExporter::exportCompositedRecordToFile(
                rec.origPath, rec.annotationJson, outPath, "PNG", -1, errorOut)) {
            ++exported;
        }
    }
    return exported;
}

bool ScreenshotLibraryWindow::exportSingleRecordToFile(qint64 id,
                                                       const QString& targetPath,
                                                       QString* errorOut) {
    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store, errorOut))
        return false;
    const auto rec = store.recordById(id, errorOut);
    if (!rec.has_value())
        return false;

    const QString ext = QFileInfo(targetPath).suffix().toLower();
    const char* fmt = "PNG";
    int quality = -1;
    if (ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg")) {
        fmt = "JPG";
        quality = 94;
    } else if (ext == QStringLiteral("webp")) {
        fmt = "WEBP";
        quality = 92;
    }
    return janus::uikit::PngClipboardExporter::exportCompositedRecordToFile(
        rec->origPath, rec->annotationJson, targetPath, fmt, quality, errorOut);
}

int ScreenshotLibraryWindow::deleteSelectedRecords(bool removeDiskFiles) {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return 0;

    if (!m_skipConfirm) {
        const auto btn = QMessageBox::question(
            this, qtTrId("删除截屏"),
            qtTrId("确定从截屏专栏删除选中的 %1 张截屏？").arg(sel.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (btn != QMessageBox::Yes)
            return 0;
    }

    QVector<qint64> ids;
    ids.reserve(sel.size());
    for (const auto& rec : sel) {
        ids.push_back(rec.id);
        m_cardCache.remove(rec.id);
    }

    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store))
        return 0;

    const int removed = store.deleteRecords(ids, removeDiskFiles);
    refreshLibrary();
    return removed;
}

janus::core::ScreenshotCleanupResult ScreenshotLibraryWindow::runRetentionCleanup(
    QString* errorOut) {
    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store, errorOut))
        return {};

    const auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    janus::core::ScreenshotRetentionPolicy policy;
    policy.maxAgeDays = cfg ? cfg->get(QStringLiteral("screenshot/library/retentionDays"), 90).toInt() : 90;
    const int maxGb = cfg ? cfg->get(QStringLiteral("screenshot/library/maxSpaceGB"), 5).toInt() : 5;
    policy.maxTotalBytes = maxGb > 0 ? (qint64(maxGb) * 1024LL * 1024LL * 1024LL) : 0;

    const QString activeOpenPath = (m_ctx && m_ctx->document() && m_ctx->document()->isOpen())
        ? m_ctx->document()->currentPath()
        : QString();

    const auto result = store.enforceRetentionPolicy(policy, activeOpenPath, errorOut);
    if (result.removedCount > 0) {
        m_cardCache.clear();
        refreshLibrary();
    }
    return result;
}

std::unique_ptr<QMimeData> ScreenshotLibraryWindow::buildSelectionDragMimeData() const {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return nullptr;

    QStringList origPaths;
    QStringList shaList;
    QStringList annotationList;
    origPaths.reserve(sel.size());
    shaList.reserve(sel.size());
    annotationList.reserve(sel.size());
    for (const auto& rec : sel) {
        origPaths.push_back(rec.origPath);
        shaList.push_back(rec.sha256);
        annotationList.push_back(rec.annotationJson);
    }
    return janus::uikit::PngClipboardExporter::createExternalPngDragMimeData(
        origPaths, shaList, annotationList);
}

void ScreenshotLibraryWindow::updateSelectionActions() {
    const auto sel = selectedRecords();
    const bool hasAny = !sel.isEmpty();
    const bool hasOne = sel.size() == 1;
    if (m_pinBtn)       m_pinBtn->setEnabled(hasAny);
    if (m_copyPngBtn)   m_copyPngBtn->setEnabled(hasOne);
    if (m_exportPngBtn) m_exportPngBtn->setEnabled(hasAny);
    if (m_deleteBtn)    m_deleteBtn->setEnabled(hasAny);
}

void ScreenshotLibraryWindow::updateSummaryText(
    const janus::core::ScreenshotStorageSummary& summary,
    const QString& statusOverride) {
    if (!m_summaryLabel)
        return;

    const QString bytesText = formatBytes(summary.totalOrigBytes + summary.totalThumbBytes);
    QString text;
    if (int(m_records.size()) != summary.totalCount) {
        text = qtTrId("显示 %1 / %2 张（JXL %3 · PNG %4）· 占用 %5")
                   .arg(m_records.size())
                   .arg(summary.totalCount)
                   .arg(summary.jxlCount)
                   .arg(summary.pngCount)
                   .arg(bytesText);
    } else {
        text = qtTrId("共 %1 张（JXL %2 · PNG %3 · 置顶 %4）· 占用 %5")
                   .arg(summary.totalCount)
                   .arg(summary.jxlCount)
                   .arg(summary.pngCount)
                   .arg(summary.pinnedCount)
                   .arg(bytesText);
    }
    if (!statusOverride.isEmpty())
        text += QStringLiteral(" · ") + statusOverride;
    m_summaryLabel->setText(text);
}

void ScreenshotLibraryWindow::showGridContextMenu(const QPoint& localPos) {
    if (!m_grid)
        return;
    if (QListWidgetItem* hit = m_grid->itemAt(localPos); hit && !hit->isSelected()) {
        m_grid->clearSelection();
        hit->setSelected(true);
        m_grid->setCurrentItem(hit);
    }
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return;

    QMenu menu(this);
    QAction* openAct = menu.addAction(qtTrId("在看图器中打开"));
    openAct->setEnabled(sel.size() == 1);
    connect(openAct, &QAction::triggered, this, &ScreenshotLibraryWindow::openSelectedInViewer);

    QAction* copyPngAct = menu.addAction(qtTrId("复制 PNG 到剪贴板"));
    copyPngAct->setEnabled(sel.size() == 1);
    connect(copyPngAct, &QAction::triggered, this, [this] { copySelectedToClipboard(); });

    if (sel.size() == 1 && !sel.first().ocrText.trimmed().isEmpty()) {
        const QString ocr = sel.first().ocrText;
        QAction* copyOcrAct = menu.addAction(qtTrId("复制识别文字"));
        connect(copyOcrAct, &QAction::triggered, this, [ocr] {
            if (QGuiApplication::clipboard())
                QGuiApplication::clipboard()->setText(ocr);
        });
    }

    menu.addSeparator();
    QAction* pinAct = menu.addAction(sel.first().isPinned ? qtTrId("取消收藏置顶")
                                                          : qtTrId("收藏置顶"));
    connect(pinAct, &QAction::triggered, this, [this] { togglePinSelected(); });

    QAction* tagAct = menu.addAction(qtTrId("编辑标签…"));
    connect(tagAct, &QAction::triggered, this, &ScreenshotLibraryWindow::promptEditTags);

    QAction* exportAct = menu.addAction(sel.size() == 1 ? qtTrId("导出为 PNG / JPG / WebP…")
                                                        : qtTrId("批量导出为 PNG…"));
    connect(exportAct, &QAction::triggered, this, &ScreenshotLibraryWindow::promptExportSelected);

    menu.addSeparator();
    QAction* delAct = menu.addAction(qtTrId("删除"));
    connect(delAct, &QAction::triggered, this, &ScreenshotLibraryWindow::promptDeleteSelected);

    menu.exec(m_grid->viewport()->mapToGlobal(localPos));
}

void ScreenshotLibraryWindow::promptEditTags() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return;
    bool ok = false;
    const QString text = QInputDialog::getText(
        this, qtTrId("编辑截屏标签"), qtTrId("标签（多个标签用逗号或空格分隔）："),
        QLineEdit::Normal, sel.first().tags, &ok);
    if (ok)
        editTagsForSelected(text);
}

void ScreenshotLibraryWindow::promptExportSelected() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return;

    QString err;
    if (sel.size() == 1) {
        const auto& rec = sel.first();
        const QString defaultName = QFileInfo(rec.origPath).completeBaseName() + QStringLiteral(".png");
        const QString target = QFileDialog::getSaveFileName(
            this, qtTrId("导出截屏"),
            QDir(libraryRootDir()).absoluteFilePath(defaultName),
            qtTrId("PNG 无损图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;WebP 图片 (*.webp)"));
        if (target.isEmpty())
            return;
        if (!exportSingleRecordToFile(rec.id, target, &err)) {
            QMessageBox::warning(this, qtTrId("导出失败"), err);
        }
        return;
    }

    const QString dir = QFileDialog::getExistingDirectory(
        this, qtTrId("选择批量导出 PNG 目录"), libraryRootDir());
    if (dir.isEmpty())
        return;
    const int count = exportSelectedAsPngToDir(dir, &err);
    if (count <= 0 && !err.isEmpty()) {
        QMessageBox::warning(this, qtTrId("导出失败"), err);
    }
}

void ScreenshotLibraryWindow::promptDeleteSelected() {
    deleteSelectedRecords(true);
}

void ScreenshotLibraryWindow::onRunCleanupClicked() {
    QString err;
    const auto res = runRetentionCleanup(&err);
    if (!err.isEmpty()) {
        QMessageBox::warning(this, qtTrId("清理失败"), err);
        return;
    }
    janus::core::ScreenshotLibraryStore store(databasePath());
    if (ensureStoreOpen(store)) {
        updateSummaryText(
            store.storageSummary(),
            res.removedCount > 0
                ? qtTrId("已清理 %1 张旧截屏，释放 %2")
                      .arg(res.removedCount)
                      .arg(formatBytes(res.freedBytes))
                : qtTrId("无需清理（置顶项已永久豁免）"));
    }
}

void ScreenshotLibraryWindow::openArchiveDirectory() const {
    const QString rootDir = libraryRootDir();
    QDir().mkpath(rootDir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(rootDir));
}

void ScreenshotLibraryWindow::showEvent(QShowEvent* event) {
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

void ScreenshotLibraryWindow::closeEvent(QCloseEvent* event) {
    joinThumbWorker();
    QWidget::closeEvent(event);
}

void ScreenshotLibraryWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange) {
        applyTheme();
        m_cardCache.clear();
        populateGrid();
    }
}

void ScreenshotLibraryWindow::applyTheme() {
    if (m_applyingTheme)
        return;
    const QScopedValueRollback guard(m_applyingTheme, true);

    const auto mode = themeModeOf(this);
    const QColor bg      = janus::uikit::tokenColor(janus::plugin::ThemeToken::Surface, mode);
    const QColor surface = janus::uikit::tokenColor(janus::plugin::ThemeToken::SurfaceRaised, mode);
    const QColor text    = janus::uikit::tokenColor(janus::plugin::ThemeToken::Text, mode);
    const QColor muted   = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted, mode);
    const QColor border  = janus::uikit::tokenColor(janus::plugin::ThemeToken::Hairline, mode);
    const QColor accent  = janus::uikit::tokenColor(janus::plugin::ThemeToken::AccentCyan, mode);
    const QColor accSoft(accent.red(), accent.green(), accent.blue(),
                         mode == janus::plugin::ThemeMode::Dark ? 52 : 34);

    if (m_refreshBtn)
        m_refreshBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("refresh"), text, 16));
    if (m_pinnedOnlyBtn)
        m_pinnedOnlyBtn->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("favorite"), accent, 15));

    const QString qss = QStringLiteral(
        "QWidget#screenshotLibraryWindow { background:%1; color:%3; }"
        "QLineEdit#shotSearchEdit, QComboBox#shotAppCombo, QComboBox#shotFormatCombo {"
        " background:%2; color:%3; border:1px solid %5; border-radius:6px; padding:5px 10px; }"
        "QLineEdit#shotSearchEdit:focus { border-color:%6; }"
        "QToolButton#shotPinnedOnlyBtn, QToolButton#shotRefreshBtn {"
        " background:%2; color:%3; border:1px solid %5; border-radius:6px; padding:5px 10px; }"
        "QToolButton#shotPinnedOnlyBtn:checked {"
        " background:%7; color:%6; border-color:%6; font-weight:600; }"
        "QListWidget#shotTimelineGrid {"
        " background:%2; color:%3; border:1px solid %5; border-radius:8px; padding:8px; }"
        "QListWidget#shotTimelineGrid::item {"
        " border-radius:8px; padding:6px; color:%3; }"
        "QListWidget#shotTimelineGrid::item:selected {"
        " background:%7; color:%6; }"
        "QLabel#shotEmptyLabel { color:%4; font-size:14px; }"
        "QLabel#shotSummaryLabel { color:%4; }"
        "QPushButton { background:%2; color:%3; border:1px solid %5; border-radius:6px; padding:5px 12px; }"
        "QPushButton:hover { border-color:%6; }"
        "QPushButton:disabled { color:%4; }")
        .arg(bg.name(), surface.name(), text.name(), muted.name(),
             border.name(), accent.name(), accSoft.name(QColor::HexArgb));

    if (styleSheet() != qss)
        setStyleSheet(qss);
}

}  // namespace janus::ui
