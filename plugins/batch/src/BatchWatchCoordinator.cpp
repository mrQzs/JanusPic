#include "BatchWatchCoordinator.h"

#include "BatchRunCoordinator.h"
#include "FolderWatch.h"
#include "janus/core/IImageSource.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/ThemeTokens.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTime>
#include <QTreeWidget>
#include <QVBoxLayout>

BatchWatchCoordinator::BatchWatchCoordinator(BatchRunCoordinator* runner, QObject* parent)
    : QObject(parent), m_runner(runner) {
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

    m_watchWatcher = new QFutureWatcher<batch_internal::WorkResult>(this);
    connect(m_watchWatcher, &QFutureWatcher<batch_internal::WorkResult>::finished, this, [this] {
        if (!m_watchWatcher->future().isValid()) return;
        const batch_internal::WorkResult r = m_watchWatcher->result();
        m_watchBusy = false;
        const QString path = m_watchWatcher->property("watchPath").toString();
        if (!m_watch->active()) return;
        if (!r.output.isEmpty()) m_watch->skip(r.output);
        switch (r.state) {
        case batch_internal::WorkState::Done:
            ++m_watchDone;
            logWatch(path, qtTrId("完成"), janus::plugin::ThemeToken::Success);
            break;
        case batch_internal::WorkState::Skip:
            logWatch(path, r.detail, janus::plugin::ThemeToken::Warning);
            break;
        case batch_internal::WorkState::Err:
            logWatch(path, r.detail, janus::plugin::ThemeToken::Danger);
            break;
        case batch_internal::WorkState::Cancelled:
            break;
        }
        emit footerStatusChanged(qtTrId("监控中 · 已处理 %1 张").arg(m_watchDone),
                                 janus::plugin::ThemeToken::Success, false);
        watchNext();
    });
}

QWidget* BatchWatchCoordinator::buildWatchBar(QWidget* parent) {
    m_watchBar = new QFrame(parent);
    m_watchBar->setObjectName(QStringLiteral("batchWatchBar"));
    const auto mode = janus::plugin::themeMode();
    const QColor ok = janus::uikit::tokenColor(janus::plugin::ThemeToken::Success, mode);
    QColor soft = ok;
    soft.setAlpha(mode == janus::plugin::ThemeMode::Dark ? 46 : 30);
    m_watchBar->setStyleSheet(QStringLiteral("QFrame#batchWatchBar{background:%1;border-bottom:1px solid %2;}")
                                  .arg(soft.name(QColor::HexArgb), ok.name()));
    auto* row = new QHBoxLayout(m_watchBar);
    row->setContentsMargins(16, 8, 16, 8);
    row->setSpacing(12);
    m_watchIcon = new QLabel(m_watchBar);
    m_watchIcon->setPixmap(janus::uikit::IconRepository::pixmap(QStringLiteral("eye"), ok, 16));
    auto* title = new QLabel(qtTrId("文件夹监控已开启"), m_watchBar);
    QFont bold = title->font();
    bold.setWeight(QFont::DemiBold);
    title->setFont(bold);
    title->setToolTip(qtTrId("只在你明确开启时运行；关闭窗口不会偷偷在后台继续。"));
    auto* stop = new QPushButton(qtTrId("停止监控"), m_watchBar);
    stop->setObjectName(QStringLiteral("batchWatchStop"));
    stop->setAutoDefault(false);
    connect(stop, &QPushButton::clicked, this, &BatchWatchCoordinator::stopRequested);
    row->addWidget(m_watchIcon);
    row->addWidget(title, 1);
    row->addWidget(stop);
    m_watchBar->hide();
    return m_watchBar;
}

QWidget* BatchWatchCoordinator::buildWatchPage(QWidget* parent) {
    QHBoxLayout* head = nullptr;
    QVBoxLayout* col = nullptr;
    QFrame* card = batch_internal::makeBatchColumnCard(parent, qtTrId("监控"), &head, &col);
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
    m_watchPaths->setFont(janus::plugin::monoFont(parent->font(), 12));
    m_watchPaths->setProperty("janusRole", QStringLiteral("editSectionNote"));
    m_watchPaths->setWordWrap(true);
    text->addWidget(m_watchState);
    text->addWidget(m_watchPaths);
    m_watchPause = new QPushButton(qtTrId("暂停"), status);
    m_watchPause->setObjectName(QStringLiteral("batchWatchPause"));
    m_watchPause->setAutoDefault(false);
    connect(m_watchPause, &QPushButton::clicked, this, [this] {
        m_watch->setPaused(!m_watch->paused());
        const bool isPaused = m_watch->paused();
        m_watchPause->setText(isPaused ? qtTrId("继续") : qtTrId("暂停"));
        m_watchState->setText(isPaused ? qtTrId("已暂停") : qtTrId("监控中"));
        m_watchDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;").arg(
            batch_internal::themeTone(isPaused ? janus::plugin::ThemeToken::Warning
                                               : janus::plugin::ThemeToken::Success).name()));
        if (!isPaused) watchNext();
    });
    statusRow->addWidget(m_watchDot);
    statusRow->addLayout(text, 1);
    statusRow->addWidget(m_watchPause);
    body->addWidget(status);

    for (const QString& rule : {qtTrId("跳过本任务自己的输出目录，避免循环处理"),
                                qtTrId("文件写完并稳定 3 秒后才处理"),
                                qtTrId("只处理图片，忽略视频和其他文件")}) {
        auto* line = new QHBoxLayout;
        line->setSpacing(8);
        auto* mark = new QLabel(card);
        mark->setPixmap(janus::uikit::IconRepository::pixmap(
            QStringLiteral("check"),
            batch_internal::themeTone(janus::plugin::ThemeToken::Success), 14));
        m_watchRuleIcons.push_back(mark);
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

bool BatchWatchCoordinator::watching() const {
    return m_watch && m_watch->active();
}

bool BatchWatchCoordinator::paused() const {
    return m_watch && m_watch->paused();
}

void BatchWatchCoordinator::setStableMs(int ms) {
    if (m_watch) m_watch->setStableMs(ms);
}

bool BatchWatchCoordinator::beginWatch(const QString& dir, const QString& presetName) {
    if (!m_runner) return false;
    m_presetName = presetName;
    QStringList extensions;
    if (auto* sources = m_runner->frozenSources()) {
        for (const QString& ext : sources->supportedExtensions()) extensions << ext.toLower();
    }
    if (!m_watch->start(dir, extensions, m_runner->frozenSpec().dir)) {
        emit watchFailed(qtTrId("无法监控这个文件夹"));
        return false;
    }
    m_runner->clearWatchRunScope();
    m_watchQueue.clear();
    m_watchBusy = false;
    m_watchDone = 0;
    m_watchLog->clear();
    m_watchState->setText(qtTrId("监控中"));
    m_watchPause->setText(qtTrId("暂停"));
    m_watchDot->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;")
                                  .arg(batch_internal::themeTone(janus::plugin::ThemeToken::Success).name()));
    m_watchPaths->setText(QStringLiteral("%1 → %2").arg(
        QDir::toNativeSeparators(m_watch->directory()),
        QDir::toNativeSeparators(m_runner->frozenSpec().dir)));
    m_watchBar->show();
    emit footerStatusChanged(qtTrId("监控中 · 已处理 %1 张").arg(0),
                             janus::plugin::ThemeToken::Success, true);
    return true;
}

void BatchWatchCoordinator::stopWatch() {
    if (!watching()) return;
    m_watch->stop();
    if (m_runner) m_runner->cancelFlag();
    m_watchQueue.clear();
    m_watchBar->hide();
}

void BatchWatchCoordinator::applyTheme(janus::plugin::ThemeMode mode, QLabel* footerStatusDot) {
    const QColor ok = janus::uikit::tokenColor(janus::plugin::ThemeToken::Success, mode);
    if (m_watchBar) {
        QColor soft = ok;
        soft.setAlpha(mode == janus::plugin::ThemeMode::Dark ? 46 : 30);
        const QString qss = QStringLiteral(
            "QFrame#batchWatchBar{background:%1;border-bottom:1px solid %2;}")
            .arg(soft.name(QColor::HexArgb), ok.name());
        if (m_watchBar->styleSheet() != qss) m_watchBar->setStyleSheet(qss);
    }
    if (m_watchIcon) {
        m_watchIcon->setPixmap(janus::uikit::IconRepository::pixmap(QStringLiteral("eye"), ok, 16));
    }
    for (QLabel* mark : std::as_const(m_watchRuleIcons)) {
        if (mark) {
            mark->setPixmap(janus::uikit::IconRepository::pixmap(QStringLiteral("check"), ok, 14));
        }
    }
    if (m_watchDot && watching() && m_watch) {
        const bool isPaused = m_watch->paused();
        const QColor dotColor = janus::uikit::tokenColor(
            isPaused ? janus::plugin::ThemeToken::Warning : janus::plugin::ThemeToken::Success, mode);
        const QString dotQss = QStringLiteral("background:%1;border-radius:5px;").arg(dotColor.name());
        if (m_watchDot->styleSheet() != dotQss) m_watchDot->setStyleSheet(dotQss);
        if (footerStatusDot && !isPaused && footerStatusDot->styleSheet() != dotQss) {
            footerStatusDot->setStyleSheet(dotQss);
        }
    }
}

void BatchWatchCoordinator::disconnectAndStop() {
    if (m_watchWatcher) disconnect(m_watchWatcher, nullptr, this, nullptr);
    if (m_watch) m_watch->stop();
}

void BatchWatchCoordinator::watchNext() {
    if (m_watchBusy || m_watchQueue.isEmpty() || !watching() || paused() || !m_runner)
        return;
    const QString path = m_watchQueue.takeFirst();
    m_watchBusy = true;
    logWatch(path, qtTrId("处理中…"), janus::plugin::ThemeToken::AccentCyan);
    m_runner->submitWatchJob(path, m_presetName, m_watchWatcher);
}

void BatchWatchCoordinator::logWatch(const QString& path,
                                     const QString& status,
                                     janus::plugin::ThemeToken toneId) {
    QTreeWidgetItem* row = nullptr;
    for (int i = 0; i < m_watchLog->topLevelItemCount() && !row; ++i) {
        if (m_watchLog->topLevelItem(i)->data(1, Qt::UserRole).toString() == path)
            row = m_watchLog->topLevelItem(i);
    }
    if (!row) {
        row = new QTreeWidgetItem;
        row->setData(1, Qt::UserRole, path);
        row->setText(1, QFileInfo(path).fileName());
        const QFont baseFont = m_watchLog->font();
        row->setFont(0, janus::plugin::monoFont(baseFont, 12));
        row->setFont(1, janus::plugin::monoFont(baseFont, 12));
        m_watchLog->insertTopLevelItem(0, row);
        while (m_watchLog->topLevelItemCount() > 200)
            delete m_watchLog->takeTopLevelItem(200);
    }
    row->setText(0, QTime::currentTime().toString(QStringLiteral("HH:mm")));
    row->setText(2, status);
    row->setToolTip(2, status);
    row->setForeground(2, batch_internal::themeTone(toneId));
}
