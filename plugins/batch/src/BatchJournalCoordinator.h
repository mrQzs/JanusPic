#pragma once

#include "BatchTypes.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QWidget;

namespace janus::core {
class ICoreContext;
}

class BatchJournalCoordinator final {
public:
    QString journalPath(janus::core::ICoreContext* ctx) const;

    void beginRun(const QString& presetName,
                  int presetVersion,
                  const QVector<batch_engine::Step>& steps,
                  const batch_engine::OutputSpec& spec,
                  bool keepSubdirs,
                  const QVector<batch_internal::QueueItem>& queue,
                  janus::core::ICoreContext* ctx);

    void recordResult(int index,
                      batch_internal::WorkState state,
                      const QString& output,
                      janus::core::ICoreContext* ctx);

    void clearJournal(janus::core::ICoreContext* ctx);

    void offerRecoveryIfNeeded(
        QWidget* parent,
        janus::core::ICoreContext* ctx,
        bool running,
        const std::function<void(const batch_engine::RunJournal&, const QStringList&)>& onResume);

private:
    void writeJournal(janus::core::ICoreContext* ctx);

    batch_engine::RunJournal m_journal;
    bool m_recoveryOffered = false;
};
