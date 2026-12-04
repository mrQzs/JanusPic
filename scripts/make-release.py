#!/usr/bin/env python3
"""Generate multi-platform release metadata (latest.json, SHA256SUMS.txt) and OpenSSL CMS .p7s signatures."""

from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from typing import Any, Dict, List, Optional, Sequence, Tuple


MIB = 1024 * 1024
MAX_ARTIFACT_BYTES = 512 * MIB
VERSION_RE = re.compile(r"^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$")
REPO_RE = re.compile(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
OPENSSL_VER_RE = re.compile(r"\bOpenSSL\s+(\d+)\.(\d+)\.(\d+)")
LIBRESSL_VER_RE = re.compile(r"\bLibreSSL\b", re.IGNORECASE)

CANONICAL_ARTIFACTS: Dict[str, Tuple[str, str]] = {
    "windows-x64-installer": ("JanusPic-{ver}-windows-x64-setup.exe", "authenticode"),
    "windows-x64-portable": ("JanusPic-{ver}-portable-x64.zip", "cms-detached"),
    "darwin-arm64-dmg": ("JanusPic-{ver}-darwin-arm64.dmg", "apple-notarized+cms-detached"),
    "darwin-arm64-zip": ("JanusPic-{ver}-darwin-arm64.app.zip", "apple-notarized+cms-detached"),
    "darwin-x64-dmg": ("JanusPic-{ver}-darwin-x64.dmg", "apple-notarized+cms-detached"),
    "linux-x64-appimage": ("JanusPic-{ver}-linux-x86_64.AppImage", "cms-detached"),
    "linux-x64-deb": ("JanusPic-{ver}-linux-amd64.deb", "cms-detached"),
    "harmony-arm64-hap": ("JanusPic-{ver}-harmony-arm64.hap", "ohos-hap+cms-detached"),
}

OPTIONAL_ARTIFACTS: Dict[str, Tuple[str, str]] = {
    "darwin-x64-zip": ("JanusPic-{ver}-darwin-x64.app.zip", "apple-notarized+cms-detached"),
}

SUPPORTED_ARTIFACTS: Dict[str, Tuple[str, str]] = {
    **CANONICAL_ARTIFACTS,
    **OPTIONAL_ARTIFACTS,
}


def find_openssl3_cli() -> Optional[Path]:
    candidates: List[Path] = []
    env_bin = os.environ.get("JANUS_OPENSSL_BIN", "").strip()
    if env_bin:
        candidates.append(Path(env_bin))
    home = Path.home()
    candidates.extend([
        home / "janus-deps" / "bin" / "openssl",
        home / "homebrew" / "opt" / "openssl@3" / "bin" / "openssl",
        Path("/opt/homebrew/opt/openssl@3/bin/openssl"),
        Path("/usr/local/opt/openssl@3/bin/openssl"),
    ])
    which_bin = shutil.which("openssl")
    if which_bin:
        candidates.append(Path(which_bin))
    if os.name == "nt":
        candidates.extend([
            Path("C:/Users/MrQzs/miniconda3/Library/bin/openssl.exe"),
            Path("C:/Program Files/Git/usr/bin/openssl.exe"),
            Path("C:/Program Files/OpenSSL-Win64/bin/openssl.exe"),
        ])
    candidates.append(Path("/usr/bin/openssl"))

    seen: set[str] = set()
    for cand in candidates:
        try:
            resolved = cand.resolve()
        except OSError:
            resolved = cand
        key = str(resolved).lower()
        if key in seen or not cand.is_file():
            continue
        seen.add(key)
        try:
            proc = subprocess.run(
                [str(cand), "version"],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=10,
            )
        except OSError:
            continue
        if proc.returncode != 0:
            continue
        ver_str = (proc.stdout or proc.stderr or "").strip()
        if LIBRESSL_VER_RE.search(ver_str):
            continue
        m = OPENSSL_VER_RE.search(ver_str)
        if m and int(m.group(1)) >= 3:
            return cand
    return None


def read_project_version(repo_root: Path, requested: str) -> str:
    if requested:
        if not VERSION_RE.match(requested) or any(int(p) > 65535 for p in requested.split(".")):
            raise ValueError(f"Version must be x.y.z (0..65535): {requested!r}")
        return requested
    cmake_path = repo_root / "CMakeLists.txt"
    if not cmake_path.is_file():
        raise FileNotFoundError(f"Missing CMakeLists.txt at {cmake_path}")
    m = re.search(r"VERSION\s+(\d+\.\d+\.\d+)", cmake_path.read_text(encoding="utf-8"))
    if not m or not VERSION_RE.match(m.group(1)):
        raise ValueError("Cannot determine project version from CMakeLists.txt")
    return m.group(1)


def sha256_file(path: Path) -> Tuple[str, int]:
    h = hashlib.sha256()
    total = 0
    with path.open("rb") as fh:
        while True:
            chunk = fh.read(1024 * 1024)
            if not chunk:
                break
            total += len(chunk)
            h.update(chunk)
    return h.hexdigest().lower(), total


def sign_cms_detached(
    openssl_bin: Path,
    content_path: Path,
    cert_pem: Path,
    key_pem: Path,
    ca_cert_pem: Optional[Path] = None,
) -> Path:
    p7s_path = Path(str(content_path) + ".p7s")
    cmd = [
        str(openssl_bin),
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
    if ca_cert_pem is not None:
        cmd.extend(["-certfile", str(ca_cert_pem)])
    proc = subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=60,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"openssl cms -sign failed for {content_path.name}: {proc.stderr.strip()}")
    return p7s_path


def parse_platforms(raw_platforms: Sequence[str]) -> List[str]:
    selected: List[str] = []
    for item in raw_platforms:
        for part in item.split(","):
            name = part.strip()
            if not name:
                continue
            if name not in SUPPORTED_ARTIFACTS:
                raise ValueError(f"Unsupported platform artifact key: {name!r}")
            if name not in selected:
                selected.append(name)
    return selected


def make_release(
    *,
    repo_root: Path,
    output_dir: Path,
    input_dir: Optional[Path] = None,
    version: str = "",
    repository: str = "mrQzs/JanusPic",
    platforms: Sequence[str] = (),
    allow_partial: bool = False,
    cert_pem: Optional[Path] = None,
    key_pem: Optional[Path] = None,
    ca_cert: Optional[Path] = None,
    allow_unsigned: bool = False,
    notes: Sequence[str] = (),
    published_at: str = "",
) -> Tuple[Path, Path]:
    resolved_version = read_project_version(repo_root, version)
    if not REPO_RE.match(repository):
        raise ValueError(f"Invalid GitHub repository name: {repository!r}")

    has_cert = cert_pem is not None
    has_key = key_pem is not None
    if has_cert != has_key:
        raise ValueError("--cert-pem and --key-pem must be provided together")
    signed = has_cert and has_key
    if not signed and not allow_unsigned:
        raise ValueError(
            "Official releases require --cert-pem and --key-pem. "
            "Pass --allow-unsigned only for local packaging tests."
        )

    if signed:
        assert cert_pem is not None and key_pem is not None
        if not cert_pem.is_file():
            raise FileNotFoundError(f"Signing certificate PEM not found: {cert_pem}")
        if not key_pem.is_file():
            raise FileNotFoundError(f"Signing private key PEM not found: {key_pem}")
        if ca_cert is not None and not ca_cert.is_file():
            raise FileNotFoundError(f"CA certificate PEM not found: {ca_cert}")
        openssl_bin = find_openssl3_cli()
        if openssl_bin is None:
            raise RuntimeError("OpenSSL >= 3.0 CLI is required for CMS signing (LibreSSL is unsupported)")
    else:
        openssl_bin = None

    if published_at:
        if not re.match(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$", published_at):
            raise ValueError(f"Invalid publishedAt timestamp: {published_at!r}")
        datetime.datetime.strptime(published_at, "%Y-%m-%dT%H:%M:%SZ")
        timestamp_str = published_at
    else:
        timestamp_str = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    output_dir = output_dir.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    src_dir = (input_dir or output_dir).resolve()
    if not src_dir.is_dir():
        raise FileNotFoundError(f"Input directory does not exist: {src_dir}")

    selected_keys = parse_platforms(platforms)
    if not selected_keys:
        if allow_partial:
            for kind, (tmpl, _) in SUPPORTED_ARTIFACTS.items():
                fname = tmpl.format(ver=resolved_version)
                if (src_dir / fname).is_file():
                    selected_keys.append(kind)
            if not selected_keys:
                raise FileNotFoundError(f"No canonical release artifacts found in {src_dir}")
        else:
            selected_keys = list(CANONICAL_ARTIFACTS.keys())
            for kind, (tmpl, _) in OPTIONAL_ARTIFACTS.items():
                fname = tmpl.format(ver=resolved_version)
                if (src_dir / fname).is_file():
                    selected_keys.append(kind)

    # Clean stale .p7s signatures before unsigned or fresh signed runs (including non-CMS artifacts).
    for stale_name in ("latest.json.p7s", "SHA256SUMS.txt.p7s"):
        stale = output_dir / stale_name
        if stale.exists():
            stale.unlink()
    for kind, (tmpl, sig_policy) in SUPPORTED_ARTIFACTS.items():
        fname = tmpl.format(ver=resolved_version)
        stale_p7s = output_dir / f"{fname}.p7s"
        if stale_p7s.exists() and (not signed or "cms-detached" not in sig_policy or kind not in selected_keys):
            stale_p7s.unlink()

    base_url = f"https://github.com/{repository}/releases/download/v{resolved_version}"
    artifacts_map: Dict[str, Dict[str, Any]] = {}
    checksum_lines: List[str] = []
    cms_sign_targets: List[Path] = []

    for kind in selected_keys:
        tmpl, sig_policy = SUPPORTED_ARTIFACTS[kind]
        fname = tmpl.format(ver=resolved_version)
        src_file = src_dir / fname
        if src_file.is_symlink() or not src_file.is_file():
            raise FileNotFoundError(f"Missing release artifact for {kind}: {src_file}")
        dst_file = output_dir / fname
        if src_file != dst_file:
            shutil.copy2(src_file, dst_file)

        digest, size = sha256_file(dst_file)
        if size <= 0 or size > MAX_ARTIFACT_BYTES:
            raise ValueError(f"Artifact {fname} size ({size} bytes) outside 1..{MAX_ARTIFACT_BYTES}")

        artifacts_map[kind] = {
            "url": f"{base_url}/{fname}",
            "sha256": digest,
            "size": size,
            "signature": sig_policy if signed else "unsigned-local-test",
        }
        checksum_lines.append(f"{digest}  {fname}")
        if signed and "cms-detached" in sig_policy:
            cms_sign_targets.append(dst_file)

    manifest: Dict[str, Any] = {
        "schema": 1,
        "version": resolved_version,
        "publishedAt": timestamp_str,
        "releaseNotesUrl": f"https://github.com/{repository}/releases/tag/v{resolved_version}",
        "artifacts": artifacts_map,
    }
    clean_notes = [n.strip() for n in notes if n and n.strip()]
    if clean_notes:
        manifest["notes"] = clean_notes

    latest_path = output_dir / "latest.json"
    sums_path = output_dir / "SHA256SUMS.txt"

    latest_bytes = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    sums_bytes = ("\n".join(checksum_lines) + "\n").encode("utf-8")

    # Stage writes atomically-ish via temp files in output_dir when signing
    latest_path.write_bytes(latest_bytes)
    sums_path.write_bytes(sums_bytes)

    if signed:
        assert openssl_bin is not None and cert_pem is not None and key_pem is not None
        for target in [*cms_sign_targets, latest_path, sums_path]:
            sign_cms_detached(openssl_bin, target, cert_pem, key_pem, ca_cert_pem=ca_cert)

    return latest_path, sums_path


def build_arg_parser() -> argparse.ArgumentParser:
    default_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="", help="Release version x.y.z (default: parsed from CMakeLists.txt)")
    parser.add_argument("--output-dir", "--release-dir", dest="output_dir", type=Path, default=default_root / "dist")
    parser.add_argument("--input-dir", type=Path, default=None, help="Directory holding built artifacts (default: output-dir)")
    parser.add_argument("--repository", default="mrQzs/JanusPic", help="GitHub owner/repo (default: mrQzs/JanusPic)")
    parser.add_argument("--platforms", nargs="*", default=[], help="Optional artifact keys (comma or space separated)")
    parser.add_argument("--allow-partial", action="store_true", help="Auto-discover present artifacts when --platforms is omitted")
    parser.add_argument("--cert-pem", type=Path, default=None, help="Signing certificate PEM")
    parser.add_argument("--key-pem", type=Path, default=None, help="Signing private key PEM")
    parser.add_argument("--ca-cert", type=Path, default=None, help="Optional CA chain PEM (-certfile)")
    parser.add_argument("--allow-unsigned", action="store_true", help="Emit unsigned-local-test metadata without CMS signatures")
    parser.add_argument("--notes", action="append", default=[], help="Optional release note line (repeatable)")
    parser.add_argument("--notes-file", type=Path, default=None, help="Optional file of release note lines")
    parser.add_argument("--published-at", default="", help="Optional UTC ISO timestamp YYYY-MM-DDTHH:MM:SSZ")
    parser.add_argument("--root", type=Path, default=default_root, help="Repository root")
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    notes = list(args.notes)
    if args.notes_file is not None:
        if not args.notes_file.is_file():
            print(f"Error: notes file not found: {args.notes_file}", file=sys.stderr)
            return 1
        notes.extend(args.notes_file.read_text(encoding="utf-8").splitlines())

    try:
        latest_path, sums_path = make_release(
            repo_root=args.root.resolve(),
            output_dir=args.output_dir,
            input_dir=args.input_dir,
            version=args.version,
            repository=args.repository,
            platforms=args.platforms,
            allow_partial=args.allow_partial,
            cert_pem=args.cert_pem,
            key_pem=args.key_pem,
            ca_cert=args.ca_cert,
            allow_unsigned=args.allow_unsigned,
            notes=notes,
            published_at=args.published_at,
        )
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1

    print(f"RELEASE: {latest_path.parent}")
    print(f"MANIFEST: {latest_path}")
    print(f"CHECKSUMS: {sums_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
