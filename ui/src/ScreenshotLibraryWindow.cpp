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
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/VectorAnnotationDoc.h"

#include <QAbstractItemView>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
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
#include <QMouseEvent>
#include <QHelpEvent>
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
#include <QTimeZone>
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

QString timelinePrefixFromLocal(const QDateTime& dt, const QDate& today, bool isPinned) {
    if (!dt.isValid())
        return isPinned ? qtTrId("置顶") : QString();

    const QDate date = dt.date();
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
    if (!rec.annotationJson.trimmed().isEmpty()) {
        drawBadgePill(p, rightCursor, 6, qtTrId("标注"),
                      QColor(186, 82, 24, 224), QColor(255, 248, 242), &rightCursor);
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
        setTextElideMode(Qt::ElideRight);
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
        if (event->key() == Qt::Key_T && event->modifiers() == Qt::NoModifier) {
            m_owner->pinSelectedRecord();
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

    bool viewportEvent(QEvent* event) override {
        if (event && event->type() == QEvent::ToolTip && m_owner) {
            auto* he = static_cast<QHelpEvent*>(event);
            if (QListWidgetItem* item = itemAt(he->pos())) {
                if (item->toolTip().isEmpty()) {
                    const qint64 recId = item->data(kRoleRecordId).toLongLong();
                    for (const auto& rec : m_owner->visibleRecords()) {
                        if (rec.id == recId) {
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
                            break;
                        }
                    }
                }
            }
        }
        return QListWidget::viewportEvent(event);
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
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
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

    m_floatPinBtn = new QPushButton(qtTrId("转为贴图"), this);
    m_floatPinBtn->setObjectName(QStringLiteral("shotFloatPinBtn"));
    m_floatPinBtn->setAccessibleName(qtTrId("将选中截屏转为桌面置顶贴图"));
    m_floatPinBtn->setEnabled(false);

    m_editAnnotationBtn = new QPushButton(qtTrId("编辑标注…"), this);
    m_editAnnotationBtn->setObjectName(QStringLiteral("shotEditAnnotationBtn"));
    m_editAnnotationBtn->setAccessibleName(qtTrId("非破坏性二次编辑选中截屏的矢量标注"));
    m_editAnnotationBtn->setEnabled(false);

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
    footer->addWidget(m_floatPinBtn);
    footer->addWidget(m_editAnnotationBtn);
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

    connect(m_floatPinBtn, &QPushButton::clicked, this, [this] { pinSelectedRecord(); });
    connect(m_editAnnotationBtn, &QPushButton::clicked,
            this, &ScreenshotLibraryWindow::openInlineAnnotationEditorForSelected);
    connect(m_pinBtn, &QPushButton::clicked, this, [this] { togglePinSelected(); });
    connect(m_copyPngBtn, &QPushButton::clicked, this, [this] { copySelectedToClipboard(); });
    connect(m_exportPngBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::promptExportSelected);
    connect(m_cleanupBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::onRunCleanupClicked);
    connect(m_openDirBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::openArchiveDirectory);
    connect(m_deleteBtn, &QPushButton::clicked, this, &ScreenshotLibraryWindow::promptDeleteSelected);

    if (m_ctx && m_ctx->eventBus()) {
        QPointer<ScreenshotLibraryWindow> self(this);
        const auto onRecordUpdated = [self](const QVariantMap& payload) {
            if (!self) return;
            const qint64 changedId = payload.value(QStringLiteral("id")).toLongLong();
            QMetaObject::invokeMethod(self.data(), [self, changedId] {
                if (!self) return;
                if (changedId > 0)
                    self->m_cardCache.remove(changedId);
                self->refreshLibrary();
            }, Qt::QueuedConnection);
        };
        m_archivedSub = m_ctx->eventBus()->subscribe(
            QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotArchived),
            onRecordUpdated);
        m_ocrIndexedSub = m_ctx->eventBus()->subscribe(
            QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotOcrIndexed),
            onRecordUpdated);
        m_syncChangedSub = m_ctx->eventBus()->subscribe(
            QString::fromUtf8(janus::uikit::screenshot_topics::kScreenshotSyncChanged),
            onRecordUpdated);
    }

    applyTheme();
    refreshLibrary();
}

ScreenshotLibraryWindow::~ScreenshotLibraryWindow() {
    if (m_ctx && m_ctx->eventBus()) {
        if (m_archivedSub != 0)
            m_ctx->eventBus()->unsubscribe(m_archivedSub);
        if (m_ocrIndexedSub != 0)
            m_ctx->eventBus()->unsubscribe(m_ocrIndexedSub);
        if (m_syncChangedSub != 0)
            m_ctx->eventBus()->unsubscribe(m_syncChangedSub);
        m_archivedSub = 0;
        m_ocrIndexedSub = 0;
        m_syncChangedSub = 0;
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
    QVector<janus::core::ScreenshotRecord> missingThumbs;
    missingThumbs.reserve(m_records.size());

    // F-C4: Cache the 16 possible placeholder QIcon states ({hasAnn} x {JXL,PNG} x {hasAlpha} x {isPinned})
    // and batch QListWidget updates so populating 1,000+ records takes < 15 ms on the GUI thread.
    std::array<QIcon, 16> placeholderCache;
    const auto placeholderFor = [&](const janus::core::ScreenshotRecord& rec) -> const QIcon& {
        const bool isPng = rec.format.compare(QStringLiteral("PNG"), Qt::CaseInsensitive) == 0;
        const bool hasAnn = !rec.annotationJson.trimmed().isEmpty();
        const size_t key = (hasAnn ? 8u : 0u) | (isPng ? 4u : 0u)
                         | (rec.hasAlpha ? 2u : 0u) | (rec.isPinned ? 1u : 0u);
        if (placeholderCache[key].isNull()) {
            placeholderCache[key] = QIcon(QPixmap::fromImage(renderCardPreview(rec, QImage(), dark)));
        }
        return placeholderCache[key];
    };

    m_grid->setUpdatesEnabled(false);
    QSignalBlocker gridSignalBlocker(m_grid);
    const auto restoreGridUpdates = qScopeGuard([this] { m_grid->setUpdatesEnabled(true); });

    const QTimeZone localTz = QTimeZone::systemTimeZone();
    const QDate today = QDateTime::currentDateTime(localTz).date();

    for (const auto& rec : std::as_const(m_records)) {
        const QDateTime localDt = QDateTime::fromMSecsSinceEpoch(rec.createdAt, localTz);
        const QString headTime = timelinePrefixFromLocal(localDt, today, rec.isPinned);
        const QString contextTitle = !rec.windowTitle.trimmed().isEmpty()
            ? rec.windowTitle.trimmed()
            : (!rec.sourceApp.trimmed().isEmpty() ? rec.sourceApp.trimmed()
                                                  : QFileInfo(rec.origPath).fileName());
        const QString rawLine1 = headTime.isEmpty()
            ? contextTitle
            : (headTime + QStringLiteral(" · ") + contextTitle);
        const QString line1 = (rawLine1.size() <= 26)
            ? rawLine1
            : (rawLine1.left(24) + QStringLiteral("…"));
        const QString line2 = QStringLiteral("%1×%2 · %3")
                                  .arg(rec.width)
                                  .arg(rec.height)
                                  .arg(formatBytes(rec.fileSize));

        auto* item = new QListWidgetItem(line1 + QLatin1Char('\n') + line2);
        item->setSizeHint(QSize(kCardGridW - 8, kCardGridH - 8));
        item->setData(kRoleRecordId, rec.id);
        item->setData(kRoleOrigPath, rec.origPath);
        item->setData(kRoleSha256, rec.sha256);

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
            m_grid->scrollToItem(item);
            return true;
        }
    }
    return false;
}

bool ScreenshotLibraryWindow::locateRecord(qint64 recordId, const QString& origPath) {
    auto trySelectVisible = [&]() -> bool {
        if (recordId > 0 && selectRecordById(recordId))
            return true;
        if (!origPath.trimmed().isEmpty() && m_grid) {
            const QString cleanTarget = janus::core::ScreenshotLibraryStore::normalizePath(origPath);
            for (int i = 0; i < m_grid->count(); ++i) {
                QListWidgetItem* item = m_grid->item(i);
                if (!item) continue;
                const QString itemOrig = janus::core::ScreenshotLibraryStore::normalizePath(
                    item->data(kRoleOrigPath).toString());
                if (itemOrig == cleanTarget) {
                    m_grid->clearSelection();
                    item->setSelected(true);
                    m_grid->setCurrentItem(item);
                    m_grid->scrollToItem(item);
                    return true;
                }
            }
        }
        return false;
    };

    if (trySelectVisible())
        return true;

    // Clear active filters and retry so locating from a PinWindow always finds the record.
    bool hadFilters = false;
    if (m_searchEdit && !m_searchEdit->text().isEmpty()) {
        const QSignalBlocker b(m_searchEdit);
        m_searchEdit->clear();
        hadFilters = true;
    }
    if (m_appCombo && m_appCombo->currentIndex() != 0) {
        const QSignalBlocker b(m_appCombo);
        m_appCombo->setCurrentIndex(0);
        hadFilters = true;
    }
    if (m_formatCombo && m_formatCombo->currentIndex() != 0) {
        const QSignalBlocker b(m_formatCombo);
        m_formatCombo->setCurrentIndex(0);
        hadFilters = true;
    }
    if (m_pinnedOnlyBtn && m_pinnedOnlyBtn->isChecked()) {
        const QSignalBlocker b(m_pinnedOnlyBtn);
        m_pinnedOnlyBtn->setChecked(false);
        hadFilters = true;
    }
    if (hadFilters)
        refreshLibrary();
    return trySelectVisible();
}

janus::uikit::PinWindow* ScreenshotLibraryWindow::pinSelectedRecord() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return nullptr;
    return janus::uikit::PinWindowManager::instance().pinLibraryRecord(
        sel.first(),
        databasePath(),
        libraryRootDir(),
        m_ctx ? m_ctx->config() : nullptr);
}

bool ScreenshotLibraryWindow::applyVectorAnnotationToRecord(
    qint64 id,
    const janus::uikit::VectorAnnotationDoc& doc,
    QString* errorOut) {
    janus::core::ScreenshotLibraryStore store(databasePath());
    if (!ensureStoreOpen(store, errorOut))
        return false;
    const auto rec = store.recordById(id, errorOut);
    if (!rec.has_value())
        return false;

    const QImage rawBase = janus::uikit::PngClipboardExporter::loadCompositedRgba(
        rec->origPath, QString{}, errorOut);
    if (rawBase.isNull())
        return false;

    const QString newJson = doc.isEmpty() ? QString{} : doc.toJson();
    const QImage composited = doc.isEmpty() ? rawBase : doc.flatten(rawBase);
    const QString stem = QFileInfo(rec->origPath).completeBaseName();
    const QString newThumb = janus::uikit::ScreenshotPostPipeline::generateThumbnailFile(
        composited, libraryRootDir(), stem);

    if (!store.updateAnnotation(id, newJson, newThumb, errorOut))
        return false;

    m_cardCache.remove(id);
    refreshLibrary();
    selectRecordById(id);

    if (m_ctx && m_ctx->eventBus()) {
        QVariantMap payload;
        payload.insert(QStringLiteral("id"), id);
        payload.insert(QStringLiteral("origPath"), rec->origPath);
        m_ctx->eventBus()->publish(
            QString::fromLatin1(janus::uikit::screenshot_topics::kScreenshotArchived), payload);
    }
    return true;
}

namespace {

class LibraryInlineVectorCanvas final : public QWidget {
public:
    LibraryInlineVectorCanvas(const QImage& rawBase,
                              janus::uikit::VectorAnnotationDoc* doc,
                              janus::uikit::InlineAnnotationBar* bar,
                              QWidget* parent = nullptr)
        : QWidget(parent), m_base(rawBase), m_doc(doc), m_bar(bar) {
        setObjectName(QStringLiteral("libraryInlineVectorCanvas"));
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(480, 320);
    }

    int selectedItemId() const noexcept { return m_selectedId; }
    void clearSelectedItem() {
        m_selectedId = -1;
        update();
    }

    QRect imageRectInWidget() const {
        if (m_base.isNull())
            return rect();
        const QRect avail = rect().adjusted(16, 16, -16, -16);
        const QSize scaled = m_base.size().scaled(avail.size(), Qt::KeepAspectRatio);
        return QRect(avail.center().x() - scaled.width() / 2,
                     avail.center().y() - scaled.height() / 2,
                     scaled.width(), scaled.height());
    }

    QPoint widgetToImage(const QPoint& pos) const {
        if (m_base.isNull())
            return {};
        const QRect ir = imageRectInWidget();
        if (ir.width() <= 0 || ir.height() <= 0)
            return {};
        const qreal rx = qreal(pos.x() - ir.left()) / qreal(ir.width());
        const qreal ry = qreal(pos.y() - ir.top()) / qreal(ir.height());
        return QPoint(std::clamp(int(std::lround(rx * (m_base.width() - 1))), 0, std::max(0, m_base.width() - 1)),
                      std::clamp(int(std::lround(ry * (m_base.height() - 1))), 0, std::max(0, m_base.height() - 1)));
    }

    void beginTextInput(const QPoint& imgPos,
                        int editItemId = -1,
                        const QString& initialText = {}) {
        commitPendingText();
        m_pendingTextImgPos = imgPos;
        m_editingTextId = editItemId;
        if (!m_textEdit) {
            m_textEdit = new QLineEdit(this);
            m_textEdit->setObjectName(QStringLiteral("libInlineTextEdit"));
            m_textEdit->installEventFilter(this);
            connect(m_textEdit, &QLineEdit::returnPressed, this, [this] { commitPendingText(); });
        }
        const QRect ir = imageRectInWidget();
        const int lx = ir.left() + qRound(double(imgPos.x()) / std::max(1, m_base.width()) * ir.width());
        const int ly = ir.top() + qRound(double(imgPos.y()) / std::max(1, m_base.height()) * ir.height());
        const int boxW = std::clamp(ir.width() - 8, 96, 220);
        m_textEdit->setGeometry(std::max(ir.left(), std::min(lx, ir.right() - boxW)),
                                std::clamp(ly - 14, ir.top(), std::max(ir.top(), ir.bottom() - 28)),
                                boxW, 28);
        m_textEdit->setText(initialText);
        if (!initialText.isEmpty())
            m_textEdit->selectAll();
        m_textEdit->show();
        m_textEdit->raise();
        m_textEdit->setFocus();
    }

    void commitPendingText() {
        if (!m_textEdit || !m_textEdit->isVisible())
            return;
        const int editingId = std::exchange(m_editingTextId, -1);
        const QString txt = m_textEdit->text().trimmed();
        m_textEdit->hide();
        if (!m_doc)
            return;
        if (editingId >= 0) {
            if (const auto* cur = m_doc->item(editingId)) {
                if (txt.isEmpty()) {
                    m_doc->removeItem(editingId);
                    if (m_selectedId == editingId)
                        m_selectedId = -1;
                } else {
                    auto next = *cur;
                    next.text = txt;
                    m_doc->updateItem(editingId, next);
                    m_selectedId = editingId;
                }
                if (m_bar)
                    m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
                update();
            }
            return;
        }
        if (txt.isEmpty())
            return;
        auto it = makeDraft({m_pendingTextImgPos});
        it.type = janus::uikit::VectorAnnotationType::Text;
        it.text = txt;
        m_selectedId = m_doc->addItem(it);
        if (m_bar)
            m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
        update();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_textEdit && event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                commitPendingText();
                setFocus();
                ke->accept();
                return true;
            }
            if (ke->key() == Qt::Key_Escape) {
                m_editingTextId = -1;
                m_textEdit->clear();
                m_textEdit->hide();
                setFocus();
                ke->accept();
                return true;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(22, 24, 29));
        if (m_base.isNull() || !m_doc)
            return;

        const QRect ir = imageRectInWidget();
        constexpr int cell = 10;
        for (int y = ir.top(); y <= ir.bottom(); y += cell) {
            for (int x = ir.left(); x <= ir.right(); x += cell) {
                const int w = std::min(cell, ir.right() - x + 1);
                const int h = std::min(cell, ir.bottom() - y + 1);
                const bool odd = (((x - ir.left()) / cell) + ((y - ir.top()) / cell)) & 1;
                p.fillRect(x, y, w, h, odd ? QColor(44, 48, 56) : QColor(34, 37, 44));
            }
        }

        janus::uikit::VectorAnnotationDoc preview = *m_doc;
        if (m_drawing && !m_path.isEmpty())
            preview.addItem(makeDraft(m_path));
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(ir, preview.flatten(m_base));

        if (m_selectedId >= 0) {
            p.save();
            p.translate(ir.topLeft());
            const qreal sx = qreal(ir.width()) / std::max(1, m_base.width());
            const qreal sy = qreal(ir.height()) / std::max(1, m_base.height());
            p.scale(sx, sy);
            m_doc->paintSelectionFrame(p, m_selectedId, 1.0 / std::max<qreal>(0.1, sx));
            p.restore();
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !m_doc)
            return;
        commitPendingText();
        const QPoint imgPos = widgetToImage(event->position().toPoint());
        const auto tool = m_bar ? m_bar->activeTool() : std::nullopt;

        if (!tool.has_value()) {
            m_selectedId = m_doc->hitTest(imgPos);
            if (m_bar)
                m_bar->syncStyleFromSelectedItem(m_doc->item(m_selectedId));
            if (m_selectedId >= 0) {
                m_moving = true;
                m_lastMoveImg = imgPos;
                m_activeMerge = m_mergeSeq++;
            }
            update();
            return;
        }
        if (*tool == janus::uikit::VectorAnnotationType::StepNumber) {
            auto it = makeDraft({imgPos});
            it.type = janus::uikit::VectorAnnotationType::StepNumber;
            it.number = m_doc->nextStepNumber();
            m_selectedId = m_doc->addItem(it);
            if (m_bar)
                m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
            update();
            return;
        }
        if (*tool == janus::uikit::VectorAnnotationType::Text) {
            beginTextInput(imgPos);
            return;
        }
        m_drawing = true;
        m_startImg = imgPos;
        m_path = {imgPos};
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (!m_doc)
            return;
        const QPoint imgPos = widgetToImage(event->position().toPoint());
        if (m_drawing) {
            const auto tool = m_bar ? m_bar->activeTool() : std::nullopt;
            if (tool.has_value()
                && (*tool == janus::uikit::VectorAnnotationType::Freehand
                    || *tool == janus::uikit::VectorAnnotationType::Highlight)) {
                if (m_path.isEmpty() || (imgPos - m_path.last()).manhattanLength() >= 2)
                    m_path.push_back(imgPos);
            } else {
                m_path = {m_startImg, imgPos};
            }
            update();
        } else if (m_moving && m_selectedId >= 0) {
            const QPoint delta = imgPos - m_lastMoveImg;
            if (!delta.isNull()) {
                m_doc->moveItem(m_selectedId, delta, m_activeMerge);
                m_lastMoveImg = imgPos;
                if (m_bar)
                    m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
                update();
            }
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !m_doc)
            return;
        if (m_drawing) {
            m_drawing = false;
            const QPoint imgPos = widgetToImage(event->position().toPoint());
            const auto tool = m_bar ? m_bar->activeTool() : std::nullopt;
            if (tool.has_value()
                && (*tool == janus::uikit::VectorAnnotationType::Freehand
                    || *tool == janus::uikit::VectorAnnotationType::Highlight)) {
                if (m_path.isEmpty() || m_path.last() != imgPos)
                    m_path.push_back(imgPos);
            } else {
                m_path = {m_startImg, imgPos};
            }
            if (m_path.size() > 2
                || (m_path.size() == 2 && (m_path[1] - m_path[0]).manhattanLength() >= 2)) {
                m_selectedId = m_doc->addItem(makeDraft(m_path));
                if (m_bar)
                    m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
            }
            m_path.clear();
            update();
        }
        m_moving = false;
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !m_doc)
            return;
        if (!m_bar || !m_bar->activeTool().has_value()) {
            const QPoint imgPos = widgetToImage(event->position().toPoint());
            const int hitId = m_doc->hitTest(imgPos);
            if (const auto* hitItem = m_doc->item(hitId);
                hitItem && hitItem->type == janus::uikit::VectorAnnotationType::Text) {
                m_moving = false;
                m_selectedId = hitId;
                beginTextInput(hitItem->points.value(0, imgPos), hitId, hitItem->text);
                event->accept();
                return;
            }
        }
        QWidget::mouseDoubleClickEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (!m_doc)
            return;
        if (m_textEdit && m_textEdit->isVisible()) {
            if (event->key() == Qt::Key_Escape) {
                m_editingTextId = -1;
                m_textEdit->clear();
                m_textEdit->hide();
                setFocus();
                event->accept();
                return;
            }
            QWidget::keyPressEvent(event);
            return;
        }
        if (event->matches(QKeySequence::Undo)) {
            m_doc->undo();
            if (m_selectedId >= 0 && !m_doc->item(m_selectedId))
                m_selectedId = -1;
            if (m_bar) {
                m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
                m_bar->syncStyleFromSelectedItem(m_doc->item(m_selectedId));
            }
            update();
            event->accept();
            return;
        }
        if (event->matches(QKeySequence::Redo)) {
            m_doc->redo();
            if (m_bar)
                m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
            update();
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
            && m_selectedId >= 0) {
            if (m_doc->removeItem(m_selectedId)) {
                m_selectedId = -1;
                if (m_bar) {
                    m_bar->setUndoRedoEnabled(m_doc->canUndo(), m_doc->canRedo());
                    m_bar->syncStyleFromSelectedItem(nullptr);
                }
                update();
            }
            event->accept();
            return;
        }
        if (event->modifiers() == Qt::NoModifier && m_bar) {
            using janus::uikit::VectorAnnotationType;
            std::optional<VectorAnnotationType> quickTool;
            bool matchedToolKey = true;
            switch (event->key()) {
            case Qt::Key_R: quickTool = VectorAnnotationType::Rect; break;
            case Qt::Key_O: quickTool = VectorAnnotationType::Ellipse; break;
            case Qt::Key_A: quickTool = VectorAnnotationType::Arrow; break;
            case Qt::Key_L: quickTool = VectorAnnotationType::Line; break;
            case Qt::Key_P: quickTool = VectorAnnotationType::Freehand; break;
            case Qt::Key_H: quickTool = VectorAnnotationType::Highlight; break;
            case Qt::Key_T: quickTool = VectorAnnotationType::Text; break;
            case Qt::Key_N: quickTool = VectorAnnotationType::StepNumber; break;
            case Qt::Key_M: quickTool = VectorAnnotationType::Mosaic; break;
            case Qt::Key_B: quickTool = VectorAnnotationType::GaussianBlur; break;
            case Qt::Key_V: quickTool = std::nullopt; break;
            default: matchedToolKey = false; break;
            }
            if (matchedToolKey) {
                m_bar->setActiveTool(quickTool);
                event->accept();
                return;
            }
        }
        QWidget::keyPressEvent(event);
    }

private:
    janus::uikit::VectorAnnotationItem makeDraft(const QVector<QPoint>& pts) const {
        using namespace janus::uikit;
        const VectorAnnotationType t = (m_bar && m_bar->activeTool().has_value())
            ? *m_bar->activeTool()
            : VectorAnnotationType::Rect;
        const VectorToolStyle st = m_bar ? m_bar->currentStyle() : VectorToolStyle::defaultForTool(t);
        VectorAnnotationItem it;
        it.type            = t;
        it.points          = pts;
        it.color           = st.color;
        it.lineWidth       = st.lineWidth;
        it.opacity         = st.opacity;
        it.fillMode        = st.fillMode;
        it.arrowCap        = st.arrowCap;
        it.fontPointSize   = st.fontPointSize;
        it.textBackplate   = st.textBackplate;
        it.blurStrength    = st.blurStrength;
        it.blurMode        = (t == VectorAnnotationType::Mosaic)
            ? VectorBlurMode::Mosaic
            : VectorBlurMode::Gaussian;
        it.smooth          = true;
        it.highlightStroke = (t == VectorAnnotationType::Highlight);
        return it;
    }

    QImage                              m_base;
    janus::uikit::VectorAnnotationDoc*  m_doc = nullptr;
    janus::uikit::InlineAnnotationBar*  m_bar = nullptr;
    QLineEdit*                          m_textEdit = nullptr;
    QPoint                              m_pendingTextImgPos;
    int                                 m_editingTextId = -1;
    bool                                m_drawing = false;
    bool                                m_moving = false;
    int                                 m_selectedId = -1;
    int                                 m_mergeSeq = 1;
    int                                 m_activeMerge = -1;
    QPoint                              m_startImg;
    QPoint                              m_lastMoveImg;
    QVector<QPoint>                     m_path;
};

}  // namespace

bool ScreenshotLibraryWindow::openInlineAnnotationEditorForSelected() {
    const auto sel = selectedRecords();
    if (sel.isEmpty())
        return false;
    const auto rec = sel.first();

    QString loadErr;
    const QImage rawBase = janus::uikit::PngClipboardExporter::loadCompositedRgba(
        rec.origPath, QString{}, &loadErr);
    if (rawBase.isNull()) {
        QMessageBox::warning(this, qtTrId("编辑标注失败"), loadErr);
        return false;
    }

    janus::uikit::VectorAnnotationDoc workingDoc;
    if (!rec.annotationJson.trimmed().isEmpty())
        workingDoc.fromJson(rec.annotationJson);

    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("screenshotLibraryAnnotationDialog"));
    dlg.setWindowTitle(qtTrId("继续编辑标注（无损图层）"));
    dlg.resize(880, 620);

    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(12, 10, 12, 12);
    lay->setSpacing(8);

    auto* bar = new janus::uikit::InlineAnnotationBar(&dlg, m_ctx ? m_ctx->config() : nullptr);
    bar->setActionVisible(janus::uikit::InlineBarAction::Pin, false);
    bar->setActionVisible(janus::uikit::InlineBarAction::OpenViewer, false);
    bar->setActionVisible(janus::uikit::InlineBarAction::Save, false);
    bar->setUndoRedoEnabled(workingDoc.canUndo(), workingDoc.canRedo());

    auto* canvas = new LibraryInlineVectorCanvas(rawBase, &workingDoc, bar, &dlg);
    lay->addWidget(canvas, 1);

    auto* barRow = new QHBoxLayout;
    auto* clearAllBtn = new QPushButton(qtTrId("清空全部标注"), &dlg);
    clearAllBtn->setObjectName(QStringLiteral("libAnnClearAllBtn"));
    clearAllBtn->setAutoDefault(false);
    clearAllBtn->setDefault(false);
    barRow->addWidget(clearAllBtn);
    barRow->addStretch(1);
    barRow->addWidget(bar);
    lay->addLayout(barRow);

    connect(clearAllBtn, &QPushButton::clicked, &dlg, [&] {
        canvas->commitPendingText();
        workingDoc.clearAll();
        canvas->clearSelectedItem();
        bar->setUndoRedoEnabled(workingDoc.canUndo(), workingDoc.canRedo());
        bar->syncStyleFromSelectedItem(nullptr);
        canvas->update();
    });
    connect(bar, &janus::uikit::InlineAnnotationBar::undoRequested, &dlg, [&] {
        canvas->commitPendingText();
        workingDoc.undo();
        bar->setUndoRedoEnabled(workingDoc.canUndo(), workingDoc.canRedo());
        canvas->update();
    });
    connect(bar, &janus::uikit::InlineAnnotationBar::redoRequested, &dlg, [&] {
        canvas->commitPendingText();
        workingDoc.redo();
        bar->setUndoRedoEnabled(workingDoc.canUndo(), workingDoc.canRedo());
        canvas->update();
    });
    connect(bar, &janus::uikit::InlineAnnotationBar::styleChanged, &dlg,
            [&](const janus::uikit::VectorToolStyle& style) {
                const int selId = canvas->selectedItemId();
                if (selId >= 0) {
                    if (const auto* cur = workingDoc.item(selId)) {
                        auto next = *cur;
                        if (next.type != janus::uikit::VectorAnnotationType::Mosaic
                            && next.type != janus::uikit::VectorAnnotationType::GaussianBlur) {
                            next.color = style.color;
                            next.opacity = style.opacity;
                        }
                        next.lineWidth     = style.lineWidth;
                        next.fillMode      = style.fillMode;
                        next.arrowCap      = style.arrowCap;
                        next.fontPointSize = style.fontPointSize;
                        next.textBackplate = style.textBackplate;
                        next.blurStrength  = style.blurStrength;
                        if (workingDoc.updateItem(selId, next)) {
                            bar->setUndoRedoEnabled(workingDoc.canUndo(), workingDoc.canRedo());
                            canvas->update();
                        }
                    }
                }
            });
    connect(bar, &janus::uikit::InlineAnnotationBar::actionTriggered, &dlg,
            [&](janus::uikit::InlineBarAction act) {
                canvas->commitPendingText();
                if (act == janus::uikit::InlineBarAction::CopyDone)
                    dlg.accept();
                else if (act == janus::uikit::InlineBarAction::Cancel)
                    dlg.reject();
            });

    if (dlg.exec() != QDialog::Accepted)
        return false;

    return applyVectorAnnotationToRecord(rec.id, workingDoc);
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

    QString activeOpenPath = (m_ctx && m_ctx->document() && m_ctx->document()->isOpen())
        ? m_ctx->document()->currentPath()
        : QString();
    if (!activeOpenPath.isEmpty()) {
        const QString mappedOrig =
            janus::uikit::ScreenshotPostPipeline::resolveArchivedOrigPathForOpenPath(activeOpenPath);
        if (!mappedOrig.isEmpty())
            activeOpenPath = mappedOrig;
    }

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
    if (m_floatPinBtn)       m_floatPinBtn->setEnabled(hasOne);
    if (m_editAnnotationBtn) {
        m_editAnnotationBtn->setEnabled(hasOne);
        m_editAnnotationBtn->setText(
            (hasOne && !sel.first().annotationJson.trimmed().isEmpty())
                ? qtTrId("继续编辑标注…")
                : qtTrId("编辑标注…"));
    }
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

    QAction* floatPinAct = menu.addAction(qtTrId("转为置顶贴图"));
    floatPinAct->setEnabled(sel.size() == 1);
    connect(floatPinAct, &QAction::triggered, this, [this] { pinSelectedRecord(); });

    QAction* editAnnAct = menu.addAction(
        (!sel.first().annotationJson.trimmed().isEmpty())
            ? qtTrId("继续编辑标注…")
            : qtTrId("编辑标注…"));
    editAnnAct->setEnabled(sel.size() == 1);
    connect(editAnnAct, &QAction::triggered,
            this, &ScreenshotLibraryWindow::openInlineAnnotationEditorForSelected);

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
