#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

usage() {
  cat <<'EOF'
Usage: ci-ohos.sh [options]

Options:
  --configuration <Release|Debug>             Build configuration (default: Release)
  --preset <name>                             CMake preset name (default: ohos-arm64-release)
  --arch <arm64|x64>                          Target OHOS architecture (default: arm64)
  --stage <Configure|Build|Test|Package|All>  Pipeline stage (default: All)
  --ohos-ndk <path>                           OpenHarmony NDK path (default: $OHOS_NDK_HOME)
  --qt-root <path>                            OHOS Qt 6 prebuilt path (default: $JANUS_OHOS_QT_ROOT)
  --thirdparty <ON|OFF>                       Override JANUS_ENABLE_THIRDPARTY (default: OFF)
  --parallel <N>                              Build parallelism (default: nproc or 4)
  --output-dir <path>                         Package output directory (default: <repo>/dist)
  --allow-unsigned                            Allow unsigned .hap output when signing certs are absent
  --static-only                               Run static, theme-token, E2E harmony-static, and build-hap --dry-run checks
  --allow-missing-sdk                         Fall back to static/headless checks when OHOS_NDK_HOME or Qt is absent
  --require-ndk                               Fail closed if OHOS_NDK_HOME or JANUS_OHOS_QT_ROOT is missing
  -h, --help                                  Show this help message
EOF
}

resolve_python() {
  for cand in python3 python; do
    if command -v "${cand}" >/dev/null 2>&1; then
      if "${cand}" --version >/dev/null 2>&1; then
        echo "${cand}"
        return 0
      fi
    fi
  done
  return 1
}

PYTHON_BIN="$(resolve_python)" || {
  echo "Error: Python 3 is required." >&2
  exit 1
}

CONFIGURATION="Release"
PRESET="ohos-arm64-release"
ARCH="arm64"
STAGE="All"
OHOS_NDK="${OHOS_NDK_HOME:-}"
QT_ROOT="${JANUS_OHOS_QT_ROOT:-}"
THIRDPARTY="OFF"
PARALLEL="$(nproc 2>/dev/null || echo 4)"
OUTPUT_DIR="${REPO_ROOT}/dist"
ALLOW_UNSIGNED=0
STATIC_ONLY=0
ALLOW_MISSING_SDK=0
REQUIRE_NDK=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --configuration)
      [[ $# -ge 2 ]] || { echo "Error: --configuration requires a value" >&2; exit 2; }
      CONFIGURATION="$2"; shift 2 ;;
    --preset)
      [[ $# -ge 2 ]] || { echo "Error: --preset requires a value" >&2; exit 2; }
      PRESET="$2"; shift 2 ;;
    --arch)
      [[ $# -ge 2 ]] || { echo "Error: --arch requires a value" >&2; exit 2; }
      ARCH="$2"; shift 2 ;;
    --stage)
      [[ $# -ge 2 ]] || { echo "Error: --stage requires a value" >&2; exit 2; }
      STAGE="$2"; shift 2 ;;
    --ohos-ndk)
      [[ $# -ge 2 ]] || { echo "Error: --ohos-ndk requires a value" >&2; exit 2; }
      OHOS_NDK="$2"; shift 2 ;;
    --qt-root)
      [[ $# -ge 2 ]] || { echo "Error: --qt-root requires a value" >&2; exit 2; }
      QT_ROOT="$2"; shift 2 ;;
    --thirdparty)
      [[ $# -ge 2 ]] || { echo "Error: --thirdparty requires a value" >&2; exit 2; }
      THIRDPARTY="$2"; shift 2 ;;
    --parallel)
      [[ $# -ge 2 ]] || { echo "Error: --parallel requires a value" >&2; exit 2; }
      PARALLEL="$2"; shift 2 ;;
    --output-dir)
      [[ $# -ge 2 ]] || { echo "Error: --output-dir requires a value" >&2; exit 2; }
      OUTPUT_DIR="$2"; shift 2 ;;
    --allow-unsigned)
      ALLOW_UNSIGNED=1; shift ;;
    --static-only)
      STATIC_ONLY=1; shift ;;
    --allow-missing-sdk)
      ALLOW_MISSING_SDK=1; shift ;;
    --require-ndk)
      REQUIRE_NDK=1; shift ;;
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

case "${ARCH}" in
  arm64|arm64-v8a|aarch64) ARCH="arm64"; OHOS_ABI="arm64-v8a" ;;
  x64|x86_64) ARCH="x64"; OHOS_ABI="x86_64" ;;
  *) echo "Error: --arch must be arm64 or x64, got: ${ARCH}" >&2; exit 2 ;;
esac

# Strip Windows /mnt/* paths when running under WSL
if [[ "$(uname -s)" == "Linux" ]] && { grep -qi microsoft /proc/version 2>/dev/null || [[ -n "${WSL_DISTRO_NAME:-}" ]]; }; then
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
if [[ -d "${HOME}/.ashterm-tools/bin" || -d "${HOME}/.local/bin" ]]; then
  export PATH="${HOME}/.ashterm-tools/bin:${HOME}/.local/bin:${PATH}"
fi

# Fail closed if an explicit NDK path does not exist
if [[ -n "${OHOS_NDK}" && ! -d "${OHOS_NDK}" ]]; then
  echo "Error: Specified OHOS_NDK_HOME does not exist: ${OHOS_NDK}" >&2
  exit 1
fi
if [[ -n "${QT_ROOT}" && ! -d "${QT_ROOT}" ]]; then
  echo "Error: Specified JANUS_OHOS_QT_ROOT does not exist: ${QT_ROOT}" >&2
  exit 1
fi

HAS_SDK=0
if [[ -n "${OHOS_NDK}" && -n "${QT_ROOT}" ]]; then
  HAS_SDK=1
fi

if [[ "${REQUIRE_NDK}" -eq 1 && "${HAS_SDK}" -eq 0 ]]; then
  echo "Error: --require-ndk set but OHOS_NDK_HOME or JANUS_OHOS_QT_ROOT is missing." >&2
  exit 1
fi

if [[ "${STATIC_ONLY}" -eq 0 && "${HAS_SDK}" -eq 0 && "${ALLOW_MISSING_SDK}" -eq 0 ]]; then
  echo "Error: OHOS_NDK_HOME and JANUS_OHOS_QT_ROOT are not configured. Pass --static-only or --allow-missing-sdk for static/dry-run CI." >&2
  exit 1
fi

BUILD_DIR="${REPO_ROOT}/build/${PRESET}"
BUILD_MODE_LOWER="$(echo "${CONFIGURATION}" | tr '[:upper:]' '[:lower:]')"

pushd "${REPO_ROOT}" >/dev/null
trap 'popd >/dev/null' EXIT

run_preflight() {
  "${PYTHON_BIN}" -B scripts/check-dependencies.py --strict-core-portability
  "${PYTHON_BIN}" -B scripts/export-harmony-theme-tokens.py --check
  "${PYTHON_BIN}" -B scripts/verify-translations.py
  if command -v pwsh >/dev/null 2>&1; then
    pwsh -NoProfile -NonInteractive -File scripts/verify-translations.ps1
  fi
  "${PYTHON_BIN}" -B scripts/e2e_cross_platform/run_e2e.py --tier all --env harmony-static --strict
}

if [[ "${STATIC_ONLY}" -eq 1 || "${HAS_SDK}" -eq 0 ]]; then
  if [[ "${STAGE}" == "All" || "${STAGE}" == "Configure" ]]; then
    run_preflight
    bash -n scripts/ci-ohos.sh packaging/harmony/build-hap.sh
  fi
  if [[ "${STAGE}" == "All" || "${STAGE}" == "Test" ]]; then
    "${PYTHON_BIN}" -B -m unittest discover -s scripts/tests -p 'test_harmony*.py' -v
  fi
  if [[ "${STAGE}" == "All" || "${STAGE}" == "Package" ]]; then
    bash packaging/harmony/build-hap.sh --dry-run --output-dir "${OUTPUT_DIR}" --arch "${ARCH}" --build-mode "${BUILD_MODE_LOWER}"
  fi
  echo "HarmonyOS static/headless CI completed cleanly (harmony_device_verified: false)."
  exit 0
fi

export OHOS_NDK_HOME="${OHOS_NDK}"
export JANUS_OHOS_QT_ROOT="${QT_ROOT}"

if [[ "${STAGE}" == "All" || "${STAGE}" == "Configure" ]]; then
  run_preflight
  cmake -G Ninja \
    -S "${REPO_ROOT}/harmony/entry/src/main/cpp" \
    -B "${BUILD_DIR}" \
    -DCMAKE_TOOLCHAIN_FILE="${REPO_ROOT}/cmake/toolchains/ohos.cmake" \
    -DCMAKE_BUILD_TYPE="${CONFIGURATION}" \
    -DOHOS_ARCH="${OHOS_ABI}" \
    -DJANUS_ENABLE_THIRDPARTY="${THIRDPARTY}" \
    -DJANUS_HEADLESS_CORE_ONLY=ON \
    -DJANUS_PLUGINS_HEADLESS=ON
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Build" ]]; then
  cmake --build "${BUILD_DIR}" --parallel "${PARALLEL}"
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Test" ]]; then
  NAPI_SO=""
  for cand in "${BUILD_DIR}/libjanus_napi.so" "${BUILD_DIR}/bin/libjanus_napi.so"; do
    if [[ -f "${cand}" ]]; then
      NAPI_SO="${cand}"
      break
    fi
  done
  if [[ -z "${NAPI_SO}" ]]; then
    echo "Error: Built libjanus_napi.so not found under ${BUILD_DIR}" >&2
    exit 1
  fi
  if command -v readelf >/dev/null 2>&1; then
    DEPS_OUT="$(readelf -d "${NAPI_SO}")"
    if echo "${DEPS_OUT}" | grep -Eq 'Qt6Widgets|libX11|wayland|libxcb'; then
      echo "Error: Forbidden desktop/widget dependency detected in libjanus_napi.so" >&2
      echo "${DEPS_OUT}" >&2
      exit 1
    fi
  fi
  "${PYTHON_BIN}" -B -m unittest discover -s scripts/tests -p 'test_harmony*.py' -v
fi

if [[ "${STAGE}" == "All" || "${STAGE}" == "Package" ]]; then
  HAP_ARGS=(
    bash packaging/harmony/build-hap.sh
    --build-dir "${BUILD_DIR}"
    --output-dir "${OUTPUT_DIR}"
    --arch "${ARCH}"
    --build-mode "${BUILD_MODE_LOWER}"
  )
  if [[ "${ALLOW_UNSIGNED}" -eq 1 ]]; then
    HAP_ARGS+=(--allow-unsigned)
  fi
  "${HAP_ARGS[@]}"
fi

echo "HarmonyOS NDK build & packaging pipeline completed (harmony_device_verified: false)."
