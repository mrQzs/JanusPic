#include "BatchTypes.h"

#include "janus/base/ByteSizeFormat.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/ThemeTokens.h"

#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace batch_internal {

QString formatBatchBytes(qint64 bytes) {
    janus::base::BinarySizeFormatOptions opts;
    opts.compactOver100Mb = true;
    opts.mbDecimals = 1;
    return janus::base::formatBinaryDataSize(bytes, opts);
}

QString formatBatchExifCaption(const janus::core::ImageMetadata& meta) {
    janus::core::ExifCaptionOptions opts;
    opts.requireHasExif = false;
    opts.requireCameraModel = true;
    opts.includeFocalLength = true;
    return janus::core::formatExifCaption(meta, opts);
}

QColor themeTone(janus::plugin::ThemeToken token) {
    return janus::uikit::tokenColor(token, janus::plugin::themeMode());
}

QString stepIconName(batch_engine::StepType type) {
    switch (type) {
    case batch_engine::StepType::Resize:           return QStringLiteral("resize");
    case batch_engine::StepType::ColorPreset:      return QStringLiteral("adjust");
    case batch_engine::StepType::Watermark:        return QStringLiteral("watermark");
    case batch_engine::StepType::CropRatio:        return QStringLiteral("crop");
    case batch_engine::StepType::Frame:            return QStringLiteral("border");
    case batch_engine::StepType::AutoEnhance:      return QStringLiteral("enhance");
    case batch_engine::StepType::RemoveBackground: return QStringLiteral("ai");
    case batch_engine::StepType::RotateExif:       return QStringLiteral("rotate-cw");
    case batch_engine::StepType::Filter:           return QStringLiteral("filter");
    }
    return QStringLiteral("adjust");
}

QString commonRootOf(const QVector<QString>& dirs) {
    if (dirs.isEmpty()) return {};
    const auto isPrefix = [](const QString& root, const QString& path) {
        if (!path.startsWith(root, Qt::CaseInsensitive)) return false;
        return path.size() == root.size()
            || root.endsWith(QLatin1Char('/'))
            || path.at(root.size()) == QLatin1Char('/');
    };
    const auto atUncShareRoot = [](const QString& root) {
        return root.startsWith(QStringLiteral("//"))
            && root.count(QLatin1Char('/')) <= 3;
    };
    QString root = QDir(dirs.first()).absolutePath();
    for (const QString& d : dirs) {
        const QString p = QDir(d).absolutePath();
        while (!isPrefix(root, p)) {
            if (atUncShareRoot(root)) return {};
            const QString parent = QFileInfo(root).path();
            if (parent == root) return {};
            root = parent;
        }
    }
    return root;
}

QPushButton* makeBatchFlatButton(const QString& text, const QString& objectName,
                                 QWidget* parent, bool accent) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(objectName);
    b->setProperty("janusToolFlat", accent ? QStringLiteral("accent") : QStringLiteral("muted"));
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QLabel* makeBatchChipLabel(QWidget* parent, const QString& objectName) {
    auto* l = new QLabel(parent);
    l->setObjectName(objectName);
    l->setProperty("janusRole", QStringLiteral("toolListCount"));
    l->setFixedHeight(20);
    return l;
}

QFrame* makeBatchColumnCard(QWidget* parent, const QString& title,
                            QHBoxLayout** headRow, QVBoxLayout** body) {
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

}  // namespace batch_internal
