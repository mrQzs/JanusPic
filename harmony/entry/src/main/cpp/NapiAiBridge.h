#pragma once

#include <napi/native_api.h>

#include <string>

namespace janus::harmony {

class NapiAiBridge final {
public:
    static void reset();
    static void shutdown();

    static napi_value napiGetModelCatalogStatus(napi_env env, napi_callback_info info);
    static napi_value napiVerifyAndInstallModel(napi_env env, napi_callback_info info);
    static napi_value napiSetExecutionPreference(napi_env env, napi_callback_info info);
    static napi_value napiRunSuperResolution(napi_env env, napi_callback_info info);
    static napi_value napiRunInpainting(napi_env env, napi_callback_info info);
    static napi_value napiRunOcr(napi_env env, napi_callback_info info);
    static napi_value napiCancelAiTask(napi_env env, napi_callback_info info);
};

}  // namespace janus::harmony
