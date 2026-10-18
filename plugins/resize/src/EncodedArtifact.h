// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mg-chao
// Adapted from mg-chao/snow-apps, commit 4079db7160efcf9dff2c4ba413131dbe74659bb2,
// snow_image_viewer/src/editing/encoded_artifact.{h,cpp}.
// JanusPic modifications (2026): Qt temporary-file ownership, Qt I/O and atomic save.
#pragma once

#include <QString>
#include <memory>

class QIODevice;
class QTemporaryFile;

namespace resize_export {

// Immutable encoded bytes. The shared cleanup owner outlives every reader and
// removes its temporary file when the last artifact reference is released.
class EncodedArtifact final {
public:
    static std::shared_ptr<const EncodedArtifact> adopt(
        const QString& format, std::unique_ptr<QTemporaryFile> file,
        QString* error = nullptr);

    qint64 byteSize() const noexcept { return m_byteSize; }
    const QString& path() const noexcept { return m_path; }
    const QString& format() const noexcept { return m_format; }
    bool copyTo(QIODevice& destination, QString* error = nullptr) const;
    bool saveTo(const QString& destination, QString* error = nullptr) const;

private:
    EncodedArtifact(QString format, qint64 byteSize, QString path,
                    std::shared_ptr<const void> cleanupOwner);
    std::shared_ptr<const void> m_cleanupOwner;
    QString m_format;
    qint64 m_byteSize = 0;
    QString m_path;
};

} // namespace resize_export
