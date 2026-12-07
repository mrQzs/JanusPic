"""Pure-stdlib + OpenSSL CLI fixture and negative-input generators."""

from __future__ import annotations

import base64
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
from typing import Any, Dict, List, Optional, Sequence, Tuple
from xml.sax.saxutils import escape as xml_escape
import zlib


_HEX_VERSION_RE = re.compile(r"(OpenSSL|LibreSSL)\s+(\d+)\.(\d+)\.(\d+)")


def inspect_openssl_cli(explicit_path: Optional[Path] = None) -> Tuple[Optional[Path], str, bool]:
    """Return (path, version_string, is_openssl_3_plus)."""
    candidates: List[Path] = []
    if explicit_path is not None:
        candidates.append(Path(explicit_path))
    env_bin = os.environ.get("JANUS_OPENSSL_BIN", "").strip()
    if env_bin:
        candidates.append(Path(env_bin))
    which_bin = shutil.which("openssl")
    if which_bin:
        candidates.append(Path(which_bin))
    home = Path.home()
    candidates.extend([
        home / "janus-deps" / "bin" / "openssl",
        home / "homebrew" / "opt" / "openssl@3" / "bin" / "openssl",
        home / "homebrew" / "bin" / "openssl",
        Path("C:/Users/MrQzs/miniconda3/Library/bin/openssl.exe"),
        Path("C:/Program Files/Git/usr/bin/openssl.exe"),
        Path("/opt/homebrew/opt/openssl@3/bin/openssl"),
        Path("/usr/local/opt/openssl@3/bin/openssl"),
        Path("/usr/bin/openssl"),
    ])

    seen: set = set()
    best_fallback: Optional[Tuple[Path, str, bool]] = None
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
        m = _HEX_VERSION_RE.search(ver_str)
        is_ossl3 = False
        if m and m.group(1) == "OpenSSL" and int(m.group(2)) >= 3:
            is_ossl3 = True
            return cand, ver_str, True
        if best_fallback is None:
            best_fallback = (cand, ver_str, is_ossl3)

    if best_fallback is not None:
        return best_fallback
    return None, "", False


def find_openssl_cli() -> Optional[Path]:
    """Locate an OpenSSL CLI binary, preferring OpenSSL >= 3.0."""
    path, _, _ = inspect_openssl_cli()
    return path


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def create_png_bytes(
    width: int = 16,
    height: int = 16,
    rgba: Tuple[int, int, int, int] = (255, 0, 0, 255),
) -> bytes:
    """Create a minimal valid 8-bit RGBA PNG in pure Python stdlib."""
    if width <= 0 or height <= 0:
        raise ValueError("PNG dimensions must be positive")
    r, g, b, a = (int(c) & 0xFF for c in rgba)
    row = b"\x00" + bytes([r, g, b, a]) * width
    raw = row * height
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(raw, level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )


def _jpeg_segment(marker: int, payload: bytes) -> bytes:
    return struct.pack(">BBH", 0xFF, marker, len(payload) + 2) + payload


def _build_minimal_exif_payload() -> bytes:
    # Exif\0\0 + little-endian TIFF with Orientation=1 (tag 0x0112)
    tiff_header = b"II" + struct.pack("<HI", 42, 8)
    # 1 IFD entry: tag=0x0112 (Orientation), type=3 (SHORT), count=1, value=1
    ifd = struct.pack("<H", 1) + struct.pack("<HHII", 0x0112, 3, 1, 1) + struct.pack("<I", 0)
    return b"Exif\x00\x00" + tiff_header + ifd


def _build_minimal_icc_segment_payload() -> bytes:
    # Minimal valid-header sRGB ICC profile stub wrapped in APP2 ICC_PROFILE chunk
    header = bytearray(128)
    struct.pack_into(">I", header, 0, 132)  # profile size
    header[4:8] = b"lcms"
    struct.pack_into(">I", header, 8, 0x02100000)  # v2.1
    header[12:16] = b"mntr"
    header[16:20] = b"RGB "
    header[20:24] = b"XYZ "
    header[36:40] = b"acsp"
    header[40:44] = b"APPL"
    tag_table = struct.pack(">I", 0)  # 0 tags minimal header
    icc_bytes = bytes(header) + tag_table
    return b"ICC_PROFILE\x00\x01\x01" + icc_bytes


def create_minimal_jpeg_bytes(
    with_exif: bool = True,
    with_icc: bool = True,
    width: int = 16,
    height: int = 16,
    corrupt: bool = False,
) -> bytes:
    """Create a minimal Baseline DCT JPEG with optional EXIF and ICC APP markers."""
    if corrupt:
        return b"\xFF\xD8\xFF\xE0\x00\x10JFIF\x00\x01\x01\x00\xFF\xDA\x00"

    if width <= 0 or height <= 0:
        raise ValueError("JPEG dimensions must be positive")

    parts: List[bytes] = [b"\xFF\xD8"]  # SOI
    # APP0 JFIF 1.01
    parts.append(_jpeg_segment(0xE0, b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00"))
    if with_exif:
        parts.append(_jpeg_segment(0xE1, _build_minimal_exif_payload()))
    if with_icc:
        parts.append(_jpeg_segment(0xE2, _build_minimal_icc_segment_payload()))

    # DQT: table 0 (8-bit precision), uniform quantization value 1
    parts.append(_jpeg_segment(0xDB, b"\x00" + (b"\x01" * 64)))
    # SOF0: 8-bit, height x width, 1 component (Y, 1x1 sampling, quant table 0)
    sof0 = struct.pack(">BHHBBBB", 8, height, width, 1, 1, 0x11, 0)
    parts.append(_jpeg_segment(0xC0, sof0))

    # DHT: DC table 0 -> symbol 0x00 has code length 1 (code '0')
    dc_counts = bytes([1] + [0] * 15)
    parts.append(_jpeg_segment(0xC4, b"\x00" + dc_counts + b"\x00"))
    # DHT: AC table 0 (0x10) -> symbol 0x00 (EOB) has code length 1 (code '0')
    ac_counts = bytes([1] + [0] * 15)
    parts.append(_jpeg_segment(0xC4, b"\x10" + ac_counts + b"\x00"))

    # SOS: 1 component id=1, DC=0 / AC=0, Ss=0, Se=63, Ah/Al=0
    sos = struct.pack(">BBBBBB", 1, 1, 0x00, 0, 63, 0)
    parts.append(_jpeg_segment(0xDA, sos))

    # Scan data: each 8x8 block needs 2 zero bits (DC diff=0, AC EOB)
    blocks_x = (width + 7) // 8
    blocks_y = (height + 7) // 8
    total_bits = blocks_x * blocks_y * 2
    scan_bytes = (total_bits + 7) // 8
    parts.append(b"\x00" * scan_bytes)
    parts.append(b"\xFF\xD9")  # EOI
    return b"".join(parts)


def create_cp936_zip(
    path: Path,
    entries: Dict[str, bytes],
    corrupt: bool = False,
) -> Path:
    """Create a ZIP archive with UTF-8 flag bit 11 cleared and GB18030/CP936 filenames."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if corrupt:
        path.write_bytes(b"PK\x03\x04\x14\x00\x00\x00TRUNCATED_CORRUPT_ZIP")
        return path

    local_chunks: List[bytes] = []
    central_chunks: List[bytes] = []
    offset = 0

    for name, data in entries.items():
        raw_name = name.encode("gb18030")
        crc = zlib.crc32(data) & 0xFFFFFFFF
        compressor = zlib.compressobj(level=6, wbits=-15)
        compressed = compressor.compress(data) + compressor.flush()
        if len(compressed) < len(data):
            method = 8
            payload = compressed
        else:
            method = 0
            payload = data

        flags = 0x0000  # Explicitly keep bit 11 (0x0800) cleared for legacy CP936/GB18030
        local_header = struct.pack(
            "<IHHHHHIIIHH",
            0x04034B50,
            20,
            flags,
            method,
            0,
            0x5421,
            crc,
            len(payload),
            len(data),
            len(raw_name),
            0,
        )
        local_chunks.append(local_header + raw_name + payload)

        central_header = struct.pack(
            "<IHHHHHHIIIHHHHHII",
            0x02014B50,
            20,
            20,
            flags,
            method,
            0,
            0x5421,
            crc,
            len(payload),
            len(data),
            len(raw_name),
            0,
            0,
            0,
            0,
            0,
            offset,
        )
        central_chunks.append(central_header + raw_name)
        offset += len(local_header) + len(raw_name) + len(payload)

    central_dir = b"".join(central_chunks)
    eocd = struct.pack(
        "<IHHHHIIH",
        0x06054B50,
        0,
        0,
        len(entries),
        len(entries),
        len(central_dir),
        offset,
        0,
    )
    path.write_bytes(b"".join(local_chunks) + central_dir + eocd)
    return path


def inspect_zip_raw_entries(zip_path: Path) -> List[Tuple[int, bytes]]:
    """Parse PKZIP central directory entries returning (flag_bits, raw_filename_bytes)."""
    data = Path(zip_path).read_bytes()
    eocd_pos = data.rfind(b"PK\x05\x06")
    if eocd_pos < 0 or eocd_pos + 22 > len(data):
        raise ValueError(f"Invalid ZIP EOCD in {zip_path}")
    _, _, _, total_entries, cd_size, cd_offset, _ = struct.unpack_from("<HHHHIIH", data, eocd_pos + 4)
    pos = cd_offset
    end = cd_offset + cd_size
    out: List[Tuple[int, bytes]] = []
    for _ in range(total_entries):
        if pos + 46 > end or data[pos : pos + 4] != b"PK\x01\x02":
            raise ValueError(f"Invalid central directory header at {pos}")
        flags = struct.unpack_from("<H", data, pos + 8)[0]
        name_len, extra_len, comment_len = struct.unpack_from("<HHH", data, pos + 28)
        name_start = pos + 46
        name_bytes = data[name_start : name_start + name_len]
        out.append((flags, name_bytes))
        pos = name_start + name_len + extra_len + comment_len
    return out


def _run_openssl(openssl_bin: Path, args: Sequence[str], cwd: Optional[Path] = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        [str(openssl_bin), *args],
        cwd=str(cwd) if cwd else None,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )


def create_test_ca_and_signer(
    out_dir: Path,
    publisher: str = "JanusPic",
    expired: bool = False,
    include_eku: bool = True,
) -> Tuple[Path, Path, Path]:
    """Mint a temporary CA + code-signing certificate via OpenSSL CLI.

    Returns (cert_pem, key_pem, cert_der). Also writes ``ca_cert.pem`` in out_dir.
    """
    openssl_bin = find_openssl_cli()
    if openssl_bin is None:
        raise RuntimeError("OpenSSL CLI not available to mint test certificates")

    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    ca_dir = out_dir / "_ca"
    (ca_dir / "newcerts").mkdir(parents=True, exist_ok=True)
    (ca_dir / "index.txt").write_text("", encoding="utf-8")
    (ca_dir / "serial").write_text("1000\n", encoding="utf-8")

    ca_key = out_dir / "ca_key.pem"
    ca_csr = out_dir / "ca.csr"
    ca_cert = out_dir / "ca_cert.pem"
    signer_key = out_dir / "signer_key.pem"
    signer_csr = out_dir / "signer.csr"
    signer_cert = out_dir / "signer_cert.pem"
    signer_der = out_dir / "signer_cert.der"

    eku_line = "extendedKeyUsage = codeSigning\n" if include_eku else ""
    cnf_path = out_dir / "openssl.cnf"
    cnf_path.write_text(
        f"""
[ ca ]
default_ca = CA_default

[ CA_default ]
dir               = {ca_dir.as_posix()}
certs             = $dir
new_certs_dir     = $dir/newcerts
database          = $dir/index.txt
serial            = $dir/serial
private_key       = {ca_key.as_posix()}
certificate       = {ca_cert.as_posix()}
default_md        = sha256
default_days      = 30
policy            = policy_loose
unique_subject    = no
copy_extensions   = none

[ policy_loose ]
commonName        = supplied

[ req ]
default_bits       = 2048
prompt             = no
default_md         = sha256
distinguished_name = req_dn

[ req_dn ]
CN = {publisher}

[ v3_ca ]
basicConstraints = critical, CA:TRUE
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash

[ v3_signer ]
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always,issuer
{eku_line}
""".strip()
        + "\n",
        encoding="utf-8",
    )

    ca_cnf = out_dir / "ca.cnf"
    ca_cnf.write_text(
        f"""
[ req ]
default_bits       = 2048
prompt             = no
default_md         = sha256
distinguished_name = ca_dn
x509_extensions    = v3_ca

[ ca_dn ]
CN = {publisher} Test Root CA

[ v3_ca ]
basicConstraints = critical, CA:TRUE
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash
""".strip()
        + "\n",
        encoding="utf-8",
    )

    res = _run_openssl(
        openssl_bin,
        [
            "req",
            "-new",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-keyout",
            str(ca_key),
            "-out",
            str(ca_csr),
            "-config",
            str(ca_cnf),
        ],
    )
    if res.returncode != 0:
        raise RuntimeError(f"Failed to create test CA CSR: {res.stderr}")

    now_ca = datetime.datetime.now(datetime.timezone.utc)
    ca_start = (now_ca - datetime.timedelta(minutes=5)).strftime("%Y%m%d%H%M%SZ")
    ca_end = (now_ca + datetime.timedelta(days=365)).strftime("%Y%m%d%H%M%SZ")
    res = _run_openssl(
        openssl_bin,
        [
            "ca",
            "-selfsign",
            "-batch",
            "-config",
            str(cnf_path),
            "-extensions",
            "v3_ca",
            "-startdate",
            ca_start,
            "-enddate",
            ca_end,
            "-in",
            str(ca_csr),
            "-out",
            str(ca_cert),
        ],
    )
    if res.returncode != 0:
        raise RuntimeError(f"Failed to self-sign test CA: {res.stderr}")

    res = _run_openssl(
        openssl_bin,
        [
            "req",
            "-new",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-keyout",
            str(signer_key),
            "-out",
            str(signer_csr),
            "-config",
            str(cnf_path),
        ],
    )
    if res.returncode != 0:
        raise RuntimeError(f"Failed to create signer CSR: {res.stderr}")

    ca_args = [
        "ca",
        "-batch",
        "-config",
        str(cnf_path),
        "-extensions",
        "v3_signer",
        "-in",
        str(signer_csr),
        "-out",
        str(signer_cert),
    ]
    if expired:
        ca_args.extend(["-startdate", "20200101000000Z", "-enddate", "20200102000000Z"])
    else:
        now = datetime.datetime.now(datetime.timezone.utc)
        start = (now - datetime.timedelta(minutes=5)).strftime("%Y%m%d%H%M%SZ")
        end = (now + datetime.timedelta(days=30)).strftime("%Y%m%d%H%M%SZ")
        ca_args.extend(["-startdate", start, "-enddate", end])

    res = _run_openssl(openssl_bin, ca_args)
    if res.returncode != 0:
        raise RuntimeError(f"Failed to sign signer cert: {res.stderr}")

    res = _run_openssl(
        openssl_bin,
        ["x509", "-in", str(signer_cert), "-outform", "DER", "-out", str(signer_der)],
    )
    if res.returncode != 0:
        raise RuntimeError(f"Failed to export DER cert: {res.stderr}")

    return signer_cert, signer_key, signer_der


def sign_cms_detached(
    content_path: Path,
    cert_pem: Path,
    key_pem: Path,
    out_p7s: Path,
    ca_cert_pem: Optional[Path] = None,
) -> Path:
    """Sign ``content_path`` with detached DER CMS signature ``out_p7s``."""
    openssl_bin = find_openssl_cli()
    if openssl_bin is None:
        raise RuntimeError("OpenSSL CLI not available for CMS signing")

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
        str(out_p7s),
    ]
    if ca_cert_pem is not None and Path(ca_cert_pem).is_file():
        args.extend(["-certfile", str(ca_cert_pem)])
    res = _run_openssl(openssl_bin, args)
    if res.returncode != 0:
        raise RuntimeError(f"openssl cms -sign failed: {res.stderr}")
    return Path(out_p7s)


def verify_cms_detached(
    content_path: Path,
    p7s_path: Path,
    ca_cert_pem: Optional[Path] = None,
    expected_publisher: Optional[str] = None,
    require_eku: bool = True,
) -> Tuple[bool, str]:
    """Verify detached DER CMS signature, expiry, publisher CN, and CodeSigning EKU."""
    openssl_bin = find_openssl_cli()
    if openssl_bin is None:
        return False, "OpenSSL CLI not available for CMS verification"
    if not Path(content_path).is_file() or not Path(p7s_path).is_file():
        return False, f"Missing content or .p7s file: {content_path}"

    verify_args = [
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
        "-out",
        os.devnull,
    ]
    if ca_cert_pem is not None:
        verify_args.extend(["-CAfile", str(ca_cert_pem)])
    else:
        verify_args.append("-noverify")

    res = _run_openssl(openssl_bin, verify_args)
    if res.returncode != 0:
        return False, f"CMS signature verification failed: {res.stderr.strip()}"

    certs_proc = _run_openssl(
        openssl_bin,
        ["pkcs7", "-inform", "DER", "-in", str(p7s_path), "-print_certs"],
    )
    if certs_proc.returncode != 0 or "BEGIN CERTIFICATE" not in certs_proc.stdout:
        return False, f"Unable to extract signer certificate from {p7s_path.name}"

    pem_blocks = [
        chunk.strip() + "\n-----END CERTIFICATE-----\n"
        for chunk in certs_proc.stdout.split("-----END CERTIFICATE-----")
        if "-----BEGIN CERTIFICATE-----" in chunk
    ]
    leaf_pem = ""
    for block in pem_blocks:
        start_idx = block.find("-----BEGIN CERTIFICATE-----")
        cand = block[start_idx:]
        ca_chk = subprocess.run(
            [str(openssl_bin), "x509", "-noout", "-ext", "basicConstraints"],
            input=cand,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=15,
        )
        if "CA:TRUE" not in ca_chk.stdout:
            leaf_pem = cand
            break
    if not leaf_pem:
        leaf_pem = pem_blocks[0][pem_blocks[0].find("-----BEGIN CERTIFICATE-----") :]
    subj_proc = subprocess.run(
        [str(openssl_bin), "x509", "-noout", "-subject", "-nameopt", "sep_multiline,sname,utf8,esc_ctrl"],
        input=leaf_pem,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=15,
    )
    if subj_proc.returncode != 0:
        return False, f"Failed to inspect signer x509 subject: {subj_proc.stderr}"
    if expected_publisher:
        cns = re.findall(r"^\s+CN=(.*)$", subj_proc.stdout, flags=re.MULTILINE)
        if len(cns) != 1 or cns[0] != expected_publisher:
            got_cn = cns[0] if len(cns) == 1 else cns
            return False, f"Publisher CN mismatch: expected '{expected_publisher}', got '{got_cn}'"
    if require_eku:
        eku_proc = subprocess.run(
            [str(openssl_bin), "x509", "-noout", "-ext", "extendedKeyUsage"],
            input=leaf_pem,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=15,
        )
        if eku_proc.returncode != 0:
            return False, f"Failed to inspect signer x509 EKU: {eku_proc.stderr}"
        eku_info = eku_proc.stdout
        if (
            "X509v3 Extended Key Usage" not in eku_info
            or ("Code Signing" not in eku_info and "1.3.6.1.5.5.7.3.3" not in eku_info)
        ):
            return False, "Missing required Code Signing EKU (1.3.6.1.5.5.7.3.3)"
    return True, "CMS signature, validity window, publisher CN, and EKU verified"


def _sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def create_jplug_bundle(
    out_dir: Path,
    plugin_id: str = "org.janus.test.sample",
    version: str = "1.0.0",
    platform: str = "linux-x64",
    abi: str = "janus-plugin-2.3",
    tamper_bytes: bool = False,
    symlink_escape: bool = False,
    oversize: bool = False,
    file_count_override: int = 0,
    long_path: bool = False,
    expired_cert: bool = False,
    missing_eku: bool = False,
    sign: bool = True,
) -> Dict[str, Any]:
    """Generate a synthetic .jplug + .p7s + plugins-catalog.json bundle."""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    short_id = plugin_id.split(".")[-1]
    ext = {"windows-x64": "dll", "darwin-arm64": "dylib", "darwin-x64": "dylib"}.get(platform, "so")
    entry_name = f"{short_id}.{ext}"

    metadata = {
        "manifest_version": 1,
        "id": plugin_id,
        "name": "Sample Test Plugin",
        "version": version,
        "abi": abi,
        "load_mode": "in-process",
        "lazy": True,
        "tier": 1,
        "author": "JanusPic",
        "license": "MIT",
        "category": "test",
        "permissions": [],
        "depends_on": [],
        "third_party": [],
        "ui_anchors": ["menu.tools"],
    }
    manifest_bytes = json.dumps(metadata, indent=2).encode("utf-8")
    bin_bytes = b"\x7fELF_SYNTHETIC_JANUS_PLUGIN" if ext == "so" else b"JANUS_SYNTHETIC_PLUGIN_BIN"

    files_list: List[Dict[str, Any]] = [
        {
            "path": "plugin.json",
            "size": len(manifest_bytes),
            "sha256": _sha256_hex(manifest_bytes),
            "data": base64.b64encode(manifest_bytes).decode("ascii"),
        },
        {
            "path": entry_name,
            "size": len(bin_bytes),
            "sha256": _sha256_hex(bin_bytes),
            "data": base64.b64encode(bin_bytes).decode("ascii"),
        },
    ]

    if symlink_escape:
        files_list.append({
            "path": "../escape.txt",
            "size": 4,
            "sha256": _sha256_hex(b"evil"),
            "data": base64.b64encode(b"evil").decode("ascii"),
            "is_symlink": True,
        })
    if long_path:
        long_name = "assets/" + ("a" * 225) + ".png"
        png = create_png_bytes(2, 2)
        files_list.append({
            "path": long_name,
            "size": len(png),
            "sha256": _sha256_hex(png),
            "data": base64.b64encode(png).decode("ascii"),
        })
    if file_count_override > 0:
        for idx in range(file_count_override):
            blob = f"extra-{idx}".encode("ascii")
            files_list.append({
                "path": f"res/item_{idx}.txt",
                "size": len(blob),
                "sha256": _sha256_hex(blob),
                "data": base64.b64encode(blob).decode("ascii"),
            })
    if oversize:
        # Declare an entry exceeding the 32 MiB single-file limit without allocating 64 MiB on disk
        files_list.append({
            "path": "res/huge.png",
            "size": (33 * 1024 * 1024),
            "sha256": _sha256_hex(b"huge"),
            "data": base64.b64encode(b"huge").decode("ascii"),
        })

    host_info = {
        "version": "2.0.0",
        "qtVersion": "6.10.1",
        "abi": abi,
        "platform": platform,
        "buildType": "Release",
    }
    jplug_obj = {
        "schema": 1,
        "metadata": metadata,
        "description": metadata["name"],
        "host": host_info,
        "files": files_list,
    }
    jplug_bytes = json.dumps(jplug_obj, separators=(",", ":")).encode("utf-8")
    jplug_name = f"JanusPic-plugin-{plugin_id}-{version}-host-2.0.0-{platform}.jplug"
    jplug_path = out_dir / jplug_name
    jplug_path.write_bytes(jplug_bytes)

    now = datetime.datetime.now(datetime.timezone.utc)
    catalog_obj = {
        "schema": 1,
        "generatedAt": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "expiresAt": (now + datetime.timedelta(days=30)).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "entries": [
            {
                "metadata": metadata,
                "description": metadata["name"],
                "maintainer": "official",
                "host": host_info,
                "package": {
                    "url": f"https://github.com/mrQzs/JanusPic/releases/download/v2.0.0/{jplug_name}",
                    "sha256": _sha256_hex(jplug_bytes),
                    "size": len(jplug_bytes),
                },
            }
        ],
    }
    catalog_path = out_dir / "plugins-catalog.json"
    catalog_path.write_bytes(json.dumps(catalog_obj, separators=(",", ":")).encode("utf-8"))

    cert_pem = key_pem = cert_der = ca_cert_pem = None
    jplug_p7s = out_dir / f"{jplug_name}.p7s"
    catalog_p7s = out_dir / "plugins-catalog.json.p7s"

    if sign:
        certs_dir = out_dir / "_certs"
        cert_pem, key_pem, cert_der = create_test_ca_and_signer(
            certs_dir,
            publisher="JanusPic",
            expired=expired_cert,
            include_eku=not missing_eku,
        )
        ca_cert_pem = certs_dir / "ca_cert.pem"
        sign_cms_detached(jplug_path, cert_pem, key_pem, jplug_p7s, ca_cert_pem=ca_cert_pem)
        sign_cms_detached(catalog_path, cert_pem, key_pem, catalog_p7s, ca_cert_pem=ca_cert_pem)

    if tamper_bytes:
        raw = bytearray(jplug_path.read_bytes())
        raw[-2] = ord("X") if raw[-2] != ord("X") else ord("Y")
        jplug_path.write_bytes(bytes(raw))

    return {
        "out_dir": out_dir,
        "jplug_path": jplug_path,
        "jplug_p7s": jplug_p7s,
        "catalog_path": catalog_path,
        "catalog_p7s": catalog_p7s,
        "cert_pem": cert_pem,
        "ca_cert_pem": ca_cert_pem,
        "cert_der": cert_der,
    }


_RELEASE_ARTIFACT_FILENAMES: Dict[str, Tuple[str, str]] = {
    "windows-x64-installer": ("JanusPic-{ver}-windows-x64-setup.exe", "authenticode"),
    "windows-x64-portable": ("JanusPic-{ver}-portable-x64.zip", "cms-detached"),
    "darwin-arm64-dmg": ("JanusPic-{ver}-darwin-arm64.dmg", "apple-notarized+cms-detached"),
    "darwin-arm64-zip": ("JanusPic-{ver}-darwin-arm64.app.zip", "apple-notarized+cms-detached"),
    "darwin-x64-dmg": ("JanusPic-{ver}-darwin-x64.dmg", "apple-notarized+cms-detached"),
    "linux-x64-appimage": ("JanusPic-{ver}-linux-x86_64.AppImage", "cms-detached"),
    "linux-x64-deb": ("JanusPic-{ver}-linux-amd64.deb", "cms-detached"),
    "harmony-arm64-hap": ("JanusPic-{ver}-harmony-arm64.hap", "ohos-hap+cms-detached"),
}


def create_release_bundle(
    out_dir: Path,
    version: str = "2.1.0",
    platforms: Sequence[str] = (
        "windows-x64-installer",
        "windows-x64-portable",
        "darwin-arm64-dmg",
        "darwin-arm64-zip",
        "darwin-x64-dmg",
        "linux-x64-appimage",
        "linux-x64-deb",
        "harmony-arm64-hap",
    ),
    corrupt_sha: bool = False,
    bad_size: bool = False,
    bad_url: bool = False,
    missing_artifact: bool = False,
    corrupt_sig: bool = False,
    bad_schema: bool = False,
    bad_published_at: bool = False,
    sign: bool = True,
) -> Path:
    """Create a synthetic multi-platform release bundle matching S12 §3.3."""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    repo = "mrQzs/JanusPic"
    artifacts: Dict[str, Any] = {}
    checksum_lines: List[str] = []

    certs_dir = out_dir / "_certs"
    cert_pem = key_pem = ca_cert_pem = None
    if sign and find_openssl_cli() is not None:
        cert_pem, key_pem, _ = create_test_ca_and_signer(certs_dir, publisher="JanusPic")
        ca_cert_pem = certs_dir / "ca_cert.pem"

    for idx, kind in enumerate(platforms):
        if kind not in _RELEASE_ARTIFACT_FILENAMES:
            raise ValueError(f"Unsupported artifact kind: {kind}")
        tmpl, sig_policy = _RELEASE_ARTIFACT_FILENAMES[kind]
        fname = tmpl.format(ver=version)
        fpath = out_dir / fname
        payload = f"SYNTHETIC_JANUSPIC_ARTIFACT:{kind}:{version}\n".encode("utf-8") * (16 + idx)
        if not (missing_artifact and idx == len(platforms) - 1):
            fpath.write_bytes(payload)
            if cert_pem and key_pem:
                sign_cms_detached(fpath, cert_pem, key_pem, out_dir / f"{fname}.p7s", ca_cert_pem=ca_cert_pem)

        sha = _sha256_hex(payload)
        size = len(payload)
        url = f"https://github.com/{repo}/releases/download/v{version}/{fname}"

        if corrupt_sha and idx == 0:
            sha = ("0" if sha[0] != "0" else "1") + sha[1:]
        if bad_size and idx == 0:
            size = (513 * 1024 * 1024)
        if bad_url and idx == 0:
            url = f"https://evil.example.invalid/{fname}"

        artifacts[kind] = {
            "url": url,
            "sha256": sha,
            "size": size,
            "signature": sig_policy,
        }
        checksum_lines.append(f"{sha}  {fname}")

    manifest = {
        "schema": 99 if bad_schema else 1,
        "version": version,
        "publishedAt": "not-a-timestamp" if bad_published_at else "2026-12-03T12:00:00Z",
        "releaseNotesUrl": f"https://github.com/{repo}/releases/tag/v{version}",
        "artifacts": artifacts,
    }
    latest_path = out_dir / "latest.json"
    latest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    sums_path = out_dir / "SHA256SUMS.txt"
    sums_path.write_text("\n".join(checksum_lines) + "\n", encoding="utf-8")

    if cert_pem and key_pem:
        sign_cms_detached(latest_path, cert_pem, key_pem, out_dir / "latest.json.p7s", ca_cert_pem=ca_cert_pem)
        sign_cms_detached(sums_path, cert_pem, key_pem, out_dir / "SHA256SUMS.txt.p7s", ca_cert_pem=ca_cert_pem)
        if corrupt_sig:
            p7s = out_dir / "latest.json.p7s"
            raw = bytearray(p7s.read_bytes())
            raw[len(raw) // 2] ^= 0xFF
            p7s.write_bytes(bytes(raw))

    return out_dir


def _write_text(root: Path, rel_path: str, content: str) -> Path:
    target = root / rel_path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(content, encoding="utf-8")
    return target


def create_synthetic_repo(root: Path, variant: str = "valid") -> Path:
    """Create a minimal valid cross-platform JanusPic repo tree with optional defect injection."""
    root = Path(root)
    root.mkdir(parents=True, exist_ok=True)

    # 1. CMakePresets.json
    presets: Dict[str, Any] = {
        "version": 6,
        "cmakeMinimumRequired": {"major": 3, "minor": 28, "patch": 0},
        "configurePresets": [
            {"name": "ci-vs-x64", "inherits": "vs-x64", "cacheVariables": {"JANUS_ENABLE_THIRDPARTY": "OFF"}},
            {"name": "vs-x64", "generator": "Visual Studio 17 2022", "cacheVariables": {"CMAKE_CXX_STANDARD": "20"}},
            {"name": "ninja-x64-debug", "generator": "Ninja", "cacheVariables": {"CMAKE_BUILD_TYPE": "Debug"}},
            {"name": "ninja-x64-release", "generator": "Ninja", "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"}},
            {
                "name": "linux-x64-debug",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Linux"},
                "cacheVariables": {"CMAKE_BUILD_TYPE": "Debug"},
            },
            {
                "name": "linux-x64-release",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Linux"},
                "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
            },
            {
                "name": "linux-arm64-release",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Linux"},
                "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
            },
            {
                "name": "macos-arm64-release",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Darwin"},
                "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
            },
            {
                "name": "macos-x64-release",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Darwin"},
                "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
            },
            {
                "name": "ohos-arm64-release",
                "generator": "Ninja",
                "condition": {"type": "equals", "lhs": "${hostSystemName}", "rhs": "Linux"},
                "toolchainFile": "${sourceDir}/cmake/toolchains/ohos.cmake",
                "cacheVariables": {"JANUS_HEADLESS_CORE_ONLY": "ON"},
            },
        ],
    }
    if variant == "missing_preset":
        presets["configurePresets"] = [p for p in presets["configurePresets"] if p["name"] != "ci-vs-x64"]
    elif variant == "missing_preset_condition":
        for p in presets["configurePresets"]:
            if p["name"] == "linux-x64-release":
                p.pop("condition", None)
    _write_text(root, "CMakePresets.json", json.dumps(presets, indent=2) + "\n")

    # 2. CMakeLists & cmake/
    root_cmake = """cmake_minimum_required(VERSION 3.28)
project(JanusPic VERSION 2.0.0 LANGUAGES CXX)
option(JANUS_REQUIRE_EXACT_QT_PATCH "Require exact Qt patch" ${WIN32})
option(JANUS_ENABLE_QRHI_WIDGET "Enable QRhiWidget" ON)
option(JANUS_HEADLESS_CORE_ONLY "Headless core only" OFF)
option(JANUS_PLUGINS_HEADLESS "Headless plugins" OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_MACOSX_RPATH ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
if(WIN32)
    set(JANUS_QT_ROOT "C:/Qt/6.10.1/msvc2022_64" CACHE PATH "Qt root")
endif()
"""
    if variant == "unguarded_win32_cmake":
        root_cmake += "target_link_libraries(janus-core PRIVATE windowscodecs)\n"
    _write_text(root, "CMakeLists.txt", root_cmake)

    _write_text(
        root,
        "cmake/JanusHelpers.cmake",
        """function(janus_add_plugin target_name)
  if(APPLE)
    set_target_properties(${target_name} PROPERTIES SUFFIX ".dylib" BUILD_RPATH "@loader_path/../../Frameworks;@loader_path/..")
  elseif(UNIX)
    set_target_properties(${target_name} PROPERTIES BUILD_RPATH "$ORIGIN/../..;$ORIGIN")
  endif()
endfunction()
""",
    )
    third_party_cmake = """set(JANUS_THIRDPARTY_MODE "SYSTEM_OR_VCPKG")
if(WIN32)
  set(JANUS_THIRDPARTY_MODE "LOCAL_WIN32")
elseif(JANUS_PLATFORM_HARMONY)
  set(JANUS_THIRDPARTY_MODE "OHOS_PREBUILT")
endif()
option(JANUS_ENABLE_THIRDPARTY "Enable third-party codecs" ON)
if(NOT JANUS_ENABLE_THIRDPARTY)
  foreach(f TIFF LIBRAW LIBHEIF LIBARCHIVE LIBJXL LIBEXIF BREAKPAD JPEGTRAN ZLIB)
    set(JANUS_HAS_${f} FALSE CACHE BOOL "" FORCE)
  endforeach()
  if(JANUS_REQUIRE_ARCHIVE)
    message(FATAL_ERROR "JANUS_REQUIRE_ARCHIVE needs JANUS_ENABLE_THIRDPARTY=ON")
  endif()
endif()
"""
    if variant == "legacy_3rdparty_cmake":
        third_party_cmake += "# fake active\nfind_package(Tesseract REQUIRED)\nset(OLD 3rdparty/opencv)\n"
    _write_text(root, "cmake/JanusThirdParty.cmake", third_party_cmake)
    _write_text(root, "cmake/JanusThirdPartyWin32.cmake", "# win32\n")
    _write_text(root, "cmake/JanusThirdPartyPosix.cmake", "# posix\n")
    _write_text(root, "cmake/JanusThirdPartyOhos.cmake", "# ohos\n")
    _write_text(root, "cmake/toolchains/ohos.cmake", "set(CMAKE_SYSTEM_NAME OHOS)\nset(OHOS_ARCH arm64-v8a)\nset(CMAKE_C_COMPILER_TARGET aarch64-linux-ohos)\n")
    _write_text(root, "vcpkg.json", '{"name": "januspic", "version-string": "2.0.0", "dependencies": ["tiff", "libraw", "libheif", "libjxl", "libarchive", "libexif", "libjpeg-turbo"]}\n')

    # 3. dependency-boundaries.json
    boundaries = {
        "layers": {
            "base": {"root": "base", "headers": "janus/base", "allows": []},
            "sdk": {"root": "plugin-sdk", "headers": "janus/plugin", "allows": ["base"]},
            "core": {"root": "core", "headers": "janus/core", "allows": ["base", "sdk"]},
            "imgkernel": {"root": "libs/imgkernel", "headers": "janus/imgkernel", "allows": ["base"]},
            "ai": {"root": "libs/ai", "headers": "janus/ai", "allows": ["base"]},
            "ui-kit": {"root": "ui-kit", "headers": "janus/uikit", "allows": ["base", "sdk", "core"]},
            "ui": {"root": "ui", "headers": "janus/ui", "allows": ["base", "sdk", "core", "ui-kit"]},
            "app": {"root": "app", "headers": "janus/app", "allows": ["base", "sdk", "core", "ui"]},
            "plugins": {"root": "plugins", "headers": "janus/plugins", "allows": ["base", "sdk", "core", "ui-kit", "imgkernel", "ai"]},
            "shell": {"root": "shell", "headers": "", "allows": []},
            "tests": {"root": "tests", "headers": "", "allows": []},
        },
        "exceptions": [],
    }
    _write_text(root, "cmake/dependency-boundaries.json", json.dumps(boundaries, indent=2) + "\n")

    # 4. base/, spi/, PathSemantics, FutureResult
    spi_leak = "#include <QString>\n" if variant == "spi_qt_leak" else ""
    _write_text(root, "base/include/janus/spi/SpiTypes.h", "#pragma once\n#include <cstdint>\n#include <string>\nstruct PixelBuffer {};\n")
    _write_text(root, "base/include/janus/spi/CorePlatformSpi.h", f"#pragma once\n{spi_leak}#include <string>\nclass IMonitorColorProfileProvider {{}};\n")
    _write_text(root, "base/include/janus/spi/InfraPlatformSpi.h", "#pragma once\n#include <string>\nclass IAutostartService {};\n")
    _write_text(root, "base/include/janus/spi/UiShellPlatformSpi.h", "#pragma once\n#include <cstdint>\nstruct ShellCapabilities {};\nclass IFileAssociationService {};\nclass IHostShellService {};\nclass IShareService {};\nclass IWallpaperService {};\nclass IWindowChromeBridge {};\nclass ITrayHostAdapter {};\nclass IScreenCaptureBackend {};\nclass IAppUpdateService {};\nclass IPrinterStatusService {};\n")
    _write_text(root, "base/include/janus/base/FutureResult.h", "#pragma once\n#include <QFuture>\ntemplate <typename T> auto getRes(QFuture<T>& f) { f.onFailed([](){}); return f.takeResult(); }\n")
    _write_text(root, "base/include/janus/base/PathSemantics.h", "#pragma once\nstruct PathSemantics { static bool isCaseSensitiveAt(); };\n")
    _write_text(root, "base/src/SingleInstanceGuard.cpp", 'const char* kIpcEnv = "XDG_RUNTIME_DIR";\n')
    _write_text(root, "base/src/platform/linux/PerfProcessSampler_linux.cpp", 'const char* kStatm = "/proc/self/statm";\n')
    _write_text(root, "base/src/platform/macos/PerfProcessSampler_mac.mm", 'void sampleProc() { (void)sizeof(&proc_pidinfo); }\n')
    for f in (
        "AutostartManager_linux.cpp",
        "GlobalHotkeyManager_linux.cpp",
    ):
        _write_text(root, f"base/src/platform/linux/{f}", "// linux\n")
    for f in ("AutostartManager_mac.mm", "GlobalHotkeyManager_mac.mm"):
        _write_text(root, f"base/src/platform/macos/{f}", "// mac\n")
    if variant == "win32_in_base":
        _write_text(root, "base/src/Bad.cpp", "#ifdef Q_OS_WIN\n#include <windows.h>\n#endif\n")
    if variant == "private_header_in_base":
        _write_text(root, "base/src/Private.h", "#pragma once\n")
        _write_text(root, "base/include/janus/base/Expose.h", '#pragma once\n#include "../../../src/Private.h"\n')
    if variant == "forbidden_base_ui_include":
        _write_text(root, "base/src/BadLink.cpp", '#include "janus/ui/MainWindow.h"\n')

    _write_text(root, "base/CMakeLists.txt", "if(WIN32 AND JANUS_ENABLE_BREAKPAD)\n  target_link_libraries(janus-base PRIVATE breakpad)\nendif()\n")

    # 5. core/, CoreFacade, DisplayColor, ArchiveExtractor
    core_cmake = (
        "if(WIN32)\n"
        "  target_link_libraries(janus-core PRIVATE windowscodecs ole32)\n"
        "endif()\n"
        "if(WIN32 AND JANUS_TIFF_RUNTIME_DLLS)\n"
        "  add_custom_command(TARGET janus-core POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${JANUS_TIFF_RUNTIME_DLLS} $<TARGET_FILE_DIR:janus-core>)\n"
        "endif()\n"
    )
    if variant == "unguarded_dll_copy":
        core_cmake = "add_custom_command(TARGET janus-core POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${JANUS_TIFF_RUNTIME_DLLS} $<TARGET_FILE_DIR:janus-core>)\n"
    _write_text(root, "core/CMakeLists.txt", core_cmake)

    qscreen_leak = "class QScreen;\n" if variant == "qscreen_in_core_hdr" else ""
    _write_text(root, "core/include/janus/core/DisplayColor.h", f"#pragma once\n{qscreen_leak}struct DisplayScreenDescriptor {{}};\n")
    facade_leak = "#include <QString>\n" if variant == "core_facade_qt_leak" else ""
    _write_text(root, "core/include/janus/facade/CoreFacade.h", f"#pragma once\n{facade_leak}#include <string>\nclass ITileSurfaceProvider {{}};\nstruct DocumentStateSnapshot {{}};\n")
    archive_src = "archive_read_open_filename(a, QFile::encodeName(p).constData(), 16384);\nQStringDecoder decoder(\"GB18030\");\n// iconv fallback\n"
    if variant == "archive_wide_path_unguarded":
        archive_src = "archive_read_open_filename_w(a, p);\n"
    _write_text(root, "core/src/ArchiveExtractor.cpp", archive_src)
    _write_text(root, "core/src/CoreContext.cpp", "// clean core context without unconditional windows.h\n")
    for name in ("DirectoryNavigator.cpp", "RecentFiles.cpp", "EditRecord.cpp", "LibraryIndexStore.cpp"):
        _write_text(root, f"core/src/{name}", "// uses PathSemantics\n")
    if variant == "win32_in_core":
        _write_text(root, "core/src/Bad.cpp", "#ifdef Q_OS_WIN\nint x = 1;\n#endif\n")
    else:
        # Include comments containing Q_OS_WIN/QScreen to verify comment-stripping avoids false positives!
        _write_text(root, "core/src/CleanComments.cpp", '// Comment mentioning #ifdef Q_OS_WIN and QScreen and <windows.h>\nauto s = R"(#include <windows.h>)";\n')
    for os_name, fname in (
        ("win", "DisplayColor_win.cpp"),
        ("macos", "DisplayColor_mac.mm"),
        ("linux", "DisplayColor_linux.cpp"),
        ("harmony", "DisplayColor_ohos.cpp"),
    ):
        _write_text(root, f"core/src/platform/{os_name}/{fname}", f"// {os_name}\n")
    _write_text(root, "core/src/platform/macos/SystemThumbnailer_mac.mm", "// mac\n")
    _write_text(root, "core/src/platform/macos/VideoThumbnailer_mac.mm", "// mac\n")
    _write_text(root, "core/src/platform/linux/SystemThumbnailer_linux.cpp", "// linux\n")
    _write_text(root, "core/src/platform/linux/VideoThumbnailer_linux.cpp", "// linux\n")

    # 6. plugin-sdk/
    qwidget_leak = "class QWidget;\nQWidget* bad();\n" if variant == "iedit_qwidget_leak" else ""
    _write_text(root, "plugin-sdk/include/janus/plugin/IEditOperationBase.h", f"#pragma once\n{qwidget_leak}struct ParamSchema {{ const char* kinds = \"slider toggle enum color cropRect point2d file\"; }};\n")
    _write_text(root, "plugin-sdk/include/janus/plugin/ThemeTypes.h", """#pragma once
namespace janus::plugin {
enum class ThemeMode { Light, Dark };
enum class ThemeToken {
    Stage, StageEdge, Surface, SurfaceRaised, SurfaceSunken, SurfaceHover, SurfaceActive,
    Hairline, HairlineStrong, Text, TextMuted, TextFaint, TextOnAccent,
    AccentCyan, AccentCyanHover, AccentCyanPress, AccentCyanSoft, AccentCyanLine,
    AccentMagenta, AccentMagentaHover, AccentMagentaPress, AccentMagentaSoft, AccentMagentaLine,
    Success, Warning, Danger, Count
};
}
""")
    _write_text(root, "plugin-sdk/src/MarketSignature.cpp", 'bool verifyCms() { return CMS_verify(nullptr, nullptr, nullptr, nullptr, nullptr, 0) == 1; }\n')
    _write_text(root, "plugin-sdk/src/PluginManager.cpp", 'const char* kHostPlatform = JANUS_HOST_PLATFORM;\n')

    # 7. ui-kit/
    _write_text(root, "ui-kit/include/janus/uikit/ThemeTokens.h", """#pragma once
namespace janus::uikit {
enum class ChromeToken {
    Chrome, AccentInk, AccentRing, AccentFillTop, AccentFillBottom,
    AccentHoverTop, AccentHoverBottom, HoverWash, PressWash, DangerHover,
    DangerPress, DangerSoft, WarningSoft, Scrim, OverlayCanvas,
    OverlayText, OverlayTextMuted, OverlayAccent, OverlayAccentInk, Count
};
}
""")
    _write_text(root, "ui-kit/src/ThemeTokens.cpp", """#include "janus/uikit/ThemeTokens.h"
constexpr Srgb kLight[] = {
    {0xE6E6E6, 1.0}, {0xDADADC, 1.0}, {0xFFFFFF, 1.0}, {0xFFFFFF, 1.0}, {0xF5F5F6, 1.0},
    {0xF0F0F2, 1.0}, {0xE4E4E8, 1.0}, {0xE2E2E6, 1.0}, {0xC9CAD0, 1.0}, {0x121722, 1.0},
    {0x4B5161, 1.0}, {0x626876, 1.0}, {0x06222B, 1.0}, {0x52E4FC, 1.0}, {0x3CD9F5, 1.0},
    {0x1FC6E9, 1.0}, {0xDDF7FC, 1.0}, {0x0089C7, 1.0}, {0x52E4FC, 1.0}, {0x3CD9F5, 1.0},
    {0x1FC6E9, 1.0}, {0xDDF7FC, 1.0}, {0x0089C7, 1.0}, {0x1F7A47, 1.0}, {0x9A5800, 1.0}, {0xC0391B, 1.0}
};
constexpr Srgb kDark[] = {
    {0x161616, 1.0}, {0x101011, 1.0}, {0x111113, 1.0}, {0x1A1A1E, 1.0}, {0x0D0D0F, 1.0},
    {0x1F1F24, 1.0}, {0x26262B, 1.0}, {0x26262B, 1.0}, {0x393A41, 1.0}, {0xF2F2F4, 1.0},
    {0xA9ACB5, 1.0}, {0x8B8E98, 1.0}, {0xFFFFFF, 1.0}, {0xB60651, 1.0}, {0xCC0A5D, 1.0},
    {0x9E0547, 1.0}, {0x3C0E23, 1.0}, {0xFF4F9D, 1.0}, {0xB60651, 1.0}, {0xCC0A5D, 1.0},
    {0x9E0547, 1.0}, {0x3C0E23, 1.0}, {0xFF4F9D, 1.0}, {0x4CC38A, 1.0}, {0xF0A43A, 1.0}, {0xFF7A5C, 1.0}
};
""")
    _write_text(root, "ui-kit/src/platform/linux/ScreenshotCapture_linux.cpp", "// linux\n")

    # 8. ui/, shaders, app/, shell/, plugins/, libs/ai/
    _write_text(root, "ui/CMakeLists.txt", 'qt_add_shaders(janus-ui "janus_shaders" GLSL "300 es,330" HLSL "50" MSL "12" SPIRV FILES resources/shaders/residency.vert resources/shaders/residency.frag)\n')
    ubo_block = "layout(std140, binding = 0) uniform Params {\n    mat4 u_mvp;\n    vec4 u_rect;\n    vec4 u_uv;\n    vec4 u_flags;\n};\n"
    if variant == "bad_shader_ubo":
        ubo_block = "layout(std430, binding = 0) uniform Params { float x; };\n"
    _write_text(root, "ui/resources/shaders/residency.vert", f"#version 440\n{ubo_block}void main() {{}}\n")
    _write_text(root, "ui/resources/shaders/residency.frag", f"#version 440\n{ubo_block}void main() {{}}\n")
    _write_text(root, "ui/include/janus/ui/MainWindow.h", "#pragma once\n")
    ui_main = "// clean ui\n"
    if variant == "dwmapi_in_ui":
        ui_main = "#include <dwmapi.h>\nvoid f() { DwmExtendFrameIntoClientArea(nullptr, nullptr); }\n"
    _write_text(root, "ui/src/MainWindow.cpp", ui_main)
    _write_text(root, "ui/src/GpuProbe.cpp", 'const char* kSwRenderers[] = {"llvmpipe", "lavapipe", "swiftshader"}; int kCpuType = VK_PHYSICAL_DEVICE_TYPE_CPU;\n')
    _write_text(root, "ui/src/RhiResidencyWidget.cpp", 'const char* kPixelFormat = "Format_RGBA8888";\n')
    _write_text(root, "ui-kit/src/platform/macos/ScreenshotCapture_mac.mm", "// mac\n")
    _write_text(root, "ui/src/platform/macos/MacWindowChrome.mm", "// mac\n")
    for f in ("FileAssociation_linux.cpp", "WallpaperService_linux.cpp", "HostShellService_linux.cpp", "PrinterStatusService_linux.cpp"):
        _write_text(root, f"ui/src/platform/linux/{f}", "// linux\n")

    _write_text(root, "app/src/main.cpp", "void initApp() { AppPlatformBootstrap b; QFileOpenEvent* ev = nullptr; auto dirs = PlatformPaths::pluginSearchDirectories(); }\n")
    _write_text(
        root,
        "app/resources/Info.plist.in",
        '<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>\n'
        '<key>CFBundleDocumentTypes</key><array><dict><key>LSItemContentTypes</key><array>'
        + "".join(f"<string>public.type{i}</string>" for i in range(16))
        + "</array></dict></array>\n"
        "<key>NSScreenCaptureUsageDescription</key><string>Capture</string>\n"
        "<key>NSAppleEventsUsageDescription</key><string>AppleEvents</string>\n"
        "</dict></plist>\n",
    )
    if variant == "bad_plist":
        _write_text(root, "app/resources/Info.plist.in", '<?xml version="1.0"?><plist version="1.0"><dict></dict></plist>\n')
    _write_text(
        root,
        "app/resources/entitlements.plist",
        '<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>'
        "<key>com.apple.security.cs.allow-jit</key><false/>"
        "<key>com.apple.security.cs.disable-library-validation</key><true/>"
        "</dict></plist>\n",
    )
    (root / "app/resources/JanusPic.icns").write_bytes(b"icns\x00\x00\x00\x10ic08\x00\x00\x00\x08")
    desktop_content = "[Desktop Entry]\nName=JanusPic\nExec=januspic %F\nType=Application\nMimeType=image/png;image/jpeg;image/jxl;image/avif;image/heic;image/x-exr;\n"
    mime_content = '<?xml version="1.0" encoding="UTF-8"?>\n<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info"><mime-type type="image/jxl"><glob pattern="*.jxl"/></mime-type></mime-info>\n'
    if variant == "bad_desktop_xml":
        desktop_content = "[Desktop Entry]\nName=JanusPic\nMimeType=image/png;\n"
        mime_content = "<mime-info><broken></mime-info>"
    _write_text(root, "app/resources/com.janus.JanusPic.desktop.in", desktop_content)
    _write_text(root, "app/resources/januspic-mime.xml", mime_content)

    shell_src = "// pure Win32 / native shell\n"
    if variant == "qt_in_shell":
        shell_src = "#include <QImage>\n"
    _write_text(root, "shell/thumbnail-provider/Thumb.cpp", shell_src)

    _write_text(
        root,
        "plugins/CMakeLists.txt",
        'option(JANUS_ENABLE_GPL_PLUGINS "GPL" ON)\n'
        'option(JANUS_PLUGINS_HEADLESS "Headless" OFF)\n'
        'if(JANUS_ENABLE_GPL_PLUGINS)\n'
        '  add_subdirectory(keybindings)\n'
        '  add_subdirectory(resize)\n'
        'endif()\n',
    )
    _write_text(root, "plugins/geometry/CMakeLists.txt", "target_link_libraries(geometry PRIVATE turbojpeg)\n")
    _write_text(root, "plugins/geometry/src/GeometryPlugin.cpp", '// resolves jpegtran via PATH without hardcoded .exe\nconst char* tool = "jpegtran";\n// tjTransform\n')
    _write_text(root, "plugins/ocr/CMakeLists.txt", "if(WIN32)\n  target_link_libraries(ocr PRIVATE windowsapp)\nendif()\n")
    _write_text(root, "plugins/ocr/src/OcrWin.cpp", "// win\n")
    _write_text(root, "plugins/ocr/src/OcrMac.mm", "// mac\n")
    _write_text(root, "plugins/ocr/src/OcrLinux.cpp", "// linux\n")
    _write_text(root, "plugins/ocr/src/OcrOhos.cpp", "// ohos\n")

    # 9. libs/ai/
    triplets = ["windows-x64", "darwin-arm64", "darwin-x64", "linux-x64", "linux-arm64", "harmony-arm64"]
    if variant == "model_assets_missing_triplet":
        triplets = [t for t in triplets if t != "darwin-arm64"]
    if variant == "model_assets_v1_only":
        model_assets = {"schemaVersion": 1, "runtime": {"id": "ort"}, "models": []}
    else:
        model_assets = {
            "schemaVersion": 2,
            "runtimes": {t: {"id": f"ort-{t}", "sha256": "a" * 64} for t in triplets},
            "gpuRuntimes": {t: {"id": f"gpu-{t}", "sha256": "b" * 64} for t in triplets},
            "models": [
                {"id": "birefnet-lite", "sha256": "c" * 64},
                {"id": "modnet", "sha256": "d" * 64},
                {"id": "realesr-general-x4v3", "sha256": "e" * 64},
                {"id": "lama-fp32", "sha256": "f" * 64},
            ],
        }
    _write_text(root, "libs/ai/model-assets.json", json.dumps(model_assets, indent=2) + "\n")
    _write_text(root, "libs/ai/src/ModelStore.cpp", "// JANUS_AI_WORKER_PATH\n")
    _write_text(root, "libs/ai/src/WorkerClient.cpp", "// clean\n")
    _write_text(root, "libs/ai/src/WorkerProcess.cpp", "// clean\n")
    _write_text(root, "libs/ai/src/OcrModelClient.cpp", "// clean\n")
    _write_text(root, "libs/ai/worker/MattingWorkerMain.cpp", "#ifdef _WIN32\n#include <windows.h>\n#endif\n")

    # 10. tests/CMakeLists.txt & translations
    _write_text(
        root,
        "tests/CMakeLists.txt",
        """function(janus_configure_test_env name)
  set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:offscreen;QT_QPA_FONTDIR=set:fonts;QT_FORCE_STDERR_LOGGING=set:1")
endfunction()
add_executable(tUiKitSuite UiKit.cpp)
add_test(NAME ThemeTokens COMMAND tUiKitSuite)
set_tests_properties(ThemeTokens PROPERTIES LABELS "QtWidgetsHost")
add_executable(tCoreSuite Core.cpp)
set_tests_properties(tCoreSuite PROPERTIES LABELS "CoreEngine")
if(WIN32)
  target_link_libraries(tCoreSuite PRIVATE windowscodecs ole32)
  add_test(NAME WicTest COMMAND tCoreSuite)
  set_tests_properties(WicTest PROPERTIES LABELS "Win32Only")
endif()
""",
    )
    if variant == "unfixed_odr_tests":
        _write_text(
            root,
            "tests/CMakeLists.txt",
            "add_executable(tMainWindowSuite Main.cpp ../core/src/DocumentSession.cpp)\ntarget_link_libraries(tMainWindowSuite PRIVATE janus-core)\n",
        )

    glossary = [
        ("文件", "File"),
        ("图片", "Images"),
        ("主题", "Theme"),
        ("适应窗口", "Fit to Window"),
        ("黑白", "Black & White"),
        ("棕褐", "Sepia"),
        ("暖色", "Warm"),
        ("冷色", "Cool"),
        ("高对比", "High Contrast"),
        ("反相", "Invert"),
    ]
    ts_msgs = [
        f'<message id="{xml_escape(zh, {chr(34): "&quot;"})}"><source>{xml_escape(zh)}</source><translation>{xml_escape(en)}</translation></message>'
        for zh, en in glossary
    ]
    if variant == "cjk_in_en_ts":
        ts_msgs.append('<message id="坏项 %1"><source>坏项 %1</source><translation>仍然有中文</translation></message>')
    for i in range(len(ts_msgs), 1005):
        ts_msgs.append(f'<message id="条目{i}"><source>条目{i}</source><translation>Item {i}</translation></message>')
    _write_text(
        root,
        "translations/januspic_en_US.ts",
        '<?xml version="1.0" encoding="utf-8"?>\n<TS version="2.1" language="en_US" sourcelanguage="zh_CN">\n<context><name>Janus</name>\n'
        + "\n".join(ts_msgs)
        + "\n</context>\n</TS>\n",
    )
    if variant == "cjk_qstring_literal":
        _write_text(root, "app/src/BadTr.cpp", 'auto s = QStringLiteral("你好未翻译");\n')

    # 11. harmony/ Stage & N-API
    _write_text(root, "harmony/AppScope/app.json5", '{\n  // AppScope config\n  "app": { "bundleName": "com.janus.januspic", "versionName": "2.0.0", },\n}\n')
    module_json5 = '{\n  "module": {\n    "name": "entry",\n    "abilities": [\n      {"name": "MainAbility", "skills": [{"actions": ["ohos.want.action.viewData"], "uris": [' + ", ".join(f'{{"scheme": "file", "type": "image/t{i}"}}' for i in range(16)) + ']}]},\n      {"name": "BrowserAbility"},\n      {"name": "DualPageAbility"}\n    ],\n    "requestPermissions": [{"name": "ohos.permission.READ_IMAGEVIDEO"}]\n  }\n}\n'
    if variant == "bad_harmony_json5":
        module_json5 = '{ "module": { broken json5 !!!'
    _write_text(root, "harmony/entry/src/main/module.json5", module_json5)
    _write_text(root, "harmony/entry/oh-package.json5", '{\n  "name": "entry",\n  "version": "1.0.0",\n}\n')
    _write_text(root, "harmony/entry/hvigorfile.ts", "export default {}\n")

    napi_cmake = "add_library(janus_napi SHARED JanusNapiModule.cpp NapiCoreHost.cpp NapiCanvasRenderer.cpp NapiPluginBridge.cpp NapiAiBridge.cpp)\n"
    if variant == "harmony_qt_leak":
        napi_cmake += "target_link_libraries(janus_napi PRIVATE Qt6::Widgets X11)\n"
    _write_text(root, "harmony/entry/src/main/cpp/CMakeLists.txt", napi_cmake)
    _write_text(root, "harmony/entry/src/main/cpp/JanusNapiModule.cpp", 'const char* kModuleName = "janus_napi";\n')
    _write_text(root, "harmony/entry/src/main/cpp/NapiCoreHost.h", '#include "janus/facade/CoreFacade.h"\n')
    _write_text(root, "harmony/entry/src/main/cpp/NapiCoreHost.cpp", 'void initHost() { napi_threadsafe_function tsfn = nullptr; OH_LOG_Print(); }\n')
    renderer_cpp = 'void renderFrame(OH_NativeWindow* win) { int fb = 1; const char* mode = "CPU"; NativeWindowRequestBuffer(); }\n'
    if variant == "harmony_missing_fallback":
        renderer_cpp = 'void renderFrame(OH_NativeWindow* win) { const char* mode = "Vulkan"; }\n'
    _write_text(root, "harmony/entry/src/main/cpp/NapiCanvasRenderer.h", "// header\n")
    _write_text(root, "harmony/entry/src/main/cpp/NapiCanvasRenderer.cpp", renderer_cpp)
    _write_text(root, "harmony/entry/src/main/cpp/NapiPluginBridge.h", '#include "janus/plugin/IEditOperationBase.h"\n')
    _write_text(root, "harmony/entry/src/main/cpp/NapiPluginBridge.cpp", 'const char* kSchema = "slider toggle enum color cropRect point2d file";\n')
    _write_text(root, "harmony/entry/src/main/cpp/NapiAiBridge.h", "// header\n")
    _write_text(root, "harmony/entry/src/main/cpp/NapiAiBridge.cpp", 'const char* kBackend = "NNRt ARM64 CPU";\n')

    for page in ("MainViewerPage.ets", "BrowserPage.ets", "DualPage.ets", "ComparePage.ets", "SettingsPage.ets"):
        extra_x = '<XComponent id="janusCanvas" type="surface" libraryname="janus_napi"/>\n' if page == "MainViewerPage.ets" else ""
        a11y = 'accessibilityText("Action")\n'
        _write_text(root, f"harmony/entry/src/main/ets/pages/{page}", f"// {page}\n{extra_x}{a11y}")
    param_sheet = "// slider toggle enum color cropRect point2d file\naccessibilityText(\"Param\")\n"
    if variant == "harmony_missing_a11y":
        param_sheet = "// slider toggle\n"
    _write_text(root, "harmony/entry/src/main/ets/components/PluginParamSheet.ets", param_sheet)

    light_stage = "#999999" if variant == "harmony_theme_mismatch" else "#E6E6E6"
    tokens_json = {
        "light": {"Stage": light_stage, "Surface": "#FFFFFF", "AccentCyan": "#52E4FC"},
        "dark": {"Stage": "#161616", "Surface": "#111113", "AccentCyan": "#B60651"},
    }
    _write_text(root, "harmony/entry/src/main/resources/rawfile/theme-tokens.json", json.dumps(tokens_json, indent=2) + "\n")

    # 12. packaging/, licenses/, scripts/, .github/workflows/
    _write_text(root, "licenses/multimedia/runtime-manifest.json", json.dumps({"schema": 1, "qtVersion": "6.10.1", "platforms": {"windows-x64": {}, "darwin-arm64": {}, "linux-x64": {}}}, indent=2) + "\n")
    for sh_rel in (
        "packaging/macos/build-dmg.sh",
        "packaging/linux/build-deb.sh",
        "packaging/linux/build-appimage.sh",
        "packaging/harmony/build-hap.sh",
        "scripts/ci-macos.sh",
        "scripts/ci-linux.sh",
        "scripts/ci-ohos.sh",
    ):
        _write_text(root, sh_rel, "#!/usr/bin/env bash\nset -euo pipefail\necho ok\n")
    ai_fixtures = {
        "tiny-modnet.onnx": b"JANUS_SYN_ONNX_MODNET_V1",
        "tiny-realesr-x4.onnx": b"JANUS_SYN_ONNX_REALESR_V1",
        "tiny-lama.onnx": b"JANUS_SYN_ONNX_LAMA_V1",
        "tiny-ocr-det.onnx": b"JANUS_SYN_ONNX_OCRDET_V1",
        "tiny-ocr-rec.onnx": b"JANUS_SYN_ONNX_OCRREC_V1",
    }
    ai_dir = root / "tests" / "fixtures" / "ai"
    ai_dir.mkdir(parents=True, exist_ok=True)
    for fname, payload in ai_fixtures.items():
        (ai_dir / fname).write_bytes(payload)

    _write_text(
        root,
        "scripts/generate-ai-test-fixtures.py",
        '''#!/usr/bin/env python3
from __future__ import annotations
import argparse
from pathlib import Path
import sys

EXPECTED = {
    "tiny-modnet.onnx": b"JANUS_SYN_ONNX_MODNET_V1",
    "tiny-realesr-x4.onnx": b"JANUS_SYN_ONNX_REALESR_V1",
    "tiny-lama.onnx": b"JANUS_SYN_ONNX_LAMA_V1",
    "tiny-ocr-det.onnx": b"JANUS_SYN_ONNX_OCRDET_V1",
    "tiny-ocr-rec.onnx": b"JANUS_SYN_ONNX_OCRREC_V1",
}

def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--check", action="store_true")
    args = p.parse_args()
    fdir = Path(__file__).resolve().parents[1] / "tests" / "fixtures" / "ai"
    if args.check:
        for k, v in EXPECTED.items():
            fp = fdir / k
            if not fp.is_file() or fp.read_bytes() != v:
                print(f"Fixture mismatch: {fp}", file=sys.stderr)
                return 1
        print(f"OK: {len(EXPECTED)} fixtures verified")
        return 0
    fdir.mkdir(parents=True, exist_ok=True)
    for k, v in EXPECTED.items():
        (fdir / k).write_bytes(v)
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
''',
    )

    _write_text(
        root,
        "scripts/verify-translations.ps1",
        '''$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$ts = Join-Path $repo 'translations/januspic_en_US.ts'
[xml]$doc = Get-Content -LiteralPath $ts -Raw -Encoding UTF8
if ($doc.TS.language -ne 'en_US' -or $doc.TS.sourcelanguage -ne 'zh_CN') { throw 'Invalid TS attributes' }
$msgs = @($doc.SelectNodes('//message'))
if ($msgs.Count -lt 1000) { throw "Too few messages: $($msgs.Count)" }
foreach ($m in $msgs) {
    $tr = $m.SelectSingleNode('translation').InnerText
    if ($tr -match '[\\u3400-\\u4DBF\\u4E00-\\u9FFF\\uF900-\\uFAFF]') { throw "Chinese text remains in translation: $tr" }
}
Write-Host "OK: $($msgs.Count) messages"
''',
    )

    _write_text(
        root,
        "scripts/make-plugin-market.py",
        '''#!/usr/bin/env python3
from __future__ import annotations
import argparse, base64, hashlib, json, ntpath, os, re, shutil, subprocess, sys
from pathlib import Path
from typing import Optional

def _find_openssl() -> Optional[str]:
    for c in (
        os.environ.get("JANUS_OPENSSL_BIN", ""),
        shutil.which("openssl") or "",
        str(Path.home() / "janus-deps" / "bin" / "openssl"),
        str(Path.home() / "homebrew" / "opt" / "openssl@3" / "bin" / "openssl"),
        "C:/Users/MrQzs/miniconda3/Library/bin/openssl.exe",
    ):
        if c and Path(c).is_file():
            p = subprocess.run([c, "version"], capture_output=True, text=True)
            if p.returncode == 0 and "OpenSSL 3." in (p.stdout + p.stderr):
                return c
    return shutil.which("openssl")

def verify_jplug(jplug: Path, p7s: Path, ca_cert: Optional[Path]) -> int:
    if not jplug.is_file() or not p7s.is_file():
        print("Missing .jplug or .p7s", file=sys.stderr)
        return 1
    ossl = _find_openssl()
    if not ossl:
        print("OpenSSL CLI missing", file=sys.stderr)
        return 1
    args = [ossl, "cms", "-verify", "-binary", "-inform", "DER", "-in", str(p7s), "-content", str(jplug), "-purpose", "any", "-out", os.devnull]
    args.extend(["-CAfile", str(ca_cert)] if ca_cert and ca_cert.is_file() else ["-noverify"])
    v = subprocess.run(args, capture_output=True, text=True)
    if v.returncode != 0:
        print(v.stderr, file=sys.stderr)
        return 1
    pk = subprocess.run([ossl, "pkcs7", "-inform", "DER", "-in", str(p7s), "-print_certs"], capture_output=True, text=True)
    certs = [c.strip() + "\\n-----END CERTIFICATE-----\\n" for c in pk.stdout.split("-----END CERTIFICATE-----") if "-----BEGIN CERTIFICATE-----" in c]
    leaf = ""
    for c in certs:
        cand = c[c.find("-----BEGIN CERTIFICATE-----"):]
        bc = subprocess.run([ossl, "x509", "-noout", "-ext", "basicConstraints"], input=cand, capture_output=True, text=True)
        if "CA:TRUE" not in bc.stdout:
            leaf = cand
            break
    if not leaf and certs:
        leaf = certs[0][certs[0].find("-----BEGIN CERTIFICATE-----"):]
    meta = subprocess.run([ossl, "x509", "-noout", "-subject", "-ext", "extendedKeyUsage"], input=leaf, capture_output=True, text=True)
    if "Code Signing" not in meta.stdout and "1.3.6.1.5.5.7.3.3" not in meta.stdout:
        print("Missing Code Signing EKU", file=sys.stderr)
        return 1
    obj = json.loads(jplug.read_text(encoding="utf-8"))
    files = obj.get("files", [])
    if len(files) > 128:
        return 1
    total = 0
    for e in files:
        rel = e.get("path", "")
        drv, _ = ntpath.splitdrive(rel)
        if e.get("is_symlink") or not rel or len(rel) > 220 or "\\\\" in rel or ":" in rel or drv or rel.startswith("/") or ".." in rel.split("/"):
            return 1
        sz = int(e.get("size", -1))
        if sz < 0 or sz > 32 * 1024 * 1024:
            return 1
        total += sz
        if total > 48 * 1024 * 1024:
            return 1
        raw = base64.b64decode(e.get("data", "").encode("ascii"), validate=True)
        if len(raw) != sz or hashlib.sha256(raw).hexdigest() != str(e.get("sha256", "")).lower():
            return 1
    return 0

def main() -> int:
    ap = argparse.ArgumentParser(description="Synthetic JanusPic plugin market tool")
    ap.add_argument("--verify-jplug", type=Path, default=None)
    ap.add_argument("--p7s", type=Path, default=None)
    ap.add_argument("--ca-cert", type=Path, default=None)
    args = ap.parse_args()
    if args.verify_jplug:
        return verify_jplug(args.verify_jplug, args.p7s or Path(str(args.verify_jplug) + ".p7s"), args.ca_cert)
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
''',
    )

    _write_text(
        root,
        "scripts/verify-release.py",
        '''#!/usr/bin/env python3
from __future__ import annotations
import argparse, datetime, hashlib, json, os, re, shutil, subprocess, sys
from pathlib import Path
from typing import Optional

EXPECTED_KINDS = {
    "windows-x64-installer", "windows-x64-portable", "darwin-arm64-dmg", "darwin-arm64-zip",
    "darwin-x64-dmg", "linux-x64-appimage", "linux-x64-deb", "harmony-arm64-hap",
}

def _find_openssl() -> Optional[str]:
    for c in (
        os.environ.get("JANUS_OPENSSL_BIN", ""),
        shutil.which("openssl") or "",
        str(Path.home() / "janus-deps" / "bin" / "openssl"),
        str(Path.home() / "homebrew" / "opt" / "openssl@3" / "bin" / "openssl"),
        "C:/Users/MrQzs/miniconda3/Library/bin/openssl.exe",
    ):
        if c and Path(c).is_file():
            p = subprocess.run([c, "version"], capture_output=True, text=True)
            if p.returncode == 0 and "OpenSSL 3." in (p.stdout + p.stderr):
                return c
    return shutil.which("openssl")

def main() -> int:
    ap = argparse.ArgumentParser(description="Verify JanusPic multi-platform release bundle")
    ap.add_argument("--release-dir", type=Path, required=True)
    ap.add_argument("--expected-version", required=True)
    ap.add_argument("--repository", default="mrQzs/JanusPic")
    args = ap.parse_args()
    rdir = args.release_dir
    latest = rdir / "latest.json"
    sums = rdir / "SHA256SUMS.txt"
    if not latest.is_file() or not sums.is_file():
        return 1
    ca = os.environ.get("JANUS_RELEASE_CA_CERT", "").strip()
    ca_path = Path(ca) if ca else (rdir / "_certs" / "ca_cert.pem")
    if (rdir / "latest.json.p7s").is_file() or (rdir / "SHA256SUMS.txt.p7s").is_file():
        ossl = _find_openssl()
        if not ossl:
            return 1
        for name in ("latest.json", "SHA256SUMS.txt"):
            cmd = [ossl, "cms", "-verify", "-binary", "-inform", "DER", "-in", str(rdir / f"{name}.p7s"), "-content", str(rdir / name), "-purpose", "any", "-out", os.devnull]
            cmd.extend(["-CAfile", str(ca_path)] if ca_path.is_file() else ["-noverify"])
            if subprocess.run(cmd, capture_output=True, text=True).returncode != 0:
                return 1
    try:
        man = json.loads(latest.read_text(encoding="utf-8"))
    except (json.JSONDecodeError, OSError):
        return 1
    if not isinstance(man, dict) or man.get("schema") != 1 or man.get("version") != args.expected_version:
        return 1
    try:
        datetime.datetime.strptime(str(man.get("publishedAt", "")), "%Y-%m-%dT%H:%M:%SZ")
    except ValueError:
        return 1
    if man.get("releaseNotesUrl") != f"https://github.com/{args.repository}/releases/tag/v{args.expected_version}":
        return 1
    arts = man.get("artifacts", {})
    if not isinstance(arts, dict) or not EXPECTED_KINDS.issubset(set(arts.keys())):
        return 1
    prefix = f"https://github.com/{args.repository}/releases/download/v{args.expected_version}/"
    verified = {}
    for kind, info in arts.items():
        if not isinstance(info, dict):
            return 1
        sha = str(info.get("sha256", ""))
        try:
            sz = int(info.get("size", 0))
        except (TypeError, ValueError):
            return 1
        url = str(info.get("url", ""))
        if not re.match(r"^[0-9a-f]{64}$", sha) or sz <= 0 or sz > 512 * 1024 * 1024 or not url.startswith(prefix):
            return 1
        fname = url[len(prefix):]
        fp = rdir / fname
        if not fp.is_file():
            return 1
        raw = fp.read_bytes()
        if hashlib.sha256(raw).hexdigest() != sha or len(raw) != sz:
            return 1
        verified[fname] = sha
    seen = {}
    for line in sums.read_text(encoding="utf-8").splitlines():
        m = re.match(r'^([0-9a-f]{64})  ([^\\\\/:*?"<>|]+)$', line)
        if not m or m.group(2) in seen:
            return 1
        seen[m.group(2)] = m.group(1)
    if seen != verified:
        return 1
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
''',
    )
    _write_text(root, "scripts/collect-coverage-llvm.py", "#!/usr/bin/env python3\n")

    ci_yml = """name: CI
on: [push]
jobs:
  dependency-boundaries:
    runs-on: ubuntu-24.04
    steps:
      - run: python3 scripts/check-dependencies.py
      - run: pwsh ./scripts/verify-translations.ps1
  windows:
    runs-on: windows-2022
    steps:
      - run: pwsh ./scripts/ci-windows.ps1
  macos:
    runs-on: macos-14
    steps:
      - run: bash scripts/ci-macos.sh
  linux:
    runs-on: ubuntu-24.04
    steps:
      - run: bash scripts/ci-linux.sh
  harmonyos:
    runs-on: ubuntu-24.04
    steps:
      - run: bash scripts/ci-ohos.sh
"""
    if variant == "bad_ci_yml":
        ci_yml = "name: CI\njobs:\n  windows:\n    runs-on: windows-2022\n"
    _write_text(root, ".github/workflows/ci.yml", ci_yml)
    _write_text(root, ".github/workflows/nightly.yml", "name: Nightly\njobs:\n  linux-full-thirdparty:\n    steps:\n      - run: python3 scripts/collect-coverage-llvm.py --min-line 50\n")
    _write_text(root, ".github/workflows/release.yml", "name: Release\njobs:\n  windows-release:\n    runs-on: windows-2022\n  macos-release:\n    runs-on: macos-14\n  linux-release:\n    runs-on: ubuntu-24.04\n  harmony-release:\n    runs-on: ubuntu-24.04\n  publish-release:\n    needs: [windows-release, macos-release, linux-release, harmony-release]\n    runs-on: ubuntu-24.04\n")

    return root
