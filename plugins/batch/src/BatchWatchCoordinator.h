#pragma once

#include "BatchTypes.h"

#include "janus/plugin/ThemeTypes.h"

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class BatchRunCoordinator;
class FolderWatch;
class QFrame;
class QLabel;
class QPushButton;
class QTreeWidget;
class QWidget;

class BatchWatchCoordinator final : public QObject {
    Q_OBJECT
public:
    explicit BatchWatchCoordinator(BatchRunCoordinator* runner, QObject* parent = nullptr);

    QWidget* buildWatchBar(QWidget* parent);
    QWidget* buildWatchPage(QWidget* parent);

    QWidget* watchPage() const { return m_watchPage; }
    bool watching() const;
    bool paused() const;
    int processedCount() const { return m_watchDone; }
    void setStableMs(int ms);

    bool beginWatch(const QString& dir, const QString& presetName);
    void stopWatch();
    void applyTheme(janus::plugin::ThemeMode mode, QLabel* footerStatusDot);

    void disconnectAndStop();

signals:
    void stopRequested();
    void watchFailed(const QString& reason);
    void footerStatusChanged(const QString& statusText,
                             janus::plugin::ThemeToken dotToken,
                             bool clearEta);

private:
    void watchNext();
    void logWatch(const QString& path, const QString& status, janus::plugin::ThemeToken toneId);

    BatchRunCoordinator* m_runner = nullptr;
    FolderWatch* m_watch = nullptr;
    QFutureWatcher<batch_internal::WorkResult>* m_watchWatcher = nullptr;
    QStringList m_watchQueue;
    bool m_watchBusy = false;
    int m_watchDone = 0;
    QString m_presetName;

    QFrame* m_watchBar = nullptr;
    QLabel* m_watchIcon = nullptr;
    QVector<QLabel*> m_watchRuleIcons;
    QWidget* m_watchPage = nullptr;
    QLabel* m_watchDot = nullptr;
    QLabel* m_watchState = nullptr;
    QLabel* m_watchPaths = nullptr;
    QPushButton* m_watchPause = nullptr;
    QTreeWidget* m_watchLog = nullptr;
};
