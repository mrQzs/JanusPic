#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"
#include "NapiPluginBridge.h"

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <hilog/log.h>
#include <napi/native_api.h>

#include <array>

namespace {

constexpr unsigned int kHiLogDomain = 0xD001100;
constexpr const char* kHiLogTag = "JanusNapi";

napi_property_descriptor makeMethod(const char* name, napi_callback cb) {
    return napi_property_descriptor{
        name, nullptr, cb, nullptr, nullptr, nullptr, napi_default, nullptr};
}

EXTERN_C_START
static napi_value InitJanusNapi(napi_env env, napi_value exports) {
    using janus::harmony::NapiAiBridge;
    using janus::harmony::NapiCanvasRenderer;
    using janus::harmony::NapiCoreHost;
    using janus::harmony::NapiPluginBridge;

    const std::array<napi_property_descriptor, 30> props = {
        makeMethod("initCore", &NapiCoreHost::napiInitCore),
        makeMethod("dispose", &NapiCoreHost::napiDispose),
        makeMethod("openFile", &NapiCoreHost::napiOpenFile),
        makeMethod("closeDocument", &NapiCoreHost::napiCloseDocument),
        makeMethod("setCurrentPage", &NapiCoreHost::napiSetCurrentPage),
        makeMethod("navigateSeed", &NapiCoreHost::napiNavigateSeed),
        makeMethod("navigateNext", &NapiCoreHost::napiNavigateNext),
        makeMethod("navigatePrevious", &NapiCoreHost::napiNavigatePrevious),
        makeMethod("getState", &NapiCoreHost::napiGetState),
        makeMethod("setDisplayProfile", &NapiCoreHost::napiSetDisplayProfile),
        makeMethod("undo", &NapiCoreHost::napiUndo),
        makeMethod("redo", &NapiCoreHost::napiRedo),
        makeMethod("triggerCommand", &NapiCoreHost::napiTriggerCommand),
        makeMethod("listCommands", &NapiCoreHost::napiListCommands),
        makeMethod("listDirectory", &NapiCoreHost::napiListDirectory),
        makeMethod("subscribeEvents", &NapiCoreHost::napiSubscribeEvents),

        makeMethod("viewportUpdateTransform", &NapiCanvasRenderer::napiViewportUpdateTransform),
        makeMethod("requestRender", &NapiCanvasRenderer::napiRequestRender),
        makeMethod("setRenderBackend", &NapiCanvasRenderer::napiSetRenderBackend),
        makeMethod("getRenderBackend", &NapiCanvasRenderer::napiGetRenderBackend),

        makeMethod("listPluginTools", &NapiPluginBridge::napiListPluginTools),
        makeMethod("getToolSchema", &NapiPluginBridge::napiGetToolSchema),
        makeMethod("applyTool", &NapiPluginBridge::napiApplyTool),
        makeMethod("extractPalette", &NapiPluginBridge::napiExtractPalette),
        makeMethod("decodeQrCode", &NapiPluginBridge::napiDecodeQrCode),

        makeMethod("getModelCatalogStatus", &NapiAiBridge::napiGetModelCatalogStatus),
        makeMethod("verifyAndInstallModel", &NapiAiBridge::napiVerifyAndInstallModel),
        makeMethod("setAiExecutionPreference", &NapiAiBridge::napiSetExecutionPreference),
        makeMethod("runSuperResolution", &NapiAiBridge::napiRunSuperResolution),
        makeMethod("runInpainting", &NapiAiBridge::napiRunInpainting),
    };
    napi_define_properties(env, exports, props.size(), props.data());

    const std::array<napi_property_descriptor, 2> extraAiProps = {
        makeMethod("runOcr", &NapiAiBridge::napiRunOcr),
        makeMethod("cancelAiTask", &NapiAiBridge::napiCancelAiTask),
    };
    napi_define_properties(env, exports, extraAiProps.size(), extraAiProps.data());

    napi_value exportInstance = nullptr;
    if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &exportInstance) == napi_ok &&
        exportInstance != nullptr) {
        OH_NativeXComponent* xcomponent = nullptr;
        if (napi_unwrap(env, exportInstance, reinterpret_cast<void**>(&xcomponent)) == napi_ok &&
            xcomponent != nullptr) {
            NapiCanvasRenderer::instance().registerXComponent(xcomponent);
        }
    }

    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag, "janus_napi module initialized");
    return exports;
}
EXTERN_C_END

static napi_module g_janusNapiModule = {
    1,
    0,
    nullptr,
    InitJanusNapi,
    "janus_napi",
    nullptr,
    {0},
};

}  // namespace

extern "C" __attribute__((constructor)) void RegisterJanusNapiModule(void) {
    napi_module_register(&g_janusNapiModule);
}
