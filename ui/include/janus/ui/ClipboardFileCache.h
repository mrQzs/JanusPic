// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/storage/clipboardfilecache.h
// The export-directory lifetime and expiry locking are adapted to JanusPic's
// clipboard image import path.

#pragma once

#include <QDateTime>
#include <QMutex>
#include <QString>
#include <QTemporaryDir>

#include <memory>

class QLockFile;

namespace janus::ui {

// Completed clipboard imports have a disk lifetime independent of the
// clipboard publication and the staging owner's destruction. Failed or
// abandoned staging directories remain RAII-cleaned.
class ClipboardFileCache final {
public:
    static constexpr int RetentionDays = 7;

    class ExportDirectory final {
    public:
        ~ExportDirectory();
        [[nodiscard]] QString path() const;
        void retain();

    private:
        friend class ClipboardFileCache;
        explicit ExportDirectory(const QString& pathTemplate);
        QTemporaryDir m_directory;
        // Destroy the lock before removing an uncommitted staging directory.
        std::unique_ptr<QLockFile> m_lock;
        QString m_error;
    };

    explicit ClipboardFileCache(QString root);
    [[nodiscard]] static ClipboardFileCache& shared();
    [[nodiscard]] std::unique_ptr<ExportDirectory>
    createDirectory(QString* error,
                    QDateTime now = QDateTime::currentDateTimeUtc());
    // Expiry is based on the export directory timestamp, never on clipboard
    // ownership or the source image's requested filename timestamp.
    void removeExpired(QDateTime now = QDateTime::currentDateTimeUtc()) const;
    // path 是否落在本缓存目录里(会按保留期回收;另存建议不该指向这里)。
    [[nodiscard]] bool contains(const QString& path) const;

private:
    QString m_root;
    mutable QMutex m_cleanupMutex;
    mutable QDateTime m_nextCleanup;
};

}  // namespace janus::ui
