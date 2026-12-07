#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

usage() {
  cat <<'EOF'
Usage: ci-linux.sh [options]

Options:
  --configuration <Release|Debug>             Build configuration when auto-selecting preset (default: Release)
  --preset <name>                             Explicit CMake preset (linux-x64-release, linux-x64-debug, linux-arm64-release)
  --qt-root <path>                            Qt 6 Linux install root (default: $JANUS_QT_ROOT or ~/Qt/6.10.1/gcc_64)
  --parallel <N>                              Build parallelism (default: nproc or 4)
  --stage <Configure|Build|Test|Package|All>  Pipeline stage (default: All)
  --thirdparty <ON|OFF>                       Override JANUS_ENABLE_THIRDPARTY
  --require-archive                           Pass -DJANUS_REQUIRE_ARCHIVE=ON
  --enable-jxl-gate                           Set JANUS_REQUIRE_JXL=1 during Test
  --require-ort-fixture-tests                 Set JANUS_REQUIRE_ORT_FIXTURE_TESTS=1 during Test
  --coverage                                  Enable JANUS_ENABLE_COVERAGE=ON (with Clang) and run collect-coverage-llvm.py
  --minimum-coverage <percent>                Minimum coverage percent for --coverage (default: 50.0)
  --output-dir <path>                         Package output directory (default: <repo>/dist)
  --test-exclude-regex <regex>                Optional CTest -E exclude regex
  --test-label <label>                        Optional CTest -L label filter
  --skip-appimage                             Skip .AppImage during Package stage (still builds .deb)
  -h, --help                                  Show this help message
EOF
}

CONFIGURATION="Release"
PRESET=""
QT_ROOT="${JANUS_QT_ROOT:-${QT_ROOT_DIR:-$HOME/Qt/6.10.1/gcc_64}}"
PARALLEL="$(nproc 2>/dev/null || echo 4)"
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
SKIP_APPIMAGE=0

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
    --skip-appimage)
      SKIP_APPIMAGE=1; shift ;;
    -h|--help)
      usage; exit 0 ;;
    *)
      echo "Error: Unknown argument: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

case "${STAGE}" in
  Configure|Build|Test|Package|All) ;;
  *) echo "Error: Invalid --stage '${STAGE}' (expected Configure|Build|Test|Package|All)" >&2; exit 2 ;;
esac

case "${CONFIGURATION}" in
  Release|Debug) ;;
  *) echo "Error: Invalid --configuration '${CONFIGURATION}' (expected Release|Debug)" >&2; exit 2 ;;
esac

if [[ "$(uname -s)" != "Linux" ]]; then
  echo "Error: ci-linux.sh must be run on Linux." >&2
  exit 1
fi

# Strip Windows /mnt/* paths when running under WSL so CMake/CTest never resolve Windows binaries
if grep -qi microsoft /proc/version 2>/dev/null || [[ -n "${WSL_DISTRO_NAME:-}" ]]; then
  CLEAN_PATH=""
  IFS=':' read -ra PATH_PARTS <<< "${PATH}"
  for entry in "${PATH_PARTS[@]}"; do
    [[ -n "${entry}" ]] || continue
    case "${entry}" in
      /mnt/*) continue ;;
    esac
    CLEAN_PATH="${CLEAN_PATH:+${CLEAN_PATH}:}${entry}"
  done
  export PATH="${CLEAN_PATH}"
fi
export PATH="${HOME}/.ashterm-tools/bin:${HOME}/.local/bin:${PATH}"

UNAME_M="$(uname -m)"
if [[ -z "${PRESET}" ]]; then
  CFG_LOWER="$(echo "${CONFIGURATION}" | tr '[:upper:]' '[:lower:]')"
  if [[ "${UNAME_M}" == "aarch64" || "${UNAME_M}" == "arm64" ]]; then
    if [[ "${CFG_LOWER}" == "debug" ]]; then
      PRESET="linux-arm64-release"
    else
      PRESET="linux-arm64-release"
    fi
  elif [[ "${UNAME_M}" == "x86_64" || "${UNAME_M}" == "amd64" ]]; then
    PRESET="linux-x64-${CFG_LOWER}"
  else
    echo "Error: Unsupported Linux architecture: ${UNAME_M}" >&2
    exit 1
  fi
fi

BUILD_DIR="${REPO_ROOT}/build/${PRESET}"

pushd "${REPO_ROOT}" >/dev/null
trap 'popd >/dev/null' EXIT

if [[ "${STAGE}" == "All" || "${STAGE}" == "Configure" ]]; then
  if [[ ! -d "${QT_ROOT}" || ( ! -x "${QT_ROOT}/bin/qmake" && ! -x "${QT_ROOT}/bin/qtpaths" ) ]]; then
    echo "Error: QT_ROOT must point to a valid Linux Qt 6 installation (missing ${QT_ROOT}/bin/qmake)" >&2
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
    if ! command -v clang >/dev/null 2>&1 || ! command -v clang++ >/dev/null 2>&1; then
      echo "Error: clang and clang++ are required when --coverage is enabled" >&2
      exit 1
    fi
    CMAKE_ARGS+=(
      "-DCMAKE_C_COMPILER=clang"
      "-DCMAKE_CXX_COMPILER=clang++"
      "-DJANUS_ENABLE_COVERAGE=ON"
    )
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
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Test" ]]; then
  export QT_QPA_PLATFORM="offscreen"
  export QT_QPA_FONTDIR="/usr/share/fonts"
  export QT_FORCE_STDERR_LOGGING="1"
  if [[ -d "${QT_ROOT}/plugins" ]]; then
    export QT_PLUGIN_PATH="${QT_ROOT}/plugins"
  fi
  export LD_LIBRARY_PATH="${BUILD_DIR}/bin:${QT_ROOT}/lib:${LD_LIBRARY_PATH:-}"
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

if [[ "${STAGE}" == "All" || "${STAGE}" == "Package" ]]; then
  bash packaging/linux/build-deb.sh \
    --build-dir "${BUILD_DIR}" \
    --output-dir "${OUTPUT_DIR}" \
    --qt-root "${QT_ROOT}"
  if [[ "${SKIP_APPIMAGE}" -eq 0 ]]; then
    bash packaging/linux/build-appimage.sh \
      --build-dir "${BUILD_DIR}" \
      --output-dir "${OUTPUT_DIR}" \
      --qt-root "${QT_ROOT}"
  fi
fi
