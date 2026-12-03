#pragma once

#include <QString>

class QWidget;

namespace janus::uikit {

class IThumbnailStripUiService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IThumbnailStripUiService";

    virtual ~IThumbnailStripUiService() = default;

    virtual bool addControl(const QString& id, QWidget* widget) = 0;
    virtual bool removeControl(const QString& id) = 0;
    virtual void refresh() = 0;

    // P03: thumbnail cell size in pixels (32–256). Persisted in ConfigStore.
    virtual void setThumbnailSize(int px) = 0;
    virtual int  thumbnailSize()  const   = 0;
};

}  // namespace janus::uikit
