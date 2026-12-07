"""Unit tests for scripts/make-release.py and scripts/verify-release.py."""

from __future__ import annotations

import datetime
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
MAKE_RELEASE_PATH = REPO_ROOT / "scripts" / "make-release.py"
VERIFY_RELEASE_PATH = REPO_ROOT / "scripts" / "verify-release.py"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


MAKE_RELEASE = _load_module("make_release_mod", MAKE_RELEASE_PATH)
VERIFY_RELEASE = _load_module("verify_release_mod", VERIFY_RELEASE_PATH)
OPENSSL3 = VERIFY_RELEASE.find_openssl3_cli()


def _mint_ca_and_signer(
    openssl_bin: Path,
    cert_dir: Path,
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
    ca_cert = cert_dir / "ca_cert.pem"
    signer_key = cert_dir / "signer_key.pem"
    signer_csr = cert_dir / "signer.csr"
    signer_cert = cert_dir / "signer_cert.pem"

    ca_cnf = cert_dir / "ca.cnf"
    ca_cnf.write_text(
        f"[ req ]\ndefault_bits = 2048\nprompt = no\ndefault_md = sha256\n"
        f"distinguished_name = ca_dn\nx509_extensions = v3_ca\n\n"
        f"[ ca_dn ]\nCN = {publisher} Test CA\n\n"
        f"[ v3_ca ]\nbasicConstraints = critical, CA:TRUE\n"
        f"keyUsage = critical, keyCertSign, cRLSign\nsubjectKeyIdentifier = hash\n",
        encoding="utf-8",
    )

    eku_line = "extendedKeyUsage = codeSigning\n" if include_eku else ""
    org_policy = "organizationName = optional\n" if organization_name else ""
    org_dn = f"O = {organization_name}\n" if organization_name else ""
    if extra_common_names:
        all_cns = [publisher, *extra_common_names]
        cn_dn = "".join(f"{idx}.CN = {cn_val}\n" for idx, cn_val in enumerate(all_cns))
    else:
        cn_dn = f"CN = {publisher}\n"
    signer_cnf = cert_dir / "openssl.cnf"
    signer_cnf.write_text(
        f"[ ca ]\ndefault_ca = CA_default\n\n"
        f"[ CA_default ]\ndir = {ca_dir.as_posix()}\ncerts = $dir\nnew_certs_dir = $dir/newcerts\n"
        f"database = $dir/index.txt\nserial = $dir/serial\nprivate_key = {ca_key.as_posix()}\n"
        f"certificate = {ca_cert.as_posix()}\ndefault_md = sha256\ndefault_days = 30\n"
        f"policy = policy_loose\nunique_subject = no\ncopy_extensions = none\n\n"
        f"[ policy_loose ]\n{org_policy}commonName = supplied\n\n"
        f"[ req ]\ndefault_bits = 2048\nprompt = no\ndefault_md = sha256\n"
        f"distinguished_name = req_dn\n\n[ req_dn ]\n{org_dn}{cn_dn}\n"
        f"[ v3_signer ]\nbasicConstraints = critical, CA:FALSE\nkeyUsage = critical, digitalSignature\n"
        f"subjectKeyIdentifier = hash\nauthorityKeyIdentifier = keyid:always,issuer\n{eku_line}",
        encoding="utf-8",
    )

    for cmd in (
        [str(openssl_bin), "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(ca_key), "-out", str(ca_cert), "-days", "365", "-config", str(ca_cnf)],
        [str(openssl_bin), "req", "-new", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(signer_key), "-out", str(signer_csr), "-config", str(signer_cnf)],
    ):
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=30)
        if proc.returncode != 0:
            raise RuntimeError(proc.stderr)

    now = datetime.datetime.now(datetime.timezone.utc)
    start = (now - datetime.timedelta(days=1)).strftime("%y%m%d%H%M%SZ")
    end = (now + datetime.timedelta(days=30)).strftime("%y%m%d%H%M%SZ")
    proc = subprocess.run(
        [str(openssl_bin), "ca", "-batch", "-config", str(signer_cnf), "-extensions", "v3_signer",
         "-startdate", start, "-enddate", end, "-in", str(signer_csr), "-out", str(signer_cert)],
        capture_output=True,
        text=True,
        check=False,
        timeout=30,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr)
    return signer_cert, signer_key, ca_cert


def _populate_artifacts(release_dir: Path, version: str, keys: list[str]) -> None:
    release_dir.mkdir(parents=True, exist_ok=True)
    for idx, kind in enumerate(keys):
        tmpl, _ = MAKE_RELEASE.SUPPORTED_ARTIFACTS[kind]
        fname = tmpl.format(ver=version)
        (release_dir / fname).write_bytes(f"PAYLOAD:{kind}:{version}\n".encode("utf-8") * (8 + idx))


class ReleaseToolsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="janus-rel-test-")
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def test_make_release_requires_cert_or_allow_unsigned(self):
        rdir = self.root / "unsigned_fail"
        _populate_artifacts(rdir, "2.1.0", ["darwin-arm64-dmg"])
        with self.assertRaises(ValueError):
            MAKE_RELEASE.make_release(
                repo_root=REPO_ROOT,
                output_dir=rdir,
                version="2.1.0",
                platforms=["darwin-arm64-dmg"],
                allow_unsigned=False,
            )

    def test_allow_unsigned_cleans_stale_p7s_and_is_rejected_by_verifier(self):
        rdir = self.root / "unsigned_clean"
        _populate_artifacts(rdir, "2.1.0", ["darwin-arm64-dmg", "windows-x64-installer"])
        stale_files = [
            rdir / "latest.json.p7s",
            rdir / "SHA256SUMS.txt.p7s",
            rdir / "JanusPic-2.1.0-darwin-arm64.dmg.p7s",
        ]
        for s in stale_files:
            s.write_bytes(b"STALE_SIG")

        latest_path, sums_path = MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            platforms=["windows-x64-installer", "darwin-arm64-dmg"],
            allow_unsigned=True,
            notes=["macOS DMG smoke build"],
        )
        for s in stale_files:
            self.assertFalse(s.exists(), f"Stale signature not cleaned: {s}")

        manifest = json.loads(latest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["schema"], 1)
        self.assertEqual(manifest["artifacts"]["windows-x64-installer"]["signature"], "unsigned-local-test")
        self.assertEqual(manifest["artifacts"]["darwin-arm64-dmg"]["signature"], "unsigned-local-test")
        self.assertEqual(manifest["notes"], ["macOS DMG smoke build"])
        self.assertNotIn(b"\r\n", sums_path.read_bytes())

        if OPENSSL3 is not None:
            _, _, ca = _mint_ca_and_signer(OPENSSL3, self.root / "ca_unused")
            with self.assertRaises(ValueError):
                VERIFY_RELEASE.verify_release(
                    release_dir=rdir,
                    repo_root=REPO_ROOT,
                    expected_version="2.1.0",
                    ca_cert=ca,
                    allow_partial_platforms=True,
                )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_full_8_platform_signed_roundtrip_and_negative_mutations(self):
        cert, key, ca = _mint_ca_and_signer(OPENSSL3, self.root / "certs_ok", publisher="JanusPic")
        rdir = self.root / "full_ok"
        all_keys = list(MAKE_RELEASE.CANONICAL_ARTIFACTS.keys())
        _populate_artifacts(rdir, "2.1.0", all_keys)

        latest_path, sums_path = MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            cert_pem=cert,
            key_pem=key,
            ca_cert=ca,
        )
        manifest = json.loads(latest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["artifacts"]["windows-x64-installer"]["signature"], "authenticode")
        self.assertEqual(manifest["artifacts"]["darwin-arm64-dmg"]["signature"], "apple-notarized+cms-detached")
        self.assertTrue((rdir / "JanusPic-2.1.0-darwin-arm64.dmg.p7s").is_file())
        self.assertFalse((rdir / "JanusPic-2.1.0-windows-x64-setup.exe.p7s").exists())

        count, msg = VERIFY_RELEASE.verify_release(
            release_dir=rdir,
            repo_root=REPO_ROOT,
            expected_version="2.1.0",
            ca_cert=ca,
        )
        self.assertEqual(count, 8, msg)

        # CLI positive check
        proc = subprocess.run(
            [sys.executable, "-B", str(VERIFY_RELEASE_PATH),
             "--release-dir", str(rdir), "--expected-version", "2.1.0", "--ca-cert", str(ca)],
            capture_output=True, text=True, check=False, timeout=30,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

        # Negative 1: tampered artifact content
        (rdir / "JanusPic-2.1.0-darwin-arm64.dmg").write_bytes(b"TAMPERED")
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(release_dir=rdir, repo_root=REPO_ROOT, expected_version="2.1.0", ca_cert=ca)

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_partial_platforms_flag_and_negative_metadata_tampering(self):
        cert, key, ca = _mint_ca_and_signer(OPENSSL3, self.root / "certs_part", publisher="JanusPic")
        rdir = self.root / "partial_ok"
        part_keys = ["windows-x64-installer", "windows-x64-portable", "darwin-arm64-dmg", "darwin-arm64-zip"]
        _populate_artifacts(rdir, "2.1.0", part_keys)

        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            platforms=part_keys,
            cert_pem=cert,
            key_pem=key,
            ca_cert=ca,
        )

        # Default strict mode rejects partial platforms
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(release_dir=rdir, repo_root=REPO_ROOT, expected_version="2.1.0", ca_cert=ca)

        # Explicit --allow-partial-platforms succeeds
        count, _ = VERIFY_RELEASE.verify_release(
            release_dir=rdir,
            repo_root=REPO_ROOT,
            expected_version="2.1.0",
            ca_cert=ca,
            allow_partial_platforms=True,
        )
        self.assertEqual(count, 4)

        # Re-sign after schema=True bool mutation -> must still be rejected
        latest_path = rdir / "latest.json"
        orig_manifest = json.loads(latest_path.read_text(encoding="utf-8"))

        for mut_name, mut_fn in (
            ("bool_schema", lambda m: {**m, "schema": True}),
            ("bad_schema", lambda m: {**m, "schema": 99}),
            ("bad_timestamp", lambda m: {**m, "publishedAt": "2026-13-99T00:00:00Z"}),
            ("bad_url", lambda m: {
                **m,
                "artifacts": {
                    **m["artifacts"],
                    "darwin-arm64-dmg": {
                        **m["artifacts"]["darwin-arm64-dmg"],
                        "url": "https://evil.example.invalid/JanusPic-2.1.0-darwin-arm64.dmg",
                    },
                },
            }),
            ("oversize", lambda m: {
                **m,
                "artifacts": {
                    **m["artifacts"],
                    "darwin-arm64-dmg": {
                        **m["artifacts"]["darwin-arm64-dmg"],
                        "size": 513 * 1024 * 1024,
                    },
                },
            }),
            ("unsigned_policy", lambda m: {
                **m,
                "artifacts": {
                    **m["artifacts"],
                    "darwin-arm64-dmg": {
                        **m["artifacts"]["darwin-arm64-dmg"],
                        "signature": "unsigned-local-test",
                    },
                },
            }),
        ):
            with self.subTest(mutation=mut_name):
                mutated = mut_fn(orig_manifest)
                latest_path.write_text(json.dumps(mutated) + "\n", encoding="utf-8")
                MAKE_RELEASE.sign_cms_detached(OPENSSL3, latest_path, cert, key, ca)
                with self.assertRaises(ValueError):
                    VERIFY_RELEASE.verify_release(
                        release_dir=rdir,
                        repo_root=REPO_ROOT,
                        expected_version="2.1.0",
                        ca_cert=ca,
                        allow_partial_platforms=True,
                    )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_wrong_cn_missing_eku_and_corrupt_p7s(self):
        # 1. Wrong CN
        cert_cn, key_cn, ca_cn = _mint_ca_and_signer(OPENSSL3, self.root / "certs_cn", publisher="EvilCorp")
        r_cn = self.root / "rel_cn"
        _populate_artifacts(r_cn, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT, output_dir=r_cn, version="2.1.0",
            platforms=["darwin-arm64-dmg"], cert_pem=cert_cn, key_pem=key_cn, ca_cert=ca_cn,
        )
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(
                release_dir=r_cn, repo_root=REPO_ROOT, expected_version="2.1.0",
                expected_publisher="JanusPic", ca_cert=ca_cn, allow_partial_platforms=True,
            )

        # 2. Missing CodeSigning EKU
        cert_eku, key_eku, ca_eku = _mint_ca_and_signer(
            OPENSSL3, self.root / "certs_eku", publisher="JanusPic", include_eku=False
        )
        r_eku = self.root / "rel_eku"
        _populate_artifacts(r_eku, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT, output_dir=r_eku, version="2.1.0",
            platforms=["darwin-arm64-dmg"], cert_pem=cert_eku, key_pem=key_eku, ca_cert=ca_eku,
        )
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(
                release_dir=r_eku, repo_root=REPO_ROOT, expected_version="2.1.0",
                expected_publisher="JanusPic", ca_cert=ca_eku, allow_partial_platforms=True,
            )

        # 3. Corrupted .p7s
        cert_ok, key_ok, ca_ok = _mint_ca_and_signer(OPENSSL3, self.root / "certs_corrupt", publisher="JanusPic")
        r_cor = self.root / "rel_corrupt"
        _populate_artifacts(r_cor, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT, output_dir=r_cor, version="2.1.0",
            platforms=["darwin-arm64-dmg"], cert_pem=cert_ok, key_pem=key_ok, ca_cert=ca_ok,
        )
        p7s = r_cor / "latest.json.p7s"
        raw = bytearray(p7s.read_bytes())
        raw[len(raw) // 2] ^= 0xFF
        p7s.write_bytes(bytes(raw))
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(
                release_dir=r_cor, repo_root=REPO_ROOT, expected_version="2.1.0",
                ca_cert=ca_ok, allow_partial_platforms=True,
            )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_subject_org_code_signing_without_eku(self):
        cert_spoof, key_spoof, ca_spoof = _mint_ca_and_signer(
            OPENSSL3,
            self.root / "certs_spoof_eku",
            publisher="JanusPic",
            include_eku=False,
            organization_name="Code Signing",
        )
        r_spoof = self.root / "rel_spoof_eku"
        _populate_artifacts(r_spoof, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=r_spoof,
            version="2.1.0",
            platforms=["darwin-arm64-dmg"],
            cert_pem=cert_spoof,
            key_pem=key_spoof,
            ca_cert=ca_spoof,
        )
        with self.assertRaisesRegex(ValueError, "Code Signing EKU"):
            VERIFY_RELEASE.verify_release(
                release_dir=r_spoof,
                repo_root=REPO_ROOT,
                expected_version="2.1.0",
                expected_publisher="JanusPic",
                ca_cert=ca_spoof,
                allow_partial_platforms=True,
            )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_signed_run_cleans_stale_non_cms_and_unselected_p7s(self):
        cert, key, ca = _mint_ca_and_signer(OPENSSL3, self.root / "certs_stale", publisher="JanusPic")
        rdir = self.root / "rel_stale"
        _populate_artifacts(rdir, "2.1.0", ["windows-x64-installer", "darwin-arm64-dmg"])
        stale_win_p7s = rdir / "JanusPic-2.1.0-windows-x64-setup.exe.p7s"
        stale_unused_p7s = rdir / "JanusPic-2.1.0-darwin-x64.dmg.p7s"
        stale_win_p7s.write_bytes(b"STALE_WIN_SIG")
        stale_unused_p7s.write_bytes(b"STALE_UNUSED_SIG")

        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            platforms=["windows-x64-installer", "darwin-arm64-dmg"],
            cert_pem=cert,
            key_pem=key,
            ca_cert=ca,
        )
        self.assertFalse(stale_win_p7s.exists(), "Stale .p7s for non-CMS artifact was not removed")
        self.assertFalse(stale_unused_p7s.exists(), "Stale .p7s for unselected artifact was not removed")
        count, _ = VERIFY_RELEASE.verify_release(
            release_dir=rdir,
            repo_root=REPO_ROOT,
            expected_version="2.1.0",
            ca_cert=ca,
            allow_partial_platforms=True,
            reject_unmanifested=True,
        )
        self.assertEqual(count, 2)

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_darwin_x64_zip_manifested_signed_and_reject_unmanifested(self):
        cert, key, ca = _mint_ca_and_signer(OPENSSL3, self.root / "certs_x64zip", publisher="JanusPic")
        rdir = self.root / "rel_x64zip"
        all_keys = [*MAKE_RELEASE.CANONICAL_ARTIFACTS.keys(), "darwin-x64-zip"]
        _populate_artifacts(rdir, "2.1.0", all_keys)

        latest_path, sums_path = MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            allow_partial=True,
            cert_pem=cert,
            key_pem=key,
            ca_cert=ca,
        )
        manifest = json.loads(latest_path.read_text(encoding="utf-8"))
        self.assertIn("darwin-x64-zip", manifest["artifacts"])
        self.assertEqual(manifest["artifacts"]["darwin-x64-zip"]["signature"], "apple-notarized+cms-detached")
        self.assertTrue((rdir / "JanusPic-2.1.0-darwin-x64.app.zip.p7s").is_file())
        self.assertIn("JanusPic-2.1.0-darwin-x64.app.zip", sums_path.read_text(encoding="utf-8"))

        count, _ = VERIFY_RELEASE.verify_release(
            release_dir=rdir,
            repo_root=REPO_ROOT,
            expected_version="2.1.0",
            ca_cert=ca,
            reject_unmanifested=True,
        )
        self.assertEqual(count, 9)

        # Adding an un-manifested artifact must fail closed under --reject-unmanifested
        (rdir / "JanusPic-2.1.0-rogue.zip").write_bytes(b"UNMANIFESTED")
        with self.assertRaisesRegex(ValueError, "Unmanifested"):
            VERIFY_RELEASE.verify_release(
                release_dir=rdir,
                repo_root=REPO_ROOT,
                expected_version="2.1.0",
                ca_cert=ca,
                reject_unmanifested=True,
            )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_spoofed_cn_inside_organization_field(self):
        cert_spoof, key_spoof, ca_spoof = _mint_ca_and_signer(
            OPENSSL3,
            self.root / "certs_spoof_org_cn",
            publisher="EvilCorp",
            include_eku=True,
            organization_name="Foo CN=JanusPic",
        )
        r_spoof = self.root / "rel_spoof_org_cn"
        _populate_artifacts(r_spoof, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=r_spoof,
            version="2.1.0",
            platforms=["darwin-arm64-dmg"],
            cert_pem=cert_spoof,
            key_pem=key_spoof,
            ca_cert=ca_spoof,
        )
        with self.assertRaisesRegex(ValueError, r"Release metadata signer CN mismatch.*got 'EvilCorp'"):
            VERIFY_RELEASE.verify_release(
                release_dir=r_spoof,
                repo_root=REPO_ROOT,
                expected_version="2.1.0",
                expected_publisher="JanusPic",
                ca_cert=ca_spoof,
                allow_partial_platforms=True,
            )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_rejects_multi_cn_certificate(self):
        cert_multi, key_multi, ca_multi = _mint_ca_and_signer(
            OPENSSL3,
            self.root / "certs_multi_cn",
            publisher="JanusPic",
            include_eku=True,
            extra_common_names=("EvilCorp",),
        )
        r_multi = self.root / "rel_multi_cn"
        _populate_artifacts(r_multi, "2.1.0", ["darwin-arm64-dmg"])
        MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=r_multi,
            version="2.1.0",
            platforms=["darwin-arm64-dmg"],
            cert_pem=cert_multi,
            key_pem=key_multi,
            ca_cert=ca_multi,
        )
        with self.assertRaisesRegex(ValueError, r"Release metadata signer CN mismatch.*got \['JanusPic', 'EvilCorp'\]"):
            VERIFY_RELEASE.verify_release(
                release_dir=r_multi,
                repo_root=REPO_ROOT,
                expected_version="2.1.0",
                expected_publisher="JanusPic",
                ca_cert=ca_multi,
                allow_partial_platforms=True,
            )

    @unittest.skipUnless(OPENSSL3 is not None, "OpenSSL >= 3.0 CLI unavailable")
    def test_linux_deb_appimage_and_harmony_hap_manifest_signature_and_sums(self):
        self.assertEqual(
            MAKE_RELEASE.CANONICAL_ARTIFACTS["linux-x64-appimage"],
            ("JanusPic-{ver}-linux-x86_64.AppImage", "cms-detached"),
        )
        self.assertEqual(
            MAKE_RELEASE.CANONICAL_ARTIFACTS["linux-x64-deb"],
            ("JanusPic-{ver}-linux-amd64.deb", "cms-detached"),
        )
        self.assertEqual(
            MAKE_RELEASE.CANONICAL_ARTIFACTS["harmony-arm64-hap"],
            ("JanusPic-{ver}-harmony-arm64.hap", "ohos-hap+cms-detached"),
        )

        cert, key, ca = _mint_ca_and_signer(OPENSSL3, self.root / "certs_lh", publisher="JanusPic")
        rdir = self.root / "rel_lh"
        keys = ["linux-x64-appimage", "linux-x64-deb", "harmony-arm64-hap"]
        _populate_artifacts(rdir, "2.1.0", keys)

        latest_path, sums_path = MAKE_RELEASE.make_release(
            repo_root=REPO_ROOT,
            output_dir=rdir,
            version="2.1.0",
            platforms=keys,
            cert_pem=cert,
            key_pem=key,
            ca_cert=ca,
        )
        manifest = json.loads(latest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["artifacts"]["linux-x64-appimage"]["signature"], "cms-detached")
        self.assertEqual(manifest["artifacts"]["linux-x64-deb"]["signature"], "cms-detached")
        self.assertEqual(manifest["artifacts"]["harmony-arm64-hap"]["signature"], "ohos-hap+cms-detached")

        for fname in (
            "JanusPic-2.1.0-linux-x86_64.AppImage",
            "JanusPic-2.1.0-linux-amd64.deb",
            "JanusPic-2.1.0-harmony-arm64.hap",
        ):
            self.assertTrue((rdir / f"{fname}.p7s").is_file(), f"Missing .p7s for {fname}")
            self.assertIn(fname, sums_path.read_text(encoding="utf-8"))

        count, _ = VERIFY_RELEASE.verify_release(
            release_dir=rdir,
            repo_root=REPO_ROOT,
            expected_version="2.1.0",
            ca_cert=ca,
            allow_partial_platforms=True,
            reject_unmanifested=True,
        )
        self.assertEqual(count, 3)

        # Tamper .hap.p7s -> must fail closed
        hap_p7s = rdir / "JanusPic-2.1.0-harmony-arm64.hap.p7s"
        raw = bytearray(hap_p7s.read_bytes())
        raw[len(raw) // 2] ^= 0xFF
        hap_p7s.write_bytes(bytes(raw))
        with self.assertRaises(ValueError):
            VERIFY_RELEASE.verify_release(
                release_dir=rdir,
                repo_root=REPO_ROOT,
                expected_version="2.1.0",
                ca_cert=ca,
                allow_partial_platforms=True,
                reject_unmanifested=True,
            )


if __name__ == "__main__":
    unittest.main()
