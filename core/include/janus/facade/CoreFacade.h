#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/spi/SpiTypes.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace janus::base {
class IConfigStore;
class ILogger;
}  // namespace janus::base

namespace janus::core {
class ICoreContext;
}  // namespace janus::core

namespace janus::plugin {
class IEditOperationBase;
}  // namespace janus::plugin

namespace janus::facade {

struct JANUS_CORE_API DocumentStateSnapshot {
    bool        isOpen = false;
    std::string path;
    uint32_t    width = 0;
    uint32_t    height = 0;
    int32_t     currentPage = 0;
    int32_t     pageCount = 1;
    bool        isDownscaled = false;
    bool        isHdr = false;
    uint64_t    stateRevision = 0;
    std::string colorBadgeText;
    bool        canUndo = false;
    bool        canRedo = false;
    bool        isModified = false;
    uint64_t    editorRevision = 0;
};

struct JANUS_CORE_API TileRequest {
    int32_t  level = 0;
    int32_t  tileX = 0;
    int32_t  tileY = 0;
    uint32_t tileSize = 256;
    uint64_t generation = 0;
};

class JANUS_CORE_API ITileSurfaceProvider {
public:
    virtual ~ITileSurfaceProvider() = default;
    virtual bool acquireTile(const TileRequest& req, janus::spi::PixelBuffer& outRgba8) = 0;
    virtual void setViewportHint(uint32_t widthPx, uint32_t heightPx, double zoom, double dpr) = 0;
};

class JANUS_CORE_API CoreFacade final {
public:
    using EventCallback = std::function<void(std::string_view topic, std::string_view jsonPayload)>;

    explicit CoreFacade(janus::base::ILogger* logger = nullptr,
                        janus::base::IConfigStore* config = nullptr);
    ~CoreFacade();

    CoreFacade(const CoreFacade&) = delete;
    CoreFacade& operator=(const CoreFacade&) = delete;

    // Document and navigation lifecycle
    bool        openImage(std::string_view pathUtf8);
    void        closeDocument();
    bool        setCurrentPage(int32_t page);
    bool        navigateSeed(std::string_view seedPathUtf8);
    std::string navigateNext();
    std::string navigatePrevious();
    DocumentStateSnapshot state() const;

    // Viewport, display color, and tile pipeline
    ITileSurfaceProvider* tileProvider() noexcept;
    void setDisplayProfile(std::string_view screenId, bool iccEnabled, bool hdrToneMap);
    void setDisplayProfile(std::string_view screenId,
                           uint64_t nativeDisplayHandle,
                           std::string_view platformToken,
                           bool iccEnabled,
                           bool hdrToneMap);

    // Commands and parameterized non-UI editing
    std::vector<std::string> listCommandIds() const;
    bool triggerCommand(std::string_view commandId);
    bool registerEditOperation(janus::plugin::IEditOperationBase* op);
    void unregisterEditOperation(std::string_view toolId);
    std::string queryToolSchemaJson(std::string_view toolId) const;
    bool applyToolParameters(std::string_view toolId,
                             std::string_view paramsJson,
                             uint64_t expectedRevision);
    bool undo();
    bool redo();

    // Event subscription (forwarded as UTF-8 JSON payloads)
    uint64_t subscribeEvents(EventCallback cb);
    void     unsubscribeEvents(uint64_t subscriptionId);

    janus::core::ICoreContext* rawContext() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace janus::facade
