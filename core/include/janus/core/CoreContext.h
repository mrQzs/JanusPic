#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/core/ICoreContext.h"

#include <memory>

namespace janus::base   { class ILogger; class IConfigStore; }
namespace janus::plugin { class IServiceLocator; class IEventBus; class ICommandRegistry; }

namespace janus::core {

class JANUS_CORE_API CoreContext final : public ICoreContext {
public:
    CoreContext(janus::base::ILogger*      logger,
                janus::base::IConfigStore* config);
    ~CoreContext() override;

    CoreContext(const CoreContext&)            = delete;
    CoreContext& operator=(const CoreContext&) = delete;

    IDocumentSession*     document()     const noexcept override;
    IImageSourceRegistry* imageSources() const noexcept override;

    janus::plugin::IServiceLocator*  services()  const noexcept override;
    janus::plugin::IEventBus*        eventBus()  const noexcept override;
    janus::plugin::ICommandRegistry* commands()  const noexcept override;

    janus::base::ILogger*      logger() const noexcept override;
    janus::base::IConfigStore* config() const noexcept override;

    IDirectoryNavigator*  navigator()    const noexcept override;

    // Wires the default Qt-backed image source. Call once during application
    // startup. Plugins may add higher-priority sources for the same extensions.
    void registerBuiltinImageSources();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace janus::core
