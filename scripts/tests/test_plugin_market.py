"""Unit tests for scripts/make-plugin-market.py and fixtures CMS signer verification."""

from __future__ import annotations

import datetime
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
MAKE_MARKET_PATH = REPO_ROOT / "scripts" / "make-plugin-market.py"
VERIFY_RELEASE_PATH = REPO_ROOT / "scripts" / "verify-release.py"

if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.e2e_cross_platform import fixtures  # noqa: E402


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


MAKE_MARKET = _load_module("make_plugin_market_mod", MAKE_MARKET_PATH)
VERIFY_RELEASE = _load_module("verify_release_mod_for_mkt", VERIFY_RELEASE_PATH)
OPENSSL3 = VERIFY_RELEASE.find_openssl3_cli()


def _mint_cert(
    openssl_bin: Path,
    cert_dir: Path,
    *,
    publisher: str = "JanusPic",
    include_eku: bool = True,
    organization_name: str = "",
    extra_common_names: tuple[str, ...] = (),
) -> tuple[Path, Path, Path]:
    cert_dir.mkdir(parents=True, exist_ok=True)
    ca_dir = cert_dir / "_ca"
    (ca_dir / "newcerts").mkdir(parents=True, exist_ok=True)
    (ca_dir / "index.txt").write_text("", encoding="utf-8")
    (ca_dir / "serial").write_text("1000\n", encoding="utf-8")

    ca_key = cert_dir / "ca_key.pem"
    ca_csr = cert_dir / "ca.csr"
    ca_cert = cert_dir / "ca_cert.pem"
    signer_key = cert_dir / "signer_key.pem"
    signer_csr = cert_dir / "signer.csr"
    signer_cert = cert_dir / "signer_cert.pem"

    eku_line = "extendedKeyUsage = codeSigning\n" if include_eku else ""
    org_policy = "organizationName = optional\n" if organization_name else ""
    org_dn = f"O = {organization_name}\n" if organization_name else ""
    if extra_common_names:
        all_cns = [publisher, *extra_common_names]
        cn_dn = "".join(f"{idx}.CN = {cn_val}\n" for idx, cn_val in enumerate(all_cns))
    else:
        cn_dn = f"CN = {publisher}\n"

    ca_cnf = cert_dir / "ca.cnf"
    ca_cnf.write_text(
        "[ req ]\ndefault_bits = 2048\nprompt = no\ndefault_md = sha256\n"
        "utf8 = yes\ndistinguished_name = ca_dn\nx509_extensions = v3_ca\n\n"
        "[ ca_dn ]\nCN = JanusPic Market Test CA\n\n"
        "[ v3_ca ]\nbasicConstraints = critical, CA:TRUE\n"
        "keyUsage = critical, keyCertSign, cRLSign\nsubjectKeyIdentifier = hash\n",
        encoding="utf-8",
    )

    signer_cnf = cert_dir / "openssl.cnf"
    signer_cnf.write_text(
        f"[ ca ]\ndefault_ca = CA_default\n\n"
        f"[ CA_default ]\ndir = {ca_dir.as_posix()}\ncerts = $dir\nnew_certs_dir = $dir/newcerts\n"
        f"database = $dir/index.txt\nserial = $dir/serial\nprivate_key = {ca_key.as_posix()}\n"
        f"certificate = {ca_cert.as_posix()}\ndefault_md = sha256\ndefault_days = 30\n"
        f"policy = policy_loose\nunique_subject = no\ncopy_extensions = none\n\n"
        f"[ policy_loose ]\n{org_policy}commonName = supplied\n\n"
        f"[ req ]\ndefault_bits = 2048\nprompt = no\ndefault_md = sha256\nutf8 = yes\n"
        f"distinguished_name = req_dn\n\n[ req_dn ]\n{org_dn}{cn_dn}\n"
        f"[ v3_ca ]\nbasicConstraints = critical, CA:TRUE\n"
        f"keyUsage = critical, keyCertSign, cRLSign\nsubjectKeyIdentifier = hash\n\n"
        f"[ v3_signer ]\nbasicConstraints = critical, CA:FALSE\nkeyUsage = critical, digitalSignature\n"
        f"subjectKeyIdentifier = hash\nauthorityKeyIdentifier = keyid:always,issuer\n{eku_line}",
        encoding="utf-8",
    )

    now = datetime.datetime.now(datetime.timezone.utc)
    start = (now - datetime.timedelta(minutes=5)).strftime("%Y%m%d%H%M%SZ")
    end_ca = (now + datetime.timedelta(days=365)).strftime("%Y%m%d%H%M%SZ")
    end_signer = (now + datetime.timedelta(days=30)).strftime("%Y%m%d%H%M%SZ")

    cmds = [
        [str(openssl_bin), "req", "-new", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(ca_key), "-out", str(ca_csr), "-config", str(ca_cnf)],
        [str(openssl_bin), "ca", "-selfsign", "-batch", "-config", str(signer_cnf),
         "-extensions", "v3_ca", "-startdate", start, "-enddate", end_ca,
         "-in", str(ca_csr), "-out", str(ca_cert)],
        [str(openssl_bin), "req", "-new", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(signer_key), "-out", str(signer_csr), "-config", str(signer_cnf)],
        [str(openssl_bin), "ca", "-batch", "-config", str(signer_cnf),
         "-extensions", "v3_signer", "-startdate", start, "-enddate", end_signer,
         "-in", str(signer_csr), "-out", str(signer_cert)],
    ]
    for cmd in cmds:
        proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False, timeout=30)
        if proc.returncode != 0:
            raise RuntimeError(f"OpenSSL failed ({' '.join(cmd)}): {proc.stderr}")
    return signer_cert, signer_key, ca_cert


class PluginMarketCmsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="janus-mkt-cms-")
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_accepts_comma_and_utf8_publisher_cns(self):
        for tag, pub in (("comma", "Janus, Inc."), ("utf8", "Janus测试")):
            with self.subTest(case=tag, publisher=pub):
                cert, key, ca = _mint_cert(OPENSSL3, self.root / f"c_{tag}", publisher=pub, include_eku=True)
                content = self.root / f"payload_{tag}.jplug"
                content.write_bytes(b'{"schema":1}')
                p7s = MAKE_MARKET.sign_file_cms(OPENSSL3, content, cert, key, ca)

                MAKE_MARKET.verify_cms_detached(OPENSSL3, content, p7s, ca, pub)
                ok, msg = fixtures.verify_cms_detached(content, p7s, ca, expected_publisher=pub, require_eku=True)
                self.assertTrue(ok, msg)

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_multi_cn_and_spoofed_org_cn(self):
        cert_m, key_m, ca_m = _mint_cert(
            OPENSSL3, self.root / "c_multi", publisher="JanusPic", include_eku=True, extra_common_names=("Evil",)
        )
        content_m = self.root / "multi.jplug"
        content_m.write_bytes(b'{"schema":1}')
        p7s_m = MAKE_MARKET.sign_file_cms(OPENSSL3, content_m, cert_m, key_m, ca_m)
        with self.assertRaisesRegex(ValueError, "Publisher CN mismatch"):
            MAKE_MARKET.verify_cms_detached(OPENSSL3, content_m, p7s_m, ca_m, "JanusPic")
        ok_m, msg_m = fixtures.verify_cms_detached(content_m, p7s_m, ca_m, expected_publisher="JanusPic", require_eku=True)
        self.assertFalse(ok_m)
        self.assertIn("Publisher CN mismatch", msg_m)

        cert_o, key_o, ca_o = _mint_cert(
            OPENSSL3, self.root / "c_org", publisher="EvilCorp", include_eku=True, organization_name="Foo CN=JanusPic"
        )
        content_o = self.root / "org.jplug"
        content_o.write_bytes(b'{"schema":1}')
        p7s_o = MAKE_MARKET.sign_file_cms(OPENSSL3, content_o, cert_o, key_o, ca_o)
        with self.assertRaisesRegex(ValueError, "Publisher CN mismatch"):
            MAKE_MARKET.verify_cms_detached(OPENSSL3, content_o, p7s_o, ca_o, "JanusPic")
        ok_o, msg_o = fixtures.verify_cms_detached(content_o, p7s_o, ca_o, expected_publisher="JanusPic", require_eku=True)
        self.assertFalse(ok_o)
        self.assertIn("Publisher CN mismatch", msg_o)

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_subject_cn_code_signing_without_eku_extension(self):
        cert, key, ca = _mint_cert(
            OPENSSL3, self.root / "c_eku_bypass", publisher="Code Signing", include_eku=False
        )
        content = self.root / "bypass.jplug"
        content.write_bytes(b'{"schema":1}')
        p7s = MAKE_MARKET.sign_file_cms(OPENSSL3, content, cert, key, ca)

        for expected_pub in ("", "Code Signing"):
            with self.subTest(expected_pub=expected_pub):
                with self.assertRaisesRegex(ValueError, "Code Signing EKU"):
                    MAKE_MARKET.verify_cms_detached(OPENSSL3, content, p7s, ca, expected_pub)
                ok, msg = fixtures.verify_cms_detached(
                    content, p7s, ca, expected_publisher=expected_pub or None, require_eku=True
                )
                self.assertFalse(ok)
                self.assertIn("Code Signing EKU", msg)


if __name__ == "__main__":
    unittest.main()
