#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

MAX_ARTIFACT_BYTES=$((512 * 1024 * 1024))

usage() {
  cat <<'EOF'
Usage: build-deb.sh --build-dir <dir> [--output-dir <dir>] [options]

Options:
  --build-dir <dir>     CMake build directory containing bin/JanusPic (default: build/linux-<arch>-release)
  --output-dir <dir>    Output directory for .deb package (default: <repo>/dist)
  --version <x.y.z>     Release version (default: parsed from CMakeLists.txt)
  --arch <amd64|arm64>  Debian architecture (default: auto-detected)
  --qt-root <path>      Qt 6 Linux install root (default: auto-detected from CMakeCache or $JANUS_QT_ROOT)
  --cms-cert <path>     Signing certificate PEM for optional .p7s detached CMS output
  --cms-key <path>      Signing private key PEM for optional .p7s detached CMS output
  --cms-ca-cert <path>  Optional CA chain PEM passed via -certfile during CMS signing
  -h, --help            Show this help message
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
  echo "Error: build-deb.sh must be run on Linux." >&2
  exit 1
fi

for tool in dpkg-deb patchelf readelf ldd python3; do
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
  if command -v dpkg >/dev/null 2>&1; then
    ARCH="$(dpkg --print-architecture)"
  else
    case "$(uname -m)" in
      x86_64|amd64) ARCH="amd64" ;;
      aarch64|arm64) ARCH="arm64" ;;
      *) echo "Error: Unsupported Linux architecture: $(uname -m)" >&2; exit 1 ;;
    esac
  fi
fi
case "${ARCH}" in
  x86_64|x64|amd64) ARCH="amd64" ;;
  aarch64|arm64) ARCH="arm64" ;;
  *) echo "Error: --arch must be amd64 or arm64, got: ${ARCH}" >&2; exit 2 ;;
esac

if [[ -z "${BUILD_DIR}" ]]; then
  if [[ "${ARCH}" == "arm64" ]]; then
    BUILD_DIR="${REPO_ROOT}/build/linux-arm64-release"
  else
    BUILD_DIR="${REPO_ROOT}/build/linux-x64-release"
  fi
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

# Verify build output completeness before staging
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

TMP_ROOT="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/janus-deb.XXXXXX")"
cleanup() {
  rm -rf "${TMP_ROOT}"
}
trap cleanup EXIT

DEB_STAGE="${TMP_ROOT}/pkg"
LIB_DEST="${DEB_STAGE}/usr/lib/januspic"
QTPLUGINS_DEST="${LIB_DEST}/qtplugins"
TRANS_DEST="${LIB_DEST}/translations"
DOC_DEST="${DEB_STAGE}/usr/share/doc/januspic"

mkdir -p \
  "${DEB_STAGE}/DEBIAN" \
  "${DEB_STAGE}/usr/bin" \
  "${LIB_DEST}/plugins" \
  "${QTPLUGINS_DEST}" \
  "${TRANS_DEST}" \
  "${DEB_STAGE}/usr/share/applications" \
  "${DEB_STAGE}/usr/share/mime/packages" \
  "${DEB_STAGE}/usr/share/icons/hicolor/256x256/apps" \
  "${DOC_DEST}/licenses/snow-apps" \
  "${DOC_DEST}/licenses/multimedia" \
  "${DOC_DEST}/licenses/ai"

# Stage core executables, Janus shared libs, optional ORT runtime, and plugins
cp -a "${BIN_DIR}/JanusPic" "${LIB_DEST}/JanusPic"
cp -a "${BIN_DIR}/JanusAiWorker" "${LIB_DEST}/JanusAiWorker"
chmod 0755 "${LIB_DEST}/JanusPic" "${LIB_DEST}/JanusAiWorker"

for jlib in "${BIN_DIR}"/libjanus-*.so*; do
  [[ -e "${jlib}" ]] || continue
  cp -a "${jlib}" "${LIB_DEST}/"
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
  if [[ "${ARCH}" == "arm64" ]]; then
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
      if [[ ! -e "${LIB_DEST}/${ort_name}" ]]; then
        cp -a "${ort_lib}" "${LIB_DEST}/${ort_name}"
      fi
    done < <(find "${ort_dir}" -maxdepth 1 -name "libonnxruntime*.so*" -print0 2>/dev/null)
  fi
done

while IFS= read -r -d '' pdir; do
  pid="$(basename "${pdir}")"
  mkdir -p "${LIB_DEST}/plugins/${pid}"
  cp -a "${pdir}/." "${LIB_DEST}/plugins/${pid}/"
done < <(find "${BIN_DIR}/plugins" -mindepth 1 -maxdepth 1 -type d -print0)

# Stage Qt plugins (excluding non-SQLite database drivers)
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
    mkdir -p "${QTPLUGINS_DEST}/${cat}"
    while IFS= read -r -d '' qplug; do
      qname="$(basename "${qplug}")"
      case "${qname}" in
        *.debug|libqsqlibase.so|libqsqlmimer.so|libqsqlmysql.so|libqsqloci.so|libqsqlodbc.so|libqsqlpsql.so)
          continue ;;
      esac
      cp -a "${qplug}" "${QTPLUGINS_DEST}/${cat}/${qname}"
    done < <(find "${QT_ROOT}/plugins/${cat}" -maxdepth 1 \( -type f -o -type l \) -name "*.so*" -print0)
  fi
done

if [[ ! -e "${QTPLUGINS_DEST}/platforms/libqxcb.so" || ! -e "${QTPLUGINS_DEST}/platforms/libqoffscreen.so" ]]; then
  echo "Error: Missing required Qt platform plugins (libqxcb.so / libqoffscreen.so) from ${QT_ROOT}/plugins/platforms" >&2
  exit 1
fi
if [[ ! -e "${QTPLUGINS_DEST}/sqldrivers/libqsqlite.so" ]]; then
  echo "Error: Missing required Qt SQLite plugin (libqsqlite.so) from ${QT_ROOT}/plugins/sqldrivers" >&2
  exit 1
fi

# Stage Qt translations
for qm in qt_zh_CN.qm qtbase_zh_CN.qm; do
  if [[ -f "${QT_ROOT}/translations/${qm}" ]]; then
    cp -f "${QT_ROOT}/translations/${qm}" "${TRANS_DEST}/${qm}"
  fi
done
if [[ -d "${BIN_DIR}/translations" ]]; then
  while IFS= read -r -d '' qm_file; do
    cp -f "${qm_file}" "${TRANS_DEST}/"
  done < <(find "${BIN_DIR}/translations" -maxdepth 1 -type f -name "*.qm" -print0 2>/dev/null)
fi
if [[ "$(find "${TRANS_DEST}" -type f -name "*.qm" | wc -l | tr -d ' ')" -lt 1 ]]; then
  echo "Error: No translation .qm files staged in ${TRANS_DEST}" >&2
  exit 1
fi

# Compute recursive ldd closure for all libraries under QT_ROOT/lib
python3 -B - "${QT_ROOT}/lib" "${LIB_DEST}" "${QTPLUGINS_DEST}" "${BIN_DIR}" <<'PYEOF'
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
bin_dir = Path(sys.argv[4]).resolve()

env = os.environ.copy()
ld_parts = [str(lib_dest), str(qt_lib_dir), str(bin_dir)]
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

def copy_qt_lib_with_links(src_resolved: Path, soname_hint: str) -> list[Path]:
    copied: list[Path] = []
    if not src_resolved.exists():
        return copied
    # Copy real target file
    target_dst = lib_dest / src_resolved.name
    if not target_dst.exists():
        shutil.copy2(src_resolved, target_dst)
        os.chmod(target_dst, 0o755)
        copied.append(target_dst)
    # Preserve all symlinks in qt_lib_dir pointing to this library, plus soname_hint
    names_to_link = {soname_hint}
    for cand in qt_lib_dir.iterdir():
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
for root in (lib_dest, qtplugins_dest):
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
        if real.parent == qt_lib_dir or str(resolved).startswith(str(qt_lib_dir) + "/"):
            for new_lib in copy_qt_lib_with_links(real, lib_name):
                if new_lib not in scanned:
                    queue.append(new_lib)
PYEOF

# Write qt.conf using non-colliding qtplugins directory (relative Prefix = . works both installed and extracted)
cat > "${LIB_DEST}/qt.conf" <<'EOF'
[Paths]
Prefix = .
Plugins = qtplugins
Translations = translations
EOF

# Symlink /usr/bin/januspic -> ../lib/januspic/JanusPic
ln -sfn "../lib/januspic/JanusPic" "${DEB_STAGE}/usr/bin/januspic"

# Stage desktop, MIME, icon, and verified non-empty license files
python3 -B - "${REPO_ROOT}/app/resources/com.janus.JanusPic.desktop.in" "${DEB_STAGE}/usr/share/applications/com.janus.JanusPic.desktop" <<'PYEOF'
import pathlib, sys
src = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
dst = src.replace("@JANUS_DESKTOP_EXEC@", "januspic").replace("@JANUS_DESKTOP_TRYEXEC@", "januspic")
pathlib.Path(sys.argv[2]).write_text(dst, encoding="utf-8", newline="\n")
PYEOF
if command -v desktop-file-validate >/dev/null 2>&1; then
  desktop-file-validate "${DEB_STAGE}/usr/share/applications/com.janus.JanusPic.desktop"
fi

cp -f "${REPO_ROOT}/app/resources/januspic-mime.xml" "${DEB_STAGE}/usr/share/mime/packages/januspic.xml"
cp -f "${REPO_ROOT}/ui/resources/brand/logo-metal.png" "${DEB_STAGE}/usr/share/icons/hicolor/256x256/apps/com.janus.JanusPic.png"

cp -f "${REPO_ROOT}/LICENSE" "${DOC_DEST}/LICENSE"
cp -f "${REPO_ROOT}/LICENSING.md" "${DOC_DEST}/LICENSING.md"
cp -f "${REPO_ROOT}/LICENSE" "${DOC_DEST}/copyright"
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

# Strip non-relocatable RPATHs and rewrite strictly to $ORIGIN / $ORIGIN/../..:$ORIGIN
for item in "${LIB_DEST}/JanusPic" "${LIB_DEST}/JanusAiWorker" "${LIB_DEST}"/*.so*; do
  if [[ -f "${item}" && ! -L "${item}" ]]; then
    chmod 0755 "${item}" || true
    patchelf --set-rpath '$ORIGIN' "${item}"
  fi
done

while IFS= read -r -d '' plug; do
  if [[ -f "${plug}" && ! -L "${plug}" ]]; then
    chmod 0755 "${plug}" || true
    patchelf --set-rpath '$ORIGIN/../..:$ORIGIN' "${plug}"
  fi
done < <(find "${LIB_DEST}/plugins" "${QTPLUGINS_DEST}" -type f -name "*.so*" -print0)

# Strict ELF readelf -d + ldd hygiene scan
python3 -B - "${DEB_STAGE}" "${LIB_DEST}" <<'PYEOF'
import os
import re
import subprocess
import sys
from pathlib import Path

stage = Path(sys.argv[1])
lib_dest = Path(sys.argv[2])
elf_magic = b"\x7fELF"
bad_patterns = ("/home/", "/Users/", "/opt/")

env = os.environ.copy()
env["LD_LIBRARY_PATH"] = str(lib_dest)

checked = 0
rpath_leaks = []
missing_deps = []

for p in sorted(stage.rglob("*")):
    if p.is_symlink() or not p.is_file():
        continue
    try:
        with p.open("rb") as fh:
            if fh.read(4) != elf_magic:
                continue
    except OSError:
        continue
    checked += 1
    rel = p.relative_to(stage).as_posix()
    rd = subprocess.run(["readelf", "-d", str(p)], capture_output=True, text=True, check=True)
    for line in rd.stdout.splitlines():
        if any(pat in line for pat in bad_patterns):
            rpath_leaks.append(f"{rel}: {line.strip()}")
    ld = subprocess.run(["ldd", str(p)], env=env, capture_output=True, text=True, check=False)
    for line in ld.stdout.splitlines():
        if "not found" in line:
            missing_deps.append(f"{rel}: {line.strip()}")

if checked == 0:
    sys.stderr.write("Error: No ELF binaries found in .deb stage\n")
    sys.exit(1)
if rpath_leaks:
    sys.stderr.write("Error: Non-relocatable RPATH/RUNPATH detected in .deb stage:\n")
    for item in rpath_leaks[:20]:
        sys.stderr.write(f"  - {item}\n")
    sys.exit(1)
if missing_deps:
    sys.stderr.write("Error: Unresolved shared library dependencies in .deb stage:\n")
    for item in missing_deps[:20]:
        sys.stderr.write(f"  - {item}\n")
    sys.exit(1)
print(f"DEB ELF readelf/ldd scan clean ({checked} binaries checked, 0 leaks, 0 missing)")
PYEOF

# Generate DEBIAN/control, postinst, postrm
INSTALLED_SIZE="$(du -sk "${DEB_STAGE}/usr" | awk '{print $1}')"
DEPENDS_STR="libc6, libstdc++6, libgcc-s1, libx11-6, libxcb1, libxkbcommon0, libxkbcommon-x11-0, libwayland-client0, libwayland-cursor0, libwayland-egl1, libgl1, libegl1, libvulkan1, libcups2t6 | libcups2, libdbus-1-3, libfontconfig1, libfreetype6, libglib2.0-0, zlib1g, libssl3t64 | libssl3, shared-mime-info, desktop-file-utils"

if command -v dpkg-shlibdeps >/dev/null 2>&1; then
  SHLIB_WORK="${TMP_ROOT}/shlib"
  mkdir -p "${SHLIB_WORK}/debian"
  cat > "${SHLIB_WORK}/debian/control" <<'EOF'
Source: januspic
Section: graphics
Priority: optional
Maintainer: JanusPic Maintainers <maintainers@janus.local>

Package: januspic
Architecture: any
Description: Fast cross-platform image viewer and editor
EOF
  SHLIB_TARGETS=()
  while IFS= read -r -d '' elf_target; do
    SHLIB_TARGETS+=("${elf_target}")
  done < <(python3 -B - "${LIB_DEST}" <<'PYEOF'
import sys
from pathlib import Path

lib_dest = Path(sys.argv[1])
for p in sorted(lib_dest.rglob("*")):
    if p.is_symlink() or not p.is_file():
        continue
    try:
        with p.open("rb") as fh:
            if fh.read(4) == b"\x7fELF":
                sys.stdout.buffer.write(str(p).encode("utf-8") + b"\0")
    except OSError:
        continue
PYEOF
)
  pushd "${SHLIB_WORK}" >/dev/null
  if [[ ${#SHLIB_TARGETS[@]} -gt 0 ]]; then
    SHLIB_OUT="$(dpkg-shlibdeps -O -l"${LIB_DEST}" --ignore-missing-info "${SHLIB_TARGETS[@]}" 2>/dev/null || true)"
  else
    SHLIB_OUT=""
  fi
  popd >/dev/null
  PARSED_DEPS="${SHLIB_OUT#shlibs:Depends=}"
  if [[ -n "${PARSED_DEPS}" && "${PARSED_DEPS}" != "${SHLIB_OUT}" ]]; then
    DEPENDS_STR="${PARSED_DEPS}, shared-mime-info, desktop-file-utils"
  fi
fi

python3 -B - "${SCRIPT_DIR}/deb/control" "${DEB_STAGE}/DEBIAN/control" "${VERSION}" "${ARCH}" "${INSTALLED_SIZE}" "${DEPENDS_STR}" <<'PYEOF'
import pathlib, sys
tmpl = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
out = (
    tmpl.replace("@VERSION@", sys.argv[3])
    .replace("@ARCH@", sys.argv[4])
    .replace("@INSTALLED_SIZE@", sys.argv[5])
    .replace("@DEPENDS@", sys.argv[6])
)
pathlib.Path(sys.argv[2]).write_text(out, encoding="utf-8", newline="\n")
PYEOF

cp -f "${SCRIPT_DIR}/deb/postinst" "${DEB_STAGE}/DEBIAN/postinst"
cp -f "${SCRIPT_DIR}/deb/postrm" "${DEB_STAGE}/DEBIAN/postrm"
chmod 0755 "${DEB_STAGE}/DEBIAN/postinst" "${DEB_STAGE}/DEBIAN/postrm"
chmod 0644 "${DEB_STAGE}/DEBIAN/control"

DEB_PATH="${OUTPUT_DIR}/JanusPic-${VERSION}-linux-${ARCH}.deb"
rm -f "${DEB_PATH}"
dpkg-deb --root-owner-group --build "${DEB_STAGE}" "${DEB_PATH}"

dpkg-deb -I "${DEB_PATH}" >/dev/null
dpkg-deb -c "${DEB_PATH}" >/dev/null

DEB_SIZE="$(stat -c%s "${DEB_PATH}")"
if [[ "${DEB_SIZE}" -le 0 || "${DEB_SIZE}" -gt "${MAX_ARTIFACT_BYTES}" ]]; then
  echo "Error: ${DEB_PATH} size (${DEB_SIZE} bytes) exceeds 512 MiB limit" >&2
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
  CMS_CMD=("${OPENSSL_BIN}" cms -sign -binary -in "${DEB_PATH}" -signer "${CMS_CERT}" -inkey "${CMS_KEY}" -outform DER -md sha256 -out "${DEB_PATH}.p7s")
  if [[ -n "${CMS_CA_CERT}" && -f "${CMS_CA_CERT}" ]]; then
    CMS_CMD+=(-certfile "${CMS_CA_CERT}")
  fi
  "${CMS_CMD[@]}"
fi

echo "Created DEB: ${DEB_PATH} (${DEB_SIZE} bytes)"
