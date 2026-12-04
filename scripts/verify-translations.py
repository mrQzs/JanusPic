#!/usr/bin/env python3
"""Verify Qt en_US translation catalog completeness, token parity, and C++ literal hygiene."""

import argparse
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET


CJK_RE = re.compile(r"[\u3400-\u4DBF\u4E00-\u9FFF\uF900-\uFAFF]")
RAW_ID_NEWLINE_RE = re.compile(r'<message\s+id="[^"]*(?:\r?\n)[^"]*"')
CJK_QSTRING_LITERAL_RE = re.compile(
    r'QStringLiteral\(\s*((?:"(?:\\.|[^"\\])*"\s*)+)\)',
    re.DOTALL,
)

CHECKS = (
    ("Qt placeholders", re.compile(r"%(?:L\d+|\d+|n)")),
    ("HTML tags", re.compile(r"</?[A-Za-z][^>]*>")),
    ("brace tokens", re.compile(r"\{[A-Za-z0-9_.-]+\}")),
    ("CLI options", re.compile(r"(?<![A-Za-z0-9_-])--[A-Za-z][A-Za-z0-9-]*")),
)

REQUIRED_TRANSLATIONS = (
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
)

SOURCE_DIRECTORIES = ("app", "base", "core", "plugin-sdk", "ui-kit", "ui", "plugins")


def token_signature(text, pattern):
    return "\x1f".join(sorted(pattern.findall(text)))


def message_source(message):
    if "id" in message.attrib:
        return message.attrib["id"]
    source_el = message.find("source")
    if source_el is not None:
        return "".join(source_el.itertext())
    return ""


def verify_translations(repo_root, ts_path=None):
    repo_root = Path(repo_root).resolve()
    if ts_path is None:
        ts_path = repo_root / "translations" / "januspic_en_US.ts"
    else:
        ts_path = Path(ts_path)
    ts_path = ts_path.resolve()

    if not ts_path.is_file():
        raise FileNotFoundError(f"Translation file not found: '{ts_path}'")

    raw_catalog = ts_path.read_text(encoding="utf-8-sig")
    root = ET.fromstring(raw_catalog)
    if (
        root.tag != "TS"
        or root.attrib.get("language") != "en_US"
        or root.attrib.get("sourcelanguage") != "zh_CN"
    ):
        raise ValueError(f"Unexpected catalog languages in '{ts_path}'.")

    failures = []
    messages = root.findall(".//message")
    if len(messages) < 1000:
        failures.append(f"catalog unexpectedly contains only {len(messages)} messages")

    if RAW_ID_NEWLINE_RE.search(raw_catalog):
        failures.append("translation IDs must not contain raw line breaks; use a placeholder")

    for message in messages:
        source = message_source(message)
        translation = message.find("translation")
        label = source[:70] + "..." if len(source) > 70 else source
        if translation is None:
            failures.append(f"missing translation node: {label}")
            continue
        tr_type = translation.attrib.get("type", "")
        if tr_type in ("unfinished", "obsolete", "vanished"):
            failures.append(f"non-release translation ({tr_type}): {label}")
            continue

        variants = translation.findall("numerusform")
        if not variants:
            variants = [translation]
        for variant in variants:
            translated = "".join(variant.itertext())
            if not translated.strip():
                failures.append(f"empty translation: {label}")
                continue
            if CJK_RE.search(translated):
                failures.append(f"Chinese text remains in English translation: {label}")
            for check_name, check_re in CHECKS:
                if token_signature(source, check_re) != token_signature(translated, check_re):
                    failures.append(f"{check_name} differ: {label}")

    for term, expected in REQUIRED_TRANSLATIONS:
        matches = [m for m in messages if message_source(m) == term]
        if not matches:
            failures.append(f"required glossary entry is missing: {term}")
            continue
        for message in matches:
            tr_el = message.find("translation")
            actual = "".join(tr_el.itertext()) if tr_el is not None else ""
            if actual != expected:
                failures.append(
                    f"glossary mismatch: {term} => '{actual}' (expected '{expected}')"
                )

    for directory in SOURCE_DIRECTORIES:
        src_root = repo_root / directory
        if not src_root.is_dir():
            continue
        for file_path in sorted(src_root.rglob("*")):
            if not file_path.is_file() or file_path.suffix.lower() not in (".cpp", ".h"):
                continue
            content = file_path.read_text(encoding="utf-8-sig")
            for match in CJK_QSTRING_LITERAL_RE.finditer(content):
                if not CJK_RE.search(match.group(1)):
                    continue
                line = content.count("\n", 0, match.start()) + 1
                relative = file_path.relative_to(repo_root).as_posix()
                failures.append(f"untranslated CJK QStringLiteral: {relative}:{line}")

    return len(messages), failures


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ts-path", default=None, help="Path to januspic_en_US.ts")
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="Repository root directory",
    )
    args = parser.parse_args(argv)

    try:
        count, failures = verify_translations(args.root, args.ts_path)
    except (OSError, ET.ParseError, ValueError) as exc:
        print(f"Translation validation failed: {exc}", file=sys.stderr)
        return 1

    if failures:
        preview = "\n".join(f"  - {item}" for item in failures[:30])
        suffix = f"\n  ... and {len(failures) - 30} more" if len(failures) > 30 else ""
        print(f"Translation validation failed ({len(failures)}):\n{preview}{suffix}", file=sys.stderr)
        return 1

    print(f"Translation catalog valid: {count} complete en_US messages.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
