#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QString>
#include <QStringList>

namespace janus::core {

class JANUS_CORE_API IDocumentSession {
public:
    virtual ~IDocumentSession() = default;

    virtual bool    open(const QString& filePath) = 0;
    virtual void    close() = 0;

    virtual bool    isOpen() const noexcept = 0;
    virtual QString currentPath() const = 0;
    virtual QImage  currentImage() const = 0;

    // 后台预解码给定路径到帧缓存（不改变当前文档、不发事件）。追加式保持 ABI。
    virtual void    prefetch(const QStringList& paths) = 0;

    // 运行时调整预读缓存预算（总字节 / 单帧上限字节）。追加式保持 ABI。
    virtual void    setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) = 0;
};

// EventBus topics emitted by the default document session implementation.
namespace topics {
inline constexpr auto kDocumentOpened  = "document.opened";   // payload: {"path": QString}
inline constexpr auto kDocumentLoading = "document.loading";  // payload: {"path": QString}
inline constexpr auto kDocumentClosed  = "document.closed";
inline constexpr auto kDocumentError   = "document.error";    // payload: {"path": QString, "message": QString}

// 当前浏览目录的内容发生变化（外部增删/重命名后 UI 已 refresh）。空 payload。
inline constexpr auto kDirectoryChanged = "directory.changed";
}  // namespace topics

}  // namespace janus::core
