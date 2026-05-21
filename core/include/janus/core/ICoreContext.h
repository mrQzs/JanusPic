#pragma once

#include "janus/core/janus_core_export.h"

namespace janus::base   { class ILogger;        class IConfigStore; }
namespace janus::plugin { class IServiceLocator; class IEventBus; class ICommandRegistry; }

namespace janus::core {

class IDocumentSession;
class IImageSourceRegistry;
class IDirectoryNavigator;

// ICoreContext is the single entry-point the kernel exposes to plugins. It is
// intentionally narrow: services / events / commands for cross-plugin work,
// and the document + image-source registry for the kernel's own domain.
//
// ABI note: new virtual methods MUST be appended at the END of this interface
// to preserve vtable slot order for already-compiled plugin DLLs.
class JANUS_CORE_API ICoreContext {
public:
    virtual ~ICoreContext() = default;

    virtual IDocumentSession*     document()     const noexcept = 0;
    virtual IImageSourceRegistry* imageSources() const noexcept = 0;

    virtual janus::plugin::IServiceLocator*  services()  const noexcept = 0;
    virtual janus::plugin::IEventBus*        eventBus()  const noexcept = 0;
    virtual janus::plugin::ICommandRegistry* commands()  const noexcept = 0;

    virtual janus::base::ILogger*       logger() const noexcept = 0;
    virtual janus::base::IConfigStore*  config() const noexcept = 0;

    // --- Keep new virtuals below this line (append-only for ABI stability) ---
    virtual IDirectoryNavigator*  navigator()    const noexcept = 0;
};

}  // namespace janus::core
