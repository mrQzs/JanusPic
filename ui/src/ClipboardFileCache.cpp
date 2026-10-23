// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted for JanusPic on 2026-10-19 from Snow Apps:
// https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/storage/clipboardfilecache.cpp

#include "janus/ui/ClipboardFileCache.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QMutexLocker>

#include <utility>

namespace janus::ui {

ClipboardFileCache::ExportDirectory::ExportDirectory(const QString& pathTemplate)
    : m_directory(pathTemplate) {
    if (!m_directory.isValid()) {
        m_error = m_directory.errorString();
        return;
    }
    m_lock = std::make_unique<QLockFile>(
        m_directory.filePath(QStringLiteral(".lock")));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock(0)) {
        m_error = QCoreApplication::translate(
            "ClipboardFileCache", "The clipboard export directory could not be locked");
    }
}

ClipboardFileCache::ExportDirectory::~ExportDirectory() = default;

QString ClipboardFileCache::ExportDirectory::path() const {
    return m_directory.path();
}

void ClipboardFileCache::ExportDirectory::retain() {
    m_directory.setAutoRemove(false);
}

ClipboardFileCache::ClipboardFileCache(QString root) : m_root(std::move(root)) {}

bool ClipboardFileCache::contains(const QString& path) const {
    if (path.isEmpty()) return false;
    const QString root = QDir::cleanPath(QDir(m_root).absolutePath()) + QLatin1Char('/');
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(root, Qt::CaseInsensitive);
}

ClipboardFileCache& ClipboardFileCache::shared() {
    static ClipboardFileCache cache(
        QDir::temp().filePath(QStringLiteral("JanusPic/clipboard")));
    return cache;
}

std::unique_ptr<ClipboardFileCache::ExportDirectory>
ClipboardFileCache::createDirectory(QString* error, QDateTime now) {
    if (!QDir().mkpath(m_root)) {
        if (error) *error = QCoreApplication::translate(
            "ClipboardFileCache", "The clipboard export directory could not be created");
        return {};
    }
    {
        QMutexLocker lock(&m_cleanupMutex);
        if (!m_nextCleanup.isValid() || now >= m_nextCleanup) {
            removeExpired(now);
            m_nextCleanup = now.addSecs(60 * 60);
        }
    }
    auto directory = std::unique_ptr<ExportDirectory>(new ExportDirectory(
        QDir(m_root).filePath(
            QStringLiteral("export-%1-XXXXXX").arg(now.toMSecsSinceEpoch()))));
    if (!directory->m_error.isEmpty()) {
        if (error) *error = directory->m_error;
        return {};
    }
    if (error) error->clear();
    return directory;
}

void ClipboardFileCache::removeExpired(QDateTime now) const {
    const qint64 cutoff = now.addDays(-RetentionDays).toMSecsSinceEpoch();
    const auto directories = QDir(m_root).entryInfoList(
        {QStringLiteral("export-*")},
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo& directory : directories) {
        const QStringList parts = directory.fileName().split(QLatin1Char('-'));
        bool validTimestamp = false;
        const qint64 createdAt = parts.size() == 3
            ? parts.at(1).toLongLong(&validTimestamp) : 0;
        if (!validTimestamp || createdAt <= 0 || createdAt > cutoff
            || parts.at(2).size() != 6) {
            continue;
        }
        QLockFile lock(QDir(directory.absoluteFilePath()).filePath(
            QStringLiteral(".lock")));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) continue;
        lock.unlock();
        static_cast<void>(QDir(directory.absoluteFilePath()).removeRecursively());
    }
}

}  // namespace janus::ui
