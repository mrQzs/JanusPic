#include "BatchJournalCoordinator.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/ThemeTypes.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVBoxLayout>

QString BatchJournalCoordinator::journalPath(janus::core::ICoreContext* ctx) const {
    if (auto* cfg = ctx ? ctx->config() : nullptr) {
        if (const QString custom = cfg->get(QStringLiteral("plugins/batch/journalPath"), QString()).toString();
            !custom.isEmpty()) {
            return custom;
        }
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
         + QStringLiteral("/batch-journal.json");
}

void BatchJournalCoordinator::writeJournal(janus::core::ICoreContext* ctx) {
    m_journal.updated = QDateTime::currentDateTime();
    const QString path = journalPath(ctx);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(batch_engine::journalToJson(m_journal));
        file.commit();
    }
}

void BatchJournalCoordinator::beginRun(const QString& presetName,
                                       int presetVersion,
                                       const QVector<batch_engine::Step>& steps,
                                       const batch_engine::OutputSpec& spec,
                                       bool keepSubdirs,
                                       const QVector<batch_internal::QueueItem>& queue,
                                       janus::core::ICoreContext* ctx) {
    m_journal = {};
    m_journal.started = QDateTime::currentDateTime();
    m_journal.presetName = presetName;
    m_journal.presetVersion = presetVersion;
    m_journal.steps = steps;
    m_journal.output = spec;
    m_journal.keepSubdirs = keepSubdirs;
    m_journal.items.reserve(queue.size());
    for (const auto& q : queue) {
        const QFileInfo info(q.path);
        m_journal.items.push_back({q.path, info.size(), info.lastModified(),
                                   batch_engine::JournalState::Pending, {}});
    }
    writeJournal(ctx);
}

void BatchJournalCoordinator::recordResult(int index,
                                           batch_internal::WorkState state,
                                           const QString& output,
                                           janus::core::ICoreContext* ctx) {
    if (index < 0 || index >= m_journal.items.size()
        || state == batch_internal::WorkState::Cancelled) {
        return;
    }
    auto& entry = m_journal.items[index];
    entry.state = state == batch_internal::WorkState::Done ? batch_engine::JournalState::Done
                : state == batch_internal::WorkState::Skip ? batch_engine::JournalState::Skipped
                                                           : batch_engine::JournalState::Failed;
    entry.output = output;
    writeJournal(ctx);
}

void BatchJournalCoordinator::clearJournal(janus::core::ICoreContext* ctx) {
    QFile::remove(journalPath(ctx));
}

void BatchJournalCoordinator::offerRecoveryIfNeeded(
    QWidget* parent,
    janus::core::ICoreContext* ctx,
    bool running,
    const std::function<void(const batch_engine::RunJournal&, const QStringList&)>& onResume) {
    if (m_recoveryOffered || running) return;
    m_recoveryOffered = true;

    QFile file(journalPath(ctx));
    batch_engine::RunJournal journal;
    if (!file.open(QIODevice::ReadOnly) || !batch_engine::journalFromJson(file.readAll(), &journal))
        return;
    file.close();

    const batch_engine::RecoveryPlan plan = batch_engine::planRecovery(journal);
    if (plan.remaining.isEmpty() && plan.failedPaths.isEmpty()) {
        QFile::remove(journalPath(ctx));
        return;
    }

    auto* dlg = new QDialog(parent);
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

    auto* summary = new QLabel(
        qtTrId("%1 中断：%2 张成功 · %3 张跳过 · %4 张失败 · %5 张未处理。")
            .arg(QLocale().toString(journal.updated, QStringLiteral("MM-dd HH:mm")))
            .arg(plan.done).arg(plan.skipped).arg(plan.failed).arg(plan.pending),
        dlg);
    summary->setObjectName(QStringLiteral("batchRecoverSummary"));
    summary->setWordWrap(true);
    col->addWidget(head);
    col->addWidget(summary);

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

    const QString ok = batch_internal::themeTone(janus::plugin::ThemeToken::Success).name();
    const QString warn = batch_internal::themeTone(janus::plugin::ThemeToken::Warning).name();
    const auto addLine = [&](const QString& mark, const QString& color, const QString& text) {
        auto* l = new QLabel(QStringLiteral("<span style=\"color:%1\">%2</span>&nbsp;&nbsp;%3")
                                 .arg(color, mark, text.toHtmlEscaped()),
                             checks);
        l->setWordWrap(true);
        cl->addWidget(l);
    };
    const auto names = [](const QStringList& paths) {
        QStringList out;
        for (const QString& p : paths.mid(0, 3)) out << QFileInfo(p).completeBaseName();
        return out.join(QStringLiteral("、")) + (paths.size() > 3 ? QStringLiteral("…") : QString());
    };
    addLine(QStringLiteral("✓"), ok,
            journal.presetName.isEmpty()
                ? qtTrId("按上次的流水线和输出设置继续")
                : qtTrId("按上次的流水线和输出设置继续（预设 %1 v%2）")
                      .arg(journal.presetName).arg(journal.presetVersion));
    if (!plan.modified.isEmpty()) {
        addLine(QStringLiteral("!"), warn,
                qtTrId("%1 张输入在中断后被修改，会按新内容重新处理：%2")
                    .arg(plan.modified.size()).arg(names(plan.modified)));
    }
    if (!plan.outputsMissing.isEmpty()) {
        addLine(QStringLiteral("!"), warn,
                qtTrId("输出文件夹里 %1 个结果被删除：%2，会补做")
                    .arg(plan.outputsMissing.size()).arg(names(plan.outputsMissing)));
    }
    col->addWidget(checks);

    auto* buttons = new QHBoxLayout;
    const auto addButton = [&](const QString& text, const QString& name, bool primary) {
        auto* b = new QPushButton(text, dlg);
        b->setObjectName(name);
        b->setAutoDefault(false);
        if (primary) b->setProperty("janusPrimary", true);
        buttons->addWidget(b);
        return b;
    };
    auto* discard = addButton(qtTrId("放弃"), QStringLiteral("batchRecoverDiscard"), false);
    buttons->addStretch(1);
    auto* restart = addButton(qtTrId("全部重新开始"), QStringLiteral("batchRecoverRestart"), false);
    QPushButton* retry = plan.failedPaths.isEmpty()
        ? nullptr
        : addButton(qtTrId("只重试失败的 %1 张").arg(plan.failedPaths.size()),
                    QStringLiteral("batchRecoverRetry"), false);
    QPushButton* resume = plan.remaining.isEmpty()
        ? nullptr
        : addButton(qtTrId("继续剩下的 %1 张").arg(plan.remaining.size()),
                    QStringLiteral("batchRecoverContinue"), true);
    col->addLayout(buttons);

    const QString jPath = journalPath(ctx);
    QObject::connect(discard, &QPushButton::clicked, dlg, [jPath, dlg] {
        QFile::remove(jPath);
        dlg->close();
    });
    QObject::connect(restart, &QPushButton::clicked, dlg, [dlg, journal, plan, onResume] {
        dlg->close();
        if (onResume) onResume(journal, plan.all);
    });
    if (retry) {
        QObject::connect(retry, &QPushButton::clicked, dlg, [dlg, journal, plan, onResume] {
            dlg->close();
            if (onResume) onResume(journal, plan.failedPaths);
        });
    }
    if (resume) {
        QObject::connect(resume, &QPushButton::clicked, dlg, [dlg, journal, plan, onResume] {
            dlg->close();
            if (onResume) onResume(journal, plan.remaining);
        });
        resume->setDefault(true);
    }
    dlg->open();
}
