#include "NapiAiBridge.h"
#include "NapiCoreHost.h"

#include "janus/ai/Inpainting.h"
#include "janus/ai/ModelStore.h"
#include "janus/ai/OcrModel.h"
#include "janus/ai/SuperResolution.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtGlobal>

#include <hilog/log.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace janus::harmony {
namespace {

constexpr unsigned int kHiLogDomain = 0xD001100;
constexpr const char* kHiLogTag = "JanusNapiAi";

janus::ai::ModelId parseModelId(const std::string& id) {
    if (id == "portrait-matting") return janus::ai::ModelId::PortraitMatting;
    if (id == "super-resolution") return janus::ai::ModelId::SuperResolution;
    if (id == "inpainting") return janus::ai::ModelId::Inpainting;
    return janus::ai::ModelId::GeneralMatting;
}

struct AiResultPacket {
    napi_deferred deferred = nullptr;
    bool ok = false;
    std::string payload;
};

struct AiProgressPacket {
    int phase = 0;
    int64_t done = 0;
    int64_t total = 0;
};

void onAiResultJs(napi_env env, napi_value, void*, void* raw) {
    std::unique_ptr<AiResultPacket> pkt(static_cast<AiResultPacket*>(raw));
    if (!env || !pkt || !pkt->deferred) return;
    if (pkt->ok) {
        napiResolveDeferredString(env, pkt->deferred, pkt->payload);
    } else {
        napiRejectDeferredError(env, pkt->deferred, pkt->payload);
    }
}

void onAiProgressJs(napi_env env, napi_value jsCb, void*, void* raw) {
    std::unique_ptr<AiProgressPacket> pkt(static_cast<AiProgressPacket*>(raw));
    if (!env || !jsCb || !pkt) return;
    napi_value argv[3]{};
    napi_create_int32(env, pkt->phase, &argv[0]);
    napi_create_int64(env, pkt->done, &argv[1]);
    napi_create_int64(env, pkt->total, &argv[2]);
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    napi_value ignored = nullptr;
    napi_call_function(env, undef, jsCb, 3, argv, &ignored);
}

void configureOhosAiSandboxDefaults() {
    // Prefer sandboxed in-process NNRt EP with explicit CPU EP fallback on HarmonyOS.
    qputenv("JANUS_OHOS_FORCE_IN_PROCESS", "1");
}

struct AiTaskHandle {
    std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
    std::atomic_bool finished{false};
    std::thread worker;
};

class AiTaskRegistry final {
public:
    static AiTaskRegistry& instance() {
        static AiTaskRegistry reg;
        return reg;
    }

    ~AiTaskRegistry() {
        shutdown();
    }

    void reset() {
        std::vector<std::shared_ptr<AiTaskHandle>> finishedTasks;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopping.store(false);
            for (auto it = m_tasks.begin(); it != m_tasks.end();) {
                if ((*it)->finished.load()) {
                    finishedTasks.push_back(std::move(*it));
                    it = m_tasks.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (auto& t : finishedTasks) {
            if (t->worker.joinable()) t->worker.join();
        }
    }

    void shutdown() {
        std::vector<std::shared_ptr<AiTaskHandle>> toJoin;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopping.store(true);
            for (auto& t : m_tasks) {
                t->cancel->store(true);
            }
            toJoin.swap(m_tasks);
        }
        for (auto& t : toJoin) {
            if (t->worker.joinable()) {
                t->worker.join();
            }
        }
    }

    void cancelAll() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& t : m_tasks) {
            t->cancel->store(true);
        }
    }

    bool isStopping() const noexcept {
        return m_stopping.load();
    }

    template <typename Fn>
    bool spawn(Fn&& body) {
        std::vector<std::shared_ptr<AiTaskHandle>> finishedTasks;
        auto handle = std::make_shared<AiTaskHandle>();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopping.load()) {
                return false;
            }
            for (auto it = m_tasks.begin(); it != m_tasks.end();) {
                if ((*it)->finished.load()) {
                    finishedTasks.push_back(std::move(*it));
                    it = m_tasks.erase(it);
                } else {
                    ++it;
                }
            }
            m_tasks.push_back(handle);
            handle->worker = std::thread([handle, fn = std::forward<Fn>(body)]() mutable {
                fn(handle->cancel);
                handle->finished.store(true);
            });
        }
        for (auto& t : finishedTasks) {
            if (t->worker.joinable()) t->worker.join();
        }
        return true;
    }

private:
    AiTaskRegistry() = default;

    std::mutex m_mutex;
    std::atomic_bool m_stopping{false};
    std::vector<std::shared_ptr<AiTaskHandle>> m_tasks;
};

void completeAiTsfn(napi_threadsafe_function resolveTsfn,
                    napi_threadsafe_function progressTsfn,
                    napi_deferred deferred,
                    bool ok,
                    std::string payload) {
    if (AiTaskRegistry::instance().isStopping()) {
        if (resolveTsfn) napi_release_threadsafe_function(resolveTsfn, napi_tsfn_abort);
        if (progressTsfn) napi_release_threadsafe_function(progressTsfn, napi_tsfn_abort);
        return;
    }
    if (resolveTsfn) {
        auto* pkt = new AiResultPacket{deferred, ok, std::move(payload)};
        if (napi_call_threadsafe_function(resolveTsfn, pkt, napi_tsfn_blocking) != napi_ok) {
            delete pkt;
        }
        napi_release_threadsafe_function(resolveTsfn, napi_tsfn_release);
    }
    if (progressTsfn) {
        napi_release_threadsafe_function(progressTsfn, napi_tsfn_release);
    }
}

}  // namespace

void NapiAiBridge::reset() {
    AiTaskRegistry::instance().reset();
}

void NapiAiBridge::shutdown() {
    AiTaskRegistry::instance().shutdown();
}

napi_value NapiAiBridge::napiGetModelCatalogStatus(napi_env env, napi_callback_info /*info*/) {
    configureOhosAiSandboxDefaults();
    QJsonArray models;
    for (janus::ai::ModelId id : janus::ai::allModels()) {
        const auto& spec = janus::ai::modelSpec(id);
        const auto st = janus::ai::status(id);
        const auto fp = janus::ai::modelFootprint(id);
        QJsonObject o;
        o.insert(QStringLiteral("id"), spec.id);
        o.insert(QStringLiteral("name"), spec.name);
        o.insert(QStringLiteral("license"), spec.license);
        o.insert(QStringLiteral("sha256"), spec.asset.sha256);
        o.insert(QStringLiteral("available"), st.available);
        o.insert(QStringLiteral("message"), st.message);
        o.insert(QStringLiteral("bytes"), static_cast<qint64>(fp.bytes));
        models.append(o);
    }
    const auto pref = janus::ai::devicePreference();
    const auto plan = janus::ai::executionPlan();
    QJsonObject root;
    root.insert(QStringLiteral("models"), models);
    root.insert(QStringLiteral("preference"), janus::ai::devicePreferenceText(pref));
    root.insert(QStringLiteral("activeExecutionProvider"),
                plan.gpu ? QStringLiteral("nnrt") : QStringLiteral("cpu"));
    root.insert(QStringLiteral("cpuFallbackEnabled"), true);
    root.insert(QStringLiteral("harmonyDeviceVerified"), false);
    const QByteArray compact = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return napiMakeString(env, std::string(compact.constData(), size_t(compact.size())));
}

napi_value NapiAiBridge::napiVerifyAndInstallModel(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string modelKey = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string("general-matting");

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);

    napi_value resName = napiMakeString(env, "JanusAiInstall");
    napi_threadsafe_function resolveTsfn = nullptr;
    napi_create_threadsafe_function(env, nullptr, nullptr, resName, 0, 1,
                                    nullptr, nullptr, nullptr, &onAiResultJs, &resolveTsfn);

    napi_threadsafe_function progressTsfn = nullptr;
    if (argc >= 2 && args[1] != nullptr) {
        napi_valuetype vt = napi_undefined;
        napi_typeof(env, args[1], &vt);
        if (vt == napi_function) {
            napi_value progName = napiMakeString(env, "JanusAiProgress");
            napi_create_threadsafe_function(env, args[1], nullptr, progName, 0, 1,
                                            nullptr, nullptr, nullptr, &onAiProgressJs, &progressTsfn);
        }
    }

    const bool spawned = AiTaskRegistry::instance().spawn(
        [modelKey, deferred, resolveTsfn, progressTsfn](const std::shared_ptr<std::atomic_bool>& cancel) {
            configureOhosAiSandboxDefaults();
            const janus::ai::ModelId id = parseModelId(modelKey);
            janus::ai::InstallProgress prog;
            std::atomic<bool> done{false};

            std::thread poller([&]() {
                while (!done.load() && !cancel->load() && !AiTaskRegistry::instance().isStopping()) {
                    if (progressTsfn) {
                        auto* pkt = new AiProgressPacket{
                            prog.phase.load(), prog.done.load(), prog.total.load()};
                        if (napi_call_threadsafe_function(progressTsfn, pkt, napi_tsfn_nonblocking) != napi_ok) {
                            delete pkt;
                        }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(80));
                }
            });

            janus::ai::Result r = janus::ai::verify(id, cancel.get());
            if (!r.succeeded() && !cancel->load()) {
                r = janus::ai::install(id, cancel.get(), {}, &prog);
            }
            if (r.succeeded() && !cancel->load()) {
                // Re-verify SHA-256 integrity of the downloaded .onnx asset before inference.
                r = janus::ai::verify(id, cancel.get());
            }
            done.store(true);
            if (poller.joinable()) poller.join();

            QJsonObject out;
            out.insert(QStringLiteral("model"), QString::fromStdString(modelKey));
            out.insert(QStringLiteral("verified"), r.succeeded());
            out.insert(QStringLiteral("error"), r.error);
            const QByteArray compact = QJsonDocument(out).toJson(QJsonDocument::Compact);
            completeAiTsfn(
                resolveTsfn, progressTsfn, deferred, r.succeeded(),
                r.succeeded() ? std::string(compact.constData(), size_t(compact.size()))
                              : r.error.toStdString());
        });

    if (!spawned) {
        if (resolveTsfn) napi_release_threadsafe_function(resolveTsfn, napi_tsfn_abort);
        if (progressTsfn) napi_release_threadsafe_function(progressTsfn, napi_tsfn_abort);
        napiRejectDeferredError(env, deferred, "AI bridge is shutting down");
    }
    return promise;
}

napi_value NapiAiBridge::napiSetExecutionPreference(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string mode = argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string("auto");
    janus::ai::DevicePreference pref;
    if (mode == "cpu" || mode == "CPU") {
        pref.kind = janus::ai::DeviceKind::Cpu;
    } else if (mode == "nnrt" || mode == "gpu") {
        pref.kind = janus::ai::DeviceKind::Gpu;
        pref.adapter = 0;
    } else {
        pref.kind = janus::ai::DeviceKind::Auto;
    }
    janus::ai::setDevicePreference(pref);
    OH_LOG_Print(LOG_APP, LOG_INFO, kHiLogDomain, kHiLogTag,
                 "AI execution preference set to %{public}s (NNRt with CPU fallback)", mode.c_str());
    napi_value out = nullptr;
    napi_get_boolean(env, true, &out);
    return out;
}

napi_value NapiAiBridge::napiRunSuperResolution(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string srcPath = NapiCoreHost::resolveUriToPath(
        argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{});
    const std::string dstPath = NapiCoreHost::resolveUriToPath(
        argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string{});
    int32_t scale = 2;
    if (argc >= 3) napi_get_value_int32(env, args[2], &scale);

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);
    napi_value workName = napiMakeString(env, "JanusAiUpscale");
    napi_threadsafe_function tsfn = nullptr;
    napi_create_threadsafe_function(env, nullptr, nullptr, workName, 0, 1,
                                    nullptr, nullptr, nullptr, &onAiResultJs, &tsfn);

    const bool spawned = AiTaskRegistry::instance().spawn(
        [srcPath, dstPath, scale, deferred, tsfn](const std::shared_ptr<std::atomic_bool>& cancel) {
            configureOhosAiSandboxDefaults();
            // Verify SHA-256 integrity before invoking runtime; fall back to CPU EP if NNRt fails.
            const auto ver = janus::ai::verify(janus::ai::ModelId::SuperResolution, cancel.get());
            if (!ver.succeeded()) {
                completeAiTsfn(tsfn, nullptr, deferred, false, ver.error.toStdString());
                return;
            }
            const QImage src = NapiCoreHost::loadJanusImage(srcPath);
            janus::ai::UpscaleResult res = janus::ai::upscaleImage(src, scale == 4 ? 4 : 2, cancel.get());
            if (!res.succeeded() && !cancel->load() &&
                janus::ai::devicePreference().kind != janus::ai::DeviceKind::Cpu) {
                OH_LOG_Print(LOG_APP, LOG_WARN, kHiLogDomain, kHiLogTag,
                             "NNRt upscale failed, retrying with isolated CPU fallback");
                janus::ai::DevicePreference cpuPref;
                cpuPref.kind = janus::ai::DeviceKind::Cpu;
                janus::ai::setDevicePreference(cpuPref);
                res = janus::ai::upscaleImage(src, scale == 4 ? 4 : 2, cancel.get());
            }
            const bool saved = res.succeeded() && !dstPath.empty() &&
                               res.image.save(QString::fromStdString(dstPath));
            QJsonObject out;
            out.insert(QStringLiteral("ok"), res.succeeded());
            out.insert(QStringLiteral("outputPath"), QString::fromStdString(dstPath));
            out.insert(QStringLiteral("saved"), saved);
            out.insert(QStringLiteral("width"), res.image.width());
            out.insert(QStringLiteral("height"), res.image.height());
            out.insert(QStringLiteral("executionProvider"),
                       janus::ai::devicePreference().kind == janus::ai::DeviceKind::Cpu
                           ? QStringLiteral("CPU") : QStringLiteral("NNRt"));
            const QByteArray compact = QJsonDocument(out).toJson(QJsonDocument::Compact);
            completeAiTsfn(
                tsfn, nullptr, deferred, res.succeeded(),
                res.succeeded() ? std::string(compact.constData(), size_t(compact.size()))
                                : res.error.toStdString());
        });

    if (!spawned) {
        if (tsfn) napi_release_threadsafe_function(tsfn, napi_tsfn_abort);
        napiRejectDeferredError(env, deferred, "AI bridge is shutting down");
    }
    return promise;
}

napi_value NapiAiBridge::napiRunInpainting(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string srcPath = NapiCoreHost::resolveUriToPath(
        argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{});
    const std::string maskPath = NapiCoreHost::resolveUriToPath(
        argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string{});
    const std::string dstPath = NapiCoreHost::resolveUriToPath(
        argc >= 3 ? napiGetStringUtf8(env, args[2]) : std::string{});

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);
    napi_value workName = napiMakeString(env, "JanusAiInpaint");
    napi_threadsafe_function tsfn = nullptr;
    napi_create_threadsafe_function(env, nullptr, nullptr, workName, 0, 1,
                                    nullptr, nullptr, nullptr, &onAiResultJs, &tsfn);

    const bool spawned = AiTaskRegistry::instance().spawn(
        [srcPath, maskPath, dstPath, deferred, tsfn](const std::shared_ptr<std::atomic_bool>& cancel) {
            configureOhosAiSandboxDefaults();
            const auto ver = janus::ai::verify(janus::ai::ModelId::Inpainting, cancel.get());
            if (!ver.succeeded()) {
                completeAiTsfn(tsfn, nullptr, deferred, false, ver.error.toStdString());
                return;
            }
            const QImage src = NapiCoreHost::loadJanusImage(srcPath);
            const QImage mask = NapiCoreHost::loadJanusImage(maskPath);
            auto res = janus::ai::inpaintImage(src, mask, cancel.get());
            if (!res.succeeded() && !cancel->load() &&
                janus::ai::devicePreference().kind != janus::ai::DeviceKind::Cpu) {
                janus::ai::DevicePreference cpuPref;
                cpuPref.kind = janus::ai::DeviceKind::Cpu;
                janus::ai::setDevicePreference(cpuPref);
                res = janus::ai::inpaintImage(src, mask, cancel.get());
            }
            const bool saved = res.succeeded() && !dstPath.empty() &&
                               res.image.save(QString::fromStdString(dstPath));
            QJsonObject out;
            out.insert(QStringLiteral("ok"), res.succeeded());
            out.insert(QStringLiteral("outputPath"), QString::fromStdString(dstPath));
            out.insert(QStringLiteral("saved"), saved);
            const QByteArray compact = QJsonDocument(out).toJson(QJsonDocument::Compact);
            completeAiTsfn(
                tsfn, nullptr, deferred, res.succeeded(),
                res.succeeded() ? std::string(compact.constData(), size_t(compact.size()))
                                : res.error.toStdString());
        });

    if (!spawned) {
        if (tsfn) napi_release_threadsafe_function(tsfn, napi_tsfn_abort);
        napiRejectDeferredError(env, deferred, "AI bridge is shutting down");
    }
    return promise;
}

napi_value NapiAiBridge::napiRunOcr(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string srcPath = NapiCoreHost::resolveUriToPath(
        argc >= 1 ? napiGetStringUtf8(env, args[0]) : std::string{});
    const std::string langTag = argc >= 2 ? napiGetStringUtf8(env, args[1]) : std::string("zh-Hans");

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);
    napi_value workName = napiMakeString(env, "JanusAiOcr");
    napi_threadsafe_function tsfn = nullptr;
    napi_create_threadsafe_function(env, nullptr, nullptr, workName, 0, 1,
                                    nullptr, nullptr, nullptr, &onAiResultJs, &tsfn);

    const bool spawned = AiTaskRegistry::instance().spawn(
        [srcPath, langTag, deferred, tsfn](const std::shared_ptr<std::atomic_bool>& cancel) {
            configureOhosAiSandboxDefaults();
            const QString qLang = QString::fromStdString(langTag);
            const auto ver = janus::ai::verifyOcrModel(qLang, cancel.get());
            if (!ver.succeeded()) {
                completeAiTsfn(tsfn, nullptr, deferred, false, ver.error.toStdString());
                return;
            }
            const QImage src = NapiCoreHost::loadJanusImage(srcPath);
            const auto res = janus::ai::recognizeWithLocalModel(src, qLang, cancel.get());
            QJsonArray lines;
            for (const auto& line : res.lines) {
                QJsonObject lo;
                lo.insert(QStringLiteral("text"), line.text);
                lo.insert(QStringLiteral("score"), line.score);
                lines.append(lo);
            }
            QJsonObject out;
            out.insert(QStringLiteral("ok"), res.succeeded());
            out.insert(QStringLiteral("text"), res.text);
            out.insert(QStringLiteral("lines"), lines);
            const QByteArray compact = QJsonDocument(out).toJson(QJsonDocument::Compact);
            completeAiTsfn(
                tsfn, nullptr, deferred, res.succeeded(),
                res.succeeded() ? std::string(compact.constData(), size_t(compact.size()))
                                : res.error.toStdString());
        });

    if (!spawned) {
        if (tsfn) napi_release_threadsafe_function(tsfn, napi_tsfn_abort);
        napiRejectDeferredError(env, deferred, "AI bridge is shutting down");
    }
    return promise;
}

napi_value NapiAiBridge::napiCancelAiTask(napi_env env, napi_callback_info /*info*/) {
    AiTaskRegistry::instance().cancelAll();
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
}

}  // namespace janus::harmony
