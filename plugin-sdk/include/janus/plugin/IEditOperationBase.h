#pragma once

#include "janus/plugin/janus_plugin_export.h"
#include "janus/spi/SpiTypes.h"

#include <QImage>
#include <QString>
#include <QVariantMap>

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

namespace janus::plugin {

// Pure non-UI edit operation interface shared between Qt Widgets hosts (via
// janus::uikit::IEditOperation) and headless/ArkUI hosts (via CoreFacade).
class JANUS_PLUGIN_API IEditOperationBase {
public:
    virtual ~IEditOperationBase() = default;

    virtual QString id() const = 0;
    virtual int     version() const = 0;
    virtual QString title() const = 0;
    virtual QString titleFor(const QVariantMap& params) const { (void)params; return title(); }
    virtual QString summarize(const QVariantMap& params) const = 0;
    virtual QVariantMap upgrade(const QVariantMap& params, int fromVersion) const = 0;
    virtual QImage apply(const QImage& input, const QVariantMap& params,
                         const std::atomic_bool* cancel) const = 0;
    virtual bool canEdit() const { return true; }

    // Optional JSON schema matching PluginParamSchema for dynamic host parameter sheets.
    virtual std::string parameterSchemaJson() const { return {}; }

    // Framework-agnostic buffer/JSON entry point for non-Qt hosts.
    virtual janus::spi::PixelBuffer applyBuffer(const janus::spi::PixelBufferView& input,
                                                std::string_view paramsJson,
                                                const std::atomic_bool* cancel = nullptr) const;
};

class JANUS_PLUGIN_API IEditOperationBaseRegistry {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IEditOperationBaseRegistry";

    virtual ~IEditOperationBaseRegistry() = default;
    virtual bool registerOperationBase(IEditOperationBase* operation) = 0;
    virtual void unregisterOperationBase(const QString& id) = 0;
    virtual IEditOperationBase* operationBase(const QString& id) const = 0;
    virtual std::vector<std::string> operationIds() const = 0;
};

}  // namespace janus::plugin
