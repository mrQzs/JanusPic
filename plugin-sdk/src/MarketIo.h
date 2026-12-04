#pragma once

#include <QByteArray>
#include <QFileInfo>
#include <QString>
#include <QUrl>
#include <atomic>

// Private bounded transport and atomic file I/O. These helpers acquire bytes;
// their output is untrusted until Store verifies the detached signature.
namespace janus::plugin::market::detail {

bool isDisallowedLink(const QFileInfo& file, const QString& path);
bool noLinks(QString path);
bool makeDirectory(const QString& path);
QByteArray readFile(const QString& path, qint64 maximum, QString& error);
bool writeFile(const QString& path, const QByteArray& bytes, QString& error);

struct SignedContent { QByteArray bytes, signature; };
SignedContent readSignedContent(const QString& localPath, const QUrl& remoteUrl,
                                qint64 maximum, const std::atomic_bool* cancel, QString& error);

} // namespace janus::plugin::market::detail
