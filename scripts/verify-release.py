#!/usr/bin/env python3
"""Verify JanusPic release metadata (latest.json, SHA256SUMS.txt), artifact integrity, and OpenSSL CMS .p7s signatures."""

from __future__ import annotations

import argparse
import base64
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
MAX_METADATA_BYTES = 1 * MIB
MAX_P7S_BYTES = 1 * MIB
MAX_ARTIFACT_BYTES = 512 * MIB
VERSION_RE = re.compile(r"^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$")
REPO_RE = re.compile(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
TIMESTAMP_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
SUM_LINE_RE = re.compile(r'^([0-9a-f]{64})  ([^\\/:*?"<>|]+)$')
SAFE_FILENAME_RE = re.compile(r'^[A-Za-z0-9][A-Za-z0-9._-]*$')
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


def read_expected_version(repo_root: Path, requested: str) -> str:
    if requested:
        if not VERSION_RE.match(requested) or any(int(p) > 65535 for p in requested.split(".")):
            raise ValueError(f"ExpectedVersion must be x.y.z (0..65535): {requested!r}")
        return requested
    cmake_path = repo_root / "CMakeLists.txt"
    if not cmake_path.is_file():
        raise FileNotFoundError(f"Cannot determine expected version (missing {cmake_path})")
    m = re.search(r"VERSION\s+(\d+\.\d+\.\d+)", cmake_path.read_text(encoding="utf-8"))
    if not m or not VERSION_RE.match(m.group(1)):
        raise ValueError("Cannot determine expected project version from CMakeLists.txt")
    return m.group(1)


def run_openssl(openssl_bin: Path, args: Sequence[str], stdin_text: Optional[str] = None) -> subprocess.CompletedProcess[str]:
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
    max_content_bytes: int,
) -> str:
    if content_path.is_symlink() or not content_path.is_file():
        raise ValueError(f"Missing signed content file: {content_path.name}")
    if p7s_path.is_symlink() or not p7s_path.is_file():
        raise ValueError(f"Missing detached CMS signature: {p7s_path.name}")
    content_size = content_path.stat().st_size
    if content_size <= 0 or content_size > max_content_bytes:
        raise ValueError(f"Signed content has invalid size: {content_path.name} ({content_size} bytes)")
    p7s_size = p7s_path.stat().st_size
    if p7s_size <= 0 or p7s_size > MAX_P7S_BYTES:
        raise ValueError(f"Detached CMS has invalid size: {p7s_path.name} ({p7s_size} bytes)")
    if ca_cert_pem.is_symlink() or not ca_cert_pem.is_file():
        raise ValueError(f"Missing CA certificate PEM: {ca_cert_pem}")

    cms_out = run_openssl(openssl_bin, ["cms", "-cmsout", "-inform", "DER", "-in", str(p7s_path), "-print"])
    if cms_out.returncode != 0:
        raise ValueError(f"Cannot parse CMS signature {p7s_path.name}: {cms_out.stderr.strip()}")
    if "signerInfos:" not in cms_out.stdout:
        raise ValueError(f"CMS signature {p7s_path.name} missing signerInfos")
    signer_section = cms_out.stdout.split("signerInfos:", 1)[1]
    sig_alg_count = len(re.findall(r"\bsignatureAlgorithm:", signer_section))
    if sig_alg_count != 1:
        raise ValueError(f"CMS signature {p7s_path.name} must have exactly 1 signer (found {sig_alg_count})")
    if "sha256" not in signer_section.lower() and "2.16.840.1.101.3.4.2.1" not in signer_section:
        raise ValueError(f"CMS signature {p7s_path.name} must use SHA-256")

    with tempfile.TemporaryDirectory(prefix="janus-rel-verify-") as tmp_dir:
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
            raise ValueError(f"CMS signature verification failed for {p7s_path.name}: {verify_proc.stderr.strip()}")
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
        raise ValueError(f"Expected exactly 1 verified signer certificate for {p7s_path.name}, got {len(pem_blocks)}")
    leaf_pem = pem_blocks[0]

    subj_proc = run_openssl(
        openssl_bin,
        ["x509", "-noout", "-subject", "-nameopt", "sep_multiline,sname,utf8,esc_ctrl"],
        stdin_text=leaf_pem,
    )
    if subj_proc.returncode != 0:
        raise ValueError(f"Failed to inspect signer subject for {p7s_path.name}: {subj_proc.stderr.strip()}")
    cns = re.findall(r"^\s+CN=(.*)$", subj_proc.stdout, flags=re.MULTILINE)
    if len(cns) != 1 or cns[0] != expected_publisher:
        got_cn: Any = cns[0] if len(cns) == 1 else cns
        raise ValueError(
            f"Release metadata signer CN mismatch for {p7s_path.name}: expected {expected_publisher!r}, got {got_cn!r}"
        )

    eku_proc = run_openssl(
        openssl_bin,
        ["x509", "-noout", "-ext", "extendedKeyUsage"],
        stdin_text=leaf_pem,
    )
    if eku_proc.returncode != 0:
        raise ValueError(f"Failed to inspect signer EKU for {p7s_path.name}: {eku_proc.stderr.strip()}")
    eku_info = eku_proc.stdout
    if (
        "X509v3 Extended Key Usage" not in eku_info
        or ("Code Signing" not in eku_info and "1.3.6.1.5.5.7.3.3" not in eku_info)
    ):
        raise ValueError(f"CMS signer for {p7s_path.name} lacks Code Signing EKU (1.3.6.1.5.5.7.3.3)")
    pem_body = re.sub(r"-----(?:BEGIN|END) CERTIFICATE-----|\s+", "", leaf_pem)
    return hashlib.sha256(base64.b64decode(pem_body)).hexdigest().upper()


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


def verify_release(
    *,
    release_dir: Path,
    repo_root: Path,
    expected_version: str = "",
    expected_publisher: str = "JanusPic",
    repository: str = "mrQzs/JanusPic",
    ca_cert: Optional[Path] = None,
    allow_partial_platforms: bool = False,
    reject_unmanifested: bool = False,
) -> Tuple[int, str]:
    version = read_expected_version(repo_root, expected_version)
    if not expected_publisher.strip():
        raise ValueError("expected-publisher must not be empty")
    if not REPO_RE.match(repository):
        raise ValueError(f"Invalid GitHub repository name: {repository!r}")

    release_dir = release_dir.resolve()
    if not release_dir.is_dir():
        raise FileNotFoundError(f"Release directory does not exist: {release_dir}")

    latest_path = release_dir / "latest.json"
    sums_path = release_dir / "SHA256SUMS.txt"
    if latest_path.is_symlink() or not latest_path.is_file():
        raise ValueError("Missing latest.json")
    if sums_path.is_symlink() or not sums_path.is_file():
        raise ValueError("Missing SHA256SUMS.txt")

    if ca_cert is None:
        env_ca = os.environ.get("JANUS_RELEASE_CA_CERT", "").strip()
        if env_ca:
            ca_cert = Path(env_ca)
    if ca_cert is None:
        raise ValueError("CA certificate (--ca-cert or JANUS_RELEASE_CA_CERT) is required for CMS verification")
    ca_cert = ca_cert.resolve()
    if ca_cert.is_symlink() or not ca_cert.is_file():
        raise FileNotFoundError(f"CA certificate not found: {ca_cert}")

    openssl_bin = find_openssl3_cli()
    if openssl_bin is None:
        raise RuntimeError("OpenSSL >= 3.0 CLI is required for release verification (LibreSSL is unsupported)")

    manifest_fp = verify_cms_detached(
        openssl_bin, latest_path, release_dir / "latest.json.p7s", ca_cert, expected_publisher, MAX_METADATA_BYTES
    )
    sums_fp = verify_cms_detached(
        openssl_bin, sums_path, release_dir / "SHA256SUMS.txt.p7s", ca_cert, expected_publisher, MAX_METADATA_BYTES
    )
    if manifest_fp != sums_fp:
        raise ValueError("latest.json and SHA256SUMS.txt were signed by different certificates")

    latest_raw = latest_path.read_bytes()
    if latest_raw.startswith(b"\xef\xbb\xbf"):
        raise ValueError("latest.json must be UTF-8 without BOM")
    try:
        manifest = json.loads(latest_raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"Invalid latest.json: {exc}") from exc

    if not isinstance(manifest, dict):
        raise ValueError("latest.json root must be a JSON object")
    schema = manifest.get("schema")
    if type(schema) is not int or schema != 1:
        raise ValueError(f"Unsupported manifest schema: {schema!r}")
    if manifest.get("version") != version:
        raise ValueError(f"Manifest version mismatch: expected {version!r}, got {manifest.get('version')!r}")

    pub_at = manifest.get("publishedAt")
    if not isinstance(pub_at, str) or not TIMESTAMP_RE.match(pub_at):
        raise ValueError(f"Invalid manifest publishedAt: {pub_at!r}")
    datetime.datetime.strptime(pub_at, "%Y-%m-%dT%H:%M:%SZ")

    expected_notes = f"https://github.com/{repository}/releases/tag/v{version}"
    if manifest.get("releaseNotesUrl") != expected_notes:
        raise ValueError(
            f"Unexpected releaseNotesUrl: expected {expected_notes!r}, got {manifest.get('releaseNotesUrl')!r}"
        )

    artifacts = manifest.get("artifacts")
    if not isinstance(artifacts, dict) or not artifacts:
        raise ValueError("Manifest missing non-empty artifacts object")

    unknown_keys = sorted(set(artifacts.keys()) - set(SUPPORTED_ARTIFACTS.keys()))
    if unknown_keys:
        raise ValueError(f"Unknown platform artifact key(s) in latest.json: {', '.join(unknown_keys)}")

    if not allow_partial_platforms:
        missing_keys = sorted(set(CANONICAL_ARTIFACTS.keys()) - set(artifacts.keys()))
        if missing_keys:
            raise ValueError(
                f"Missing required platform artifact(s) in latest.json: {', '.join(missing_keys)}"
            )

    url_prefix = f"https://github.com/{repository}/releases/download/v{version}/"
    verified_hashes: Dict[str, str] = {}
    expected_release_files = {
        "latest.json",
        "latest.json.p7s",
        "SHA256SUMS.txt",
        "SHA256SUMS.txt.p7s",
    }

    for kind, info in artifacts.items():
        if not isinstance(info, dict):
            raise ValueError(f"Malformed artifact entry for {kind}")
        expected_tmpl, expected_sig = SUPPORTED_ARTIFACTS[kind]
        expected_fname = expected_tmpl.format(ver=version)

        sig = info.get("signature")
        if not isinstance(sig, str) or not sig or sig == "unsigned-local-test" or sig != expected_sig:
            raise ValueError(f"Invalid or unexpected signature policy for {kind}: {sig!r}")

        sha = info.get("sha256")
        if not isinstance(sha, str) or not SHA256_RE.match(sha):
            raise ValueError(f"Invalid lowercase SHA-256 for {kind}: {sha!r}")

        size = info.get("size")
        if type(size) is not int or size <= 0 or size > MAX_ARTIFACT_BYTES:
            raise ValueError(f"Invalid artifact size for {kind}: {size!r}")

        url = info.get("url")
        if not isinstance(url, str) or not url.startswith(url_prefix):
            raise ValueError(f"Unexpected artifact URL for {kind}: {url!r}")
        fname = url[len(url_prefix):]
        if (
            not fname
            or fname != expected_fname
            or not SAFE_FILENAME_RE.match(fname)
            or "/" in fname
            or "\\" in fname
            or ".." in fname
            or ":" in fname
        ):
            raise ValueError(f"Unsafe or unexpected artifact filename in URL for {kind}: {fname!r}")

        fpath = release_dir / fname
        if fpath.is_symlink() or not fpath.is_file():
            raise ValueError(f"Missing release artifact file: {fname}")

        actual_sha, actual_size = sha256_file(fpath)
        if actual_size != size or actual_sha != sha:
            raise ValueError(
                f"Artifact digest/size mismatch for {fname}: "
                f"expected ({size}, {sha}), got ({actual_size}, {actual_sha})"
            )

        p7s_path = release_dir / f"{fname}.p7s"
        if "cms-detached" in sig or p7s_path.exists():
            art_fp = verify_cms_detached(
                openssl_bin, fpath, p7s_path, ca_cert, expected_publisher, MAX_ARTIFACT_BYTES
            )
            if art_fp != manifest_fp:
                raise ValueError(f"Artifact {fname} and release metadata were signed by different certificates")

        verified_hashes[fname] = actual_sha
        expected_release_files.add(fname)
        if "cms-detached" in sig:
            expected_release_files.add(f"{fname}.p7s")

    sums_raw = sums_path.read_bytes()
    if sums_raw.startswith(b"\xef\xbb\xbf"):
        raise ValueError("SHA256SUMS.txt must be UTF-8 without BOM")
    try:
        sums_text = sums_raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ValueError(f"Invalid UTF-8 in SHA256SUMS.txt: {exc}") from exc

    sum_entries: Dict[str, str] = {}
    for line in sums_text.splitlines():
        m = SUM_LINE_RE.match(line)
        if not m:
            raise ValueError(f"Malformed SHA256SUMS entry: {line!r}")
        digest_entry, fname_entry = m.group(1), m.group(2)
        if fname_entry in sum_entries:
            raise ValueError(f"Duplicate SHA256SUMS entry: {fname_entry}")
        sum_entries[fname_entry] = digest_entry

    if sum_entries != verified_hashes:
        raise ValueError("SHA256SUMS.txt does not match verified manifest artifacts 1:1")

    if reject_unmanifested:
        actual_files = {p.name for p in release_dir.iterdir() if p.is_file() or p.is_symlink()}
        unmanifested = sorted(actual_files - expected_release_files)
        if unmanifested:
            raise ValueError(f"Unmanifested file(s) in release directory: {', '.join(unmanifested)}")

    return len(verified_hashes), (
        f"Release {version} ({len(verified_hashes)} artifacts, publisher={expected_publisher}) verified cleanly."
    )


def build_arg_parser() -> argparse.ArgumentParser:
    default_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--release-dir", type=Path, required=True, help="Directory containing latest.json, SHA256SUMS.txt, and artifacts")
    parser.add_argument("--expected-version", default="", help="Expected release version x.y.z (default: parsed from CMakeLists.txt)")
    parser.add_argument("--expected-publisher", default="JanusPic", help="Expected CMS certificate CN (default: JanusPic)")
    parser.add_argument("--repository", default="mrQzs/JanusPic", help="Expected GitHub owner/repo (default: mrQzs/JanusPic)")
    parser.add_argument("--ca-cert", type=Path, default=None, help="CA trust anchor PEM (or JANUS_RELEASE_CA_CERT env)")
    parser.add_argument(
        "--allow-partial-platforms",
        action="store_true",
        help="Allow a subset of the 8 canonical platform artifacts (default enforces all 8)",
    )
    parser.add_argument(
        "--reject-unmanifested",
        action="store_true",
        help="Reject any regular files in release-dir that are not manifested in latest.json or metadata/.p7s",
    )
    parser.add_argument("--root", type=Path, default=default_root, help="Repository root")
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    try:
        _, message = verify_release(
            release_dir=args.release_dir,
            repo_root=args.root.resolve(),
            expected_version=args.expected_version,
            expected_publisher=args.expected_publisher,
            repository=args.repository,
            ca_cert=args.ca_cert,
            allow_partial_platforms=args.allow_partial_platforms,
            reject_unmanifested=args.reject_unmanifested,
        )
    except Exception as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 1
    print(message)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
