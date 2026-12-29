#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

MAX_ARTIFACT_BYTES=$((512 * 1024 * 1024))

usage() {
  cat <<'EOF'
Usage: build-dmg.sh --build-dir <dir> [--output-dir <dir>] [options]

Options:
  --build-dir <dir>          CMake build directory containing JanusPic.app (required unless auto-detected)
  --output-dir <dir>         Output directory for .dmg and .app.zip (default: <repo>/dist)
  --version <x.y.z>          Release version (default: parsed from CMakeLists.txt)
  --arch <arm64|x64>         Target architecture (default: auto-detected)
  --sign-identity <id>       Codesign identity (default: $APPLE_DEVELOPER_ID_APP or ad-hoc verification)
  --notarize-profile <name>  xcrun notarytool keychain profile (default: $APPLE_NOTARY_PROFILE)
  --notarize                 Enable Apple notarization (requires Developer ID + credentials)
  --entitlements <path>      Entitlements plist (default: app/resources/entitlements.plist)
  --skip-zip                 Do not create JanusPic-<ver>-darwin-<arch>.app.zip
  --skip-jenkins             Skip Finder AppleScript in create-dmg (auto-enabled in SSH/CI)
  --cms-cert <path>          Signing certificate PEM for optional .p7s detached CMS output
  --cms-key <path>           Signing private key PEM for optional .p7s detached CMS output
  --cms-ca-cert <path>       Optional CA chain PEM passed via -certfile during CMS signing
  --max-minos <ver>          Fail packaging if any bundled Mach-O minos exceeds <ver>
  -h, --help                 Show this help message
EOF
}

BUILD_DIR=""
OUTPUT_DIR="${REPO_ROOT}/dist"
VERSION=""
ARCH=""
SIGN_IDENTITY="${APPLE_DEVELOPER_ID_APP:-}"
NOTARIZE_PROFILE="${APPLE_NOTARY_PROFILE:-}"
NOTARIZE=0
ENTITLEMENTS="${REPO_ROOT}/app/resources/entitlements.plist"
SKIP_ZIP=0
SKIP_JENKINS=0
CMS_CERT="${JANUS_CMS_CERT:-}"
CMS_KEY="${JANUS_CMS_KEY:-}"
CMS_CA_CERT="${JANUS_CMS_CA_CERT:-${JANUS_RELEASE_CA_CERT:-}}"
MAX_MINOS="${JANUS_MACOS_MAX_MINOS:-}"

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
    --sign-identity)
      [[ $# -ge 2 ]] || { echo "Error: --sign-identity requires a value" >&2; exit 2; }
      SIGN_IDENTITY="$2"; shift 2 ;;
    --notarize-profile)
      [[ $# -ge 2 ]] || { echo "Error: --notarize-profile requires a value" >&2; exit 2; }
      NOTARIZE_PROFILE="$2"; NOTARIZE=1; shift 2 ;;
    --notarize)
      NOTARIZE=1; shift ;;
    --entitlements)
      [[ $# -ge 2 ]] || { echo "Error: --entitlements requires a value" >&2; exit 2; }
      ENTITLEMENTS="$2"; shift 2 ;;
    --skip-zip)
      SKIP_ZIP=1; shift ;;
    --skip-jenkins)
      SKIP_JENKINS=1; shift ;;
    --cms-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-cert requires a value" >&2; exit 2; }
      CMS_CERT="$2"; shift 2 ;;
    --cms-key)
      [[ $# -ge 2 ]] || { echo "Error: --cms-key requires a value" >&2; exit 2; }
      CMS_KEY="$2"; shift 2 ;;
    --cms-ca-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-ca-cert requires a value" >&2; exit 2; }
      CMS_CA_CERT="$2"; shift 2 ;;
    --max-minos)
      [[ $# -ge 2 ]] || { echo "Error: --max-minos requires a value" >&2; exit 2; }
      MAX_MINOS="$2"; shift 2 ;;
    -h|--help)
      usage; exit 0 ;;
    *)
      echo "Error: Unknown argument: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "Error: build-dmg.sh must be run on macOS (Darwin)." >&2
  exit 1
fi

if [[ -z "${VERSION}" ]]; then
  VERSION="$(python3 -B -c '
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
  UNAME_M="$(uname -m)"
  if [[ "${UNAME_M}" == "arm64" || "${UNAME_M}" == "aarch64" ]]; then
    BUILD_DIR="${REPO_ROOT}/build/macos-arm64-release"
  else
    BUILD_DIR="${REPO_ROOT}/build/macos-x64-release"
  fi
fi
[[ -d "${BUILD_DIR}" ]] || { echo "Error: Build directory does not exist: ${BUILD_DIR}" >&2; exit 1; }
BUILD_DIR="$(cd "${BUILD_DIR}" && pwd)"

APP_DIR=""
for cand in "${BUILD_DIR}/bin/JanusPic.app" "${BUILD_DIR}/JanusPic.app" "${BUILD_DIR}/app/JanusPic.app"; do
  if [[ -d "${cand}" ]]; then
    APP_DIR="${cand}"
    break
  fi
done
if [[ -z "${APP_DIR}" ]]; then
  echo "Error: JanusPic.app not found under ${BUILD_DIR}/{bin,.,app}" >&2
  exit 1
fi

if [[ -z "${ARCH}" ]]; then
  if [[ -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
    CMAKE_ARCH="$(grep -E '^CMAKE_OSX_ARCHITECTURES:' "${BUILD_DIR}/CMakeCache.txt" | head -n 1 | cut -d= -f2- || true)"
    case "${CMAKE_ARCH}" in
      arm64) ARCH="arm64" ;;
      x86_64) ARCH="x64" ;;
    esac
  fi
fi
if [[ -z "${ARCH}" && -x "${APP_DIR}/Contents/MacOS/JanusPic" ]]; then
  BIN_ARCHS="$(lipo -archs "${APP_DIR}/Contents/MacOS/JanusPic" 2>/dev/null || true)"
  if [[ "${BIN_ARCHS}" == *"arm64"* && "${BIN_ARCHS}" != *"x86_64"* ]]; then
    ARCH="arm64"
  elif [[ "${BIN_ARCHS}" == *"x86_64"* && "${BIN_ARCHS}" != *"arm64"* ]]; then
    ARCH="x64"
  fi
fi
if [[ -z "${ARCH}" ]]; then
  case "$(uname -m)" in
    arm64|aarch64) ARCH="arm64" ;;
    x86_64) ARCH="x64" ;;
    *) echo "Error: Unsupported macOS architecture: $(uname -m)" >&2; exit 1 ;;
  esac
fi
if [[ "${ARCH}" != "arm64" && "${ARCH}" != "x64" ]]; then
  echo "Error: --arch must be arm64 or x64, got: ${ARCH}" >&2
  exit 2
fi

mkdir -p "${OUTPUT_DIR}"
OUTPUT_DIR="$(cd "${OUTPUT_DIR}" && pwd)"

TMP_ROOT="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/janus-dmg.XXXXXX")"
cleanup() {
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

STAGED_APP="${TMP_ROOT}/app/JanusPic.app"
mkdir -p "$(dirname "${STAGED_APP}")"
ditto "${APP_DIR}" "${STAGED_APP}"

# Verify bundle layout & completeness before packaging
REQUIRED_PATHS=(
  "Contents/Info.plist"
  "Contents/MacOS/JanusPic"
  "Contents/Helpers/JanusAiWorker"
  "Contents/Frameworks"
  "Contents/PlugIns/plugins"
  "Contents/PlugIns/platforms/libqcocoa.dylib"
  "Contents/PlugIns/platforms/libqminimal.dylib"
  "Contents/PlugIns/platforms/libqoffscreen.dylib"
  "Contents/PlugIns/sqldrivers/libqsqlite.dylib"
  "Contents/Resources/JanusPic.icns"
  "Contents/Resources/translations"
)
for rel in "${REQUIRED_PATHS[@]}"; do
  if [[ ! -e "${STAGED_APP}/${rel}" ]]; then
    echo "Error: Incomplete JanusPic.app bundle; missing ${rel}" >&2
    exit 1
  fi
done

if [[ ! -e "${STAGED_APP}/Contents/Frameworks/QtCore.framework" ]] || [[ ! -f "${STAGED_APP}/Contents/Frameworks/libjanus-core.dylib" ]]; then
  echo "Error: Missing QtCore.framework or libjanus-core.dylib in Contents/Frameworks" >&2
  exit 1
fi

PLUGIN_COUNT="$(find "${STAGED_APP}/Contents/Resources/plugins" -mindepth 2 -maxdepth 2 -name "plugin.json" | wc -l | tr -d ' ')"
MIN_PLUGINS="${JANUS_MIN_BUNDLED_PLUGINS:-28}"
if [[ "${PLUGIN_COUNT}" -lt "${MIN_PLUGINS}" ]]; then
  echo "Error: Expected at least ${MIN_PLUGINS} bundled plugins in Contents/Resources/plugins, found ${PLUGIN_COUNT}" >&2
  exit 1
fi

TRANSLATION_COUNT="$(find "${STAGED_APP}/Contents/Resources/translations" -type f -name "*.qm" | wc -l | tr -d ' ')"
if [[ "${TRANSLATION_COUNT}" -lt 1 ]]; then
  echo "Error: No translation .qm files found in Contents/Resources/translations" >&2
  exit 1
fi

# Ensure non-empty licenses and optional libonnxruntime*.dylib are bundled inside Contents/Resources and Contents/Frameworks
NEEDS_RESIGN=0
RES_DIR="${STAGED_APP}/Contents/Resources"
if [[ ! -f "${RES_DIR}/LICENSE" || ! -s "${RES_DIR}/LICENSE" \
   || ! -f "${RES_DIR}/LICENSING.md" || ! -s "${RES_DIR}/LICENSING.md" \
   || ! -f "${RES_DIR}/licenses/snow-apps/GPL-3.0-or-later.txt" || ! -s "${RES_DIR}/licenses/snow-apps/GPL-3.0-or-later.txt" \
   || ! -f "${RES_DIR}/licenses/multimedia/NOTICE.md" || ! -s "${RES_DIR}/licenses/multimedia/NOTICE.md" \
   || ! -f "${RES_DIR}/licenses/ai/NOTICE.md" || ! -s "${RES_DIR}/licenses/ai/NOTICE.md" ]]; then
  cp -f "${REPO_ROOT}/LICENSE" "${RES_DIR}/LICENSE"
  cp -f "${REPO_ROOT}/LICENSING.md" "${RES_DIR}/LICENSING.md"
  mkdir -p "${RES_DIR}/licenses/snow-apps" "${RES_DIR}/licenses/multimedia" "${RES_DIR}/licenses/ai"
  cp -R "${REPO_ROOT}/licenses/snow-apps/." "${RES_DIR}/licenses/snow-apps/"
  cp -R "${REPO_ROOT}/licenses/multimedia/." "${RES_DIR}/licenses/multimedia/"
  cp -R "${REPO_ROOT}/libs/ai/licenses/." "${RES_DIR}/licenses/ai/"
  NEEDS_RESIGN=1
fi

for req_lic in \
  "${RES_DIR}/LICENSE" \
  "${RES_DIR}/LICENSING.md" \
  "${RES_DIR}/licenses/snow-apps/GPL-3.0-or-later.txt" \
  "${RES_DIR}/licenses/multimedia/NOTICE.md" \
  "${RES_DIR}/licenses/ai/NOTICE.md"; do
  if [[ ! -f "${req_lic}" || ! -s "${req_lic}" ]]; then
    echo "Error: Missing or empty required bundled license file: ${req_lic}" >&2
    exit 1
  fi
done

# Optional libonnxruntime*.dylib bundling from build_dir/bin or JANUS_ORT_RUNTIME_PATH
ORT_SEARCH_DIRS=("${BUILD_DIR}/bin")
if [[ -n "${JANUS_ORT_RUNTIME_PATH:-}" ]]; then
  if [[ -f "${JANUS_ORT_RUNTIME_PATH}" ]]; then
    ORT_SEARCH_DIRS+=("$(dirname "${JANUS_ORT_RUNTIME_PATH}")")
  elif [[ -d "${JANUS_ORT_RUNTIME_PATH}" ]]; then
    ORT_SEARCH_DIRS+=("${JANUS_ORT_RUNTIME_PATH}")
  fi
fi
for ort_dir in "${ORT_SEARCH_DIRS[@]}"; do
  if [[ -d "${ort_dir}" ]]; then
    while IFS= read -r -d '' ort_lib; do
      ort_name="$(basename "${ort_lib}")"
      if [[ ! -e "${STAGED_APP}/Contents/Frameworks/${ort_name}" ]]; then
        cp -a "${ort_lib}" "${STAGED_APP}/Contents/Frameworks/${ort_name}"
        if [[ -f "${STAGED_APP}/Contents/Frameworks/${ort_name}" && ! -L "${STAGED_APP}/Contents/Frameworks/${ort_name}" ]]; then
          chmod 0755 "${STAGED_APP}/Contents/Frameworks/${ort_name}"
          install_name_tool -id "@rpath/${ort_name}" "${STAGED_APP}/Contents/Frameworks/${ort_name}"
        fi
        NEEDS_RESIGN=1
      fi
    done < <(find "${ort_dir}" -maxdepth 1 -name "libonnxruntime*.dylib" -print0 2>/dev/null)
  fi
done

# Strict Mach-O otool -L hygiene scan across all bundled binaries
python3 -B - "${STAGED_APP}" <<'PYEOF'
import os
import subprocess
import sys
from pathlib import Path

app_dir = Path(sys.argv[1])
contents = app_dir / "Contents"
bad_prefixes = (
    "/opt/homebrew/",
    "/usr/local/opt/",
    "/usr/local/lib/",
    "/usr/local/Cellar/",
    "/Users/",
    "/home/",
)
allowed_prefixes = (
    "@rpath/",
    "@loader_path/",
    "@executable_path/",
    "/System/Library/",
    "/usr/lib/",
)
magics = {
    b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
    b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
}

checked = 0
leaks = []
for sub in ("MacOS", "Helpers", "Frameworks", "PlugIns", "Resources/plugins"):
    root = contents / sub
    if not root.exists() or root.is_symlink():
        continue
    for p in sorted(root.rglob("*")):
        if p.is_symlink() or not p.is_file():
            continue
        with p.open("rb") as fh:
            if fh.read(4) not in magics:
                continue
        checked += 1
        id_proc = subprocess.run(["otool", "-D", str(p)], capture_output=True, text=True, check=True)
        install_ids = {
            item.strip() for item in id_proc.stdout.splitlines() if item.strip() and not item.strip().endswith(":")
        }
        proc = subprocess.run(["otool", "-L", str(p)], capture_output=True, text=True, check=True)
        for idx, line in enumerate(proc.stdout.splitlines()):
            s = line.strip()
            if not s:
                continue
            if (idx == 0 or not line[:1].isspace()) and s.endswith(":"):
                continue
            dep = s.split(" (", 1)[0]
            if any(bad in s for bad in bad_prefixes):
                leaks.append(f"{p.relative_to(app_dir)}: {s}")
            elif dep not in install_ids and not dep.startswith(allowed_prefixes):
                leaks.append(f"{p.relative_to(app_dir)}: {s}")

if checked == 0:
    sys.stderr.write("Error: No Mach-O binaries found inside JanusPic.app\n")
    sys.exit(1)
if leaks:
    sys.stderr.write("Error: Non-relocatable Mach-O dependency leaks detected:\n")
    for item in leaks[:20]:
        sys.stderr.write(f"  - {item}\n")
    sys.exit(1)
print(f"Mach-O otool -L scan clean ({checked} binaries checked, 0 leaks)")
PYEOF

# Audit Mach-O LC_BUILD_VERSION (minos) across all bundled binaries and ensure
# Info.plist LSMinimumSystemVersion never under-declares the effective OS floor.
if python3 -B - "${STAGED_APP}" "${MAX_MINOS}" <<'PYEOF'
import plistlib
import re
import subprocess
import sys
from pathlib import Path

app_dir = Path(sys.argv[1])
max_minos_arg = sys.argv[2].strip()
contents = app_dir / "Contents"
plist_path = contents / "Info.plist"
magics = {
    b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
    b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
}

def parse_ver(v: str) -> tuple[int, ...]:
    parts = [int(x) for x in re.findall(r"\d+", v)]
    return tuple((parts + [0, 0])[:2])

def fmt_ver(t: tuple[int, ...]) -> str:
    return f"{t[0]}.{t[1]}"

highest = (0, 0)
highest_bins: list[str] = []
app_highest = (0, 0)

for sub in ("MacOS", "Helpers", "Frameworks", "PlugIns", "Resources/plugins"):
    root = contents / sub
    if not root.exists() or root.is_symlink():
        continue
    for p in sorted(root.rglob("*")):
        if p.is_symlink() or not p.is_file():
            continue
        with p.open("rb") as fh:
            if fh.read(4) not in magics:
                continue
        proc = subprocess.run(["otool", "-l", str(p)], capture_output=True, text=True, check=True)
        bin_vers: list[tuple[int, ...]] = []
        for block in proc.stdout.split("Load command "):
            if "cmd LC_BUILD_VERSION" in block:
                for m in re.finditer(r"^\s*minos\s+(\d+(?:\.\d+)+)", block, flags=re.M):
                    bin_vers.append(parse_ver(m.group(1)))
            elif "cmd LC_VERSION_MIN_MACOSX" in block:
                for m in re.finditer(r"^\s*version\s+(\d+(?:\.\d+)+)", block, flags=re.M):
                    bin_vers.append(parse_ver(m.group(1)))
        for v in bin_vers:
            rel = str(p.relative_to(app_dir))
            if rel.startswith(("Contents/MacOS/", "Contents/Helpers/", "Contents/Resources/plugins/")) or "/libjanus-" in rel:
                if v > app_highest:
                    app_highest = v
            if v > highest:
                highest = v
                highest_bins = [rel]
            elif v == highest and len(highest_bins) < 5 and rel not in highest_bins:
                highest_bins.append(rel)

if max_minos_arg:
    cap = parse_ver(max_minos_arg)
    if highest > cap:
        sys.stderr.write(
            f"Error: Bundled Mach-O minos {fmt_ver(highest)} exceeds --max-minos {fmt_ver(cap)} "
            f"(examples: {', '.join(highest_bins)})\n"
        )
        sys.exit(2)

plist_updated = False
if plist_path.is_file() and highest > (0, 0):
    with plist_path.open("rb") as f:
        pl = plistlib.load(f)
    cur_str = str(pl.get("LSMinimumSystemVersion", "13.0"))
    cur_ver = parse_ver(cur_str)
    print(
        f"Mach-O minos audit: JanusPic targets={fmt_ver(app_highest)}, "
        f"bundle max={fmt_ver(highest)} (Info.plist={cur_str})"
    )
    if highest > cur_ver:
        pl["LSMinimumSystemVersion"] = fmt_ver(highest)
        with plist_path.open("wb") as f:
            plistlib.dump(pl, f, sort_keys=False)
        print(f"Updated staged Info.plist LSMinimumSystemVersion: {cur_str} -> {fmt_ver(highest)}")
        plist_updated = True

sys.exit(10 if plist_updated else 0)
PYEOF
then
  :
else
  minos_rc=$?
  if [[ "${minos_rc}" -eq 10 ]]; then
    NEEDS_RESIGN=1
  else
    exit "${minos_rc}"
  fi
fi

sign_app_bottom_up() {
  local app_path="$1"
  local identity="$2"
  local ent="$3"
  local sign_args=(--force --sign "${identity}")
  if [[ "${identity}" != "-" ]]; then
    sign_args+=(--options runtime --timestamp)
  fi

  local -a dylibs_and_helpers=()
  local -a frameworks=()
  while IFS= read -r -d '' item; do
    dylibs_and_helpers+=("${item}")
  done < <(python3 -B - "${app_path}" <<'PYEOF'
import sys
from pathlib import Path
app = Path(sys.argv[1])
contents = app / "Contents"
magics = {
    b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
    b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
}
for sub in ("Frameworks", "PlugIns", "Helpers", "Resources/plugins"):
    base = contents / sub
    if not base.exists() or base.is_symlink():
        continue
    for p in sorted(base.rglob("*")):
        if p.is_symlink() or not p.is_file():
            continue
        if ".framework/" in p.as_posix():
            continue
        with p.open("rb") as fh:
            if fh.read(4) in magics:
                sys.stdout.buffer.write(str(p).encode("utf-8") + b"\0")
PYEOF
  )

  for item in "${dylibs_and_helpers[@]}"; do
    if [[ "$(basename "$(dirname "${item}")")" == "Helpers" && -f "${ent}" ]]; then
      codesign "${sign_args[@]}" --entitlements "${ent}" "${item}"
    else
      codesign "${sign_args[@]}" "${item}"
    fi
  done

  while IFS= read -r -d '' fw; do
    frameworks+=("${fw}")
  done < <(find "${app_path}/Contents/Frameworks" -maxdepth 1 -type d -name "*.framework" -print0 2>/dev/null)
  for fw in "${frameworks[@]}"; do
    codesign "${sign_args[@]}" "${fw}"
  done

  if [[ -f "${ent}" ]]; then
    codesign "${sign_args[@]}" --entitlements "${ent}" "${app_path}"
  else
    codesign "${sign_args[@]}" "${app_path}"
  fi
}

if [[ -n "${SIGN_IDENTITY}" && "${SIGN_IDENTITY}" != "-" ]]; then
  echo "Signing JanusPic.app with identity '${SIGN_IDENTITY}' (Hardened Runtime)..."
  sign_app_bottom_up "${STAGED_APP}" "${SIGN_IDENTITY}" "${ENTITLEMENTS}"
elif [[ "${NEEDS_RESIGN}" -eq 1 ]]; then
  echo "Re-signing staged JanusPic.app ad-hoc after resource/runtime updates..."
  sign_app_bottom_up "${STAGED_APP}" "-" "${ENTITLEMENTS}"
fi

codesign --verify --deep --strict --verbose=1 "${STAGED_APP}"

notarize_and_staple() {
  local submit_path="$1"
  local staple_path="${2:-$1}"
  if [[ -n "${NOTARIZE_PROFILE}" ]]; then
    xcrun notarytool submit "${submit_path}" --keychain-profile "${NOTARIZE_PROFILE}" --wait
  elif [[ -n "${APPLE_ID:-}" && -n "${APPLE_APP_SPECIFIC_PASSWORD:-}" && -n "${APPLE_TEAM_ID:-}" ]]; then
    xcrun notarytool submit "${submit_path}" \
      --apple-id "${APPLE_ID}" \
      --password "${APPLE_APP_SPECIFIC_PASSWORD}" \
      --team-id "${APPLE_TEAM_ID}" \
      --wait
  else
    echo "Error: --notarize requested but neither --notarize-profile nor APPLE_ID/APPLE_APP_SPECIFIC_PASSWORD/APPLE_TEAM_ID is configured." >&2
    exit 1
  fi
  if [[ "${staple_path}" == *.zip ]]; then
    echo "Error: Refusing to run xcrun stapler staple on .zip archive: ${staple_path}" >&2
    exit 1
  fi
  xcrun stapler staple "${staple_path}"
}

if [[ "${NOTARIZE}" -eq 1 && -n "${SIGN_IDENTITY}" && "${SIGN_IDENTITY}" != "-" ]]; then
  NOTARY_ZIP="${TMP_ROOT}/JanusPic-notary.zip"
  ditto -c -k --sequesterRsrc --keepParent "${STAGED_APP}" "${NOTARY_ZIP}"
  notarize_and_staple "${NOTARY_ZIP}" "${STAGED_APP}"
fi

ARTIFACT_PREFIX="JanusPic-${VERSION}-darwin-${ARCH}"
ZIP_PATH="${OUTPUT_DIR}/${ARTIFACT_PREFIX}.app.zip"
DMG_PATH="${OUTPUT_DIR}/${ARTIFACT_PREFIX}.dmg"

if [[ "${SKIP_ZIP}" -eq 0 ]]; then
  rm -f "${ZIP_PATH}"
  ditto -c -k --sequesterRsrc --keepParent "${STAGED_APP}" "${ZIP_PATH}"
  ZIP_SIZE="$(stat -f%z "${ZIP_PATH}")"
  if [[ "${ZIP_SIZE}" -le 0 || "${ZIP_SIZE}" -gt "${MAX_ARTIFACT_BYTES}" ]]; then
    echo "Error: ${ZIP_PATH} size (${ZIP_SIZE} bytes) exceeds 512 MiB limit" >&2
    exit 1
  fi
  echo "Created ZIP: ${ZIP_PATH} (${ZIP_SIZE} bytes)"
fi

DMG_STAGE="${TMP_ROOT}/dmg-stage"
mkdir -p "${DMG_STAGE}"
ditto "${STAGED_APP}" "${DMG_STAGE}/JanusPic.app"
cp -f "${REPO_ROOT}/LICENSE" "${DMG_STAGE}/LICENSE"
cp -f "${REPO_ROOT}/LICENSING.md" "${DMG_STAGE}/LICENSING.md"
mkdir -p "${DMG_STAGE}/licenses/snow-apps" "${DMG_STAGE}/licenses/multimedia" "${DMG_STAGE}/licenses/ai"
cp -R "${REPO_ROOT}/licenses/snow-apps/." "${DMG_STAGE}/licenses/snow-apps/"
cp -R "${REPO_ROOT}/licenses/multimedia/." "${DMG_STAGE}/licenses/multimedia/"
cp -R "${REPO_ROOT}/libs/ai/licenses/." "${DMG_STAGE}/licenses/ai/"
for dmg_lic in \
  "${DMG_STAGE}/LICENSE" \
  "${DMG_STAGE}/LICENSING.md" \
  "${DMG_STAGE}/licenses/snow-apps/GPL-3.0-or-later.txt" \
  "${DMG_STAGE}/licenses/multimedia/NOTICE.md" \
  "${DMG_STAGE}/licenses/ai/NOTICE.md"; do
  if [[ ! -f "${dmg_lic}" || ! -s "${dmg_lic}" ]]; then
    echo "Error: Missing or empty required DMG root license file: ${dmg_lic}" >&2
    exit 1
  fi
done

CREATE_DMG_BIN=""
for cand in \
  "$(command -v create-dmg 2>/dev/null || true)" \
  "${HOME}/homebrew/bin/create-dmg" \
  "${HOME}/janus-deps/bin/create-dmg" \
  "/opt/homebrew/bin/create-dmg" \
  "/usr/local/bin/create-dmg"; do
  if [[ -n "${cand}" && -x "${cand}" ]]; then
    CREATE_DMG_BIN="${cand}"
    break
  fi
done

USE_SKIP_JENKINS="${SKIP_JENKINS}"
if [[ -n "${SSH_CONNECTION:-}" || -n "${CI:-}" || "${JANUS_DMG_SKIP_JENKINS:-0}" == "1" ]]; then
  USE_SKIP_JENKINS=1
elif [[ "$(launchctl managername 2>/dev/null || true)" != "Aqua" ]]; then
  USE_SKIP_JENKINS=1
fi

rm -f "${DMG_PATH}"
DMG_CREATED=0
if [[ -n "${CREATE_DMG_BIN}" ]]; then
  CREATE_DMG_ARGS=(
    --volname "JanusPic ${VERSION}"
    --window-pos 200 120
    --window-size 660 400
    --icon-size 110
    --icon "JanusPic.app" 180 190
    --app-drop-link 480 190
    --no-internet-enable
    --format UDZO
    --hdiutil-retries 5
    --overwrite
  )
  if [[ -f "${REPO_ROOT}/app/resources/JanusPic.icns" ]]; then
    CREATE_DMG_ARGS+=(--volicon "${REPO_ROOT}/app/resources/JanusPic.icns")
  fi
  if [[ "${USE_SKIP_JENKINS}" -eq 1 ]]; then
    CREATE_DMG_ARGS+=(--skip-jenkins)
  fi
  set +e
  "${CREATE_DMG_BIN}" "${CREATE_DMG_ARGS[@]}" "${DMG_PATH}" "${DMG_STAGE}"
  CREATE_DMG_RC=$?
  set -e
  if [[ "${CREATE_DMG_RC}" -eq 0 && -f "${DMG_PATH}" ]]; then
    DMG_CREATED=1
  else
    echo "Warning: create-dmg exited ${CREATE_DMG_RC}; falling back to hdiutil create" >&2
    rm -f "${DMG_PATH}"
  fi
fi

if [[ "${DMG_CREATED}" -eq 0 ]]; then
  ln -sfn /Applications "${DMG_STAGE}/Applications"
  hdiutil create \
    -volname "JanusPic ${VERSION}" \
    -srcfolder "${DMG_STAGE}" \
    -ov \
    -format UDZO \
    "${DMG_PATH}"
fi

hdiutil verify "${DMG_PATH}"

DMG_SIZE="$(stat -f%z "${DMG_PATH}")"
if [[ "${DMG_SIZE}" -le 0 || "${DMG_SIZE}" -gt "${MAX_ARTIFACT_BYTES}" ]]; then
  echo "Error: ${DMG_PATH} size (${DMG_SIZE} bytes) exceeds 512 MiB limit" >&2
  exit 1
fi

if [[ -n "${SIGN_IDENTITY}" && "${SIGN_IDENTITY}" != "-" ]]; then
  codesign --force --timestamp --sign "${SIGN_IDENTITY}" "${DMG_PATH}"
  if [[ "${NOTARIZE}" -eq 1 ]]; then
    notarize_and_staple "${DMG_PATH}" "${DMG_PATH}"
  fi
fi

if [[ -n "${CMS_CERT}" && -n "${CMS_KEY}" ]]; then
  OPENSSL_BIN="$(python3 -B -c '
import os, pathlib, re, shutil, subprocess, sys
cands = []
if os.environ.get("JANUS_OPENSSL_BIN"):
    cands.append(pathlib.Path(os.environ["JANUS_OPENSSL_BIN"]))
home = pathlib.Path.home()
cands += [
    home / "janus-deps/bin/openssl",
    home / "homebrew/opt/openssl@3/bin/openssl",
    pathlib.Path("/opt/homebrew/opt/openssl@3/bin/openssl"),
    pathlib.Path("/usr/local/opt/openssl@3/bin/openssl"),
]
w = shutil.which("openssl")
if w:
    cands.append(pathlib.Path(w))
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
  CMS_TARGETS=("${DMG_PATH}")
  if [[ "${SKIP_ZIP}" -eq 0 && -f "${ZIP_PATH}" ]]; then
    CMS_TARGETS+=("${ZIP_PATH}")
  fi
  for target in "${CMS_TARGETS[@]}"; do
    CMS_CMD=("${OPENSSL_BIN}" cms -sign -binary -in "${target}" -signer "${CMS_CERT}" -inkey "${CMS_KEY}" -outform DER -md sha256 -out "${target}.p7s")
    if [[ -n "${CMS_CA_CERT}" && -f "${CMS_CA_CERT}" ]]; then
      CMS_CMD+=(-certfile "${CMS_CA_CERT}")
    fi
    "${CMS_CMD[@]}"
  done
fi

echo "Created DMG: ${DMG_PATH} (${DMG_SIZE} bytes)"
