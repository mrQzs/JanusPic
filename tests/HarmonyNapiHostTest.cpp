#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"
#include "NapiPluginBridge.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QDir>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace janus::harmony {
void NapiPluginBridge::registerBuiltins(janus::facade::CoreFacade&) {}
std::vector<std::string> NapiPluginBridge::registeredToolIds() const { return {}; }
void NapiAiBridge::reset() {}
void NapiAiBridge::shutdown() {}
}  // namespace janus::harmony

namespace {

struct FakeNapiValue {
    std::string str;
    int32_t i32 = 0;
    int64_t i64 = 0;
    double f64 = 0.0;
    bool b = false;
    napi_valuetype type = napi_undefined;
};

struct FakeDeferred {
    std::mutex mtx;
    bool settled = false;
    bool resolved = false;
    bool rejected = false;
    std::string payload;
};

struct FakeTsfn {
    napi_env env = nullptr;
    napi_threadsafe_function_call_js cb = nullptr;
    napi_value jsCb = nullptr;
    std::atomic<int> refCount{1};
};

std::atomic<int> g_tsfnAlive{0};
std::mutex g_deferredMtx;
std::vector<std::shared_ptr<FakeDeferred>> g_deferreds;
std::mutex g_valuesMtx;
std::vector<std::unique_ptr<FakeNapiValue>> g_values;
std::vector<napi_value> g_cbArgs;

napi_value allocValue(FakeNapiValue v) {
    auto ptr = std::make_unique<FakeNapiValue>(std::move(v));
    napi_value raw = reinterpret_cast<napi_value>(ptr.get());
    std::lock_guard<std::mutex> lock(g_valuesMtx);
    g_values.push_back(std::move(ptr));
    return raw;
}

}  // namespace

extern "C" {

napi_status napi_create_promise(napi_env, napi_deferred* deferred, napi_value* promise) {
    auto d = std::make_shared<FakeDeferred>();
    {
        std::lock_guard<std::mutex> lock(g_deferredMtx);
        g_deferreds.push_back(d);
    }
    if (deferred) *deferred = reinterpret_cast<napi_deferred>(d.get());
    if (promise) *promise = allocValue(FakeNapiValue{"promise", 0, 0, 0.0, false, napi_object});
    return napi_ok;
}

napi_status napi_resolve_deferred(napi_env, napi_deferred deferred, napi_value resolution) {
    auto* d = reinterpret_cast<FakeDeferred*>(deferred);
    auto* v = reinterpret_cast<FakeNapiValue*>(resolution);
    if (!d) return napi_invalid_arg;
    std::lock_guard<std::mutex> lock(d->mtx);
    d->settled = true;
    d->resolved = true;
    d->payload = v ? v->str : std::string{};
    return napi_ok;
}

napi_status napi_reject_deferred(napi_env, napi_deferred deferred, napi_value rejection) {
    auto* d = reinterpret_cast<FakeDeferred*>(deferred);
    auto* v = reinterpret_cast<FakeNapiValue*>(rejection);
    if (!d) return napi_invalid_arg;
    std::lock_guard<std::mutex> lock(d->mtx);
    d->settled = true;
    d->rejected = true;
    d->payload = v ? v->str : std::string{};
    return napi_ok;
}

napi_status napi_create_string_utf8(napi_env, const char* str, size_t length, napi_value* result) {
    std::string s;
    if (str) {
        s = (length == NAPI_AUTO_LENGTH) ? std::string(str) : std::string(str, length);
    }
    if (result) *result = allocValue(FakeNapiValue{std::move(s), 0, 0, 0.0, false, napi_string});
    return napi_ok;
}

napi_status napi_get_value_string_utf8(napi_env, napi_value value, char* buf, size_t bufsize, size_t* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    const std::string& s = v ? v->str : std::string{};
    if (!buf) {
        if (result) *result = s.size();
        return napi_ok;
    }
    const size_t copyLen = std::min(s.size(), bufsize > 0 ? bufsize - 1 : 0);
    if (copyLen > 0) std::memcpy(buf, s.data(), copyLen);
    if (bufsize > 0) buf[copyLen] = '\0';
    if (result) *result = copyLen;
    return napi_ok;
}

napi_status napi_create_error(napi_env, napi_value, napi_value msg, napi_value* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(msg);
    if (result) *result = allocValue(FakeNapiValue{v ? v->str : std::string{}, 0, 0, 0.0, false, napi_object});
    return napi_ok;
}

napi_status napi_get_boolean(napi_env, bool value, napi_value* result) {
    if (result) *result = allocValue(FakeNapiValue{{}, 0, 0, 0.0, value, napi_boolean});
    return napi_ok;
}

napi_status napi_get_undefined(napi_env, napi_value* result) {
    if (result) *result = allocValue(FakeNapiValue{});
    return napi_ok;
}

napi_status napi_get_cb_info(napi_env, napi_callback_info, size_t* argc, napi_value* argv, napi_value*, void**) {
    std::lock_guard<std::mutex> lock(g_valuesMtx);
    const size_t n = (argc && argv) ? std::min(*argc, g_cbArgs.size()) : 0;
    for (size_t i = 0; i < n; ++i) argv[i] = g_cbArgs[i];
    if (argc) *argc = n;
    return napi_ok;
}

napi_status napi_get_value_int32(napi_env, napi_value value, int32_t* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    if (!v || v->type != napi_number) return napi_invalid_arg;
    if (result) *result = v->i32;
    return napi_ok;
}

napi_status napi_get_value_int64(napi_env, napi_value value, int64_t* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    if (result) *result = v ? v->i64 : 0;
    return napi_ok;
}

napi_status napi_get_value_double(napi_env, napi_value value, double* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    if (result) *result = v ? v->f64 : 0.0;
    return napi_ok;
}

napi_status napi_get_value_bool(napi_env, napi_value value, bool* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    if (result) *result = v ? v->b : false;
    return napi_ok;
}

napi_status napi_typeof(napi_env, napi_value value, napi_valuetype* result) {
    auto* v = reinterpret_cast<FakeNapiValue*>(value);
    if (result) *result = v ? v->type : napi_undefined;
    return napi_ok;
}

napi_status napi_create_int32(napi_env, int32_t value, napi_value* result) {
    if (result) *result = allocValue(FakeNapiValue{{}, value, 0, 0.0, false, napi_number});
    return napi_ok;
}

napi_status napi_create_int64(napi_env, int64_t value, napi_value* result) {
    if (result) *result = allocValue(FakeNapiValue{{}, 0, value, 0.0, false, napi_number});
    return napi_ok;
}

napi_status napi_call_function(napi_env, napi_value, napi_value, size_t, const napi_value*, napi_value*) {
    return napi_ok;
}

napi_status napi_create_threadsafe_function(napi_env env, napi_value func, napi_value, napi_value,
                                          size_t, size_t, void*, napi_finalize, void*,
                                          napi_threadsafe_function_call_js call_js_cb,
                                          napi_threadsafe_function* result) {
    auto* tsfn = new FakeTsfn{env, call_js_cb, func, 1};
    ++g_tsfnAlive;
    if (result) *result = reinterpret_cast<napi_threadsafe_function>(tsfn);
    return napi_ok;
}

napi_status napi_call_threadsafe_function(napi_threadsafe_function func, void* data,
                                        napi_threadsafe_function_call_mode) {
    auto* tsfn = reinterpret_cast<FakeTsfn*>(func);
    if (!tsfn) return napi_invalid_arg;
    if (tsfn->cb) tsfn->cb(tsfn->env, tsfn->jsCb, nullptr, data);
    return napi_ok;
}

napi_status napi_release_threadsafe_function(napi_threadsafe_function func,
                                           napi_threadsafe_function_release_mode) {
    auto* tsfn = reinterpret_cast<FakeTsfn*>(func);
    if (!tsfn) return napi_invalid_arg;
    if (tsfn->refCount.fetch_sub(1) == 1) {
        --g_tsfnAlive;
        delete tsfn;
    }
    return napi_ok;
}

napi_status napi_define_properties(napi_env, napi_value, size_t, const napi_property_descriptor*) {
    return napi_ok;
}

napi_status napi_get_named_property(napi_env, napi_value, const char*, napi_value*) {
    return napi_generic_failure;
}

napi_status napi_unwrap(napi_env, napi_value, void**) {
    return napi_generic_failure;
}

void napi_module_register(napi_module*) {}

}  // extern "C"

class HarmonyNapiHostTest final : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void concurrentInvokeAndDisposeNoUaf();
    void dispatchAsyncToHostRejectsAndReleasesTsfnWhenUninitializedOrDisposed();
    void buildResidencyUboMapsNdcToLogicalPixels();
    void dualCanvasFetchDifferentiatesLeftAndRightPages();
    void dualCanvasRtlAndPendingTransformPreservePageOffset();
    void onSurfaceChangedNormalizesEmptySurfaceId();
    void napiOpenFileSeedsNavigationAndRepaintsOnSwitch();
    void napiOpenFileFailureClosesDocumentAndRepaints();

private:
    bool m_hadTmpDir = false;
    QByteArray m_origTmpDir;
};

void HarmonyNapiHostTest::init() {
    m_hadTmpDir = qEnvironmentVariableIsSet("TMPDIR");
    m_origTmpDir = qgetenv("TMPDIR");
}

void HarmonyNapiHostTest::cleanup() {
    janus::harmony::NapiCoreHost::instance().dispose();
    if (m_hadTmpDir) {
        qputenv("TMPDIR", m_origTmpDir);
    } else {
        qunsetenv("TMPDIR");
    }
}

void HarmonyNapiHostTest::concurrentInvokeAndDisposeNoUaf() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString filesQ = tmp.filePath(QStringLiteral("files"));
    const QString cacheQ = tmp.filePath(QStringLiteral("cache"));
    QVERIFY(QDir().mkpath(filesQ));
    QVERIFY(QDir().mkpath(cacheQ));
    const std::string filesDir = filesQ.toStdString();
    const std::string cacheDir = cacheQ.toStdString();

    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();

    for (int cycle = 0; cycle < 6; ++cycle) {
        QVERIFY(host.init(filesDir, cacheDir));
        std::atomic<bool> stopWorkers{false};
        std::atomic<int> completedSync{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&]() {
                while (!stopWorkers.load(std::memory_order_relaxed)) {
                    if (host.invokeSyncOnHostThread([&]() {
                            if (auto* f = host.facade()) {
                                (void)f->state();
                            }
                        })) {
                        ++completedSync;
                    }
                    host.postToHostThread([]() {});
                    std::this_thread::yield();
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        host.dispose();
        stopWorkers.store(true, std::memory_order_relaxed);
        for (auto& th : threads) th.join();
        QVERIFY(completedSync.load() >= 0);
        QVERIFY(!host.isInitialized());
        QVERIFY(!host.invokeSyncOnHostThread([]() {}));
        QVERIFY(!host.postToHostThread([]() {}));
    }
}

void HarmonyNapiHostTest::dispatchAsyncToHostRejectsAndReleasesTsfnWhenUninitializedOrDisposed() {
    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();
    QVERIFY(!host.isInitialized());

    napi_env fakeEnv = reinterpret_cast<napi_env>(uintptr_t(0x1));
    const int baseAlive = g_tsfnAlive.load();

    // 1. Before init(): promise rejects promptly and tsfn is released cleanly.
    const size_t beforeIdx = [&]() {
        std::lock_guard<std::mutex> lock(g_deferredMtx);
        return g_deferreds.size();
    }();
    napi_value p1 = janus::harmony::NapiCoreHost::dispatchAsyncToHost(
        fakeEnv, []() -> std::pair<bool, std::string> { return {true, "ok"}; });
    QVERIFY(p1 != nullptr);
    std::shared_ptr<FakeDeferred> d1;
    {
        std::lock_guard<std::mutex> lock(g_deferredMtx);
        QCOMPARE(g_deferreds.size(), beforeIdx + 1);
        d1 = g_deferreds.back();
    }
    {
        std::lock_guard<std::mutex> lock(d1->mtx);
        QVERIFY(d1->settled);
        QVERIFY(d1->rejected);
        QVERIFY(d1->payload.find("not initialized") != std::string::npos);
    }
    QCOMPARE(g_tsfnAlive.load(), baseAlive);

    // 2. While initialized: promise resolves and tsfn is released cleanly.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("f"))));
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("c"))));
    QVERIFY(host.init(tmp.filePath(QStringLiteral("f")).toStdString(),
                      tmp.filePath(QStringLiteral("c")).toStdString()));

    napi_value p2 = janus::harmony::NapiCoreHost::dispatchAsyncToHost(
        fakeEnv, []() -> std::pair<bool, std::string> { return {true, "{\"ok\":true}"}; });
    QVERIFY(p2 != nullptr);
    std::shared_ptr<FakeDeferred> d2;
    {
        std::lock_guard<std::mutex> lock(g_deferredMtx);
        d2 = g_deferreds.back();
    }
    for (int i = 0; i < 200; ++i) {
        {
            std::lock_guard<std::mutex> lock(d2->mtx);
            if (d2->settled) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    {
        std::lock_guard<std::mutex> lock(d2->mtx);
        QVERIFY(d2->settled);
        QVERIFY(d2->resolved);
        QCOMPARE(QString::fromStdString(d2->payload), QStringLiteral("{\"ok\":true}"));
    }
    QCOMPARE(g_tsfnAlive.load(), baseAlive);

    // 3. After dispose(): promise rejects promptly and tsfn is released cleanly.
    host.dispose();
    napi_value p3 = janus::harmony::NapiCoreHost::dispatchAsyncToHost(
        fakeEnv, []() -> std::pair<bool, std::string> { return {true, "should-not-run"}; });
    QVERIFY(p3 != nullptr);
    std::shared_ptr<FakeDeferred> d3;
    {
        std::lock_guard<std::mutex> lock(g_deferredMtx);
        d3 = g_deferreds.back();
    }
    {
        std::lock_guard<std::mutex> lock(d3->mtx);
        QVERIFY(d3->settled);
        QVERIFY(d3->rejected);
        QVERIFY(d3->payload.find("not initialized") != std::string::npos);
    }
    QCOMPARE(g_tsfnAlive.load(), baseAlive);
}

void HarmonyNapiHostTest::buildResidencyUboMapsNdcToLogicalPixels() {
    auto applyMat4 = [](const float m[16], float x, float y) -> std::pair<float, float> {
        const float ox = m[0] * x + m[4] * y + m[12];
        const float oy = m[1] * x + m[5] * y + m[13];
        return {ox, oy};
    };

    janus::harmony::ResidencyTransformUbo ubo1{};
    janus::harmony::ViewportTransform vp1;
    vp1.zoom = 1.0;
    vp1.dpr = 1.0;
    vp1.fitToWindow = true;
    janus::harmony::buildResidencyUbo(ubo1, 800, 600, 800, 600, vp1);

    const auto [x0, y0] = applyMat4(ubo1.logical, -1.0f, -1.0f);
    const auto [x1, y1] = applyMat4(ubo1.logical, 1.0f, 1.0f);
    QVERIFY(std::abs(x0 - 0.0f) < 1e-3f);
    QVERIFY(std::abs(y0 - 600.0f) < 1e-3f);
    QVERIFY(std::abs(x1 - 800.0f) < 1e-3f);
    QVERIFY(std::abs(y1 - 0.0f) < 1e-3f);
    QVERIFY(std::abs(x1 - x0) > ubo1.options[2]);
    QVERIFY(std::abs(y0 - y1) > ubo1.options[2]);

    janus::harmony::ResidencyTransformUbo ubo2{};
    janus::harmony::ViewportTransform vp2;
    vp2.zoom = 1.0;
    vp2.dpr = 2.0;
    vp2.fitToWindow = true;
    janus::harmony::buildResidencyUbo(ubo2, 800, 600, 800, 600, vp2);
    const auto [lx0, ly0] = applyMat4(ubo2.logical, -1.0f, -1.0f);
    const auto [lx1, ly1] = applyMat4(ubo2.logical, 1.0f, 1.0f);
    QVERIFY(std::abs(lx0 - 0.0f) < 1e-3f);
    QVERIFY(std::abs(ly0 - 300.0f) < 1e-3f);
    QVERIFY(std::abs(lx1 - 400.0f) < 1e-3f);
    QVERIFY(std::abs(ly1 - 0.0f) < 1e-3f);
}

void HarmonyNapiHostTest::dualCanvasFetchDifferentiatesLeftAndRightPages() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("f"))));
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("c"))));
    const QString pngPath = tmp.filePath(QStringLiteral("sample.png"));
    QImage img(64, 64, QImage::Format_RGBA8888);
    img.fill(QColor(40, 120, 200, 255));
    QVERIFY(img.save(pngPath, "PNG"));

    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();
    QVERIFY(host.init(tmp.filePath(QStringLiteral("f")).toStdString(),
                      tmp.filePath(QStringLiteral("c")).toStdString()));

    bool openOk = false;
    QVERIFY(host.invokeSyncOnHostThread([&]() {
        auto* f = host.facade();
        QVERIFY(f);
        openOk = f->openImage(pngPath.toStdString());
        if (openOk) {
            janus::harmony::ViewportTransform vp;
            const auto left = janus::harmony::fetchVisibleFrameForSurface(f, "dualLeftCanvas", 400, 400, vp);
            const auto right = janus::harmony::fetchVisibleFrameForSurface(f, "dualRightCanvas", 400, 400, vp);
            QVERIFY(!left.tiles.empty());
            QVERIFY(right.tiles.empty());

            janus::harmony::ViewportTransform blankVp;
            blankVp.pageOffset = -1;
            const auto blankLeft = janus::harmony::fetchVisibleFrameForSurface(f, "dualLeftCanvas", 400, 400, blankVp);
            QVERIFY(blankLeft.tiles.empty());
        }
    }));
    QVERIFY(openOk);
    host.dispose();
}

namespace {

bool writeTwoPageRgbaTiff(const QString& path) {
    constexpr uint32_t w = 16;
    constexpr uint32_t h = 16;
    constexpr uint32_t pixelBytes = w * h * 4;
    constexpr uint16_t numEntries = 12;
    constexpr uint32_t ifdSize = 2 + numEntries * 12 + 4;

    std::vector<uint8_t> data;
    data.reserve(8 + 2 * (ifdSize + 8 + pixelBytes));
    auto appendU16 = [&](uint16_t v) {
        data.push_back(static_cast<uint8_t>(v & 0xFF));
        data.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto appendU32 = [&](uint32_t v) {
        data.push_back(static_cast<uint8_t>(v & 0xFF));
        data.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        data.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        data.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };
    auto appendEntry = [&](uint16_t tag, uint16_t type, uint32_t count, uint32_t valOrOff) {
        appendU16(tag);
        appendU16(type);
        appendU32(count);
        appendU32(valOrOff);
    };

    // TIFF LE header
    data.push_back('I');
    data.push_back('I');
    appendU16(42);
    appendU32(8);

    auto appendPage = [&](uint32_t ifdOffset, uint32_t nextIfdOffset, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        const uint32_t bpsOffset = ifdOffset + ifdSize;
        const uint32_t pixOffset = bpsOffset + 8;
        appendU16(numEntries);
        appendEntry(256, 4, 1, w);          // ImageWidth
        appendEntry(257, 4, 1, h);          // ImageLength
        appendEntry(258, 3, 4, bpsOffset);  // BitsPerSample
        appendEntry(259, 3, 1, 1);          // Compression = None
        appendEntry(262, 3, 1, 2);          // Photometric = RGB
        appendEntry(273, 4, 1, pixOffset);  // StripOffsets
        appendEntry(274, 3, 1, 1);          // Orientation = TopLeft
        appendEntry(277, 3, 1, 4);          // SamplesPerPixel
        appendEntry(278, 4, 1, h);          // RowsPerStrip
        appendEntry(279, 4, 1, pixelBytes); // StripByteCounts
        appendEntry(284, 3, 1, 1);          // PlanarConfiguration = Contig
        appendEntry(338, 3, 1, 2);          // ExtraSamples = Unassociated alpha
        appendU32(nextIfdOffset);

        appendU16(8);
        appendU16(8);
        appendU16(8);
        appendU16(8);
        for (uint32_t i = 0; i < w * h; ++i) {
            data.push_back(r);
            data.push_back(g);
            data.push_back(b);
            data.push_back(a);
        }
    };

    const uint32_t pageSpan = ifdSize + 8 + pixelBytes;
    const uint32_t ifd0Offset = 8;
    const uint32_t ifd1Offset = ifd0Offset + pageSpan;
    appendPage(ifd0Offset, ifd1Offset, 255, 0, 0, 255);  // Page 0: RED
    appendPage(ifd1Offset, 0, 0, 0, 255, 255);           // Page 1: BLUE

    QFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return false;
    return out.write(reinterpret_cast<const char*>(data.data()), static_cast<qint64>(data.size())) ==
           static_cast<qint64>(data.size());
}

}  // namespace

void HarmonyNapiHostTest::dualCanvasRtlAndPendingTransformPreservePageOffset() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("f"))));
    QVERIFY(QDir().mkpath(tmp.filePath(QStringLiteral("c"))));
    const QString tiffPath = tmp.filePath(QStringLiteral("two_page.tif"));
    QVERIFY(writeTwoPageRgbaTiff(tiffPath));

    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.onSurfaceDestroyed("dualLeftCanvas");
    renderer.onSurfaceDestroyed("dualRightCanvas");
    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();

    // Verify napiViewportUpdateTransform sets hasExplicitPageOffset only when arg 6 is a valid int32.
    {
        napi_env fakeEnv = reinterpret_cast<napi_env>(uintptr_t(0x1));
        napi_value aZoom = allocValue(FakeNapiValue{{}, 0, 0, 1.0, false, napi_number});
        napi_value aPanX = allocValue(FakeNapiValue{{}, 0, 0, 0.0, false, napi_number});
        napi_value aPanY = allocValue(FakeNapiValue{{}, 0, 0, 0.0, false, napi_number});
        napi_value aDpr = allocValue(FakeNapiValue{{}, 0, 0, 1.0, false, napi_number});
        napi_value aFit = allocValue(FakeNapiValue{{}, 0, 0, 0.0, true, napi_boolean});
        napi_value aSurfaceRight = allocValue(FakeNapiValue{"dualRightCanvas", 0, 0, 0.0, false, napi_string});
        napi_value aOffsetZero = allocValue(FakeNapiValue{{}, 0, 0, 0.0, false, napi_number});
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs = {aZoom, aPanX, aPanY, aDpr, aFit, aSurfaceRight, aOffsetZero};
        }
        janus::harmony::NapiCanvasRenderer::napiViewportUpdateTransform(fakeEnv, nullptr);
        const auto rightPending = renderer.viewportTransform("dualRightCanvas");
        QVERIFY(rightPending.hasExplicitPageOffset);
        QCOMPARE(rightPending.pageOffset, 0);

        napi_value aSurfaceMain = allocValue(FakeNapiValue{"janusCanvas", 0, 0, 0.0, false, napi_string});
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs = {aZoom, aPanX, aPanY, aDpr, aFit, aSurfaceMain};
        }
        janus::harmony::NapiCanvasRenderer::napiViewportUpdateTransform(fakeEnv, nullptr);
        const auto mainPending = renderer.viewportTransform("janusCanvas");
        QVERIFY(!mainPending.hasExplicitPageOffset);
        QCOMPARE(mainPending.pageOffset, 0);

        std::lock_guard<std::mutex> lock(g_valuesMtx);
        g_cbArgs.clear();
    }
    renderer.clearPendingViewports();

    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();
    QVERIFY(host.init(tmp.filePath(QStringLiteral("f")).toStdString(),
                      tmp.filePath(QStringLiteral("c")).toStdString()));

    bool openOk = false;
    int pageCount = 0;
    QVERIFY(host.invokeSyncOnHostThread([&]() {
        auto* f = host.facade();
        QVERIFY(f);
        openOk = f->openImage(tiffPath.toStdString());
        if (!openOk) return;
        const auto snap = f->state();
        pageCount = snap.pageCount;
        QCOMPARE(snap.currentPage, 0);

        // (a) RTL mode: dualRightCanvas has explicit pageOffset = 0 -> page 0 (RED).
        janus::harmony::ViewportTransform rtlRight;
        rtlRight.hasExplicitPageOffset = true;
        rtlRight.pageOffset = 0;
        const auto rightFrame = janus::harmony::fetchVisibleFrameForSurface(
            f, "dualRightCanvas", 64, 64, rtlRight);
        QVERIFY(!rightFrame.tiles.empty());
        QVERIFY(rightFrame.tiles[0].pixels.bytes.size() >= 4);
        QCOMPARE(rightFrame.tiles[0].pixels.bytes[0], uint8_t(255));
        QCOMPARE(rightFrame.tiles[0].pixels.bytes[1], uint8_t(0));
        QCOMPARE(rightFrame.tiles[0].pixels.bytes[2], uint8_t(0));

        // dualLeftCanvas has explicit pageOffset = 1 -> page 1 (BLUE) when multi-page TIFF is enabled.
        janus::harmony::ViewportTransform rtlLeft;
        rtlLeft.hasExplicitPageOffset = true;
        rtlLeft.pageOffset = 1;
        const auto leftFrame = janus::harmony::fetchVisibleFrameForSurface(
            f, "dualLeftCanvas", 64, 64, rtlLeft);
        if (pageCount >= 2) {
            QVERIFY(!leftFrame.tiles.empty());
            QVERIFY(leftFrame.tiles[0].pixels.bytes.size() >= 4);
            QCOMPARE(leftFrame.tiles[0].pixels.bytes[0], uint8_t(0));
            QCOMPARE(leftFrame.tiles[0].pixels.bytes[1], uint8_t(0));
            QCOMPARE(leftFrame.tiles[0].pixels.bytes[2], uint8_t(255));
        } else {
            QVERIFY(leftFrame.tiles.empty());
        }

        // (b) Pending viewport transform (pageOffset = -1) before onSurfaceCreated preserves -1 and renders blank stage (22, 22, 22).
        janus::harmony::ViewportTransform pendingBlank;
        pendingBlank.hasExplicitPageOffset = true;
        pendingBlank.pageOffset = -1;
        renderer.updateViewportTransform("dualRightCanvas", pendingBlank);
        renderer.onSurfaceCreated("dualRightCanvas", nullptr, 64, 64);

        const auto appliedVp = renderer.viewportTransform("dualRightCanvas");
        QVERIFY(appliedVp.hasExplicitPageOffset);
        QCOMPARE(appliedVp.pageOffset, -1);

        const auto blankFrame = janus::harmony::fetchVisibleFrameForSurface(
            f, "dualRightCanvas", 64, 64, appliedVp);
        QVERIFY(blankFrame.tiles.empty());

        std::vector<uint8_t> rgba(64 * 64 * 4, 0);
        janus::harmony::renderFrameToRgbaBuffer(rgba.data(), 64 * 4, 64, 64, blankFrame, appliedVp);
        const size_t centerOff = (32 * 64 + 32) * 4;
        QCOMPARE(rgba[centerOff + 0], uint8_t(22));
        QCOMPARE(rgba[centerOff + 1], uint8_t(22));
        QCOMPARE(rgba[centerOff + 2], uint8_t(22));
        QCOMPARE(rgba[centerOff + 3], uint8_t(255));
    }));
    QVERIFY(openOk);

    renderer.onSurfaceDestroyed("dualRightCanvas");
    renderer.clearPendingViewports();
    host.dispose();
}

void HarmonyNapiHostTest::onSurfaceChangedNormalizesEmptySurfaceId() {
    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.onSurfaceDestroyed("janusCanvas");
    QCOMPARE(renderer.surfaceSize("janusCanvas"), (std::pair<uint64_t, uint64_t>{0, 0}));
    QCOMPARE(renderer.surfaceSize(""), (std::pair<uint64_t, uint64_t>{0, 0}));

    // Calling onSurfaceChanged when no surface exists is a safe no-op.
    renderer.onSurfaceChanged("", 320, 240);
    QCOMPARE(renderer.surfaceSize("janusCanvas"), (std::pair<uint64_t, uint64_t>{0, 0}));

    renderer.onSurfaceCreated("", nullptr, 100, 100);
    QCOMPARE(renderer.surfaceSize("janusCanvas"), (std::pair<uint64_t, uint64_t>{100, 100}));
    QCOMPARE(renderer.surfaceSize(""), (std::pair<uint64_t, uint64_t>{100, 100}));

    renderer.onSurfaceChanged("", 320, 240);
    QCOMPARE(renderer.surfaceSize("janusCanvas"), (std::pair<uint64_t, uint64_t>{320, 240}));
    QCOMPARE(renderer.surfaceSize(""), (std::pair<uint64_t, uint64_t>{320, 240}));

    renderer.onSurfaceDestroyed("");
    QCOMPARE(renderer.surfaceSize("janusCanvas"), (std::pair<uint64_t, uint64_t>{0, 0}));
}

void HarmonyNapiHostTest::napiOpenFileSeedsNavigationAndRepaintsOnSwitch() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString filesDir = tmp.filePath(QStringLiteral("f"));
    const QString cacheDir = tmp.filePath(QStringLiteral("c"));
    const QString imgDir = tmp.filePath(QStringLiteral("imgs"));
    const QString tiffDir = tmp.filePath(QStringLiteral("tiff"));
    QVERIFY(QDir().mkpath(filesDir));
    QVERIFY(QDir().mkpath(cacheDir));
    QVERIFY(QDir().mkpath(imgDir));
    QVERIFY(QDir().mkpath(tiffDir));

    const QString pathA = imgDir + QStringLiteral("/a.png");
    const QString pathB = imgDir + QStringLiteral("/b.png");
    QImage imgA(16, 16, QImage::Format_RGBA8888);
    imgA.fill(QColor(220, 20, 20, 255));
    QVERIFY(imgA.save(pathA, "PNG"));

    QImage imgB(32, 32, QImage::Format_RGBA8888);
    imgB.fill(QColor(20, 220, 20, 255));
    QVERIFY(imgB.save(pathB, "PNG"));

    const QString tiffPath = tiffDir + QStringLiteral("/two_page.tif");
    QVERIFY(writeTwoPageRgbaTiff(tiffPath));

    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();
    renderer.onSurfaceCreated("janusCanvas", nullptr, 64, 64);

    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();
    QVERIFY(host.init(filesDir.toStdString(), cacheDir.toStdString()));

    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") >= 1);

    napi_env fakeEnv = reinterpret_cast<napi_env>(uintptr_t(0x1));
    auto invokeAsync = [&](auto fn, std::vector<napi_value> args) -> std::pair<bool, std::string> {
        size_t idx = 0;
        {
            std::lock_guard<std::mutex> lock(g_deferredMtx);
            idx = g_deferreds.size();
        }
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs = std::move(args);
        }
        napi_value promise = fn(fakeEnv, nullptr);
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs.clear();
        }
        if (!promise) return {false, "null promise"};
        std::shared_ptr<FakeDeferred> def;
        {
            std::lock_guard<std::mutex> lock(g_deferredMtx);
            if (g_deferreds.size() <= idx) return {false, "missing deferred"};
            def = g_deferreds.back();
        }
        for (int i = 0; i < 500; ++i) {
            {
                std::lock_guard<std::mutex> lock(def->mtx);
                if (def->settled) {
                    return {def->resolved, def->payload};
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return {false, "timeout"};
    };

    const uint64_t rep0 = renderer.repaintRequestCount("janusCanvas");
    const uint64_t cyc0 = renderer.renderCycleCount("janusCanvas");
    const auto openA = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                   {allocValue(FakeNapiValue{pathA.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY2(openA.first, openA.second.c_str());
    const QJsonObject objA = QJsonDocument::fromJson(QByteArray::fromStdString(openA.second)).object();
    QVERIFY(objA.value(QStringLiteral("isOpen")).toBool());
    QCOMPARE(objA.value(QStringLiteral("width")).toInt(), 16);
    QCOMPARE(objA.value(QStringLiteral("height")).toInt(), 16);
    QVERIFY(objA.value(QStringLiteral("path")).toString().endsWith(QStringLiteral("a.png")));
    QVERIFY(renderer.repaintRequestCount("janusCanvas") > rep0);
    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cyc0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") > cyc0);

    // Wait for DirectoryNavigator background scan to populate b.png.
    bool navReady = false;
    for (int i = 0; i < 400 && !navReady; ++i) {
        host.invokeSyncOnHostThread([&]() {
            if (auto* f = host.facade()) {
                if (auto* ctx = f->rawContext()) {
                    if (auto* nav = ctx->navigator()) {
                        navReady = !nav->isScanning() && nav->count() == 2;
                    }
                }
            }
        });
        if (!navReady) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    QVERIFY(navReady);

    const uint64_t rep1 = renderer.repaintRequestCount("janusCanvas");
    const uint64_t cyc1 = renderer.renderCycleCount("janusCanvas");
    const auto nextRes = invokeAsync(&janus::harmony::NapiCoreHost::napiNavigateNext, {});
    QVERIFY2(nextRes.first, nextRes.second.c_str());
    const QJsonObject objB = QJsonDocument::fromJson(QByteArray::fromStdString(nextRes.second)).object();
    QVERIFY(objB.value(QStringLiteral("isOpen")).toBool());
    QCOMPARE(objB.value(QStringLiteral("width")).toInt(), 32);
    QCOMPARE(objB.value(QStringLiteral("height")).toInt(), 32);
    QVERIFY(objB.value(QStringLiteral("path")).toString().endsWith(QStringLiteral("b.png")));
    QVERIFY(renderer.repaintRequestCount("janusCanvas") > rep1);
    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cyc1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") > cyc1);

    const uint64_t rep2 = renderer.repaintRequestCount("janusCanvas");
    const uint64_t cyc2 = renderer.renderCycleCount("janusCanvas");
    const auto prevRes = invokeAsync(&janus::harmony::NapiCoreHost::napiNavigatePrevious, {});
    QVERIFY2(prevRes.first, prevRes.second.c_str());
    const QJsonObject objPrev = QJsonDocument::fromJson(QByteArray::fromStdString(prevRes.second)).object();
    QVERIFY(objPrev.value(QStringLiteral("isOpen")).toBool());
    QCOMPARE(objPrev.value(QStringLiteral("width")).toInt(), 16);
    QCOMPARE(objPrev.value(QStringLiteral("height")).toInt(), 16);
    QVERIFY(objPrev.value(QStringLiteral("path")).toString().endsWith(QStringLiteral("a.png")));
    QVERIFY(renderer.repaintRequestCount("janusCanvas") > rep2);
    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cyc2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") > cyc2);

    // Multi-page TIFF setCurrentPage(1) switches page and triggers repaint when libtiff is enabled.
    const auto openTiff = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                      {allocValue(FakeNapiValue{tiffPath.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY2(openTiff.first, openTiff.second.c_str());
    const QJsonObject objTiff0 = QJsonDocument::fromJson(QByteArray::fromStdString(openTiff.second)).object();
    QVERIFY(objTiff0.value(QStringLiteral("isOpen")).toBool());
    QCOMPARE(objTiff0.value(QStringLiteral("currentPage")).toInt(), 0);
    if (objTiff0.value(QStringLiteral("pageCount")).toInt() >= 2) {
        QCOMPARE(objTiff0.value(QStringLiteral("pageCount")).toInt(), 2);
        const uint64_t rep3 = renderer.repaintRequestCount("janusCanvas");
        const uint64_t cyc3 = renderer.renderCycleCount("janusCanvas");
        const auto page1Res = invokeAsync(&janus::harmony::NapiCoreHost::napiSetCurrentPage,
                                          {allocValue(FakeNapiValue{{}, 1, 0, 0.0, false, napi_number})});
        QVERIFY2(page1Res.first, page1Res.second.c_str());
        const QJsonObject objTiff1 = QJsonDocument::fromJson(QByteArray::fromStdString(page1Res.second)).object();
        QCOMPARE(objTiff1.value(QStringLiteral("pageCount")).toInt(), 2);
        QCOMPARE(objTiff1.value(QStringLiteral("currentPage")).toInt(), 1);
        QVERIFY(renderer.repaintRequestCount("janusCanvas") > rep3);
        for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cyc3; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QVERIFY(renderer.renderCycleCount("janusCanvas") > cyc3);
    } else {
        QCOMPARE(objTiff0.value(QStringLiteral("pageCount")).toInt(), 1);
        const auto invalidPageRes = invokeAsync(&janus::harmony::NapiCoreHost::napiSetCurrentPage,
                                                {allocValue(FakeNapiValue{{}, 1, 0, 0.0, false, napi_number})});
        QVERIFY(!invalidPageRes.first);
    }

    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();
    host.dispose();
}

void HarmonyNapiHostTest::napiOpenFileFailureClosesDocumentAndRepaints() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString filesDir = tmp.filePath(QStringLiteral("f"));
    const QString cacheDir = tmp.filePath(QStringLiteral("c"));
    QVERIFY(QDir().mkpath(filesDir));
    QVERIFY(QDir().mkpath(cacheDir));

    const QString goodPath = tmp.filePath(QStringLiteral("good.png"));
    QImage goodImg(16, 16, QImage::Format_RGBA8888);
    goodImg.fill(QColor(220, 20, 20, 255));
    QVERIFY(goodImg.save(goodPath, "PNG"));

    const QString corruptPath = tmp.filePath(QStringLiteral("corrupt.png"));
    {
        QFile cf(corruptPath);
        QVERIFY(cf.open(QIODevice::WriteOnly));
        QCOMPARE(cf.write("not-a-valid-png"), qint64(15));
    }
    const QString missingPath = tmp.filePath(QStringLiteral("missing.png"));

    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();
    renderer.onSurfaceCreated("janusCanvas", nullptr, 64, 64);

    auto& host = janus::harmony::NapiCoreHost::instance();
    host.dispose();
    QVERIFY(host.init(filesDir.toStdString(), cacheDir.toStdString()));

    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") >= 1);

    napi_env fakeEnv = reinterpret_cast<napi_env>(uintptr_t(0x1));
    auto invokeAsync = [&](auto fn, std::vector<napi_value> args) -> std::pair<bool, std::string> {
        size_t idx = 0;
        {
            std::lock_guard<std::mutex> lock(g_deferredMtx);
            idx = g_deferreds.size();
        }
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs = std::move(args);
        }
        napi_value promise = fn(fakeEnv, nullptr);
        {
            std::lock_guard<std::mutex> lock(g_valuesMtx);
            g_cbArgs.clear();
        }
        if (!promise) return {false, "null promise"};
        std::shared_ptr<FakeDeferred> def;
        {
            std::lock_guard<std::mutex> lock(g_deferredMtx);
            if (g_deferreds.size() <= idx) return {false, "missing deferred"};
            def = g_deferreds.back();
        }
        for (int i = 0; i < 500; ++i) {
            {
                std::lock_guard<std::mutex> lock(def->mtx);
                if (def->settled) {
                    return {def->resolved, def->payload};
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return {false, "timeout"};
    };

    auto assertDocOpenState = [&](bool expectedOpen) {
        bool isOpen = !expectedOpen;
        QVERIFY(host.invokeSyncOnHostThread([&]() {
            if (auto* f = host.facade()) {
                isOpen = f->state().isOpen;
            }
        }));
        QCOMPARE(isOpen, expectedOpen);
    };

    // 1. Open valid image, then fail on corrupt image -> repaints and closes document.
    const auto openGood1 = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                       {allocValue(FakeNapiValue{goodPath.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY2(openGood1.first, openGood1.second.c_str());
    assertDocOpenState(true);

    const uint64_t repBeforeCorrupt = renderer.repaintRequestCount("janusCanvas");
    const uint64_t cycBeforeCorrupt = renderer.renderCycleCount("janusCanvas");
    const auto openCorrupt = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                         {allocValue(FakeNapiValue{corruptPath.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY(!openCorrupt.first);
    QVERIFY(openCorrupt.second.find("Failed to open image:") != std::string::npos);
    QVERIFY(renderer.repaintRequestCount("janusCanvas") > repBeforeCorrupt);
    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cycBeforeCorrupt; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") > cycBeforeCorrupt);
    assertDocOpenState(false);

    // 2. Open valid image again, then fail on nonexistent file -> repaints and closes document.
    const auto openGood2 = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                       {allocValue(FakeNapiValue{goodPath.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY2(openGood2.first, openGood2.second.c_str());
    assertDocOpenState(true);

    const uint64_t repBeforeMissing = renderer.repaintRequestCount("janusCanvas");
    const uint64_t cycBeforeMissing = renderer.renderCycleCount("janusCanvas");
    const auto openMissing = invokeAsync(&janus::harmony::NapiCoreHost::napiOpenFile,
                                         {allocValue(FakeNapiValue{missingPath.toStdString(), 0, 0, 0.0, false, napi_string})});
    QVERIFY(!openMissing.first);
    QVERIFY(openMissing.second.find("Failed to open image:") != std::string::npos);
    QVERIFY(renderer.repaintRequestCount("janusCanvas") > repBeforeMissing);
    for (int i = 0; i < 200 && renderer.renderCycleCount("janusCanvas") <= cycBeforeMissing; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    QVERIFY(renderer.renderCycleCount("janusCanvas") > cycBeforeMissing);
    assertDocOpenState(false);

    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();
    host.dispose();
}

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(HarmonyNapiHost, HarmonyNapiHostTest)
#include "HarmonyNapiHostTest.moc"
