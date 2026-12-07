#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

MAX_ARTIFACT_BYTES=$((512 * 1024 * 1024))

usage() {
  cat <<'EOF'
Usage: build-appimage.sh --build-dir <dir> [--output-dir <dir>] [options]

Options:
  --build-dir <dir>        CMake build directory containing bin/JanusPic (default: build/linux-<arch>-release)
  --output-dir <dir>       Output directory for .AppImage (default: <repo>/dist)
  --version <x.y.z>        Release version (default: parsed from CMakeLists.txt)
  --arch <x86_64|aarch64>  AppImage architecture (default: auto-detected; accepts x64/arm64)
  --qt-root <path>         Qt 6 Linux install root (default: auto-detected from CMakeCache or $JANUS_QT_ROOT)
  --cms-cert <path>        Signing certificate PEM for optional .p7s detached CMS output
  --cms-key <path>         Signing private key PEM for optional .p7s detached CMS output
  --cms-ca-cert <path>     Optional CA chain PEM passed via -certfile during CMS signing
  -h, --help               Show this help message
EOF
}

BUILD_DIR=""
OUTPUT_DIR="${REPO_ROOT}/dist"
VERSION=""
ARCH=""
QT_ROOT=""
CMS_CERT="${JANUS_CMS_CERT:-}"
CMS_KEY="${JANUS_CMS_KEY:-}"
CMS_CA_CERT="${JANUS_CMS_CA_CERT:-${JANUS_RELEASE_CA_CERT:-}}"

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
    --qt-root)
      [[ $# -ge 2 ]] || { echo "Error: --qt-root requires a value" >&2; exit 2; }
      QT_ROOT="$2"; shift 2 ;;
    --cms-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-cert requires a value" >&2; exit 2; }
      CMS_CERT="$2"; shift 2 ;;
    --cms-key)
      [[ $# -ge 2 ]] || { echo "Error: --cms-key requires a value" >&2; exit 2; }
      CMS_KEY="$2"; shift 2 ;;
    --cms-ca-cert)
      [[ $# -ge 2 ]] || { echo "Error: --cms-ca-cert requires a value" >&2; exit 2; }
      CMS_CA_CERT="$2"; shift 2 ;;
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

if [[ "$(uname -s)" != "Linux" ]]; then
  echo "Error: build-appimage.sh must be run on Linux." >&2
  exit 1
fi

export PATH="${HOME}/.local/bin:${PATH}"
export APPIMAGE_EXTRACT_AND_RUN=1

for tool in patchelf readelf ldd python3 appimagetool; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "Error: Required tool not found on PATH: ${tool}" >&2
    exit 1
  fi
done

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

if [[ -z "${ARCH}" ]]; then
  ARCH="$(uname -m)"
fi
case "${ARCH}" in
  x86_64|x64|amd64) ARCH="x86_64"; PRESET_ARCH="x64" ;;
  aarch64|arm64) ARCH="aarch64"; PRESET_ARCH="arm64" ;;
  *) echo "Error: Unsupported AppImage architecture: ${ARCH}" >&2; exit 2 ;;
esac
export ARCH

if [[ -z "${BUILD_DIR}" ]]; then
  BUILD_DIR="${REPO_ROOT}/build/linux-${PRESET_ARCH}-release"
fi
[[ -d "${BUILD_DIR}" ]] || { echo "Error: Build directory does not exist: ${BUILD_DIR}" >&2; exit 1; }
BUILD_DIR="$(cd "${BUILD_DIR}" && pwd)"

BIN_DIR="${BUILD_DIR}/bin"
[[ -d "${BIN_DIR}" ]] || { echo "Error: Missing build bin directory: ${BIN_DIR}" >&2; exit 1; }

if [[ -z "${QT_ROOT}" && -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
  QT_ROOT="$(grep -E '^JANUS_QT_ROOT(:[^=]*)?=' "${BUILD_DIR}/CMakeCache.txt" | head -n 1 | cut -d= -f2- || true)"
  if [[ -z "${QT_ROOT}" ]]; then
    QT6_CMAKE_DIR="$(grep -E '^Qt6_DIR(:[^=]*)?=' "${BUILD_DIR}/CMakeCache.txt" | head -n 1 | cut -d= -f2- || true)"
    if [[ -n "${QT6_CMAKE_DIR}" && -d "${QT6_CMAKE_DIR}/../../.." ]]; then
      QT_ROOT="$(cd "${QT6_CMAKE_DIR}/../../.." && pwd)"
    fi
  fi
fi
if [[ -z "${QT_ROOT}" ]]; then
  QT_ROOT="${JANUS_QT_ROOT:-${QT_ROOT_DIR:-}}"
fi
if [[ -z "${QT_ROOT}" && -d "${HOME}/Qt/6.10.1/gcc_64" ]]; then
  QT_ROOT="${HOME}/Qt/6.10.1/gcc_64"
fi
if [[ -n "${QT_ROOT}" && -d "${QT_ROOT}" ]]; then
  QT_ROOT="$(cd "${QT_ROOT}" && pwd)"
else
  echo "Error: Qt 6 root directory not found (pass --qt-root or set JANUS_QT_ROOT)" >&2
  exit 1
fi

for req_bin in \
  "${BIN_DIR}/JanusPic" \
  "${BIN_DIR}/JanusAiWorker" \
  "${BIN_DIR}/libjanus-base.so" \
  "${BIN_DIR}/libjanus-core.so" \
  "${BIN_DIR}/libjanus-plugin-sdk.so" \
  "${BIN_DIR}/libjanus-ui-kit.so" \
  "${BIN_DIR}/libjanus-ui.so"; do
  if [[ ! -e "${req_bin}" ]]; then
    echo "Error: Missing required build artifact: ${req_bin}" >&2
    exit 1
  fi
done

if [[ ! -d "${BIN_DIR}/plugins" ]]; then
  echo "Error: Missing build plugins directory: ${BIN_DIR}/plugins" >&2
  exit 1
fi
PLUGIN_COUNT="$(find "${BIN_DIR}/plugins" -mindepth 2 -maxdepth 2 -name "plugin.json" | wc -l | tr -d ' ')"
MIN_PLUGINS="${JANUS_MIN_BUNDLED_PLUGINS:-28}"
if [[ "${PLUGIN_COUNT}" -lt "${MIN_PLUGINS}" ]]; then
  echo "Error: Expected at least ${MIN_PLUGINS} bundled plugins in ${BIN_DIR}/plugins, found ${PLUGIN_COUNT}" >&2
  exit 1
fi

mkdir -p "${OUTPUT_DIR}"
OUTPUT_DIR="$(cd "${OUTPUT_DIR}" && pwd)"

TMP_ROOT="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/janus-appimage.XXXXXX")"
cleanup() {
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

APPDIR="${TMP_ROOT}/AppDir"
mkdir -p \
  "${APPDIR}/usr/bin/plugins" \
  "${APPDIR}/usr/bin/translations" \
  "${APPDIR}/usr/lib" \
  "${APPDIR}/usr/plugins" \
  "${APPDIR}/usr/share/applications" \
  "${APPDIR}/usr/share/mime/packages" \
  "${APPDIR}/usr/share/icons/hicolor/256x256/apps" \
  "${APPDIR}/usr/share/doc/januspic/licenses/snow-apps" \
  "${APPDIR}/usr/share/doc/januspic/licenses/multimedia" \
  "${APPDIR}/usr/share/doc/januspic/licenses/ai"

cp -a "${BIN_DIR}/JanusPic" "${APPDIR}/usr/bin/JanusPic"
cp -a "${BIN_DIR}/JanusAiWorker" "${APPDIR}/usr/bin/JanusAiWorker"
chmod 0755 "${APPDIR}/usr/bin/JanusPic" "${APPDIR}/usr/bin/JanusAiWorker"

for jlib in "${BIN_DIR}"/libjanus-*.so*; do
  [[ -e "${jlib}" ]] || continue
  cp -a "${jlib}" "${APPDIR}/usr/lib/"
done

ORT_SEARCH_DIRS=("${BIN_DIR}")
if [[ -n "${JANUS_ORT_RUNTIME_PATH:-}" ]]; then
  if [[ -f "${JANUS_ORT_RUNTIME_PATH}" ]]; then
    ORT_SEARCH_DIRS+=("$(dirname "${JANUS_ORT_RUNTIME_PATH}")")
  elif [[ -d "${JANUS_ORT_RUNTIME_PATH}" ]]; then
    ORT_SEARCH_DIRS+=("${JANUS_ORT_RUNTIME_PATH}")
  fi
fi
if [[ -d "${REPO_ROOT}/3rdparty/ai-assets" ]]; then
  if [[ "${PRESET_ARCH}" == "arm64" ]]; then
    LINUX_ORT_PATTERNS=("onnxruntime-linux-arm64*" "onnxruntime-linux-aarch64*")
  else
    LINUX_ORT_PATTERNS=("onnxruntime-linux-x64*" "onnxruntime-linux-x86_64*" "onnxruntime-linux-amd64*")
  fi
  for ort_pat in "${LINUX_ORT_PATTERNS[@]}"; do
    for ort_match in "${REPO_ROOT}/3rdparty/ai-assets"/${ort_pat}; do
      if [[ -d "${ort_match}" ]]; then
        ORT_SEARCH_DIRS+=("${ort_match}" "${ort_match}/lib")
      fi
    done
  done
fi
for ort_dir in "${ORT_SEARCH_DIRS[@]}"; do
  if [[ -d "${ort_dir}" ]]; then
    while IFS= read -r -d '' ort_lib; do
      ort_name="$(basename "${ort_lib}")"
      if [[ ! -e "${APPDIR}/usr/lib/${ort_name}" ]]; then
        cp -a "${ort_lib}" "${APPDIR}/usr/lib/${ort_name}"
      fi
    done < <(find "${ort_dir}" -maxdepth 1 -name "libonnxruntime*.so*" -print0 2>/dev/null)
  fi
done

while IFS= read -r -d '' pdir; do
  pid="$(basename "${pdir}")"
  mkdir -p "${APPDIR}/usr/bin/plugins/${pid}"
  cp -a "${pdir}/." "${APPDIR}/usr/bin/plugins/${pid}/"
done < <(find "${BIN_DIR}/plugins" -mindepth 1 -maxdepth 1 -type d -print0)

for qm in qt_zh_CN.qm qtbase_zh_CN.qm; do
  if [[ -f "${QT_ROOT}/translations/${qm}" ]]; then
    cp -f "${QT_ROOT}/translations/${qm}" "${APPDIR}/usr/bin/translations/${qm}"
  fi
done
if [[ -d "${BIN_DIR}/translations" ]]; then
  while IFS= read -r -d '' qm_file; do
    cp -f "${qm_file}" "${APPDIR}/usr/bin/translations/"
  done < <(find "${BIN_DIR}/translations" -maxdepth 1 -type f -name "*.qm" -print0 2>/dev/null)
fi
if [[ "$(find "${APPDIR}/usr/bin/translations" -type f -name "*.qm" | wc -l | tr -d ' ')" -lt 1 ]]; then
  echo "Error: No translation .qm files staged in ${APPDIR}/usr/bin/translations" >&2
  exit 1
fi

DESKTOP_FILE="${APPDIR}/usr/share/applications/com.janus.JanusPic.desktop"
python3 -B - "${REPO_ROOT}/app/resources/com.janus.JanusPic.desktop.in" "${DESKTOP_FILE}" <<'PYEOF'
import pathlib, sys
src = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
dst = src.replace("@JANUS_DESKTOP_EXEC@", "JanusPic").replace("@JANUS_DESKTOP_TRYEXEC@", "JanusPic")
pathlib.Path(sys.argv[2]).write_text(dst, encoding="utf-8", newline="\n")
PYEOF
if command -v desktop-file-validate >/dev/null 2>&1; then
  desktop-file-validate "${DESKTOP_FILE}"
fi

cp -f "${REPO_ROOT}/app/resources/januspic-mime.xml" "${APPDIR}/usr/share/mime/packages/januspic.xml"
ICON_FILE="${APPDIR}/usr/share/icons/hicolor/256x256/apps/com.janus.JanusPic.png"
cp -f "${REPO_ROOT}/ui/resources/brand/logo-metal.png" "${ICON_FILE}"

DOC_DEST="${APPDIR}/usr/share/doc/januspic"
cp -f "${REPO_ROOT}/LICENSE" "${DOC_DEST}/LICENSE"
cp -f "${REPO_ROOT}/LICENSING.md" "${DOC_DEST}/LICENSING.md"
cp -R "${REPO_ROOT}/licenses/snow-apps/." "${DOC_DEST}/licenses/snow-apps/"
cp -R "${REPO_ROOT}/licenses/multimedia/." "${DOC_DEST}/licenses/multimedia/"
cp -R "${REPO_ROOT}/libs/ai/licenses/." "${DOC_DEST}/licenses/ai/"

for req_lic in \
  "${DOC_DEST}/LICENSE" \
  "${DOC_DEST}/LICENSING.md" \
  "${DOC_DEST}/licenses/snow-apps/GPL-3.0-or-later.txt" \
  "${DOC_DEST}/licenses/multimedia/NOTICE.md" \
  "${DOC_DEST}/licenses/ai/NOTICE.md"; do
  if [[ ! -f "${req_lic}" || ! -s "${req_lic}" ]]; then
    echo "Error: Missing or empty required license file: ${req_lic}" >&2
    exit 1
  fi
done

# Stage curated Qt plugin categories (excluding non-SQLite SQL drivers) before dependency deployment
QT_PLUGIN_CATEGORIES=(
  platforms
  imageformats
  iconengines
  multimedia
  sqldrivers
  tls
  xcbglintegrations
  wayland-decoration-client
  wayland-graphics-integration-client
  wayland-shell-integration
  platformthemes
  generic
)
for cat in "${QT_PLUGIN_CATEGORIES[@]}"; do
  if [[ -d "${QT_ROOT}/plugins/${cat}" ]]; then
    mkdir -p "${APPDIR}/usr/plugins/${cat}"
    while IFS= read -r -d '' qplug; do
      qname="$(basename "${qplug}")"
      case "${qname}" in
        *.debug|libqsqlibase.so|libqsqlmimer.so|libqsqlmysql.so|libqsqloci.so|libqsqlodbc.so|libqsqlpsql.so)
          continue ;;
      esac
      if [[ ! -e "${APPDIR}/usr/plugins/${cat}/${qname}" ]]; then
        cp -a "${qplug}" "${APPDIR}/usr/plugins/${cat}/${qname}"
      fi
    done < <(find "${QT_ROOT}/plugins/${cat}" -maxdepth 1 \( -type f -o -type l \) -name "*.so*" -print0)
  fi
done
rm -f \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqlibase.so" \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqlmimer.so" \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqlmysql.so" \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqloci.so" \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqlodbc.so" \
  "${APPDIR}/usr/plugins/sqldrivers/libqsqlpsql.so"

if [[ ! -e "${APPDIR}/usr/plugins/platforms/libqxcb.so" || ! -e "${APPDIR}/usr/plugins/platforms/libqoffscreen.so" ]]; then
  echo "Error: Missing required Qt platform plugins in AppDir/usr/plugins/platforms" >&2
  exit 1
fi
if [[ ! -e "${APPDIR}/usr/plugins/sqldrivers/libqsqlite.so" ]]; then
  echo "Error: Missing required Qt SQLite plugin in AppDir/usr/plugins/sqldrivers" >&2
  exit 1
fi

# Run linuxdeploy (if available) across JanusPic, JanusAiWorker, Janus plugins, and curated Qt plugins
if command -v linuxdeploy >/dev/null 2>&1; then
  export LD_LIBRARY_PATH="${APPDIR}/usr/lib:${QT_ROOT}/lib:${BIN_DIR}:${LD_LIBRARY_PATH:-}"
  DEPLOY_ARGS=(
    --appdir "${APPDIR}"
    -d "${DESKTOP_FILE}"
    -i "${ICON_FILE}"
    --deploy-deps-only "${APPDIR}/usr/bin/JanusAiWorker"
  )
  while IFS= read -r -d '' pso; do
    DEPLOY_ARGS+=(--deploy-deps-only "${pso}")
  done < <(find "${APPDIR}/usr/bin/plugins" "${APPDIR}/usr/plugins" -type f -name "*.so" -print0)
  linuxdeploy "${DEPLOY_ARGS[@]}"
fi

# Supplementary recursive ldd closure for Qt 6.10.1 + FFmpeg stubs + non-system third-party libs
python3 -B - "${QT_ROOT}/lib" "${APPDIR}/usr/lib" "${APPDIR}/usr/plugins" "${APPDIR}/usr/bin" "${BIN_DIR}" <<'PYEOF'
import os
import re
import shutil
import subprocess
import sys
from collections import deque
from pathlib import Path

qt_lib_dir = Path(sys.argv[1]).resolve()
lib_dest = Path(sys.argv[2])
qtplugins_dest = Path(sys.argv[3])
bin_dest = Path(sys.argv[4])
build_bin_dir = Path(sys.argv[5]).resolve()

# Standard AppImage excludelist (core glibc/X11/GL/Vulkan/DRI/host-ABI libraries provided by host OS)
HOST_ABI_EXCLUDE_PREFIXES = (
    "libsystemd.so",
    "libglib-2.0.so",
    "libgio-2.0.so",
    "libgobject-2.0.so",
    "libgmodule-2.0.so",
    "libgthread-2.0.so",
    "libgtk-3.so",
    "libgdk-3.so",
    "libgdk_pixbuf-2.0.so",
    "libpango",
    "libcairo",
    "libatk",
    "libwayland-",
    "libxcb",
    "libX",
    "libxkbcommon",
    "libEGL",
    "libGL",
    "libOpenGL",
    "libdrm",
    "libfontconfig",
    "libfreetype",
    "libharfbuzz",
    "libpulse",
    "libdbus-1.so",
    "libexpat.so",
    "libudev.so",
    "libuuid.so",
)

EXCLUDE_PREFIXES = (
    "ld-linux",
    "libc.so",
    "libm.so",
    "libdl.so",
    "libpthread.so",
    "librt.so",
    "libresolv.so",
    "libutil.so",
    "libnss_",
    "libstdc++",
    "libgcc_s.so",
    "libvulkan.so",
    "libz.so",
    "libasound.so",
    "libcups.so",
    "libthai.so",
    "libgmp.so",
    "libgpg-error.so",
    "libgcrypt.so",
    "libcom_err.so",
    "libkeyutils.so",
    "libkrb5",
    "libk5crypto",
    "libgssapi_krb5",
) + HOST_ABI_EXCLUDE_PREFIXES

def is_protected_bundled_lib(name: str) -> bool:
    if (qt_lib_dir / name).exists():
        return True
    if name.startswith("libjanus-") or name.startswith("libonnxruntime"):
        return True
    return False

# Prune any host-ABI / excludelist libraries deployed by linuxdeploy before scanning ldd closure
if lib_dest.is_dir():
    for entry in sorted(lib_dest.iterdir()):
        name = entry.name
        if is_protected_bundled_lib(name):
            continue
        if any(name.startswith(pref) for pref in HOST_ABI_EXCLUDE_PREFIXES):
            entry.unlink(missing_ok=True)
    for entry in sorted(lib_dest.iterdir()):
        if entry.is_symlink() and not entry.exists():
            entry.unlink(missing_ok=True)

env = os.environ.copy()
ld_parts = [str(lib_dest), str(qt_lib_dir), str(build_bin_dir)]
if env.get("LD_LIBRARY_PATH"):
    ld_parts.append(env["LD_LIBRARY_PATH"])
env["LD_LIBRARY_PATH"] = ":".join(ld_parts)

elf_magic = b"\x7fELF"

def is_elf(path: Path) -> bool:
    if path.is_symlink() or not path.is_file():
        return False
    try:
        with path.open("rb") as fh:
            return fh.read(4) == elf_magic
    except OSError:
        return False

def should_exclude(lib_name: str) -> bool:
    return any(lib_name.startswith(pref) for pref in EXCLUDE_PREFIXES)

def copy_lib_with_links(src_resolved: Path, soname_hint: str, extra_dir: Path | None) -> list[Path]:
    copied: list[Path] = []
    if not src_resolved.exists():
        return copied
    target_dst = lib_dest / src_resolved.name
    if not target_dst.exists():
        shutil.copy2(src_resolved, target_dst)
        os.chmod(target_dst, 0o755)
        copied.append(target_dst)
    names_to_link = {soname_hint}
    search_dirs = [src_resolved.parent]
    if extra_dir and extra_dir != src_resolved.parent:
        search_dirs.append(extra_dir)
    for sdir in search_dirs:
        if not sdir.is_dir():
            continue
        for cand in sdir.iterdir():
            if cand.is_symlink():
                try:
                    if cand.resolve() == src_resolved:
                        names_to_link.add(cand.name)
                except OSError:
                    continue
    for link_name in sorted(names_to_link):
        if not link_name or link_name == src_resolved.name:
            continue
        dst_link = lib_dest / link_name
        if not dst_link.exists() and not dst_link.is_symlink():
            dst_link.symlink_to(src_resolved.name)
    return copied

queue: deque[Path] = deque()
for root in (bin_dest, lib_dest, qtplugins_dest):
    for p in sorted(root.rglob("*")):
        if is_elf(p):
            queue.append(p)

scanned: set[Path] = set()
line_re = re.compile(r"^\s*(\S+)\s+=>\s+(\S+)\s+\(0x[0-9a-fA-F]+\)")

while queue:
    elf = queue.popleft()
    if elf in scanned:
        continue
    scanned.add(elf)
    proc = subprocess.run(["ldd", str(elf)], env=env, capture_output=True, text=True, check=False)
    for line in proc.stdout.splitlines():
        m = line_re.match(line)
        if not m:
            continue
        lib_name, resolved_str = m.group(1), m.group(2)
        if resolved_str in ("not", "found"):
            continue
        resolved = Path(resolved_str)
        try:
            real = resolved.resolve()
        except OSError:
            continue
        is_qt_lib = (real.parent == qt_lib_dir or str(resolved).startswith(str(qt_lib_dir) + "/"))
        if not is_qt_lib:
            if should_exclude(lib_name) or should_exclude(real.name):
                continue
        for new_lib in copy_lib_with_links(real, lib_name, qt_lib_dir if is_qt_lib else None):
            if new_lib not in scanned:
                queue.append(new_lib)
PYEOF

# Write qt.conf and custom AppRun after linuxdeploy (remove any symlinks created by linuxdeploy first)
rm -f \
  "${APPDIR}/usr/bin/qt.conf" \
  "${APPDIR}/AppRun" \
  "${APPDIR}/com.janus.JanusPic.desktop" \
  "${APPDIR}/com.janus.JanusPic.png" \
  "${APPDIR}/.DirIcon"

cat > "${APPDIR}/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
Translations = bin/translations
EOF

cat > "${APPDIR}/AppRun" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
APPDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export QT_PLUGIN_PATH="${APPDIR}/usr/plugins"
export JANUS_AI_WORKER_PATH="${APPDIR}/usr/bin/JanusAiWorker"
export XDG_DATA_DIRS="${APPDIR}/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
exec "${APPDIR}/usr/bin/JanusPic" "$@"
EOF
chmod 0755 "${APPDIR}/AppRun"

cp -f "${DESKTOP_FILE}" "${APPDIR}/com.janus.JanusPic.desktop"
cp -f "${ICON_FILE}" "${APPDIR}/com.janus.JanusPic.png"
ln -sfn "com.janus.JanusPic.png" "${APPDIR}/.DirIcon"

# Enforce exact RPATHs across AppDir ELFs
for exe in "${APPDIR}/usr/bin/JanusPic" "${APPDIR}/usr/bin/JanusAiWorker"; do
  chmod 0755 "${exe}" || true
  patchelf --set-rpath '$ORIGIN/../lib:$ORIGIN' "${exe}"
done

while IFS= read -r -d '' pso; do
  if [[ -f "${pso}" && ! -L "${pso}" ]]; then
    chmod 0755 "${pso}" || true
    patchelf --set-rpath '$ORIGIN/../../../lib:$ORIGIN/../..:$ORIGIN' "${pso}"
  fi
done < <(find "${APPDIR}/usr/bin/plugins" -type f -name "*.so*" -print0)

for slib in "${APPDIR}/usr/lib"/*.so*; do
  if [[ -f "${slib}" && ! -L "${slib}" ]]; then
    chmod 0755 "${slib}" || true
    patchelf --set-rpath '$ORIGIN' "${slib}"
  fi
done

while IFS= read -r -d '' qplug; do
  if [[ -f "${qplug}" && ! -L "${qplug}" ]]; then
    chmod 0755 "${qplug}" || true
    patchelf --set-rpath '$ORIGIN/../../lib:$ORIGIN/../..:$ORIGIN' "${qplug}"
  fi
done < <(find "${APPDIR}/usr/plugins" -type f -name "*.so*" -print0)

# Strict readelf -d + ldd scan across every ELF in AppDir
python3 -B - "${APPDIR}" <<'PYEOF'
import os
import subprocess
import sys
from pathlib import Path

appdir = Path(sys.argv[1])
lib_dir = appdir / "usr" / "lib"
elf_magic = b"\x7fELF"
bad_patterns = ("/home/", "/Users/", "/opt/")

env = os.environ.copy()
env["LD_LIBRARY_PATH"] = str(lib_dir)

checked = 0
rpath_leaks = []
missing_deps = []

for p in sorted(appdir.rglob("*")):
    if p.is_symlink() or not p.is_file():
        continue
    try:
        with p.open("rb") as fh:
            if fh.read(4) != elf_magic:
                continue
    except OSError:
        continue
    checked += 1
    rel = p.relative_to(appdir).as_posix()
    rd = subprocess.run(["readelf", "-d", str(p)], capture_output=True, text=True, check=True)
    for line in rd.stdout.splitlines():
        if any(pat in line for pat in bad_patterns):
            rpath_leaks.append(f"{rel}: {line.strip()}")
    ld = subprocess.run(["ldd", str(p)], env=env, capture_output=True, text=True, check=False)
    for line in ld.stdout.splitlines():
        if "not found" in line:
            missing_deps.append(f"{rel}: {line.strip()}")

if checked == 0:
    sys.stderr.write("Error: No ELF binaries found in AppDir\n")
    sys.exit(1)
if rpath_leaks:
    sys.stderr.write("Error: Non-relocatable RPATH/RUNPATH detected in AppDir:\n")
    for item in rpath_leaks[:20]:
        sys.stderr.write(f"  - {item}\n")
    sys.exit(1)
if missing_deps:
    sys.stderr.write("Error: Unresolved shared library dependencies in AppDir:\n")
    for item in missing_deps[:20]:
        sys.stderr.write(f"  - {item}\n")
    sys.exit(1)
print(f"AppDir ELF readelf/ldd scan clean ({checked} binaries checked, 0 leaks, 0 missing)")
PYEOF

APPIMAGE_PATH="${OUTPUT_DIR}/JanusPic-${VERSION}-linux-${ARCH}.AppImage"
rm -f "${APPIMAGE_PATH}"
appimagetool --no-appstream "${APPDIR}" "${APPIMAGE_PATH}"
chmod 0755 "${APPIMAGE_PATH}"

APPIMAGE_SIZE="$(stat -c%s "${APPIMAGE_PATH}")"
if [[ "${APPIMAGE_SIZE}" -le 0 || "${APPIMAGE_SIZE}" -gt "${MAX_ARTIFACT_BYTES}" ]]; then
  echo "Error: ${APPIMAGE_PATH} size (${APPIMAGE_SIZE} bytes) exceeds 512 MiB limit" >&2
  exit 1
fi

if [[ -n "${CMS_CERT}" && -n "${CMS_KEY}" ]]; then
  OPENSSL_BIN="$(python3 -B -c '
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
  CMS_CMD=("${OPENSSL_BIN}" cms -sign -binary -in "${APPIMAGE_PATH}" -signer "${CMS_CERT}" -inkey "${CMS_KEY}" -outform DER -md sha256 -out "${APPIMAGE_PATH}.p7s")
  if [[ -n "${CMS_CA_CERT}" && -f "${CMS_CA_CERT}" ]]; then
    CMS_CMD+=(-certfile "${CMS_CA_CERT}")
  fi
  "${CMS_CMD[@]}"
fi

echo "Created AppImage: ${APPIMAGE_PATH} (${APPIMAGE_SIZE} bytes)"
