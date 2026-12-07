#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

MAX_ARTIFACT_BYTES=$((512 * 1024 * 1024))

usage() {
  cat <<'EOF'
Usage: build-hap.sh [options]

Options:
  --build-dir <dir>       OHOS CMake build directory (default: <repo>/build/ohos-arm64-release)
  --output-dir <dir>      Output directory for .hap (default: <repo>/dist)
  --version <x.y.z>       Release version (default: parsed from CMakeLists.txt)
  --arch <arm64|x64>      Target architecture (default: arm64 -> arm64-v8a; x64 -> x86_64)
  --build-mode <mode>     HarmonyOS build mode: release|debug (default: release)
  --product <name>        HarmonyOS product name (default: default)
  --sign-p12 <path>       Keystore .p12 path (default: $OHOS_SIGN_P12)
  --sign-profile <path>   Provisioning profile .p7b path (default: $OHOS_SIGN_PROFILE)
  --sign-cert <path>      Signing certificate .cer path (default: $OHOS_SIGN_CERT)
  --keystore-pass <pass>  Keystore password (default: $OHOS_KEYSTORE_PASS)
  --key-pass <pass>       Key password (default: $OHOS_KEY_PASS)
  --key-alias <alias>     Key alias (default: $OHOS_KEY_ALIAS)
  --sign-alg <alg>        Signing algorithm (default: SHA256withECDSA)
  --cms-cert <path>       Signing certificate PEM for optional .p7s detached CMS output
  --cms-key <path>        Signing private key PEM for optional .p7s detached CMS output
  --cms-ca-cert <path>    Optional CA chain PEM passed via -certfile during CMS signing
  --allow-unsigned        Emit JanusPic-<ver>-harmony-<arch>-unsigned.hap when signing certs are absent
  --allow-missing-qm      Do not fail if lrelease and prebuilt .qm translations are unavailable
  --dry-run               Stage rawfile metadata in temp dir and validate HarmonyOS config without SDK/hvigorw
  -h, --help              Show this help message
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

BUILD_DIR=""
OUTPUT_DIR="${REPO_ROOT}/dist"
VERSION=""
ARCH="arm64"
BUILD_MODE="release"
PRODUCT="default"
SIGN_P12="${OHOS_SIGN_P12:-}"
SIGN_PROFILE="${OHOS_SIGN_PROFILE:-}"
SIGN_CERT="${OHOS_SIGN_CERT:-}"
KEYSTORE_PASS="${OHOS_KEYSTORE_PASS:-}"
KEY_PASS="${OHOS_KEY_PASS:-}"
KEY_ALIAS="${OHOS_KEY_ALIAS:-}"
SIGN_ALG="SHA256withECDSA"
CMS_CERT="${JANUS_CMS_CERT:-}"
CMS_KEY="${JANUS_CMS_KEY:-}"
CMS_CA_CERT="${JANUS_CMS_CA_CERT:-${JANUS_RELEASE_CA_CERT:-}}"
ALLOW_UNSIGNED=0
ALLOW_MISSING_QM=0
DRY_RUN=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --build-dir)
      [[ $# -ge 2 ]] || { echo "Error: --build-dir requires a value" >&2; exit 2; }
      BUILD_DIR="$2"; shift 2 ;;
    --output-dir)
      [[ $# -ge 2 ]] || { echo "Error: --output-dir requires a value" >&2; exit 2; }
      OUTPUT_DIR="$2"; shift 2 ;;
    --version)
      [[ $# -ge 2 ]] || { echo "Error: --version requires a value" >&2; exit 2; }
      VERSION="$2"; shift 2 ;;
    --arch)
      [[ $# -ge 2 ]] || { echo "Error: --arch requires a value" >&2; exit 2; }
      ARCH="$2"; shift 2 ;;
    --build-mode)
      [[ $# -ge 2 ]] || { echo "Error: --build-mode requires a value" >&2; exit 2; }
      BUILD_MODE="$2"; shift 2 ;;
    --product)
      [[ $# -ge 2 ]] || { echo "Error: --product requires a value" >&2; exit 2; }
      PRODUCT="$2"; shift 2 ;;
    --sign-p12)
      [[ $# -ge 2 ]] || { echo "Error: --sign-p12 requires a value" >&2; exit 2; }
      SIGN_P12="$2"; shift 2 ;;
    --sign-profile)
      [[ $# -ge 2 ]] || { echo "Error: --sign-profile requires a value" >&2; exit 2; }
      SIGN_PROFILE="$2"; shift 2 ;;
    --sign-cert)
      [[ $# -ge 2 ]] || { echo "Error: --sign-cert requires a value" >&2; exit 2; }
      SIGN_CERT="$2"; shift 2 ;;
    --keystore-pass)
      [[ $# -ge 2 ]] || { echo "Error: --keystore-pass requires a value" >&2; exit 2; }
      KEYSTORE_PASS="$2"; shift 2 ;;
    --key-pass)
      [[ $# -ge 2 ]] || { echo "Error: --key-pass requires a value" >&2; exit 2; }
      KEY_PASS="$2"; shift 2 ;;
    --key-alias)
      [[ $# -ge 2 ]] || { echo "Error: --key-alias requires a value" >&2; exit 2; }
      KEY_ALIAS="$2"; shift 2 ;;
    --sign-alg)
      [[ $# -ge 2 ]] || { echo "Error: --sign-alg requires a value" >&2; exit 2; }
      SIGN_ALG="$2"; shift 2 ;;
    --cms-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-cert requires a value" >&2; exit 2; }
      CMS_CERT="$2"; shift 2 ;;
    --cms-key)
      [[ $# -ge 2 ]] || { echo "Error: --cms-key requires a value" >&2; exit 2; }
      CMS_KEY="$2"; shift 2 ;;
    --cms-ca-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-ca-cert requires a value" >&2; exit 2; }
      CMS_CA_CERT="$2"; shift 2 ;;
    --allow-unsigned)
      ALLOW_UNSIGNED=1; shift ;;
    --allow-missing-qm)
      ALLOW_MISSING_QM=1; shift ;;
    --dry-run)
      DRY_RUN=1; shift ;;
    -h|--help)
      usage; exit 0 ;;
    *)
      echo "Error: Unknown argument: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

if [[ ( -n "${CMS_CERT}" && -z "${CMS_KEY}" ) || ( -z "${CMS_CERT}" && -n "${CMS_KEY}" ) ]]; then
  echo "Error: --cms-cert and --cms-key must be provided together" >&2
  exit 2
fi
if [[ -n "${CMS_CA_CERT}" && ( -z "${CMS_CERT}" || -z "${CMS_KEY}" ) ]]; then
  echo "Error: --cms-ca-cert requires both --cms-cert and --cms-key" >&2
  exit 2
fi
if [[ -n "${CMS_CERT}" ]]; then
  [[ -f "${CMS_CERT}" ]] || { echo "Error: CMS signing certificate PEM not found: ${CMS_CERT}" >&2; exit 2; }
  [[ -f "${CMS_KEY}" ]] || { echo "Error: CMS signing private key PEM not found: ${CMS_KEY}" >&2; exit 2; }
  if [[ -n "${CMS_CA_CERT}" && ! -f "${CMS_CA_CERT}" ]]; then
    echo "Error: CMS CA certificate PEM not found: ${CMS_CA_CERT}" >&2
    exit 2
  fi
fi

case "${ARCH}" in
  arm64|arm64-v8a|aarch64)
    ARCH="arm64"
    OHOS_ABI="arm64-v8a"
    TRIPLE="aarch64-linux-ohos"
    ;;
  x64|x86_64)
    ARCH="x64"
    OHOS_ABI="x86_64"
    TRIPLE="x86_64-linux-ohos"
    ;;
  *)
    echo "Error: --arch must be arm64 or x64, got: ${ARCH}" >&2
    exit 2 ;;
esac

case "${BUILD_MODE}" in
  release|debug) ;;
  *)
    echo "Error: --build-mode must be release or debug, got: ${BUILD_MODE}" >&2
    exit 2 ;;
esac

if [[ -z "${VERSION}" ]]; then
  VERSION="$("${PYTHON_BIN}" -B -c '
import pathlib, re, sys
txt = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
m = re.search(r"VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", txt)
if not m:
    sys.exit(1)
print(m.group(1))
' "${REPO_ROOT}/CMakeLists.txt")" || {
    echo "Error: Failed to parse project version from CMakeLists.txt" >&2
    exit 1
  }
fi
if [[ ! "${VERSION}" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "Error: Version must match x.y.z, got: ${VERSION}" >&2
  exit 2
fi

if [[ -z "${BUILD_DIR}" ]]; then
  BUILD_DIR="${REPO_ROOT}/build/ohos-${ARCH}-${BUILD_MODE}"
fi

# Validate HarmonyOS Stage configuration, theme tokens, CMakeLists, and licenses in all modes
"${PYTHON_BIN}" -B "${REPO_ROOT}/scripts/export-harmony-theme-tokens.py" --check

"${PYTHON_BIN}" -B - "${REPO_ROOT}" <<'PYEOF'
import json
import pathlib
import re
import sys

repo = pathlib.Path(sys.argv[1])
required_files = [
    repo / "harmony" / "AppScope" / "app.json5",
    repo / "harmony" / "entry" / "src" / "main" / "module.json5",
    repo / "harmony" / "build-profile.json5",
    repo / "harmony" / "entry" / "build-profile.json5",
    repo / "harmony" / "entry" / "src" / "main" / "cpp" / "CMakeLists.txt",
    repo / "harmony" / "entry" / "src" / "main" / "resources" / "rawfile" / "theme-tokens.json",
]
for p in required_files:
    if not p.is_file() or p.stat().st_size == 0:
        sys.stderr.write(f"Error: Missing or empty HarmonyOS file: {p}\n")
        sys.exit(1)

def strip_json5_comments(text: str) -> str:
    out = []
    i = 0
    n = len(text)
    in_str = False
    quote = ""
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == quote:
                in_str = False
            i += 1
        else:
            if ch in ('"', "'"):
                in_str = True
                quote = ch
                out.append(ch)
                i += 1
            elif ch == "/" and nxt == "/":
                while i < n and text[i] != "\n":
                    i += 1
            elif ch == "/" and nxt == "*":
                i += 2
                while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                    i += 1
                i += 2
            else:
                out.append(ch)
                i += 1
    cleaned = "".join(out)
    cleaned = re.sub(r",(\s*[}\]])", r"\1", cleaned)
    return cleaned

for jp in required_files[:4]:
    json.loads(strip_json5_comments(jp.read_text(encoding="utf-8")))

plugins = sorted((repo / "plugins").glob("*/plugin.json"))
if not plugins:
    sys.stderr.write("Error: No plugins/*/plugin.json manifests found\n")
    sys.exit(1)
PYEOF

for req_lic in \
  "${REPO_ROOT}/LICENSE" \
  "${REPO_ROOT}/LICENSING.md" \
  "${REPO_ROOT}/licenses/snow-apps/GPL-3.0-or-later.txt" \
  "${REPO_ROOT}/licenses/multimedia/NOTICE.md" \
  "${REPO_ROOT}/libs/ai/licenses/NOTICE.md"; do
  if [[ ! -f "${req_lic}" || ! -s "${req_lic}" ]]; then
    echo "Error: Missing or empty required license file: ${req_lic}" >&2
    exit 1
  fi
done

TMP_ROOT="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/janus-hap.XXXXXX")"
cleanup() {
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

if [[ "${DRY_RUN}" -eq 1 ]]; then
  RAWFILE_STAGE="${TMP_ROOT}/rawfile-stage"
  mkdir -p "${RAWFILE_STAGE}/plugins" "${RAWFILE_STAGE}/licenses/snow-apps" "${RAWFILE_STAGE}/licenses/multimedia" "${RAWFILE_STAGE}/licenses/ai"
  cp -f "${REPO_ROOT}/harmony/entry/src/main/resources/rawfile/theme-tokens.json" "${RAWFILE_STAGE}/theme-tokens.json"
  for pjson in "${REPO_ROOT}"/plugins/*/plugin.json; do
    pid="$(basename "$(dirname "${pjson}")")"
    mkdir -p "${RAWFILE_STAGE}/plugins/${pid}"
    cp -f "${pjson}" "${RAWFILE_STAGE}/plugins/${pid}/plugin.json"
  done
  cp -f "${REPO_ROOT}/LICENSE" "${RAWFILE_STAGE}/licenses/LICENSE"
  cp -f "${REPO_ROOT}/LICENSING.md" "${RAWFILE_STAGE}/licenses/LICENSING.md"
  cp -R "${REPO_ROOT}/licenses/snow-apps/." "${RAWFILE_STAGE}/licenses/snow-apps/"
  cp -R "${REPO_ROOT}/licenses/multimedia/." "${RAWFILE_STAGE}/licenses/multimedia/"
  cp -R "${REPO_ROOT}/libs/ai/licenses/." "${RAWFILE_STAGE}/licenses/ai/"

  STAGED_PLUGINS="$(find "${RAWFILE_STAGE}/plugins" -name "plugin.json" | wc -l | tr -d ' ')"
  echo "HarmonyOS dry-run staging valid: ${STAGED_PLUGINS} plugin manifests, theme-tokens.json, and licenses staged in temp directory."
  echo "Tool availability: OHOS_NDK_HOME=${OHOS_NDK_HOME:-unset}, JANUS_OHOS_QT_ROOT=${JANUS_OHOS_QT_ROOT:-unset}, hvigorw=$(command -v hvigorw 2>/dev/null || echo missing), hap-sign-tool.jar=${HAP_SIGN_TOOL_JAR:-unset}"
  echo "harmony_device_verified: false"
  exit 0
fi

# Full OHOS .hap packaging mode
[[ -d "${BUILD_DIR}" ]] || { echo "Error: OHOS build directory does not exist: ${BUILD_DIR}" >&2; exit 1; }
BUILD_DIR="$(cd "${BUILD_DIR}" && pwd)"

find_built_so() {
  local name="$1"
  for cand in \
    "${BUILD_DIR}/${name}" \
    "${BUILD_DIR}/bin/${name}" \
    "${BUILD_DIR}/janus_core_build/bin/${name}" \
    "${BUILD_DIR}/lib/${name}" \
    "${BUILD_DIR}/janus_core_build/lib/${name}"; do
    if [[ -f "${cand}" ]]; then
      echo "${cand}"
      return 0
    fi
  done
  return 1
}

NAPI_SO="$(find_built_so "libjanus_napi.so")" || { echo "Error: Missing libjanus_napi.so under ${BUILD_DIR}" >&2; exit 1; }
CORE_SO="$(find_built_so "libjanus-core.so")" || { echo "Error: Missing libjanus-core.so under ${BUILD_DIR}" >&2; exit 1; }
BASE_SO="$(find_built_so "libjanus-base.so")" || { echo "Error: Missing libjanus-base.so under ${BUILD_DIR}" >&2; exit 1; }
SDK_SO="$(find_built_so "libjanus-plugin-sdk.so")" || { echo "Error: Missing libjanus-plugin-sdk.so under ${BUILD_DIR}" >&2; exit 1; }

STRIP_BIN=""
if [[ -n "${OHOS_NDK_HOME:-}" && -x "${OHOS_NDK_HOME}/native/llvm/bin/llvm-strip" ]]; then
  STRIP_BIN="${OHOS_NDK_HOME}/native/llvm/bin/llvm-strip"
elif command -v llvm-strip >/dev/null 2>&1; then
  STRIP_BIN="$(command -v llvm-strip)"
else
  echo "Error: llvm-strip not found (set OHOS_NDK_HOME or install llvm-strip)" >&2
  exit 1
fi

HVIGORW_BIN="${HVIGORW_BIN:-$(command -v hvigorw 2>/dev/null || true)}"
if [[ -z "${HVIGORW_BIN}" && -x "${REPO_ROOT}/harmony/hvigorw" ]]; then
  HVIGORW_BIN="${REPO_ROOT}/harmony/hvigorw"
fi
if [[ -z "${HVIGORW_BIN}" ]]; then
  echo "Error: hvigorw not found (set HVIGORW_BIN or add DevEco Studio hvigorw to PATH)" >&2
  exit 1
fi

mkdir -p "${OUTPUT_DIR}"
OUTPUT_DIR="$(cd "${OUTPUT_DIR}" && pwd)"

LIBS_STAGE="${REPO_ROOT}/harmony/entry/libs/${OHOS_ABI}"
RAWFILE_DIR="${REPO_ROOT}/harmony/entry/src/main/resources/rawfile"
mkdir -p "${LIBS_STAGE}" "${RAWFILE_DIR}/plugins" "${RAWFILE_DIR}/licenses/snow-apps" "${RAWFILE_DIR}/licenses/multimedia" "${RAWFILE_DIR}/licenses/ai"

UNSTRIPPED_DIR="${TMP_ROOT}/unstripped/${OHOS_ABI}"
mkdir -p "${UNSTRIPPED_DIR}"

for so_file in "${NAPI_SO}" "${CORE_SO}" "${BASE_SO}" "${SDK_SO}"; do
  cp -f "${so_file}" "${UNSTRIPPED_DIR}/"
done
for opt_so in libjanus-imgkernel.so libjanus-ai.so; do
  if FOUND_OPT="$(find_built_so "${opt_so}" 2>/dev/null)"; then
    cp -f "${FOUND_OPT}" "${UNSTRIPPED_DIR}/"
  fi
done

if [[ -n "${OHOS_NDK_HOME:-}" && -f "${OHOS_NDK_HOME}/native/llvm/lib/${TRIPLE}/libc++_shared.so" ]]; then
  cp -f "${OHOS_NDK_HOME}/native/llvm/lib/${TRIPLE}/libc++_shared.so" "${UNSTRIPPED_DIR}/libc++_shared.so"
fi

# Optional ORT and OHOS Qt6 shared libraries (scope 3rdparty/ai-assets strictly to target OHOS ABI/arch)
ORT_SEARCH_DIRS=("${BUILD_DIR}" "${BUILD_DIR}/bin" "${JANUS_ORT_RUNTIME_PATH:-}")
if [[ -d "${REPO_ROOT}/3rdparty/ai-assets" ]]; then
  if [[ "${ARCH}" == "arm64" ]]; then
    OHOS_ORT_PATTERNS=("onnxruntime-ohos-arm64*" "onnxruntime-ohos-aarch64*" "onnxruntime-harmony-arm64*" "onnxruntime-harmony-aarch64*")
  else
    OHOS_ORT_PATTERNS=("onnxruntime-ohos-x64*" "onnxruntime-ohos-x86_64*" "onnxruntime-harmony-x64*" "onnxruntime-harmony-x86_64*")
  fi
  for ort_pat in "${OHOS_ORT_PATTERNS[@]}"; do
    for ort_match in "${REPO_ROOT}/3rdparty/ai-assets"/${ort_pat}; do
      if [[ -d "${ort_match}" ]]; then
        ORT_SEARCH_DIRS+=("${ort_match}" "${ort_match}/lib")
      fi
    done
  done
fi
for ort_dir in "${ORT_SEARCH_DIRS[@]}"; do
  [[ -n "${ort_dir}" ]] || continue
  if [[ -f "${ort_dir}" ]]; then
    cp -f "${ort_dir}" "${UNSTRIPPED_DIR}/"
  elif [[ -d "${ort_dir}" ]]; then
    while IFS= read -r -d '' ort_so; do
      cp -a "${ort_so}" "${UNSTRIPPED_DIR}/"
    done < <(find "${ort_dir}" -maxdepth 2 -name "libonnxruntime*.so*" -print0 2>/dev/null)
  fi
done

if [[ -n "${JANUS_OHOS_QT_ROOT:-}" && -d "${JANUS_OHOS_QT_ROOT}/lib" ]]; then
  for mod in Core Gui Sql Svg Network Concurrent; do
    while IFS= read -r -d '' qt_so; do
      cp -a "${qt_so}" "${UNSTRIPPED_DIR}/"
    done < <(find "${JANUS_OHOS_QT_ROOT}/lib" -maxdepth 1 -name "libQt6${mod}.so*" -print0 2>/dev/null)
  done
  for qcat in imageformats iconengines sqldrivers tls; do
    if [[ -d "${JANUS_OHOS_QT_ROOT}/plugins/${qcat}" ]]; then
      while IFS= read -r -d '' qp_so; do
        cp -a "${qp_so}" "${UNSTRIPPED_DIR}/"
      done < <(find "${JANUS_OHOS_QT_ROOT}/plugins/${qcat}" -maxdepth 1 -name "*.so*" -print0 2>/dev/null)
    fi
  done
fi

DEBUG_TAR="${OUTPUT_DIR}/JanusPic-${VERSION}-harmony-${ARCH}-debug-symbols.tar.gz"
tar -C "${TMP_ROOT}/unstripped" -czf "${DEBUG_TAR}" "${OHOS_ABI}"

cp -a "${UNSTRIPPED_DIR}/." "${LIBS_STAGE}/"
while IFS= read -r -d '' s_so; do
  if [[ -f "${s_so}" && ! -L "${s_so}" ]]; then
    "${STRIP_BIN}" --strip-unneeded "${s_so}" || true
  fi
done < <(find "${LIBS_STAGE}" -type f -name "*.so*" -print0)

# Stage rawfile translations, plugin manifests, and licenses
QM_DEST="${RAWFILE_DIR}/januspic_en_US.qm"
LRELEASE_BIN="$(command -v lrelease 2>/dev/null || command -v lrelease-qt6 2>/dev/null || true)"
if [[ -f "${BUILD_DIR}/januspic_en_US.qm" ]]; then
  cp -f "${BUILD_DIR}/januspic_en_US.qm" "${QM_DEST}"
elif [[ -f "${BUILD_DIR}/janus_core_build/januspic_en_US.qm" ]]; then
  cp -f "${BUILD_DIR}/janus_core_build/januspic_en_US.qm" "${QM_DEST}"
elif [[ -n "${LRELEASE_BIN}" ]]; then
  "${LRELEASE_BIN}" "${REPO_ROOT}/translations/januspic_en_US.ts" -qm "${QM_DEST}"
elif [[ "${ALLOW_MISSING_QM}" -eq 0 ]]; then
  echo "Error: Neither prebuilt januspic_en_US.qm nor lrelease found (pass --allow-missing-qm to override)" >&2
  exit 1
fi

for pjson in "${REPO_ROOT}"/plugins/*/plugin.json; do
  pid="$(basename "$(dirname "${pjson}")")"
  mkdir -p "${RAWFILE_DIR}/plugins/${pid}"
  cp -f "${pjson}" "${RAWFILE_DIR}/plugins/${pid}/plugin.json"
done

cp -f "${REPO_ROOT}/LICENSE" "${RAWFILE_DIR}/licenses/LICENSE"
cp -f "${REPO_ROOT}/LICENSING.md" "${RAWFILE_DIR}/licenses/LICENSING.md"
cp -R "${REPO_ROOT}/licenses/snow-apps/." "${RAWFILE_DIR}/licenses/snow-apps/"
cp -R "${REPO_ROOT}/licenses/multimedia/." "${RAWFILE_DIR}/licenses/multimedia/"
cp -R "${REPO_ROOT}/libs/ai/licenses/." "${RAWFILE_DIR}/licenses/ai/"

pushd "${REPO_ROOT}/harmony" >/dev/null
"${HVIGORW_BIN}" assembleHap --mode module -p "product=${PRODUCT}" -p "buildMode=${BUILD_MODE}" --no-daemon
popd >/dev/null

UNSIGNED_HAP="$(find "${REPO_ROOT}/harmony/entry/build" -type f -name "*-unsigned.hap" | head -n 1 || true)"
if [[ -z "${UNSIGNED_HAP}" || ! -f "${UNSIGNED_HAP}" ]]; then
  echo "Error: hvigorw assembleHap did not produce an unsigned .hap under harmony/entry/build" >&2
  exit 1
fi

FINAL_HAP=""
if [[ -n "${SIGN_P12}" && -n "${SIGN_PROFILE}" && -n "${SIGN_CERT}" ]]; then
  SIGN_TOOL_JAR="${HAP_SIGN_TOOL_JAR:-}"
  if [[ -z "${SIGN_TOOL_JAR}" ]]; then
    for cand in \
      "${OHOS_SDK_HOME:-}/toolchains/lib/hap-sign-tool.jar" \
      "${DEVECO_STUDIO_HOME:-}/sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar"; do
      if [[ -n "${cand}" && -f "${cand}" ]]; then
        SIGN_TOOL_JAR="${cand}"
        break
      fi
    done
  fi
  if [[ -z "${SIGN_TOOL_JAR}" || ! -f "${SIGN_TOOL_JAR}" ]]; then
    echo "Error: hap-sign-tool.jar not found (set HAP_SIGN_TOOL_JAR)" >&2
    exit 1
  fi
  if [[ -z "${KEYSTORE_PASS}" || -z "${KEY_PASS}" || -z "${KEY_ALIAS}" ]]; then
    echo "Error: --keystore-pass, --key-pass, and --key-alias are required when signing .hap" >&2
    exit 1
  fi
  FINAL_HAP="${OUTPUT_DIR}/JanusPic-${VERSION}-harmony-${ARCH}.hap"
  rm -f "${FINAL_HAP}"
  java -jar "${SIGN_TOOL_JAR}" sign-app \
    -keyAlias "${KEY_ALIAS}" \
    -signAlg "${SIGN_ALG}" \
    -mode localSign \
    -appCertFile "${SIGN_CERT}" \
    -profileFile "${SIGN_PROFILE}" \
    -inFile "${UNSIGNED_HAP}" \
    -keystoreFile "${SIGN_P12}" \
    -keystorePwd "${KEYSTORE_PASS}" \
    -keyPwd "${KEY_PASS}" \
    -outFile "${FINAL_HAP}"
elif [[ "${ALLOW_UNSIGNED}" -eq 1 ]]; then
  FINAL_HAP="${OUTPUT_DIR}/JanusPic-${VERSION}-harmony-${ARCH}-unsigned.hap"
  cp -f "${UNSIGNED_HAP}" "${FINAL_HAP}"
else
  echo "Error: HarmonyOS signing credentials (--sign-p12/--sign-profile/--sign-cert) are required unless --allow-unsigned is passed." >&2
  exit 1
fi

"${PYTHON_BIN}" -B - "${FINAL_HAP}" "${OHOS_ABI}" "${MAX_ARTIFACT_BYTES}" <<'PYEOF'
import pathlib
import sys
import zipfile

hap_path = pathlib.Path(sys.argv[1])
abi = sys.argv[2]
max_bytes = int(sys.argv[3])

size = hap_path.stat().st_size
if size <= 0 or size > max_bytes:
    sys.stderr.write(f"Error: .hap size ({size} bytes) outside 1..{max_bytes}\n")
    sys.exit(1)

with zipfile.ZipFile(hap_path, "r") as zf:
    bad = zf.testzip()
    if bad is not None:
        sys.stderr.write(f"Error: Corrupt ZIP entry in .hap: {bad}\n")
        sys.exit(1)
    names = set(zf.namelist())

required_entries = (
    "module.json",
    f"libs/{abi}/libjanus_napi.so",
    "resources/rawfile/theme-tokens.json",
)
for req in required_entries:
    if req not in names:
        sys.stderr.write(f"Error: .hap archive missing required entry: {req}\n")
        sys.exit(1)
print(f"Verified .hap archive: {hap_path.name} ({size} bytes, {len(names)} entries)")
PYEOF

if [[ -n "${CMS_CERT}" && -n "${CMS_KEY}" ]]; then
  OPENSSL_BIN="$("${PYTHON_BIN}" -B -c '
import os, pathlib, re, shutil, subprocess, sys
cands = []
if os.environ.get("JANUS_OPENSSL_BIN"):
    cands.append(pathlib.Path(os.environ["JANUS_OPENSSL_BIN"]))
w = shutil.which("openssl")
if w:
    cands.append(pathlib.Path(w))
cands.append(pathlib.Path("/usr/bin/openssl"))
for c in cands:
    if not c.is_file():
        continue
    p = subprocess.run([str(c), "version"], capture_output=True, text=True)
    m = re.search(r"OpenSSL\s+(\d+)\.", p.stdout or "")
    if m and int(m.group(1)) >= 3:
        print(c)
        sys.exit(0)
sys.exit(1)
' )" || {
    echo "Error: OpenSSL >= 3.0 CLI not found for CMS .p7s signing" >&2
    exit 1
  }
  CMS_CMD=("${OPENSSL_BIN}" cms -sign -binary -in "${FINAL_HAP}" -signer "${CMS_CERT}" -inkey "${CMS_KEY}" -outform DER -md sha256 -out "${FINAL_HAP}.p7s")
  if [[ -n "${CMS_CA_CERT}" && -f "${CMS_CA_CERT}" ]]; then
    CMS_CMD+=(-certfile "${CMS_CA_CERT}")
  fi
  "${CMS_CMD[@]}"
fi

echo "Created HAP: ${FINAL_HAP}"
echo "harmony_device_verified: false"
