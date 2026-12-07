#pragma once

#include "janus/facade/CoreFacade.h"

#include <napi/native_api.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

class QCoreApplication;
class QImage;

namespace janus::harmony {

class NapiPluginBridge;

class NapiCoreHost final {
public:
    static NapiCoreHost& instance();

    NapiCoreHost(const NapiCoreHost&) = delete;
    NapiCoreHost& operator=(const NapiCoreHost&) = delete;

    bool init(const std::string& filesDir, const std::string& cacheDir);
    void dispose();
    bool isInitialized() const noexcept;

    janus::facade::CoreFacade* facade() const noexcept;
    std::string filesDir() const;
    std::string cacheDir() const;

    // Runs work on the dedicated Janus Host Thread (QGuiApplication event loop).
    bool postToHostThread(std::function<void()> task);
    bool invokeSyncOnHostThread(const std::function<void()>& task);
    static napi_value dispatchAsyncToHost(napi_env env,
                                            std::function<std::pair<bool, std::string>()> fn);

    // Decodes an image via CoreContext's IImageSourceRegistry (with QImage fallback).
    static QImage loadJanusImage(const std::string& resolvedPath);

    // Converts OHOS file:// or datashare:// URIs via OH_FileUri_GetPathFromUri.
    static std::string resolveUriToPath(const std::string& uriOrPath);

    // Subscribes an ArkTS callback for CoreFacade state/document JSON events.
    void setEventCallback(napi_env env, napi_value callback);
    void clearEventCallback();
    void emitJsEvent(const std::string& topic, const std::string& jsonPayload);

    // N-API exports
    static napi_value napiInitCore(napi_env env, napi_callback_info info);
    static napi_value napiDispose(napi_env env, napi_callback_info info);
    static napi_value napiOpenFile(napi_env env, napi_callback_info info);
    static napi_value napiCloseDocument(napi_env env, napi_callback_info info);
    static napi_value napiSetCurrentPage(napi_env env, napi_callback_info info);
    static napi_value napiNavigateSeed(napi_env env, napi_callback_info info);
    static napi_value napiNavigateNext(napi_env env, napi_callback_info info);
    static napi_value napiNavigatePrevious(napi_env env, napi_callback_info info);
    static napi_value napiGetState(napi_env env, napi_callback_info info);
    static napi_value napiSetDisplayProfile(napi_env env, napi_callback_info info);
    static napi_value napiUndo(napi_env env, napi_callback_info info);
    static napi_value napiRedo(napi_env env, napi_callback_info info);
    static napi_value napiTriggerCommand(napi_env env, napi_callback_info info);
    static napi_value napiListCommands(napi_env env, napi_callback_info info);
    static napi_value napiListDirectory(napi_env env, napi_callback_info info);
    static napi_value napiSubscribeEvents(napi_env env, napi_callback_info info);

    static std::string stateToJson(const janus::facade::DocumentStateSnapshot& snap);

private:
    NapiCoreHost() = default;
    ~NapiCoreHost();

    void hostThreadMain(const std::string& filesDir, const std::string& cacheDir);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::thread m_hostThread;
    bool m_starting = false;
    bool m_ready = false;
    bool m_stopping = false;
    size_t m_activeInvokes = 0;
    std::string m_filesDir;
    std::string m_cacheDir;

    QCoreApplication* m_app = nullptr;
    std::unique_ptr<janus::facade::CoreFacade> m_facade;
    std::unique_ptr<NapiPluginBridge> m_pluginBridge;
    uint64_t m_eventSubId = 0;

    std::mutex m_tsfnMutex;
    napi_threadsafe_function m_eventTsfn = nullptr;
};

// Shared N-API string & promise helpers for HarmonyOS bridge modules.
std::string napiGetStringUtf8(napi_env env, napi_value val);
napi_value napiMakeString(napi_env env, const std::string& s);
void napiResolveDeferredString(napi_env env, napi_deferred deferred, const std::string& jsonOrStr);
void napiRejectDeferredError(napi_env env, napi_deferred deferred, const std::string& msg);

}  // namespace janus::harmony
