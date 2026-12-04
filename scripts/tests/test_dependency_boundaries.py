"""Dependency guard regressions. Fixtures configure CMake without Qt or a compiler."""

import copy
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


REPOSITORY = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("boundaries", REPOSITORY / "scripts/check-dependencies.py")
BOUNDARIES = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BOUNDARIES)
POLICY = json.loads((REPOSITORY / "cmake/dependency-boundaries.json").read_text(encoding="utf-8"))


class Fixture(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="janus-boundaries-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.policy = copy.deepcopy(POLICY)
        self.policy["exceptions"] = []

    def write(self, path, content=""):
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content, encoding="utf-8")
        return target

    def check(self):
        return BOUNDARIES.BoundaryChecker(self.root, self.policy).check()


class ProductionPolicyTests(unittest.TestCase):
    def test_production_needs_no_private_boundary_exceptions(self):
        self.assertEqual([], POLICY["exceptions"])

    def test_production_layers_enforce_ui_kit_split(self):
        layers = POLICY["layers"]
        self.assertEqual({"root": "ui-kit", "headers": "janus/uikit", "allows": ["base", "sdk", "core"]},
                         layers["ui-kit"])
        self.assertEqual(["base", "sdk", "core", "ui-kit"], layers["ui"]["allows"])
        self.assertEqual(["base", "sdk", "core", "ui-kit", "imgkernel", "ai"],
                         layers["plugins"]["allows"])
        self.assertNotIn("ui", layers["plugins"]["allows"])
        self.assertNotIn("ui-kit", layers["core"]["allows"])
        self.assertEqual(["base", "sdk", "core", "ui"], layers["app"]["allows"])


class IncludeTests(Fixture):
    def test_allowed_layer_and_generated_export_header(self):
        self.write("core/src/Good.cpp", '#include "janus/plugin/IPlugin.h"\n')
        self.write("core/include/janus/core/Good.h", '#include "janus/core/janus_core_export.h"\n')
        self.assertEqual([], self.check())

    def test_upward_dependency_even_in_inactive_branch(self):
        self.write("base/src/Bad.cpp", '#if 0\n#include <janus/ui/MainWindow.h>\n#endif\n')
        self.assertIn("base/src/Bad.cpp:2: forbidden include", "\n".join(self.check()))

    def test_relative_and_bare_private_includes(self):
        self.write("ui/src/Private.h")
        for header in ("../../ui/src/Private.h", "Private.h"):
            with self.subTest(header=header):
                self.write("app/src/Bad.cpp", f'#include "{header}"\n')
                self.assertIn("forbidden include", "\n".join(self.check()))

    def test_sibling_plugin_is_not_its_own_layer(self):
        self.write("plugins/one/src/Bad.cpp", '#include "../../two/src/Private.h"\n')
        self.write("plugins/two/src/Private.h")
        self.assertIn("forbidden include", "\n".join(self.check()))

    def test_public_header_does_not_expose_own_private_header(self):
        self.write("core/src/Private.h")
        self.write("core/include/janus/core/Public.h", '#include "../../../src/Private.h"\n')
        self.assertIn("public header exposes private", "\n".join(self.check()))

    def test_comment_raw_string_and_url_do_not_create_edges(self):
        self.write("base/src/Good.cpp", '''// #include <janus/ui/MainWindow.h>
/*
#include <janus/ui/MainWindow.h>
*/
auto sample = R"code(
#include <janus/ui/MainWindow.h>
)code";
auto url = "https://example.invalid/*";
''')
        self.assertEqual([], self.check())

    def test_shell_must_not_include_qt(self):
        self.write("shell/thumbnail-provider/Bad.cpp", '#include <QImage>\n')
        self.assertIn("Shell must not include Qt", "\n".join(self.check()))

    def test_tests_may_compile_private_implementation(self):
        self.write("ui/src/Private.h")
        self.write("tests/unit/Test.cpp", '#include "../../ui/src/Private.h"\n')
        self.assertEqual([], self.check())

    def test_exception_is_exact_and_stale_entries_fail(self):
        self.write("ui/src/Private.h")
        self.write("app/src/Good.cpp", '#include "../../ui/src/Private.h"\n')
        self.policy["exceptions"] = [{"kind": "include", "consumer": "app/src/Good.cpp",
                                      "path": "ui/src/Private.h", "reason": "Test migration"}]
        self.assertEqual([], self.check())
        self.write("app/src/Bad.cpp", '#include "../../ui/src/Private.h"\n')
        self.assertEqual(1, len(self.check()))
        self.write("app/src/Good.cpp")
        self.assertIn("stale include exception", "\n".join(self.check()))

    def test_ui_kit_allows_core_and_forbids_ui(self):
        self.write("ui-kit/src/Good.cpp", '#include "janus/core/EditorSession.h"\n')
        self.write("ui-kit/include/janus/uikit/Good.h", '#include "janus/uikit/janus_uikit_export.h"\n')
        self.assertEqual([], self.check())
        self.write("ui-kit/src/Bad.cpp", '#include "janus/ui/MainWindow.h"\n')
        self.assertIn("ui-kit/src/Bad.cpp:1: forbidden include", "\n".join(self.check()))

    def test_core_cannot_include_ui_kit(self):
        self.write("core/src/Bad.cpp", '#include "janus/uikit/ThemeTokens.h"\n')
        self.assertIn("core/src/Bad.cpp:1: forbidden include", "\n".join(self.check()))

    def test_plugins_may_include_ui_kit_but_not_ui(self):
        self.write("plugins/one/src/Good.cpp", '#include "janus/uikit/EditToolKit.h"\n')
        self.assertEqual([], self.check())
        self.write("plugins/one/src/Bad.cpp", '#include "janus/ui/MainWindow.h"\n')
        self.assertIn("plugins/one/src/Bad.cpp:1: forbidden include", "\n".join(self.check()))

    def test_ui_may_include_ui_kit(self):
        self.write("ui/src/Good.cpp", '#include "janus/uikit/ThemeStyleSheet.h"\n')
        self.assertEqual([], self.check())


class CMakeTests(Fixture):
    def configure(self, edits):
        # Interface libraries let this exercise the real target properties on
        # Linux and Windows without installing Qt, Visual Studio or a compiler.
        modules = {"base": "baseLib", "core": "coreLib", "ui-kit": "uiKitLib", "ui": "uiLib",
                   "plugins/one": "one", "plugins/two": "two", "tests": "testLib",
                   "plugins/screenshot": "screenshot", "shell/thumbnail-provider": "shellLib"}
        root_commands = ["cmake_minimum_required(VERSION 3.28)", "project(Boundaries LANGUAGES NONE)"]
        for directory, target in modules.items():
            self.write(directory + "/CMakeLists.txt",
                       f"add_library({target} INTERFACE)\nadd_library(janus::{target} ALIAS {target})\n")
            root_commands.append(f"add_subdirectory({directory})")
        self.write("ui/src/Private.h")
        self.write("ui/src/ScreenshotCapture.cpp")
        root_commands += [edits, 'include(cmake/JanusDependencyBoundaries.cmake)',
                          'cmake_language(DEFER CALL janus_check_dependency_boundaries)']
        self.write("CMakeLists.txt", "\n".join(root_commands))
        self.write("cmake/dependency-boundaries.json", json.dumps(self.policy))
        shutil.copyfile(REPOSITORY / "cmake/JanusDependencyBoundaries.cmake",
                        self.root / "cmake/JanusDependencyBoundaries.cmake")
        result = subprocess.run(["cmake", "-G", "Ninja", "-S", str(self.root), "-B", str(self.root / "build")],
                                capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
        return result.returncode, result.stdout + result.stderr

    def assert_rejected(self, edits, message):
        code, output = self.configure(edits)
        self.assertNotEqual(0, code, output)
        self.assertIn(message, output)

    def test_allowed_target_graph(self):
        code, output = self.configure('target_link_libraries(coreLib INTERFACE janus::baseLib)')
        self.assertEqual(0, code, output)

    def test_alias_and_nested_generator_expression_cannot_hide_upward_link(self):
        self.assert_rejected('target_link_libraries(baseLib INTERFACE "$<$<NOT:$<CONFIG:Debug>>:janus::uiLib>")',
                             "forbidden link")

    def test_deferred_link_changes_are_checked(self):
        self.assert_rejected('cmake_language(DEFER CALL target_link_libraries baseLib INTERFACE janus::uiLib)',
                             "forbidden link")

    def test_sibling_plugin_link(self):
        self.assert_rejected('target_link_libraries(one INTERFACE janus::two)', "forbidden link")

    def test_production_cannot_link_tests(self):
        self.assert_rejected('target_link_libraries(coreLib INTERFACE testLib)', "forbidden link")

    def test_private_include_directory(self):
        self.assert_rejected('target_include_directories(one INTERFACE "$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ui/src>")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_public_include_directory_still_obeys_layer_direction(self):
        self.assert_rejected('target_include_directories(baseLib INTERFACE "${CMAKE_SOURCE_DIR}/ui/include")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_repository_wide_include_directory(self):
        self.assert_rejected('target_include_directories(one INTERFACE "${CMAKE_SOURCE_DIR}")',
                             "repository-wide include directory")

    def test_cannot_publish_own_private_directory(self):
        self.assert_rejected('target_include_directories(coreLib INTERFACE "${CMAKE_SOURCE_DIR}/core/src")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_cross_module_source_even_in_generator_expression(self):
        self.assert_rejected('set_property(TARGET one APPEND PROPERTY SOURCES "$<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/ui/src/Private.h>")',
                             "forbidden SOURCES")

    def test_interface_sources_are_also_checked(self):
        self.assert_rejected('target_sources(one INTERFACE "${CMAKE_SOURCE_DIR}/ui/src/Private.h")',
                             "forbidden INTERFACE_SOURCES")

    def test_if_expression_cannot_hide_private_paths(self):
        self.assert_rejected('target_include_directories(one INTERFACE "$<IF:$<CONFIG:Debug>,${CMAKE_SOURCE_DIR}/ui/src,${CMAKE_SOURCE_DIR}/plugins/one/src>")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_constant_expression_cannot_hide_private_paths(self):
        self.assert_rejected('target_include_directories(one INTERFACE "$<1:${CMAKE_SOURCE_DIR}/ui/src>")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_exact_source_exception(self):
        self.policy["exceptions"] = [{
            "kind": "source", "consumer": "screenshot",
            "path": "ui/src/ScreenshotCapture.cpp", "property": "SOURCES",
            "reason": "Isolated fixture for an exact private-source exception",
        }]
        code, output = self.configure('set_property(TARGET screenshot APPEND PROPERTY SOURCES "${CMAKE_SOURCE_DIR}/ui/src/ScreenshotCapture.cpp")')
        self.assertEqual(0, code, output)

    def test_private_exception_does_not_allow_public_export(self):
        self.policy["exceptions"] = [{
            "kind": "include_directory", "consumer": "screenshot",
            "path": "ui/src", "property": "INCLUDE_DIRECTORIES",
            "reason": "Isolated fixture must not permit INTERFACE export",
        }]
        self.assert_rejected('target_include_directories(screenshot INTERFACE "${CMAKE_SOURCE_DIR}/ui/src")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")

    def test_tests_can_share_private_sources(self):
        code, output = self.configure('set_property(TARGET testLib APPEND PROPERTY SOURCES "${CMAKE_SOURCE_DIR}/ui/src/Private.h")')
        self.assertEqual(0, code, output)

    def test_shell_does_not_link_qt(self):
        self.assert_rejected('add_library(Qt6::Gui INTERFACE IMPORTED)\ntarget_link_libraries(shellLib INTERFACE Qt6::Gui)',
                             "Shell must not link Qt")

    def test_shell_does_not_link_qt_via_alias(self):
        self.assert_rejected('add_library(Qt6::Gui INTERFACE IMPORTED)\nadd_library(guiAlias ALIAS Qt6::Gui)\ntarget_link_libraries(shellLib INTERFACE guiAlias)',
                             "Shell must not link Qt")

    def test_ui_kit_allowed_target_graph(self):
        code, output = self.configure('\n'.join([
            'target_link_libraries(uiKitLib INTERFACE janus::coreLib)',
            'target_link_libraries(uiLib INTERFACE janus::uiKitLib)',
            'target_link_libraries(one INTERFACE janus::uiKitLib)',
        ]))
        self.assertEqual(0, code, output)

    def test_plugins_cannot_link_ui(self):
        self.assert_rejected('target_link_libraries(one INTERFACE janus::uiLib)', "forbidden link")

    def test_ui_kit_cannot_link_ui(self):
        self.assert_rejected('target_link_libraries(uiKitLib INTERFACE janus::uiLib)', "forbidden link")

    def test_core_cannot_link_ui_kit(self):
        self.assert_rejected('target_link_libraries(coreLib INTERFACE janus::uiKitLib)', "forbidden link")

    def test_plugins_cannot_include_ui_kit_private_dir(self):
        self.write("ui-kit/src/Private.h")
        self.assert_rejected('target_include_directories(one INTERFACE "${CMAKE_SOURCE_DIR}/ui-kit/src")',
                             "forbidden INTERFACE_INCLUDE_DIRECTORIES")


class BaselineProfileTests(Fixture):
    def run_profile(self, extra):
        script = self.write("profile.cmake", '\n'.join([
            'cmake_minimum_required(VERSION 3.28)',
            'set(JANUS_ENABLE_THIRDPARTY OFF CACHE BOOL "" FORCE)',
            extra,
            f'include("{(REPOSITORY / "cmake/JanusThirdParty.cmake").as_posix()}")',
            'foreach(feature TIFF LIBRAW LIBHEIF LIBARCHIVE LIBJXL LIBEXIF BREAKPAD JPEGTRAN ZLIB)',
            '  if(JANUS_HAS_${feature})',
            '    message(FATAL_ERROR "Optional dependency unexpectedly enabled: ${feature}")',
            '  endif()',
            'endforeach()',
        ]))
        return subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True,
                              encoding="utf-8", errors="replace", timeout=30)

    def test_baseline_needs_no_sdk_directory_and_clears_cached_features(self):
        result = self.run_profile('set(JANUS_3RDPARTY_DIR "missing-sdk-directory")\n'
                                  'set(JANUS_HAS_LIBARCHIVE ON CACHE BOOL "" FORCE)')
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_required_archive_must_not_silently_downgrade(self):
        result = self.run_profile('set(JANUS_REQUIRE_ARCHIVE ON)')
        self.assertNotEqual(0, result.returncode)
        self.assertIn("JANUS_REQUIRE_ARCHIVE needs", result.stderr)


if __name__ == "__main__":
    unittest.main()


class PlatformPortabilityTests(Fixture):
    def test_non_platform_file_cannot_include_platform_private_header(self):
        self.write("core/src/platform/win/WicRuntime.h", "#pragma once\n")
        self.write("core/src/CoreContext.cpp", '#include "platform/win/WicRuntime.h"\n')
        errors = "\n".join(self.check())
        self.assertIn("core/src/CoreContext.cpp:1: non-platform or cross-OS file must not include platform-private header", errors)

        self.write("base/src/platform/win/WinHelper.h", "#pragma once\n")
        self.write("base/include/janus/base/Public.h", '#include "../../../src/platform/win/WinHelper.h"\n')
        errors = "\n".join(self.check())
        self.assertIn("base/include/janus/base/Public.h:1: public header exposes private", errors)
        self.assertIn("base/include/janus/base/Public.h:1: non-platform or cross-OS file must not include platform-private header", errors)

    def test_cross_os_platform_backend_cannot_include_other_os_header(self):
        self.write("core/src/platform/win/WicRuntime.h", "#pragma once\n")
        self.write("core/src/platform/win/WicImageSource.cpp", '#include "WicRuntime.h"\n')
        self.assertEqual([], self.check())

        self.write("core/src/platform/linux/LinuxImpl.cpp", '#include "../win/WicRuntime.h"\n')
        errors = "\n".join(self.check())
        self.assertIn("core/src/platform/linux/LinuxImpl.cpp:1: non-platform or cross-OS file must not include platform-private header", errors)

    def test_objective_c_mm_import_is_checked(self):
        self.write("base/include/janus/base/Log.h", "#pragma once\n")
        self.write("core/src/platform/macos/MacColor.mm", '#import <Cocoa/Cocoa.h>\n#import "janus/base/Log.h"\n')
        self.write("core/src/platform/macos/MacHelper.m", '#import "janus/base/Log.h"\n')
        self.assertEqual([], self.check())

        self.write("ui/include/janus/ui/MainWindow.h", "#pragma once\n")
        self.write("core/src/platform/macos/MacBad.mm", '#import "janus/ui/MainWindow.h"\n')
        errors = "\n".join(self.check())
        self.assertIn("core/src/platform/macos/MacBad.mm:1: forbidden include", errors)

    def test_strict_core_portability_rejects_win32_in_non_platform_core_and_base(self):
        self.write("base/src/platform/win/Good.cpp", '#include <windows.h>\n#ifdef _WIN32\n#endif\n')
        self.write("core/src/platform/win/WicGood.cpp", '#include <wincodec.h>\n#ifdef Q_OS_WIN\n#endif\n')
        self.write(
            "core/src/CommentOnly.cpp",
            '// #ifdef Q_OS_WIN\n/* #include <windows.h> */\nauto s = R"(#ifdef _WIN32\n)";\nauto q = "Q_OS_WIN";\n',
        )
        self.write("ui/src/UiWin.cpp", '#include <windows.h>\n#ifdef Q_OS_WIN\n#endif\n')
        strict_checker = BOUNDARIES.BoundaryChecker(self.root, self.policy, strict_core_portability=True)
        self.assertEqual([], strict_checker.check())

        self.write("base/src/Bad.cpp", '#ifdef Q_OS_WIN\n#endif\n')
        self.write("core/include/janus/core/Bad.h", '#include <windows.h>\n')
        self.assertEqual([], self.check())

        strict_errors = "\n".join(
            BOUNDARIES.BoundaryChecker(self.root, self.policy, strict_core_portability=True).check()
        )
        self.assertIn("base/src/Bad.cpp:1: non-platform base file contains forbidden platform dependency (Q_OS_WIN)", strict_errors)
        self.assertIn("core/include/janus/core/Bad.h:1: non-platform core file contains forbidden platform dependency (windows.h)", strict_errors)

