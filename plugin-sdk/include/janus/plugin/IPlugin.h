#pragma once

#include "janus/plugin/janus_plugin_export.h"
#include "janus/plugin/PluginMetadata.h"

#include <QStringList>

namespace janus::core { class ICoreContext; }

namespace janus::plugin {

enum class PluginState {
    Unloaded,
    Loaded,
    Initialized,
    Active,
    Error,
};

class JANUS_PLUGIN_API IPlugin {
public:
    virtual ~IPlugin() = default;

    virtual PluginMetadata metadata() const = 0;
    virtual bool           initialize(janus::core::ICoreContext* ctx) = 0;
    virtual void           shutdown() = 0;

    virtual void           activate()   {}
    virtual void           deactivate() {}
    virtual QStringList    provides() const { return {}; }
};

}  // namespace janus::plugin

// ---------------------------------------------------------------------------
// JANUS_PLUGIN_EXPORT — required entry points each plugin shared lib must emit.
// Use plain dllexport (the plugin .dll is loaded with QLibrary, not as part of
// the SDK's import library).
// ---------------------------------------------------------------------------
#if defined(_WIN32)
#   define JANUS_PLUGIN_C_EXPORT extern "C" __declspec(dllexport)
#else
#   define JANUS_PLUGIN_C_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#define JANUS_PLUGIN_EXPORT(ClassName)                                          \
    JANUS_PLUGIN_C_EXPORT ::janus::plugin::IPlugin* janus_plugin_create()       \
        noexcept {                                                              \
        try { return new ClassName(); } catch (...) { return nullptr; }          \
    }                                                                           \
    JANUS_PLUGIN_C_EXPORT void janus_plugin_destroy(::janus::plugin::IPlugin* p)\
        noexcept {                                                              \
        try { delete p; } catch (...) {}                                         \
    }                                                                           \
    JANUS_PLUGIN_C_EXPORT const char* janus_plugin_abi() noexcept {             \
        return "janus-plugin-2.2";                                              \
    }
