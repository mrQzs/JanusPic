"""Unit and repository-level regression tests for scripts/verify-translations.py."""

import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from xml.sax.saxutils import escape


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_PATH = REPOSITORY_ROOT / "scripts" / "verify-translations.py"
SPEC = importlib.util.spec_from_file_location("verify_translations", SCRIPT_PATH)
VERIFY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(VERIFY)


def build_ts_xml(messages, *, language="en_US", sourcelanguage="zh_CN", bom=False):
    body = "\n".join(messages)
    text = (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        f'<TS version="2.1" language="{language}" sourcelanguage="{sourcelanguage}">\n'
        "<context>\n"
        "  <name>TestContext</name>\n"
        f"{body}\n"
        "</context>\n"
        "</TS>\n"
    )
    if bom:
        return "\ufeff" + text
    return text


def make_message(source, translation, *, use_id=False, tr_type=None):
    type_attr = f' type="{tr_type}"' if tr_type else ""
    if use_id:
        return (
            f'  <message id="{escape(source)}">\n'
            f"    <translation{type_attr}>{escape(translation)}</translation>\n"
            "  </message>"
        )
    return (
        "  <message>\n"
        f"    <source>{escape(source)}</source>\n"
        f"    <translation{type_attr}>{escape(translation)}</translation>\n"
        "  </message>"
    )


def build_valid_catalog_messages(extra_messages=None, *, count=1000, omit_glossary=None):
    omit = set(omit_glossary or ())
    entries = []
    for term, translated in VERIFY.REQUIRED_TRANSLATIONS:
        if term in omit:
            continue
        entries.append(make_message(term, translated))
    for i in range(len(entries), count):
        entries.append(make_message(f"条目{i}", f"Item {i}"))
    if extra_messages:
        entries.extend(extra_messages)
    return entries


class VerifyTranslationsFixtureTests(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory(prefix="janus-tr-")
        self.addCleanup(self.temp_dir.cleanup)
        self.root = Path(self.temp_dir.name)
        self.ts_path = self.root / "translations" / "januspic_en_US.ts"

    def write_file(self, relative_path, content, encoding="utf-8"):
        target = self.root / relative_path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content, encoding=encoding)
        return target

    def test_valid_bom_catalog_and_numerusform_passes(self):
        plural_msg = (
            '  <message numerus="yes" id="共 %n 张图片">\n'
            "    <translation>\n"
            "      <numerusform>%n image</numerusform>\n"
            "      <numerusform>%n images</numerusform>\n"
            "    </translation>\n"
            "  </message>"
        )
        xml = build_ts_xml(build_valid_catalog_messages([plural_msg]), bom=True)
        self.write_file("translations/januspic_en_US.ts", xml)
        self.write_file(
            "core/src/Good.cpp",
            'auto a = QStringLiteral("OK");\nauto b = QString::fromUtf8("编辑");\n',
        )
        self.write_file(
            "tests/UnitOnly.cpp",
            'auto c = QStringLiteral("测试夹具不扫描");\n',
        )

        count, failures = VERIFY.verify_translations(self.root)
        self.assertEqual([], failures)
        self.assertEqual(1001, count)

    def test_rejects_unexpected_catalog_languages(self):
        xml = build_ts_xml(build_valid_catalog_messages(), language="fr_FR")
        self.write_file("translations/januspic_en_US.ts", xml)
        with self.assertRaisesRegex(ValueError, "Unexpected catalog languages"):
            VERIFY.verify_translations(self.root)

    def test_rejects_under_1000_messages(self):
        xml = build_ts_xml(build_valid_catalog_messages(count=50))
        self.write_file("translations/januspic_en_US.ts", xml)
        count, failures = VERIFY.verify_translations(self.root)
        self.assertEqual(50, count)
        self.assertIn("catalog unexpectedly contains only 50 messages", failures)

    def test_rejects_raw_newline_in_message_id(self):
        bad_id = '  <message id="第一行\n第二行">\n    <translation>Line 1\nLine 2</translation>\n  </message>'
        xml = build_ts_xml(build_valid_catalog_messages([bad_id]))
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        self.assertIn("translation IDs must not contain raw line breaks; use a placeholder", failures)

    def test_rejects_non_release_and_missing_translations(self):
        extras = [
            "  <message>\n    <source>缺失</source>\n  </message>",
            make_message("未完成", "Unfinished", tr_type="unfinished"),
            make_message("废弃", "Obsolete", tr_type="obsolete"),
            make_message("消失", "Vanished", tr_type="vanished"),
        ]
        xml = build_ts_xml(build_valid_catalog_messages(extras))
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        joined = "\n".join(failures)
        self.assertIn("missing translation node: 缺失", joined)
        self.assertIn("non-release translation (unfinished): 未完成", joined)
        self.assertIn("non-release translation (obsolete): 废弃", joined)
        self.assertIn("non-release translation (vanished): 消失", joined)

    def test_rejects_empty_translation_and_empty_numerusform(self):
        extras = [
            make_message("空白", "   \t  "),
            (
                '  <message numerus="yes" id="共 %n 项">\n'
                "    <translation>\n"
                "      <numerusform>%n item</numerusform>\n"
                "      <numerusform>   </numerusform>\n"
                "    </translation>\n"
                "  </message>"
            ),
        ]
        xml = build_ts_xml(build_valid_catalog_messages(extras))
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        joined = "\n".join(failures)
        self.assertIn("empty translation: 空白", joined)
        self.assertIn("empty translation: 共 %n 项", joined)

    def test_rejects_cjk_remaining_in_english_translation(self):
        extras = [make_message("双鉴", "Janus 双鉴", use_id=True)]
        xml = build_ts_xml(build_valid_catalog_messages(extras))
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        self.assertIn("Chinese text remains in English translation: 双鉴", failures)

    def test_rejects_placeholder_html_brace_and_cli_mismatches(self):
        extras = [
            make_message("打开 %1 的 %L2", "Open %1", use_id=True),
            make_message("点击 <b>确定</b>", "Click OK", use_id=True),
            make_message("路径 {path}", "Path {dir}", use_id=True),
            make_message("运行 --help 查看", "Run --version to view", use_id=True),
        ]
        xml = build_ts_xml(build_valid_catalog_messages(extras))
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        joined = "\n".join(failures)
        self.assertIn("Qt placeholders differ: 打开 %1 的 %L2", joined)
        self.assertIn("HTML tags differ: 点击 <b>确定</b>", joined)
        self.assertIn("brace tokens differ: 路径 {path}", joined)
        self.assertIn("CLI options differ: 运行 --help 查看", joined)

    def test_rejects_missing_or_mismatched_glossary_terms(self):
        bad_glossary = [make_message("文件", "file")]
        xml = build_ts_xml(
            build_valid_catalog_messages(bad_glossary, omit_glossary=("文件", "图片"))
        )
        self.write_file("translations/januspic_en_US.ts", xml)
        _, failures = VERIFY.verify_translations(self.root)
        joined = "\n".join(failures)
        self.assertIn("glossary mismatch: 文件 => 'file' (expected 'File')", joined)
        self.assertIn("required glossary entry is missing: 图片", joined)

    def test_rejects_cjk_qstringliteral_including_multiline_concat(self):
        xml = build_ts_xml(build_valid_catalog_messages())
        self.write_file("translations/januspic_en_US.ts", xml)
        self.write_file(
            "ui/src/Sample.cpp",
            'auto s1 = QStringLiteral("测试");\n'
            'auto s2 = QStringLiteral("第一段"\n'
            '                         "第二段");\n'
            'auto ok = QString::fromUtf8("编辑");\n',
        )
        _, failures = VERIFY.verify_translations(self.root)
        self.assertEqual(
            [
                "untranslated CJK QStringLiteral: ui/src/Sample.cpp:1",
                "untranslated CJK QStringLiteral: ui/src/Sample.cpp:2",
            ],
            failures,
        )

    def test_cli_returns_nonzero_and_truncates_over_30_failures(self):
        extras = [make_message(f"漏译{i}", f"Bad 中文 {i}") for i in range(35)]
        xml = build_ts_xml(build_valid_catalog_messages(extras))
        self.write_file("translations/januspic_en_US.ts", xml)
        result = subprocess.run(
            [sys.executable, "-B", str(SCRIPT_PATH), "--root", str(self.root)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
            check=False,
        )
        self.assertEqual(1, result.returncode)
        self.assertIn("Translation validation failed (35):", result.stderr)
        self.assertIn("... and 5 more", result.stderr)


class VerifyTranslationsRepoTests(unittest.TestCase):
    def test_repository_catalog_and_sources_are_valid(self):
        result = subprocess.run(
            [sys.executable, "-B", str(SCRIPT_PATH)],
            cwd=REPOSITORY_ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
            check=False,
        )
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertRegex(
            result.stdout,
            r"Translation catalog valid: \d+ complete en_US messages\.",
        )
        count, failures = VERIFY.verify_translations(REPOSITORY_ROOT)
        self.assertGreaterEqual(count, 3488)
        self.assertEqual([], failures)


if __name__ == "__main__":
    unittest.main()
