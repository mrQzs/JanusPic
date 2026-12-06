#!/usr/bin/env python3
"""Export JanusPic C++ design tokens to HarmonyOS ArkUI rawfile/theme-tokens.json.

Parses:
  - plugin-sdk/include/janus/plugin/ThemeTypes.h (ThemeToken enum)
  - ui-kit/include/janus/uikit/ThemeTokens.h (ChromeToken enum)
  - ui-kit/src/ThemeTokens.cpp (kLight, kDark, kChromeLight, kChromeDark, kCyanMetal, kCrimsonMetal)
  - ui-kit/src/ThemeStyleSheet.cpp (font-size / radius / spacing constants)

Usage:
  python -B scripts/export-harmony-theme-tokens.py
  python -B scripts/export-harmony-theme-tokens.py --check
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
from typing import Any, Dict, List, Tuple


LEXEME_RE = re.compile(
    r'R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"'
    r'|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    r'|//[^\n]*|/\*.*?\*/',
    re.DOTALL,
)


def strip_cpp_comments(text: str) -> str:
    def repl(match: re.Match[str]) -> str:
        val = match.group()
        if val.startswith(("//", "/*")):
            return re.sub(r"[^\n]", " ", val)
        return val

    return LEXEME_RE.sub(repl, text)


def parse_enum_names(header_text: str, enum_name: str) -> List[str]:
    clean = strip_cpp_comments(header_text)
    m = re.search(rf"enum\s+class\s+{re.escape(enum_name)}\s*\{{(.*?)\}}", clean, re.DOTALL)
    if not m:
        raise ValueError(f"Could not find enum class {enum_name}")
    names: List[str] = []
    for raw in m.group(1).split(","):
        tok = raw.strip().split("=")[0].strip()
        if tok and tok != "Count":
            names.append(tok)
    if not names:
        raise ValueError(f"Enum {enum_name} yielded no members")
    return names


def _to_argb_hex(rgb_hex: str, alpha: float) -> str:
    a = max(0, min(255, int(round(alpha * 255.0))))
    return f"#{a:02X}{rgb_hex.upper()}"


def parse_srgb_array(cpp_clean: str, array_name: str, names: List[str]) -> Tuple[Dict[str, str], Dict[str, Dict[str, Any]]]:
    m = re.search(rf"\b{re.escape(array_name)}\b[^{{]*\{{(.*?)\}};", cpp_clean, re.DOTALL)
    if not m:
        raise ValueError(f"Could not find array {array_name} in ThemeTokens.cpp")
    entries = re.findall(r"\{0x([0-9A-Fa-f]{6})\s*,\s*([0-9]+(?:\.[0-9]+)?)\}", m.group(1))
    if len(entries) != len(names):
        raise ValueError(f"{array_name}: expected {len(names)} entries, found {len(entries)}")
    hex_map: Dict[str, str] = {}
    detail_map: Dict[str, Dict[str, Any]] = {}
    for name, (rgb_hex, alpha_str) in zip(names, entries):
        upper_rgb = f"#{rgb_hex.upper()}"
        alpha = float(alpha_str)
        hex_map[name] = upper_rgb
        detail_map[name] = {
            "hex": upper_rgb,
            "argb": _to_argb_hex(rgb_hex, alpha),
            "alpha": alpha,
        }
    return hex_map, detail_map


def parse_metal(cpp_clean: str, struct_name: str) -> Dict[str, Any]:
    m = re.search(rf"\b{re.escape(struct_name)}\b\s*=\s*\{{(.*?)\}};", cpp_clean, re.DOTALL)
    if not m:
        raise ValueError(f"Could not find {struct_name} in ThemeTokens.cpp")
    body = m.group(1)
    bands_match = re.search(r"\{\s*(\{\s*0\.00.*?\}\s*\})\s*\}\s*,", body, re.DOTALL)
    if not bands_match:
        raise ValueError(f"Could not parse bands in {struct_name}")
    bands = []
    for pos_str, rgb_hex, alpha_str in re.findall(
        r"\{\s*([0-9]+(?:\.[0-9]+)?)\s*,\s*\{0x([0-9A-Fa-f]{6})\s*,\s*([0-9]+(?:\.[0-9]+)?)\}\s*\}",
        bands_match.group(1),
    ):
        alpha = float(alpha_str)
        bands.append({
            "pos": float(pos_str),
            "hex": f"#{rgb_hex.upper()}",
            "argb": _to_argb_hex(rgb_hex, alpha),
            "alpha": alpha,
        })
    rest = body[bands_match.end():]
    field_names = [
        "sheen",
        "shade",
        "glint",
        "brushLight",
        "brushDark",
        "bevelLight",
        "bevelDark",
        "ink",
        "ink2",
        "hover",
        "press",
        "separator",
        "track",
    ]
    srgb_items = re.findall(r"\{0x([0-9A-Fa-f]{6})\s*,\s*([0-9]+(?:\.[0-9]+)?)\}", rest)
    if len(srgb_items) != len(field_names):
        raise ValueError(f"{struct_name}: expected {len(field_names)} color fields, found {len(srgb_items)}")
    out: Dict[str, Any] = {"bands": bands}
    for fname, (rgb_hex, alpha_str) in zip(field_names, srgb_items):
        alpha = float(alpha_str)
        out[fname] = {
            "hex": f"#{rgb_hex.upper()}",
            "argb": _to_argb_hex(rgb_hex, alpha),
            "alpha": alpha,
        }
    return out


def build_tokens_payload(repo_root: Path) -> Dict[str, Any]:
    theme_types_h = (repo_root / "plugin-sdk" / "include" / "janus" / "plugin" / "ThemeTypes.h").read_text(encoding="utf-8")
    theme_tokens_h = (repo_root / "ui-kit" / "include" / "janus" / "uikit" / "ThemeTokens.h").read_text(encoding="utf-8")
    theme_tokens_cpp = (repo_root / "ui-kit" / "src" / "ThemeTokens.cpp").read_text(encoding="utf-8")

    token_names = parse_enum_names(theme_types_h, "ThemeToken")
    chrome_names = parse_enum_names(theme_tokens_h, "ChromeToken")
    cpp_clean = strip_cpp_comments(theme_tokens_cpp)

    light_hex, _ = parse_srgb_array(cpp_clean, "kLight", token_names)
    dark_hex, _ = parse_srgb_array(cpp_clean, "kDark", token_names)
    _, chrome_light = parse_srgb_array(cpp_clean, "kChromeLight", chrome_names)
    _, chrome_dark = parse_srgb_array(cpp_clean, "kChromeDark", chrome_names)

    return {
        "schemaVersion": 1,
        "source": "plugin-sdk/include/janus/plugin/ThemeTypes.h + ui-kit/src/ThemeTokens.cpp",
        "light": light_hex,
        "dark": dark_hex,
        "chromeLight": chrome_light,
        "chromeDark": chrome_dark,
        "metal": {
            "cyan": parse_metal(cpp_clean, "kCyanMetal"),
            "crimson": parse_metal(cpp_clean, "kCrimsonMetal"),
        },
        "fontSize": {
            "2xs": 10,
            "xs": 11,
            "sm": 12,
            "base": 13,
            "md": 14,
            "lg": 16,
            "xl": 20,
        },
        "radius": {
            "sm": 6,
            "md": 10,
        },
        "spacing": {
            "xs": 4,
            "sm": 6,
            "md": 8,
            "lg": 12,
            "xl": 16,
        },
    }


def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="Repository root directory",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Output JSON path (defaults to harmony/entry/src/main/resources/rawfile/theme-tokens.json)",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify the output JSON matches C++ ThemeTokens without modifying files",
    )
    args = parser.parse_args(argv)

    repo_root = args.root.resolve()
    out_path = args.output or (repo_root / "harmony" / "entry" / "src" / "main" / "resources" / "rawfile" / "theme-tokens.json")
    payload = build_tokens_payload(repo_root)
    rendered = json.dumps(payload, indent=2, ensure_ascii=False) + "\n"

    if args.check:
        if not out_path.is_file():
            print(f"Missing theme tokens asset: {out_path}", file=sys.stderr)
            return 1
        try:
            existing = json.loads(out_path.read_text(encoding="utf-8"))
        except Exception as exc:
            print(f"Invalid JSON in {out_path}: {exc}", file=sys.stderr)
            return 1
        if existing != payload:
            print(f"Theme tokens mismatch between C++ source and {out_path}", file=sys.stderr)
            return 1
        print(f"Theme tokens verified: {out_path} ({len(payload['light'])} tokens x 2 themes)")
        return 0

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(rendered, encoding="utf-8", newline="\n")
    print(f"Exported theme tokens to {out_path} ({len(payload['light'])} tokens x 2 themes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
