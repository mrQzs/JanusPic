import importlib.util
import json
from pathlib import Path
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_PATH = REPO_ROOT / "scripts" / "export-harmony-theme-tokens.py"

SPEC = importlib.util.spec_from_file_location("export_harmony_theme_tokens", SCRIPT_PATH)
MOD = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(MOD)


class HarmonyThemeTokensTests(unittest.TestCase):
    def test_exported_theme_tokens_check_passes(self):
        rc = MOD.main(["--root", str(REPO_ROOT), "--check"])
        self.assertEqual(rc, 0)

    def test_payload_contains_all_26_tokens_and_metal_palettes(self):
        payload = MOD.build_tokens_payload(REPO_ROOT)
        self.assertEqual(len(payload["light"]), 26)
        self.assertEqual(len(payload["dark"]), 26)
        self.assertEqual(payload["light"]["Stage"], "#E6E6E6")
        self.assertEqual(payload["dark"]["Stage"], "#161616")
        self.assertEqual(payload["light"]["AccentCyan"], "#52E4FC")
        self.assertEqual(payload["dark"]["AccentCyan"], "#B60651")
        self.assertEqual(len(payload["metal"]["cyan"]["bands"]), 8)
        self.assertEqual(len(payload["metal"]["crimson"]["bands"]), 8)

    def test_check_rejects_mismatched_json(self):
        with tempfile.TemporaryDirectory() as td:
            bad_path = Path(td) / "theme-tokens.json"
            payload = MOD.build_tokens_payload(REPO_ROOT)
            payload["light"]["Stage"] = "#000000"
            bad_path.write_text(json.dumps(payload), encoding="utf-8")
            rc = MOD.main(["--root", str(REPO_ROOT), "--output", str(bad_path), "--check"])
            self.assertEqual(rc, 1)


if __name__ == "__main__":
    unittest.main()
