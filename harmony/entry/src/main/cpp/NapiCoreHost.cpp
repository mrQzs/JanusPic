#include "NapiCoreHost.h"
#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiPluginBridge.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IImageSource.h"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QSet>
#include <QString>

#include <filemanagement/file_uri/oh_file_uri.h>
#include <hilog/log.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace janus::harmony {
namespace {

constexpr unsigned int kHiLogDomain = 0xD001100;
constexpr const char* kHiLogTag = "JanusNapiCore";

void qtToHiLogHandler(QtMsgType type, const QMessageLogContext& /*ctx*/, const QString& msg) {
    LogLevel level = LOG_INFO;
    switch (type) {
    case QtDebugMsg:    level = LOG_DEBUG; break;
    case QtInfoMsg:     level = LOG_INFO; break;
    case QtWarningMsg:  level = LOG_WARN; break;
    case QtCriticalMsg: level = LOG_ERROR; break;
    case QtFatalMsg:    level = LOG_FATAL; break;
    }
    const QByteArray utf8 = msg.toUtf8();
    OH_LOG_Print(LOG_APP, level, kHiLogDomain, kHiLogTag, "%{public}s", utf8.constData());
}

struct EventDispatchPayload {
    std::string topic;
    std::string payload;
};

void callEventJsCallback(napi_env env, napi_value jsCallback, void* /*ctx*/, void* data) {
    auto* ev = static_cast<EventDispatchPayload*>(data);
    if (!ev) return;
    std::unique_ptr<EventDispatchPayload> guard(ev);
    if (!env || !jsCallback) return;

    napi_value argv[2];
    napi_create_string_utf8(env, ev->topic.c_str(), ev->topic.size(), &argv[0]);
    napi_create_string_utf8(env, ev->payload.c_str(), ev->payload.size(), &argv[1]);
    napi_value undefinedVal = nullptr;
    napi_get_undefined(env, &undefinedVal);
    napi_value ignoredResult = nullptr;
    napi_call_function(env, undefinedVal, jsCallback, 2, argv, &ignoredResult);
}

struct PromiseResolveData {
    napi_deferred deferred = nullptr;
    bool ok = false;
    std::string result;
    std::string error;
};

void completePromiseOnJsThread(napi_env env, napi_value /*cb*/, void* /*ctx*/, void* data) {
    auto* res = static_cast<PromiseResolveData*>(data);
    if (!res) return;
    std::unique_ptr<PromiseResolveData> guard(res);
    if (!env || !res->deferred) return;
    if (res->ok) {
        napiResolveDeferredString(env, res->deferred, res->result);
    } else {
        napiRejectDeferredError(env, res->deferred, res->error);
    }
}

struct PendingPromiseGuard {
    napi_deferred deferred = nullptr;
    napi_threadsafe_function tsfn = nullptr;
    std::atomic<bool> settled{false};

    void complete(bool ok, std::string out) {
        if (settled.exchange(true)) return;
        if (!tsfn) return;
        auto* payload = new PromiseResolveData{
            deferred,
            ok,
            ok ? std::move(out) : std::string{},
            ok ? std::string{} : std::move(out),
        };
        if (napi_call_threadsafe_function(tsfn, payload, napi_tsfn_blocking) != napi_ok) {
            delete payload;
        }
        napi_release_threadsafe_function(tsfn, napi_tsfn_release);
    }

    ~PendingPromiseGuard() {
        complete(false, "Janus CoreHost is not initialized");
    }
};

}  // namespace

napi_value NapiCoreHost::dispatchAsyncToHost(napi_env env,
                                             std::function<std::pair<bool, std::string>()> fn) {
    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    if (napi_create_promise(env, &deferred, &promise) != napi_ok) {
        return nullptr;
    }

    napi_value workName = nullptr;
    napi_create_string_utf8(env, "JanusHostPromise", NAPI_AUTO_LENGTH, &workName);
    napi_threadsafe_function tsfn = nullptr;
    if (napi_create_threadsafe_function(env, nullptr, nullptr, workName, 0, 1,
                                      nullptr, nullptr, nullptr,
                                      &completePromiseOnJsThread, &tsfn) != napi_ok) {
        napiRejectDeferredError(env, deferred, "Failed to allocate threadsafe promise resolver");
        return promise;
    }

    auto guard = std::make_shared<PendingPromiseGuard>();
    guard->deferred = deferred;
    guard->tsfn = tsfn;

    auto& host = NapiCoreHost::instance();
    const bool posted = host.postToHostThread([guard, task = std::move(fn)]() mutable {
        auto [ok, out] = task();
        guard->complete(ok, std::move(out));
    });
    if (!posted) {
        guard->complete(false, "Janus CoreHost is not initialized");
    }
    return promise;
}

std::string napiGetStringUtf8(napi_env env, napi_value val) {
    if (!env || !val) return {};
    size_t len = 0;
    if (napi_get_value_string_utf8(env, val, nullptr, 0, &len) != napi_ok || len == 0) {
        return {};
    }
    std::string out(len, '\0');
    size_t actual = 0;
    if (napi_get_value_string_utf8(env, val, out.data(), len + 1, &actual) != napi_ok) {
        return {};
    }
    out.resize(actual);
    return out;
}

napi_value napiMakeString(napi_env env, const std::string& s) {
    napi_value out = nullptr;
    napi_create_string_utf8(env, s.c_str(), s.size(), &out);
    return out;
}

void napiResolveDeferredString(napi_env env, napi_deferred deferred, const std::string& jsonOrStr) {
    napi_resolve_deferred(env, deferred, napiMakeString(env, jsonOrStr));
}

void napiRejectDeferredError(napi_env env, napi_deferred deferred, const std::string& msg) {
    napi_value errMsg = napiMakeString(env, msg);
    napi_value errObj = nullptr;
    napi_create_error(env, nullptr, errMsg, &errObj);
    napi_reject_deferred(env, deferred, errObj ? errObj : errMsg);
}

NapiCoreHost& NapiCoreHost::instance() {
    static NapiCoreHost inst;
    return inst;
}

NapiCoreHost::~NapiCoreHost() {
    dispose();
}

bool NapiCoreHost::init(const std::string& filesDir, const std::string& cacheDir) {
    std::unique_lock<std::mutex> lock(m_mutex);
    if (m_ready) {
        return true;
    }
    if (m_starting) {
        m_cv.wait(lock, [this]() { return m_ready || !m_starting; });
        return m_ready;
    }
    m_starting = true;
    m_stopping = false;
    m_activeInvokes = 0;
    m_filesDir = filesDir;
    m_cacheDir = cacheDir;
    NapiAiBridge::reset();

    m_hostThread = std::thread([this, filesDir, cacheDir]() {
        hostThreadMain(filesDir, cacheDir);
    });

    m_cv.wait(lock, [this]() { return m_ready || !m_starting; });
    return m_ready;
}

void NapiCoreHost::dispose() {
    NapiAiBridge::shutdown();
    clearEventCallback();
    std::thread joinTarget;
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_ready && !m_hostThread.joinable()) {
            return;
        }
        m_stopping = true;
        m_cv.wait(lock, [this]() { return m_activeInvokes == 0; });
        if (m_app) {
            QCoreApplication* appPtr = m_app;
            QMetaObject::invokeMethod(appPtr, &QCoreApplication::quit, Qt::QueuedConnection);
        }
        joinTarget = std::move(m_hostThread);
    }
    m_cv.notify_all();
    if (joinTarget.joinable()) {
        joinTarget.join();
    }
}

bool NapiCoreHost::isInitialized() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_ready && !m_stopping && m_facade != nullptr;
}

janus::facade::CoreFacade* NapiCoreHost::facade() const noexcept {
    return m_facade.get();
}

std::string NapiCoreHost::filesDir() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_filesDir;
}

std::string NapiCoreHost::cacheDir() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_cacheDir;
}

void NapiCoreHost::hostThreadMain(const std::string& filesDir, const std::string& cacheDir) {
    if (!cacheDir.empty()) {
        qputenv("JANUS_OHOS_CACHE_DIR", QByteArray::fromStdString(cacheDir));
        qputenv("TMPDIR", QByteArray::fromStdString(cacheDir));
    }
    if (!filesDir.empty()) {
        qputenv("JANUS_AI_MODEL_ROOT", QByteArray::fromStdString(filesDir + "/models"));
    }
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    qInstallMessageHandler(&qtToHiLogHandler);

    static int s_argc = 1;
    static char s_arg0[] = "JanusPicHarmony";
    static char* s_argv[] = {s_arg0, nullptr};

    std::unique_ptr<QGuiApplication> ownedApp;
    QCoreApplication* appPtr = QCoreApplication::instance();
    if (!appPtr) {
        ownedApp = std::make_unique<QGuiApplication>(s_argc, s_argv);
        QCoreApplication::setApplicationName(QStringLiteral("JanusPic"));
        QCoreApplication::setApplicationVersion(QStringLiteral("1.1.0"));
        appPtr = ownedApp.get();
    }

    auto facade = std::make_unique<janus::facade::CoreFacade>();
    auto pluginBridge = std::make_unique<NapiPluginBridge>();
    pluginBridge->registerBuiltins(*facade);

    const uint64_t subId = facade->subscribeEvents([this](std::string_view topic, std::string_view payload) {
        emitJsEvent(std::string(topic), std::string(payload));
    });

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_app = appPtr;
        m_facade = std::move(facade);
        m_pluginBridge = std::move(pluginBridge);
        m_eventSubId = subId;
        m_ready = true;
        m_starting = false;
    }
    m_cv.notify_all();

    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag,
                 "Janus Host Thread started (filesDir=%{public}s)", filesDir.c_str());

    if (ownedApp) {
        ownedApp->exec();
    } else {
        while (true) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_stopping) break;
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 16);
        }
    }

    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_stopping = true;
        m_cv.wait(lock, [this]() { return m_activeInvokes == 0; });
        if (m_facade && m_eventSubId != 0) {
            m_facade->unsubscribeEvents(m_eventSubId);
            m_eventSubId = 0;
        }
        m_pluginBridge.reset();
        m_facade.reset();
        m_app = nullptr;
        m_ready = false;
        m_starting = false;
    }
    m_cv.notify_all();
    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag, "Janus Host Thread stopped");
}

bool NapiCoreHost::postToHostThread(std::function<void()> task) {
    QCoreApplication* appPtr = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_ready || m_stopping || !m_app) return false;
        appPtr = m_app;
        ++m_activeInvokes;
    }
    const bool posted = QMetaObject::invokeMethod(
        appPtr, [fn = std::move(task)]() mutable { fn(); }, Qt::QueuedConnection);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        --m_activeInvokes;
    }
    m_cv.notify_all();
    return posted;
}

bool NapiCoreHost::invokeSyncOnHostThread(const std::function<void()>& task) {
    QCoreApplication* appPtr = nullptr;
    std::thread::id hostTid;
    bool trackedInvoke = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_ready || m_stopping || !m_app) return false;
        appPtr = m_app;
        hostTid = m_hostThread.get_id();
        if (std::this_thread::get_id() != hostTid) {
            ++m_activeInvokes;
            trackedInvoke = true;
        }
    }
    if (!trackedInvoke) {
        task();
        return true;
    }

    struct SyncCallState {
        std::mutex mtx;
        std::condition_variable cv;
        bool finished = false;
        bool aborted = false;
        std::function<void()> fn;
    };
    auto state = std::make_shared<SyncCallState>();
    state->fn = task;

    const bool posted = QMetaObject::invokeMethod(
        appPtr,
        [state]() {
            std::function<void()> localFn;
            {
                std::lock_guard<std::mutex> lk(state->mtx);
                if (state->aborted) return;
                localFn = std::move(state->fn);
            }
            if (localFn) {
                localFn();
            }
            {
                std::lock_guard<std::mutex> lk(state->mtx);
                state->finished = true;
            }
            state->cv.notify_all();
        },
        Qt::QueuedConnection);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        --m_activeInvokes;
    }
    m_cv.notify_all();
    if (!posted) {
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::unique_lock<std::mutex> lk(state->mtx);
    while (!state->finished) {
        {
            std::lock_guard<std::mutex> hostLock(m_mutex);
            if (m_stopping || !m_ready) {
                state->aborted = true;
                state->fn = nullptr;
                return false;
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            state->aborted = true;
            state->fn = nullptr;
            return false;
        }
        const auto slice = std::min(deadline, now + std::chrono::milliseconds(25));
        state->cv.wait_until(lk, slice, [&]() { return state->finished; });
    }
    return true;
}

QImage NapiCoreHost::loadJanusImage(const std::string& resolvedPath) {
    if (resolvedPath.empty()) return {};
    const QString qPath = QString::fromStdString(resolvedPath);
    if (auto* f = instance().facade()) {
        if (auto* ctx = f->rawContext()) {
            if (auto* reg = ctx->imageSources()) {
                if (auto stream = reg->open(qPath)) {
                    const QImage frame = stream->readFrame(0);
                    if (!frame.isNull()) {
                        return frame;
                    }
                }
            }
        }
    }
    return QImage(qPath);
}

std::string NapiCoreHost::resolveUriToPath(const std::string& uriOrPath) {
    if (uriOrPath.empty()) return {};
    if (uriOrPath.rfind("file://", 0) == 0 || uriOrPath.rfind("datashare://", 0) == 0) {
        char* outPath = nullptr;
        const FileManagement_ErrCode err =
            OH_FileUri_GetPathFromUri(uriOrPath.c_str(),
                                      static_cast<unsigned int>(uriOrPath.size()),
                                      &outPath);
        if (err == ERR_OK && outPath != nullptr) {
            std::string converted(outPath);
            std::free(outPath);
            return converted;
        }
        if (outPath != nullptr) {
            std::free(outPath);
        }
    }
    return uriOrPath;
}

void NapiCoreHost::setEventCallback(napi_env env, napi_value callback) {
    std::lock_guard<std::mutex> lock(m_tsfnMutex);
    if (m_eventTsfn) {
        napi_release_threadsafe_function(m_eventTsfn, napi_tsfn_abort);
        m_eventTsfn = nullptr;
    }
    napi_value name = napiMakeString(env, "JanusEventBus");
    napi_create_threadsafe_function(env, callback, nullptr, name, 0, 1,
                                    nullptr, nullptr, nullptr,
                                    &callEventJsCallback, &m_eventTsfn);
}

void NapiCoreHost::clearEventCallback() {
    std::lock_guard<std::mutex> lock(m_tsfnMutex);
    if (m_eventTsfn) {
        napi_release_threadsafe_function(m_eventTsfn, napi_tsfn_abort);
        m_eventTsfn = nullptr;
    }
}

void NapiCoreHost::emitJsEvent(const std::string& topic, const std::string& jsonPayload) {
    std::lock_guard<std::mutex> lock(m_tsfnMutex);
    if (!m_eventTsfn) return;
    auto* data = new EventDispatchPayload{topic, jsonPayload};
    if (napi_call_threadsafe_function(m_eventTsfn, data, napi_tsfn_nonblocking) != napi_ok) {
        delete data;
    }
}

std::string NapiCoreHost::stateToJson(const janus::facade::DocumentStateSnapshot& snap) {
    QJsonObject obj;
    obj.insert(QStringLiteral("isOpen"), snap.isOpen);
    obj.insert(QStringLiteral("path"), QString::fromStdString(snap.path));
    obj.insert(QStringLiteral("width"), static_cast<qint64>(snap.width));
    obj.insert(QStringLiteral("height"), static_cast<qint64>(snap.height));
    obj.insert(QStringLiteral("currentPage"), snap.currentPage);
    obj.insert(QStringLiteral("pageCount"), snap.pageCount);
    obj.insert(QStringLiteral("isDownscaled"), snap.isDownscaled);
    obj.insert(QStringLiteral("isHdr"), snap.isHdr);
    obj.insert(QStringLiteral("stateRevision"), static_cast<qint64>(snap.stateRevision));
    obj.insert(QStringLiteral("colorBadgeText"), QString::fromStdString(snap.colorBadgeText));
    obj.insert(QStringLiteral("canUndo"), snap.canUndo);
    obj.insert(QStringLiteral("canRedo"), snap.canRedo);
    obj.insert(QStringLiteral("isModified"), snap.isModified);
    obj.insert(QStringLiteral("editorRevision"), static_cast<qint64>(snap.editorRevision));
    const QByteArray compact = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    return std::string(compact.constData(), size_t(compact.size()));
}

napi_value NapiCoreHost::napiInitCore(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string filesDir = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    const std::string cacheDir = argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string{};
    const bool ok = instance().init(filesDir, cacheDir);
    napi_value out = nullptr;
    napi_get_boolean(env, ok, &out);
    return out;
}

napi_value NapiCoreHost::napiDispose(napi_env env, napi_callback_info /*info*/) {
    instance().dispose();
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

napi_value NapiCoreHost::napiOpenFile(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string rawPath = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    return dispatchAsyncToHost(env, [rawPath]() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const std::string resolved = resolveUriToPath(rawPath);
        if (!f->openImage(resolved)) {
            NapiCanvasRenderer::instance().requestRepaint();
            return {false, "Failed to open image: " + resolved};
        }
        f->navigateSeed(resolved);
        NapiCanvasRenderer::instance().requestRepaint();
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiCloseDocument(napi_env env, napi_callback_info /*info*/) {
    return dispatchAsyncToHost(env, []() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        f->closeDocument();
        NapiCanvasRenderer::instance().requestRepaint();
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiSetCurrentPage(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    int32_t page = 0;
    if (argc >= 1) napi_get_value_int32(env, args[0], &page);
    return dispatchAsyncToHost(env, [page]() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const bool ok = f->setCurrentPage(page);
        if (ok) {
            NapiCanvasRenderer::instance().requestRepaint();
        }
        return {ok, ok ? stateToJson(f->state()) : std::string("Invalid page index")};
    });
}

napi_value NapiCoreHost::napiNavigateSeed(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string rawPath = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    return dispatchAsyncToHost(env, [rawPath]() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const std::string resolved = resolveUriToPath(rawPath);
        const bool ok = f->navigateSeed(resolved);
        return {ok, ok ? stateToJson(f->state()) : std::string("Failed to seed navigator")};
    });
}

napi_value NapiCoreHost::napiNavigateNext(napi_env env, napi_callback_info /*info*/) {
    return dispatchAsyncToHost(env, []() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const std::string target = f->navigateNext();
        if (!target.empty() && target != f->state().path) {
            if (!f->openImage(target)) {
                NapiCanvasRenderer::instance().requestRepaint();
                return {false, "Failed to open image: " + target};
            }
            NapiCanvasRenderer::instance().requestRepaint();
        }
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiNavigatePrevious(napi_env env, napi_callback_info /*info*/) {
    return dispatchAsyncToHost(env, []() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const std::string target = f->navigatePrevious();
        if (!target.empty() && target != f->state().path) {
            if (!f->openImage(target)) {
                NapiCanvasRenderer::instance().requestRepaint();
                return {false, "Failed to open image: " + target};
            }
            NapiCanvasRenderer::instance().requestRepaint();
        }
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiGetState(napi_env env, napi_callback_info /*info*/) {
    std::string json = "{}";
    instance().invokeSyncOnHostThread([&json]() {
        if (auto* f = instance().facade()) {
            json = stateToJson(f->state());
        }
    });
    return napiMakeString(env, json);
}

napi_value NapiCoreHost::napiSetDisplayProfile(napi_env env, napi_callback_info info) {
    size_t argc = 4;
    napi_value args[4]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string screenId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string("0");
    const std::string token = argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string("SRGB");
    bool iccEnabled = true;
    bool hdrToneMap = true;
    if (argc >= 3) napi_get_value_bool(env, args[2], &iccEnabled);
    if (argc >= 4) napi_get_value_bool(env, args[3], &hdrToneMap);

    const bool posted = instance().postToHostThread([screenId, token, iccEnabled, hdrToneMap]() {
        if (auto* f = instance().facade()) {
            f->setDisplayProfile(screenId, 0, token, iccEnabled, hdrToneMap);
        }
    });
    napi_value ok = nullptr;
    napi_get_boolean(env, posted, &ok);
    return ok;
}

napi_value NapiCoreHost::napiUndo(napi_env env, napi_callback_info /*info*/) {
    return dispatchAsyncToHost(env, []() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        if (!f->undo()) return {false, "Nothing to undo"};
        NapiCanvasRenderer::instance().requestRepaint();
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiRedo(napi_env env, napi_callback_info /*info*/) {
    return dispatchAsyncToHost(env, []() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        if (!f->redo()) return {false, "Nothing to redo"};
        NapiCanvasRenderer::instance().requestRepaint();
        return {true, stateToJson(f->state())};
    });
}

napi_value NapiCoreHost::napiTriggerCommand(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string cmdId = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    return dispatchAsyncToHost(env, [cmdId]() -> std::pair<bool, std::string> {
        auto* f = instance().facade();
        if (!f) return {false, "CoreFacade unavailable"};
        const bool ok = f->triggerCommand(cmdId);
        if (ok) {
            NapiCanvasRenderer::instance().requestRepaint();
        }
        return {ok, ok ? stateToJson(f->state()) : std::string("Command failed: ") + cmdId};
    });
}

napi_value NapiCoreHost::napiListCommands(napi_env env, napi_callback_info /*info*/) {
    std::string json = "[]";
    instance().invokeSyncOnHostThread([&json]() {
        if (auto* f = instance().facade()) {
            QJsonArray arr;
            for (const std::string& id : f->listCommandIds()) {
                arr.append(QString::fromStdString(id));
            }
            const QByteArray compact = QJsonDocument(arr).toJson(QJsonDocument::Compact);
            json.assign(compact.constData(), size_t(compact.size()));
        }
    });
    return napiMakeString(env, json);
}

napi_value NapiCoreHost::napiListDirectory(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string rawDir = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{};
    return dispatchAsyncToHost(env, [rawDir]() -> std::pair<bool, std::string> {
        const std::string resolved = resolveUriToPath(rawDir);
        if (resolved.empty()) {
            return {false, "Directory path is empty"};
        }
        const QDir dir(QString::fromStdString(resolved));
        if (!dir.exists()) {
            return {false, "Directory does not exist: " + resolved};
        }

        QSet<QString> allowedExts{
            QStringLiteral("png"),  QStringLiteral("jpg"),  QStringLiteral("jpeg"),
            QStringLiteral("webp"), QStringLiteral("bmp"),  QStringLiteral("gif"),
            QStringLiteral("tif"),  QStringLiteral("tiff"), QStringLiteral("heic"),
            QStringLiteral("heif"), QStringLiteral("avif"), QStringLiteral("jxl"),
            QStringLiteral("psd"),  QStringLiteral("psb"),  QStringLiteral("exr"),
            QStringLiteral("tga"),  QStringLiteral("dds"),  QStringLiteral("svg"),
            QStringLiteral("svgz"), QStringLiteral("dng"),  QStringLiteral("cr2"),
            QStringLiteral("nef"),  QStringLiteral("arw"),  QStringLiteral("raf"),
        };
        if (auto* f = instance().facade()) {
            if (auto* ctx = f->rawContext()) {
                if (auto* reg = ctx->imageSources()) {
                    for (const QString& ext : reg->supportedExtensions()) {
                        const QString norm = ext.trimmed().toLower();
                        if (!norm.isEmpty()) {
                            allowedExts.insert(norm.startsWith(QLatin1Char('.')) ? norm.mid(1) : norm);
                        }
                    }
                }
            }
        }

        QJsonArray out;
        const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
        for (const QFileInfo& fi : entries) {
            const QString suffix = fi.suffix().toLower();
            if (allowedExts.contains(suffix)) {
                out.append(fi.absoluteFilePath());
            }
        }
        const QByteArray compact = QJsonDocument(out).toJson(QJsonDocument::Compact);
        return {true, std::string(compact.constData(), size_t(compact.size()))};
    });
}

napi_value NapiCoreHost::napiSubscribeEvents(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    if (argc >= 1 && args[0] != nullptr) {
        napi_valuetype vtype = napi_undefined;
        napi_typeof(env, args[0], &vtype);
        if (vtype == napi_function) {
            instance().setEventCallback(env, args[0]);
        } else {
            instance().clearEventCallback();
        }
    } else {
        instance().clearEventCallback();
    }
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

}  // namespace janus::harmony
