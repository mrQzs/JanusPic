#include <QCoreApplication>
#include "BatchDialog.h"
#include "BatchPreviewController.h"
#include "BatchRunCoordinator.h"
#include "BatchThumbLoader.h"
#include "BatchWatchCoordinator.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/JanusSlider.h"
#include "janus/uikit/ThemeTokens.h"

#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using batch_engine::Step;
using batch_engine::StepType;
using batch_internal::ItemState;
using batch_internal::QueueItem;
using batch_internal::WorkResult;
using batch_internal::WorkState;
using batch_internal::themeTone;

namespace {

constexpr int kStateRole = Qt::UserRole + 1;
constexpr int kRunRole = Qt::UserRole + 2;

class QueueDelegate final : public QStyledItemDelegate {
public:
    explicit QueueDelegate(QTreeWidget* view) : QStyledItemDelegate(view), m_view(view) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        return QSize(QStyledItemDelegate::sizeHint(option, index).width(), 38);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        using janus::plugin::ThemeToken;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect;
        const int highlight = index.siblingAtColumn(0).data(kRunRole).toInt();
        if (highlight == 1) p->fillRect(r, themeTone(ThemeToken::AccentCyanSoft));
        else if (highlight == 2) {
            const QColor danger = themeTone(ThemeToken::Danger);
            p->fillRect(r, QColor(danger.red(), danger.green(), danger.blue(), 28));
        } else if (option.state & QStyle::State_Selected) {
            p->fillRect(r, themeTone(ThemeToken::SurfaceHover));
        }
        p->setPen(themeTone(ThemeToken::Hairline));
        p->drawLine(r.bottomLeft(), r.bottomRight());
        const QColor faint = themeTone(ThemeToken::TextFaint);
        if (index.column() == 0) {
            int x = r.left() + 8;
            p->setFont(janus::plugin::monoFont(option.font, 10));
            p->setPen(faint);
            p->drawText(QRect(x, r.top(), 22, r.height()), Qt::AlignVCenter | Qt::AlignRight,
                        QString::number(index.row() + 1));
            x += 30;
            const QRect thumb(x, r.center().y() - 12, 32, 24);
            p->setPen(Qt::NoPen);
            p->setBrush(themeTone(ThemeToken::SurfaceSunken));
            p->drawRoundedRect(thumb, 3, 3);
            const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
            if (!icon.isNull()) {
                const QPixmap pm = icon.pixmap(QSize(32, 24), m_view->devicePixelRatioF());
                QSizeF s = QSizeF(pm.size()) / pm.devicePixelRatio();
                s.scale(QSizeF(32, 24), Qt::KeepAspectRatioByExpanding);
                QRectF target(QPointF(), s);
                target.moveCenter(QRectF(thumb).center());
                p->save();
                p->setClipRect(thumb);
                p->drawPixmap(target, pm, QRectF(QPointF(), QSizeF(pm.size())));
                p->restore();
            }
            x = thumb.right() + 9;
            QFont name = janus::plugin::monoFont(option.font, 12);
            if (highlight == 1) name.setWeight(QFont::DemiBold);
            p->setFont(name);
            p->setPen(themeTone(ThemeToken::Text));
            const QFontMetrics fm(name);
            p->drawText(QRect(x, r.top(), r.right() - x - 4, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        fm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, r.right() - x - 4));
        } else {
            const int state = index.siblingAtColumn(0).data(kStateRole).toInt();
            QColor c = faint;
            switch (state) {
            case 1: c = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, janus::plugin::themeMode()); break;
            case 2: c = themeTone(ThemeToken::Success); break;
            case 3: c = themeTone(ThemeToken::Danger); break;
            case 4: c = themeTone(ThemeToken::Warning); break;
            default: break;
            }
            const QPointF dot(r.left() + 8, r.center().y() + 0.5);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
            if (state == 1) {
                p->setPen(QPen(c, 2));
                p->setBrush(Qt::NoBrush);
                p->drawEllipse(dot, 4.5, 4.5);
            } else {
                p->drawEllipse(dot, 3.5, 3.5);
            }
            p->setFont(option.font);
            p->setPen(c);
            p->drawText(QRect(r.left() + 18, r.top(), r.width() - 18, r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft, index.data(Qt::DisplayRole).toString());
        }
        p->restore();
    }

private:
    QTreeWidget* m_view;
};

}  // namespace

BatchDialog::BatchDialog(janus::core::ICoreContext* ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("batchDialog"));
    setWindowTitle(qtTrId("批量处理"));
    janus::uikit::fitDialogToScreen(this, QSize(1440, 860), QSize(1100, 680));

    m_thumbLoader = new BatchThumbLoader(this);
    m_previewCtrl = new BatchPreviewController(this);
    m_run = new BatchRunCoordinator(this);
    m_watchCtrl = new BatchWatchCoordinator(m_run, this);

    Step resizeStep;   resizeStep.type = StepType::Resize;
    Step presetStep;   presetStep.type = StepType::ColorPreset;
    presetStep.presetName = qtTrId("暖色");
    Step wmStep;       wmStep.type = StepType::Watermark;
    m_steps = {resizeStep, presetStep, wmStep};

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildSourceBar());
    root->addWidget(m_watchCtrl->buildWatchBar(this));

    auto* bodyHost = new QWidget(this);
    bodyHost->setObjectName(QStringLiteral("batchBody"));
    bodyHost->setProperty("janusBatchBody", true);
    auto* body = new QHBoxLayout(bodyHost);
    body->setContentsMargins(12, 12, 12, 12);
    body->setSpacing(12);
    body->addWidget(buildQueueColumn(), /*stretch=*/5);
    body->addWidget(buildPipelineColumn(), /*stretch=*/6);
    m_rightStack = new QStackedWidget(this);
    m_rightStack->addWidget(buildOutputColumn());
    m_rightStack->addWidget(buildResultPage());
    m_rightStack->addWidget(m_watchCtrl->buildWatchPage(this));
    body->addWidget(m_rightStack, /*stretch=*/5);
    root->addWidget(bodyHost, /*stretch=*/1);
    root->addWidget(buildFooter());

    connect(m_thumbLoader, &BatchThumbLoader::requestTriggered,
            this, &BatchDialog::requestVisibleThumbnails);
    connect(m_queueList->verticalScrollBar(), &QScrollBar::valueChanged,
            m_thumbLoader, &BatchThumbLoader::schedule);
    connect(m_thumbLoader, &BatchThumbLoader::batchDecoded,
            this, [this](const QVector<QPair<QString, QImage>>& items) {
        for (const auto& [path, image] : items) {
            if (image.isNull()) continue;
            for (int i = 0; i < m_queue.size(); ++i) {
                if (m_queue[i].path == path) {
                    if (QTreeWidgetItem* row = m_queueList->topLevelItem(i))
                        row->setIcon(0, QIcon(QPixmap::fromImage(image)));
                }
            }
        }
    });
    connect(m_thumbLoader, &BatchThumbLoader::idleCheckRequested,
            this, &BatchDialog::checkCloseWhenIdle);

    connect(m_previewCtrl, &BatchPreviewController::updateRequested,
            this, &BatchDialog::updateEffectPreview);
    connect(m_previewCtrl, &BatchPreviewController::previewFinished,
            this, &BatchDialog::applyPreviewResult);
    connect(m_previewCtrl, &BatchPreviewController::idleCheckRequested,
            this, &BatchDialog::checkCloseWhenIdle);

    connect(m_run, &BatchRunCoordinator::workFinished,
            this, &BatchDialog::consumeResult);

    connect(m_watchCtrl, &BatchWatchCoordinator::stopRequested,
            this, &BatchDialog::stopWatch);
    connect(m_watchCtrl, &BatchWatchCoordinator::watchFailed,
            this, [this](const QString& reason) {
        m_statusText->setText(reason);
    });
    connect(m_watchCtrl, &BatchWatchCoordinator::footerStatusChanged,
            this, [this](const QString& text, janus::plugin::ThemeToken dotToken, bool clearEta) {
        m_statusText->setText(text);
        if (clearEta) m_etaText->clear();
        m_statusDot->setStyleSheet(
            QStringLiteral("background:%1;border-radius:5px;").arg(themeTone(dotToken).name()));
    });

    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        m_outDir->setText(cfg->get(QStringLiteral("batch/lastOutputDir"), QString()).toString());
    refreshPipelineList();
    refreshQueueFoot();
    refreshOutputValidity();
    refreshNamePreview();
}

BatchDialog::~BatchDialog() {
    if (m_run && m_run->running()) {
        m_run->markStopped();
        publishProgress();
    }
    if (m_run) m_run->cancelFlag();
    if (m_thumbLoader) m_thumbLoader->cancel();
    if (m_previewCtrl) m_previewCtrl->invalidate();
    if (m_run) m_run->disconnectWatchers();
    if (m_watchCtrl) m_watchCtrl->disconnectAndStop();
    if (m_previewCtrl) m_previewCtrl->disconnectWatchers();
    if (m_thumbLoader) m_thumbLoader->disconnectWatchers();
    if (m_run) m_run->clearPool();
    if (m_previewCtrl) m_previewCtrl->clearPool();
    if (m_thumbLoader) m_thumbLoader->clearPool();
    // 插件 DLL 可能紧接着卸载；不能让仍在执行其代码的 lambda 越过析构。
    if (m_run) m_run->waitForDone();
    if (m_previewCtrl) m_previewCtrl->waitForDone();
    if (m_thumbLoader) m_thumbLoader->waitForDone();
}

QWidget* BatchDialog::buildSourceBar() {
    m_sourceBar = new QFrame(this);
    m_sourceBar->setObjectName(QStringLiteral("batchSourceBar"));
    m_sourceBar->setProperty("janusSourceBar", true);
    auto* row = new QHBoxLayout(m_sourceBar);
    row->setContentsMargins(16, 8, 16, 8);
    row->setSpacing(12);
    m_sourceIcon = new QLabel(m_sourceBar);
    m_sourceIcon->setPixmap(janus::uikit::IconRepository::pixmap(
        QStringLiteral("layout-grid"),
        janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, janus::plugin::themeMode()), 16));
    auto* text = new QVBoxLayout;
    text->setSpacing(0);
    m_sourceTitle = new QLabel(m_sourceBar);
    QFont bold = m_sourceTitle->font();
    bold.setWeight(QFont::DemiBold);
    m_sourceTitle->setFont(bold);
    m_sourceSub = new QLabel(m_sourceBar);
    m_sourceSub->setProperty("janusRole", QStringLiteral("editSectionNote"));
    text->addWidget(m_sourceTitle);
    text->addWidget(m_sourceSub);
    m_sourceSeg = new janus::uikit::EditSegment({QString(), QString()},
                                                {QStringLiteral("batchSourceFolder"),
                                                 QStringLiteral("batchSourceSelection")},
                                                m_sourceBar);
    m_sourceSeg->setObjectName(QStringLiteral("batchSource"));
    m_sourceSeg->setAccessibleName(qtTrId("输入来源"));
    connect(m_sourceSeg, &janus::uikit::EditSegment::currentChanged, this, [this](int index) {
        if (m_run->running()) return;
        replaceQueue(index == 0 ? m_folderPaths : m_selectionPaths);
        const int total = int(m_folderPaths.size());
        if (index == 0) {
            m_sourceTitle->setText(qtTrId("输入：「%1」里的全部 %2 张").arg(m_folderName).arg(total));
            m_sourceSub->setText(QString());
        } else {
            m_sourceTitle->setText(qtTrId("输入：文件浏览里选中的 %1 张").arg(m_selectionPaths.size()));
            m_sourceSub->setText(qtTrId("只处理这 %1 张；「%2」里其余 %3 张不受影响。")
                                     .arg(m_selectionPaths.size()).arg(m_folderName)
                                     .arg(std::max(0, total - int(m_selectionPaths.size()))));
        }
        m_sourceSub->setVisible(!m_sourceSub->text().isEmpty());
    });
    row->addWidget(m_sourceIcon);
    row->addLayout(text, 1);
    row->addWidget(m_sourceSeg);
    m_sourceBar->hide();
    return m_sourceBar;
}

void BatchDialog::setSource(const QStringList& selection, const QStringList& folder,
                            const QString& folderName) {
    if (m_run->running() || selection.isEmpty()) return;
    m_selectionPaths = selection;
    m_folderPaths = folder.isEmpty() ? selection : folder;
    m_folderName = folderName;
    m_sourceSeg->button(0)->setText(qtTrId("当前文件夹 · %1").arg(m_folderPaths.size()));
    m_sourceSeg->button(1)->setText(qtTrId("浏览窗选中 · %1").arg(m_selectionPaths.size()));
    m_sourceSeg->setCurrent(1);
    emit m_sourceSeg->currentChanged(1);
    m_sourceBar->show();
}

QWidget* BatchDialog::buildQueueColumn() {
    QHBoxLayout* head = nullptr;
    QVBoxLayout* col = nullptr;
    QFrame* card = batch_internal::makeBatchColumnCard(this, qtTrId("任务队列"), &head, &col);
    m_queueCountBadge = batch_internal::makeBatchChipLabel(card, QStringLiteral("batchQueueCount"));
    head->addWidget(m_queueCountBadge);
    head->addStretch(1);
    m_addFiles = batch_internal::makeBatchFlatButton(qtTrId("添加…"), QStringLiteral("batchAddFiles"), card, true);
    connect(m_addFiles, &QPushButton::clicked, this, [this]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, qtTrId("添加到任务队列"), QString(),
            qtTrId("图片 (*.jpg *.jpeg *.png *.webp *.bmp *.gif *.tif "
                           "*.tiff *.arw *.cr2 *.cr3 *.nef *.dng *.orf *.raf "
                           "*.rw2)"));
        if (!files.isEmpty()) addFiles(files);
    });
    head->addWidget(m_addFiles);
    m_clearFiles = batch_internal::makeBatchFlatButton(qtTrId("清空"), QStringLiteral("batchClearFiles"), card, false);
    m_clearFiles->setToolTip(qtTrId("清空队列"));
    connect(m_clearFiles, &QPushButton::clicked, this, [this]() {
        if (m_run->running()) return;
        m_queue.clear();
        m_queueList->clear();
        refreshQueueFoot();
        refreshFooterIdle();
        showSettings();
        schedulePreview();
    });
    head->addWidget(m_clearFiles);

    m_queueList = new QTreeWidget(card);
    m_queueList->setObjectName(QStringLiteral("batchQueueList"));
    m_queueList->setHeaderLabels({qtTrId("文件"), qtTrId("状态")});
    m_queueList->setRootIsDecorated(false);
    m_queueList->setUniformRowHeights(true);
    m_queueList->setFrameShape(QFrame::NoFrame);
    m_queueList->setItemDelegate(new QueueDelegate(m_queueList));
    m_queueList->header()->setStretchLastSection(false);
    m_queueList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_queueList->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_queueList->header()->resizeSection(1, 96);
    connect(m_queueList, &QTreeWidget::currentItemChanged, this,
            [this]() { schedulePreview(); });
    col->addWidget(m_queueList, /*stretch=*/1);

    auto* foot = new QFrame(card);
    foot->setProperty("janusToolListFoot", true);
    foot->setFixedHeight(34);
    auto* footRow = new QHBoxLayout(foot);
    footRow->setContentsMargins(14, 0, 14, 0);
    m_queueFoot = new QLabel(foot);
    m_queueFoot->setObjectName(QStringLiteral("batchQueueFoot"));
    m_queueFoot->setProperty("janusRole", QStringLiteral("editSectionNote"));
    footRow->addWidget(m_queueFoot);
    col->addWidget(foot);
    return card;
}

QWidget* BatchDialog::buildPipelineColumn() {
    QHBoxLayout* head = nullptr;
    QVBoxLayout* col = nullptr;
    QFrame* card = batch_internal::makeBatchColumnCard(this, qtTrId("处理流水线"), &head, &col);
    m_pipeColumn = card;
    m_pipeBadge = batch_internal::makeBatchChipLabel(card, QStringLiteral("batchPipeBadge"));
    head->addWidget(m_pipeBadge);
    head->addStretch(1);

    m_presetBtn = new QToolButton(card);
    m_presetBtn->setObjectName(QStringLiteral("batchPresetBtn"));
    m_presetBtn->setProperty("janusMiniSel", true);
    m_presetBtn->setPopupMode(QToolButton::InstantPopup);
    m_presetBtn->setAccessibleName(qtTrId("流水线预设"));
    m_presetMenu = new QMenu(m_presetBtn);
    m_presetMenu->setToolTipsVisible(true);
    connect(m_presetMenu, &QMenu::aboutToShow, this, &BatchDialog::rebuildPresetMenu);
    m_presetBtn->setMenu(m_presetMenu);
    head->addWidget(m_presetBtn);
    auto* resetBtn = batch_internal::makeBatchFlatButton(qtTrId("重置"), QStringLiteral("batchResetPipe"), card, false);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        if (m_run->running()) return;
        m_steps.clear();
        m_presetName.clear();
        refreshPipelineList();
    });
    head->addWidget(resetBtn);

    m_presetWarn = new QFrame(card);
    m_presetWarn->setObjectName(QStringLiteral("batchPresetWarn"));
    m_presetWarn->setProperty("janusMsg", QStringLiteral("warning"));
    auto* warnRow = new QHBoxLayout(m_presetWarn);
    warnRow->setContentsMargins(12, 8, 12, 8);
    m_presetWarnText = new QLabel(m_presetWarn);
    m_presetWarnText->setWordWrap(true);
    m_presetWarnText->setToolTip(qtTrId("缺少的步骤已停用并标出；启用对应插件后重新载入，或另存为不含这些步骤的新版本。"));
    warnRow->addWidget(m_presetWarnText);
    m_presetWarn->hide();
    col->addWidget(m_presetWarn);

    m_pipeList = new QListWidget(card);
    m_pipeList->setObjectName(QStringLiteral("batchPipeList"));
    m_pipeList->setFrameShape(QFrame::NoFrame);
    m_pipeList->setProperty("janusToolListView", true);
    m_pipeList->setSelectionMode(QAbstractItemView::NoSelection);
    m_pipeList->setSpacing(4);
    auto* listWrap = new QVBoxLayout;
    listWrap->setContentsMargins(10, 8, 10, 4);
    listWrap->setSpacing(8);
    listWrap->addWidget(m_pipeList, /*stretch=*/1);

    m_addOp = new QPushButton(qtTrId("+ 添加操作"), card);
    m_addOp->setObjectName(QStringLiteral("batchAddOp"));
    m_addOp->setProperty("janusDashed", true);
    m_addOp->setAutoDefault(false);
    auto* menu = new QMenu(m_addOp);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
        for (QAction* act : menu->actions()) {
            const auto type = StepType(act->data().toInt());
            QString note = act->property("batchHint").toString();
            for (int i = 0; i < m_steps.size(); ++i)
                if (m_steps[i].type == type) { note = qtTrId("已在步骤 %1").arg(i + 1); break; }
            if (type == StepType::RemoveBackground && !services().matting)
                note = qtTrId("需要启用背景移除插件");
            act->setText(batch_engine::stepTitle(type) + QLatin1Char('\t') + note);
        }
    });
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
        QAction* act = menu->addAction(batch_engine::stepTitle(entry.type) + QLatin1Char('\t') + entry.hint);
        act->setData(int(entry.type));
        act->setProperty("batchHint", entry.hint);
        const StepType type = entry.type;
        connect(act, &QAction::triggered, this, [this, type]() { addStep(type); });
    }
    m_addOp->setMenu(menu);
    listWrap->addWidget(m_addOp, 0, Qt::AlignLeft);
    col->addLayout(listWrap, 1);

    auto* prev = new QFrame(card);
    prev->setProperty("janusToolListFoot", true);
    auto* prevRow = new QHBoxLayout(prev);
    prevRow->setContentsMargins(14, 10, 14, 14);
    prevRow->setSpacing(12);
    auto* prevLabel = new QLabel(qtTrId("效果预览（近似）"), prev);
    prevLabel->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_previewBefore = new QLabel(prev);
    m_previewBefore->setObjectName(QStringLiteral("batchPreviewBefore"));
    m_previewAfter = new QLabel(prev);
    m_previewAfter->setObjectName(QStringLiteral("batchPreviewAfter"));
    for (QLabel* l : {m_previewBefore, m_previewAfter}) {
        l->setAlignment(Qt::AlignCenter);
        l->setFixedSize(96, 72);
        l->setText(QStringLiteral("—"));
    }
    auto* arrow = new QLabel(QStringLiteral("→"), prev);
    arrow->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_previewInfo = new QLabel(prev);
    m_previewInfo->setObjectName(QStringLiteral("batchPreviewMeta"));
    m_previewInfo->setFont(janus::plugin::monoFont(font(), 11));
    m_previewInfo->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_previewInfo->setWordWrap(true);
    prevRow->addWidget(prevLabel);
    prevRow->addWidget(m_previewBefore);
    prevRow->addWidget(arrow);
    prevRow->addWidget(m_previewAfter);
    prevRow->addWidget(m_previewInfo, 1);
    col->addWidget(prev);
    return card;
}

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
        m_previewInfo->clear();
        return;
    }
    m_previewBefore->setText(qtTrId("加载中…"));
    m_previewAfter->setText(qtTrId("加载中…"));
    m_previewCtrl->startUpdate(
        m_queue[row].path,
        m_steps,
        services(),
        m_ctx ? m_ctx->imageSources() : nullptr);
}

void BatchDialog::applyPreviewResult(const batch_internal::PreviewResult& result,
                                     const QVector<Step>& steps) {
    if (m_closeWhenIdle && !m_run->running() && !m_previewCtrl->hasPending()) {
        checkCloseWhenIdle();
        return;
    }
    if (result.generation != m_previewCtrl->currentGeneration()) return;
    if (result.before.isNull()) {
        m_previewBefore->setText(qtTrId("无预览"));
        m_previewAfter->setText(qtTrId("无预览"));
        m_previewInfo->setText(QFileInfo(result.path).fileName());
        return;
    }
    m_previewCtrl->cacheMetadata(result.path, result.metadata);
    const QImage shownAfter = result.after.isNull() ? result.before : result.after;
    m_previewBefore->setPixmap(QPixmap::fromImage(result.before).scaled(
        m_previewBefore->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_previewAfter->setPixmap(QPixmap::fromImage(shownAfter).scaled(
        m_previewAfter->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));

    QString meta = QFileInfo(result.path).fileName();
    if (result.sourceSize.isValid()) {
        QSize out = result.sourceSize;
        bool known = true;
        for (const Step& s : steps) {
            if (!s.enabled) continue;
            if (s.type == StepType::Resize) {
                const int longEdge = std::max(out.width(), out.height());
                if (longEdge > s.longEdge || !s.noUpscale)
                    out = out.scaled(s.longEdge, s.longEdge, Qt::KeepAspectRatio);
            } else if (s.type == StepType::CropRatio || s.type == StepType::Frame
                       || s.type == StepType::RotateExif) {
                known = false;
            }
        }
        meta += QStringLiteral(" · %1 × %2").arg(result.sourceSize.width()).arg(result.sourceSize.height());
        if (known && out != result.sourceSize)
            meta += QStringLiteral(" → %1 × %2").arg(out.width()).arg(out.height());
    }
    m_previewInfo->setText(meta);
}

QWidget* BatchDialog::buildOutputColumn() {
    auto* panel = new janus::uikit::EditPanel(this);
    panel->setProperty("janusBatchCol", true);
    panel->setHeader(qtTrId("输出设置"));
    m_settingsPage = panel;

    auto* whereSec = new janus::uikit::EditSection(qtTrId("输出位置"), panel);
    auto* dirRow = new QHBoxLayout;
    dirRow->setContentsMargins(0, 0, 0, 0);
    m_outDir = new QLineEdit(whereSec);
    m_outDir->setObjectName(QStringLiteral("batchOutDir"));
    m_outDir->setPlaceholderText(qtTrId("未选择"));
    m_outDir->setFont(janus::plugin::monoFont(font(), 12));
    auto* browse = new QPushButton(qtTrId("浏览…"), whereSec);
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(
            this, qtTrId("选择输出位置"), m_outDir->text());
        if (!dir.isEmpty()) m_outDir->setText(dir);
    });
    connect(m_outDir, &QLineEdit::textChanged, this, [this]() { refreshOutputValidity(); });
    dirRow->addWidget(m_outDir, /*stretch=*/1);
    dirRow->addWidget(browse);
    whereSec->addRow(QString(), dirRow);
    m_outDirError = new QLabel(qtTrId("输出位置无效 · 请先选择输出文件夹"), whereSec);
    m_outDirError->setObjectName(QStringLiteral("batchOutDirError"));
    m_outDirError->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_outDirError->setProperty("janusTone", QStringLiteral("warning"));
    whereSec->addWidget(m_outDirError);
    m_keepSubdirs = new janus::uikit::EditSwitch(qtTrId("保留子目录结构"), whereSec);
    m_keepSubdirs->setObjectName(QStringLiteral("batchKeepSubdirs"));
    m_keepSubdirs->setToolTip(qtTrId("镜像源文件夹层级"));
    whereSec->addWidget(m_keepSubdirs);
    panel->addSection(whereSec);

    auto* nameSec = new janus::uikit::EditSection(qtTrId("命名规则"), panel);
    m_nameTemplate = new QLineEdit(QStringLiteral("{name}_web"), nameSec);
    m_nameTemplate->setObjectName(QStringLiteral("batchNameTemplate"));
    m_nameTemplate->setFont(janus::plugin::monoFont(font(), 12));
    nameSec->addRow(QString(), m_nameTemplate);
    auto* tokensHost = new QWidget(nameSec);
    auto* tokens = new janus::uikit::EditFlowLayout(tokensHost, 4, 4);
    for (const QString& token : {QStringLiteral("{name}"), QStringLiteral("{seq}"), QStringLiteral("{date}"),
                                 QStringLiteral("{wxh}"), QStringLiteral("{preset}")}) {
        QPushButton* chip = janus::uikit::makeEditChip(token, tokensHost);
        chip->setCheckable(false);
        chip->setFont(janus::plugin::monoFont(font(), 11));
        chip->setToolTip(qtTrId("插入到命名规则"));
        connect(chip, &QPushButton::clicked, this, [this, token]() { m_nameTemplate->insert(token); });
        tokens->addWidget(chip);
    }
    nameSec->addRow(QString(), tokensHost);
    m_namePreview = new QLabel(nameSec);
    m_namePreview->setObjectName(QStringLiteral("batchNamePreview"));
    m_namePreview->setFont(janus::plugin::monoFont(font(), 11));
    m_namePreview->setProperty("janusRole", QStringLiteral("editSectionNote"));
    nameSec->addWidget(m_namePreview);
    connect(m_nameTemplate, &QLineEdit::textChanged, this,
            [this]() { refreshNamePreview(); });
    panel->addSection(nameSec);

    auto* fmtSec = new janus::uikit::EditSection(qtTrId("导出格式"), panel);
    auto* fmtRow = new QHBoxLayout;
    fmtRow->setContentsMargins(0, 0, 0, 0);
    fmtRow->setSpacing(6);
    const struct { const char* id; QString title; QString sub; int q; } kFmts[] = {
        {"jpg",  QStringLiteral("JPG"),  qtTrId("通用"), 86},
        {"png",  QStringLiteral("PNG"),  qtTrId("无损"), 0},
        {"webp", QStringLiteral("WebP"), qtTrId("更小"), 82},
        {"avif", QStringLiteral("AVIF"), qtTrId("最小"), 60},
    };
    for (const auto& f : kFmts) {
        auto* card = new janus::uikit::EditCard(f.title, fmtSec);
        const QString id = QString::fromLatin1(f.id);
        const int q = f.q;
        card->setObjectName(QStringLiteral("batchFmt") + f.title);
        card->setCheckable(true);
        card->setAutoDefault(false);
        const bool writable = batch_engine::outputFormatWritable(id);
        card->setSubtitle(writable ? f.sub : qtTrId("本机不支持"), !writable);
        card->setEnabled(writable);
        if (!writable)
            card->setToolTip(qtTrId("本机 Qt 无 %1 编码插件").arg(f.title));
        connect(card, &QPushButton::clicked, this, [this, id, q]() {
            setFormat(id);
            if (q > 0) m_quality->setValue(q);
        });
        m_fmtCards.push_back(card);
        fmtRow->addWidget(card, 1);
    }
    m_fmtCards[0]->setChecked(true);
    fmtSec->addRow(QString(), fmtRow);

    m_qualityRow = new QWidget(fmtSec);
    auto* qRow = new QHBoxLayout(m_qualityRow);
    qRow->setContentsMargins(0, 0, 0, 0);
    auto* qLabel = new QLabel(qtTrId("质量"), m_qualityRow);
    qLabel->setProperty("janusRole", QStringLiteral("editRowLabel"));
    qLabel->setFixedWidth(40);
    m_quality = new janus::uikit::JanusSlider(Qt::Horizontal, m_qualityRow);
    m_quality->setObjectName(QStringLiteral("batchQuality"));
    m_quality->setRange(10, 100);
    m_quality->setValue(86);
    auto* qVal = new QLabel(QStringLiteral("86"), m_qualityRow);
    qVal->setFont(janus::plugin::monoFont(font(), 12));
    qVal->setMinimumWidth(28);
    connect(m_quality, &QSlider::valueChanged, qVal,
            [qVal](int v) { qVal->setText(QString::number(v)); });
    qRow->addWidget(qLabel);
    qRow->addWidget(m_quality, /*stretch=*/1);
    qRow->addWidget(qVal);
    fmtSec->addWidget(m_qualityRow);
    panel->addSection(fmtSec);

    auto* conflictSec = new janus::uikit::EditSection(qtTrId("同名冲突"), panel);
    m_conflictSeg = new janus::uikit::EditSegment({qtTrId("覆盖"), qtTrId("跳过"), qtTrId("自动改名")},
                                                  {QStringLiteral("batchConflict0"), QStringLiteral("batchConflict1"),
                                                   QStringLiteral("batchConflict2")},
                                                  conflictSec);
    m_conflictSeg->setObjectName(QStringLiteral("batchConflict"));
    m_conflictSeg->setCurrent(2);
    conflictSec->addRow(QString(), m_conflictSeg);
    panel->addSection(conflictSec);

    auto* moreSec = new janus::uikit::EditSection(qtTrId("其他选项"), panel);
    m_keepExif = new QCheckBox(qtTrId("保留 EXIF"), moreSec);
    m_keepExif->setObjectName(QStringLiteral("batchKeepExif"));
    m_keepExif->setChecked(true);
    m_keepExif->setToolTip(qtTrId("仅 JPG 输出：回填拍摄参数白名单"));
    m_stripGps = new QCheckBox(qtTrId("抹除 GPS 定位"), moreSec);
    m_stripGps->setObjectName(QStringLiteral("batchStripGps"));
    m_stripGps->setChecked(true);
    m_stripGps->setEnabled(false);
    m_stripGps->setToolTip(
        qtTrId("分享前移除位置隐私 · 拍摄参数白名单天然不含 GPS，恒生效"));
    m_toSrgb = new QCheckBox(qtTrId("转换至 sRGB"), moreSec);
    m_toSrgb->setObjectName(QStringLiteral("batchToSrgb"));
    m_openWhenDone = new QCheckBox(qtTrId("完成后打开输出文件夹"), moreSec);
    m_openWhenDone->setObjectName(QStringLiteral("batchOpenWhenDone"));
    m_openWhenDone->setChecked(true);
    for (QCheckBox* c : {m_keepExif, m_stripGps, m_toSrgb, m_openWhenDone}) moreSec->addWidget(c);
    panel->addSection(moreSec);
    return panel;
}

QWidget* BatchDialog::buildResultPage() {
    QHBoxLayout* head = nullptr;
    QVBoxLayout* col = nullptr;
    QFrame* card = batch_internal::makeBatchColumnCard(this, qtTrId("处理结果"), &head, &col);
    card->setObjectName(QStringLiteral("batchResult"));
    head->addStretch(1);
    auto* back = batch_internal::makeBatchFlatButton(qtTrId("输出设置"), QStringLiteral("batchBackToSettings"), card, true);
    connect(back, &QPushButton::clicked, this, &BatchDialog::showSettings);
    head->addWidget(back);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(14, 14, 14, 14);
    body->setSpacing(12);
    auto* kpis = new QHBoxLayout;
    kpis->setSpacing(8);
    const auto kpi = [&](const QString& name, const QString& toneName, const QString& label) {
        auto* tile = new QFrame(card);
        tile->setProperty("janusKpi", toneName);
        auto* lay = new QVBoxLayout(tile);
        lay->setContentsMargins(12, 10, 12, 10);
        lay->setSpacing(0);
        auto* n = new QLabel(QStringLiteral("0"), tile);
        n->setObjectName(name);
        n->setProperty("janusRole", QStringLiteral("kpiValue"));
        n->setFont(janus::plugin::monoFont(font(), 22));
        auto* l = new QLabel(label, tile);
        l->setProperty("janusRole", QStringLiteral("editSectionNote"));
        lay->addWidget(n);
        lay->addWidget(l);
        kpis->addWidget(tile, 1);
        return n;
    };
    m_kpiOk = kpi(QStringLiteral("batchKpiOk"), QStringLiteral("ok"), qtTrId("成功"));
    m_kpiSkip = kpi(QStringLiteral("batchKpiSkip"), QStringLiteral("skip"), qtTrId("跳过"));
    m_kpiFail = kpi(QStringLiteral("batchKpiFail"), QStringLiteral("fail"), qtTrId("失败"));
    body->addLayout(kpis);
    m_problems = new QLabel(card);
    m_problems->setObjectName(QStringLiteral("batchProblems"));
    m_problems->setWordWrap(true);
    m_problems->setTextFormat(Qt::RichText);
    m_problems->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    body->addWidget(m_problems);
    m_resultInfo = new QLabel(card);
    m_resultInfo->setObjectName(QStringLiteral("batchResultInfo"));
    m_resultInfo->setTextFormat(Qt::RichText);
    m_resultInfo->setWordWrap(true);
    body->addWidget(m_resultInfo);
    body->addStretch(1);
    auto* actions = new QHBoxLayout;
    auto* copy = new QPushButton(qtTrId("复制报告"), card);
    copy->setObjectName(QStringLiteral("batchCopyReport"));
    copy->setAutoDefault(false);
    connect(copy, &QPushButton::clicked, this, [this]() {
        QGuiApplication::clipboard()->setText(reportText());
    });
    auto* open = new QPushButton(qtTrId("打开输出文件夹"), card);
    open->setObjectName(QStringLiteral("batchOpenOutput"));
    open->setAutoDefault(false);
    connect(open, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_run->frozenSpec().dir));
    });
    actions->addWidget(copy);
    actions->addWidget(open);
    actions->addStretch(1);
    body->addLayout(actions);
    col->addLayout(body, 1);
    return card;
}

QWidget* BatchDialog::buildFooter() {
    auto* bar = new QFrame(this);
    bar->setProperty("janusEditFooter", true);
    bar->setFixedHeight(64);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(16, 0, 16, 0);
    lay->setSpacing(12);

    m_statusDot = new QLabel(bar);
    m_statusDot->setObjectName(QStringLiteral("batchStatusDot"));
    m_statusDot->setFixedSize(10, 10);
    auto* mid = new QVBoxLayout;
    mid->setSpacing(5);
    auto* line = new QHBoxLayout;
    line->setSpacing(12);
    m_statusText = new QLabel(bar);
    m_statusText->setObjectName(QStringLiteral("batchStatusText"));
    QFont bold = m_statusText->font();
    bold.setWeight(QFont::DemiBold);
    m_statusText->setFont(bold);
    m_etaText = new QLabel(bar);
    m_etaText->setObjectName(QStringLiteral("batchEta"));
    m_etaText->setFont(janus::plugin::monoFont(font(), 12));
    m_etaText->setProperty("janusRole", QStringLiteral("editSectionNote"));
    line->addWidget(m_statusText);
    line->addWidget(m_etaText, 1);
    m_progress = new QProgressBar(bar);
    m_progress->setObjectName(QStringLiteral("batchProgress"));
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(4);
    m_progress->setMaximumWidth(760);
    mid->addLayout(line);
    mid->addWidget(m_progress);

    m_cancelBtn = new QPushButton(qtTrId("关闭"), bar);
    m_cancelBtn->setObjectName(QStringLiteral("batchCancel"));
    m_cancelBtn->setAutoDefault(false);
    m_cancelBtn->setMinimumHeight(36);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() {
        if (m_run->running()) cancelRun();
        else reject();
    });

    m_startBtn = new QPushButton(bar);
    m_startBtn->setObjectName(QStringLiteral("batchStart"));
    m_startBtn->setDefault(true);
    m_startBtn->setProperty("janusPrimary", true);
    m_startBtn->setMinimumHeight(36);
    connect(m_startBtn, &QPushButton::clicked, this,
            [this]() { startProcessing(); });

    m_watchBtn = new QPushButton(qtTrId("监控文件夹…"), bar);
    m_watchBtn->setObjectName(QStringLiteral("batchWatch"));
    m_watchBtn->setAutoDefault(false);
    m_watchBtn->setMinimumHeight(36);
    connect(m_watchBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("选择要监控的文件夹"));
        if (!dir.isEmpty()) startWatch(dir);
    });

    lay->addWidget(m_statusDot);
    lay->addLayout(mid, 1);
    lay->addWidget(m_watchBtn);
    lay->addWidget(m_cancelBtn);
    lay->addWidget(m_startBtn);
    return bar;
}

void BatchDialog::addFiles(const QStringList& paths) {
    if (m_run->running()) return;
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
        row->setData(0, kStateRole, 0);
        const QImage thumb = m_thumbLoader->cached(path);
        if (!thumb.isNull()) row->setIcon(0, QIcon(QPixmap::fromImage(thumb)));
    }
    refreshQueueFoot();
    refreshFooterIdle();
    showSettings();
    schedulePreview();
    m_thumbLoader->schedule();
}

void BatchDialog::replaceQueue(const QStringList& paths) {
    if (m_run->running()) return;
    m_queue.clear();
    m_queueList->clear();
    addFiles(paths);
}

void BatchDialog::requestVisibleThumbnails() {
    m_thumbLoader->requestVisible(
        m_queueList, m_queue,
        m_ctx ? m_ctx->imageSources() : nullptr,
        m_closeWhenIdle);
}

void BatchDialog::setOutputDir(const QString& dir) { m_outDir->setText(dir); }
int  BatchDialog::queueCount() const { return int(m_queue.size()); }

void BatchDialog::refreshQueueFoot() {
    m_queueCountBadge->setText(QString::number(m_queue.size()));
    qint64 total = 0;
    for (const QueueItem& q : m_queue) total += q.bytes;
    m_queueFoot->setText(qtTrId("共 %1 张 · 约 %2")
                             .arg(m_queue.size())
                             .arg(batch_internal::formatBatchBytes(total)));
}

void BatchDialog::refreshQueueRow(int index) {
    QTreeWidgetItem* row = m_queueList->topLevelItem(index);
    if (!row || index >= m_queue.size()) return;
    const QueueItem& q = m_queue[index];
    int state = 0;
    switch (q.state) {
    case ItemState::Wait:      row->setText(1, qtTrId("等待")); state = 0; break;
    case ItemState::Run:       row->setText(1, qtTrId("处理中")); state = 1; break;
    case ItemState::Done:      row->setText(1, qtTrId("完成")); state = 2; break;
    case ItemState::Err:       row->setText(1, qtTrId("失败")); state = 3; break;
    case ItemState::Skip:      row->setText(1, qtTrId("跳过")); state = 4; break;
    case ItemState::Cancelled: row->setText(1, qtTrId("已取消")); state = 5; break;
    }
    row->setData(0, kStateRole, state);
    row->setData(0, kRunRole, q.state == ItemState::Run ? 1 : (q.state == ItemState::Err && !m_run->running() ? 2 : 0));
    const QString tip = q.detail.isEmpty() ? q.path : q.path + QLatin1Char('\n') + q.detail;
    row->setToolTip(0, tip);
    row->setToolTip(1, q.detail);
}

void BatchDialog::refreshPipelineList() {
    m_pipeList->clear();
    const QList<int> missing = batch_engine::unavailableSteps(m_steps, services());
    for (int i = 0; i < m_steps.size(); ++i) {
        const Step& s = m_steps[i];
        auto* item = new QListWidgetItem(m_pipeList);
        item->setText(batch_engine::stepTitle(s.type));
        auto* card = new QFrame(m_pipeList);
        card->setObjectName(QStringLiteral("batchStepCard%1").arg(i));
        card->setProperty("janusBatchStep", missing.contains(i) ? QStringLiteral("missing")
                                            : s.enabled ? QStringLiteral("on") : QStringLiteral("off"));
        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(10, 6, 6, 6);
        row->setSpacing(10);
        auto* icon = new QLabel(card);
        icon->setFixedSize(30, 30);
        icon->setAlignment(Qt::AlignCenter);
        icon->setProperty("janusRole", QStringLiteral("batchStepIcon"));
        icon->setPixmap(janus::uikit::IconRepository::pixmap(
            batch_internal::stepIconName(s.type),
            janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, janus::plugin::themeMode()), 16));
        auto* text = new QVBoxLayout;
        text->setSpacing(0);
        auto* name = new QLabel(QStringLiteral("<b>%1</b> <span style=\"font-size:11px\">· %2</span>")
                                    .arg(batch_engine::stepTitle(s.type).toHtmlEscaped(),
                                         qtTrId("步骤 %1").arg(i + 1).toHtmlEscaped()), card);
        name->setTextFormat(Qt::RichText);
        auto* sub = new QLabel(missing.contains(i) ? qtTrId("所需插件未启用 · 已停用") : batch_engine::stepSummary(s), card);
        sub->setProperty("janusRole", QStringLiteral("editSectionNote"));
        if (missing.contains(i)) sub->setProperty("janusTone", QStringLiteral("warning"));
        sub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        text->addWidget(name);
        text->addWidget(sub);
        auto* sw = new janus::uikit::EditSwitch(QString(), card);
        sw->setObjectName(QStringLiteral("batchStepToggle%1").arg(i));
        sw->setAccessibleName(qtTrId("停用 / 启用"));
        sw->setToolTip(qtTrId("停用 / 启用"));
        sw->setChecked(s.enabled);
        connect(sw, &QCheckBox::toggled, this, [this, i](bool on) {
            if (m_run->running() || i >= m_steps.size()) return;
            m_steps[i].enabled = on;
            QTimer::singleShot(0, this, [this] { refreshPipelineList(); });
        });
        const auto tool = [&](const QString& glyph, const QString& id, const QString& tip, bool enabled) {
            auto* b = new QToolButton(card);
            b->setObjectName(id);
            b->setAutoRaise(true);
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            b->setEnabled(enabled);
            if (glyph == QLatin1String("trash")) {
                b->setIcon(QIcon(janus::uikit::IconRepository::pixmap(
                    QStringLiteral("trash"), themeTone(janus::plugin::ThemeToken::TextMuted), 14)));
            } else {
                b->setText(glyph);
            }
            return b;
        };
        auto* up = tool(QStringLiteral("↑"), QStringLiteral("batchStepUp%1").arg(i), qtTrId("上移"), i > 0);
        auto* down = tool(QStringLiteral("↓"), QStringLiteral("batchStepDown%1").arg(i), qtTrId("下移"),
                          i + 1 < m_steps.size());
        auto* del = tool(QStringLiteral("trash"), QStringLiteral("batchStepRemove%1").arg(i), qtTrId("删除"), true);
        connect(up, &QToolButton::clicked, this, [this, i] { moveStep(i, -1); });
        connect(down, &QToolButton::clicked, this, [this, i] { moveStep(i, 1); });
        connect(del, &QToolButton::clicked, this, [this, i] {
            if (m_run->running() || i >= m_steps.size()) return;
            m_steps.removeAt(i);
            QTimer::singleShot(0, this, [this] { refreshPipelineList(); });
        });
        row->addWidget(icon);
        row->addLayout(text, 1);
        row->addWidget(sw);
        row->addWidget(up);
        row->addWidget(down);
        row->addWidget(del);
        item->setSizeHint(QSize(0, 56));
        m_pipeList->setItemWidget(item, card);
    }
    m_pipeBadge->setText(qtTrId("%1 步").arg(m_steps.size()));
    refreshPresetUi();
    refreshFooterIdle();
    showSettings();
    schedulePreview();
}

void BatchDialog::moveStep(int index, int delta) {
    const int j = index + delta;
    if (m_run->running() || index < 0 || j < 0 || index >= m_steps.size() || j >= m_steps.size()) return;
    std::swap(m_steps[index], m_steps[j]);
    QTimer::singleShot(0, this, [this] { refreshPipelineList(); });
}

void BatchDialog::schedulePreview() {
    if (m_previewCtrl) m_previewCtrl->schedule(m_closeWhenIdle);
}

void BatchDialog::refreshNamePreview() {
    const QString base = m_queue.isEmpty()
        ? QStringLiteral("harbour_sunrise_07")
        : QFileInfo(m_queue.first().path).completeBaseName();
    const QString name = batch_engine::renderName(
        m_nameTemplate->text(), base, 1, QDate::currentDate(),
        QSize(2048, 1365), m_presetName.isEmpty() ? QStringLiteral("web") : m_presetName);
    m_namePreview->setText(qtTrId("预览：%1 → %2.%3").arg(base, name, m_fmt));
}

void BatchDialog::refreshOutputValidity() {
    const bool invalid = m_outDir->text().trimmed().isEmpty();
    m_outDir->setProperty("janusInvalid", invalid);
    m_outDir->style()->unpolish(m_outDir);
    m_outDir->style()->polish(m_outDir);
    m_outDirError->setVisible(invalid);
    refreshFooterIdle();
}

void BatchDialog::refreshFooterIdle() {
    if (m_run->running()) return;
    const bool invalid = m_outDir && m_outDir->text().trimmed().isEmpty();
    const bool ran = m_run->okCount() + m_run->failCount() + m_run->skipCount() > 0;
    if (!ran || invalid) {
        const QColor dot = invalid ? themeTone(janus::plugin::ThemeToken::Danger)
                                   : themeTone(janus::plugin::ThemeToken::Success);
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;").arg(dot.name()));
        m_statusText->setText(invalid ? qtTrId("输出位置无效 · 请先选择输出文件夹")
                                      : qtTrId("就绪 · %1 张待处理").arg(m_queue.size()));
        qint64 total = 0;
        for (const QueueItem& q : m_queue) total += q.bytes;
        m_etaText->setText(invalid || m_queue.isEmpty()
            ? QString()
            : qtTrId("约 %1 · 输出 %2 到 %3").arg(batch_internal::formatBatchBytes(total), m_fmt.toUpper(),
                                                   QDir::toNativeSeparators(m_outDir->text())));
        m_progress->setRange(0, std::max(1, int(m_queue.size())));
        m_progress->setValue(0);
    }
    m_startBtn->setText(ran ? qtTrId("重新开始") : qtTrId("开始处理 %1 张").arg(m_queue.size()));
    m_startBtn->setEnabled(!m_queue.isEmpty() && !invalid);
    m_cancelBtn->setText(qtTrId("关闭"));
}

void BatchDialog::setFormat(const QString& id) {
    m_fmt = id;
    const QStringList order{QStringLiteral("jpg"), QStringLiteral("png"),
                            QStringLiteral("webp"), QStringLiteral("avif")};
    for (int k = 0; k < m_fmtCards.size(); ++k)
        m_fmtCards[k]->setChecked(order[k] == id);
    m_qualityRow->setVisible(id != QStringLiteral("png"));
    refreshNamePreview();
    refreshFooterIdle();
}

void BatchDialog::addStep(StepType type) {
    if (m_run->running()) return;
    Step s;
    s.type = type;
    if (type == StepType::ColorPreset) s.presetName = qtTrId("暖色");
    if (type == StepType::Filter) {
        s.presetName = qtTrId("黑白");
        s.strength = 0.7;
    }
    if (type == StepType::RemoveBackground) setFormat(QStringLiteral("png"));
    m_steps.push_back(s);
    refreshPipelineList();
}

batch_engine::OutputSpec BatchDialog::outputSpec() const {
    batch_engine::OutputSpec spec;
    spec.dir = m_outDir->text();
    spec.nameTemplate = m_nameTemplate->text();
    spec.format = m_fmt;
    spec.quality = m_quality->value();
    const int conflict = m_conflictSeg->current();
    spec.conflict = conflict == 0 ? batch_engine::Conflict::Overwrite
                  : conflict == 1 ? batch_engine::Conflict::Skip
                                  : batch_engine::Conflict::AutoRename;
    spec.keepExif = m_keepExif->isChecked();
    spec.toSrgb = m_toSrgb->isChecked();
    spec.openWhenDone = m_openWhenDone->isChecked();
    return spec;
}

QList<batch_engine::PipelinePreset> BatchDialog::storedPresets() const {
    QList<batch_engine::PipelinePreset> out;
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        for (const QVariant& v : cfg->get(QStringLiteral("plugins/batch/presets")).toList()) {
            if (const auto p = batch_engine::presetFromMap(v.toMap()); !p.name.isEmpty())
                out << p;
        }
    }
    return out;
}

void BatchDialog::storePresets(const QList<batch_engine::PipelinePreset>& presets) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg) return;
    QVariantList list;
    for (const auto& p : presets) list << batch_engine::presetToMap(p);
    cfg->set(QStringLiteral("plugins/batch/presets"), list);
}

bool BatchDialog::savePreset(const QString& rawName) {
    const QString name = rawName.trimmed();
    if (name.isEmpty() || m_run->running()) return false;
    auto list = storedPresets();
    batch_engine::PipelinePreset preset;
    preset.name = name;
    for (const auto& p : std::as_const(list)) {
        if (p.name == name) {
            preset.version = p.version + 1;
            preset.lastUsedCount = p.lastUsedCount;
        }
    }
    preset.updated = QDateTime::currentDateTime();
    preset.steps = m_steps;
    preset.output = outputSpec();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&name](const batch_engine::PipelinePreset& p) { return p.name == name; }),
               list.end());
    list.prepend(preset);
    storePresets(list);
    m_presetName = name;
    m_presetVersion = preset.version;
    refreshPresetUi();
    return true;
}

bool BatchDialog::loadPreset(const QString& name) {
    if (m_run->running()) return false;
    for (const auto& p : storedPresets()) {
        if (p.name != name) continue;
        m_steps = p.steps;
        for (int i : batch_engine::unavailableSteps(m_steps, services())) m_steps[i].enabled = false;
        applyOutputSettings(p.output);
        m_presetName = p.name;
        m_presetVersion = p.version;
        refreshPipelineList();
        refreshNamePreview();
        return true;
    }
    return false;
}

void BatchDialog::applyOutputSettings(const batch_engine::OutputSpec& spec) {
    m_nameTemplate->setText(spec.nameTemplate);
    setFormat(spec.format);
    m_quality->setValue(spec.quality);
    m_conflictSeg->setCurrent(spec.conflict == batch_engine::Conflict::Overwrite ? 0
                              : spec.conflict == batch_engine::Conflict::Skip    ? 1 : 2);
    m_keepExif->setChecked(spec.keepExif);
    m_toSrgb->setChecked(spec.toSrgb);
    m_openWhenDone->setChecked(spec.openWhenDone);
}

void BatchDialog::rebuildPresetMenu() {
    m_presetMenu->clear();
    const auto svc = services();
    for (const auto& p : storedPresets()) {
        QAction* act = m_presetMenu->addAction(qtTrId("%1 · v%2 · %3 步").arg(p.name).arg(p.version).arg(p.steps.size()));
        act->setCheckable(true);
        act->setChecked(p.name == m_presetName);
        const QList<int> missing = batch_engine::unavailableSteps(p.steps, svc);
        if (!missing.isEmpty()) {
            QStringList names;
            for (int i : missing) names << batch_engine::stepTitle(p.steps[i].type);
            act->setToolTip(qtTrId("缺少步骤：%1（所需插件未启用）").arg(names.join(QStringLiteral("、"))));
            act->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("alert"),
                                                            themeTone(janus::plugin::ThemeToken::Warning), 14));
        } else {
            const QString date = QLocale().toString(p.updated.date(), QStringLiteral("MM-dd"));
            act->setToolTip(p.lastUsedCount > 0 ? qtTrId("%1 更新 · 上次用于 %2 张").arg(date).arg(p.lastUsedCount)
                                                : qtTrId("%1 更新").arg(date));
        }
        const QString name = p.name;
        connect(act, &QAction::triggered, this, [this, name] { loadPreset(name); });
    }
    if (!m_presetMenu->isEmpty()) m_presetMenu->addSeparator();
    QAction* save = m_presetMenu->addAction(qtTrId("存为预设…"));
    save->setObjectName(QStringLiteral("batchPresetSave"));
    save->setEnabled(!m_run->running() && !m_steps.isEmpty());
    connect(save, &QAction::triggered, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, qtTrId("存为预设"), qtTrId("预设名称"),
                                                   QLineEdit::Normal, m_presetName, &ok);
        if (ok) savePreset(name);
    });
    if (!m_presetName.isEmpty()) {
        QAction* del = m_presetMenu->addAction(qtTrId("删除预设「%1」").arg(m_presetName));
        del->setObjectName(QStringLiteral("batchPresetDelete"));
        connect(del, &QAction::triggered, this, [this] {
            auto list = storedPresets();
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [this](const batch_engine::PipelinePreset& p) { return p.name == m_presetName; }),
                       list.end());
            storePresets(list);
            m_presetName.clear();
            refreshPipelineList();
        });
    }
}

void BatchDialog::refreshPresetUi() {
    if (!m_presetBtn) return;
    m_presetBtn->setText(m_presetName.isEmpty() ? qtTrId("预设")
                                                : qtTrId("%1 v%2").arg(m_presetName).arg(m_presetVersion));
    const int missing = m_presetName.isEmpty() ? 0 : int(batch_engine::unavailableSteps(m_steps, services()).size());
    m_presetWarnText->setText(qtTrId("已载入预设「%1 v%2」：%3 个步骤不可用")
                                  .arg(m_presetName).arg(m_presetVersion).arg(missing));
    m_presetWarn->setVisible(missing > 0);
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

void BatchDialog::showSettings() {
    if (m_rightStack && m_rightStack->currentIndex() != 0) m_rightStack->setCurrentIndex(0);
}

void BatchDialog::showResult() {
    m_kpiOk->setText(QString::number(m_run->okCount()));
    m_kpiSkip->setText(QString::number(m_run->skipCount()));
    m_kpiFail->setText(QString::number(m_run->failCount()));
    QStringList problems;
    qint64 outBytes = 0;
    int outFiles = 0;
    const QString danger = themeTone(janus::plugin::ThemeToken::Danger).name();
    const QString warning = themeTone(janus::plugin::ThemeToken::Warning).name();
    for (const QueueItem& q : std::as_const(m_queue)) {
        if (q.state == ItemState::Done && !q.output.isEmpty()) {
            ++outFiles;
            outBytes += QFileInfo(q.output).size();
        }
        if (q.state != ItemState::Err && q.state != ItemState::Skip) continue;
        if (problems.size() >= 6) continue;
        const bool err = q.state == ItemState::Err;
        problems << QStringLiteral(
            "<p style='margin:0 0 8px 0'><span style='color:%1'>●</span> "
            "<b style=\"font-family:'JetBrains Mono','Consolas'\">%2</b> "
            "<span style='color:%1'>%3</span><br>%4</p>")
            .arg(err ? danger : warning, QFileInfo(q.path).fileName().toHtmlEscaped(),
                 (err ? qtTrId("失败") : qtTrId("跳过")).toHtmlEscaped(),
                 (q.detail.isEmpty() ? QString() : q.detail).toHtmlEscaped());
    }
    m_problems->setText(problems.join(QString()));
    m_problems->setVisible(!problems.isEmpty());
    const qint64 secs = (m_run->lastRunMs() + 999) / 1000;
    m_resultInfo->setText(QStringLiteral(
        "<table cellspacing='0' cellpadding='2'>"
        "<tr><td style='padding-right:12px'>%1</td><td style=\"font-family:'JetBrains Mono','Consolas'\">%2</td></tr>"
        "<tr><td style='padding-right:12px'>%3</td><td>%4</td></tr>"
        "<tr><td style='padding-right:12px'>%5</td><td>%6</td></tr></table>")
        .arg(qtTrId("输出到").toHtmlEscaped(), QDir::toNativeSeparators(m_run->frozenSpec().dir).toHtmlEscaped(),
             qtTrId("用时").toHtmlEscaped(), qtTrId("%1 秒").arg(secs).toHtmlEscaped(),
             qtTrId("体积").toHtmlEscaped(),
             qtTrId("%1 个文件 · 共 %2").arg(outFiles).arg(batch_internal::formatBatchBytes(outBytes)).toHtmlEscaped()));
    m_rightStack->setCurrentIndex(1);
}

QString BatchDialog::reportText() const {
    QStringList lines;
    lines << qtTrId("完成 · %1 成功 · %2 跳过 · %3 失败")
                 .arg(m_run->okCount()).arg(m_run->skipCount()).arg(m_run->failCount());
    lines << qtTrId("输出到 %1").arg(QDir::toNativeSeparators(m_run->frozenSpec().dir));
    for (const QueueItem& q : m_queue) {
        if (q.state == ItemState::Err)
            lines << qtTrId("失败 · %1 · %2").arg(QFileInfo(q.path).fileName(), q.detail);
        else if (q.state == ItemState::Skip)
            lines << qtTrId("跳过 · %1 · %2").arg(QFileInfo(q.path).fileName(), q.detail);
    }
    return lines.join(QLatin1Char('\n'));
}

bool BatchDialog::prepareRun() {
    const auto outcome = m_run->prepareRun(m_ctx, m_steps, services(), outputSpec(), m_fmt);
    if (outcome.forcePngFormat) setFormat(QStringLiteral("png"));
    if (!outcome.ok) {
        m_statusText->setText(outcome.errorText);
        return false;
    }
    return true;
}

void BatchDialog::startProcessing() {
    if (m_run->running() || m_queue.isEmpty() || watching()) return;
    if (!prepareRun()) return;
    if (!m_presetName.isEmpty()) {
        auto list = storedPresets();
        for (auto& p : list)
            if (p.name == m_presetName) p.lastUsedCount = int(m_queue.size());
        storePresets(list);
    }
    showSettings();
    m_closeWhenIdle = false;

    const bool keepSubdirs = m_keepSubdirs->isChecked();
    QString commonRoot;
    if (keepSubdirs) {
        QVector<QString> dirs;
        dirs.reserve(m_queue.size());
        for (const QueueItem& q : m_queue)
            dirs.push_back(QFileInfo(q.path).absolutePath());
        commonRoot = batch_internal::commonRootOf(dirs);
    }

    for (QueueItem& q : m_queue) {
        q.state = ItemState::Wait;
        q.detail.clear();
        q.output.clear();
    }
    m_journal.beginRun(m_presetName, m_presetVersion, m_run->frozenSteps(), m_run->frozenSpec(),
                       keepSubdirs, m_queue, m_ctx);
    m_run->startBatch(keepSubdirs, commonRoot, m_presetName);
    for (int i = 0; i < m_queue.size(); ++i) refreshQueueRow(i);

    setEditingLocked(true);
    m_startBtn->setText(qtTrId("处理中…"));
    m_startBtn->setEnabled(false);
    m_cancelBtn->setText(qtTrId("取消"));
    m_cancelBtn->setEnabled(true);
    m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
        .arg(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, janus::plugin::themeMode()).name()));
    m_statusText->setText(qtTrId("正在处理（0 / %1）").arg(m_queue.size()));
    m_etaText->clear();
    m_progress->setRange(0, int(m_queue.size()));
    m_progress->setValue(0);
    QTimer::singleShot(0, this, [this]() { processNext(); });
}

void BatchDialog::processNext() {
    if (m_run->cancelRequested() || m_run->cursor() >= m_queue.size()) {
        finishRun();
        return;
    }
    const int index = m_run->advanceCursor();
    QueueItem& item = m_queue[index];
    item.state = ItemState::Run;
    refreshQueueRow(index);
    if (QTreeWidgetItem* row = m_queueList->topLevelItem(index)) m_queueList->scrollToItem(row);
    m_statusText->setText(qtTrId("正在处理 %1（%2 / %3）")
                              .arg(QFileInfo(item.path).fileName())
                              .arg(index + 1)
                              .arg(m_queue.size()));
    m_run->submitBatchItem(index, item.path);
    publishProgress();
}

void BatchDialog::consumeResult(const WorkResult& result) {
    if (!m_run->running() || result.index < 0 || result.index >= m_queue.size()) return;
    QueueItem& item = m_queue[result.index];
    item.detail = result.detail;
    item.output = result.output;
    switch (result.state) {
    case WorkState::Done:      item.state = ItemState::Done; break;
    case WorkState::Err:       item.state = ItemState::Err; break;
    case WorkState::Skip:      item.state = ItemState::Skip; break;
    case WorkState::Cancelled: item.state = ItemState::Cancelled; break;
    }
    m_run->recordOutcome(result, int(m_queue.size()));
    m_journal.recordResult(result.index, result.state, result.output, m_ctx);

    refreshQueueRow(result.index);
    m_progress->setValue(result.index + 1);
    if (m_run->runEtaSeconds() >= 0) {
        m_etaText->setText(qtTrId("剩余 ~%1s · %2%")
                               .arg(m_run->runEtaSeconds())
                               .arg(m_run->runDone() * 100 / int(m_queue.size())));
    }
    QTimer::singleShot(0, this, [this]() { processNext(); });
}

void BatchDialog::finishRun() {
    if (m_run->cancelRequested()) {
        for (int i = 0; i < m_queue.size(); ++i) {
            QueueItem& item = m_queue[i];
            if (item.state != ItemState::Wait && item.state != ItemState::Run) continue;
            item.state = ItemState::Cancelled;
            item.detail = qtTrId("未处理（任务已取消）");
        }
    }
    const qint64 elapsedMs = m_run->finishBatch();
    m_journal.clearJournal(m_ctx);
    publishProgress();
    for (int i = 0; i < m_queue.size(); ++i) refreshQueueRow(i);
    setEditingLocked(false);
    m_startBtn->setEnabled(true);
    m_startBtn->setText(qtTrId("重新开始"));
    m_cancelBtn->setText(qtTrId("关闭"));
    m_cancelBtn->setEnabled(true);
    const qint64 secs = (elapsedMs + 999) / 1000;
    if (m_run->cancelRequested()) {
        int untouched = 0;
        for (const QueueItem& q : std::as_const(m_queue))
            if (q.state == ItemState::Cancelled) ++untouched;
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
            .arg(themeTone(janus::plugin::ThemeToken::TextFaint).name()));
        m_statusText->setText(
            qtTrId("已取消 · %1 成功 · %2 跳过 · %3 失败 · %4 未处理")
                .arg(m_run->okCount()).arg(m_run->skipCount()).arg(m_run->failCount()).arg(untouched));
        m_etaText->setText(qtTrId("已完成的输出保留在 %1").arg(QDir::toNativeSeparators(m_run->frozenSpec().dir)));
    } else {
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
            .arg(themeTone(m_run->failCount() + m_run->skipCount() > 0
                               ? janus::plugin::ThemeToken::Warning
                               : janus::plugin::ThemeToken::Success).name()));
        m_statusText->setText(
            qtTrId("完成 · %1 成功 · %2 跳过 · %3 失败")
                .arg(m_run->okCount()).arg(m_run->skipCount()).arg(m_run->failCount()));
        m_etaText->setText(qtTrId("用时 %1 秒").arg(secs));
        m_progress->setValue(m_progress->maximum());
        showResult();
        if (m_run->frozenSpec().openWhenDone && m_run->okCount() > 0)
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_run->frozenSpec().dir));
    }
    checkCloseWhenIdle();
}

void BatchDialog::cancelRun() {
    if (!m_run->running() || m_run->cancelRequested()) return;
    m_run->requestCancel();
    m_cancelBtn->setText(qtTrId("取消中…"));
    m_cancelBtn->setEnabled(false);
    m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
        .arg(themeTone(janus::plugin::ThemeToken::Warning).name()));
    m_statusText->setText(qtTrId("正在取消…"));
    m_etaText->setText(qtTrId("已完成的输出会保留"));
}

void BatchDialog::checkCloseWhenIdle() {
    if (m_closeWhenIdle && !m_run->running()
        && !m_thumbLoader->hasPending() && !m_previewCtrl->hasPending()) {
        QTimer::singleShot(0, this, &QWidget::close);
    }
}

void BatchDialog::publishProgress() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;
    bus->publish(QString::fromUtf8(janus::core::topics::kTaskProgress), {
        {QStringLiteral("title"), qtTrId("批量处理")},
        {QStringLiteral("commandId"), QStringLiteral("com.janus.batch.dialog")},
        {QStringLiteral("running"), m_run->running()},
        {QStringLiteral("done"), m_run->runDone()},
        {QStringLiteral("total"), int(m_queue.size())},
        {QStringLiteral("current"), m_run->runCurrent()},
        {QStringLiteral("etaSeconds"), m_run->runEtaSeconds()},
    });
}

void BatchDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (m_run->running()) return;
    QTimer::singleShot(0, this, [this] {
        m_journal.offerRecoveryIfNeeded(
            this, m_ctx, m_run->running(),
            [this](const batch_engine::RunJournal& journal, const QStringList& paths) {
                resumeFrom(journal, paths);
            });
    });
}

void BatchDialog::resumeFrom(const batch_engine::RunJournal& journal, const QStringList& paths) {
    m_journal.clearJournal(m_ctx);
    m_steps = journal.steps;
    applyOutputSettings(journal.output);
    m_outDir->setText(journal.output.dir);
    m_keepSubdirs->setChecked(journal.keepSubdirs);
    m_presetName = journal.presetName;
    m_presetVersion = journal.presetVersion;
    replaceQueue(paths);
    refreshPipelineList();
    refreshOutputValidity();
    startProcessing();
}

void BatchDialog::setEditingLocked(bool locked) {
    m_pipeColumn->setEnabled(!locked);
    m_settingsPage->setEnabled(!locked);
    m_addFiles->setEnabled(!locked);
    m_clearFiles->setEnabled(!locked);
    if (m_sourceSeg) m_sourceSeg->setEnabled(!locked);
    if (m_watchBtn) m_watchBtn->setEnabled(!locked);
}

bool BatchDialog::watching() const {
    return m_watchCtrl && m_watchCtrl->watching();
}

void BatchDialog::setWatchStableMs(int ms) {
    if (m_watchCtrl) m_watchCtrl->setStableMs(ms);
}

bool BatchDialog::startWatch(const QString& dir) {
    if (m_run->running() || watching() || dir.isEmpty() || !prepareRun()) return false;
    if (!m_watchCtrl->beginWatch(dir, m_presetName)) return false;
    setEditingLocked(true);
    m_startBtn->setEnabled(false);
    m_rightStack->setCurrentWidget(m_watchCtrl->watchPage());
    return true;
}

void BatchDialog::stopWatch() {
    if (!watching()) return;
    m_watchCtrl->stopWatch();
    setEditingLocked(false);
    showSettings();
    refreshFooterIdle();
}

void BatchDialog::closeEvent(QCloseEvent* event) {
    stopWatch();
    if (m_run->running() || m_previewCtrl->hasPending() || m_thumbLoader->hasPending()) {
        m_closeWhenIdle = true;
        if (m_run->running()) cancelRun();
        m_thumbLoader->cancel();
        m_previewCtrl->invalidate();
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void BatchDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void BatchDialog::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });

    const auto mode = janus::plugin::themeMode();
    const QColor accentInk = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode);
    if (m_watchCtrl) m_watchCtrl->applyTheme(mode, m_statusDot);
    if (m_sourceIcon) {
        m_sourceIcon->setPixmap(janus::uikit::IconRepository::pixmap(QStringLiteral("layout-grid"), accentInk, 16));
    }
    if (m_run->running() && m_statusDot) {
        const QString runDot = QStringLiteral("background:%1;border-radius:5px;")
            .arg(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, mode).name());
        if (m_statusDot->styleSheet() != runDot) m_statusDot->setStyleSheet(runDot);
    }
    if (m_pipeList) {
        const QColor muted = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted, mode);
        for (int i = 0; i < m_pipeList->count() && i < m_steps.size(); ++i) {
            if (QWidget* card = m_pipeList->itemWidget(m_pipeList->item(i))) {
                for (QLabel* lbl : card->findChildren<QLabel*>()) {
                    if (lbl->property("janusRole").toString() == QLatin1String("batchStepIcon")) {
                        lbl->setPixmap(janus::uikit::IconRepository::pixmap(
                            batch_internal::stepIconName(m_steps.at(i).type), accentInk, 16));
                    }
                }
                if (auto* del = card->findChild<QToolButton*>(QStringLiteral("batchStepRemove%1").arg(i))) {
                    del->setIcon(QIcon(janus::uikit::IconRepository::pixmap(
                        QStringLiteral("trash"), muted, 14)));
                }
            }
        }
    }
    if (!m_run->running() && !watching() && m_statusDot) refreshFooterIdle();
    if (m_queueList && m_queueList->viewport()) m_queueList->viewport()->update();
}
