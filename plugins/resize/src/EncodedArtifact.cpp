// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mg-chao
// Adapted from mg-chao/snow-apps, commit 4079db7160efcf9dff2c4ba413131dbe74659bb2,
// snow_image_viewer/src/editing/encoded_artifact.cpp.
// JanusPic modifications (2026): QFile/QTemporaryFile replace Snow image I/O;
// retain shared cleanup ownership and bounded copy loops, add QSaveFile commit.
#include "EncodedArtifact.h"

#include <QCoreApplication>
#include <QFile>
#include <QIODevice>
#include <QSaveFile>
#include <QTemporaryFile>
#include <algorithm>

namespace resize_export {
namespace {
void setError(QString* error, const QString& message) {
    if (error) *error = message;
}
struct TemporaryOwner {
    QString path;
    ~TemporaryOwner() { QFile::remove(path); }
};
}

EncodedArtifact::EncodedArtifact(QString format, qint64 byteSize, QString path,
                                 std::shared_ptr<const void> cleanupOwner)
    : m_cleanupOwner(std::move(cleanupOwner)), m_format(std::move(format)),
      m_byteSize(byteSize), m_path(std::move(path)) {}

std::shared_ptr<const EncodedArtifact> EncodedArtifact::adopt(
        const QString& format, std::unique_ptr<QTemporaryFile> file, QString* error) {
    if (format.isEmpty() || !file || !file->isOpen() || !file->flush()
        || file->size() <= 0) {
        setError(error, qtTrId("临时导出文件无效或无法写入。"));
        return {};
    }
    const qint64 size = file->size();
    const QString path = file->fileName();
    // QTemporaryFile is a QObject created in the encoder thread. Destroy it in
    // that thread; transfer only a plain path cleanup owner across threads.
    auto owner = std::make_shared<TemporaryOwner>();
    owner->path = path;
    file->setAutoRemove(false);
    file->close();
    return std::shared_ptr<const EncodedArtifact>(
        new EncodedArtifact(format, size, path, std::move(owner)));
}

bool EncodedArtifact::copyTo(QIODevice& destination, QString* error) const {
    if (!destination.isWritable()) {
        setError(error, qtTrId("导出目标不可写。"));
        return false;
    }
    QFile input(m_path);
    if (!input.open(QIODevice::ReadOnly) || input.size() != m_byteSize) {
        setError(error, qtTrId("临时导出文件不可读或已改变，请重新生成。"));
        return false;
    }
    constexpr qint64 kChunkBytes = 1024 * 1024;
    QByteArray buffer;
    try {
        buffer.resize(kChunkBytes);
    } catch (...) {
        setError(error, qtTrId("无法分配导出写入缓冲区。"));
        return false;
    }
    qint64 offset = 0;
    while (offset < m_byteSize) {
        const qint64 requested = std::min(kChunkBytes, m_byteSize - offset);
        const qint64 read = input.read(buffer.data(), requested);
        if (read <= 0) {
            setError(error, qtTrId("临时导出文件读取失败。"));
            return false;
        }
        qint64 consumed = 0;
        while (consumed < read) {
            const qint64 written = destination.write(buffer.constData() + consumed,
                                                     read - consumed);
            if (written <= 0) {
                setError(error, destination.errorString());
                return false;
            }
            consumed += written;
        }
        offset += read;
    }
    return true;
}

bool EncodedArtifact::saveTo(const QString& destination, QString* error) const {
    QSaveFile output(destination);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        setError(error, output.errorString());
        return false;
    }
    if (!copyTo(output, error)) {
        output.cancelWriting();
        return false;
    }
    if (!output.commit()) {
        setError(error, output.errorString());
        return false;
    }
    return true;
}
} // namespace resize_export
