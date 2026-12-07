"""Remote WSL & macOS SSH execution adapter for JanusPic E2E suite."""

from __future__ import annotations

from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import shlex
import subprocess
from typing import Any, Dict, List, Optional, Tuple


@dataclass(frozen=True)
class RemoteTarget:
    env_name: str
    transport: str  # "wsl" or "ssh"
    host: str
    ssh_key: Optional[str]
    default_repo_dir: str
    prepend_path: str
    extra_env: Tuple[Tuple[str, str], ...] = field(default_factory=tuple)


DEFAULT_REMOTE_TARGETS: Dict[str, RemoteTarget] = {
    "linux": RemoteTarget(
        env_name="linux",
        transport="wsl",
        host=os.environ.get("JANUS_WSL_DISTRO", "Ubuntu-24.04"),
        ssh_key=None,
        default_repo_dir="~/Code/JanusPic",
        prepend_path="$HOME/.ashterm-tools/bin:$HOME/.local/bin",
        extra_env=(
            ("JANUS_QT_ROOT", "$HOME/Qt/6.10.1/gcc_64"),
            ("QT_ROOT_DIR", "$HOME/Qt/6.10.1/gcc_64"),
        ),
    ),
    "macos-x64": RemoteTarget(
        env_name="macos-x64",
        transport="ssh",
        host="zhongshiqiu@192.168.1.6",
        ssh_key="~/.ssh/keyde",
        default_repo_dir="~/Code/JanusPic",
        prepend_path="$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin",
        extra_env=(
            ("CMAKE_PREFIX_PATH", "$HOME/janus-deps"),
            ("PKG_CONFIG_PATH", "$HOME/janus-deps/lib/pkgconfig"),
            ("OPENSSL_ROOT_DIR", "$HOME/janus-deps"),
            ("JANUS_QT_ROOT", "$HOME/Qt/6.10.1/macos"),
            ("QT_ROOT_DIR", "$HOME/Qt/6.10.1/macos"),
        ),
    ),
    "macos-arm64": RemoteTarget(
        env_name="macos-arm64",
        transport="ssh",
        host="cbzw033@10.10.10.3",
        ssh_key="~/.ssh/keyde",
        default_repo_dir="~/Code/JanusPic",
        prepend_path="$HOME/homebrew/bin:$HOME/homebrew/opt/libarchive/bin:$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin",
        extra_env=(
            ("CMAKE_PREFIX_PATH", "$HOME/homebrew;$HOME/homebrew/opt/libarchive;$HOME/janus-deps"),
            ("PKG_CONFIG_PATH", "$HOME/homebrew/lib/pkgconfig:$HOME/homebrew/opt/libarchive/lib/pkgconfig:$HOME/janus-deps/lib/pkgconfig"),
            ("OPENSSL_ROOT_DIR", "$HOME/janus-deps"),
            ("JANUS_QT_ROOT", "$HOME/Qt/6.10.1/macos"),
            ("QT_ROOT_DIR", "$HOME/Qt/6.10.1/macos"),
        ),
    ),
}


def build_remote_shell_command(
    target: RemoteTarget,
    tiers: str,
    strict: bool,
    remote_repo_dir: Optional[str] = None,
    build_dir: Optional[str] = None,
    feature: Optional[str] = None,
    case_id: Optional[str] = None,
) -> str:
    """Build POSIX shell command preserving $HOME expansion for remote PATH."""
    repo_dir = remote_repo_dir or target.default_repo_dir
    # Expand leading ~/ safely in shell while keeping remaining characters quoted.
    if repo_dir.startswith("~/"):
        repo_expr = '"$HOME"/' + shlex.quote(repo_dir[2:])
    elif repo_dir == "~":
        repo_expr = '"$HOME"'
    else:
        repo_expr = shlex.quote(repo_dir)

    py_args: List[str] = [
        "python3",
        "-B",
        "scripts/e2e_cross_platform/run_e2e.py",
        "--tier",
        tiers,
        "--env",
        target.env_name,
        "--json-stdout",
    ]
    if strict:
        py_args.append("--strict")
    if build_dir:
        py_args.extend(["--build-dir", str(build_dir)])
    if feature:
        py_args.extend(["--feature", feature])
    if case_id:
        py_args.extend(["--case-id", case_id])

    quoted_cmd = " ".join(shlex.quote(arg) for arg in py_args)
    exports = [f'PATH="{target.prepend_path}:$PATH"']
    for k, v in target.extra_env:
        exports.append(f'{k}="{v}"')
    env_export = "export " + " ".join(exports)

    if target.transport == "wsl":
        # Strip Windows /mnt/* entries from WSL PATH so CMake never resolves Windows Qt/tools.
        strip_mnt = (
            '_janus_clean_path=""; '
            'IFS=":" read -ra _janus_parts <<< "$PATH"; '
            'for _p in "${_janus_parts[@]}"; do '
            'case "$_p" in ""|/mnt/*) continue ;; esac; '
            '_janus_clean_path="${_janus_clean_path:+${_janus_clean_path}:}${_p}"; '
            'done; '
            'PATH="$_janus_clean_path"; '
        )
        return f"{strip_mnt}{env_export} && cd {repo_expr} && {quoted_cmd}"

    return f"{env_export} && cd {repo_expr} && {quoted_cmd}"


def _resolve_ssh_key(ssh_key: Optional[str]) -> Optional[str]:
    if not ssh_key:
        return None
    expanded = os.path.expanduser(ssh_key)
    return expanded


def dispatch_remote_run(
    env_name: str,
    tiers: str = "all",
    strict: bool = False,
    remote_repo_dir: Optional[str] = None,
    build_dir: Optional[str] = None,
    feature: Optional[str] = None,
    case_id: Optional[str] = None,
    timeout_sec: int = 1800,
) -> Dict[str, Any]:
    """Execute run_e2e.py on WSL or macOS SSH host and return parsed JSON report."""
    if env_name not in DEFAULT_REMOTE_TARGETS:
        raise ValueError(f"Unsupported remote env: {env_name}")
    target = DEFAULT_REMOTE_TARGETS[env_name]
    shell_cmd = build_remote_shell_command(
        target=target,
        tiers=tiers,
        strict=strict,
        remote_repo_dir=remote_repo_dir,
        build_dir=build_dir,
        feature=feature,
        case_id=case_id,
    )

    if target.transport == "wsl":
        cmd = ["wsl", "-d", target.host, "--exec", "bash", "-lc", shell_cmd]
    else:
        cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10"]
        key_path = _resolve_ssh_key(target.ssh_key)
        if key_path and Path(key_path).exists():
            cmd.extend(["-i", key_path])
        cmd.extend([target.host, f"bash -lc {shlex.quote(shell_cmd)}"])

    proc = subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout_sec,
    )

    stdout = proc.stdout.strip()
    stderr = proc.stderr.strip()
    parsed: Optional[Dict[str, Any]] = None
    if stdout:
        # Look for last JSON object in stdout in case remote banner printed earlier.
        idx = stdout.find("{")
        while idx != -1:
            candidate = stdout[idx:]
            try:
                parsed = json.loads(candidate)
                break
            except json.JSONDecodeError:
                idx = stdout.find("{", idx + 1)

    if parsed is None:
        return {
            "schema": 1,
            "env": env_name,
            "harmony_device_verified": False,
            "remote_returncode": proc.returncode,
            "remote_error": (
                f"Remote execution on {env_name} ({target.host}) failed without JSON output "
                f"(rc={proc.returncode}): {stderr or stdout or 'no output'}"
            ),
            "cases": [],
        }

    parsed["remote_returncode"] = proc.returncode
    if stderr:
        parsed["remote_stderr"] = stderr[:2000]
    return parsed
