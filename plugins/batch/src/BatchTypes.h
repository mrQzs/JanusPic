#pragma once

#include "BatchEngine.h"

#include "janus/core/ImageMetadata.h"
#include "janus/plugin/ThemeTypes.h"

#include <QColor>
#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

class QFrame;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

namespace janus::core {
class IImageSourceRegistry;
}

namespace batch_internal {

enum class ItemState { Wait, Run, Done, Err, Skip, Cancelled };
enum class WorkState { Done, Err, Skip, Cancelled };

struct WorkResult {
    int index = -1;
    WorkState state = WorkState::Err;
    QString detail;
    QString output;
};

struct PreviewResult {
    quint64 generation = 0;
    QString path;
    QImage before;
    QImage after;
    QSize sourceSize;
    janus::core::ImageMetadata metadata;
};

struct RunJob {
    int index = -1;
    QString path;
    int seq = 0;
    QVector<batch_engine::Step> steps;
    batch_engine::Services services;
    batch_engine::OutputSpec spec;
    QString commonRoot;
    bool keepSubdirs = false;
    janus::core::IImageSourceRegistry* sources = nullptr;
    std::shared_ptr<std::atomic_bool> cancelled;
    QString presetName;
};

struct QueueItem {
    QString path;
    ItemState state = ItemState::Wait;
    QString detail;
    QString output;
    qint64 bytes = 0;
};

QString formatBatchBytes(qint64 bytes);
QString formatBatchExifCaption(const janus::core::ImageMetadata& meta);
QColor themeTone(janus::plugin::ThemeToken token);
QString stepIconName(batch_engine::StepType type);
QString commonRootOf(const QVector<QString>& dirs);

QPushButton* makeBatchFlatButton(const QString& text, const QString& objectName,
                                 QWidget* parent, bool accent);
QLabel* makeBatchChipLabel(QWidget* parent, const QString& objectName);
QFrame* makeBatchColumnCard(QWidget* parent, const QString& title,
                            QHBoxLayout** headRow, QVBoxLayout** body);

}  // namespace batch_internal
