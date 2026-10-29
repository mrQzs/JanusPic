#include <QCoreApplication>
#include "BatchDialog.h"
#include "FolderWatch.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageMetadata.h"
#include "janus/core/ThemeTokens.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QLocale>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTime>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

using batch_engine::Step;
using batch_engine::StepType;

namespace {

constexpr int kStateRole = Qt::UserRole + 1;   // 队列行状态(ItemState 整数),驱动状态点颜色
constexpr int kRunRole = Qt::UserRole + 2;     // 本行正在处理 / 处理失败的底色
constexpr int kThumbW = 64, kThumbH = 48;

QString humanSize(qint64 bytes) {
    const double mb = double(bytes) / (1024.0 * 1024.0);
    if (mb >= 100.0) return QString::number(qRound(mb)) + QStringLiteral(" MB");
    if (mb >= 0.1)   return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    return QString::number(double(bytes) / 1024.0, 'f', 0) + QStringLiteral(" KB");
}

janus::plugin::ThemeMode modeOf(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                                  : janus::plugin::ThemeMode::Light;
}
QColor tone(const QWidget* w, janus::plugin::ThemeToken t) { return janus::core::tokenColor(t, modeOf(w)); }

QFont monoFont(const QFont& base, int px) {
    QFont f = base;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(px);
    return f;
}

QPushButton* flatButton(const QString& text, const QString& name, QWidget* parent, bool accent) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(name);
    b->setProperty("janusToolFlat", accent ? QStringLiteral("accent") : QStringLiteral("muted"));
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QLabel* chipLabel(QWidget* parent, const QString& name) {
    auto* l = new QLabel(parent);
    l->setObjectName(name);
    l->setProperty("janusRole", QStringLiteral("toolListCount"));
    l->setFixedHeight(20);
    return l;
}

// 卡片列:44 px 标题行(标题 + 读数芯片 + 右侧操作),下面是内容。
QFrame* columnCard(QWidget* parent, const QString& title, QHBoxLayout** headRow, QVBoxLayout** body) {
    auto* card = new QFrame(parent);
    card->setProperty("janusBatchCol", true);
    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    auto* head = new QFrame(card);
    head->setProperty("janusToolListHead", true);
    head->setFixedHeight(44);
    auto* row = new QHBoxLayout(head);
    row->setContentsMargins(14, 0, 10, 0);
    row->setSpacing(8);
    auto* t = new QLabel(title, head);
    t->setProperty("janusRole", QStringLiteral("toolListTitle"));
    row->addWidget(t);
    col->addWidget(head);
    *headRow = row;
    *body = col;
    return card;
}

QString stepIcon(StepType type) {
    switch (type) {
    case StepType::Resize:           return QStringLiteral("resize");
    case StepType::ColorPreset:      return QStringLiteral("adjust");
    case StepType::Watermark:        return QStringLiteral("watermark");
    case StepType::CropRatio:        return QStringLiteral("crop");
    case StepType::Frame:            return QStringLiteral("border");
    case StepType::AutoEnhance:      return QStringLiteral("enhance");
    case StepType::RemoveBackground: return QStringLiteral("ai");
    case StepType::RotateExif:       return QStringLiteral("rotate-cw");
    case StepType::Filter:           return QStringLiteral("filter");
    }
    return QStringLiteral("adjust");
}

// 队列行:序号 · 缩略 · 等宽文件名 | 状态点 + 状态字。状态字仍是 item 的 text(1)。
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
        if (highlight == 1) p->fillRect(r, tone(m_view, ThemeToken::AccentCyanSoft));
        else if (highlight == 2) p->fillRect(r, QColor(tone(m_view, ThemeToken::Danger).red(),
                                                       tone(m_view, ThemeToken::Danger).green(),
                                                       tone(m_view, ThemeToken::Danger).blue(), 28));
        else if (option.state & QStyle::State_Selected) p->fillRect(r, tone(m_view, ThemeToken::SurfaceHover));
        p->setPen(tone(m_view, ThemeToken::Hairline));
        p->drawLine(r.bottomLeft(), r.bottomRight());
        const QColor faint = tone(m_view, ThemeToken::TextFaint);
        if (index.column() == 0) {
            int x = r.left() + 8;
            p->setFont(monoFont(option.font, 10));
            p->setPen(faint);
            p->drawText(QRect(x, r.top(), 22, r.height()), Qt::AlignVCenter | Qt::AlignRight,
                        QString::number(index.row() + 1));
            x += 30;
            const QRect thumb(x, r.center().y() - 12, 32, 24);
            p->setPen(Qt::NoPen);
            p->setBrush(tone(m_view, ThemeToken::SurfaceSunken));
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
            QFont name = monoFont(option.font, 12);
            if (highlight == 1) name.setWeight(QFont::DemiBold);
            p->setFont(name);
            p->setPen(tone(m_view, ThemeToken::Text));
            const QFontMetrics fm(name);
            p->drawText(QRect(x, r.top(), r.right() - x - 4, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        fm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, r.right() - x - 4));
        } else {
            const int state = index.siblingAtColumn(0).data(kStateRole).toInt();
            QColor c = faint;
            switch (state) {
            case 1: c = janus::core::chromeColor(janus::core::ChromeToken::AccentInk, modeOf(m_view)); break;
            case 2: c = tone(m_view, ThemeToken::Success); break;
            case 3: c = tone(m_view, ThemeToken::Danger); break;
            case 4: c = tone(m_view, ThemeToken::Warning); break;
            default: break;
            }
            const QPointF dot(r.left() + 8, r.center().y() + 0.5);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
            if (state == 1) {   // 处理中:环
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
    janus::ui::fitDialogToScreen(this, QSize(1440, 860), QSize(1100, 680));
    m_previewGeneration = std::make_shared<std::atomic<quint64>>(0);
    m_previewPool.setMaxThreadCount(1);
    m_previewPool.setExpiryTimeout(-1);
    m_thumbPool.setMaxThreadCount(1);
    m_thumbPool.setExpiryTimeout(-1);
    m_thumbCancel = std::make_shared<std::atomic_bool>(false);

    // 默认流水线（设计稿 3 步；"调色预设"以内置滤镜落地，见 BatchEngine 注）。
    Step resizeStep;   resizeStep.type = StepType::Resize;
    Step presetStep;   presetStep.type = StepType::ColorPreset;
    presetStep.presetName = qtTrId("暖色");
    Step wmStep;       wmStep.type = StepType::Watermark;
    m_steps = {resizeStep, presetStep, wmStep};

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildSourceBar());
    root->addWidget(buildWatchBar());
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
    m_rightStack->addWidget(buildWatchPage());
    body->addWidget(m_rightStack, /*stretch=*/5);
    root->addWidget(bodyHost, /*stretch=*/1);
    root->addWidget(buildFooter());

    m_thumbTimer = new QTimer(this);
    m_thumbTimer->setSingleShot(true);
    m_thumbTimer->setInterval(60);
    connect(m_thumbTimer, &QTimer::timeout, this, &BatchDialog::requestVisibleThumbnails);
    connect(m_queueList->verticalScrollBar(), &QScrollBar::valueChanged, m_thumbTimer,
            qOverload<>(&QTimer::start));

    // 输出位置记住上一次(没有就留空,底栏提示先选文件夹)。
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        m_outDir->setText(cfg->get(QStringLiteral("batch/lastOutputDir"), QString()).toString());
    refreshPipelineList();
    refreshQueueFoot();
    refreshOutputValidity();
    refreshNamePreview();

    m_workerPool.setMaxThreadCount(1);
    m_workerPool.setExpiryTimeout(-1);
    m_workWatcher = new QFutureWatcher<WorkResult>(this);
    connect(m_workWatcher, &QFutureWatcher<WorkResult>::finished, this, [this] {
        if (!m_workWatcher->future().isValid()) return;
        consumeResult(m_workWatcher->result());
    });

    m_watch = new FolderWatch(this);
    connect(m_watch, &FolderWatch::waiting, this, [this](const QString& path) {
        logWatch(path, qtTrId("等文件写完…"), janus::plugin::ThemeToken::TextFaint);
    });
    connect(m_watch, &FolderWatch::ignored, this, [this](const QString& path, bool video) {
        logWatch(path, video ? qtTrId("已忽略（视频）") : qtTrId("已忽略（不是图片）"),
                 janus::plugin::ThemeToken::TextFaint);
    });
    connect(m_watch, &FolderWatch::ready, this, [this](const QString& path) {
        m_watchQueue << path;
        watchNext();
    });
    m_watchWatcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watchWatcher, &QFutureWatcher<WorkResult>::finished, this, [this] {
        if (!m_watchWatcher->future().isValid()) return;
        const WorkResult r = m_watchWatcher->result();
        m_watchBusy = false;
        const QString path = m_watchWatcher->property("watchPath").toString();
        if (!m_watch->active()) return;
        if (!r.output.isEmpty()) m_watch->skip(r.output);   // 输出若落在监控的文件夹里,别再处理一遍
        switch (r.state) {
        case WorkState::Done:
            ++m_watchDone;
            logWatch(path, qtTrId("完成"), janus::plugin::ThemeToken::Success);
            break;
        case WorkState::Skip: logWatch(path, r.detail, janus::plugin::ThemeToken::Warning); break;
        case WorkState::Err: logWatch(path, r.detail, janus::plugin::ThemeToken::Danger); break;
        case WorkState::Cancelled: break;
        }
        m_statusText->setText(qtTrId("监控中 · 已处理 %1 张").arg(m_watchDone));
        watchNext();
    });
}

BatchDialog::~BatchDialog() {
    if (m_running) {   // 跑到一半被销毁(插件停用 / 取消中又重开):finishRun 不会再来
        m_running = false;
        publishProgress();
    }
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    if (m_thumbCancel) m_thumbCancel->store(true, std::memory_order_release);
    if (m_previewGeneration)
        m_previewGeneration->fetch_add(1, std::memory_order_acq_rel);
    if (m_workWatcher) disconnect(m_workWatcher, nullptr, this, nullptr);
    if (m_watchWatcher) disconnect(m_watchWatcher, nullptr, this, nullptr);
    if (m_watch) m_watch->stop();
    for (auto* watcher : m_previewWatchers)
        disconnect(watcher, nullptr, this, nullptr);
    for (auto* watcher : m_thumbWatchers)
        disconnect(watcher, nullptr, this, nullptr);
    m_workerPool.clear();
    m_previewPool.clear();
    m_thumbPool.clear();
    // 插件 DLL 可能紧接着卸载；不能让仍在执行其代码的 lambda 越过析构。
    m_workerPool.waitForDone();
    m_previewPool.waitForDone();
    m_thumbPool.waitForDone();
}

QWidget* BatchDialog::buildSourceBar() {
    m_sourceBar = new QFrame(this);
    m_sourceBar->setObjectName(QStringLiteral("batchSourceBar"));
    m_sourceBar->setProperty("janusSourceBar", true);
    auto* row = new QHBoxLayout(m_sourceBar);
    row->setContentsMargins(16, 8, 16, 8);
    row->setSpacing(12);
    auto* icon = new QLabel(m_sourceBar);
    icon->setPixmap(janus::ui::IconRepository::pixmap(
        QStringLiteral("layout-grid"),
        janus::core::chromeColor(janus::core::ChromeToken::AccentInk, modeOf(this)), 16));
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
    m_sourceSeg = new janus::ui::EditSegment({QString(), QString()},
                                             {QStringLiteral("batchSourceFolder"),
                                              QStringLiteral("batchSourceSelection")},
                                             m_sourceBar);
    m_sourceSeg->setObjectName(QStringLiteral("batchSource"));
    m_sourceSeg->setAccessibleName(qtTrId("输入来源"));
    connect(m_sourceSeg, &janus::ui::EditSegment::currentChanged, this, [this](int index) {
        if (m_running) return;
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
    row->addWidget(icon);
    row->addLayout(text, 1);
    row->addWidget(m_sourceSeg);
    m_sourceBar->hide();
    return m_sourceBar;
}

void BatchDialog::setSource(const QStringList& selection, const QStringList& folder,
                            const QString& folderName) {
    if (m_running || selection.isEmpty()) return;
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
    QFrame* card = columnCard(this, qtTrId("任务队列"), &head, &col);
    m_queueCountBadge = chipLabel(card, QStringLiteral("batchQueueCount"));
    head->addWidget(m_queueCountBadge);
    head->addStretch(1);
    m_addFiles = flatButton(qtTrId("添加…"), QStringLiteral("batchAddFiles"), card, true);
    connect(m_addFiles, &QPushButton::clicked, this, [this]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, qtTrId("添加到任务队列"), QString(),
            qtTrId("图片 (*.jpg *.jpeg *.png *.webp *.bmp *.gif *.tif "
                           "*.tiff *.arw *.cr2 *.cr3 *.nef *.dng *.orf *.raf "
                           "*.rw2)"));
        if (!files.isEmpty()) addFiles(files);
    });
    head->addWidget(m_addFiles);
    m_clearFiles = flatButton(qtTrId("清空"), QStringLiteral("batchClearFiles"), card, false);
    m_clearFiles->setToolTip(qtTrId("清空队列"));
    connect(m_clearFiles, &QPushButton::clicked, this, [this]() {
        if (m_running) return;
        m_queue.clear();
        m_queueList->clear();
        refreshQueueFoot();
        refreshFooterIdle();
        showSettings();
        schedulePreview();   // 片9:清空回占位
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
    // 片9:切换选中即重算效果预览(以选中项为预览源)。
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
    QFrame* card = columnCard(this, qtTrId("处理流水线"), &head, &col);
    m_pipeColumn = card;
    m_pipeBadge = chipLabel(card, QStringLiteral("batchPipeBadge"));
    head->addWidget(m_pipeBadge);
    head->addStretch(1);
    // B9-T1:预设下拉——载入、存为预设、删除当前预设。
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
    auto* resetBtn = flatButton(qtTrId("重置"), QStringLiteral("batchResetPipe"), card, false);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        if (m_running) return;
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
        // 每次打开按当前流水线写注记:已在第几步 / 需要什么。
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

    // ── 片9:效果预览(原图 → 输出 对比条)──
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
    m_previewInfo->setFont(monoFont(font(), 11));
    m_previewInfo->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_previewInfo->setWordWrap(true);
    prevRow->addWidget(prevLabel);
    prevRow->addWidget(m_previewBefore);
    prevRow->addWidget(arrow);
    prevRow->addWidget(m_previewAfter);
    prevRow->addWidget(m_previewInfo, 1);
    col->addWidget(prev);
    // debounce:步骤/队列高频变化合并为一次重算(小图同步管线,毫秒级)。
    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(200);
    connect(m_previewTimer, &QTimer::timeout, this,
            [this] { updateEffectPreview(); });
    return card;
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
        m_previewInfo->clear();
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
            [this, watcher, steps] {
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
            m_previewInfo->setText(QFileInfo(result.path).fileName());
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
        // 读数:真实文件名与原尺寸;只有「调整尺寸」能算准输出尺寸(其余步骤要么不改尺寸,
        // 要么改法依内容而定),算不准就不写输出尺寸。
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
                    if (auto stream = sources->open(path)) {
                        result.sourceSize = stream->size();
                        result.before = stream->readFrameScaled(0, QSize(160, 120));
                    }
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
    auto* panel = new janus::ui::EditPanel(this);
    panel->setProperty("janusBatchCol", true);
    panel->setHeader(qtTrId("输出设置"));
    m_settingsPage = panel;

    auto* whereSec = new janus::ui::EditSection(qtTrId("输出位置"), panel);
    auto* dirRow = new QHBoxLayout;
    dirRow->setContentsMargins(0, 0, 0, 0);
    m_outDir = new QLineEdit(whereSec);
    m_outDir->setObjectName(QStringLiteral("batchOutDir"));
    m_outDir->setPlaceholderText(qtTrId("未选择"));
    m_outDir->setFont(monoFont(font(), 12));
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
    m_keepSubdirs = new janus::ui::EditSwitch(qtTrId("保留子目录结构"), whereSec);
    m_keepSubdirs->setObjectName(QStringLiteral("batchKeepSubdirs"));
    m_keepSubdirs->setToolTip(qtTrId("镜像源文件夹层级"));
    whereSec->addWidget(m_keepSubdirs);
    panel->addSection(whereSec);

    auto* nameSec = new janus::ui::EditSection(qtTrId("命名规则"), panel);
    m_nameTemplate = new QLineEdit(QStringLiteral("{name}_web"), nameSec);
    m_nameTemplate->setObjectName(QStringLiteral("batchNameTemplate"));
    m_nameTemplate->setFont(monoFont(font(), 12));
    nameSec->addRow(QString(), m_nameTemplate);
    auto* tokensHost = new QWidget(nameSec);
    auto* tokens = new janus::ui::EditFlowLayout(tokensHost, 4, 4);
    for (const QString& token : {QStringLiteral("{name}"), QStringLiteral("{seq}"), QStringLiteral("{date}"),
                                 QStringLiteral("{wxh}"), QStringLiteral("{preset}")}) {
        QPushButton* chip = janus::ui::makeEditChip(token, tokensHost);
        chip->setCheckable(false);
        chip->setFont(monoFont(font(), 11));
        chip->setToolTip(qtTrId("插入到命名规则"));
        connect(chip, &QPushButton::clicked, this, [this, token]() { m_nameTemplate->insert(token); });
        tokens->addWidget(chip);
    }
    nameSec->addRow(QString(), tokensHost);
    m_namePreview = new QLabel(nameSec);
    m_namePreview->setObjectName(QStringLiteral("batchNamePreview"));
    m_namePreview->setFont(monoFont(font(), 11));
    m_namePreview->setProperty("janusRole", QStringLiteral("editSectionNote"));
    nameSec->addWidget(m_namePreview);
    connect(m_nameTemplate, &QLineEdit::textChanged, this,
            [this]() { refreshNamePreview(); });
    panel->addSection(nameSec);

    auto* fmtSec = new janus::ui::EditSection(qtTrId("导出格式"), panel);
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
        auto* card = new janus::ui::EditCard(f.title, fmtSec);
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
    m_quality = new janus::ui::JanusSlider(Qt::Horizontal, m_qualityRow);
    m_quality->setObjectName(QStringLiteral("batchQuality"));
    m_quality->setRange(10, 100);
    m_quality->setValue(86);
    auto* qVal = new QLabel(QStringLiteral("86"), m_qualityRow);
    qVal->setFont(monoFont(font(), 12));
    qVal->setMinimumWidth(28);
    connect(m_quality, &QSlider::valueChanged, qVal,
            [qVal](int v) { qVal->setText(QString::number(v)); });
    qRow->addWidget(qLabel);
    qRow->addWidget(m_quality, /*stretch=*/1);
    qRow->addWidget(qVal);
    fmtSec->addWidget(m_qualityRow);
    panel->addSection(fmtSec);

    auto* conflictSec = new janus::ui::EditSection(qtTrId("同名冲突"), panel);
    m_conflictSeg = new janus::ui::EditSegment({qtTrId("覆盖"), qtTrId("跳过"), qtTrId("自动改名")},
                                               {QStringLiteral("batchConflict0"), QStringLiteral("batchConflict1"),
                                                QStringLiteral("batchConflict2")},
                                               conflictSec);
    m_conflictSeg->setObjectName(QStringLiteral("batchConflict"));
    m_conflictSeg->setCurrent(2);   // 设计默认:自动改名
    conflictSec->addRow(QString(), m_conflictSeg);
    panel->addSection(conflictSec);

    auto* moreSec = new janus::ui::EditSection(qtTrId("其他选项"), panel);
    m_keepExif = new QCheckBox(qtTrId("保留 EXIF"), moreSec);
    m_keepExif->setObjectName(QStringLiteral("batchKeepExif"));
    m_keepExif->setChecked(true);
    m_keepExif->setToolTip(qtTrId("仅 JPG 输出：回填拍摄参数白名单"));
    m_stripGps = new QCheckBox(qtTrId("抹除 GPS 定位"), moreSec);
    m_stripGps->setObjectName(QStringLiteral("batchStripGps"));
    m_stripGps->setChecked(true);
    m_stripGps->setEnabled(false);   // 白名单机制天然不含位置信息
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
    QFrame* card = columnCard(this, qtTrId("处理结果"), &head, &col);
    card->setObjectName(QStringLiteral("batchResult"));
    head->addStretch(1);
    auto* back = flatButton(qtTrId("输出设置"), QStringLiteral("batchBackToSettings"), card, true);
    connect(back, &QPushButton::clicked, this, &BatchDialog::showSettings);
    head->addWidget(back);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(14, 14, 14, 14);
    body->setSpacing(12);
    auto* kpis = new QHBoxLayout;
    kpis->setSpacing(8);
    const auto kpi = [&](const QString& name, const QString& tone, const QString& label) {
        auto* tile = new QFrame(card);
        tile->setProperty("janusKpi", tone);
        auto* lay = new QVBoxLayout(tile);
        lay->setContentsMargins(12, 10, 12, 10);
        lay->setSpacing(0);
        auto* n = new QLabel(QStringLiteral("0"), tile);
        n->setObjectName(name);
        n->setProperty("janusRole", QStringLiteral("kpiValue"));
        n->setFont(monoFont(font(), 22));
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
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_runSpec.dir));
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
    m_etaText->setFont(monoFont(font(), 12));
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
        if (m_running) cancelRun();
        else reject();
    });

    m_startBtn = new QPushButton(bar);
    m_startBtn->setObjectName(QStringLiteral("batchStart"));
    m_startBtn->setDefault(true);
    m_startBtn->setProperty("janusPrimary", true);
    m_startBtn->setMinimumHeight(36);
    connect(m_startBtn, &QPushButton::clicked, this,
            [this]() { startProcessing(); });

    // B9-T3:「监控文件夹…」——选一个文件夹,之后新来的图片按当前流水线逐张处理。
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
        row->setData(0, kStateRole, 0);
        if (const auto it = m_thumbs.constFind(path); it != m_thumbs.constEnd() && !it->isNull())
            row->setIcon(0, QIcon(QPixmap::fromImage(*it)));
    }
    refreshQueueFoot();
    refreshFooterIdle();
    showSettings();
    schedulePreview();   // 片9:队列变化重算效果预览
    m_thumbTimer->start();
}

void BatchDialog::replaceQueue(const QStringList& paths) {
    if (m_running) return;
    m_queue.clear();
    m_queueList->clear();
    addFiles(paths);
}

// 队列缩略:只解码视口里看得见的行(加上下一屏),单线程顺序读、按路径缓存。
// 带 248 张进来也不会一次排满解码。
void BatchDialog::requestVisibleThumbnails() {
    if (!m_queueList || m_queue.isEmpty() || m_closeWhenIdle) return;
    const QRect vp = m_queueList->viewport()->rect();
    const QModelIndex top = m_queueList->indexAt(vp.topLeft());
    int first = top.isValid() ? top.row() : 0;
    const int perPage = std::max(1, vp.height() / 38);
    const int last = std::min(int(m_queue.size()) - 1, first + perPage * 2);
    QStringList todo;
    for (int i = first; i <= last; ++i) {
        const QString& path = m_queue[i].path;
        if (!m_thumbs.contains(path) && !m_thumbPending.contains(path)) todo << path;
    }
    if (todo.isEmpty()) return;
    for (const QString& p : std::as_const(todo)) m_thumbPending.insert(p);
    auto* sources = m_ctx ? m_ctx->imageSources() : nullptr;
    const auto cancel = m_thumbCancel;
    using Thumbs = QVector<QPair<QString, QImage>>;
    auto* watcher = new QFutureWatcher<Thumbs>(this);
    m_thumbWatchers.append(watcher);
    connect(watcher, &QFutureWatcher<Thumbs>::finished, this, [this, watcher]() {
        m_thumbWatchers.removeAll(watcher);
        const Thumbs result = watcher->result();
        watcher->deleteLater();
        for (const auto& [path, image] : result) {
            m_thumbPending.remove(path);
            m_thumbs.insert(path, image);
            if (image.isNull()) continue;
            for (int i = 0; i < m_queue.size(); ++i)
                if (m_queue[i].path == path)
                    if (QTreeWidgetItem* row = m_queueList->topLevelItem(i))
                        row->setIcon(0, QIcon(QPixmap::fromImage(image)));
        }
        if (m_closeWhenIdle && !m_running && m_thumbWatchers.isEmpty() && m_previewWatchers.isEmpty())
            QTimer::singleShot(0, this, &QWidget::close);
    });
    watcher->setFuture(QtConcurrent::run(&m_thumbPool, [sources, todo, cancel]() {
        Thumbs out;
        for (const QString& path : todo) {
            if (cancel->load(std::memory_order_acquire)) break;
            QImage img;
            try {
                janus::base::HeavyWorkPermit permit;
                if (sources)
                    if (auto stream = sources->open(path))
                        img = stream->readFrameScaled(0, QSize(kThumbW, kThumbH));
            } catch (...) {
            }
            out.push_back({path, img});
        }
        return out;
    }));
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
    int state = 0;
    switch (q.state) {
    case ItemState::Wait: row->setText(1, qtTrId("等待")); state = 0; break;
    case ItemState::Run:  row->setText(1, qtTrId("处理中")); state = 1; break;
    case ItemState::Done: row->setText(1, qtTrId("完成")); state = 2; break;
    case ItemState::Err:  row->setText(1, qtTrId("失败")); state = 3; break;
    case ItemState::Skip: row->setText(1, qtTrId("跳过")); state = 4; break;
    case ItemState::Cancelled: row->setText(1, qtTrId("已取消")); state = 5; break;
    }
    row->setData(0, kStateRole, state);
    row->setData(0, kRunRole, q.state == ItemState::Run ? 1 : (q.state == ItemState::Err && !m_running ? 2 : 0));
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
        item->setText(batch_engine::stepTitle(s.type));   // 读屏 / 测试仍可按文字找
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
        icon->setPixmap(janus::ui::IconRepository::pixmap(
            stepIcon(s.type), janus::core::chromeColor(janus::core::ChromeToken::AccentInk, modeOf(this)), 16));
        auto* text = new QVBoxLayout;
        text->setSpacing(0);
        auto* name = new QLabel(QStringLiteral("<b>%1</b> <span style=\"font-size:11px\">· %2</span>")
                                    .arg(batch_engine::stepTitle(s.type).toHtmlEscaped(),
                                         qtTrId("步骤 %1").arg(i + 1).toHtmlEscaped()), card);
        name->setTextFormat(Qt::RichText);
        // B9-T1:缺插件的步骤跑不了,摘要换成原因(警示色)。
        auto* sub = new QLabel(missing.contains(i) ? qtTrId("所需插件未启用 · 已停用") : batch_engine::stepSummary(s), card);
        sub->setProperty("janusRole", QStringLiteral("editSectionNote"));
        if (missing.contains(i)) sub->setProperty("janusTone", QStringLiteral("warning"));
        sub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        text->addWidget(name);
        text->addWidget(sub);
        auto* sw = new janus::ui::EditSwitch(QString(), card);
        sw->setObjectName(QStringLiteral("batchStepToggle%1").arg(i));
        sw->setAccessibleName(qtTrId("停用 / 启用"));
        sw->setToolTip(qtTrId("停用 / 启用"));
        sw->setChecked(s.enabled);
        connect(sw, &QCheckBox::toggled, this, [this, i](bool on) {
            if (m_running || i >= m_steps.size()) return;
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
            if (glyph == QLatin1String("trash"))
                b->setIcon(QIcon(janus::ui::IconRepository::pixmap(QStringLiteral("trash"),
                                                                   tone(this, janus::plugin::ThemeToken::TextMuted), 14)));
            else
                b->setText(glyph);
            return b;
        };
        auto* up = tool(QStringLiteral("↑"), QStringLiteral("batchStepUp%1").arg(i), qtTrId("上移"), i > 0);
        auto* down = tool(QStringLiteral("↓"), QStringLiteral("batchStepDown%1").arg(i), qtTrId("下移"),
                          i + 1 < m_steps.size());
        auto* del = tool(QStringLiteral("trash"), QStringLiteral("batchStepRemove%1").arg(i), qtTrId("删除"), true);
        connect(up, &QToolButton::clicked, this, [this, i] { moveStep(i, -1); });
        connect(down, &QToolButton::clicked, this, [this, i] { moveStep(i, 1); });
        connect(del, &QToolButton::clicked, this, [this, i] {
            if (m_running || i >= m_steps.size()) return;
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
    schedulePreview();   // 片9:步骤增删改/排序/启停重算效果预览
}

void BatchDialog::moveStep(int index, int delta) {
    const int j = index + delta;
    if (m_running || index < 0 || j < 0 || index >= m_steps.size() || j >= m_steps.size()) return;
    std::swap(m_steps[index], m_steps[j]);
    QTimer::singleShot(0, this, [this] { refreshPipelineList(); });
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
    if (m_running) return;
    const bool invalid = m_outDir && m_outDir->text().trimmed().isEmpty();
    const bool ran = m_okCount + m_failCount + m_skipCount > 0;
    if (!ran || invalid) {
        const QColor dot = invalid ? tone(this, janus::plugin::ThemeToken::Danger)
                                   : tone(this, janus::plugin::ThemeToken::Success);
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;").arg(dot.name()));
        m_statusText->setText(invalid ? qtTrId("输出位置无效 · 请先选择输出文件夹")
                                      : qtTrId("就绪 · %1 张待处理").arg(m_queue.size()));
        qint64 total = 0;
        for (const QueueItem& q : m_queue) total += q.bytes;
        m_etaText->setText(invalid || m_queue.isEmpty()
            ? QString()
            : qtTrId("约 %1 · 输出 %2 到 %3").arg(humanSize(total), m_fmt.toUpper(),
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
    m_qualityRow->setVisible(id != QStringLiteral("png"));   // PNG 无损隐藏质量
    refreshNamePreview();
    refreshFooterIdle();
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

// ───────────── B9-T1 流水线预设 ─────────────

QList<batch_engine::PipelinePreset> BatchDialog::storedPresets() const {
    QList<batch_engine::PipelinePreset> out;
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        for (const QVariant& v : cfg->get(QStringLiteral("plugins/batch/presets")).toList())
            if (const auto p = batch_engine::presetFromMap(v.toMap()); !p.name.isEmpty()) out << p;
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
    if (name.isEmpty() || m_running) return false;
    auto list = storedPresets();
    batch_engine::PipelinePreset preset;
    preset.name = name;
    for (const auto& p : std::as_const(list))
        if (p.name == name) {   // 同名:版本 +1,保留「上次用于」
            preset.version = p.version + 1;
            preset.lastUsedCount = p.lastUsedCount;
        }
    preset.updated = QDateTime::currentDateTime();
    preset.steps = m_steps;
    preset.output = outputSpec();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&name](const batch_engine::PipelinePreset& p) { return p.name == name; }),
               list.end());
    list.prepend(preset);   // 最近存的排最前
    storePresets(list);
    m_presetName = name;
    m_presetVersion = preset.version;
    refreshPresetUi();
    return true;
}

bool BatchDialog::loadPreset(const QString& name) {
    if (m_running) return false;
    for (const auto& p : storedPresets()) {
        if (p.name != name) continue;
        m_steps = p.steps;
        // 跑不了的步骤先停用;卡片和顶上的警示条在 refreshPipelineList 里标出。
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
        // 设计稿的副标题(更新时间 · 上次用于 / 缺少的步骤)放进悬停提示。
        const QList<int> missing = batch_engine::unavailableSteps(p.steps, svc);
        if (!missing.isEmpty()) {
            QStringList names;
            for (int i : missing) names << batch_engine::stepTitle(p.steps[i].type);
            act->setToolTip(qtTrId("缺少步骤：%1（所需插件未启用）").arg(names.join(QStringLiteral("、"))));
            act->setIcon(janus::ui::IconRepository::icon(QStringLiteral("alert"),
                                                        tone(this, janus::plugin::ThemeToken::Warning), 14));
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
    save->setEnabled(!m_running && !m_steps.isEmpty());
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
    m_kpiOk->setText(QString::number(m_okCount));
    m_kpiSkip->setText(QString::number(m_skipCount));
    m_kpiFail->setText(QString::number(m_failCount));
    QStringList problems;
    qint64 outBytes = 0;
    int outFiles = 0;
    const QString danger = tone(this, janus::plugin::ThemeToken::Danger).name();
    const QString warning = tone(this, janus::plugin::ThemeToken::Warning).name();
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
    const qint64 secs = (m_lastRunMs + 999) / 1000;
    m_resultInfo->setText(QStringLiteral(
        "<table cellspacing='0' cellpadding='2'>"
        "<tr><td style='padding-right:12px'>%1</td><td style=\"font-family:'JetBrains Mono','Consolas'\">%2</td></tr>"
        "<tr><td style='padding-right:12px'>%3</td><td>%4</td></tr>"
        "<tr><td style='padding-right:12px'>%5</td><td>%6</td></tr></table>")
        .arg(qtTrId("输出到").toHtmlEscaped(), QDir::toNativeSeparators(m_runSpec.dir).toHtmlEscaped(),
             qtTrId("用时").toHtmlEscaped(), qtTrId("%1 秒").arg(secs).toHtmlEscaped(),
             qtTrId("体积").toHtmlEscaped(),
             qtTrId("%1 个文件 · 共 %2").arg(outFiles).arg(humanSize(outBytes)).toHtmlEscaped()));
    m_rightStack->setCurrentIndex(1);
}

QString BatchDialog::reportText() const {
    QStringList lines;
    lines << qtTrId("完成 · %1 成功 · %2 跳过 · %3 失败").arg(m_okCount).arg(m_skipCount).arg(m_failCount);
    lines << qtTrId("输出到 %1").arg(QDir::toNativeSeparators(m_runSpec.dir));
    for (const QueueItem& q : m_queue) {
        if (q.state == ItemState::Err)
            lines << qtTrId("失败 · %1 · %2").arg(QFileInfo(q.path).fileName(), q.detail);
        else if (q.state == ItemState::Skip)
            lines << qtTrId("跳过 · %1 · %2").arg(QFileInfo(q.path).fileName(), q.detail);
    }
    return lines.join(QLatin1Char('\n'));
}

bool BatchDialog::prepareRun() {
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
    if (hasTransparentMatting && m_fmt == QStringLiteral("jpg")) setFormat(QStringLiteral("png"));

    const batch_engine::Services runServices = services();
    if (hasTransparentMatting && !runServices.matting) {
        m_statusText->setText(
            qtTrId("抠图服务不可用 · 请确认背景移除插件已启用"));
        return false;
    }

    const QString outDir = m_outDir->text();
    if (outDir.isEmpty() || !QDir().mkpath(outDir)) {
        m_statusText->setText(qtTrId("输出位置无效 · 请先选择输出文件夹"));
        return false;
    }
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(QStringLiteral("batch/lastOutputDir"), outDir);
    m_runSteps = m_steps;
    m_runServices = runServices;
    m_runSpec = outputSpec();
    m_runSources = m_ctx ? m_ctx->imageSources() : nullptr;
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_seq = 0;
    return true;
}

void BatchDialog::startProcessing() {
    if (m_running || m_queue.isEmpty() || watching()) return;
    if (!prepareRun()) return;
    if (!m_presetName.isEmpty()) {   // B9-T1 预设副标题「上次用于 N 张」
        auto list = storedPresets();
        for (auto& p : list)
            if (p.name == m_presetName) p.lastUsedCount = int(m_queue.size());
        storePresets(list);
    }
    showSettings();
    m_running = true;
    m_cancelRequested = false;
    m_closeWhenIdle = false;
    m_cursor = 0;
    m_okCount = m_skipCount = m_failCount = 0;
    m_runDone = 0;
    m_runEtaSeconds = -1;
    m_runKeepSubdirs = m_keepSubdirs->isChecked();
    m_runCommonRoot.clear();
    if (m_runKeepSubdirs) {
        QVector<QString> dirs;
        dirs.reserve(m_queue.size());
        for (const QueueItem& q : m_queue)
            dirs.push_back(QFileInfo(q.path).absolutePath());
        m_runCommonRoot = commonRootOf(dirs);
    }
    for (QueueItem& q : m_queue) { q.state = ItemState::Wait; q.detail.clear(); q.output.clear(); }
    m_journal = {};
    m_journal.started = QDateTime::currentDateTime();
    m_journal.presetName = m_presetName;
    m_journal.presetVersion = m_presetVersion;
    m_journal.steps = m_runSteps;
    m_journal.output = m_runSpec;
    m_journal.keepSubdirs = m_runKeepSubdirs;
    for (const QueueItem& q : std::as_const(m_queue)) {
        const QFileInfo info(q.path);
        m_journal.items.push_back({q.path, info.size(), info.lastModified(), batch_engine::JournalState::Pending, {}});
    }
    writeJournal();
    for (int i = 0; i < m_queue.size(); ++i) refreshQueueRow(i);
    m_elapsed.start();
    setEditingLocked(true);
    m_startBtn->setText(qtTrId("处理中…"));
    m_startBtn->setEnabled(false);
    m_cancelBtn->setText(qtTrId("取消"));
    m_cancelBtn->setEnabled(true);
    m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
        .arg(janus::core::chromeColor(janus::core::ChromeToken::AccentRing, modeOf(this)).name()));
    // 立即反映运行态：重跑时不能让上一轮的"完成…"残留到首张开始前。
    m_statusText->setText(qtTrId("正在处理（0 / %1）").arg(m_queue.size()));
    m_etaText->clear();
    m_progress->setRange(0, int(m_queue.size()));
    m_progress->setValue(0);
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
    if (QTreeWidgetItem* row = m_queueList->topLevelItem(index)) m_queueList->scrollToItem(row);
    m_statusText->setText(qtTrId("正在处理 %1（%2 / %3）")
                              .arg(QFileInfo(item.path).fileName())
                              .arg(index + 1)
                              .arg(m_queue.size()));
    m_runCurrent = QFileInfo(item.path).fileName();
    publishProgress();

    RunJob job;
    job.index = index;
    job.path = item.path;
    job.seq = ++m_seq;
    job.steps = m_runSteps;
    job.services = m_runServices;
    job.spec = m_runSpec;
    job.commonRoot = m_runCommonRoot;
    job.keepSubdirs = m_runKeepSubdirs;
    job.sources = m_runSources;
    job.cancelled = m_cancelFlag;
    job.presetName = m_presetName;   // 命名令牌 {preset}
    m_workWatcher->setFuture(QtConcurrent::run(&m_workerPool, [job]() { return runOne(job); }));
}

BatchDialog::WorkResult BatchDialog::runOne(RunJob job) {
    const int index = job.index;
    const QString& path = job.path;
    const auto& steps = job.steps;
    const auto& svc = job.services;
    auto& spec = job.spec;
    const auto& cancelled = job.cancelled;
    const auto wasCancelled = [&] {
        return cancelled && cancelled->load(std::memory_order_acquire);
    };
    if (wasCancelled())
        return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};

    const auto process = [&]() -> WorkResult {
        // 解码、整图滤镜与编码共享进程级重任务预算。底层 codec/服务若也
        // 获取 permit，会由 HeavyWorkPermit 的同线程重入语义安全复用。
        janus::base::HeavyWorkPermit permit;
        if (wasCancelled())
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};

        // 只经受护栏约束的 ImageSourceRegistry 解码，不做原生加载回退。
        QImage src;
        if (job.sources) {
            if (auto stream = job.sources->open(path)) src = stream->readFrame(0);
        }
        if (wasCancelled())
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};
        if (src.isNull())
            return {index, WorkState::Err, qtTrId("无法解码：图像数据不完整。原文件没有被改动。"), {}};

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
            return {index, WorkState::Cancelled, qtTrId("任务已取消"), {}};
        if (out.isNull())
            return {index, WorkState::Err, qtTrId("流水线失败"), {}};

        if (job.keepSubdirs && !job.commonRoot.isEmpty()) {
            const QString rel = QDir(job.commonRoot).relativeFilePath(
                QFileInfo(path).absolutePath());
            if (!rel.isEmpty() && rel != QStringLiteral(".")) {
                spec.dir = QDir(spec.dir).absoluteFilePath(rel);
                if (!QDir().mkpath(spec.dir))
                    return {index, WorkState::Err,
                            qtTrId("无法创建输出子目录"), {}};
            }
        }
        // 目标格式没有透明通道时,带透明的图会被压成实底:按设计跳过并说明。
        if (spec.format == QStringLiteral("jpg") && out.hasAlphaChannel()
            && src.hasAlphaChannel() && !src.isNull()) {
            // 64×64 网格直接取样(不整帧转格式:4000×2000 也只读 4096 个像素)。
            bool transparent = false;
            for (int y = 0; y < src.height() && !transparent; y += std::max(1, src.height() / 64))
                for (int x = 0; x < src.width(); x += std::max(1, src.width() / 64))
                    if (qAlpha(src.pixel(x, y)) < 250) { transparent = true; break; }
            if (transparent)
                return {index, WorkState::Skip,
                        qtTrId("目标格式 JPG 不支持透明背景。改用 PNG / WebP 输出可保留透明。"), {}};
        }
        bool skipped = false;
        QString note;
        const QString written = batch_engine::writeOutput(
            out, path, spec, job.seq, job.presetName, &skipped, &note);
        if (!written.isEmpty())
            return {index, WorkState::Done,
                    note.isEmpty() ? written
                                   : written + QStringLiteral(" · ") + note,
                    written};
        if (skipped)
            return {index, WorkState::Skip,
                    note.isEmpty() ? qtTrId("同名冲突 · 跳过") : note, {}};
        return {index, WorkState::Err,
                note.isEmpty() ? qtTrId("写盘失败") : note, {}};
    };
    try {
        return process();
    } catch (...) {
        // 插件服务接口不承诺 noexcept；异常只能收敛成单项失败，不能
        // 由 QFuture::result() 穿回 GUI 事件循环。
        return {index, WorkState::Err, qtTrId("处理异常"), {}};
    }
}

void BatchDialog::consumeResult(const WorkResult& result) {
    if (!m_running || result.index < 0 || result.index >= m_queue.size()) return;
    QueueItem& item = m_queue[result.index];
    item.detail = result.detail;
    item.output = result.output;
    switch (result.state) {
    case WorkState::Done:      item.state = ItemState::Done; ++m_okCount; break;
    case WorkState::Err:       item.state = ItemState::Err; ++m_failCount; break;
    case WorkState::Skip:      item.state = ItemState::Skip; ++m_skipCount; break;
    case WorkState::Cancelled: item.state = ItemState::Cancelled; break;
    }
    if (result.index < m_journal.items.size() && result.state != WorkState::Cancelled) {
        auto& entry = m_journal.items[result.index];
        entry.state = result.state == WorkState::Done ? batch_engine::JournalState::Done
                    : result.state == WorkState::Skip ? batch_engine::JournalState::Skipped
                                                      : batch_engine::JournalState::Failed;
        entry.output = result.output;
        writeJournal();
    }
    refreshQueueRow(result.index);
    m_progress->setValue(result.index + 1);
    // ETA：按已处理平均耗时外推剩余。
    const int done = result.index + 1;
    m_runDone = done;
    const int remain = int(m_queue.size()) - done;
    if (remain > 0 && m_elapsed.elapsed() > 0 && !m_cancelRequested) {
        const qint64 eta = m_elapsed.elapsed() / done * remain;
        m_runEtaSeconds = int((eta + 999) / 1000);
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
        }
    }
    m_running = false;
    QFile::remove(journalPath());   // 跑完或用户取消都不算中断
    publishProgress();
    m_lastRunMs = m_elapsed.elapsed();
    for (int i = 0; i < m_queue.size(); ++i) refreshQueueRow(i);   // 失败行底色只在结束后标
    setEditingLocked(false);
    m_startBtn->setEnabled(true);
    m_startBtn->setText(qtTrId("重新开始"));
    m_cancelBtn->setText(qtTrId("关闭"));
    m_cancelBtn->setEnabled(true);
    const qint64 secs = (m_lastRunMs + 999) / 1000;
    if (m_cancelRequested) {
        int untouched = 0;
        for (const QueueItem& q : std::as_const(m_queue))
            if (q.state == ItemState::Cancelled) ++untouched;
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
            .arg(tone(this, janus::plugin::ThemeToken::TextFaint).name()));
        m_statusText->setText(
            qtTrId("已取消 · %1 成功 · %2 跳过 · %3 失败 · %4 未处理")
                .arg(m_okCount).arg(m_skipCount).arg(m_failCount).arg(untouched));
        m_etaText->setText(qtTrId("已完成的输出保留在 %1").arg(QDir::toNativeSeparators(m_runSpec.dir)));
    } else {
        m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
            .arg((m_failCount + m_skipCount > 0 ? tone(this, janus::plugin::ThemeToken::Warning)
                                                : tone(this, janus::plugin::ThemeToken::Success)).name()));
        m_statusText->setText(
            qtTrId("完成 · %1 成功 · %2 跳过 · %3 失败")
                .arg(m_okCount).arg(m_skipCount).arg(m_failCount));
        m_etaText->setText(qtTrId("用时 %1 秒").arg(secs));
        m_progress->setValue(m_progress->maximum());
        showResult();
        if (m_runSpec.openWhenDone && m_okCount > 0)
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_runSpec.dir));
    }
    if (m_closeWhenIdle) QTimer::singleShot(0, this, &QWidget::close);
}

void BatchDialog::cancelRun() {
    if (!m_running || m_cancelRequested) return;
    m_cancelRequested = true;
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    m_cancelBtn->setText(qtTrId("取消中…"));
    m_cancelBtn->setEnabled(false);
    m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
        .arg(tone(this, janus::plugin::ThemeToken::Warning).name()));
    // 取消令牌在流水线里逐步轮询:手上这张会在下一个检查点停下(记为已取消),不会做完。
    m_statusText->setText(qtTrId("正在取消…"));
    m_etaText->setText(qtTrId("已完成的输出会保留"));
}

void BatchDialog::publishProgress() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;
    bus->publish(QString::fromUtf8(janus::core::topics::kTaskProgress), {
        {QStringLiteral("title"), qtTrId("批量处理")},
        {QStringLiteral("commandId"), QStringLiteral("com.janus.batch.dialog")},
        {QStringLiteral("running"), m_running},
        {QStringLiteral("done"), m_runDone},
        {QStringLiteral("total"), int(m_queue.size())},
        {QStringLiteral("current"), m_runCurrent},
        {QStringLiteral("etaSeconds"), m_runEtaSeconds},
    });
}

// ───────────── B9-T2 任务日志与恢复 ─────────────

QString BatchDialog::journalPath() const {
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        if (const QString custom = cfg->get(QStringLiteral("plugins/batch/journalPath"), QString()).toString();
            !custom.isEmpty())
            return custom;
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
         + QStringLiteral("/batch-journal.json");
}

void BatchDialog::writeJournal() {
    m_journal.updated = QDateTime::currentDateTime();
    const QString path = journalPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);   // 原子替换:中途断电也不会留下半截日志
    if (file.open(QIODevice::WriteOnly)) {
        file.write(batch_engine::journalToJson(m_journal));
        file.commit();
    }
}

void BatchDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (m_recoveryOffered || m_running) return;
    m_recoveryOffered = true;
    QTimer::singleShot(0, this, &BatchDialog::offerRecovery);
}

void BatchDialog::offerRecovery() {
    QFile file(journalPath());
    batch_engine::RunJournal journal;
    if (!file.open(QIODevice::ReadOnly) || !batch_engine::journalFromJson(file.readAll(), &journal)) return;
    file.close();
    const batch_engine::RecoveryPlan plan = batch_engine::planRecovery(journal);
    if (plan.remaining.isEmpty() && plan.failedPaths.isEmpty()) {
        QFile::remove(journalPath());   // 其实都做完了,只是没来得及删日志
        return;
    }

    auto* dlg = new QDialog(this);
    dlg->setObjectName(QStringLiteral("batchRecoverDialog"));
    dlg->setWindowTitle(qtTrId("恢复上次的批处理"));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    auto* col = new QVBoxLayout(dlg);
    col->setContentsMargins(20, 18, 20, 18);
    col->setSpacing(12);
    auto* head = new QLabel(qtTrId("上次的批处理没有做完"), dlg);
    QFont hf = head->font();
    hf.setPixelSize(15);
    hf.setWeight(QFont::DemiBold);
    head->setFont(hf);
    auto* summary = new QLabel(qtTrId("%1 中断：%2 张成功 · %3 张跳过 · %4 张失败 · %5 张未处理。")
                                   .arg(QLocale().toString(journal.updated, QStringLiteral("MM-dd HH:mm")))
                                   .arg(plan.done).arg(plan.skipped).arg(plan.failed).arg(plan.pending), dlg);
    summary->setObjectName(QStringLiteral("batchRecoverSummary"));
    summary->setWordWrap(true);
    col->addWidget(head);
    col->addWidget(summary);

    // 恢复前已核对:流水线按上次的来;改过的源文件和被删的输出会重做。
    auto* checks = new QFrame(dlg);
    checks->setProperty("janusBatchStep", QStringLiteral("on"));
    auto* cl = new QVBoxLayout(checks);
    cl->setContentsMargins(12, 10, 12, 10);
    cl->setSpacing(6);
    auto* checkHead = new QLabel(qtTrId("恢复前已核对"), checks);
    QFont cf = checkHead->font();
    cf.setWeight(QFont::DemiBold);
    checkHead->setFont(cf);
    cl->addWidget(checkHead);
    const QString ok = tone(this, janus::plugin::ThemeToken::Success).name();
    const QString warn = tone(this, janus::plugin::ThemeToken::Warning).name();
    const auto line = [&](const QString& mark, const QString& color, const QString& text) {
        auto* l = new QLabel(QStringLiteral("<span style=\"color:%1\">%2</span>&nbsp;&nbsp;%3")
                                 .arg(color, mark, text.toHtmlEscaped()), checks);
        l->setWordWrap(true);
        cl->addWidget(l);
    };
    const auto names = [](const QStringList& paths) {
        QStringList out;
        for (const QString& p : paths.mid(0, 3)) out << QFileInfo(p).completeBaseName();
        return out.join(QStringLiteral("、")) + (paths.size() > 3 ? QStringLiteral("…") : QString());
    };
    line(QStringLiteral("✓"), ok, journal.presetName.isEmpty()
             ? qtTrId("按上次的流水线和输出设置继续")
             : qtTrId("按上次的流水线和输出设置继续（预设 %1 v%2）").arg(journal.presetName).arg(journal.presetVersion));
    if (!plan.modified.isEmpty())
        line(QStringLiteral("!"), warn, qtTrId("%1 张输入在中断后被修改，会按新内容重新处理：%2")
                                            .arg(plan.modified.size()).arg(names(plan.modified)));
    if (!plan.outputsMissing.isEmpty())
        line(QStringLiteral("!"), warn, qtTrId("输出文件夹里 %1 个结果被删除：%2，会补做")
                                            .arg(plan.outputsMissing.size()).arg(names(plan.outputsMissing)));
    col->addWidget(checks);

    auto* buttons = new QHBoxLayout;
    const auto button = [&](const QString& text, const QString& name, bool primary) {
        auto* b = new QPushButton(text, dlg);
        b->setObjectName(name);
        b->setAutoDefault(false);
        if (primary) b->setProperty("janusPrimary", true);
        buttons->addWidget(b);
        return b;
    };
    auto* discard = button(qtTrId("放弃"), QStringLiteral("batchRecoverDiscard"), false);
    buttons->addStretch(1);
    auto* restart = button(qtTrId("全部重新开始"), QStringLiteral("batchRecoverRestart"), false);
    QPushButton* retry = plan.failedPaths.isEmpty() ? nullptr
        : button(qtTrId("只重试失败的 %1 张").arg(plan.failedPaths.size()), QStringLiteral("batchRecoverRetry"), false);
    QPushButton* resume = plan.remaining.isEmpty() ? nullptr
        : button(qtTrId("继续剩下的 %1 张").arg(plan.remaining.size()), QStringLiteral("batchRecoverContinue"), true);
    col->addLayout(buttons);

    connect(discard, &QPushButton::clicked, dlg, [this, dlg] {
        QFile::remove(journalPath());
        dlg->close();
    });
    connect(restart, &QPushButton::clicked, dlg, [this, dlg, journal, plan] {
        dlg->close();
        resumeFrom(journal, plan.all);
    });
    if (retry)
        connect(retry, &QPushButton::clicked, dlg, [this, dlg, journal, plan] {
            dlg->close();
            resumeFrom(journal, plan.failedPaths);
        });
    if (resume) {
        connect(resume, &QPushButton::clicked, dlg, [this, dlg, journal, plan] {
            dlg->close();
            resumeFrom(journal, plan.remaining);
        });
        resume->setDefault(true);
    }
    dlg->open();
}

void BatchDialog::resumeFrom(const batch_engine::RunJournal& journal, const QStringList& paths) {
    QFile::remove(journalPath());   // 新的一轮开跑时会重写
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
    // 运行 / 监控中流水线与输出设置不可改(设计:两栏淡显)。
    m_pipeColumn->setEnabled(!locked);
    m_settingsPage->setEnabled(!locked);
    m_addFiles->setEnabled(!locked);
    m_clearFiles->setEnabled(!locked);
    if (m_sourceSeg) m_sourceSeg->setEnabled(!locked);
    if (m_watchBtn) m_watchBtn->setEnabled(!locked);
}

QWidget* BatchDialog::buildWatchBar() {
    m_watchBar = new QFrame(this);
    m_watchBar->setObjectName(QStringLiteral("batchWatchBar"));
    const QColor ok = tone(this, janus::plugin::ThemeToken::Success);
    QColor soft = ok;
    soft.setAlpha(modeOf(this) == janus::plugin::ThemeMode::Dark ? 46 : 30);
    m_watchBar->setStyleSheet(QStringLiteral("QFrame#batchWatchBar{background:%1;border-bottom:1px solid %2;}")
                                  .arg(soft.name(QColor::HexArgb), ok.name()));
    auto* row = new QHBoxLayout(m_watchBar);
    row->setContentsMargins(16, 8, 16, 8);
    row->setSpacing(12);
    auto* icon = new QLabel(m_watchBar);
    icon->setPixmap(janus::ui::IconRepository::pixmap(QStringLiteral("eye"), ok, 16));
    auto* title = new QLabel(qtTrId("文件夹监控已开启"), m_watchBar);
    QFont bold = title->font();
    bold.setWeight(QFont::DemiBold);
    title->setFont(bold);
    title->setToolTip(qtTrId("只在你明确开启时运行；关闭窗口不会偷偷在后台继续。"));
    auto* stop = new QPushButton(qtTrId("停止监控"), m_watchBar);
    stop->setObjectName(QStringLiteral("batchWatchStop"));
    stop->setAutoDefault(false);
    connect(stop, &QPushButton::clicked, this, &BatchDialog::stopWatch);
    row->addWidget(icon);
    row->addWidget(title, 1);
    row->addWidget(stop);
    m_watchBar->hide();
    return m_watchBar;
}

QWidget* BatchDialog::buildWatchPage() {
    QHBoxLayout* head = nullptr;
    QVBoxLayout* col = nullptr;
    QFrame* card = columnCard(this, qtTrId("监控"), &head, &col);
    card->setObjectName(QStringLiteral("batchWatch"));
    head->addStretch(1);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(14, 14, 14, 14);
    body->setSpacing(12);

    auto* status = new QFrame(card);
    status->setObjectName(QStringLiteral("batchWatchStatus"));
    status->setProperty("janusChip", true);
    auto* statusRow = new QHBoxLayout(status);
    statusRow->setContentsMargins(12, 10, 12, 10);
    statusRow->setSpacing(10);
    m_watchDot = new QLabel(status);
    m_watchDot->setFixedSize(10, 10);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    m_watchState = new QLabel(status);
    m_watchState->setObjectName(QStringLiteral("batchWatchState"));
    QFont bold = m_watchState->font();
    bold.setWeight(QFont::DemiBold);
    m_watchState->setFont(bold);
    m_watchPaths = new QLabel(status);
    m_watchPaths->setObjectName(QStringLiteral("batchWatchPaths"));
    m_watchPaths->setFont(monoFont(font(), 12));
    m_watchPaths->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_watchPaths->setWordWrap(true);
    text->addWidget(m_watchState);
    text->addWidget(m_watchPaths);
    m_watchPause = new QPushButton(qtTrId("暂停"), status);
    m_watchPause->setObjectName(QStringLiteral("batchWatchPause"));
    m_watchPause->setAutoDefault(false);
    connect(m_watchPause, &QPushButton::clicked, this, [this] {
        m_watch->setPaused(!m_watch->paused());
        const bool paused = m_watch->paused();
        m_watchPause->setText(paused ? qtTrId("继续") : qtTrId("暂停"));
        m_watchState->setText(paused ? qtTrId("已暂停") : qtTrId("监控中"));
        m_watchDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;").arg(
            tone(this, paused ? janus::plugin::ThemeToken::Warning : janus::plugin::ThemeToken::Success).name()));
        if (!paused) watchNext();
    });
    statusRow->addWidget(m_watchDot);
    statusRow->addLayout(text, 1);
    statusRow->addWidget(m_watchPause);
    body->addWidget(status);

    // 固定规则:列出来让人放心,不做成可关的开关。
    for (const QString& rule : {qtTrId("跳过本任务自己的输出目录，避免循环处理"),
                                qtTrId("文件写完并稳定 3 秒后才处理"),
                                qtTrId("只处理图片，忽略视频和其他文件")}) {
        auto* line = new QHBoxLayout;
        line->setSpacing(8);
        auto* mark = new QLabel(card);
        mark->setPixmap(janus::ui::IconRepository::pixmap(QStringLiteral("check"),
                                                          tone(this, janus::plugin::ThemeToken::Success), 14));
        line->addWidget(mark);
        line->addWidget(new QLabel(rule, card), 1);
        body->addLayout(line);
    }

    m_watchLog = new QTreeWidget(card);
    m_watchLog->setObjectName(QStringLiteral("batchWatchLog"));
    m_watchLog->setAccessibleName(qtTrId("处理记录"));
    m_watchLog->setRootIsDecorated(false);
    m_watchLog->setHeaderHidden(true);
    m_watchLog->setColumnCount(3);
    m_watchLog->setSelectionMode(QAbstractItemView::NoSelection);
    m_watchLog->setFocusPolicy(Qt::NoFocus);
    m_watchLog->setColumnWidth(0, 52);
    m_watchLog->setColumnWidth(1, 200);
    body->addWidget(m_watchLog, 1);
    col->addLayout(body, 1);
    m_watchPage = card;
    return card;
}

bool BatchDialog::watching() const { return m_watch && m_watch->active(); }

void BatchDialog::setWatchStableMs(int ms) { m_watch->setStableMs(ms); }

bool BatchDialog::startWatch(const QString& dir) {
    if (m_running || watching() || dir.isEmpty() || !prepareRun()) return false;
    QStringList extensions;
    if (m_runSources)
        for (const QString& ext : m_runSources->supportedExtensions()) extensions << ext.toLower();
    if (!m_watch->start(dir, extensions, m_runSpec.dir)) {
        m_statusText->setText(qtTrId("无法监控这个文件夹"));
        return false;
    }
    m_runKeepSubdirs = false;
    m_runCommonRoot.clear();
    m_watchQueue.clear();
    m_watchBusy = false;
    m_watchDone = 0;
    m_watchLog->clear();
    m_watchState->setText(qtTrId("监控中"));
    m_watchPause->setText(qtTrId("暂停"));
    m_watchDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
                                  .arg(tone(this, janus::plugin::ThemeToken::Success).name()));
    m_watchPaths->setText(QStringLiteral("%1 → %2").arg(QDir::toNativeSeparators(m_watch->directory()),
                                                         QDir::toNativeSeparators(m_runSpec.dir)));
    setEditingLocked(true);
    m_startBtn->setEnabled(false);
    m_watchBar->show();
    m_rightStack->setCurrentWidget(m_watchPage);
    m_statusText->setText(qtTrId("监控中 · 已处理 %1 张").arg(0));
    m_etaText->clear();
    m_statusDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
                                   .arg(tone(this, janus::plugin::ThemeToken::Success).name()));
    return true;
}

void BatchDialog::stopWatch() {
    if (!watching()) return;
    m_watch->stop();
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);   // 正在处理的那张尽快停下
    m_watchQueue.clear();
    m_watchBar->hide();
    setEditingLocked(false);
    showSettings();
    refreshFooterIdle();
}

void BatchDialog::watchNext() {
    if (m_watchBusy || m_watchQueue.isEmpty() || !watching() || m_watch->paused()) return;
    const QString path = m_watchQueue.takeFirst();
    m_watchBusy = true;
    logWatch(path, qtTrId("处理中…"), janus::plugin::ThemeToken::AccentCyan);
    RunJob job;
    job.path = path;
    job.seq = ++m_seq;
    job.steps = m_runSteps;
    job.services = m_runServices;
    job.spec = m_runSpec;
    job.sources = m_runSources;
    job.cancelled = m_cancelFlag;
    job.presetName = m_presetName;
    m_watchWatcher->setProperty("watchPath", path);
    m_watchWatcher->setFuture(QtConcurrent::run(&m_workerPool, [job]() { return runOne(job); }));
}

void BatchDialog::logWatch(const QString& path, const QString& status, janus::plugin::ThemeToken toneId) {
    QTreeWidgetItem* row = nullptr;
    for (int i = 0; i < m_watchLog->topLevelItemCount() && !row; ++i)
        if (m_watchLog->topLevelItem(i)->data(1, Qt::UserRole).toString() == path) row = m_watchLog->topLevelItem(i);
    if (!row) {
        row = new QTreeWidgetItem;
        row->setData(1, Qt::UserRole, path);
        row->setText(1, QFileInfo(path).fileName());
        row->setFont(0, monoFont(font(), 12));
        row->setFont(1, monoFont(font(), 12));
        m_watchLog->insertTopLevelItem(0, row);
        while (m_watchLog->topLevelItemCount() > 200) delete m_watchLog->takeTopLevelItem(200);
    }
    row->setText(0, QTime::currentTime().toString(QStringLiteral("HH:mm")));
    row->setText(2, status);
    row->setToolTip(2, status);
    row->setForeground(2, tone(this, toneId));
}

void BatchDialog::closeEvent(QCloseEvent* event) {
    stopWatch();   // 关掉窗口就停:不在后台偷偷继续
    if (m_running || !m_previewWatchers.isEmpty() || !m_thumbWatchers.isEmpty()) {
        m_closeWhenIdle = true;
        if (m_running) cancelRun();
        if (m_thumbCancel) m_thumbCancel->store(true, std::memory_order_release);
        if (m_previewGeneration)
            m_previewGeneration->fetch_add(1, std::memory_order_acq_rel);
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}
