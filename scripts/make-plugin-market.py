#!/usr/bin/env python3
"""Package, sign, and verify JanusPic .jplug plugin bundles and catalogs."""

from __future__ import annotations

import argparse
import base64
import datetime
import hashlib
import json
import os
import platform as py_platform
import re
import shutil
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

MIB = 1024 * 1024
MAX_JPLUG_BYTES = 64 * MIB
MAX_P7S_BYTES = 1 * MIB
MAX_CATALOG_BYTES = 1 * MIB
MAX_FILES_PER_PACKAGE = 128
MAX_DIRS_PER_PACKAGE = 256
MAX_FILE_BYTES = 32 * MIB
MAX_DECODED_BYTES = 48 * MIB
MAX_PATH_LEN = 220
ALLOWED_RESOURCE_EXTS = {
    ".json", ".txt", ".md", ".png", ".jpg", ".jpeg", ".svg",
    ".webp", ".qm", ".qss", ".ttf", ".otf", ".icc", ".icm",
}
ID_RE = re.compile(r"^[a-z][a-z0-9]*(?:\.[a-z0-9][a-z0-9-]*)+$")
VERSION_RE = re.compile(r"^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$")
SHA256_RE = re.compile(r"^[a-f0-9]{64}$")
SEGMENT_RE = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9_.-]*$")
RESERVED_RE = re.compile(r"^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)", re.IGNORECASE)


def find_openssl_cli() -> Optional[Path]:
    env_bin = os.environ.get("JANUS_OPENSSL_BIN", "").strip()
    if env_bin and Path(env_bin).is_file():
        return Path(env_bin)
    candidates = [
        Path.home() / "janus-deps" / "bin" / "openssl",
        Path.home() / "homebrew" / "opt" / "openssl@3" / "bin" / "openssl",
        Path("/opt/homebrew/opt/openssl@3/bin/openssl"),
        Path("/usr/local/opt/openssl@3/bin/openssl"),
    ]
    for cand in candidates:
        if cand.is_file():
            return cand
    found = shutil.which("openssl")
    if found:
        return Path(found)
    if os.name == "nt":
        for win_cand in (
            Path("C:/Program Files/Git/usr/bin/openssl.exe"),
            Path("C:/Program Files/OpenSSL-Win64/bin/openssl.exe"),
        ):
            if win_cand.is_file():
                return win_cand
    return None


def detect_host_platform() -> str:
    sys_name = py_platform.system().lower()
    arch = py_platform.machine().lower()
    is_arm64 = arch in {"arm64", "aarch64"}
    if sys_name == "windows":
        return "windows-arm64" if is_arm64 else "windows-x64"
    if sys_name == "darwin":
        return "darwin-arm64" if is_arm64 else "darwin-x64"
    if sys_name == "linux":
        return "linux-arm64" if is_arm64 else "linux-x64"
    return f"{sys_name}-{arch}"


def expected_library_name(plugin_id: str, plat: str) -> str:
    short_id = plugin_id.rsplit(".", 1)[-1]
    if plat.startswith("windows-"):
        return f"{short_id}.dll"
    if plat.startswith("darwin-"):
        return f"{short_id}.dylib"
    return f"{short_id}.so"


def is_valid_version(value: Any) -> bool:
    if not isinstance(value, str):
        return False
    if not VERSION_RE.match(value):
        return False
    return all(int(part) <= 65535 for part in value.split("."))


def is_strict_int(value: Any, minimum: int, maximum: int) -> bool:
    return type(value) is int and minimum <= value <= maximum


def assert_safe_relative_path(relative: str) -> None:
    if (
        not isinstance(relative, str)
        or not relative
        or len(relative) > MAX_PATH_LEN
        or "\\" in relative
        or relative.startswith("/")
        or relative.endswith("/")
    ):
        raise ValueError(f"Unsafe package path: {relative!r}")
    for part in relative.split("/"):
        if (
            not part
            or part in {".", ".."}
            or not SEGMENT_RE.match(part)
            or part.endswith(".")
            or RESERVED_RE.match(part)
        ):
            raise ValueError(f"Unsafe package path segment in {relative!r}")


def validate_metadata(meta: Any, expected_abi: str = "janus-plugin-2.3") -> Dict[str, Any]:
    if not isinstance(meta, dict):
        raise ValueError("Metadata must be a JSON object")
    if not is_strict_int(meta.get("manifest_version"), 1, 1):
        raise ValueError("Invalid manifest_version")
    if not is_strict_int(meta.get("tier"), 0, 7):
        raise ValueError("Invalid tier")
    if type(meta.get("lazy")) is not bool:
        raise ValueError("Invalid lazy flag")
    pid = meta.get("id")
    if not isinstance(pid, str) or len(pid) > 128 or not ID_RE.match(pid):
        raise ValueError(f"Invalid plugin id: {pid!r}")
    if not is_valid_version(meta.get("version")):
        raise ValueError(f"Invalid plugin version: {meta.get('version')!r}")
    name = meta.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 160:
        raise ValueError("Invalid plugin name")
    for field, limit in (("author", 160), ("license", 160), ("category", 80)):
        val = meta.get(field)
        if not isinstance(val, str) or len(val) > limit:
            raise ValueError(f"Invalid metadata field {field}")
    abi = meta.get("abi")
    if not isinstance(abi, str) or not abi or len(abi) > 80 or (expected_abi and abi != expected_abi):
        raise ValueError(f"Invalid or incompatible plugin ABI: {abi!r}")
    if meta.get("load_mode") != "in-process":
        raise ValueError(f"Unsupported load_mode: {meta.get('load_mode')!r}")
    for arr_field in ("permissions", "depends_on", "third_party", "ui_anchors"):
        vals = meta.get(arr_field)
        if not isinstance(vals, list) or len(vals) > 64:
            raise ValueError(f"Invalid metadata array: {arr_field}")
        for item in vals:
            if not isinstance(item, str) or not item or len(item) > 240:
                raise ValueError(f"Invalid metadata item in {arr_field}")
            if arr_field == "depends_on" and (len(item) > 128 or not ID_RE.match(item)):
                raise ValueError(f"Invalid dependency id: {item!r}")
    return meta


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def run_openssl(openssl_bin: Path, args: List[str], stdin_text: Optional[str] = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(openssl_bin), *args],
        input=stdin_text,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )


def verify_cms_detached(
    openssl_bin: Path,
    content_path: Path,
    p7s_path: Path,
    ca_cert_pem: Path,
    expected_publisher: str,
) -> None:
    if not content_path.is_file():
        raise ValueError(f"Missing signed content file: {content_path}")
    if not p7s_path.is_file():
        raise ValueError(f"Missing detached signature file: {p7s_path}")
    p7s_size = p7s_path.stat().st_size
    if p7s_size <= 0 or p7s_size > MAX_P7S_BYTES:
        raise ValueError(f"Invalid .p7s size: {p7s_size}")
    if not ca_cert_pem.is_file():
        raise ValueError(f"Missing CA certificate PEM: {ca_cert_pem}")

    cms_out = run_openssl(openssl_bin, ["cms", "-cmsout", "-inform", "DER", "-in", str(p7s_path), "-print"])
    if cms_out.returncode != 0:
        raise ValueError(f"Cannot parse CMS signature: {cms_out.stderr.strip()}")
    if "signerInfos:" not in cms_out.stdout:
        raise ValueError("CMS signature missing signerInfos")
    signer_section = cms_out.stdout.split("signerInfos:", 1)[1]
    sig_alg_count = len(re.findall(r"\bsignatureAlgorithm:", signer_section))
    if sig_alg_count != 1:
        raise ValueError(f"CMS signature must have exactly 1 signer (found {sig_alg_count})")
    if "sha256" not in signer_section.lower() and "2.16.840.1.101.3.4.2.1" not in signer_section:
        raise ValueError("CMS signature must use SHA-256")

    with tempfile.TemporaryDirectory() as tmp_dir:
        signer_pem_path = Path(tmp_dir) / "signer.pem"
        verify_proc = run_openssl(
            openssl_bin,
            [
                "cms",
                "-verify",
                "-binary",
                "-inform",
                "DER",
                "-in",
                str(p7s_path),
                "-content",
                str(content_path),
                "-purpose",
                "any",
                "-CAfile",
                str(ca_cert_pem),
                "-signer",
                str(signer_pem_path),
                "-out",
                os.devnull,
            ],
        )
        if verify_proc.returncode != 0:
            raise ValueError(f"CMS signature verification failed: {verify_proc.stderr.strip()}")
        signer_text = signer_pem_path.read_text(encoding="utf-8", errors="replace") if signer_pem_path.is_file() else ""

    pem_blocks = [
        block + "\n"
        for block in re.findall(
            r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----",
            signer_text,
            flags=re.DOTALL,
        )
    ]
    if len(pem_blocks) != 1:
        raise ValueError(f"Expected exactly 1 verified signer certificate, got {len(pem_blocks)}")
    leaf_pem = pem_blocks[0]

    subj_proc = run_openssl(
        openssl_bin,
        ["x509", "-noout", "-subject", "-nameopt", "sep_multiline,sname,utf8,esc_ctrl"],
        stdin_text=leaf_pem,
    )
    if subj_proc.returncode != 0:
        raise ValueError(f"Failed to inspect signer subject: {subj_proc.stderr.strip()}")
    if expected_publisher:
        cns = re.findall(r"^\s+CN=(.*)$", subj_proc.stdout, flags=re.MULTILINE)
        if len(cns) != 1 or cns[0] != expected_publisher:
            got_cn: Any = cns[0] if len(cns) == 1 else cns
            raise ValueError(f"Publisher CN mismatch: expected {expected_publisher!r}, got {got_cn!r}")

    eku_proc = run_openssl(
        openssl_bin,
        ["x509", "-noout", "-ext", "extendedKeyUsage"],
        stdin_text=leaf_pem,
    )
    if eku_proc.returncode != 0:
        raise ValueError(f"Failed to inspect signer EKU: {eku_proc.stderr.strip()}")
    eku_info = eku_proc.stdout
    if (
        "X509v3 Extended Key Usage" not in eku_info
        or ("Code Signing" not in eku_info and "1.3.6.1.5.5.7.3.3" not in eku_info)
    ):
        raise ValueError("Signer certificate lacks required Code Signing EKU (1.3.6.1.5.5.7.3.3)")


def validate_jplug_payload(jplug_path: Path) -> Dict[str, Any]:
    if not jplug_path.is_file():
        raise ValueError(f"Missing .jplug file: {jplug_path}")
    jplug_size = jplug_path.stat().st_size
    if jplug_size <= 0 or jplug_size > MAX_JPLUG_BYTES:
        raise ValueError(f".jplug size out of range (1..{MAX_JPLUG_BYTES}): {jplug_size}")

    raw = jplug_path.read_bytes()
    obj = json.loads(raw.decode("utf-8"))
    if not isinstance(obj, dict) or not is_strict_int(obj.get("schema"), 1, 1):
        raise ValueError("Invalid .jplug schema")

    meta = validate_metadata(obj.get("metadata"), expected_abi="")
    host = obj.get("host")
    if not isinstance(host, dict):
        raise ValueError("Missing .jplug host object")
    for field in ("version", "qtVersion", "abi", "platform", "buildType"):
        val = host.get(field)
        if not isinstance(val, str) or not val:
            raise ValueError(f"Missing .jplug host.{field}")
    if not is_valid_version(host["version"]) or host["abi"] != meta["abi"]:
        raise ValueError("Host version or ABI mismatch in .jplug")

    files = obj.get("files")
    if not isinstance(files, list) or not files or len(files) > MAX_FILES_PER_PACKAGE:
        raise ValueError(f"Invalid .jplug file count (must be 1..{MAX_FILES_PER_PACKAGE})")

    entry_lib = expected_library_name(meta["id"], host["platform"])
    seen_paths: set[str] = set()
    total_decoded = 0
    found_manifest = False
    found_entry = False

    for item in files:
        if not isinstance(item, dict):
            raise ValueError("Invalid file entry in .jplug")
        if item.get("is_symlink"):
            raise ValueError(f"Symlink entries are forbidden: {item.get('path')!r}")
        rel_path = item.get("path")
        assert_safe_relative_path(rel_path)
        lower_path = rel_path.lower()
        if lower_path in seen_paths:
            raise ValueError(f"Duplicate file path in .jplug: {rel_path}")
        for existing in seen_paths:
            if existing.startswith(lower_path + "/") or lower_path.startswith(existing + "/"):
                raise ValueError(f"Path hierarchy conflict in .jplug: {rel_path}")
        seen_paths.add(lower_path)

        size = item.get("size")
        if not is_strict_int(size, 0, MAX_FILE_BYTES):
            raise ValueError(f"File size out of range for {rel_path}: {size!r}")
        total_decoded += size
        if total_decoded > MAX_DECODED_BYTES:
            raise ValueError(f"Decoded package size exceeds {MAX_DECODED_BYTES} bytes")

        digest = item.get("sha256")
        if not isinstance(digest, str) or not SHA256_RE.match(digest):
            raise ValueError(f"Invalid sha256 for {rel_path}")

        suffix = Path(rel_path).suffix.lower()
        if rel_path != entry_lib and suffix not in ALLOWED_RESOURCE_EXTS:
            raise ValueError(f"Unsupported non-resource file in .jplug: {rel_path}")

        encoded = item.get("data")
        if not isinstance(encoded, str):
            raise ValueError(f"Missing base64 data for {rel_path}")
        try:
            decoded = base64.b64decode(encoded.encode("ascii"), validate=True)
        except Exception as exc:
            raise ValueError(f"Invalid base64 data for {rel_path}: {exc}") from exc
        if len(decoded) != size:
            raise ValueError(f"Decoded size mismatch for {rel_path}: expected {size}, got {len(decoded)}")
        if sha256_hex(decoded) != digest:
            raise ValueError(f"SHA-256 mismatch for {rel_path}")

        if rel_path == "plugin.json":
            if json.loads(decoded.decode("utf-8")) != meta:
                raise ValueError("Embedded plugin.json does not match .jplug metadata")
            found_manifest = True
        if rel_path == entry_lib:
            if size <= 0:
                raise ValueError(f"Empty plugin binary: {rel_path}")
            found_entry = True

    if not found_manifest or not found_entry:
        raise ValueError("Required plugin.json or entry library missing from .jplug")
    return obj


def verify_jplug_mode(args: argparse.Namespace) -> int:
    openssl_bin = find_openssl_cli()
    if openssl_bin is None:
        print("Error: OpenSSL CLI not found", file=sys.stderr)
        return 2
    jplug_path = Path(args.verify_jplug).resolve()
    p7s_path = Path(args.p7s).resolve() if args.p7s else Path(str(jplug_path) + ".p7s")
    if not args.ca_cert:
        print("Error: --ca-cert is required for --verify-jplug", file=sys.stderr)
        return 2
    ca_cert_pem = Path(args.ca_cert).resolve()
    try:
        verify_cms_detached(openssl_bin, jplug_path, p7s_path, ca_cert_pem, args.expected_publisher)
        obj = validate_jplug_payload(jplug_path)
    except Exception as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 1
    meta = obj["metadata"]
    host = obj["host"]
    print(
        f"Verified {jplug_path.name} ({meta['id']} {meta['version']}, "
        f"platform={host['platform']}, publisher={args.expected_publisher})"
    )
    return 0


def read_host_version(repo_root: Path, requested: str) -> str:
    if requested:
        if not is_valid_version(requested):
            raise ValueError("Version must be x.y.z with components in 0..65535")
        return requested
    cmake_txt = (repo_root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"VERSION\s+(\d+\.\d+\.\d+)", cmake_txt)
    if not m or not is_valid_version(m.group(1)):
        raise ValueError("Cannot determine host release version from CMakeLists.txt")
    return m.group(1)


def collect_package_files(plugin_dir: Path) -> List[Path]:
    if plugin_dir.is_symlink():
        raise ValueError(f"Plugin directory cannot be a symlink: {plugin_dir}")
    pending: List[Path] = [plugin_dir]
    files: List[Path] = []
    dir_count = 0
    while pending:
        cur = pending.pop(0)
        if cur.is_symlink():
            raise ValueError(f"Package directory cannot be a symlink: {cur}")
        dir_count += 1
        if dir_count > MAX_DIRS_PER_PACKAGE:
            raise ValueError("Too many resource directories")
        for item in sorted(cur.iterdir(), key=lambda p: p.name):
            if item.is_symlink():
                raise ValueError(f"Package cannot contain symlinks: {item}")
            if item.is_dir():
                pending.append(item)
            elif item.is_file():
                files.append(item)
                if len(files) > MAX_FILES_PER_PACKAGE:
                    raise ValueError(f"Package exceeds {MAX_FILES_PER_PACKAGE} files")
            else:
                raise ValueError(f"Unsupported special filesystem entry: {item}")
    return sorted(files)


def sign_file_cms(
    openssl_bin: Path,
    content_path: Path,
    cert_pem: Path,
    key_pem: Path,
    ca_cert_pem: Optional[Path],
) -> Path:
    p7s_path = Path(str(content_path) + ".p7s")
    args = [
        "cms",
        "-sign",
        "-binary",
        "-in",
        str(content_path),
        "-signer",
        str(cert_pem),
        "-inkey",
        str(key_pem),
        "-outform",
        "DER",
        "-md",
        "sha256",
        "-out",
        str(p7s_path),
    ]
    if ca_cert_pem is not None and ca_cert_pem.is_file():
        args.extend(["-certfile", str(ca_cert_pem)])
    proc = run_openssl(openssl_bin, args)
    if proc.returncode != 0:
        raise RuntimeError(f"openssl cms -sign failed for {content_path.name}: {proc.stderr.strip()}")
    return p7s_path


def package_and_sign_mode(args: argparse.Namespace) -> int:
    openssl_bin = find_openssl_cli()
    if openssl_bin is None:
        print("Error: OpenSSL CLI not found", file=sys.stderr)
        return 2
    repo_root = Path(__file__).resolve().parents[1]
    plat = args.platform or detect_host_platform()
    build_dir = Path(args.build_dir).resolve() if args.build_dir else (repo_root / "build" / "bin")
    output_dir = Path(args.output_dir).resolve() if args.output_dir else (repo_root / "dist")
    version = read_host_version(repo_root, args.version)
    if not re.match(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$", args.repository):
        raise ValueError("Invalid release repository")
    if not args.expected_publisher.strip():
        raise ValueError("Expected publisher must not be empty")
    if not args.cert_pem or not args.key_pem:
        raise ValueError("--cert-pem and --key-pem are required in package mode")
    cert_pem = Path(args.cert_pem).resolve()
    key_pem = Path(args.key_pem).resolve()
    ca_cert_pem = Path(args.ca_cert).resolve() if args.ca_cert else None

    plugin_root = build_dir / "plugins"
    if not plugin_root.is_dir():
        raise ValueError(f"Built plugins directory missing: {plugin_root}")

    qt_version = args.qt_version
    if not qt_version:
        raise ValueError("--qt-version is required in cross-platform package mode")

    host_info = {
        "version": version,
        "qtVersion": qt_version,
        "abi": "janus-plugin-2.3",
        "platform": plat,
        "buildType": args.build_type,
    }
    base_url = f"https://github.com/{args.repository}/releases/download/v{version}"

    notes_by_plugin: Dict[str, Any] = {}
    if args.catalog_notes:
        notes_by_plugin = json.loads(Path(args.catalog_notes).read_text(encoding="utf-8"))

    revoked_list: List[Dict[str, Any]] = []
    if args.revocations:
        rev_raw = json.loads(Path(args.revocations).read_text(encoding="utf-8"))
        if not isinstance(rev_raw, list) or len(rev_raw) > 256:
            raise ValueError("Invalid revocations list")
        seen_rev: set[str] = set()
        for rev in rev_raw:
            rev_id = str(rev.get("id", ""))
            rev_ver = str(rev.get("version", "") or "")
            rev_reason = str(rev.get("reason", "") or "").strip()
            if (
                len(rev_id) > 128
                or not ID_RE.match(rev_id)
                or (rev_ver and not is_valid_version(rev_ver))
                or not rev_reason
                or len(str(rev.get("reason", ""))) > 1024
                or f"{rev_id}@{rev_ver}" in seen_rev
            ):
                raise ValueError(f"Invalid revocation entry: {rev_id}")
            seen_rev.add(f"{rev_id}@{rev_ver}")
            item: Dict[str, Any] = {"id": rev_id, "reason": rev_reason}
            if rev_ver:
                item["version"] = rev_ver
            revoked_list.append(item)

    output_dir.mkdir(parents=True, exist_ok=True)
    staging = output_dir / f".market-staging-{uuid.uuid4().hex}"
    staging.mkdir(parents=True, exist_ok=True)

    requested_ids = set(args.plugin_ids or [])
    matched_ids: set[str] = set()
    entries: List[Dict[str, Any]] = []

    try:
        for plugin_dir in sorted(p for p in plugin_root.iterdir() if p.is_dir()):
            if requested_ids and plugin_dir.name not in requested_ids:
                continue
            matched_ids.add(plugin_dir.name)
            assert_safe_relative_path(plugin_dir.name)
            files = collect_package_files(plugin_dir)
            manifest_path = plugin_dir / "plugin.json"
            if not manifest_path.is_file() or manifest_path.stat().st_size > MIB:
                raise ValueError(f"Missing or oversized plugin.json in {plugin_dir.name}")
            meta = validate_metadata(json.loads(manifest_path.read_text(encoding="utf-8")))
            if meta["id"] != plugin_dir.name:
                raise ValueError(f"Plugin directory/id mismatch: {plugin_dir.name} vs {meta['id']}")

            entry_name = expected_library_name(meta["id"], plat)
            entry_path = plugin_dir / entry_name
            if not entry_path.is_file():
                raise ValueError(f"Missing entry library {entry_name} in {plugin_dir.name}")

            seen_rel: set[str] = set()
            encoded_files: List[Dict[str, Any]] = []
            decoded_total = 0
            for f in files:
                rel = f.relative_to(plugin_dir).as_posix()
                assert_safe_relative_path(rel)
                if rel.lower() in seen_rel:
                    raise ValueError(f"Duplicate package path: {rel}")
                seen_rel.add(rel.lower())
                ext = f.suffix.lower()
                if rel != entry_name and ext not in ALLOWED_RESOURCE_EXTS:
                    raise ValueError(f"Unsupported non-resource file: {rel}")
                data = f.read_bytes()
                if len(data) > MAX_FILE_BYTES:
                    raise ValueError(f"Package file exceeds 32 MiB: {rel}")
                decoded_total += len(data)
                if decoded_total > MAX_DECODED_BYTES:
                    raise ValueError("Decoded package exceeds 48 MiB")
                encoded_files.append({
                    "path": rel,
                    "size": len(data),
                    "sha256": sha256_hex(data),
                    "data": base64.b64encode(data).decode("ascii"),
                })

            pkg_obj = {
                "schema": 1,
                "metadata": meta,
                "description": str(meta["name"]),
                "host": host_info,
                "files": encoded_files,
            }
            pkg_bytes = json.dumps(pkg_obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
            if len(pkg_bytes) > MAX_JPLUG_BYTES:
                raise ValueError("Encoded .jplug exceeds 64 MiB")
            pkg_name = f"JanusPic-plugin-{meta['id']}-{meta['version']}-host-{version}-{plat}.jplug"
            existing_pkg = output_dir / pkg_name
            if existing_pkg.exists():
                if existing_pkg.is_dir() or existing_pkg.is_symlink() or sha256_hex(existing_pkg.read_bytes()) != sha256_hex(pkg_bytes):
                    raise ValueError(f"Package {pkg_name} already exists with different content")

            staged_pkg = staging / pkg_name
            staged_pkg.write_bytes(pkg_bytes)
            staged_p7s = sign_file_cms(openssl_bin, staged_pkg, cert_pem, key_pem, ca_cert_pem)
            if ca_cert_pem is not None:
                verify_cms_detached(openssl_bin, staged_pkg, staged_p7s, ca_cert_pem, args.expected_publisher)

            entry_maintainer = args.maintainer
            compat_note = ""
            entry_revoked = False
            entry_revoke_reason = ""
            if meta["id"] in notes_by_plugin:
                note = notes_by_plugin[meta["id"]]
                if "maintainer" in note and note["maintainer"] is not None:
                    entry_maintainer = str(note["maintainer"])
                if "compatibilityNote" in note and note["compatibilityNote"] is not None:
                    compat_note = str(note["compatibilityNote"]).strip()
                if "revoked" in note and note["revoked"] is not None:
                    entry_revoked = bool(note["revoked"])
                if "revocationReason" in note and note["revocationReason"] is not None:
                    entry_revoke_reason = str(note["revocationReason"]).strip()

            cat_entry: Dict[str, Any] = {
                "metadata": meta,
                "description": str(meta["name"]),
                "maintainer": entry_maintainer,
                "host": host_info,
                "package": {
                    "url": f"{base_url}/{pkg_name}",
                    "sha256": sha256_hex(pkg_bytes),
                    "size": len(pkg_bytes),
                },
            }
            if compat_note:
                cat_entry["compatibilityNote"] = compat_note
            if entry_revoked:
                cat_entry["revoked"] = True
                cat_entry["revocationReason"] = entry_revoke_reason
            entries.append(cat_entry)
            if len(entries) > 256:
                raise ValueError("Plugin catalog exceeds 256 entries")

        missing_req = sorted(requested_ids - matched_ids)
        if missing_req:
            raise ValueError(f"Requested plugin(s) not found: {', '.join(missing_req)}")
        if not entries and not revoked_list:
            raise ValueError("No plugins or revocations available to publish")

        now = datetime.datetime.now(datetime.timezone.utc)
        catalog_obj: Dict[str, Any] = {
            "schema": 1,
            "generatedAt": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "expiresAt": (now + datetime.timedelta(days=args.catalog_lifetime_days)).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "entries": entries,
        }
        if revoked_list:
            catalog_obj["revoked"] = revoked_list
        catalog_bytes = json.dumps(catalog_obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        if len(catalog_bytes) > MAX_CATALOG_BYTES:
            raise ValueError("Plugin catalog exceeds 1 MiB")
        staged_cat = staging / "plugins-catalog.json"
        staged_cat.write_bytes(catalog_bytes)
        staged_cat_p7s = sign_file_cms(openssl_bin, staged_cat, cert_pem, key_pem, ca_cert_pem)
        if ca_cert_pem is not None:
            verify_cms_detached(openssl_bin, staged_cat, staged_cat_p7s, ca_cert_pem, args.expected_publisher)

        for item in staging.iterdir():
            if not item.name.startswith("plugins-catalog.json"):
                shutil.move(str(item), str(output_dir / item.name))
        for cat_name in ("plugins-catalog.json.p7s", "plugins-catalog.json"):
            shutil.move(str(staging / cat_name), str(output_dir / cat_name))

        print(f"Created {len(entries)} signed .jplug packages and plugins-catalog.json in {output_dir}")
        return 0
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Package, sign, and verify JanusPic .jplug plugin bundles.")
    parser.add_argument("--verify-jplug", default="", help="Verify a .jplug bundle and its detached CMS .p7s signature.")
    parser.add_argument("--p7s", default="", help="Path to detached CMS .p7s signature for --verify-jplug.")
    parser.add_argument("--ca-cert", default="", help="CA / trust anchor PEM file for CMS verification or signing chain.")
    parser.add_argument("--expected-publisher", default="JanusPic", help="Expected signer Common Name (CN).")
    parser.add_argument("--build-dir", default="", help="Build output bin directory containing plugins/<id>/.")
    parser.add_argument("--output-dir", default="", help="Output directory for .jplug, .p7s, and plugins-catalog.json.")
    parser.add_argument("--version", default="", help="Host release version (x.y.z).")
    parser.add_argument("--qt-version", default="", help="Qt version (x.y.z) recorded in host metadata.")
    parser.add_argument("--platform", default="", help="Host platform triplet (e.g., darwin-arm64, linux-x64).")
    parser.add_argument("--build-type", default="Release", help="Host build type (default: Release).")
    parser.add_argument("--repository", default="mrQzs/JanusPic", help="GitHub owner/repo for download URLs.")
    parser.add_argument("--cert-pem", default="", help="Signing certificate PEM path for package mode.")
    parser.add_argument("--key-pem", default="", help="Signing private key PEM path for package mode.")
    parser.add_argument("--catalog-lifetime-days", type=int, default=30, help="Catalog lifetime in days (1..90).")
    parser.add_argument("--plugin-ids", nargs="*", default=[], help="Optional subset of plugin IDs to package.")
    parser.add_argument("--maintainer", choices=["official", "third-party"], default="official")
    parser.add_argument("--catalog-notes", default="", help="Optional JSON file with per-plugin catalog notes.")
    parser.add_argument("--revocations", default="", help="Optional JSON file with revoked plugin entries.")
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    if args.verify_jplug:
        return verify_jplug_mode(args)
    return package_and_sign_mode(args)


if __name__ == "__main__":
    sys.exit(main())
