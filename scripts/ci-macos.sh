#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

usage() {
  cat <<'EOF'
Usage: ci-macos.sh [options]

Options:
  --configuration <Release|Debug>  Build configuration when auto-selecting preset (default: Release)
  --preset <name>                  Explicit CMake preset (macos-arm64-release, macos-x64-release, etc.)
  --qt-root <path>                 Qt 6 macOS install root (default: $JANUS_QT_ROOT or ~/Qt/6.10.1/macos)
  --parallel <N>                   Build parallelism (default: hw.ncpu or 4)
  --stage <Configure|Build|Test|UiTest|Package|All>  Pipeline stage (default: All)
  --skip-ui-e2e                Skip the black-box DMG/app UI acceptance in Package
  --require-notarization       Hard notarization gate for the Package stage
  --thirdparty <ON|OFF>            Override JANUS_ENABLE_THIRDPARTY
  --require-archive                Pass -DJANUS_REQUIRE_ARCHIVE=ON
  --enable-jxl-gate                Set JANUS_REQUIRE_JXL=1 during Test
  --require-ort-fixture-tests      Set JANUS_REQUIRE_ORT_FIXTURE_TESTS=1 during Test
  --coverage                       Enable JANUS_ENABLE_COVERAGE=ON and run collect-coverage-llvm.py
  --minimum-coverage <percent>     Minimum coverage percent for --coverage (default: 50.0)
  --output-dir <path>              Package output directory (default: <repo>/dist)
  --test-exclude-regex <regex>     Optional CTest -E exclude regex
  --test-label <label>             Optional CTest -L label filter
  --sign-identity <id>             Optional Developer ID signing identity for Package stage
  --notarize                       Enable notarization during Package stage
  --skip-zip                       Skip .app.zip during Package stage
  -h, --help                       Show this help message
EOF
}

CONFIGURATION="Release"
PRESET=""
QT_ROOT="${JANUS_QT_ROOT:-${QT_ROOT_DIR:-$HOME/Qt/6.10.1/macos}}"
PARALLEL="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
STAGE="All"
THIRDPARTY=""
REQUIRE_ARCHIVE=0
ENABLE_JXL_GATE=0
REQUIRE_ORT_FIXTURES=0
ENABLE_COVERAGE=0
MINIMUM_COVERAGE="50.0"
OUTPUT_DIR="${REPO_ROOT}/dist"
TEST_EXCLUDE_REGEX=""
TEST_LABEL=""
SIGN_IDENTITY="${APPLE_DEVELOPER_ID_APP:-}"
NOTARIZE=0
SKIP_ZIP=0
SKIP_UI_E2E=0
REQUIRE_NOTARIZATION=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --configuration)
      [[ $# -ge 2 ]] || { echo "Error: --configuration requires a value" >&2; exit 2; }
      CONFIGURATION="$2"; shift 2 ;;
    --preset)
      [[ $# -ge 2 ]] || { echo "Error: --preset requires a value" >&2; exit 2; }
      PRESET="$2"; shift 2 ;;
    --qt-root)
      [[ $# -ge 2 ]] || { echo "Error: --qt-root requires a value" >&2; exit 2; }
      QT_ROOT="$2"; shift 2 ;;
    --parallel)
      [[ $# -ge 2 ]] || { echo "Error: --parallel requires a value" >&2; exit 2; }
      PARALLEL="$2"; shift 2 ;;
    --stage)
      [[ $# -ge 2 ]] || { echo "Error: --stage requires a value" >&2; exit 2; }
      STAGE="$2"; shift 2 ;;
    --thirdparty)
      [[ $# -ge 2 ]] || { echo "Error: --thirdparty requires a value" >&2; exit 2; }
      THIRDPARTY="$2"; shift 2 ;;
    --require-archive)
      REQUIRE_ARCHIVE=1; shift ;;
    --enable-jxl-gate)
      ENABLE_JXL_GATE=1; shift ;;
    --require-ort-fixture-tests)
      REQUIRE_ORT_FIXTURES=1; shift ;;
    --coverage)
      ENABLE_COVERAGE=1; shift ;;
    --minimum-coverage)
      [[ $# -ge 2 ]] || { echo "Error: --minimum-coverage requires a value" >&2; exit 2; }
      MINIMUM_COVERAGE="$2"; shift 2 ;;
    --output-dir)
      [[ $# -ge 2 ]] || { echo "Error: --output-dir requires a value" >&2; exit 2; }
      OUTPUT_DIR="$2"; shift 2 ;;
    --test-exclude-regex)
      [[ $# -ge 2 ]] || { echo "Error: --test-exclude-regex requires a value" >&2; exit 2; }
      TEST_EXCLUDE_REGEX="$2"; shift 2 ;;
    --test-label)
      [[ $# -ge 2 ]] || { echo "Error: --test-label requires a value" >&2; exit 2; }
      TEST_LABEL="$2"; shift 2 ;;
    --sign-identity)
      [[ $# -ge 2 ]] || { echo "Error: --sign-identity requires a value" >&2; exit 2; }
      SIGN_IDENTITY="$2"; shift 2 ;;
    --notarize)
      NOTARIZE=1; shift ;;
    --skip-zip)
      SKIP_ZIP=1; shift ;;
    --skip-ui-e2e)
      SKIP_UI_E2E=1; shift ;;
    --require-notarization)
      REQUIRE_NOTARIZATION=1; shift ;;
    -h|--help)
      usage; exit 0 ;;
    *)
      echo "Error: Unknown argument: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

case "${STAGE}" in
  Configure|Build|Test|UiTest|Package|All) ;;
  *) echo "Error: Invalid --stage '${STAGE}' (expected Configure|Build|Test|UiTest|Package|All)" >&2; exit 2 ;;
esac

case "${CONFIGURATION}" in
  Release|Debug) ;;
  *) echo "Error: Invalid --configuration '${CONFIGURATION}' (expected Release|Debug)" >&2; exit 2 ;;
esac

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "Error: ci-macos.sh must be run on macOS (Darwin)." >&2
  exit 1
fi

UNAME_M="$(uname -m)"
if [[ -z "${PRESET}" ]]; then
  CFG_LOWER="$(echo "${CONFIGURATION}" | tr '[:upper:]' '[:lower:]')"
  if [[ "${UNAME_M}" == "arm64" || "${UNAME_M}" == "aarch64" ]]; then
    PRESET="macos-arm64-${CFG_LOWER}"
  elif [[ "${UNAME_M}" == "x86_64" ]]; then
    PRESET="macos-x64-${CFG_LOWER}"
  else
    echo "Error: Unsupported macOS architecture: ${UNAME_M}" >&2
    exit 1
  fi
fi

if [[ "${UNAME_M}" == "arm64" || "${UNAME_M}" == "aarch64" ]]; then
  export PATH="$HOME/homebrew/bin:$HOME/homebrew/opt/libarchive/bin:$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin:$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
  export CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/homebrew:$HOME/homebrew/opt/libarchive:$HOME/janus-deps}"
  export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:-$HOME/homebrew/lib/pkgconfig:$HOME/homebrew/opt/libarchive/lib/pkgconfig:$HOME/janus-deps/lib/pkgconfig}"
else
  export PATH="$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin:$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
  export CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/janus-deps}"
  export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:-$HOME/janus-deps/lib/pkgconfig}"
fi
export OPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-$HOME/janus-deps}"

BUILD_DIR="${REPO_ROOT}/build/${PRESET}"

pushd "${REPO_ROOT}" >/dev/null
trap 'popd >/dev/null' EXIT

if [[ "${STAGE}" == "All" || "${STAGE}" == "Configure" ]]; then
  if [[ ! -d "${QT_ROOT}" || ! -x "${QT_ROOT}/bin/macdeployqt" ]]; then
    echo "Error: QT_ROOT must point to a valid macOS Qt 6 installation (missing ${QT_ROOT}/bin/macdeployqt)" >&2
    exit 1
  fi
  python3 -B scripts/check-dependencies.py --strict-core-portability
  CMAKE_ARGS=(--preset "${PRESET}" "-DJANUS_QT_ROOT=${QT_ROOT}")
  if [[ -n "${THIRDPARTY}" ]]; then
    CMAKE_ARGS+=("-DJANUS_ENABLE_THIRDPARTY=${THIRDPARTY}")
  fi
  if [[ "${REQUIRE_ARCHIVE}" -eq 1 ]]; then
    CMAKE_ARGS+=("-DJANUS_REQUIRE_ARCHIVE=ON")
  fi
  if [[ "${ENABLE_COVERAGE}" -eq 1 ]]; then
    CMAKE_ARGS+=("-DJANUS_ENABLE_COVERAGE=ON")
  fi
  cmake "${CMAKE_ARGS[@]}"
  cmake --build "${BUILD_DIR}" --target janus_update_translations --parallel "${PARALLEL}"
  python3 -B scripts/verify-translations.py
  if command -v pwsh >/dev/null 2>&1; then
    pwsh -NoProfile -NonInteractive -File scripts/verify-translations.ps1
  fi
  git diff --exit-code -- translations/januspic_en_US.ts
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Build" ]]; then
  cmake --build "${BUILD_DIR}" --parallel "${PARALLEL}"
  cmake --build "${BUILD_DIR}" --target JanusPicMacBundle --parallel "${PARALLEL}"
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Test" ]]; then
  export QT_QPA_PLATFORM="offscreen"
  export QT_QPA_FONTDIR="/System/Library/Fonts"
  export QT_FORCE_STDERR_LOGGING="1"
  if [[ -d "${QT_ROOT}/plugins" ]]; then
    export QT_PLUGIN_PATH="${QT_ROOT}/plugins"
  fi
  if [[ "${ENABLE_JXL_GATE}" -eq 1 ]]; then
    export JANUS_REQUIRE_JXL="1"
  fi
  if [[ "${REQUIRE_ORT_FIXTURES}" -eq 1 ]]; then
    export JANUS_REQUIRE_ORT_FIXTURE_TESTS="1"
  fi

  if [[ "${ENABLE_COVERAGE}" -eq 1 ]]; then
    COV_ARGS=(
      python3 -B scripts/collect-coverage-llvm.py
      --build-dir "${BUILD_DIR}"
      --minimum-percent "${MINIMUM_COVERAGE}"
    )
    if [[ -n "${TEST_EXCLUDE_REGEX}" ]]; then
      COV_ARGS+=(--test-exclude-regex "${TEST_EXCLUDE_REGEX}")
    fi
    if [[ -n "${TEST_LABEL}" ]]; then
      COV_ARGS+=(--test-label "${TEST_LABEL}")
    fi
    "${COV_ARGS[@]}"
  else
    CTEST_ARGS=(
      ctest --test-dir "${BUILD_DIR}"
      --output-on-failure --no-tests=error --timeout 180 --parallel 1
      --repeat until-pass:2
      --output-junit "${BUILD_DIR}/ctest.xml"
    )
    if [[ -n "${TEST_EXCLUDE_REGEX}" ]]; then
      CTEST_ARGS+=(-E "${TEST_EXCLUDE_REGEX}")
    fi
    if [[ -n "${TEST_LABEL}" ]]; then
      CTEST_ARGS+=(-L "${TEST_LABEL}")
    fi
    "${CTEST_ARGS[@]}"
  fi
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "UiTest" ]]; then
  # Layer 1: native Cocoa QPA UI automation. Per-test ENVIRONMENT_MODIFICATION
  # injects QT_QPA_PLATFORM=cocoa; headless sessions exit 77 -> CTest Skipped.
  export QT_QPA_FONTDIR="/System/Library/Fonts"
  export QT_FORCE_STDERR_LOGGING="1"
  if [[ -d "${QT_ROOT}/plugins" ]]; then
    export QT_PLUGIN_PATH="${QT_ROOT}/plugins"
  fi
  ctest --test-dir "${BUILD_DIR}" -L MacNativeUi \
    --output-on-failure --no-tests=error --timeout 240
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Package" ]]; then
  PKG_ARGS=(
    bash packaging/macos/build-dmg.sh
    --build-dir "${BUILD_DIR}"
    --output-dir "${OUTPUT_DIR}"
  )
  if [[ -n "${SIGN_IDENTITY}" ]]; then
    PKG_ARGS+=(--sign-identity "${SIGN_IDENTITY}")
  fi
  if [[ "${NOTARIZE}" -eq 1 ]]; then
    PKG_ARGS+=(--notarize)
  fi
  if [[ "${SKIP_ZIP}" -eq 1 ]]; then
    PKG_ARGS+=(--skip-zip)
  fi
  if [[ "${REQUIRE_NOTARIZATION}" -eq 1 ]]; then
    PKG_ARGS+=(--require-notarization)
  fi
  "${PKG_ARGS[@]}"

  if [[ "${SKIP_UI_E2E}" -eq 0 ]]; then
    # Layer 2: black-box DMG structure / signature / real-process UI acceptance.
    DMG_FOR_E2E="$(find "${OUTPUT_DIR}" -maxdepth 1 -name "JanusPic-*-darwin-*.dmg" | head -n 1)"
    if [[ -z "${DMG_FOR_E2E}" ]]; then
      echo "Error: no .dmg produced in ${OUTPUT_DIR} for UI e2e acceptance" >&2
      exit 1
    fi
    E2E_ARGS=(python3 -B "${REPO_ROOT}/scripts/test-macos-ui-e2e.py" --dmg "${DMG_FOR_E2E}")
    if [[ "${REQUIRE_NOTARIZATION}" -eq 1 ]]; then
      E2E_ARGS+=(--expect-notarized)
    fi
    "${E2E_ARGS[@]}"
  fi
fi
