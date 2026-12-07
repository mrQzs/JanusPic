"""Static contract and Linux ASan runtime tests for HarmonyOS N-API and ArkTS."""

from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
HARMONY_CPP = REPO_ROOT / "harmony" / "entry" / "src" / "main" / "cpp"
HARMONY_ETS = REPO_ROOT / "harmony" / "entry" / "src" / "main" / "ets"
STUBS_DIR = REPO_ROOT / "scripts" / "tests" / "harmony_stubs"


def _find_linux_qt_and_core_build() -> tuple[Path | None, Path | None, str | None]:
    if not sys.platform.startswith("linux"):
        return None, None, None
    compiler = shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        return None, None, None
    build_dir = REPO_ROOT / "build" / "linux-x64-release"
    core_so = build_dir / "bin" / "libjanus-core.so"
    if not core_so.is_file():
        return None, None, None
    qt_root = None
    cache = build_dir / "CMakeCache.txt"
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8", errors="ignore").splitlines():
            if line.startswith("JANUS_QT_ROOT:") and "=" in line:
                cand = Path(line.split("=", 1)[1].strip())
                if (cand / "include" / "QtCore").is_dir():
                    qt_root = cand
                    break
    if qt_root is None:
        cand = Path.home() / "Qt" / "6.10.1" / "gcc_64"
        if (cand / "include" / "QtCore").is_dir():
            qt_root = cand
    return qt_root, build_dir, compiler


def _split_top_level(text: str, sep: str = ",") -> list[str]:
    parts: list[str] = []
    depth_paren = 0
    depth_brace = 0
    depth_bracket = 0
    depth_angle = 0
    quote: str | None = None
    escaped = False
    start = 0
    for idx, ch in enumerate(text):
        if quote is not None:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == quote:
                quote = None
            continue
        if ch in ("'", '"', "`"):
            quote = ch
        elif ch == "(":
            depth_paren += 1
        elif ch == ")":
            depth_paren = max(0, depth_paren - 1)
        elif ch == "{":
            depth_brace += 1
        elif ch == "}":
            depth_brace = max(0, depth_brace - 1)
        elif ch == "[":
            depth_bracket += 1
        elif ch == "]":
            depth_bracket = max(0, depth_bracket - 1)
        elif ch == "<":
            depth_angle += 1
        elif ch == ">":
            if idx > 0 and text[idx - 1] != "=":
                depth_angle = max(0, depth_angle - 1)
        elif ch == sep and depth_paren == 0 and depth_brace == 0 and depth_bracket == 0 and depth_angle == 0:
            parts.append(text[start:idx].strip())
            start = idx + 1
    tail = text[start:].strip()
    if tail:
        parts.append(tail)
    return parts


def _parse_dts_signatures(dts_text: str) -> dict[str, tuple[int, int]]:
    sigs: dict[str, tuple[int, int]] = {}
    decl_re = re.compile(r"export\s+const\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*\(", re.MULTILINE)
    for m in decl_re.finditer(dts_text):
        name = m.group(1)
        pos = m.end()
        depth = 1
        quote: str | None = None
        escaped = False
        end_pos = pos
        while end_pos < len(dts_text) and depth > 0:
            ch = dts_text[end_pos]
            if quote is not None:
                if escaped:
                    escaped = False
                elif ch == "\\":
                    escaped = True
                elif ch == quote:
                    quote = None
            else:
                if ch in ("'", '"', "`"):
                    quote = ch
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
            end_pos += 1
        params_raw = dts_text[pos : end_pos - 1].strip()
        if not params_raw:
            sigs[name] = (0, 0)
            continue
        params = _split_top_level(params_raw)
        max_args = len(params)
        min_args = sum(1 for p in params if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*\?\s*:", p))
        sigs[name] = (min_args, max_args)
    return sigs


def _strip_ts_comments(src: str) -> str:
    out: list[str] = []
    i = 0
    n = len(src)
    quote: str | None = None
    escaped = False
    while i < n:
        ch = src[i]
        if quote is not None:
            out.append(ch)
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == quote:
                quote = None
            i += 1
            continue
        if ch in ("'", '"', "`"):
            quote = ch
            out.append(ch)
            i += 1
        elif ch == "/" and i + 1 < n and src[i + 1] == "/":
            while i < n and src[i] != "\n":
                i += 1
        elif ch == "/" and i + 1 < n and src[i + 1] == "*":
            i += 2
            while i + 1 < n and not (src[i] == "*" and src[i + 1] == "/"):
                if src[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def _find_ets_napi_arity_mismatches(ets_sources: dict[str, str], dts_text: str) -> list[str]:
    sigs = _parse_dts_signatures(dts_text)
    call_re = re.compile(r"\bjanusNapi\.([A-Za-z_][A-Za-z0-9_]*)\s*\(")
    mismatches: list[str] = []
    for rel_path, raw_src in sorted(ets_sources.items()):
        src = _strip_ts_comments(raw_src)
        for m in call_re.finditer(src):
            fn = m.group(1)
            pos = m.end()
            depth = 1
            quote: str | None = None
            escaped = False
            end_pos = pos
            while end_pos < len(src) and depth > 0:
                ch = src[end_pos]
                if quote is not None:
                    if escaped:
                        escaped = False
                    elif ch == "\\":
                        escaped = True
                    elif ch == quote:
                        quote = None
                else:
                    if ch in ("'", '"', "`"):
                        quote = ch
                    elif ch == "(":
                        depth += 1
                    elif ch == ")":
                        depth -= 1
                end_pos += 1
            args_raw = src[pos : end_pos - 1].strip()
            argc = 0 if not args_raw else len(_split_top_level(args_raw))
            if fn not in sigs:
                mismatches.append(f"{rel_path}: undeclared janusNapi.{fn}({argc} args)")
                continue
            min_args, max_args = sigs[fn]
            if not (min_args <= argc <= max_args):
                mismatches.append(
                    f"{rel_path}: janusNapi.{fn} called with {argc} args, expected [{min_args}, {max_args}]"
                )
    return mismatches


class HarmonyNapiAndArkTsContractTests(unittest.TestCase):
    def test_arkts_lifecycle_and_dual_canvas_contracts(self):
        sheet = (HARMONY_ETS / "components" / "PluginParamSheet.ets").read_text(encoding="utf-8")
        self.assertIn("aboutToDisappear()", sheet)
        self.assertIn("revertPreview()", sheet.split("aboutToDisappear", 1)[1])
        self.assertIn("this.disposed", sheet)

        viewer = (HARMONY_ETS / "pages" / "MainViewerPage.ets").read_text(encoding="utf-8")
        self.assertIn("@State private renderBackend: string", viewer)
        self.assertIn("Text(this.renderBackend)", viewer)
        self.assertIn("renderer.backend", viewer)
        build_body = viewer.split("build()", 1)[1]
        self.assertNotIn("JanusNativeBridge.getRenderBackend(", build_body)

        dual = (HARMONY_ETS / "pages" / "DualPage.ets").read_text(encoding="utf-8")
        self.assertIn("id: 'dualLeftCanvas'", dual)
        self.assertIn("id: 'dualRightCanvas'", dual)
        self.assertIn("leftOffset", dual)
        self.assertIn("rightOffset", dual)
        self.assertIn("aboutToAppear()", dual)

    def test_napi_cpp_lifetime_promise_and_ubo_contracts(self):
        core_host = (HARMONY_CPP / "NapiCoreHost.cpp").read_text(encoding="utf-8")
        self.assertIn("m_activeInvokes", core_host)
        self.assertIn("PendingPromiseGuard", core_host)
        self.assertIn("bool NapiCoreHost::postToHostThread", core_host)

        plugin_bridge = (HARMONY_CPP / "NapiPluginBridge.cpp").read_text(encoding="utf-8")
        apply_section = plugin_bridge.split("NapiPluginBridge::napiApplyTool", 1)[1].split(
            "NapiPluginBridge::napiExtractPalette", 1
        )[0]
        self.assertIn("NapiCoreHost::dispatchAsyncToHost", apply_section)
        self.assertNotIn("postToHostThread", apply_section)

        renderer = (HARMONY_CPP / "NapiCanvasRenderer.cpp").read_text(encoding="utf-8")
        self.assertIn("ubo.logical[0] = (logicalW * 0.5f) * ubo.mvp[0]", renderer)
        self.assertIn("fetchVisibleFrameForSurface", renderer)
        self.assertIn("renderer.backend", renderer)

    def test_linux_asan_real_napi_apply_tool_and_core_host_lifetime(self):
        qt_root, build_dir, compiler = _find_linux_qt_and_core_build()
        if qt_root is None or build_dir is None or compiler is None:
            self.skipTest("Linux g++/clang++, Qt6, or build/linux-x64-release not present")

        probe_cpp = r"""
#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"
#include "NapiPluginBridge.h"
#include "AutoEnhanceEngine.h"
#include "ColorAdjustEngine.h"
#include "FilterPresets.h"
#include "FrameEngine.h"
#include "GeometryEngine.h"
#include "LensCorrection.h"
#include "Lut3D.h"
#include "MattingEngine.h"
#include "MattingModelEngine.h"
#include "MosaicEngine.h"
#include "PaletteEngine.h"
#include "QrCodeEngine.h"
#include "RedEyeEngine.h"
#include "WatermarkEngine.h"
#ifdef JANUS_HAS_GPL_PLUGINS
#include "ResizeEngine.h"
#endif

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace janus::harmony {
void NapiAiBridge::reset() {}
void NapiAiBridge::shutdown() {}
}

namespace auto_enhance { QImage enhance(const QImage& i, Strategy) { return i; } }
namespace color_adjust { QImage apply(const QImage& i, const Params&) { return i; } }
namespace filters {
QStringList builtinPresetNames() { return {QStringLiteral("None")}; }
QString presetStorageKey(const QString& s) { return s; }
QString presetNameFromStorage(const QString& s) { return s; }
QString buildPresetCube(const QString&) { return {}; }
bool Lut3D::loadFromCubeText(const QString&) { return false; }
QImage Lut3D::apply(const QImage& i, double) const { return i; }
QImage applyGrainVignette(const QImage& i, int, int) { return i; }
}
namespace frame { QImage apply(const QImage& i, const Spec&) { return i; } }
namespace geometry {
QImage flipHorizontal(const QImage& i) { return i; }
QImage flipVertical(const QImage& i) { return i; }
QImage rotateQuarter(const QImage& i, int) { return i; }
QImage rotateArbitrary(const QImage& i, double, bool) { return i; }
QImage crop(const QImage& i, const QRect&) { return i; }
}
namespace lens {
QImage correct(const QImage& i, const Profile&, const Settings&, const std::atomic_bool*) { return i; }
}
namespace matting {
QColor estimateBoundaryColor(const QImage&, const std::atomic_bool*) { return Qt::white; }
QImage apply(const QImage& i, const Options&, const std::atomic_bool*) { return i; }
namespace model {
Result apply(const QImage& i, Mode, const Options&, const std::atomic_bool*) { return {i, {}, false}; }
}
}
namespace mosaic { QImage applyRegionSpec(const QImage& i, const RegionSpec&) { return i; } }
namespace palette { QVector<Swatch> extract(const QImage&, int) { return {}; } }
namespace janus::qrcode { DecodeResult QrCodeEngine::decode(const QImage&) { return {}; } }
namespace redeye { QImage correct(const QImage& i, const QPoint&, int, double) { return i; } }
namespace watermark {
QImage applyTextWatermark(const QImage& i, const TextStyle&, const Placement&) { return i; }
QImage applyImageWatermark(const QImage& i, const QImage&, const Placement&) { return i; }
}

namespace {
struct Val { std::string s; int64_t i64 = 0; napi_valuetype t = napi_undefined; };
struct Def { bool settled = false; bool rejected = false; bool resolved = false; std::string msg; };
struct Tsfn { napi_env env; napi_threadsafe_function_call_js cb; std::atomic<int> refs{1}; };
std::atomic<int> g_tsfnAlive{0};
std::mutex g_mtx;
std::vector<std::unique_ptr<Def>> g_defs;
std::vector<std::unique_ptr<Val>> g_vals;
Def* g_lastDef = nullptr;
std::vector<napi_value> g_cbArgs;
napi_value mkVal(Val v) {
    auto p = std::make_unique<Val>(std::move(v));
    auto* r = reinterpret_cast<napi_value>(p.get());
    std::lock_guard<std::mutex> lk(g_mtx);
    g_vals.push_back(std::move(p));
    return r;
}
}

extern "C" {
napi_status napi_create_promise(napi_env, napi_deferred* d, napi_value* p) {
    auto df = std::make_unique<Def>();
    auto* raw = df.get();
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_lastDef = raw;
        g_defs.push_back(std::move(df));
    }
    *d = reinterpret_cast<napi_deferred>(raw);
    *p = mkVal({"promise", 0, napi_object});
    return napi_ok;
}
napi_status napi_resolve_deferred(napi_env, napi_deferred d, napi_value v) {
    auto* df = reinterpret_cast<Def*>(d);
    auto* vl = reinterpret_cast<Val*>(v);
    std::lock_guard<std::mutex> lk(g_mtx);
    df->settled = true; df->resolved = true; df->msg = vl ? vl->s : "";
    return napi_ok;
}
napi_status napi_reject_deferred(napi_env, napi_deferred d, napi_value v) {
    auto* df = reinterpret_cast<Def*>(d);
    auto* vl = reinterpret_cast<Val*>(v);
    std::lock_guard<std::mutex> lk(g_mtx);
    df->settled = true; df->rejected = true; df->msg = vl ? vl->s : "";
    return napi_ok;
}
napi_status napi_create_string_utf8(napi_env, const char* s, size_t l, napi_value* r) {
    std::string out = s ? (l == NAPI_AUTO_LENGTH ? std::string(s) : std::string(s, l)) : "";
    *r = mkVal({std::move(out), 0, napi_string});
    return napi_ok;
}
napi_status napi_get_value_string_utf8(napi_env, napi_value v, char* buf, size_t bs, size_t* res) {
    auto* vl = reinterpret_cast<Val*>(v);
    const std::string& s = vl ? vl->s : std::string{};
    if (!buf) { *res = s.size(); return napi_ok; }
    size_t n = std::min(s.size(), bs ? bs - 1 : 0);
    if (n) std::memcpy(buf, s.data(), n);
    if (bs) buf[n] = '\0';
    *res = n;
    return napi_ok;
}
napi_status napi_create_error(napi_env, napi_value, napi_value m, napi_value* r) {
    auto* vl = reinterpret_cast<Val*>(m);
    *r = mkVal({vl ? vl->s : "", 0, napi_object});
    return napi_ok;
}
napi_status napi_get_boolean(napi_env, bool, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_undefined(napi_env, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_cb_info(napi_env, napi_callback_info, size_t* argc, napi_value* argv, napi_value*, void**) {
    std::lock_guard<std::mutex> lk(g_mtx);
    size_t n = std::min(*argc, g_cbArgs.size());
    for (size_t i = 0; i < n; ++i) argv[i] = g_cbArgs[i];
    *argc = n;
    return napi_ok;
}
napi_status napi_get_value_int32(napi_env, napi_value v, int32_t* r) { *r = static_cast<int32_t>(reinterpret_cast<Val*>(v)->i64); return napi_ok; }
napi_status napi_get_value_int64(napi_env, napi_value v, int64_t* r) { *r = reinterpret_cast<Val*>(v)->i64; return napi_ok; }
napi_status napi_get_value_double(napi_env, napi_value, double* r) { *r = 1.0; return napi_ok; }
napi_status napi_get_value_bool(napi_env, napi_value, bool* r) { *r = true; return napi_ok; }
napi_status napi_typeof(napi_env, napi_value, napi_valuetype* r) { *r = napi_undefined; return napi_ok; }
napi_status napi_create_int32(napi_env, int32_t v, napi_value* r) { *r = mkVal({{}, v, napi_number}); return napi_ok; }
napi_status napi_create_int64(napi_env, int64_t v, napi_value* r) { *r = mkVal({{}, v, napi_number}); return napi_ok; }
napi_status napi_call_function(napi_env, napi_value, napi_value, size_t, const napi_value*, napi_value*) { return napi_ok; }
napi_status napi_create_threadsafe_function(napi_env e, napi_value, napi_value, napi_value, size_t, size_t,
                                          void*, napi_finalize, void*, napi_threadsafe_function_call_js cb,
                                          napi_threadsafe_function* out) {
    ++g_tsfnAlive;
    *out = reinterpret_cast<napi_threadsafe_function>(new Tsfn{e, cb, 1});
    return napi_ok;
}
napi_status napi_call_threadsafe_function(napi_threadsafe_function f, void* data, napi_threadsafe_function_call_mode) {
    auto* t = reinterpret_cast<Tsfn*>(f);
    if (t && t->cb) t->cb(t->env, nullptr, nullptr, data);
    return napi_ok;
}
napi_status napi_release_threadsafe_function(napi_threadsafe_function f, napi_threadsafe_function_release_mode) {
    auto* t = reinterpret_cast<Tsfn*>(f);
    if (t && t->refs.fetch_sub(1) == 1) { --g_tsfnAlive; delete t; }
    return napi_ok;
}
napi_status napi_define_properties(napi_env, napi_value, size_t, const napi_property_descriptor*) { return napi_ok; }
napi_status napi_get_named_property(napi_env, napi_value, const char*, napi_value*) { return napi_generic_failure; }
napi_status napi_unwrap(napi_env, napi_value, void**) { return napi_generic_failure; }
void napi_module_register(napi_module*) {}
}

int main() {
    auto& host = janus::harmony::NapiCoreHost::instance();
    napi_env env = reinterpret_cast<napi_env>(uintptr_t(1));
    napi_value a0 = mkVal({"color-adjust", 0, napi_string});
    napi_value a1 = mkVal({"{}", 0, napi_string});
    napi_value a2 = mkVal({{}, -1, napi_number});
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_cbArgs = {a0, a1, a2};
    }

    // GAP-03 before init()
    janus::harmony::NapiPluginBridge::napiApplyTool(env, nullptr);
    assert(g_lastDef->settled && g_lastDef->rejected);
    assert(g_lastDef->msg.find("not initialized") != std::string::npos);
    assert(g_tsfnAlive.load() == 0);

    // GAP-02 ASan stress across init/dispose
    for (int i = 0; i < 6; ++i) {
        assert(host.init("/tmp", "/tmp"));
        std::atomic<bool> stop{false};
        std::vector<std::thread> ths;
        for (int t = 0; t < 4; ++t) {
            ths.emplace_back([&]() {
                while (!stop.load()) {
                    host.invokeSyncOnHostThread([]() {});
                    host.postToHostThread([]() {});
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        host.dispose();
        stop.store(true);
        for (auto& th : ths) th.join();
    }

    // GAP-03 after dispose()
    janus::harmony::NapiPluginBridge::napiApplyTool(env, nullptr);
    assert(g_lastDef->settled && g_lastDef->rejected);
    assert(g_lastDef->msg.find("not initialized") != std::string::npos);
    assert(g_tsfnAlive.load() == 0);

    // GAP-07 buildResidencyUbo (matched aspect + letterboxed aspect)
    janus::harmony::ResidencyTransformUbo ubo{};
    janus::harmony::ViewportTransform vp{};
    janus::harmony::buildResidencyUbo(ubo, 640, 480, 640, 480, vp);
    assert(std::abs(ubo.logical[0] * 1.0f + ubo.logical[12] - 640.0f) < 1e-2f);
    assert(std::abs(ubo.logical[0] * -1.0f + ubo.logical[12] - 0.0f) < 1e-2f);
    janus::harmony::ResidencyTransformUbo uboFit{};
    janus::harmony::buildResidencyUbo(uboFit, 640, 480, 64, 64, vp);
    assert(std::abs(uboFit.logical[0] * -1.0f + uboFit.logical[12] - 80.0f) < 1e-2f);
    assert(std::abs(uboFit.logical[0] * 1.0f + uboFit.logical[12] - 560.0f) < 1e-2f);
    std::printf("ASAN_NAPI_PROBE_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="janus-harmony-asan-") as td:
            tdir = Path(td)
            probe_src = tdir / "probe.cpp"
            probe_exe = tdir / "probe"
            probe_src.write_text(probe_cpp, encoding="utf-8")

            plugin_incs = [
                f"-I{REPO_ROOT / 'plugins' / p / 'src'}"
                for p in (
                    "auto-enhance", "color-adjust", "filters", "frame", "geometry",
                    "lens-correction", "matting", "mosaic", "palette", "qrcode", "redeye", "watermark"
                )
            ]
            cmd = [
                compiler,
                "-std=c++20",
                "-O1",
                "-g",
                "-fPIC",
                "-DQT_CORE_LIB",
                "-DQT_GUI_LIB",
                "-DQT_NO_DEBUG",
                "-fsanitize=address",
                "-fno-omit-frame-pointer",
                f"-I{STUBS_DIR}",
                f"-I{HARMONY_CPP}",
                f"-I{REPO_ROOT / 'core' / 'include'}",
                f"-I{REPO_ROOT / 'plugin-sdk' / 'include'}",
                f"-I{REPO_ROOT / 'base' / 'include'}",
                f"-I{REPO_ROOT / 'libs' / 'ai' / 'include'}",
                f"-I{build_dir / 'core' / 'include'}",
                f"-I{build_dir / 'plugin-sdk' / 'include'}",
                f"-I{build_dir / 'base' / 'include'}",
                f"-I{qt_root / 'include'}",
                f"-I{qt_root / 'include' / 'QtCore'}",
                f"-I{qt_root / 'include' / 'QtGui'}",
                *plugin_incs,
                str(probe_src),
                str(HARMONY_CPP / "NapiCoreHost.cpp"),
                str(HARMONY_CPP / "NapiPluginBridge.cpp"),
                str(HARMONY_CPP / "NapiCanvasRenderer.cpp"),
                f"-L{build_dir / 'bin'}",
                f"-L{qt_root / 'lib'}",
                "-ljanus-core",
                "-ljanus-plugin-sdk",
                "-ljanus-base",
                "-lQt6Core",
                "-lQt6Gui",
                "-pthread",
                f"-Wl,-rpath,{build_dir / 'bin'}:{qt_root / 'lib'}",
                "-o",
                str(probe_exe),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=120)
            self.assertEqual(comp.returncode, 0, comp.stdout + comp.stderr)

            env = os.environ.copy()
            env["QT_QPA_PLATFORM"] = "offscreen"
            env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
            env["ASAN_OPTIONS"] = "detect_leaks=0"
            run = subprocess.run([str(probe_exe)], env=env, capture_output=True, text=True, check=False, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ASAN_NAPI_PROBE_OK", run.stdout)

    def test_linux_asan_dual_canvas_rtl_and_pending_transform(self):
        qt_root, build_dir, compiler = _find_linux_qt_and_core_build()
        if qt_root is None or build_dir is None or compiler is None:
            self.skipTest("Linux g++/clang++, Qt6, or build/linux-x64-release not present")

        ext_win_h = r"""#pragma once
#include <cstdint>
struct OH_NativeWindow;
struct OHNativeWindowBuffer;
typedef struct { int32_t stride; void* virAddr; } BufferHandle;
typedef struct { void* rects; int32_t rectNumber; } Region;
#define SET_BUFFER_GEOMETRY 1
#define SET_FORMAT 2
#define SET_USAGE 3
#define NATIVEBUFFER_PIXEL_FMT_RGBA_8888 12
#define NATIVEBUFFER_USAGE_CPU_READ (1ULL << 0)
#define NATIVEBUFFER_USAGE_CPU_WRITE (1ULL << 1)
#define NATIVEBUFFER_USAGE_MEM_DMA (1ULL << 3)
int32_t OH_NativeWindow_NativeWindowHandleOpt(OH_NativeWindow*, int, ...);
int32_t OH_NativeWindow_NativeWindowRequestBuffer(OH_NativeWindow*, OHNativeWindowBuffer**, int*);
BufferHandle* OH_NativeWindow_GetBufferHandleFromNative(OHNativeWindowBuffer*);
int32_t OH_NativeWindow_NativeWindowAbortBuffer(OH_NativeWindow*, OHNativeWindowBuffer*);
int32_t OH_NativeWindow_NativeWindowFlushBuffer(OH_NativeWindow*, OHNativeWindowBuffer*, int, Region);
"""

        probe_cpp = r"""
#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"
#include "NapiPluginBridge.h"
#include "AutoEnhanceEngine.h"
#include "ColorAdjustEngine.h"
#include "FilterPresets.h"
#include "FrameEngine.h"
#include "GeometryEngine.h"
#include "LensCorrection.h"
#include "Lut3D.h"
#include "MattingEngine.h"
#include "MattingModelEngine.h"
#include "MosaicEngine.h"
#include "PaletteEngine.h"
#include "QrCodeEngine.h"
#include "RedEyeEngine.h"
#include "WatermarkEngine.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace janus::harmony {
void NapiAiBridge::reset() {}
void NapiAiBridge::shutdown() {}
}
namespace auto_enhance { QImage enhance(const QImage& i, Strategy) { return i; } }
namespace color_adjust { QImage apply(const QImage& i, const Params&) { return i; } }
namespace filters {
QStringList builtinPresetNames() { return {QStringLiteral("None")}; }
QString presetStorageKey(const QString& s) { return s; }
QString presetNameFromStorage(const QString& s) { return s; }
QString buildPresetCube(const QString&) { return {}; }
bool Lut3D::loadFromCubeText(const QString&) { return false; }
QImage Lut3D::apply(const QImage& i, double) const { return i; }
QImage applyGrainVignette(const QImage& i, int, int) { return i; }
}
namespace frame { QImage apply(const QImage& i, const Spec&) { return i; } }
namespace geometry {
QImage flipHorizontal(const QImage& i) { return i; }
QImage flipVertical(const QImage& i) { return i; }
QImage rotateQuarter(const QImage& i, int) { return i; }
QImage rotateArbitrary(const QImage& i, double, bool) { return i; }
QImage crop(const QImage& i, const QRect&) { return i; }
}
namespace lens { QImage correct(const QImage& i, const Profile&, const Settings&, const std::atomic_bool*) { return i; } }
namespace matting {
QColor estimateBoundaryColor(const QImage&, const std::atomic_bool*) { return Qt::white; }
QImage apply(const QImage& i, const Options&, const std::atomic_bool*) { return i; }
namespace model { Result apply(const QImage& i, Mode, const Options&, const std::atomic_bool*) { return {i, {}, false}; } }
}
namespace mosaic { QImage applyRegionSpec(const QImage& i, const RegionSpec&) { return i; } }
namespace palette { QVector<Swatch> extract(const QImage&, int) { return {}; } }
namespace janus::qrcode { DecodeResult QrCodeEngine::decode(const QImage&) { return {}; } }
namespace redeye { QImage correct(const QImage& i, const QPoint&, int, double) { return i; } }
namespace watermark {
QImage applyTextWatermark(const QImage& i, const TextStyle&, const Placement&) { return i; }
QImage applyImageWatermark(const QImage& i, const QImage&, const Placement&) { return i; }
}

namespace {
struct Val { std::string s; int64_t i64 = 0; double f64 = 0.0; bool b = false; napi_valuetype t = napi_undefined; };
std::mutex g_mtx;
std::vector<std::unique_ptr<Val>> g_vals;
std::vector<napi_value> g_cbArgs;
napi_value mkVal(Val v) {
    auto p = std::make_unique<Val>(std::move(v));
    auto* r = reinterpret_cast<napi_value>(p.get());
    std::lock_guard<std::mutex> lk(g_mtx);
    g_vals.push_back(std::move(p));
    return r;
}
struct FakeWindow {
    std::mutex mtx;
    int32_t width = 64;
    int32_t height = 64;
    std::vector<uint8_t> pixels;
    BufferHandle handle{};
    std::atomic<int> flushCount{0};
};
}

extern "C" {
napi_status napi_create_promise(napi_env, napi_deferred*, napi_value* p) { *p = mkVal({}); return napi_ok; }
napi_status napi_resolve_deferred(napi_env, napi_deferred, napi_value) { return napi_ok; }
napi_status napi_reject_deferred(napi_env, napi_deferred, napi_value) { return napi_ok; }
napi_status napi_create_string_utf8(napi_env, const char* s, size_t l, napi_value* r) {
    std::string out = s ? (l == NAPI_AUTO_LENGTH ? std::string(s) : std::string(s, l)) : "";
    *r = mkVal({std::move(out), 0, 0.0, false, napi_string});
    return napi_ok;
}
napi_status napi_get_value_string_utf8(napi_env, napi_value v, char* buf, size_t bs, size_t* res) {
    auto* vl = reinterpret_cast<Val*>(v);
    const std::string& s = vl ? vl->s : std::string{};
    if (!buf) { *res = s.size(); return napi_ok; }
    size_t n = std::min(s.size(), bs ? bs - 1 : 0);
    if (n) std::memcpy(buf, s.data(), n);
    if (bs) buf[n] = '\0';
    *res = n;
    return napi_ok;
}
napi_status napi_create_error(napi_env, napi_value, napi_value, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_boolean(napi_env, bool, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_undefined(napi_env, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_cb_info(napi_env, napi_callback_info, size_t* argc, napi_value* argv, napi_value*, void**) {
    std::lock_guard<std::mutex> lk(g_mtx);
    size_t n = std::min(*argc, g_cbArgs.size());
    for (size_t i = 0; i < n; ++i) argv[i] = g_cbArgs[i];
    *argc = n;
    return napi_ok;
}
napi_status napi_get_value_int32(napi_env, napi_value v, int32_t* r) {
    auto* vl = reinterpret_cast<Val*>(v);
    if (!vl || vl->t != napi_number) return napi_invalid_arg;
    *r = static_cast<int32_t>(vl->i64);
    return napi_ok;
}
napi_status napi_get_value_int64(napi_env, napi_value v, int64_t* r) { *r = reinterpret_cast<Val*>(v)->i64; return napi_ok; }
napi_status napi_get_value_double(napi_env, napi_value v, double* r) { *r = reinterpret_cast<Val*>(v)->f64; return napi_ok; }
napi_status napi_get_value_bool(napi_env, napi_value v, bool* r) { *r = reinterpret_cast<Val*>(v)->b; return napi_ok; }
napi_status napi_typeof(napi_env, napi_value, napi_valuetype* r) { *r = napi_undefined; return napi_ok; }
napi_status napi_create_int32(napi_env, int32_t v, napi_value* r) { *r = mkVal({{}, v, 0.0, false, napi_number}); return napi_ok; }
napi_status napi_create_int64(napi_env, int64_t v, napi_value* r) { *r = mkVal({{}, v, 0.0, false, napi_number}); return napi_ok; }
napi_status napi_call_function(napi_env, napi_value, napi_value, size_t, const napi_value*, napi_value*) { return napi_ok; }
napi_status napi_create_threadsafe_function(napi_env, napi_value, napi_value, napi_value, size_t, size_t,
                                          void*, napi_finalize, void*, napi_threadsafe_function_call_js,
                                          napi_threadsafe_function* out) { *out = nullptr; return napi_ok; }
napi_status napi_call_threadsafe_function(napi_threadsafe_function, void*, napi_threadsafe_function_call_mode) { return napi_ok; }
napi_status napi_release_threadsafe_function(napi_threadsafe_function, napi_threadsafe_function_release_mode) { return napi_ok; }
napi_status napi_define_properties(napi_env, napi_value, size_t, const napi_property_descriptor*) { return napi_ok; }
napi_status napi_get_named_property(napi_env, napi_value, const char*, napi_value*) { return napi_generic_failure; }
napi_status napi_unwrap(napi_env, napi_value, void**) { return napi_generic_failure; }
void napi_module_register(napi_module*) {}
}

int32_t OH_NativeWindow_NativeWindowHandleOpt(OH_NativeWindow*, int, ...) { return 0; }
int32_t OH_NativeWindow_NativeWindowRequestBuffer(OH_NativeWindow* win, OHNativeWindowBuffer** buf, int* fence) {
    auto* fw = reinterpret_cast<FakeWindow*>(win);
    if (!fw) return -1;
    std::lock_guard<std::mutex> lk(fw->mtx);
    fw->pixels.assign(static_cast<size_t>(fw->width) * fw->height * 4, 0);
    fw->handle.stride = fw->width * 4;
    fw->handle.virAddr = fw->pixels.data();
    *buf = reinterpret_cast<OHNativeWindowBuffer*>(&fw->handle);
    if (fence) *fence = -1;
    return 0;
}
BufferHandle* OH_NativeWindow_GetBufferHandleFromNative(OHNativeWindowBuffer* buf) {
    return reinterpret_cast<BufferHandle*>(buf);
}
int32_t OH_NativeWindow_NativeWindowAbortBuffer(OH_NativeWindow*, OHNativeWindowBuffer*) { return 0; }
int32_t OH_NativeWindow_NativeWindowFlushBuffer(OH_NativeWindow* win, OHNativeWindowBuffer*, int, Region) {
    auto* fw = reinterpret_cast<FakeWindow*>(win);
    if (!fw) return -1;
    fw->flushCount.fetch_add(1);
    return 0;
}

static bool writeTwoPageTiff(const char* path) {
    constexpr uint32_t w = 16, h = 16, pix = w * h * 4, ifd = 2 + 12 * 12 + 4;
    std::vector<uint8_t> d;
    auto u16 = [&](uint16_t v) { d.push_back(v & 0xFF); d.push_back((v >> 8) & 0xFF); };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back((v >> (8 * i)) & 0xFF); };
    auto ent = [&](uint16_t t, uint16_t ty, uint32_t c, uint32_t v) { u16(t); u16(ty); u32(c); u32(v); };
    d.push_back('I'); d.push_back('I'); u16(42); u32(8);
    auto page = [&](uint32_t off, uint32_t next, uint8_t r, uint8_t g, uint8_t b) {
        uint32_t bps = off + ifd, px = bps + 8;
        u16(12);
        ent(256, 4, 1, w); ent(257, 4, 1, h); ent(258, 3, 4, bps); ent(259, 3, 1, 1);
        ent(262, 3, 1, 2); ent(273, 4, 1, px); ent(274, 3, 1, 1); ent(277, 3, 1, 4);
        ent(278, 4, 1, h); ent(279, 4, 1, pix); ent(284, 3, 1, 1); ent(338, 3, 1, 2);
        u32(next);
        u16(8); u16(8); u16(8); u16(8);
        for (uint32_t i = 0; i < w * h; ++i) { d.push_back(r); d.push_back(g); d.push_back(b); d.push_back(255); }
    };
    uint32_t span = ifd + 8 + pix;
    page(8, 8 + span, 255, 0, 0);
    page(8 + span, 0, 0, 0, 255);
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    std::fclose(f);
    return ok;
}

int main(int argc, char** argv) {
    assert(argc >= 2);
    assert(writeTwoPageTiff(argv[1]));

    auto& host = janus::harmony::NapiCoreHost::instance();
    assert(host.init("/tmp", "/tmp"));
    bool openOk = false;
    host.invokeSyncOnHostThread([&]() {
        auto* f = host.facade();
        openOk = f && f->openImage(argv[1]);
        if (openOk) {
            assert(f->state().pageCount == 2);
            janus::harmony::ViewportTransform rtlLeft;
            rtlLeft.hasExplicitPageOffset = true;
            rtlLeft.pageOffset = 1;
            auto lf = janus::harmony::fetchVisibleFrameForSurface(f, "dualLeftCanvas", 64, 64, rtlLeft);
            assert(!lf.tiles.empty() && lf.tiles[0].pixels.bytes[0] == 0 && lf.tiles[0].pixels.bytes[2] == 255);

            janus::harmony::ViewportTransform rtlRight;
            rtlRight.hasExplicitPageOffset = true;
            rtlRight.pageOffset = 0;
            auto rf = janus::harmony::fetchVisibleFrameForSurface(f, "dualRightCanvas", 64, 64, rtlRight);
            assert(!rf.tiles.empty() && rf.tiles[0].pixels.bytes[0] == 255 && rf.tiles[0].pixels.bytes[2] == 0);
        }
    });
    assert(openOk);

    // GAP-12b: N-API viewportUpdateTransform with pageOffset = -1 BEFORE onSurfaceCreated renders blank stage (22,22,22)
    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.setPreferredBackend(janus::harmony::RenderBackendKind::CpuBuffer);
    napi_env env = reinterpret_cast<napi_env>(uintptr_t(1));
    napi_value a0 = mkVal({{}, 0, 1.0, false, napi_number});
    napi_value a1 = mkVal({{}, 0, 0.0, false, napi_number});
    napi_value a2 = mkVal({{}, 0, 0.0, false, napi_number});
    napi_value a3 = mkVal({{}, 0, 1.0, false, napi_number});
    napi_value a4 = mkVal({{}, 0, 0.0, true, napi_boolean});
    napi_value a5 = mkVal({"dualRightCanvas", 0, 0.0, false, napi_string});
    napi_value a6 = mkVal({{}, -1, 0.0, false, napi_number});
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_cbArgs = {a0, a1, a2, a3, a4, a5, a6};
    }
    janus::harmony::NapiCanvasRenderer::napiViewportUpdateTransform(env, nullptr);
    FakeWindow fw;
    renderer.onSurfaceCreated("dualRightCanvas", reinterpret_cast<OH_NativeWindow*>(&fw), 64, 64);
    for (int i = 0; i < 200 && fw.flushCount.load() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() >= 1);
    {
        std::lock_guard<std::mutex> lk(fw.mtx);
        size_t c = (32 * 64 + 32) * 4;
        assert(fw.pixels[c + 0] == 22 && fw.pixels[c + 1] == 22 && fw.pixels[c + 2] == 22 && fw.pixels[c + 3] == 255);
    }
    renderer.onSurfaceDestroyed("dualRightCanvas");
    renderer.clearPendingViewports();
    host.dispose();
    std::printf("ASAN_DUAL_RTL_PENDING_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="janus-harmony-dual-asan-") as td:
            tdir = Path(td)
            nw_dir = tdir / "native_window"
            nw_dir.mkdir(parents=True, exist_ok=True)
            (nw_dir / "external_window.h").write_text(ext_win_h, encoding="utf-8")
            probe_src = tdir / "probe_dual.cpp"
            probe_exe = tdir / "probe_dual"
            tif_path = tdir / "two_page.tif"
            probe_src.write_text(probe_cpp, encoding="utf-8")

            plugin_incs = [
                f"-I{REPO_ROOT / 'plugins' / p / 'src'}"
                for p in (
                    "auto-enhance", "color-adjust", "filters", "frame", "geometry",
                    "lens-correction", "matting", "mosaic", "palette", "qrcode", "redeye", "watermark"
                )
            ]
            cmd = [
                compiler,
                "-std=c++20",
                "-O1",
                "-g",
                "-fPIC",
                "-DQT_CORE_LIB",
                "-DQT_GUI_LIB",
                "-DQT_NO_DEBUG",
                "-fsanitize=address",
                "-fno-omit-frame-pointer",
                f"-I{tdir}",
                f"-I{STUBS_DIR}",
                f"-I{HARMONY_CPP}",
                f"-I{REPO_ROOT / 'core' / 'include'}",
                f"-I{REPO_ROOT / 'plugin-sdk' / 'include'}",
                f"-I{REPO_ROOT / 'base' / 'include'}",
                f"-I{REPO_ROOT / 'libs' / 'ai' / 'include'}",
                f"-I{build_dir / 'core' / 'include'}",
                f"-I{build_dir / 'plugin-sdk' / 'include'}",
                f"-I{build_dir / 'base' / 'include'}",
                f"-I{qt_root / 'include'}",
                f"-I{qt_root / 'include' / 'QtCore'}",
                f"-I{qt_root / 'include' / 'QtGui'}",
                *plugin_incs,
                str(probe_src),
                str(HARMONY_CPP / "NapiCoreHost.cpp"),
                str(HARMONY_CPP / "NapiPluginBridge.cpp"),
                str(HARMONY_CPP / "NapiCanvasRenderer.cpp"),
                f"-L{build_dir / 'bin'}",
                f"-L{qt_root / 'lib'}",
                "-ljanus-core",
                "-ljanus-plugin-sdk",
                "-ljanus-base",
                "-lQt6Core",
                "-lQt6Gui",
                "-pthread",
                f"-Wl,-rpath,{build_dir / 'bin'}:{qt_root / 'lib'}",
                "-o",
                str(probe_exe),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=120)
            self.assertEqual(comp.returncode, 0, comp.stdout + comp.stderr)

            env = os.environ.copy()
            env["QT_QPA_PLATFORM"] = "offscreen"
            env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
            env["ASAN_OPTIONS"] = "detect_leaks=0"
            run = subprocess.run(
                [str(probe_exe), str(tif_path)],
                env=env, capture_output=True, text=True, check=False, timeout=60,
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ASAN_DUAL_RTL_PENDING_OK", run.stdout)

    def test_ets_napi_call_arity_matches_dts_contract(self):
        dts_path = HARMONY_CPP / "types" / "libjanus_napi" / "index.d.ts"
        dts_text = dts_path.read_text(encoding="utf-8")
        sigs = _parse_dts_signatures(dts_text)
        self.assertIn("viewportUpdateTransform", sigs)
        self.assertEqual(sigs["viewportUpdateTransform"], (5, 7))

        napi_mod_text = (HARMONY_CPP / "JanusNapiModule.cpp").read_text(encoding="utf-8")
        exported_names = set(re.findall(r'makeMethod\(\s*"([A-Za-z_][A-Za-z0-9_]*)"', napi_mod_text))
        self.assertEqual(set(sigs.keys()), exported_names)

        ets_sources = {
            p.relative_to(REPO_ROOT).as_posix(): p.read_text(encoding="utf-8")
            for p in sorted(HARMONY_ETS.rglob("*.ets"))
        }
        self.assertGreater(len(ets_sources), 0)
        mismatches = _find_ets_napi_arity_mismatches(ets_sources, dts_text)
        self.assertEqual(mismatches, [], f"N-API arity mismatches found: {mismatches}")

        # Negative test: mismatched arity (7 args against a 6-param declaration, missing required arg, undeclared fn)
        stale_dts = dts_text.replace(",\n  pageOffset?: number", "")
        stale_mismatches = _find_ets_napi_arity_mismatches(ets_sources, stale_dts)
        self.assertTrue(
            any("viewportUpdateTransform called with 7 args, expected [5, 6]" in m for m in stale_mismatches),
            f"Expected stale 6-param viewportUpdateTransform mismatch, got: {stale_mismatches}",
        )
        missing_arg_mismatches = _find_ets_napi_arity_mismatches(
            {"Bad.ets": "janusNapi.viewportUpdateTransform(1.0, 0, 0);\njanusNapi.noSuchFn(1);"},
            dts_text,
        )
        self.assertEqual(len(missing_arg_mismatches), 2)

        dual_ets = (HARMONY_ETS / "pages" / "DualPage.ets").read_text(encoding="utf-8")
        self.assertIn("JanusNativeBridge.setCurrentPage", dual_ets)
        viewer_ets = (HARMONY_ETS / "pages" / "MainViewerPage.ets").read_text(encoding="utf-8")
        on_page_show = viewer_ets.split("onPageShow()", 1)[1].split("build()", 1)[0]
        self.assertIn("JanusNativeBridge.requestRender('janusCanvas')", on_page_show)

    def test_linux_asan_napi_navigation_set_page_and_repaint(self):
        qt_root, build_dir, compiler = _find_linux_qt_and_core_build()
        if qt_root is None or build_dir is None or compiler is None:
            self.skipTest("Linux g++/clang++, Qt6, or build/linux-x64-release not present")

        ext_win_h = r"""#pragma once
#include <cstdint>
struct OH_NativeWindow;
struct OHNativeWindowBuffer;
typedef struct { int32_t stride; void* virAddr; } BufferHandle;
typedef struct { void* rects; int32_t rectNumber; } Region;
#define SET_BUFFER_GEOMETRY 1
#define SET_FORMAT 2
#define SET_USAGE 3
#define NATIVEBUFFER_PIXEL_FMT_RGBA_8888 12
#define NATIVEBUFFER_USAGE_CPU_READ (1ULL << 0)
#define NATIVEBUFFER_USAGE_CPU_WRITE (1ULL << 1)
#define NATIVEBUFFER_USAGE_MEM_DMA (1ULL << 3)
int32_t OH_NativeWindow_NativeWindowHandleOpt(OH_NativeWindow*, int, ...);
int32_t OH_NativeWindow_NativeWindowRequestBuffer(OH_NativeWindow*, OHNativeWindowBuffer**, int*);
BufferHandle* OH_NativeWindow_GetBufferHandleFromNative(OHNativeWindowBuffer*);
int32_t OH_NativeWindow_NativeWindowAbortBuffer(OH_NativeWindow*, OHNativeWindowBuffer*);
int32_t OH_NativeWindow_NativeWindowFlushBuffer(OH_NativeWindow*, OHNativeWindowBuffer*, int, Region);
"""

        probe_cpp = r"""
#include "NapiAiBridge.h"
#include "NapiCanvasRenderer.h"
#include "NapiCoreHost.h"
#include "NapiPluginBridge.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "AutoEnhanceEngine.h"
#include "ColorAdjustEngine.h"
#include "FilterPresets.h"
#include "FrameEngine.h"
#include "GeometryEngine.h"
#include "LensCorrection.h"
#include "Lut3D.h"
#include "MattingEngine.h"
#include "MattingModelEngine.h"
#include "MosaicEngine.h"
#include "PaletteEngine.h"
#include "QrCodeEngine.h"
#include "RedEyeEngine.h"
#include "WatermarkEngine.h"

#include <QColor>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace janus::harmony {
void NapiAiBridge::reset() {}
void NapiAiBridge::shutdown() {}
}
namespace auto_enhance { QImage enhance(const QImage& i, Strategy) { return i; } }
namespace color_adjust { QImage apply(const QImage& i, const Params&) { return i; } }
namespace filters {
QStringList builtinPresetNames() { return {QStringLiteral("None")}; }
QString presetStorageKey(const QString& s) { return s; }
QString presetNameFromStorage(const QString& s) { return s; }
QString buildPresetCube(const QString&) { return {}; }
bool Lut3D::loadFromCubeText(const QString&) { return false; }
QImage Lut3D::apply(const QImage& i, double) const { return i; }
QImage applyGrainVignette(const QImage& i, int, int) { return i; }
}
namespace frame { QImage apply(const QImage& i, const Spec&) { return i; } }
namespace geometry {
QImage flipHorizontal(const QImage& i) { return i; }
QImage flipVertical(const QImage& i) { return i; }
QImage rotateQuarter(const QImage& i, int) { return i; }
QImage rotateArbitrary(const QImage& i, double, bool) { return i; }
QImage crop(const QImage& i, const QRect&) { return i; }
}
namespace lens { QImage correct(const QImage& i, const Profile&, const Settings&, const std::atomic_bool*) { return i; } }
namespace matting {
QColor estimateBoundaryColor(const QImage&, const std::atomic_bool*) { return Qt::white; }
QImage apply(const QImage& i, const Options&, const std::atomic_bool*) { return i; }
namespace model { Result apply(const QImage& i, Mode, const Options&, const std::atomic_bool*) { return {i, {}, false}; } }
}
namespace mosaic { QImage applyRegionSpec(const QImage& i, const RegionSpec&) { return i; } }
namespace palette { QVector<Swatch> extract(const QImage&, int) { return {}; } }
namespace janus::qrcode { DecodeResult QrCodeEngine::decode(const QImage&) { return {}; } }
namespace redeye { QImage correct(const QImage& i, const QPoint&, int, double) { return i; } }
namespace watermark {
QImage applyTextWatermark(const QImage& i, const TextStyle&, const Placement&) { return i; }
QImage applyImageWatermark(const QImage& i, const QImage&, const Placement&) { return i; }
}

namespace {
struct Val { std::string s; int32_t i32 = 0; int64_t i64 = 0; double f64 = 0.0; bool b = false; napi_valuetype t = napi_undefined; };
struct Def { std::mutex mtx; bool settled = false; bool resolved = false; bool rejected = false; std::string msg; };
struct Tsfn { napi_env env; napi_threadsafe_function_call_js cb; std::atomic<int> refs{1}; };
std::mutex g_mtx;
std::vector<std::shared_ptr<Def>> g_defs;
std::vector<std::unique_ptr<Val>> g_vals;
std::vector<napi_value> g_cbArgs;
napi_value mkVal(Val v) {
    auto p = std::make_unique<Val>(std::move(v));
    auto* r = reinterpret_cast<napi_value>(p.get());
    std::lock_guard<std::mutex> lk(g_mtx);
    g_vals.push_back(std::move(p));
    return r;
}
struct FakeWindow {
    std::mutex mtx;
    int32_t width = 64;
    int32_t height = 64;
    std::vector<uint8_t> pixels;
    BufferHandle handle{};
    std::atomic<int> flushCount{0};
};
}

extern "C" {
napi_status napi_create_promise(napi_env, napi_deferred* d, napi_value* p) {
    auto df = std::make_shared<Def>();
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_defs.push_back(df);
    }
    *d = reinterpret_cast<napi_deferred>(df.get());
    *p = mkVal({"promise", 0, 0, 0.0, false, napi_object});
    return napi_ok;
}
napi_status napi_resolve_deferred(napi_env, napi_deferred d, napi_value v) {
    auto* df = reinterpret_cast<Def*>(d);
    auto* vl = reinterpret_cast<Val*>(v);
    std::lock_guard<std::mutex> lk(df->mtx);
    df->settled = true; df->resolved = true; df->msg = vl ? vl->s : "";
    return napi_ok;
}
napi_status napi_reject_deferred(napi_env, napi_deferred d, napi_value v) {
    auto* df = reinterpret_cast<Def*>(d);
    auto* vl = reinterpret_cast<Val*>(v);
    std::lock_guard<std::mutex> lk(df->mtx);
    df->settled = true; df->rejected = true; df->msg = vl ? vl->s : "";
    return napi_ok;
}
napi_status napi_create_string_utf8(napi_env, const char* s, size_t l, napi_value* r) {
    std::string out = s ? (l == NAPI_AUTO_LENGTH ? std::string(s) : std::string(s, l)) : "";
    *r = mkVal({std::move(out), 0, 0, 0.0, false, napi_string});
    return napi_ok;
}
napi_status napi_get_value_string_utf8(napi_env, napi_value v, char* buf, size_t bs, size_t* res) {
    auto* vl = reinterpret_cast<Val*>(v);
    const std::string& s = vl ? vl->s : std::string{};
    if (!buf) { *res = s.size(); return napi_ok; }
    size_t n = std::min(s.size(), bs ? bs - 1 : 0);
    if (n) std::memcpy(buf, s.data(), n);
    if (bs) buf[n] = '\0';
    *res = n;
    return napi_ok;
}
napi_status napi_create_error(napi_env, napi_value, napi_value m, napi_value* r) {
    auto* vl = reinterpret_cast<Val*>(m);
    *r = mkVal({vl ? vl->s : "", 0, 0, 0.0, false, napi_object});
    return napi_ok;
}
napi_status napi_get_boolean(napi_env, bool b, napi_value* r) { *r = mkVal({{}, 0, 0, 0.0, b, napi_boolean}); return napi_ok; }
napi_status napi_get_undefined(napi_env, napi_value* r) { *r = mkVal({}); return napi_ok; }
napi_status napi_get_cb_info(napi_env, napi_callback_info, size_t* argc, napi_value* argv, napi_value*, void**) {
    std::lock_guard<std::mutex> lk(g_mtx);
    size_t n = std::min(*argc, g_cbArgs.size());
    for (size_t i = 0; i < n; ++i) argv[i] = g_cbArgs[i];
    *argc = n;
    return napi_ok;
}
napi_status napi_get_value_int32(napi_env, napi_value v, int32_t* r) {
    auto* vl = reinterpret_cast<Val*>(v);
    if (!vl || vl->t != napi_number) return napi_invalid_arg;
    *r = vl->i32;
    return napi_ok;
}
napi_status napi_get_value_int64(napi_env, napi_value v, int64_t* r) { *r = reinterpret_cast<Val*>(v)->i64; return napi_ok; }
napi_status napi_get_value_double(napi_env, napi_value v, double* r) { *r = reinterpret_cast<Val*>(v)->f64; return napi_ok; }
napi_status napi_get_value_bool(napi_env, napi_value v, bool* r) { *r = reinterpret_cast<Val*>(v)->b; return napi_ok; }
napi_status napi_typeof(napi_env, napi_value, napi_valuetype* r) { *r = napi_undefined; return napi_ok; }
napi_status napi_create_int32(napi_env, int32_t v, napi_value* r) { *r = mkVal({{}, v, v, 0.0, false, napi_number}); return napi_ok; }
napi_status napi_create_int64(napi_env, int64_t v, napi_value* r) { *r = mkVal({{}, static_cast<int32_t>(v), v, 0.0, false, napi_number}); return napi_ok; }
napi_status napi_call_function(napi_env, napi_value, napi_value, size_t, const napi_value*, napi_value*) { return napi_ok; }
napi_status napi_create_threadsafe_function(napi_env e, napi_value, napi_value, napi_value, size_t, size_t,
                                          void*, napi_finalize, void*, napi_threadsafe_function_call_js cb,
                                          napi_threadsafe_function* out) {
    *out = reinterpret_cast<napi_threadsafe_function>(new Tsfn{e, cb, 1});
    return napi_ok;
}
napi_status napi_call_threadsafe_function(napi_threadsafe_function f, void* data, napi_threadsafe_function_call_mode) {
    auto* t = reinterpret_cast<Tsfn*>(f);
    if (t && t->cb) t->cb(t->env, nullptr, nullptr, data);
    return napi_ok;
}
napi_status napi_release_threadsafe_function(napi_threadsafe_function f, napi_threadsafe_function_release_mode) {
    auto* t = reinterpret_cast<Tsfn*>(f);
    if (t && t->refs.fetch_sub(1) == 1) delete t;
    return napi_ok;
}
napi_status napi_define_properties(napi_env, napi_value, size_t, const napi_property_descriptor*) { return napi_ok; }
napi_status napi_get_named_property(napi_env, napi_value, const char*, napi_value*) { return napi_generic_failure; }
napi_status napi_unwrap(napi_env, napi_value, void**) { return napi_generic_failure; }
void napi_module_register(napi_module*) {}
}

int32_t OH_NativeWindow_NativeWindowHandleOpt(OH_NativeWindow*, int, ...) { return 0; }
int32_t OH_NativeWindow_NativeWindowRequestBuffer(OH_NativeWindow* win, OHNativeWindowBuffer** buf, int* fence) {
    auto* fw = reinterpret_cast<FakeWindow*>(win);
    if (!fw) return -1;
    std::lock_guard<std::mutex> lk(fw->mtx);
    fw->pixels.assign(static_cast<size_t>(fw->width) * fw->height * 4, 0);
    fw->handle.stride = fw->width * 4;
    fw->handle.virAddr = fw->pixels.data();
    *buf = reinterpret_cast<OHNativeWindowBuffer*>(&fw->handle);
    if (fence) *fence = -1;
    return 0;
}
BufferHandle* OH_NativeWindow_GetBufferHandleFromNative(OHNativeWindowBuffer* buf) {
    return reinterpret_cast<BufferHandle*>(buf);
}
int32_t OH_NativeWindow_NativeWindowAbortBuffer(OH_NativeWindow*, OHNativeWindowBuffer*) { return 0; }
int32_t OH_NativeWindow_NativeWindowFlushBuffer(OH_NativeWindow* win, OHNativeWindowBuffer*, int, Region) {
    auto* fw = reinterpret_cast<FakeWindow*>(win);
    if (!fw) return -1;
    fw->flushCount.fetch_add(1);
    return 0;
}

static bool writeTwoPageTiff(const char* path) {
    constexpr uint32_t w = 16, h = 16, pix = w * h * 4, ifd = 2 + 12 * 12 + 4;
    std::vector<uint8_t> d;
    auto u16 = [&](uint16_t v) { d.push_back(v & 0xFF); d.push_back((v >> 8) & 0xFF); };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back((v >> (8 * i)) & 0xFF); };
    auto ent = [&](uint16_t t, uint16_t ty, uint32_t c, uint32_t v) { u16(t); u16(ty); u32(c); u32(v); };
    d.push_back('I'); d.push_back('I'); u16(42); u32(8);
    auto page = [&](uint32_t off, uint32_t next, uint8_t r, uint8_t g, uint8_t b) {
        uint32_t bps = off + ifd, px = bps + 8;
        u16(12);
        ent(256, 4, 1, w); ent(257, 4, 1, h); ent(258, 3, 4, bps); ent(259, 3, 1, 1);
        ent(262, 3, 1, 2); ent(273, 4, 1, px); ent(274, 3, 1, 1); ent(277, 3, 1, 4);
        ent(278, 4, 1, h); ent(279, 4, 1, pix); ent(284, 3, 1, 1); ent(338, 3, 1, 2);
        u32(next);
        u16(8); u16(8); u16(8); u16(8);
        for (uint32_t i = 0; i < w * h; ++i) { d.push_back(r); d.push_back(g); d.push_back(b); d.push_back(255); }
    };
    uint32_t span = ifd + 8 + pix;
    page(8, 8 + span, 255, 0, 0);
    page(8 + span, 0, 0, 0, 255);
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    bool ok = std::fwrite(d.data(), 1, d.size(), f) == d.size();
    std::fclose(f);
    return ok;
}

int main(int argc, char** argv) {
    assert(argc >= 4);
    const char* pathA = argv[1];
    const char* pathB = argv[2];
    const char* tiffPath = argv[3];

    {
        QImage imgA(16, 16, QImage::Format_RGBA8888);
        imgA.fill(QColor(255, 0, 0, 255));
        assert(imgA.save(QString::fromUtf8(pathA), "PNG"));

        QImage imgB(32, 32, QImage::Format_RGBA8888);
        imgB.fill(QColor(0, 255, 0, 255));
        assert(imgB.save(QString::fromUtf8(pathB), "PNG"));

        assert(writeTwoPageTiff(tiffPath));
    }

    auto& renderer = janus::harmony::NapiCanvasRenderer::instance();
    renderer.setPreferredBackend(janus::harmony::RenderBackendKind::CpuBuffer);
    FakeWindow fw;
    renderer.onSurfaceCreated("janusCanvas", reinterpret_cast<OH_NativeWindow*>(&fw), 64, 64);

    auto& host = janus::harmony::NapiCoreHost::instance();
    assert(host.init("/tmp", "/tmp"));

    for (int i = 0; i < 200 && fw.flushCount.load() < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() >= 1);

    napi_env env = reinterpret_cast<napi_env>(uintptr_t(1));
    auto invokeAsync = [&](auto fn, std::vector<napi_value> args) -> std::string {
        size_t idx = 0;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            idx = g_defs.size();
            g_cbArgs = std::move(args);
        }
        fn(env, nullptr);
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            g_cbArgs.clear();
        }
        std::shared_ptr<Def> def;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            assert(g_defs.size() > idx);
            def = g_defs.back();
        }
        for (int i = 0; i < 500; ++i) {
            {
                std::lock_guard<std::mutex> lk(def->mtx);
                if (def->settled) {
                    assert(def->resolved);
                    return def->msg;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        assert(false && "async promise timeout");
        return {};
    };

    const int flushes0 = fw.flushCount.load();
    const std::string resA = invokeAsync(
        &janus::harmony::NapiCoreHost::napiOpenFile,
        {mkVal({pathA, 0, 0, 0.0, false, napi_string})});
    const QJsonObject objA = QJsonDocument::fromJson(QByteArray::fromStdString(resA)).object();
    assert(objA.value("width").toInt() == 16 && objA.value("height").toInt() == 16);
    for (int i = 0; i < 200 && fw.flushCount.load() <= flushes0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() > flushes0);
    {
        std::lock_guard<std::mutex> lk(fw.mtx);
        size_t c = (32 * 64 + 32) * 4;
        assert(fw.pixels[c + 0] == 255 && fw.pixels[c + 1] == 0 && fw.pixels[c + 2] == 0);
    }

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
        if (!navReady) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(navReady);

    const int flushes1 = fw.flushCount.load();
    const std::string resB = invokeAsync(&janus::harmony::NapiCoreHost::napiNavigateNext, {});
    const QJsonObject objB = QJsonDocument::fromJson(QByteArray::fromStdString(resB)).object();
    assert(objB.value("width").toInt() == 32 && objB.value("height").toInt() == 32);
    assert(objB.value("path").toString().endsWith("b.png"));
    for (int i = 0; i < 200 && fw.flushCount.load() <= flushes1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() > flushes1);
    {
        std::lock_guard<std::mutex> lk(fw.mtx);
        size_t c = (32 * 64 + 32) * 4;
        assert(fw.pixels[c + 0] == 0 && fw.pixels[c + 1] == 255 && fw.pixels[c + 2] == 0);
    }

    const int flushes2 = fw.flushCount.load();
    const std::string resPrev = invokeAsync(&janus::harmony::NapiCoreHost::napiNavigatePrevious, {});
    const QJsonObject objPrev = QJsonDocument::fromJson(QByteArray::fromStdString(resPrev)).object();
    assert(objPrev.value("width").toInt() == 16 && objPrev.value("height").toInt() == 16);
    assert(objPrev.value("path").toString().endsWith("a.png"));
    for (int i = 0; i < 200 && fw.flushCount.load() <= flushes2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() > flushes2);
    {
        std::lock_guard<std::mutex> lk(fw.mtx);
        size_t c = (32 * 64 + 32) * 4;
        assert(fw.pixels[c + 0] == 255 && fw.pixels[c + 1] == 0 && fw.pixels[c + 2] == 0);
    }

    const std::string resTiff0 = invokeAsync(
        &janus::harmony::NapiCoreHost::napiOpenFile,
        {mkVal({tiffPath, 0, 0, 0.0, false, napi_string})});
    const QJsonObject objTiff0 = QJsonDocument::fromJson(QByteArray::fromStdString(resTiff0)).object();
    assert(objTiff0.value("pageCount").toInt() == 2 && objTiff0.value("currentPage").toInt() == 0);

    const int flushes3 = fw.flushCount.load();
    const std::string resTiff1 = invokeAsync(
        &janus::harmony::NapiCoreHost::napiSetCurrentPage,
        {mkVal({{}, 1, 1, 0.0, false, napi_number})});
    const QJsonObject objTiff1 = QJsonDocument::fromJson(QByteArray::fromStdString(resTiff1)).object();
    assert(objTiff1.value("pageCount").toInt() == 2 && objTiff1.value("currentPage").toInt() == 1);
    for (int i = 0; i < 200 && fw.flushCount.load() <= flushes3; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(fw.flushCount.load() > flushes3);
    {
        std::lock_guard<std::mutex> lk(fw.mtx);
        size_t c = (32 * 64 + 32) * 4;
        assert(fw.pixels[c + 0] == 0 && fw.pixels[c + 1] == 0 && fw.pixels[c + 2] == 255);
    }

    renderer.onSurfaceDestroyed("janusCanvas");
    renderer.clearPendingViewports();
    host.dispose();
    std::printf("ASAN_NAV_REPAINT_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="janus-harmony-nav-asan-") as td:
            tdir = Path(td)
            nw_dir = tdir / "native_window"
            nw_dir.mkdir(parents=True, exist_ok=True)
            (nw_dir / "external_window.h").write_text(ext_win_h, encoding="utf-8")
            img_dir = tdir / "imgs"
            img_dir.mkdir(parents=True, exist_ok=True)
            tiff_dir = tdir / "tiff"
            tiff_dir.mkdir(parents=True, exist_ok=True)
            path_a = img_dir / "a.png"
            path_b = img_dir / "b.png"
            tif_path = tiff_dir / "two_page.tif"

            probe_src = tdir / "probe_nav.cpp"
            probe_exe = tdir / "probe_nav"
            probe_src.write_text(probe_cpp, encoding="utf-8")

            plugin_incs = [
                f"-I{REPO_ROOT / 'plugins' / p / 'src'}"
                for p in (
                    "auto-enhance", "color-adjust", "filters", "frame", "geometry",
                    "lens-correction", "matting", "mosaic", "palette", "qrcode", "redeye", "watermark"
                )
            ]
            cmd = [
                compiler,
                "-std=c++20",
                "-O1",
                "-g",
                "-fPIC",
                "-DQT_CORE_LIB",
                "-DQT_GUI_LIB",
                "-DQT_NO_DEBUG",
                "-fsanitize=address",
                "-fno-omit-frame-pointer",
                f"-I{tdir}",
                f"-I{STUBS_DIR}",
                f"-I{HARMONY_CPP}",
                f"-I{REPO_ROOT / 'core' / 'include'}",
                f"-I{REPO_ROOT / 'plugin-sdk' / 'include'}",
                f"-I{REPO_ROOT / 'base' / 'include'}",
                f"-I{REPO_ROOT / 'libs' / 'ai' / 'include'}",
                f"-I{build_dir / 'core' / 'include'}",
                f"-I{build_dir / 'plugin-sdk' / 'include'}",
                f"-I{build_dir / 'base' / 'include'}",
                f"-I{qt_root / 'include'}",
                f"-I{qt_root / 'include' / 'QtCore'}",
                f"-I{qt_root / 'include' / 'QtGui'}",
                *plugin_incs,
                str(probe_src),
                str(HARMONY_CPP / "NapiCoreHost.cpp"),
                str(HARMONY_CPP / "NapiPluginBridge.cpp"),
                str(HARMONY_CPP / "NapiCanvasRenderer.cpp"),
                f"-L{build_dir / 'bin'}",
                f"-L{qt_root / 'lib'}",
                "-ljanus-core",
                "-ljanus-plugin-sdk",
                "-ljanus-base",
                "-lQt6Core",
                "-lQt6Gui",
                "-pthread",
                f"-Wl,-rpath,{build_dir / 'bin'}:{qt_root / 'lib'}",
                "-o",
                str(probe_exe),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=120)
            self.assertEqual(comp.returncode, 0, comp.stdout + comp.stderr)

            env = os.environ.copy()
            env["QT_QPA_PLATFORM"] = "offscreen"
            env["QT_PLUGIN_PATH"] = str(qt_root / "plugins")
            env["ASAN_OPTIONS"] = "detect_leaks=0"
            run = subprocess.run(
                [str(probe_exe), str(path_a), str(path_b), str(tif_path)],
                env=env, capture_output=True, text=True, check=False, timeout=60,
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ASAN_NAV_REPAINT_OK", run.stdout)

    def test_dual_page_spread_stepping_matches_build_spreads_contract(self):
        dual_ets = (HARMONY_ETS / "pages" / "DualPage.ets").read_text(encoding="utf-8")
        next_section = dual_ets.split("Button('Next Spread')", 1)[1].split("Row({ space: 4 })", 1)[0]
        self.assertIn(
            "const step = (this.coverAlone && this.docState.currentPage === 0) ? 1 : 2;",
            next_section,
        )
        self.assertIn(
            "this.docState.pageCount > 1 && this.docState.currentPage + step < this.docState.pageCount",
            next_section,
        )
        self.assertIn("JanusNativeBridge.setCurrentPage(this.docState.currentPage + step)", next_section)
        self.assertIn("JanusNativeBridge.navigateNext()", next_section)
        self.assertNotIn("this.docState.currentPage < this.docState.pageCount - 1", next_section)
        self.assertNotIn("Math.min(", next_section)

        cover_section = dual_ets.split("Toggle Cover Alone Mode", 1)[1].split("Button(this.rtlReading", 1)[0]
        self.assertIn("JanusNativeBridge.setCurrentPage(cur - 1)", cover_section)

        def build_spreads(page_count: int, cover_alone: bool) -> list[tuple[int, int]]:
            out: list[tuple[int, int]] = []
            i = 0
            if cover_alone:
                out.append((0, -1))
                i = 1
            while i < page_count:
                out.append((i, i + 1 if i + 1 < page_count else -1))
                i += 2
            return out

        def visible_spread(cur: int, page_count: int, cover_alone: bool) -> tuple[int, int]:
            second_offset = -1 if (cover_alone and cur == 0) else 1
            second = cur + second_offset if (second_offset >= 0 and cur + second_offset < page_count) else -1
            return (cur, second)

        def step_next(cur: int, page_count: int, cover_alone: bool) -> tuple[str, int]:
            step = 1 if (cover_alone and cur == 0) else 2
            if page_count > 1 and cur + step < page_count:
                return ("page", cur + step)
            return ("navigateNext", cur)

        def step_prev(cur: int, page_count: int, cover_alone: bool) -> tuple[str, int]:
            if page_count > 1 and cur > 0:
                step = 1 if (cover_alone and cur == 1) else 2
                return ("page", max(0, cur - step))
            return ("navigatePrevious", cur)

        for page_count in range(1, 6):
            for cover_alone in (True, False):
                expected = build_spreads(page_count, cover_alone)
                cur = 0
                forward_spreads = [visible_spread(cur, page_count, cover_alone)]
                forward_pages = [cur]
                while True:
                    action, nxt = step_next(cur, page_count, cover_alone)
                    if action == "navigateNext":
                        break
                    cur = nxt
                    forward_pages.append(cur)
                    forward_spreads.append(visible_spread(cur, page_count, cover_alone))
                self.assertEqual(
                    forward_spreads,
                    expected,
                    f"Forward spreads mismatch for pageCount={page_count}, coverAlone={cover_alone}",
                )

                backward_spreads = [visible_spread(cur, page_count, cover_alone)]
                while True:
                    action, prv = step_prev(cur, page_count, cover_alone)
                    if action == "navigatePrevious":
                        break
                    cur = prv
                    backward_spreads.append(visible_spread(cur, page_count, cover_alone))
                self.assertEqual(
                    backward_spreads,
                    list(reversed(expected)),
                    f"Backward spreads mismatch for pageCount={page_count}, coverAlone={cover_alone}",
                )

                for cur_page in forward_pages:
                    toggled = not cover_alone
                    needs_snap = page_count > 1 and (
                        (toggled and cur_page >= 2 and cur_page % 2 == 0)
                        or (not toggled and cur_page > 0 and cur_page % 2 == 1)
                    )
                    snapped = cur_page - 1 if needs_snap else cur_page
                    target_spreads = build_spreads(page_count, toggled)
                    matching = [s for s in target_spreads if cur_page in s]
                    self.assertEqual(len(matching), 1)
                    self.assertEqual(snapped, matching[0][0])

        # Negative invariant check: the old (cur < page_count - 1) gate creates a phantom spread on 3p/coverAlone and 2p/noCoverAlone.
        def buggy_next(cur: int, page_count: int, cover_alone: bool) -> tuple[str, int]:
            if page_count > 1 and cur < page_count - 1:
                step = 1 if (cover_alone and cur == 0) else 2
                return ("page", min(page_count - 1, cur + step))
            return ("navigateNext", cur)

        self.assertEqual(buggy_next(1, 3, True), ("page", 2))
        self.assertEqual(step_next(1, 3, True), ("navigateNext", 1))
        self.assertEqual(buggy_next(0, 2, False), ("page", 1))
        self.assertEqual(step_next(0, 2, False), ("navigateNext", 0))


if __name__ == "__main__":
    unittest.main()
