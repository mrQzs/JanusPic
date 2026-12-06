#pragma once

#include "janus/facade/CoreFacade.h"
#include "janus/plugin/IEditOperationBase.h"
#include "janus/plugin/PluginParamSchema.h"

#include <napi/native_api.h>

#include <memory>
#include <string>
#include <vector>

namespace janus::harmony {

class NapiPluginBridge final {
public:
    NapiPluginBridge() = default;
    ~NapiPluginBridge() = default;

    NapiPluginBridge(const NapiPluginBridge&) = delete;
    NapiPluginBridge& operator=(const NapiPluginBridge&) = delete;

    void registerBuiltins(janus::facade::CoreFacade& facade);
    std::vector<std::string> registeredToolIds() const;

    static napi_value napiListPluginTools(napi_env env, napi_callback_info info);
    static napi_value napiGetToolSchema(napi_env env, napi_callback_info info);
    static napi_value napiApplyTool(napi_env env, napi_callback_info info);
    static napi_value napiExtractPalette(napi_env env, napi_callback_info info);
    static napi_value napiDecodeQrCode(napi_env env, napi_callback_info info);

private:
    std::vector<std::unique_ptr<janus::plugin::IEditOperationBase>> m_ops;
};

}  // namespace janus::harmony
