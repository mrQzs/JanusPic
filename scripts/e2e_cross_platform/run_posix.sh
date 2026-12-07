#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

if command -v python3 >/dev/null 2>&1; then
    PY_BIN="python3"
elif command -v python >/dev/null 2>&1; then
    PY_BIN="python"
else
    echo "Error: python3/python not found on PATH" >&2
    exit 2
fi

UNAME_S="$(uname -s)"
UNAME_M="$(uname -m)"
if [[ "${UNAME_S}" == "Darwin" ]]; then
    if [[ "${UNAME_M}" == "arm64" || "${UNAME_M}" == "aarch64" ]]; then
        export PATH="$HOME/homebrew/bin:$HOME/homebrew/opt/libarchive/bin:$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
        export CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/homebrew;$HOME/homebrew/opt/libarchive;$HOME/janus-deps}"
        export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:-$HOME/homebrew/lib/pkgconfig:$HOME/homebrew/opt/libarchive/lib/pkgconfig:$HOME/janus-deps/lib/pkgconfig}"
    else
        export PATH="$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin:/usr/local/bin:$PATH"
        export CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/janus-deps}"
        export PKG_CONFIG_PATH="${PKG_CONFIG_PATH:-$HOME/janus-deps/lib/pkgconfig}"
    fi
    export OPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-$HOME/janus-deps}"
    export JANUS_QT_ROOT="${JANUS_QT_ROOT:-$HOME/Qt/6.10.1/macos}"
    export QT_ROOT_DIR="${QT_ROOT_DIR:-${JANUS_QT_ROOT}}"
else
    export PATH="$HOME/.ashterm-tools/bin:$HOME/.local/bin:/usr/local/bin:$PATH"
    export JANUS_QT_ROOT="${JANUS_QT_ROOT:-$HOME/Qt/6.10.1/gcc_64}"
    export QT_ROOT_DIR="${QT_ROOT_DIR:-${JANUS_QT_ROOT}}"
fi
exec "${PY_BIN}" -B "${SCRIPT_DIR}/run_e2e.py" --repo-root "${REPO_ROOT}" "$@"
